#!/usr/bin/env python3
"""census.py OUT SCENARIO...: the actor census of a dyntrace --census or --focus run (runtime.c, dyn_frame).

Writes OUT/census/ (all files hold game data: never commit them):
  seen.tsv         per run, each distinct (level, Actor.type, character_type) that was live in any frame: the
                   frames it was seen in (a frame counts once, however many slots hold it), first and last frame,
                   and the unique_id, slot, baseCharacterType, drawtype and position when it was first seen
  transitions.tsv  each change of a slot's Actor.type or character_type (probe tag 252), with the frame
  live.tsv         the live actors when the run stopped (movement_obj in the RAM dump)
  spawns.tsv       the spawn records (gSpawnRecords) of the level the run ended in: model id, Actor.type at the
                   spawn, unique_id, position
  spawnpoints.tsv  the number of spawn points (gSpawnPointCount) of the level the run ended in (the L<n>s<m>
                   scenarios that exist)
  focus.tsv        --focus: the focus events (tag 251) and the screenshots, renamed in focus/ as
                   <scenario>_ct<type>_v<view>_<shown|hidden>.png, plus focus/<...>_diff.png: the hidden frame
                   with the pixels that changed when the actor was left out marked in red
Addresses come from the instrumented build's map (OUT/tree/conker/build/conker.us.map).
"""
import shutil
import struct
import sys
import zlib
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from report import level_name  # noqa: E402

ACTOR_SIZE = 0x32C
TAG_CAP = 3000  # DYN_TAG_CAP in runtime.c: events per probe tag
SYMS = ("movement_obj", "level", "gSpawnRecords", "gSpawnRecordCount", "gSpawnPoints", "gSpawnPointCount",
        "gPlayerCount")
EVENTS = {1: "found", 2: "moved player to spawn record", 3: "not found", 4: "shot", 5: "shot hidden",
          6: "target lost"}


def symbols(out):
    addr = {}
    for line in (out / "tree/conker/build/conker.us.map").read_text().splitlines():
        p = line.split()
        if len(p) == 2 and p[1] in SYMS and p[0].startswith("0x"):
            addr[p[1]] = int(p[0], 16)
    return addr


class Ram:
    def __init__(self, data, base):
        self.d = data
        self.base = base

    def get(self, fmt, a):
        o = a - self.base
        return struct.unpack_from(">" + fmt, self.d, o)

    def ok(self, a):
        return self.base <= a < self.base + len(self.d)


def f32(w):
    return struct.unpack(">f", struct.pack(">I", w))[0]


def load_ppm(path):
    data = path.read_bytes()
    head, rest = data.split(b"\n", 1)
    _, w, h, _ = head.split()
    return int(w), int(h), rest


def write_png(path, w, h, rgb):
    raw = b"".join(b"\0" + rgb[y * w * 3:(y + 1) * w * 3] for y in range(h))

    def chunk(t, d):
        return struct.pack(">I", len(d)) + t + d + struct.pack(">I", zlib.crc32(t + d) & 0xFFFFFFFF)
    path.write_bytes(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0))
                     + chunk(b"IDAT", zlib.compress(raw, 9)) + chunk(b"IEND", b""))


def diff(shown, hidden, out):
    """Marks in red the pixels of the hidden frame that differ from the shown frame; returns the share of
    changed pixels and their bounding box."""
    w, h, a = load_ppm(shown)
    w2, h2, b = load_ppm(hidden)
    if (w, h) != (w2, h2):
        return "size differs"
    img = bytearray(b)
    n = 0
    box = [w, h, -1, -1]
    for i in range(0, w * h * 3, 3):
        if max(abs(a[i] - b[i]), abs(a[i + 1] - b[i + 1]), abs(a[i + 2] - b[i + 2])) > 40:
            n += 1
            x, y = (i // 3) % w, (i // 3) // w
            box = [min(box[0], x), min(box[1], y), max(box[2], x), max(box[3], y)]
            img[i], img[i + 1], img[i + 2] = 255, 0, 0
    write_png(out, w, h, bytes(img))
    return "%.1f%% changed, box %d,%d-%d,%d" % (100.0 * n / (w * h), *box) if n else "no change"


def main():
    out = Path(sys.argv[1])
    scen = sys.argv[2:]
    addr = symbols(out)
    cdir = out / "census"
    if cdir.exists():
        shutil.rmtree(cdir)
    (cdir / "focus").mkdir(parents=True)
    events = {}
    for line in (out / "events.tsv").read_text().splitlines()[1:]:
        if line.startswith("#"):
            continue
        p = line.split("\t")
        events.setdefault(p[0], []).append(p)
    seen = open(cdir / "seen.tsv", "w")
    seen.write("scenario\tlevel\tlevel_name\tactor_type\tcharacter_type\tframes\tfirst_frame\tlast_frame\t"
               "unique_id\tslot\tbase_character_type\tdrawtype\tx\ty\tz\n")
    trans = open(cdir / "transitions.tsv", "w")
    trans.write("scenario\tframe\tlevel\tslot\told_type\told_character_type\tnew_type\tnew_character_type\t"
                "unique_id\n")
    live = open(cdir / "live.tsv", "w")
    live.write("scenario\tlevel\tslot\tactor_type\tcharacter_type\tbase_character_type\tdrawtype\tunique_id\t"
               "active\tplayernumber\tx\ty\tz\n")
    spawns = open(cdir / "spawns.tsv", "w")
    spawns.write("scenario\tlevel\tindex\tmodel\tactor_type\tunique_id\tflags\tremoved\tx\ty\tz\tpart_set\n")
    points = open(cdir / "spawnpoints.tsv", "w")
    points.write("scenario\tlevel_at_end\tlevel_name\tspawn_points\n")
    focus = open(cdir / "focus.tsv", "w")
    focus.write("scenario\tframe\tlevel\tcharacter_type\tevent\tview\tslot\tdetail\tfile\n")
    for s in scen:
        run = out / "runs" / s
        if not (run / "trace.bin").exists() or not (run / "ram.bin").exists():
            continue
        tr = Ram(run.joinpath("trace.bin").read_bytes(), 0x80400000)
        ram = Ram(run.joinpath("ram.bin").read_bytes(), 0x80000000)
        n, dropped = tr.get("II", 0x80400090)
        for i in range(min(n, 1024)):
            e = tr.get("8I", 0x80422000 + i * 32)
            lv, ty, ct = e[0] >> 24, (e[0] >> 8) & 0xFFFF, e[0] & 0xFF
            seen.write("%s\t%d\t%s\t%d\t0x%02X\t%d\t%d\t%d\t%d\t%d\t0x%02X\t%d\t%.0f\t%.0f\t%.0f\n" % (
                s, lv, level_name(lv), ty, ct, e[1], e[2], e[3], e[4] & 0xFF, (e[4] >> 8) & 0xFF,
                (e[4] >> 16) & 0xFF, e[4] >> 24, f32(e[5]), f32(e[6]), f32(e[7])))
        if dropped:
            seen.write("# %s: %d census entries dropped (table full)\n" % (s, dropped))
        if tr.get("I", 0x80400400 + 252 * 4)[0] >= TAG_CAP:
            msg = "# %s: the slot changes reached the cap of %d events; later changes are missing\n" % (s, TAG_CAP)
            trans.write(msg)
            sys.stderr.write("census: warning: " + msg[2:])
        for p in events.get(s, []):
            if p[5] == "252":
                old, new = int(p[7]) & 0xFFFFFFFF, int(p[8]) & 0xFFFFFFFF
                trans.write("%s\t%s\t%s\t%s\t%d\t0x%02X\t%d\t0x%02X\t%s\n" % (
                    s, p[3], p[4], p[6], old >> 8, old & 0xFF, new >> 8, new & 0xFF, p[9]))
        lv = ram.get("i", addr["level"])[0]
        for i in range(26):
            a = addr["movement_obj"] + i * ACTOR_SIZE
            ty = ram.get("i", a)[0]
            if ty == 0:
                continue
            ct, dt, base = ram.get("BBB", a + 4)
            x, y, z = ram.get("fff", a + 0x14)
            uid = ram.get("B", a + 0x3B)[0]
            pn = ram.get("B", a + 0x127)[0]
            act = ram.get("B", a + 0x2FA)[0]
            live.write("%s\t%d\t%d\t%d\t0x%02X\t0x%02X\t%d\t%d\t%d\t%d\t%.0f\t%.0f\t%.0f\n" % (
                s, lv, i, ty, ct, base, dt, uid, act, pn, x, y, z))
        rec, cnt = ram.get("I", addr["gSpawnRecords"])[0], ram.get("B", addr["gSpawnRecordCount"])[0]
        if ram.ok(rec):
            for i in range(cnt):
                a = rec + i * 0x30
                flags, removed, state, model = ram.get("HBBB", a)
                x, y, z = ram.get("hhh", a + 6)
                uid, part = ram.get("BB", a + 0x28)
                spawns.write("%s\t%d\t%d\t0x%02X\t%d\t%d\t0x%04X\t%d\t%d\t%d\t%d\t%d\n" % (
                    s, lv, i, model, state, uid, flags, removed, x, y, z, part))
        sp = ram.get("i", addr["gSpawnPointCount"])[0] if ram.ok(ram.get("I", addr["gSpawnPoints"])[0]) else 0
        points.write("%s\t%d\t%s\t%d\n" % (s, lv, level_name(lv), sp))
        # the focus shots: shots.tsv (m64run.py) gives the frame, label and files of each
        shots = {}
        if (run / "shots.tsv").exists():
            for line in (run / "shots.tsv").read_text().splitlines():
                fr, label, png, raw = line.split("\t")
                shots[int(fr)] = (int(label, 16), png, raw)
        names = {}
        for fr, (label, png, raw) in sorted(shots.items()):
            if label >> 24 == 0x47:  # a --gallery shot (tally.py)
                continue
            ct, view, hidden = label >> 16, (label >> 8) & 0xFF, label & 0xFF
            name = "%s_ct%02X_v%d_%s" % (s, ct, view, "hidden" if hidden else "shown")
            names[(ct, view, hidden)] = (name, fr, raw)
            if (run / png).exists():
                shutil.copy(run / png, cdir / "focus" / (name + ".png"))
        for p in events.get(s, []):
            if p[5] != "251":
                continue
            ct, code, c, d = int(p[6]), int(p[7]), int(p[8]), int(p[9])
            view = slot = detail = fname = ""
            if code == 1:
                slot, detail = c & 0xFF, "unique_id %d, Actor.type %d" % (c >> 8, d)
            elif code == 2:
                how = {2: ", put back (was removed)", 3: ", borrowed (its model id set to the type)"}
                detail = "spawn record %d, unique_id %d%s" % (c, d & 0xFF, how.get(d >> 8, ""))
            elif code in (4, 5):
                view, slot = c & 0xFF, c >> 8
                key = (ct, view, code - 4)
                if key in names:
                    fname = "focus/%s.png" % names[key][0]
                    if code == 5 and (ct, view, 0) in names:
                        shown, hid = names[(ct, view, 0)][2], names[key][2]
                        if (run / shown).exists() and (run / hid).exists():
                            detail = diff(run / shown, run / hid, cdir / "focus" / ("%s_diff.png" % names[key][0]))
                            fname += ",focus/%s_diff.png" % names[key][0]
            elif code == 6:
                slot, view = c, d
            focus.write("%s\t%s\t%s\t0x%02X\t%s\t%s\t%s\t%s\t%s\n" % (
                s, p[3], p[4], ct, EVENTS.get(code, str(code)), view, slot, detail, fname))
    for f in (seen, trans, live, spawns, points, focus):
        f.close()
    print("census: %s" % cdir)


if __name__ == "__main__":
    main()
