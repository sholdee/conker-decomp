#!/usr/bin/env python3
"""tally.py OUT SCENARIO...: the distinct events of a dyntrace run (dyn_logu: uNNN probe tags, --hits, --actions)
and the --gallery screenshots.

Writes OUT/tally/ (game data: never commit it):
  distinct.tsv     every distinct event of every run, undecoded: scenario, level, tag, a, b, c, d, calls, first
                   and last frame, the --input buttons held at the first frame
  hits_apply.tsv   tag 240, actor_applyHit: attack index, gHitReactionProcs handler, reaction, attacker, victim,
                   tables, owner, caller
  hits_source.tsv  tag 245: the move (anim and ActorCtl state) of the actor a hit comes from (owners followed)
  hits_resolve.tsv tag 241, hits_rule.tsv tag 242, hits_scripted.tsv tag 243, hits_handler.tsv tag 244
  anims.tsv        tag 230, player anims; states.tsv tag 234, the players' ActorCtl state changes
  events.tsv       tag 231, timed events; animcmds.tsv tag 232; scriptops.tsv tag 233
  footprints.tsv   tag 235; pickers.tsv tag 236
  gallery.tsv      --gallery (tag 250): per part set, whether it made a part, its screenshots, copied to
                   gallery/<scenario>_set<K>_v<view>.png (view 0, 1, 2: facing angle + 0, 90, 180 degrees;
                   set 0: the shots without a set)
Each decoded row has the run, the level, the decoded values (an actor as type/character_type with the enum names
of include/structs.h, a table entry with its function name from the tree), the number of calls and the first frame.
Rows of one table that differ only in the run are not merged: a reader can see per run what happened.
"""
import re
import shutil
import struct
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from report import Syms, level_name  # noqa: E402

UNIQ, UNIQ_N = 0x80700000, 16384
BASE = 0x80400000


def enum_names(text, enum):
    m = re.search(r"enum %s\s*\{(.*?)\};" % enum, text, re.S)
    names, v = {}, -1
    if m:
        for line in m.group(1).splitlines():
            line = line.split("//")[0].strip().rstrip(",")
            mm = re.match(r"(\w+)\s*(?:=\s*(0x[0-9A-Fa-f]+|\d+))?$", line)
            if mm:
                v = int(mm.group(2), 0) if mm.group(2) else v + 1
                names.setdefault(v, mm.group(1))
    return names


def table(src, name):
    """The entries of the function table `name` (its initializer in the tree), or []."""
    pat = re.compile(r"\b%s\s*\[[^\]]*\]\s*(?:\)\s*\([^)]*\))?\s*=\s*\{" % re.escape(name))
    for path in sorted(src.rglob("*.c")):
        text = path.read_text(errors="replace")
        m = pat.search(text)
        if m:
            body = text[m.end():text.index("};", m.end())]
            body = re.sub(r"/\*.*?\*/|//[^\n]*", "", body, flags=re.S)
            return [e.strip() for e in body.split(",") if e.strip()]
    return []


class Names:
    def __init__(self, out):
        src = out / "tree/conker/src"
        structs = (out / "tree/conker/include/structs.h").read_text(errors="replace")
        self.models = enum_names(structs, "CharacterType")
        self.types = enum_names(structs, "ActorType")
        self.tables = {t: table(src, t) for t in ("gHitReactionProcs", "gActorHitHandlers", "gTimedEventProcs",
                                                  "gAnimCommandProcs", "gObjScriptHandlers", "gAnimStateProcs")}
        self.syms = Syms(out / "syms.txt")

    def actor(self, key):
        if key == 0xFFFF:
            return "-"
        t, ct = key >> 8 & 0xFF, key & 0xFF
        return "%d/0x%02X %s %s" % (t, ct, self.types.get(t, "ACTOR_TYPE_?"), self.models.get(ct, "?"))

    def entry(self, tab, i):
        e = self.tables.get(tab, [])
        return "%s[%d] %s" % (tab, i, e[i] if 0 <= i < len(e) else "?")

    def caller(self, addr):
        return self.syms.name(addr) if addr else "-"


def u32(v):
    return v & 0xFFFFFFFF


def held(inputs, frame):
    keys = []
    for first, last, button in inputs:
        if first <= frame < last and button not in keys:
            keys.append(button)
    return "+".join(keys) or "-"


def ctxs(v):
    return "-" if v == 0xFFFF else "ctx_b=0x%02X ws=0x%02X" % (v & 0xFF, v >> 8 & 0xFF)


def decoders(n):
    """tag -> (file, header, function of (a, b, c, d) -> columns)."""
    tbl = {0: "other", 1: "default", 2: "knockback", 3: "attacker", 4: "victim"}
    return {
        240: ("hits_apply.tsv", "index\thandler\treaction\tdamage_mask\tattacker\tvictim\tbase_table\thit_table\t"
              "current\towner\tcaller",
              lambda a, b, c, d: [str(a & 0xFF), n.entry("gHitReactionProcs", a >> 8 & 0xFF),
                                  "0x%02X%s" % (a >> 16 & 0x7F, " (no handler)" if (a >> 16 & 0x7F) == 0x27 else ""),
                                  str(a >> 24 & 0xFF), n.actor(b >> 16), n.actor(b & 0xFFFF), tbl[c & 0xF],
                                  tbl.get(c >> 4 & 0xF, "?"),
                                  "victim" if c & 0x100 else "attacker" if c & 0x200 else "other",
                                  n.actor(c >> 16), n.caller(d)]),
        245: ("hits_source.tsv", "index\tbase_table\tsource\tsource_anim\tsource_state",
              lambda a, b, c, d: [str(a & 0xFF), tbl.get(a >> 8 & 0xF, "?"), n.actor(b), str(c), ctxs(d)]),
        241: ("hits_resolve.tsv", "index\tkind\thandler\ttable\tattacker\tvictim\towner\tcaller",
              lambda a, b, c, d: [str(a & 0xFF), "0x%02X" % (a >> 8 & 0x7F), n.entry("gHitReactionProcs", a >> 16 & 0xFF),
                                  tbl.get(a >> 24 & 0xF, "?"), n.actor(b >> 16), n.actor(b & 0xFFFF), n.actor(c),
                                  n.caller(d)]),
        242: ("hits_rule.tsv", "handler\tindex\tattacker\tvictim",
              lambda a, b, c, d: [n.entry("gHitReactionProcs", a & 0xFF), str(a >> 8 & 0xFF), n.actor(b >> 16),
                                  n.actor(b & 0xFFFF)]),
        243: ("hits_scripted.tsv", "flags\tindex\tvictim\tcurrent\tsource\tsource_owner\tcaller",
              lambda a, b, c, d: ["0x%X" % a, str(a & 0xFF), n.actor(b & 0xFFFF), n.actor(b >> 16), n.actor(c & 0xFFFF),
                                  n.actor(c >> 16 & 0xFFFF) if c != 0xFFFF else "-", n.caller(d)]),
        244: ("hits_handler.tsv", "handler\tactor\targ\tcaller",
              lambda a, b, c, d: [n.entry("gActorHitHandlers", a), n.actor(b), "ptr" if c else "NULL", n.caller(d)]),
        230: ("anims.tsv", "anim\tstate_proc\tplayer\tprevious_anim\tstate\tcaller",
              lambda a, b, c, d: [str(a & 0xFFFF), n.entry("gAnimStateProcs", a >> 16), n.actor(b & 0xFFFF),
                                  str(b >> 16), ctxs(c), n.caller(d)]),
        234: ("states.tsv", "slot\told\tnew\tanim",
              lambda a, b, c, d: [str(d), "%s type=%d ct=0x%02X" % (ctxs(a & 0xFFFF), a >> 16 & 0xFF, a >> 24),
                                  "%s type=%d ct=0x%02X" % (ctxs(b & 0xFFFF), b >> 16 & 0xFF, b >> 24), str(c)]),
        231: ("events.tsv", "event\tactor\tplayer\tanim\tparam",
              lambda a, b, c, d: [n.entry("gTimedEventProcs", a & 0xFF), n.actor(a >> 8 & 0xFFFF), str(a >> 24 & 1),
                                  str(b), "0x%08X" % c]),
        232: ("animcmds.tsv", "command\tactor\tanim\tcaller",
              lambda a, b, c, d: [n.entry("gAnimCommandProcs", a) if 0 <= a < 256 else "0x%X" % a, n.actor(b),
                                  str(c), n.caller(d)]),
        233: ("scriptops.tsv", "op\tactor\targs\tscript",
              lambda a, b, c, d: [n.entry("gObjScriptHandlers", a & 0xFF), n.actor(a >> 8 & 0xFFFF), "%08X" % b,
                                  str(c)]),
        235: ("footprints.tsv", "texture\tmaterial\tcurrent\tcaller",
              lambda a, b, c, d: ["0x%X" % a, "0x%X" % b, n.actor(c), n.caller(d)]),
        236: ("pickers.tsv", "picker\tcaller\tlevel_effect_kind",
              lambda a, b, c, d: ["gKindSplatTexturePickers[%d]" % a, n.caller(b), str(c)]),
    }


def main():
    out = Path(sys.argv[1])
    scen = sys.argv[2:]
    traces = {s: (out / "runs" / s / "trace.bin").read_bytes() for s in scen
              if (out / "runs" / s / "trace.bin").exists()}
    rows = []  # (scenario, level, tag, a, b, c, d, calls, first, last)
    dropped = {}
    for s, buf in traces.items():
        if len(buf) < UNIQ - BASE + UNIQ_N * 32:
            continue
        n_used, n_drop = struct.unpack_from(">II", buf, 0x804000A0 - BASE)
        if n_drop:
            dropped[s] = n_drop
        for i in range(UNIQ_N):
            e = struct.unpack_from(">8I", buf, UNIQ - BASE + 32 * i)
            if e[0] & 0x80000000:
                rows.append((s, e[0] >> 8 & 0xFF, e[0] & 0xFF) + e[1:8])
    # the tables of an earlier run in the same output directory go first
    for f in ["distinct.tsv", "gallery.tsv"] + [d[0] for d in decoders(None).values()]:
        (out / "tally" / f).unlink(missing_ok=True)
    shots = gallery(out, scen)
    if not rows and not shots:
        return
    n = Names(out)
    inputs = []
    if (out / "input.txt").exists():
        for line in (out / "input.txt").read_text().split():
            rng, button = line.split(":")
            first, last = rng.split("-")
            inputs.append((int(first), int(last), button))
    td = out / "tally"
    td.mkdir(exist_ok=True)
    rows.sort(key=lambda r: (r[2], r[0], r[3], r[4], r[5], r[6]))
    with open(td / "distinct.tsv", "w") as f:
        f.write("scenario\tlevel\ttag\ta\tb\tc\td\tcalls\tfirst_frame\tlast_frame\theld\n")
        for r in rows:
            f.write("%s\t%s\t%d\t0x%08X\t0x%08X\t0x%08X\t0x%08X\t%d\t%d\t%d\t%s\n" % (
                r[0], level_name(r[1]), r[2], r[3], r[4], r[5], r[6], r[7], r[8], r[9], held(inputs, r[8])))
        for s, k in dropped.items():
            f.write("# %s: %d events dropped (the distinct table was full)\n" % (s, k))
    for tag, (name, header, dec) in decoders(n).items():
        mine = [r for r in rows if r[2] == tag]
        if not mine:
            continue
        with open(td / name, "w") as f:
            f.write("scenario\tlevel\t%s\tcalls\tfirst_frame\theld\n" % header)
            for r in mine:
                a, b, c, d = r[3:7]
                f.write("\t".join([r[0], level_name(r[1])] + dec(a, b, c, d) +
                                  [str(r[7]), str(r[8]), held(inputs, r[8])]) + "\n")
    print("tally: %d distinct events in %s%s" % (len(rows), td,
                                                 "; the table was full in " + ",".join(dropped) if dropped else ""))


def gallery(out, scen):
    """The --gallery events (tag 250 in OUT/events.tsv) and screenshots: OUT/tally/gallery.tsv and gallery/."""
    ev = out / "events.tsv"
    if not ev.exists():
        return 0
    made = {}
    shots = {}
    for line in ev.read_text().splitlines()[1:]:
        p = line.split("\t")
        if line.startswith("#") or len(p) < 10 or p[5] != "250":
            continue
        s, kset, kind, c = p[0], int(p[6]), int(p[7]), int(p[8])
        if kind == 1:
            made[(s, kset)] = (c, p[3])
    for s in scen:
        st = out / "runs" / s / "shots.tsv"
        if not st.exists():
            continue
        for line in st.read_text().splitlines():
            frame, label, png, raw = line.split("\t")
            lab = int(label, 16)
            if lab >> 24 == 0x47:
                shots[(s, lab >> 8 & 0xFFFF, lab & 0xFF)] = (frame, png)
    if not made and not shots:
        return 0
    td = out / "tally"
    gd = td / "gallery"
    shutil.rmtree(gd, ignore_errors=True)  # no screenshots of an earlier run
    gd.mkdir(parents=True)
    with open(td / "gallery.tsv", "w") as f:
        f.write("scenario\tpart_set\tmade_a_part\tframe_put_on\tview0\tview90\tview180\n")
        for (s, kset), (ok, frame) in sorted(made.items()):
            files = []
            for view in range(3):
                shot = shots.get((s, kset, view))
                if shot and (out / "runs" / s / shot[1]).exists():
                    dst = "%s_set%03d_v%d.png" % (s, kset, view)
                    shutil.copyfile(out / "runs" / s / shot[1], gd / dst)
                    files.append(dst)
                else:
                    files.append("-")
            f.write("%s\t%d\t%d\t%s\t%s\n" % (s, kset, ok, frame, "\t".join(files)))
    return len(made)


if __name__ == "__main__":
    main()
