#!/usr/bin/env python3
"""report.py OUT SCENARIO...: decode the trace buffers of a dyntrace run (layout: runtime.c).

Writes the coverage table to stdout (one row per hooked function) and the events of the probes to
OUT/events.tsv. Ticks are gTotalTicks (game ticks since boot). Callers are given as function+offset of
the jal in the instrumented build (OUT/syms.txt). ctx is the character_type of the first argument when it
is an Actor *, else (marked with 'c') that of gCurrentActor; '-' when there is no actor.
"""
import bisect
import struct
import sys
from pathlib import Path

LEVELS = ("W1_BULL_PADDOCK W1_BARN_INSIDE W1_BRONTO_CAVERN _W2_MOLEHOLE W2_OUTSIDE_MOLEHOLE INTRO_CUTSCENE "
          "THE_WINDMILL W1_DOG_FISH ANIMTEST _HITS_TEST W2_BOILERROOM W1_COG_LAND W1_BARN_OUTSIDE _W2_WARZONE "
          "W2_TANK_FACTORY _W2_MISSILE_SILO W1_BARN_ARENA _W1_DOG_FISH_NURSERY W1_INSIDE_SAFE W2_HARBOUR "
          "W1_DINO_ARENA _W3_ED_TEST _MARK_TEST W1_DOG_FISH_NURSERY_PART1 W5_THRONE_ROOM W1_VOLCANO_INSIDE "
          "WMP_HEIST W2_LIFTTUNNEL W2_CANYON FRONTEND W2_FLAMETUNNEL _PRESENT_CUTSCENE FRONTEND_CUTSCENE "
          "WFRONTEND_TABLE WFRONTEND_HELL W2_WARBOSS WMP_TANK GENERIC_CUTSCENES W2_MACHINEGUNNEST W1_BEE_CAVERN "
          "W2_TANKTUNNEL W1_TRAINING WMP_ARENA WMP_BEACH W1_POO_CABIN WMP_MAIN_WAR W1_TRAINING_CAVE W2_LAB "
          "WMP_BEACH_WAR W1_ROCK_SOLID W1_VOLCANO_RACE WMP_VOLCANO_RACE WMP_TUNNELS W1_POO_BOSS W5_BANK "
          "W1_U_BEND W5_BLADE_BOARDROOM W5_BANK_ENTRANCE W5_BANK_END W1_WINDMILL_EXPLODED W3_HAUNTED_HOUSE "
          "W3_HAUNTED_OUTHOUSE _WMP_HAUNTED_HOUSE WMP_RAPTOR W5_END_ARENA W3_HORROR_INTRO W1_BRONTO_THROAT "
          "W1_RAPTOR_NEST W1_RAPTOR_NEST_FLOODED").split()
BASE = 0x80400000


def level_name(n):
    return LEVELS[n] if 0 <= n < len(LEVELS) else str(n)


class Syms:
    def __init__(self, path):
        rows = []
        for line in path.read_text().splitlines():
            a, _, name = line.split()
            rows.append((int(a, 16), name))
        rows.sort()
        self.addrs = [r[0] for r in rows]
        self.names = [r[1] for r in rows]

    def name(self, addr):
        if addr == 0:
            return "?"
        i = bisect.bisect_right(self.addrs, addr) - 1
        if i < 0:
            return "%08X" % addr
        return "%s+0x%X" % (self.names[i], addr - self.addrs[i])


def words(buf, addr, n):
    o = addr - BASE
    return struct.unpack(">%dI" % n, buf[o:o + 4 * n])


def distinct(n, vals):
    shown = list(vals[:min(n, len(vals))])
    return shown, n > len(vals)


def main():
    out = Path(sys.argv[1])
    scen = sys.argv[2:]
    syms = Syms(out / "syms.txt")
    fmap = [l.split("\t") for l in (out / "map.tsv").read_text().splitlines()[1:]]
    funcs = [(int(r[0]), r[1], r[2]) for r in fmap if r[0].isdigit()]
    traces = {}
    for s in scen:
        p = out / "runs" / s / "trace.bin"
        if p.exists():
            traces[s] = p.read_bytes()
    print("function\tfile\tscenarios\ttotal_hits\thits_per_scenario\tfirst_tick\tlevels\tcallers\targs\tctx")
    for fid, name, path in funcs:
        per = []
        levels = set()
        callers = set()
        args = set()
        ctx = set()
        first = None
        more = []
        for s, buf in traces.items():
            w = words(buf, 0x80401000 + fid * 128, 32)
            if w[0] == 0:
                continue
            per.append((s, w[0]))
            first = w[1] if first is None else min(first, w[1])
            for k in range(96):
                if w[3 + k // 32] >> (k % 32) & 1:
                    levels.add(k)
            c, m1 = distinct(w[6], w[7:15])
            a, m2 = distinct(w[15], w[16:24])
            x, m3 = distinct(w[24], w[25:32])
            callers |= set(c); args |= set(a); ctx |= set(x)
            if m1: more.append("callers")
            if m2: more.append("args")
            if m3: more.append("ctx")

        def fmt_ctx(v):
            if v == 0xFFFF:
                return "-"
            return ("c" if v & 0x100 else "") + "0x%02X" % (v & 0xFF)
        print("\t".join([
            name, path, ",".join(s for s, _ in per) or "-", str(sum(n for _, n in per)),
            ",".join("%s=%d" % p for p in per) or "-", "-" if first is None else str(first),
            ",".join(level_name(l) for l in sorted(levels)) or "-",
            ",".join(sorted(syms.name(c) for c in callers)) + ("+more" if "callers" in more else ""),
            ",".join("0x%X" % v for v in sorted(args)) + ("+more" if "args" in more else ""),
            ",".join(sorted(fmt_ctx(v) for v in ctx)) + ("+more" if "ctx" in more else ""),
        ]))
    # what each run reached: the level and the game ticks when it stopped (from the RAM dump)
    addr = {}
    for line in (out / "tree/conker/build/conker.us.map").read_text().splitlines():
        p = line.split()
        if len(p) == 2 and p[1] in ("level", "gTotalTicks") and p[0].startswith("0x"):
            addr[p[1]] = int(p[0], 16)
    with open(out / "scenarios.tsv", "w") as f:
        f.write("scenario\tlevel_at_end\tticks_at_end\tfunctions_hit\temulator\tmatch_bots\n")
        for s in scen:
            ram = out / "runs" / s / "ram.bin"
            log = (out / "runs" / s / "emu.log")
            last = log.read_text().strip().splitlines()[-1] if log.exists() else "no log"
            # a match (M scenarios): the computer players that the warp made, within the menu's limits (warp.c)
            bots = "-"
            if s.startswith("M") and s in traces:
                w = words(traces[s], 0x80400018, 1)[0]
                bots = str(w >> 8) if w & 1 else "no warp"
            if not ram.exists() or s not in traces:
                f.write("%s\t-\t-\t-\t%s\t%s\n" % (s, last, bots))
                continue
            d = ram.read_bytes()
            lv, tk = (struct.unpack(">I", d[addr[k] - 0x80000000:addr[k] - 0x80000000 + 4])[0]
                      for k in ("level", "gTotalTicks"))
            hit = sum(1 for fid, _, _ in funcs if words(traces[s], 0x80401000 + fid * 128, 1)[0])
            f.write("%s\t%s\t%d\t%d\t%s\t%s\n" % (s, level_name(lv), tk, hit, last, bots))
    with open(out / "events.tsv", "w") as f:
        f.write("scenario\tindex\ttick\tframe\tlevel\ttag\ta\tb\tc\td\tcurrent_actor\n")
        for s, buf in traces.items():
            n = words(buf, 0x80400020, 1)[0]
            dropped_full, dropped_cap = words(buf, 0x80400024, 2)
            for i in range(n):
                e = words(buf, 0x80430000 + 32 * i, 8)
                f.write("%s\t%d\t%d\t%d\t%s\t%d\t%s\t0x%08X\n" % (
                    s, i, e[0], e[1] >> 8, level_name(e[1] & 0xFF), e[2],
                    "\t".join(str(struct.unpack(">i", struct.pack(">I", v))[0]) for v in e[3:7]), e[7]))
            if dropped_full or dropped_cap:
                f.write("# %s: %d events dropped (ring full), %d dropped (tag cap)\n" % (s, dropped_full, dropped_cap))


if __name__ == "__main__":
    main()
