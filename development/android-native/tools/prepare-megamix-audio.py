"""Export NABLA Battle routes, tempo boundaries and the common 32-beat cue bank."""
import argparse
from bisect import bisect_right, bisect_left
import json
from pathlib import Path
import shutil
from xml.etree import ElementTree


def cards(group):
    # 0x1801a9228..1a969d. Earlier songs build cards by following linked
    # phrases. Their labels need not contain Intro, Sabi or Ending.
    parts = {p.findtext("meta/name"): p for p in group.findall("phrase")}
    positions = {name: i for i, name in enumerate(parts)}
    flags = {p: int(p.findtext("attributes/value") or 0) for p in parts.values()}
    candidates = []
    for p, mask in flags.items():
        if not mask & 0x4c01:
            continue
        kind = 2 if mask & 1 else 3
        path = [p]
        for side, stop, index in (("previous", 0x480, 0), ("next", 0xb00, -1)):
            while not flags[path[index]] & stop:
                neighbor = parts.get(path[index].findtext("link/" + side))
                if neighbor is None:
                    if side == "next":
                        kind = 1
                    break
                if neighbor in path:
                    raise ValueError(f"Cyclic Battle phrase in {group.tag}")
                path.insert(0 if index == 0 else len(path), neighbor)
            if index == 0 and flags[path[0]] & 0x400:
                kind = 0
            if index == -1 and flags[path[-1]] & 0x800:
                kind = 1
        candidates.append((positions[path[0].findtext("meta/name")], kind, path))
    result = [[], [], [], []]
    seen = set()
    for start, kind, path in sorted(candidates, key=lambda c: c[:2]):
        if start not in seen:
            seen.add(start)
            result[(0, 3, 1, 2)[kind]].append(path)  # 0x1805314b9
    return result


def segments(group, tempo):
    # 0x1801a75e0 and 0x18051d750. Bars follow the current numerator,
    # while margin values are already beats, including fractional beats.
    bars, beats, times, meters, lengths, bpms = [], [], [], [], [], []
    beat = time = 0.0
    for row in tempo.findall("tempo"):
        bar = float(row.findtext("measure_timing"))
        if bars:
            delta = (bar - bars[-1]) * meters[-1]
            beat += delta
            time += delta * lengths[-1]
        bpm = float(row.findtext("bpm"))
        bars.append(bar)
        beats.append(beat)
        times.append(time)
        meters.append(int(row.findtext("num")))
        lengths.append(240000 / int(row.findtext("denominator")) / bpm)
        bpms.append(bpm)

    def to_beat(bar):
        i = bisect_right(bars, bar) - 1
        return beats[i] + (bar - bars[i]) * meters[i]

    def ms(b):
        i = max(0, bisect_right(beats, b) - 1)
        return times[i] + (b - beats[i]) * lengths[i]

    def segment(row):
        start = float(row.findtext("meta/start"))
        end = start + float(row.findtext("meta/length"))
        pre = float(row.findtext("meta/preMargin"))
        post = float(row.findtext("meta/postMargin"))
        a, b = to_beat(start), to_beat(end)
        first, last = bisect_right(bars, start) - 1, bisect_left(bars, end) - 1
        if first < 0 or b <= a or int(row.findtext("meta/wave")) != 0:
            raise ValueError(f"Invalid Battle segment {group.tag}/{row.findtext('meta/name')}")
        return dict(startBar=start, endBar=end, sourceStartMs=ms(a), sourceEndMs=ms(b),
                    beats=b - a, pre=pre, post=post, preMs=ms(a + pre) - ms(a),
                    postMs=ms(b + post) - ms(b), firstBpm=bpms[first], lastBpm=bpms[last],
                    firstBeatMs=lengths[first], lastBeatMs=lengths[last],
                    flags=int(row.findtext("attributes2/value") or 0))

    return [[[segment(p) for p in part] for part in kind] for kind in cards(group)]


def prepare(game, assets):
    waves = game / "sound/automa/waves"
    db = ElementTree.fromstring((waves / "wave_info_megamix_20260915.xml").read_bytes().decode("cp932"))
    mdb = {int(m.findtext("meta/music_id")): m for m in db.findall("mdb/music")}
    library = json.loads((assets / "songs/library.json").read_bytes())
    definitions = []
    count = 0
    for song in library:
        entry = mdb.get(song["id"])
        if entry is None:
            continue
        groups = db.findall("phrases/" + entry.findtext("name"))
        tempos = {int(t.findtext("notediff")): t
                  for t in db.findall("tempos/original_" + entry.findtext("meta/path"))}
        # 0x18053fa80. Phrase notediff is a mask. Tempo notediff is a zero-based slot.
        variants = {}
        for chart in song["charts"]:
            i = chart["slot"] - 1
            group = next((p for p in groups if int(p.findtext("notediff")) & (1 << i)), None)
            if group is None:
                continue
            key = (group, tempos.get(i, tempos[0]))
            variants[key] = variants.get(key, 0) | (1 << i)
            count += 1
        for key, mask in variants.items():
            routes = segments(*key)
            if not (routes[0] and routes[1] and routes[3] and len(routes[1]) + len(routes[2]) >= 2):
                raise ValueError(f"Incomplete Battle cards for song {song['id']}")
            definitions.append(dict(id=song["id"], mask=mask, cards=routes))

    # 0x180407382, 40d2c0, 40d4d0, 40d6e0. Both halves use the same sorted index.
    bank = mdb[99004]
    bpm = float(bank.findtext("meta/bpm"))
    halves = [[], []]
    for p in db.findall("phrases/" + bank.findtext("name") + "/phrase"):
        if float(p.findtext("meta/length")) * 4 != 16:
            continue
        flags = int(p.findtext("attributes2/value"))
        for half, bit in zip(halves, (2, 1)):
            if flags & bit:
                half.append((int(p.findtext("part/index")),
                             (float(p.findtext("meta/start")) - 1) * 4,
                             float(p.findtext("meta/postMargin"))))
    pairs = []
    for a, b in zip(sorted(halves[0]), sorted(halves[1]), strict=True):
        if a[1] + 16 != b[1] or a[2] != 0:
            raise ValueError(f"Unexpected Battle loop pair {a[0]}/{b[0]}")
        pairs.append(dict(startMs=a[1] * 60000 / bpm, post=b[2]))
    if len(pairs) != 22:
        raise ValueError("Expected 22 Battle loop pairs")
    out = assets / "songs/megamix"
    out.mkdir(parents=True, exist_ok=True)
    folder = bank.findtext("meta/path")
    shutil.copyfile(waves / folder / f"{folder}_0.s3v", out / "loops.s3v")
    index = dict(bpm=bpm, pairs=pairs, definitions=definitions)
    (out / "segments.json").write_text(json.dumps(index, separators=(",", ":")), encoding="utf-8")
    print(f"{len({d['id'] for d in definitions})} songs, {count} charts, "
          f"{len(definitions)} route tables, {len(pairs)} loop pairs")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("game", type=Path)
    parser.add_argument("assets", type=Path)
    options = parser.parse_args()
    prepare(options.game, options.assets)
