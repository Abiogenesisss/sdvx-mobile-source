"""Focused regressions for HDD judgment extraction and interrupted pack publication."""
from contextlib import redirect_stdout
from importlib import import_module
import io
import json
from pathlib import Path
import struct
import sys
from tempfile import TemporaryDirectory
import unittest
from unittest.mock import patch
from zipfile import ZipFile

from judgment_windows import WINDOWS, read_judgment_tables, validate_judgment_tables

packs = import_module("build-incremental-packs")


VOX = b"""#FORMAT VERSION
13
#END
#BEAT INFO
001,01,00 4 4
#END
#BPM INFO
001,01,00 150
#END
#TRACK3
002,01,00 0 0
#END
#END POSITION
003,01,00
#END
"""


class JudgmentTests(unittest.TestCase):
    def test_bad_boundaries_and_cached_tables(self):
        last = max(offset for entries in WINDOWS.values() for offset, _, _ in entries if offset is not None)
        dll = bytearray(last + 4)
        for layout in WINDOWS.values():
            for offset, _, ms in layout:
                if offset is not None:
                    struct.pack_into("<f", dll, offset, ms / 1000)
        tables = read_judgment_tables(dll)
        with self.assertRaisesRegex(ValueError, "Missing chip"):
            read_judgment_tables(dll[:-1])
        # These finite replacements preserve ascending order in their own tables.
        for name, i, wrong in (("chip", 0, -30.0), ("hold_narrow", 0, 0.012),
                               ("laser_slam", 0, -1e-30), ("chip", 6, 0.06),
                               ("chip", 7, float("inf")), ("chip", 7, float("nan"))):
            with self.subTest(name=name, i=i, wrong=wrong):
                offset = WINDOWS[name][i][0]
                previous = dll[offset:offset+4]
                struct.pack_into("<f", dll, offset, wrong)
                with self.assertRaisesRegex(ValueError, name):
                    read_judgment_tables(dll)
                dll[offset:offset+4] = previous
        tables["chip"][4]["from_seconds"] = 0.0001
        with self.assertRaisesRegex(ValueError, "chip"):
            validate_judgment_tables(tables)


class DeliveryTests(unittest.TestCase):
    def test_interruption_and_retry(self):
        with TemporaryDirectory() as tmp:
            root = Path(tmp)
            hdd = root / "contents"
            (hdd / "modules").mkdir(parents=True)
            (hdd / "modules/soundvoltex.dll").touch()
            (hdd / "data/others").mkdir(parents=True)
            (hdd / "data/others/music_db.xml").touch()
            folder = "0001_test"
            music = hdd / "data/music" / folder
            music.mkdir(parents=True)
            chart, song, jacket = "0001_test_1n.vox", "0001_test.s3v", "jk_0001_1.png"
            for name in (chart, song, jacket):
                (music / name).write_bytes(b"old")
            (music / chart).write_bytes(VOX)
            apk = root / "base.apk"
            catalog = [{"id": 1, "folder": folder, "music": song, "charts": [
                {"slot": 1, "bundled": False, "chart": chart, "jacket": jacket}]}]
            with ZipFile(apk, "w") as archive:
                archive.writestr("assets/songs/library.json", json.dumps(catalog))
            output = root / "published"
            args = ["packs", "--hdd", str(hdd), "--apk", str(apk), "--output", str(output)]
            def run():
                with patch.object(sys, "argv", [*args, "--part", "music"]), redirect_stdout(io.StringIO()):
                    packs.main()
            def music_in_release(directory):
                index = json.loads((directory / "music/index.json").read_bytes())
                item, = index["archives"]
                path = directory / "music" / item["file"]
                self.assertEqual(path.stat().st_size, item["bytes"])
                with ZipFile(path) as archive:
                    return archive.read(f"music/{folder}/{song}")
            def current():
                return output / json.loads((output / "latest.json").read_bytes())["directory"]

            run()
            first = current()
            (music / song).write_bytes(b"new audio")
            # Simulate a failed second category after the first has already finished.
            with patch.object(sys, "argv", args), patch.dict(sys.modules, {"imageio_ffmpeg": unittest.mock.Mock()}), \
                    patch.object(packs.subprocess, "run", side_effect=KeyboardInterrupt), \
                    redirect_stdout(io.StringIO()), self.assertRaises(KeyboardInterrupt):
                packs.main()
            self.assertEqual(current(), first)
            self.assertEqual(list(output.glob("release-*")), [first])
            self.assertEqual(music_in_release(first), b"old")

            replace = Path.replace
            def interrupt_at_switch(src, dst):
                if dst == output / "latest.json":
                    raise KeyboardInterrupt
                return replace(src, dst)
            with patch.object(Path, "replace", interrupt_at_switch), self.assertRaises(KeyboardInterrupt):
                run()
            self.assertEqual(current(), first)
            self.assertEqual(music_in_release(first), b"old")
            run()
            self.assertNotEqual(current(), first)
            self.assertEqual(music_in_release(current()), b"new audio")
            self.assertEqual(music_in_release(first), b"old")


class PackInputTests(unittest.TestCase):
    def setUp(self):
        tmp = TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)
        self.hdd = self.root / "contents"
        for sub in ("modules", "data/others", "data/music"):
            (self.hdd / sub).mkdir(parents=True)
        (self.hdd / "modules/soundvoltex.dll").touch()
        (self.hdd / "data/others/music_db.xml").touch()
        self.out = self.root / "published"
        self.enterContext(patch.object(sys, "path", [str(packs.NATIVE_TOOLS), *sys.path]))
        self.packer = import_module("pack-download-content")

    def run_export(self, *args):
        argv = ["export", str(self.root), str(self.out), "--hdd", str(self.hdd), *map(str, args)]
        with patch.object(sys, "argv", argv), redirect_stdout(io.StringIO()):
            self.packer.main()
        pointer = self.out / "latest.json"
        if pointer.is_file():
            return self.out / json.loads(pointer.read_bytes())["directory"]

    def test_mixed_valid_and_invalid_charts(self):
        catalog = []
        for song_id in (1, 2):
            folder = f"{song_id:04}_test"
            directory = self.hdd / "data/music" / folder
            directory.mkdir()
            song = {"id": song_id, "folder": folder, "music": "music.s3v", "charts": []}
            (directory / "music.s3v").touch()
            (directory / "jacket.png").touch()
            for i, data in enumerate((VOX, b"damaged", VOX.replace(b"150", b"NaN"),
                                      VOX.rsplit(b"#END", 1)[0], VOX.replace(b"002,01,00 0 0", b"")), 1):
                # For song 2 only the broken charts qualify as external additions.
                song["charts"].append({"slot": i, "chart": f"{i}.vox", "jacket": "jacket.png",
                                       "bundled": song_id == 2 and i == 1})
                (directory / f"{i}.vox").write_bytes(data)
            catalog.append(song)
        apk = self.root / "base.apk"
        with ZipFile(apk, "w") as archive:
            archive.writestr("assets/songs/library.json", json.dumps(catalog))
        with patch.object(sys, "argv", ["packs", "--apk", str(apk), "--hdd", str(self.hdd),
                                        "--output", str(self.out), "--part", "music"]), redirect_stdout(io.StringIO()):
            packs.main()
        release = self.out / json.loads((self.out / "latest.json").read_bytes())["directory"]
        item, = json.loads((release / "music/index.json").read_bytes())["archives"]
        self.assertEqual(item["song_ids"], [1])
        with ZipFile(release / "music" / item["file"]) as archive:
            charts = [p for p in archive.namelist() if p.endswith(".vox")]
            self.assertEqual(charts, ["music/0001_test/1.vox"])
            self.assertEqual(archive.read(charts[0]), VOX)
            self.assertIn("music/0001_test/music.s3v", archive.namelist())
        stale = self.out / "music/0001_test/2.vox"
        stale.parent.mkdir(parents=True)
        stale.write_bytes(b"old broken export")
        self.run_export("--directory", "--songs", 1)
        self.assertFalse(stale.exists())
        self.assertEqual((stale.parent / "1.vox").read_bytes(), VOX)

    def test_current_crew_wins_and_missing_inputs_do_not_reuse_history(self):
        builtin = self.root / "development/android-native/src/main/assets/crew"
        external = self.root / "development/download-content/crew"
        for folder in (builtin, external):
            (folder / "voice").mkdir(parents=True)
            (folder / "voice/index.json").write_text("{}")
        portrait = "crew/p.png"
        (builtin / "catalog.json").write_text(json.dumps({"crews": [{"id": 7, "style": 0, "bundled": False}]}))
        (external / "catalog.json").write_text(json.dumps({"actors": [], "crews": [
            {"id": 7, "style": 0, "actors": [], "portrait": portrait, "voice": ""}]}))
        image = external / "p.png"
        image.write_bytes(b"old")
        first = self.run_export()
        name = "SDVX-extra-crew.zip"
        legacy = self.out / name
        with ZipFile(legacy, "w") as archive:
            archive.writestr("crew/catalog.json", '{"crews":[],"actors":[]}')
            archive.writestr("crew/voice/index.json", '{}')
        image.write_bytes(b"new")
        second = self.run_export("--crew-archive", legacy)
        with ZipFile(first / name) as old, ZipFile(second / name) as new:
            self.assertEqual(old.read(portrait), b"old")
            self.assertEqual(new.read(portrait), b"new")
        image.unlink()
        with self.assertRaises(FileNotFoundError):
            self.run_export("--crew-archive", legacy)
        self.assertEqual(json.loads((self.out / "latest.json").read_bytes())["directory"], second.name)
        image.write_bytes(b"new")
        (builtin / "catalog.json").write_text(json.dumps({"crews": [{"id": 7, "style": 0, "bundled": True}]}))
        changed_base = self.run_export()
        with ZipFile(changed_base / name) as archive:
            self.assertEqual(json.loads(archive.read("crew/catalog.json"))["crews"], [])
        (external / "catalog.json").unlink()
        missing = self.run_export()
        self.assertFalse((missing / name).exists())
        self.assertIsNone(json.loads((missing / "s3v-report.json").read_bytes())["crew_archive"])
        explicit = self.run_export("--crew-archive", legacy)
        with ZipFile(explicit / name) as new, ZipFile(legacy) as old:
            self.assertEqual(new.read(".nomedia"), b"")
            self.assertNotIn(".nomedia", old.namelist())


if __name__ == "__main__":
    unittest.main()
