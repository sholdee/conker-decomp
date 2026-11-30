#!/usr/bin/env python3
"""animtables.py: which models use each anim-state proc (gAnimStateProcs), read from the ROM's anim tables.

  animtables.py [--rom baserom.us.z64] [--entries FILE] > OUT.tsv
  example: tools/dyntrace/animtables.py --entries build/animentries.tsv > build/animstates.tsv

No emulator run is needed. Each model's anim table is a ROM asset (rom_loadPath(&size, 2, 15, leader) in
model_loadAnimTable): a 16-byte AnimHeader, then 8-byte entries (u16 anim asset, u16 anim-state index, s32 offset
of its timed events) up to the entry 999. Models of one gModelAnimGroups row share the table of the row's first
model (model_getAnimGroupLeader). actor_startAnimState sets the playback callback to
gAnimStateProcs[entry state]; the callback runs when the anim ends.

The script reads the ROM table root (symbol_addrs.us.txt), the groups (modelload.c), the proc table and the proc
bodies (timedevent.c) from the tree, so it follows renames. Output, one row per gAnimStateProcs index: the proc,
the anim it starts (the first constant actor_playAnim/event_playAnim argument in its body, or "next" for
animseq + 1), the models whose tables use it (leader:members), and the anim entries. --entries also writes
every entry (model, entry, anim asset, state, proc).
The output holds numbers only (model ids, entry indexes, state indexes); never commit ROM data.
"""
import argparse
import re
import struct
import sys
import zlib
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
SRC = REPO / "conker/src"


class Rom:
    def __init__(self, path, root):
        self.d = Path(path).read_bytes()
        self.root = root

    def load(self, *path):
        """rom_loadPath: follow the table indices from the root, then load (and inflate) the data."""
        addr, info = self.root, 1
        for i in path:
            if info & 0xFFFFFFF == 0:
                return None
            off, info = struct.unpack_from(">iI", self.d, addr + i * 8)
            addr += off
        if info & 0xFFFFFFF == 0:
            return None
        raw = self.d[addr:addr + (((info & 0xFFFFFFF) + 1) & ~1)]
        if (info & 0x70000000) == 0x10000000:  # Rare zip: a 4-byte size, then raw deflate
            return zlib.decompressobj(wbits=-15).decompress(raw[4:])
        return raw


def c_array(text, name):
    m = re.search(r"\b%s\s*\[\s*\d*\s*\][^=;\n]*=\s*\{(.*?)\};" % re.escape(name), text, re.S)
    if not m:
        sys.exit("animtables: no initializer for %s" % name)
    return [x.strip() for x in re.sub(r"/\*.*?\*/|//[^\n]*", "", m.group(1), flags=re.S).split(",") if x.strip()]


def model_ids():
    """The values of enum CharacterType (include/structs.h): the groups name their models MODEL_..."""
    text = (REPO / "conker/include/structs.h").read_text()
    return {m.group(1): int(m.group(2), 0) for m in re.finditer(r"\b(MODEL_\w+)\s*=\s*(0x[0-9A-Fa-f]+|\d+)", text)}


def groups():
    text = (SRC / "game/Model/ModelLoad/modelload.c").read_text()
    ids = model_ids()
    rows = [[ids[x] if x in ids else int(x, 0) for x in c_array(text, name)] for name in c_array(text, "gModelAnimGroups")]
    sizes = [int(x, 0) for x in c_array(text, "gModelAnimGroupSizes")]
    return [r[:n] for r, n in zip(rows, sizes)]


def procs():
    text = (SRC / "game/Event/TimedEvent/timedevent.c").read_text()
    table = c_array(text, "gAnimStateProcs")
    starts = {}
    for name in set(table):
        m = re.search(r"\n[^\n;]*\b%s\(void\)\s*\{(.*?)\n\}" % re.escape(name), text, re.S)
        if not m:
            continue
        body = m.group(1)
        anims = re.findall(r"\b(?:actor_playAnim\(gCurrentActor,|event_playAnim\()\s*([\w>.-]+(?: \+ 1)?)", body)
        found = []
        for a in anims:
            if re.fullmatch(r"0x[0-9A-Fa-f]+|\d+", a):
                found.append(str(int(a, 0)))
            elif a.endswith("animseq.uh + 1"):
                found.append("next")
            else:  # a local: the constants assigned to it
                found += [str(int(v, 0)) for v in re.findall(r"\b%s = (0x[0-9A-Fa-f]+|\d+);" % re.escape(a), body)]
        calls = re.findall(r"\b((?:event|anim|actor)_\w+)\(", body)
        starts[name] = ",".join(dict.fromkeys(found)) or ("calls " + ",".join(dict.fromkeys(calls)) if calls else "-")
    return table, starts


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--rom", default=str(REPO / "baserom.us.z64"))
    ap.add_argument("--entries", help="also write every anim entry to this file")
    a = ap.parse_args()
    if a.entries:  # like dyntrace.sh --out: inside the repository only under build/ (gitignored)
        e = Path(a.entries).resolve()
        if REPO in e.parents and (REPO / "build") not in e.parents:
            sys.exit("animtables: --entries inside the repository must be under build/ (git ignores only that)")
    root = None
    for line in (REPO / "conker/symbol_addrs.us.txt").read_text().splitlines():
        m = re.match(r"\s*assets_offsets_table_ROM_START\s*=\s*(0x[0-9A-Fa-f]+)", line)
        if m:
            root = int(m.group(1), 16)
    rom = Rom(a.rom, root)
    grp = groups()
    leader = {}
    members = {}
    for row in grp:
        for m in row:
            leader.setdefault(m, row[0])
        members[row[0]] = sorted(set(row))
    table, starts = procs()
    use = {}  # state -> leader -> [entries]
    rows = []
    tables = 0
    for mid in range(187):
        if leader.get(mid, mid) != mid:
            continue  # shares its leader's table
        data = rom.load(15, mid)
        if not data or len(data) < 24:
            continue
        tables += 1
        i = 0
        while 16 + i * 8 + 8 <= len(data):
            asset, state, off = struct.unpack_from(">HHi", data, 16 + i * 8)
            if asset == 999:
                break
            use.setdefault(state, {}).setdefault(mid, []).append(i)
            rows.append((mid, i, asset, state))
            i += 1
    if a.entries:
        with open(a.entries, "w") as f:
            f.write("model\tmembers\tentry\tanim_asset\tstate\tproc\n")
            for mid, i, asset, state in rows:
                f.write("0x%02X\t%s\t%d\t%d\t%d\t%s\n" % (mid, ",".join("0x%02X" % m for m in members.get(mid, [mid])),
                                                          i, asset, state, table[state] if state < len(table) else "?"))
    states = {(mid, i): state for mid, i, _, state in rows}
    print("state\tproc\tstarts_anim\tn_tables\tmodels\tentries\tstarted_entry_state")
    for state in sorted(set(use) | set(range(len(table)))):
        proc = table[state] if state < len(table) else "(beyond the table)"
        d = use.get(state, {})
        models = " ".join("0x%02X" % m + ("(+%s)" % ",".join("0x%02X" % x for x in members[m] if x != m)
                                          if m in members else "") for m in sorted(d))
        entries = " ".join("0x%02X:%s" % (m, ",".join(map(str, v))) for m, v in sorted(d.items()))
        # the state of the entry that the proc starts, per table (the next link of the anim chain)
        nxt = []
        for m in sorted(d):
            for x in starts.get(proc, "").split(","):
                if x.isdigit() and (m, int(x)) in states:
                    nxt.append("0x%02X:%s->%s" % (m, x, table[states[(m, int(x))]]))
                elif x == "next":
                    nxt.append("0x%02X:" % m + ",".join("%d->%s" % (e + 1, table[states[(m, e + 1)]])
                                                       for e in d[m] if (m, e + 1) in states))
        print("%d\t%s\t%s\t%d\t%s\t%s\t%s" % (state, proc, starts.get(proc, "-"), len(d), models or "-",
                                              entries or "-", " ".join(nxt) or "-"))
    print("# %d anim tables (one per group leader or ungrouped model) of 187 model ids" % tables, file=sys.stderr)


if __name__ == "__main__":
    main()
