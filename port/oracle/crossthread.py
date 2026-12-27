#!/usr/bin/env python3
"""crossthread.py: list the globals that another thread writes and main-thread code reads (README.md, "Values
that other threads write").

  crossthread.py DISASSEMBLY MAP > OUT.tsv

DISASSEMBLY is the disassembly of the test ELF, MAP its linker map. After record.sh built the test ROM:

  T=build/oracle/build/tree/conker/build
  podman run --rm --network none -v "$PWD/$T:/t:ro" conker \
    mips-linux-gnu-objdump -d --no-show-raw-insn /t/conker.us.elf > build/oracle/elf.dis
  port/oracle/crossthread.py build/oracle/elf.dis $T/conker.us.map > build/oracle/crossthread.tsv

The method, a static over-approximation:
1. Functions and direct calls (jal, and j to another function) come from the disassembly. A data address is
   the value of a `lui` plus the offset of a load or store through that register (or of an addiu, which takes
   the address). Stores, loads and taken addresses are kept apart.
2. The audio thread runs what audio_threadMain reaches, plus AUDIO_CALLBACKS: the functions that the
   synthesizer, the players, the bank loader and the MP3 decoder call through pointers. They are the audio
   functions whose address is taken, less those that main-thread code calls through pointers (the
   dynamic-sound callbacks of sound_update, music_init). `--list-callbacks` prints the address-taken ones.
   The scheduler thread runs what sched_threadMain reaches. The PI and VI managers are left out: they act on
   the main thread only through messages and DMA, which the message records cover.
3. Main-thread code is every function that is not reached only from those roots.
4. A candidate is an address that audio or scheduler code stores to (or takes the address of, so that a
   callee can store through the pointer) and main-thread code loads or takes the address of. Each row names
   the symbol (or the symbol before it, + an offset), the writers and the readers.
It does not see state that code reaches through a pointer (a field of a sequence player or of a voice): the
replay test (replay-test.sh) finds those, and it is the judge of whether a value matters.
"""
import argparse
import re
import sys
from collections import defaultdict

LOADS = {"lb", "lbu", "lh", "lhu", "lw", "lwl", "lwr", "lwc1", "ld", "ldc1", "ldl", "ldr"}
STORES = {"sb", "sh", "sw", "swl", "swr", "swc1", "sd", "sdc1", "sdl", "sdr"}
AUDIO_CALLBACKS = ("__n_CSPVoiceHandler", "_n_sndpVoiceHandler", "audio_dmaNew", "audio_dmaSample",
                   "audio_bankFetchNew", "audio_fetchBank", "audio_bankAddRef", "audio_bankDecRef",
                   "audio_bankRelease", "n_alFxPull", "initOsc", "updateOsc", "stopOsc", "mp3_decodeLayer3",
                   "mp3_readSideInfo", "mp3_readStream", "mp3_pushMessage")
AUDIO_DIRS = ("src/init/Audio/", "src/game/Audio/", "src/libultra/audio/", "src/init/Libaudio/")


def parse(dis):
    funcs = {}  # name -> {"calls": set, "loads": set, "stores": set, "addrs": set, "taken_funcs": set}
    addr2func = {}
    cur = None
    hi = {}
    fre = re.compile(r"^([0-9a-f]{8}) <([^>+]+)>:$")
    ire = re.compile(r"^\s*([0-9a-f]+):\t(\S+)\t?(.*)$")
    for line in dis:
        m = fre.match(line)
        if m:
            cur = {"calls": set(), "loads": set(), "stores": set(), "addrs": set(), "imm": set()}
            funcs[m.group(2)] = cur
            addr2func[int(m.group(1), 16)] = m.group(2)
            hi = {}
            continue
        m = ire.match(line)
        if not m or cur is None:
            continue
        op, args = m.group(2), m.group(3)
        a = [x.strip() for x in args.split(",")]
        if op in ("jal", "j"):
            t = re.search(r"<([^>+]+)>", args)
            if t and (op == "jal" or t.group(1) not in funcs or funcs[t.group(1)] is not cur):
                cur["calls"].add(t.group(1))
            continue
        if op == "lui":
            hi[a[0]] = int(a[1], 0) << 16
            continue
        mem = re.match(r"(-?\d+)\((\w+)\)", a[-1]) if a else None
        if (op in LOADS or op in STORES) and mem and mem.group(2) in hi:
            addr = (hi[mem.group(2)] + int(mem.group(1))) & 0xFFFFFFFF
            (cur["loads"] if op in LOADS else cur["stores"]).add(addr)
            if op in LOADS and a[0] in hi:
                del hi[a[0]]
            continue
        if op in ("addiu", "ori") and len(a) == 3 and a[1] in hi:
            v = (hi[a[1]] + int(a[2], 0)) if op == "addiu" else (hi[a[1]] | int(a[2], 0))
            v &= 0xFFFFFFFF
            if 0x80000000 <= v < 0x80400000:
                cur["addrs"].add(v)
            elif 0x10000000 <= v < 0x20000000:
                cur["imm"].add(v)
            hi.pop(a[0], None)
            continue
        if a and re.fullmatch(r"[a-z][a-z0-9]", a[0]) and op not in STORES and not op.startswith("b"):
            hi.pop(a[0], None)
    return funcs, addr2func


def reach(funcs, roots):
    seen = set()
    todo = [r for r in roots if r in funcs]
    while todo:
        f = todo.pop()
        if f in seen:
            continue
        seen.add(f)
        todo.extend(c for c in funcs[f]["calls"] if c in funcs and c not in seen)
    return seen


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("dis")
    ap.add_argument("map")
    ap.add_argument("--list-callbacks", action="store_true")
    a = ap.parse_args()
    funcs, addr2func = parse(open(a.dis))
    # the object of each function, and the data symbols, from the map
    obj = {}
    syms = []
    cur_obj = ""
    for line in open(a.map):
        m = re.match(r"^ \.(text|data|bss|rodata)\s+0x([0-9a-f]+)\s+0x[0-9a-f]+\s+(\S+)", line)
        if m:
            cur_obj = m.group(3)
            continue
        m = re.match(r"^\s+0x([0-9a-f]{8,16})\s+([A-Za-z_]\w*)\s*$", line)
        if m:
            v = int(m.group(1), 16) & 0xFFFFFFFF
            if m.group(2) in funcs:
                obj[m.group(2)] = cur_obj
            elif 0x80000000 <= v < 0x80400000:
                syms.append((v, m.group(2)))
    syms.sort()

    def name(addr):
        lo, hi_ = 0, len(syms)
        while lo < hi_:
            mid = (lo + hi_) // 2
            if syms[mid][0] <= addr:
                lo = mid + 1
            else:
                hi_ = mid
        if lo == 0:
            return "0x%08X" % addr
        v, n = syms[lo - 1]
        return n if v == addr else "%s+0x%X" % (n, addr - v)

    taken = set()
    for f in funcs.values():
        for v in f["imm"]:
            if v in addr2func:
                taken.add(addr2func[v])
    audio_cb = {f for f in taken if any(d in obj.get(f, "") for d in AUDIO_DIRS)}
    if a.list_callbacks:
        print("\n".join(sorted(audio_cb)))
        return
    audio = reach(funcs, ["audio_threadMain"] + list(AUDIO_CALLBACKS))
    sched = reach(funcs, ["sched_threadMain"])
    mainr = reach(funcs, ["boot_mainThread"])
    other = (audio | sched) - mainr
    main_funcs = [f for f in funcs if f not in other]
    writes = defaultdict(set)
    for thr, fs in (("audio", audio), ("sched", sched)):
        for f in fs:
            for addr in funcs[f]["stores"]:
                writes[addr].add((thr, f))
            for addr in funcs[f]["addrs"]:
                writes[addr].add((thr, f + "(&)"))
    reads = defaultdict(set)
    for f in main_funcs:
        for addr in funcs[f]["loads"] | funcs[f]["addrs"]:
            if addr in writes:
                reads[addr].add(f)
    print("address\tsymbol\twriter threads\twriters\tmain-thread readers")
    for addr in sorted(reads):
        w = writes[addr]
        thr = ",".join(sorted({t for t, _ in w}))
        print("0x%08X\t%s\t%s\t%s\t%s" % (addr, name(addr), thr, " ".join(sorted({f for _, f in w})),
                                         " ".join(sorted(reads[addr]))))
    sys.stderr.write("crossthread: %d functions; audio %d, scheduler %d, main %d; %d candidates\n"
                     % (len(funcs), len(audio), len(sched), len(main_funcs), len(reads)))


if __name__ == "__main__":
    main()
