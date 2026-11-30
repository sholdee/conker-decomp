#!/usr/bin/env python3
"""b3a-eventscan.py (names-rt2, B3a-timedevent): the timed events of every anim entry of every model anim table.

For each anim entry (as tools/dyntrace/animtables.py reads the tables), list its timed events (TimedEvent: f32 time,
3 pad bytes, u8 id, s32 parameter; the list ends at a time >= 900).
Output (numbers only): model, entry, anim asset, state, event index, time, id, parameter. Never commit it.
usage: b3a-eventscan.py [--rom baserom.us.z64] [ids...]   (no ids: all events)
# run: python3 -I tools/dyntrace/names-rt2/b3a-eventscan.py > OUT/events_all.tsv
# run: python3 -I tools/dyntrace/names-rt2/b3a-eventscan.py 129 131 153 164   (the events of timed events 129, 131, 153, 164)
"""
import argparse
import importlib.util
import re
import struct
from pathlib import Path

spec = importlib.util.spec_from_file_location("animtables", str(Path(__file__).resolve().parents[1] / "animtables.py"))
at = importlib.util.module_from_spec(spec)
spec.loader.exec_module(at)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--rom", default=str(at.REPO / "baserom.us.z64"))
    ap.add_argument("ids", nargs="*")
    args = ap.parse_args()
    root = None
    for line in (at.REPO / "conker/symbol_addrs.us.txt").read_text().splitlines():
        m = re.match(r"\s*assets_offsets_table_ROM_START\s*=\s*(0x[0-9A-Fa-f]+)", line)
        if m:
            root = int(m.group(1), 16)
    rom = at.Rom(args.rom, root)
    leader = {}
    for row in at.groups():
        for m in row:
            leader.setdefault(m, row[0])
    want = set(int(x, 0) for x in args.ids)
    print("model\tentry\tasset\tstate\tidx\ttime\tid\tparam")
    for mid in range(187):
        if leader.get(mid, mid) != mid:
            continue
        d = rom.load(15, mid)
        if not d or len(d) < 24:
            continue
        i = 0
        while 16 + i * 8 + 8 <= len(d):
            asset, state, off = struct.unpack_from(">HHi", d, 16 + i * 8)
            if asset == 999:
                break
            if off:
                p = 16 + off
                k = 0
                while p + 12 <= len(d) and k < 200:
                    t, = struct.unpack_from(">f", d, p)
                    eid = d[p + 7]
                    prm, = struct.unpack_from(">i", d, p + 8)
                    if t >= 900 or t != t:
                        break
                    if not want or eid in want:
                        print("0x%02X\t%d\t%d\t%d\t%d\t%g\t%d\t0x%X" % (mid, i, asset, state, k, t, eid, prm & 0xFFFFFFFF))
                    p += 12
                    k += 1
            i += 1


if __name__ == "__main__":
    main()
