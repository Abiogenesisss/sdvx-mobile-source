"""Pack local song directories in HDD layout and optionally package exported crew assets."""
import argparse
from collections import Counter
from contextlib import contextmanager
from importlib import import_module
from itertools import groupby
import json
from pathlib import Path, PurePosixPath
import shutil
import sys
from tempfile import TemporaryDirectory
from uuid import uuid4
from zipfile import ZIP_DEFLATED, ZIP_STORED, ZipFile, ZipInfo


def load(path):
    return json.loads(path.read_bytes())


def encoded(data):
    return json.dumps(data, ensure_ascii=False, separators=(",", ":")).encode()


def add_file(archive, path, name):
    compression = ZIP_DEFLATED if path.suffix in {".json", ".dat"} else ZIP_STORED
    archive.write(path, name, compress_type=compression, compresslevel=3 if compression == ZIP_DEFLATED else None)


@contextmanager
def delivery_directory(output):
    """Publish a complete immutable directory by switching a single pointer."""
    output.mkdir(parents=True, exist_ok=True)
    name = f"release-{uuid4().hex}"
    with TemporaryDirectory(prefix=".building-", dir=output) as scratch:
        work = Path(scratch)
        staged = work / name
        staged.mkdir()
        yield staged
        pointer = work / "latest.json"
        pointer.write_bytes(encoded({"directory": name}) + b"\n")
        # Both renames stay on the output filesystem. Readers of an earlier
        # pointer can finish reading its indexes and ZIPs after the switch.
        staged.rename(output / name)
        pointer.replace(output / "latest.json")
    print(f"Ready: {output / name}", flush=True)


def build_crew(destination, external, builtin, reference=None):
    relative = Path("crew")
    source = external / relative
    base_catalog = load(builtin / "crew/catalog.json")
    catalog = load(source / "catalog.json")
    locked = {(item["id"], item["style"]) for item in base_catalog["crews"] if not item.get("bundled", True)}
    rows = [item for item in catalog["crews"] if (item["id"], item["style"]) in locked
            and (item["actors"] or item.get("room_afp") or item.get("portrait"))]
    used_actors = sorted({i for item in rows for i in item["actors"]})
    offsets = {old: new for new, old in enumerate(used_actors)}
    for item in rows:
        item["actors"] = [offsets[i] for i in item["actors"]]
    actors = [catalog["actors"][i] for i in used_actors]
    files = {item[field] for item in rows for field in ("icon", "name_image", "preview", "portrait")
             if item.get(field)}
    # The runtime checks the portrait in external storage before enabling the
    # crew, even when the selector preview already exists in the APK.
    required_external = {item["portrait"] for item in rows if not item["actors"]
                         and not item.get("room_afp") and item.get("portrait")}
    for actor in actors:
        model = actor["model"]
        required_external.add(model)
        path = external / model
        refs = json.loads(path.read_text(encoding="utf-8-sig"))["FileReferences"]
        folder = PurePosixPath(model).parent
        files.add(model)
        files.update((folder / name).as_posix() for name in (refs["Moc"], *refs["Textures"]))
        if refs.get("Physics"):
            files.add((folder / refs["Physics"]).as_posix())
        for motions in refs["Motions"].values():
            files.add((folder / motions[0]["File"]).as_posix())
            files.update((folder / motion["File"]).as_posix() for motion in motions[1:]
                         if (path.parent / motion["File"]).is_file())
        for name in [refs.get(key) for key in ("Pose", "DisplayInfo", "UserData")] + [
                expression["File"] for expression in refs.get("Expressions", ())]:
            if name and (path.parent / name).is_file():
                files.add((folder / name).as_posix())
    for folder in {item[field] for item in rows for field in ("room_afp", "matching_afp") if item.get(field)}:
        path = external / folder
        manifest = next((file for file in ("afp-library.json", "timeline.dat") if (path / file).is_file()), None)
        if manifest is None:
            raise FileNotFoundError(f"Missing crew animation manifest: {path}")
        files.update(file.relative_to(external).as_posix() for file in path.rglob("*") if file.is_file())
        if any(not item["actors"] and item.get("room_afp") == folder for item in rows):
            required_external.add(f"{folder}/{manifest}")

    old_voices = load(builtin / "crew/voice/index.json")
    new_voices = load(source / "voice/index.json")
    used_banks = {item["voice"] for item in rows if item["voice"]}
    if missing_banks := used_banks - old_voices.keys() - new_voices.keys():
        raise ValueError(f"Missing crew voice banks: {', '.join(sorted(missing_banks))}")
    new_voices = {bank: {slot: data for slot, data in slots.items() if slot not in old_voices.get(bank, {})}
                  for bank, slots in new_voices.items() if bank in used_banks}
    new_voices = {bank: slots for bank, slots in new_voices.items() if slots}
    files.update(f"crew/voice/{data[0]}" for slots in new_voices.values() for data in slots.values())
    full_catalog = {"actors": actors, "crews": rows}
    replacements = {
        "crew/catalog.json": full_catalog,
        "crew/voice/index.json": new_voices,
    }

    name = "SDVX-extra-crew.zip"
    output = destination / name
    partial = output.with_suffix(".zip.partial")
    try:
        with ZipFile(partial, "w") as archive:
            archive.writestr(".nomedia", b"", ZIP_STORED)
            for key, value in replacements.items():
                archive.writestr(key, encoded(value), ZIP_DEFLATED, 3)
            for key in sorted(files):
                packaged = builtin / key
                if not packaged.is_file() and reference is not None:
                    packaged = reference / key
                in_apk = packaged.is_file()
                if in_apk and key not in required_external:
                    continue
                path = external / key
                if path.is_file():
                    add_file(archive, path, key)
                elif in_apk:
                    archive.writestr(key, packaged.read_bytes(), ZIP_STORED)
                else:
                    raise FileNotFoundError(f"Missing crew dependency: {path}")
            count = len(archive.filelist)
        partial.replace(output)
    finally:
        partial.unlink(missing_ok=True)
    print(f"{name}: {len(rows)} crew styles, {count:,} entries, {output.stat().st_size / 2**30:.2f} GiB", flush=True)
    return name, count


def copy_crew_archive(source, stage):
    name = "SDVX-extra-crew.zip"
    target = stage / name
    shutil.copyfile(source, target)
    with ZipFile(target) as archive:
        for key in ("crew/catalog.json", "crew/voice/index.json"):
            archive.getinfo(key)
        if ".nomedia" in archive.namelist():
            if archive.getinfo(".nomedia").file_size:
                raise ValueError(f"Invalid .nomedia in {source}")
            return name, len(archive.filelist)
    # Only the unpublished copy may be upgraded.
    with ZipFile(target, "a") as archive:
        archive.writestr(".nomedia", b"", ZIP_STORED)
        return name, len(archive.filelist)


def validated_songs(candidates, unpacked_music):
    parse_chart = import_module("compile-vox").parse_chart
    for directory, eligible in sorted(candidates.items()):
        files = []
        playable = False
        for path in sorted(directory.rglob("*")):
            if not path.is_file():
                continue
            raw = None
            if path.suffix.lower() == ".vox":
                raw = path.read_bytes()
                try:
                    chart = parse_chart(raw)
                    if not chart["events"] or chart["chart_end"]["time_ms"] <= 0:
                        raise ValueError("No playable track events or positive end position")
                except (ValueError, KeyError, IndexError, ArithmeticError) as error:
                    relative = path.relative_to(directory)
                    print(f"Skipped invalid VOX {directory.name}/{relative}: {error}", flush=True)
                    if unpacked_music is not None:
                        old = unpacked_music / directory.name / relative
                        if old.exists():
                            if not old.resolve().is_relative_to(unpacked_music.resolve()) or old.samefile(path):
                                raise ValueError(f"Refusing to remove a chart outside the export: {old}")
                            old.unlink()
                    continue
                if path in eligible:
                    playable = True
            files.append((path, raw))
        if playable:
            yield directory, files
        else:
            print(f"Skipped {directory.name}: no valid qualifying VOX", flush=True)


def build_songs(output, candidates, unpacked):
    music = output / "music" if unpacked else None
    accepted = validated_songs(candidates, music)
    total = Counter()
    names = []
    count = 0
    if unpacked:
        (output / ".nomedia").touch()
        music.mkdir(exist_ok=True)
        for directory, files in accepted:
            for path, raw in files:
                target = music / directory.name / path.relative_to(directory)
                target.parent.mkdir(parents=True, exist_ok=True)
                if raw is None:
                    shutil.copy2(path, target)
                else:
                    target.write_bytes(raw)
                    shutil.copystat(path, target)
            count += 1
        print(f"Copied {count:,} song directories to {music}", flush=True)
        return names, total, count

    for batch, members in groupby(enumerate(accepted), key=lambda item: item[0] // 500):
        name = f"SDVX-s3v-songs-{batch + 1:02d}.zip"
        destination = output / name
        partial = destination.with_suffix(".zip.partial")
        try:
            with ZipFile(partial, "w") as archive:
                archive.writestr(".nomedia", b"", ZIP_STORED)
                for _, (directory, files) in members:
                    for path, raw in files:
                        key = PurePosixPath("music", directory.name, *path.relative_to(directory).parts).as_posix()
                        if raw is None:
                            add_file(archive, path, key)
                        else:
                            archive.writestr(ZipInfo.from_file(path, key), raw, ZIP_STORED)
                        total[path.suffix] += 1
                    count += 1
                entries = len(archive.filelist)
            partial.replace(destination)
        finally:
            partial.unlink(missing_ok=True)
        names.append(name)
        print(f"{name}: {entries:,} entries, {destination.stat().st_size / 2**30:.2f} GiB", flush=True)
    return names, total, count


def incremental_songs(music, baseline, requested):
    if baseline.suffix.lower() == ".apk":
        with ZipFile(baseline) as apk:
            catalog = json.loads(apk.read("assets/songs/library.json"))
    else:
        catalog = load(baseline)
    found = set()
    directories = {}
    for song in catalog:
        song_id = song["id"]
        if requested and song_id not in requested:
            continue
        folder = song["folder"]
        prefix, separator, _ = folder.partition("_")
        if (Path(folder).name != folder or not separator or not prefix.isascii() or
                not prefix.isdecimal() or int(prefix) != song_id):
            raise ValueError(f"Invalid baseline song folder for ID {song_id}: {folder!r}")
        directory = music / folder
        charts = song["charts"]
        # The April Fools chart is generated from separate assets, not a HDD music folder.
        if song_id == 1438 or all(row["bundled"] for row in charts) or not directory.is_dir():
            continue
        cover = f"jk_{prefix}_"
        shared = f"{cover}1"
        for row in charts:
            if row["bundled"] or not (directory / row["chart"]).is_file():
                continue
            arrangement = row.get("music", Path(row["chart"]).with_suffix(".s3v"))
            if not (directory / arrangement).is_file() and (
                "music" in row or not (directory / song["music"]).is_file()
            ):
                continue
            slot = f"{cover}{row['slot']}"
            jackets = (row["jacket"], f"{slot}.png", f"{shared}_b.png",
                       f"{shared}.png", f"{slot}_s.png", f"{shared}_s.png")
            if any((directory / jacket).is_file() for jacket in jackets):
                directories.setdefault(directory, set()).add(directory / row["chart"])
                found.add(song_id)
    print(f"Found {len(directories):,} candidate incremental song directories", flush=True)
    return directories, found


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("project", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--hdd", type=Path, help="Local HDD root, contents, or data directory")
    parser.add_argument("--songs", nargs="+", type=int, help="Export only these song IDs and skip the crew pack")
    parser.add_argument("--song-catalog", type=Path, metavar="APK_OR_JSON",
                        help="Export only playable song additions to this APK or library.json")
    parser.add_argument("--directory", action="store_true", help="Copy songs to an unpacked music directory")
    parser.add_argument("--crew-archive", type=Path, help="Use this known matching crew ZIP only if prepared inputs are unavailable")
    args = parser.parse_args()
    if args.crew_archive and (args.songs or args.song_catalog or args.directory):
        parser.error("--crew-archive requires a delivery that includes crew")
    sys.path.insert(0, str(Path(__file__).resolve().parents[3] / "tools"))
    from hdd_inputs import locate_contents

    contents = locate_contents(args.hdd or args.project / "2026101300")
    music = contents / "data/music"
    output = args.output.resolve()
    original_music = music.resolve()
    if output.is_relative_to(original_music) or (args.directory and (output / "music").resolve().is_relative_to(original_music)):
        parser.error("Choose an output directory outside the original HDD music directory.")
    requested = set(args.songs or ())
    if args.song_catalog:
        directories, found = incremental_songs(music, args.song_catalog, requested)
    else:
        found = set()
        directories = {}
        for directory in sorted(music.iterdir()):
            prefix, sep, _ = directory.name.partition("_")
            if not sep or not prefix.isascii() or not prefix.isdecimal() or not directory.is_dir():
                continue
            song_id = int(prefix)
            if requested and song_id not in requested:
                continue
            charts = {p for p in directory.iterdir() if p.is_file() and p.suffix.lower() == ".vox"}
            if charts:
                directories[directory] = charts
                found.add(song_id)
    if missing := requested - found:
        reason = "without a playable addition in the baseline catalog" if args.song_catalog else "without a local VOX directory"
        print(f"Skipped song IDs {reason}: {sorted(missing)}", flush=True)

    if args.directory:
        output.mkdir(parents=True, exist_ok=True)
        build_songs(output, directories, True)
        return

    with delivery_directory(output) as stage:
        names, totals, count = build_songs(stage, directories, False)
        if args.song_catalog or args.songs:
            return

        runtime = args.project / "development/android-native"
        builtin = runtime / "src/main/assets"
        reference = runtime / "assets-reference"
        external = args.project / "development/download-content"
        crew_name, crew_count = None, 0
        if all((root / file).is_file() for root in (external, builtin)
               for file in ("crew/catalog.json", "crew/voice/index.json")):
            crew_name, crew_count = build_crew(stage, external, builtin, reference)
        elif args.crew_archive:
            crew_name, crew_count = copy_crew_archive(args.crew_archive, stage)
        else:
            print("Skipped crew ZIP since the local crew inputs are unavailable.", flush=True)

        report = {"songs": count, "song_file_counts": dict(totals), "song_archives": names,
                  "crew_archive": crew_name, "crew_files": crew_count}
        (stage / "s3v-report.json").write_bytes(encoded(report))
        print(json.dumps(report, ensure_ascii=False), flush=True)


if __name__ == "__main__":
    main()
