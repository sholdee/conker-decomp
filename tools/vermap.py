#!/usr/bin/env python3
"""vermap.py — map the US layout onto another version's code bin and write that version's split.

    vermap.py VERSION [--write [--force]]

Reads the US build (conker/build/conker.us.map, .elf, the objects and their relocations), the US
code bin (conker/conker.us.bin), conker/conker.us.yaml, tools/accounting.tsv and the other version's
code bin (conker/conker.VERSION.bin, from `make VERSION=VERSION extract`). It then:

1. places every US object section (.text, .data, .rodata) in the other bin. A section is placed where
   its bytes are equal with every relocated field masked (jal targets, %hi/%lo halves, data pointers).
   An ambiguous place is decided by the neighbours. A section that is found nowhere "differs": it gets
   the gap between its placed neighbours, split by function where a run of them differs;
2. collects relocation samples (US target address, other target address) from the code and data that
   is equal, and places each .bss section by them;
3. names each US symbol at its address in the other version (functions by the placement, data by the
   section placement or by a sample);
4. writes (with --write) conker/conker.VERSION.yaml: the US entries in the other version's order and
   addresses, and an unnamed asm, data or rodata entry for each gap that no US section explains;
   conker/symbol_addrs.VERSION.txt: US names at the other version's addresses; and
   conker/unmatched.VERSION.txt: every object that is not equal in all its sections (by function: see
   below).

A version whose functions changed and whose code moved between segments (debug: VERSIONS[v]["func"]) is
mapped by function instead (FuncMapper): every US function is paired with a routine of the other code bin
(equal with relocations masked; else by its place between equal neighbours, the similarity of its
operations, or the calls of equal code to it); each US object gets the routines from its first partner to
its last (and a routine that follows one of them with no 16-byte boundary between); the routines left over
are code that only that version has (entries <v>_<address>). Data sections may move to another data
segment (VERSIONS[v]["moves"]) and are checked against the addresses that equal code reaches. Its list
then names whole objects (no equal function, or a layout the C copies of tools/unmatched.py cannot give),
single functions of shared objects (edited, US-only or only in that version) and the objects whose data
is not equal (OBJECT:.data).

The split is a starting point that later waves edit by hand like the US yaml. Run it again only to
start over: --write puts the files in conker/build/VERSION/vermap/ when the committed ones exist, and
replaces the committed ones only with --force. Nothing here reads or writes ROM bytes into the
repository: the outputs are addresses.
"""
import argparse, bisect, collections, difflib, re, struct
from pathlib import Path

import yaml

REPO = Path(__file__).resolve().parent.parent
M = REPO / "conker"

# Where each code segment of the other version starts in its code bin (conker/conker.<v>.bin), and its
# address. The data segment addresses that are not fixed by the ROM (bss, game data) come from samples.
VERSIONS = {
    "eu": {
        # ROM offsets: from the outer split (../conker.eu.yaml) and the decompressed game segment size
        "init": (0x1000, 0x10001000), "init_data": (0x29400, 0x80029400), "game": (0x2D810, 0x15000000),
        "game_data": (0x228130, None), "debugger": (0x256450, 0x16000000), "end": 0x25B1A8,
        # code that only this version has: names from the SDK, by what it does
        "names": {0x25360: "libultra/io/dpsetstat"},       # writes its argument to DPC_STATUS_REG
        "symbols": {"osDpSetStatus": 0x10025360},
    },
    "debug": {
        # ROM offsets in conker/conker.debug.bin: init (code, then data at its end), the decompressed game
        # code and data (game.debug.rzip.yaml), the debugger (code, then data). The debug build keeps the
        # US init segment's audio and libultra code in its game segment.
        "init": (0x1000, 0x10001000), "init_data": (0xA4E0, 0x8000A4E0), "game": (0xD2B0, 0x15000000),
        "game_data": (0x2190F0, None), "debugger": (0x248510, 0x16000000), "end": 0x258870,
        "func": True,   # mapped by function (FuncMapper)
        "code": {"init": (0x1000, 0xA4E0), "game": (0xD2B0, 0x2190F0), "debugger": (0x248510, 0x252D80)},
        "data": {"init_data": (0xA4E0, 0xD2B0), "game_data": (0x2190F0, 0x248510), "debugger": (0x252D80, 0x258870)},
        # the other-version segments that may hold a US segment's sections
        "moves": {"init": ("init", "game"), "init_data": ("init_data", "game_data"), "debugger": ("debugger", "game")},
        # the end of each bss: equal code reaches 0x8001D0F0 for gAudioHeapMemory (init bss end + 0xFE0) and
        # 0x800CA7A0 for D_800E9D00 (game bss end)
        "bss_end": {"init_data": 0x8001C110, "game_data": 0x800CA7A0},
        # its debugger code has objects on 4-byte addresses (US: 8, for the base spawn tables)
        "subalign": {"debugger": 4},
    },
    "ects": {
        # ROM offsets in conker/conker.ects.bin: init (code, then data at its end), the game code and data (not
        # compressed in ECTS: the ROM's game.ects, from ROM 0x21A30), the debugger (code, then data). Like
        # debug, the ECTS build keeps the US init segment's audio and libultra code in its game segment.
        "init": (0x1000, 0x10001000), "init_data": (0x9DB0, 0x80009DB0), "game": (0xCAF0, 0x15000000),
        # boot_mainThread reads the game data to 0x80068F90 (docs/formats/containers.md, "ECTS game code")
        "game_data": (0x1FABE0, 0x80068F90), "debugger": (0x228B10, 0x16000000), "end": 0x231ED0,
        "func": True,   # mapped by function (FuncMapper)
        "code": {"init": (0x1000, 0x9DB0), "game": (0xCAF0, 0x1FABE0), "debugger": (0x228B10, 0x22F880)},
        "data": {"init_data": (0x9DB0, 0xCAF0), "game_data": (0x1FABE0, 0x228B10), "debugger": (0x22F880, 0x231ED0)},
        "moves": {"init": ("init", "game"), "init_data": ("init_data", "game_data"), "debugger": ("debugger", "game")},
        # the end of each bss: boot_romEntry clears the init bss 0x8000CAF0..0x80017F90; the game bss end is
        # where the game setup's clear ends, the flag word that US calls D_800E9D00 (0x800DE620 in ECTS code)
        "bss_end": {"init_data": 0x80017F90, "game_data": 0x800DE620},
        "subalign": {"debugger": 4},
    },
}
SEG_ORDER = ("init", "init_data", "game", "game_data", "debugger")
MASK = {2: 0xFFFFFFFF, 4: 0x03FFFFFF, 5: 0xFFFF, 6: 0xFFFF}   # R_MIPS_32, _26, _HI16, _LO16


def elf_sections(d):
    shoff, = struct.unpack(">I", d[0x20:0x24])
    shentsize, shnum, shstrndx = struct.unpack(">HHH", d[0x2E:0x34])
    sh = [struct.unpack(">IIIIIIIIII", d[shoff + i * shentsize:shoff + i * shentsize + 40]) for i in range(shnum)]
    def cstr(off):
        return d[off:d.index(b"\0", off)].decode()
    names = [cstr(sh[shstrndx][4] + h[0]) for h in sh]
    return sh, names, cstr


def relocs(obj):
    """{section: [(offset, type, symbol index)]} of a relocatable object."""
    d = (M / obj).read_bytes()
    sh, names, _ = elf_sections(d)
    out = {}
    for h in sh:
        if h[1] == 9:  # SHT_REL
            out[names[h[7]]] = [(o, i & 0xFF, i >> 8) for o, i in
                                (struct.unpack(">II", d[h[4] + k * 8:h[4] + k * 8 + 8]) for k in range(h[5] // 8))]
    return out


def symbols(elf):
    """[(name, value, size, type, bind, section name)] of the linked ELF."""
    d = elf.read_bytes()
    sh, names, cstr = elf_sections(d)
    out = []
    for h in sh:
        if h[1] == 2:  # SHT_SYMTAB
            strtab = sh[h[6]][4]
            for k in range(h[5] // 16):
                nm, val, size, info, _, shndx = struct.unpack(">IIIBBH", d[h[4] + k * 16:h[4] + k * 16 + 16])
                if nm and 0 < shndx < len(sh):
                    out.append((cstr(strtab + nm), val, size, info & 0xF, info >> 4, names[shndx]))
    return out


class Layout:
    """The segments of one version: name -> (rom start, vram); vram -> code bin offset."""
    def __init__(self, segs, end):
        self.segs, self.end = segs, end

    def rom(self, seg, vram):
        r, v = self.segs[seg]
        return vram - v + r

    def vram(self, seg, rom):
        r, v = self.segs[seg]
        return rom - r + v

    def rom_end(self, seg):
        i = SEG_ORDER.index(seg)
        return self.segs[SEG_ORDER[i + 1]][0] if i + 1 < len(SEG_ORDER) else self.end


def us_layout():
    cfg = yaml.safe_load((M / "conker.us.yaml").read_text())
    segs, end = {}, None
    for s in cfg["segments"]:
        if isinstance(s, dict) and s.get("name") in SEG_ORDER:
            segs[s["name"]] = (s["start"], s["vram"])
        elif isinstance(s, list) and len(s) == 1:
            end = s[0]
    return Layout(segs, end), cfg


def entries(cfg, lay):
    """The US yaml's subsegments of the code segments: dicts with seg, rom, vram, type, name, extra."""
    out = []
    for s in cfg["segments"]:
        if not (isinstance(s, dict) and s.get("name") in SEG_ORDER):
            continue
        seg = s["name"]
        for e in s.get("subsegments", []):
            if isinstance(e, list):
                d = {"start": e[0], "type": e[1] if len(e) > 1 else "asm", "name": e[2] if len(e) > 2 else None}
            else:
                d = dict(e)
            rom, typ, name = d.pop("start"), d.pop("type"), d.pop("name", None)
            vram = d.pop("vram", None)
            out.append({"seg": seg, "rom": rom, "type": typ, "name": name,
                        "vram": vram if vram is not None else lay.vram(seg, rom), "extra": d})
    return out


SECT = {"c": ".text", "hasm": ".text", "asm": ".text", "data": ".data", ".data": ".data", "rodata": ".rodata",
        ".rodata": ".rodata", "bss": ".bss", ".bss": ".bss"}


class Mapper:
    def __init__(self, ver):
        self.ver = ver
        self.us, self.cfg = us_layout()
        v = VERSIONS[ver]
        self.ot = Layout({k: v[k] for k in SEG_ORDER}, v["end"])
        self.us_bin = (M / "conker.us.bin").read_bytes()
        self.ot_bin = (M / f"conker.{ver}.bin").read_bytes()
        n = len(self.ot_bin) // 4
        self.ot_words = struct.unpack(f">{n}I", self.ot_bin[:n * 4])
        self.secs = {}
        for line in open(M / "build/conker.us.map"):
            m = re.match(r"^ (\.\w+)\s+0x([0-9a-f]+)\s+0x([0-9a-f]+) (\S+)", line)
            if m and int(m.group(3), 16):
                self.secs[(m.group(1), int(m.group(2), 16))] = (int(m.group(3), 16), m.group(4))
        self.rel_cache = {}
        self.ents = entries(self.cfg, self.us)
        for e in self.ents:
            sec = SECT[e["type"]]
            size, obj = self.secs.get((sec, e["vram"]), (0, None))
            e["sec"], e["size"], e["obj"] = sec, size, obj
            e["eu"] = None
            e["status"] = None

    def rel(self, obj):
        if obj not in self.rel_cache:
            self.rel_cache[obj] = relocs(obj)
        return self.rel_cache[obj]

    def masked(self, e):
        """[(word, mask)] of a US section."""
        rl = self.rel(e["obj"]).get(e["sec"], []) if e["obj"] else []
        mask = collections.defaultdict(int)
        for off, t, _ in rl:
            mask[off] |= MASK.get(t, 0xFFFFFFFF)
        r = self.us.rom(e["seg"], e["vram"])
        n = e["size"] // 4
        words = struct.unpack(f">{n}I", self.us_bin[r:r + n * 4])
        out = [(w & ~mask[i * 4] & 0xFFFFFFFF, ~mask[i * 4] & 0xFFFFFFFF) for i, w in enumerate(words)]
        tail = self.us_bin[r + n * 4:r + e["size"]]
        return out, tail

    def equal_at(self, mw, tail, p):
        if p < 0 or p + 4 * len(mw) + len(tail) > len(self.ot_bin):
            return False
        ow = self.ot_words
        b = p // 4
        for i, (w, m) in enumerate(mw):
            if ow[b + i] & m != w:
                return False
        return self.ot_bin[p + 4 * len(mw):p + 4 * len(mw) + len(tail)] == tail

    # ---- placement ----
    def place_range(self, ents, lo, hi):
        idx = collections.defaultdict(list)
        for p in range(lo, hi, 4):
            idx[self.ot_words[p // 4]].append(p)
        for e in ents:
            e["cands"] = []
            if e["size"] < 4 or not e["obj"]:
                continue
            mw, tail = self.masked(e)
            best = None
            for k, (w, m) in enumerate(mw):
                if m == 0xFFFFFFFF:
                    c = len(idx.get(w, ()))
                    if best is None or c < best[0]:
                        best = (c, k, w)
            if best is None:
                continue
            for p in idx.get(best[2], ()):
                q = p - 4 * best[1]
                if lo <= q and q + e["size"] <= hi and self.equal_at(mw, tail, q):
                    e["cands"].append(q)
        for e in ents:
            if len(e["cands"]) == 1:
                e["eu"], e["status"] = e["cands"][0], "same"
        for _ in range(6):
            for i, e in enumerate(ents):
                if e["eu"] is not None or not e["cands"]:
                    continue
                exp = set()
                if i and ents[i - 1]["eu"] is not None:
                    exp.add(ents[i - 1]["eu"] + ents[i - 1]["size"])
                if i + 1 < len(ents) and ents[i + 1]["eu"] is not None:
                    exp.add(ents[i + 1]["eu"] - e["size"])
                c = [x for x in e["cands"] if x in exp]
                if len(c) == 1:
                    e["eu"], e["status"] = c[0], "same"
        # a zero-size or unplaceable section between two placed neighbours that touch: it is empty here too
        for i, e in enumerate(ents):
            if e["eu"] is None and e["size"] == 0 and i and ents[i - 1]["eu"] is not None:
                e["eu"], e["status"] = ents[i - 1]["eu"] + ents[i - 1]["size"], "same"

    def gaps(self, ents, lo, hi):
        """Fill the runs of unplaced entries into the gaps between placed ones (US order). Returns the
        gaps that no entry explains: [(start, end, type of the entry before)]."""
        placed = sorted((e for e in ents if e["eu"] is not None), key=lambda e: e["eu"])
        free, pos = [], lo
        for e in placed:
            if e["eu"] > pos:
                free.append((pos, e["eu"]))
            pos = max(pos, e["eu"] + e["size"])
        if pos < hi:
            free.append((pos, hi))
        # runs: maximal sequences of unplaced entries in US order, with their placed neighbours
        order = {id(e): i for i, e in enumerate(ents)}
        runs, cur = [], []
        for e in ents:
            if e["eu"] is None and e["size"]:
                cur.append(e)
            elif cur:
                runs.append(cur)
                cur = []
        if cur:
            runs.append(cur)
        unexplained = []
        used = set()
        for run in runs:
            i = order[id(run[0])]
            prev = next((ents[j] for j in range(i - 1, -1, -1) if ents[j]["eu"] is not None and ents[j]["size"]), None)
            start = prev["eu"] + prev["size"] if prev else lo
            g = next((g for g in free if g[0] == start), None)
            if g is None or g in used:
                for e in run:
                    e["status"] = "missing"
                continue
            used.add(g)
            run[0]["eu"], run[0]["status"] = g[0], "differs"
            run[0]["eu_end"] = g[1]
            if len(run) > 1:
                self.split_run(run, g)
        for g in free:
            if g not in used:
                unexplained.append(g)
        return unexplained

    def split_run(self, run, gap):
        """Boundaries inside a gap that holds several differing sections."""
        if gap[1] - gap[0] == sum(e["size"] for e in run) or \
                (run[0]["sec"] != ".text" and gap[1] - gap[0] - sum(e["size"] for e in run) in range(0, 16)):
            # the same total size (data: up to the next 16-byte boundary): the same boundaries
            pos = gap[0]
            for e in run:
                e["eu"], e["status"] = pos, "differs"
                pos += e["size"]
            return
        if run[0]["sec"] == ".text":
            funcs = self.funcs_by_obj
            for k in range(1, len(run)):
                e = run[k]
                fs = funcs.get(e["obj"], [])
                # the first function of e that is found in the gap gives e's start (minus the functions before it)
                for name, addr, size in fs:
                    p = self.find_func(addr, size, e, gap)
                    if p is not None:
                        before = addr - e["vram"]
                        # the functions before it changed: the object starts at the 16-byte boundary below,
                        # if a routine ends there (jr ra, its delay slot, then only nop padding)
                        cand = (p - before) & ~0xF
                        if before == 0 or (cand > run[k - 1]["eu"] and self.routine_ends_at(cand)):
                            e["eu"], e["status"] = (p if before == 0 else cand), "differs"
                        break
                if e["eu"] is None and fs and fs[0][1] == e["vram"] and len(self.samples.get(e["vram"], ())) == 1:
                    # equal code calls the object's first function: that is where the object starts
                    p = self.ot.rom(e["seg"], next(iter(self.samples[e["vram"]])))
                    if gap[0] < p < gap[1] and p > run[k - 1]["eu"] and self.routine_ends_at(p):
                        e["eu"], e["status"] = p, "differs"
                if e["eu"] is None:
                    # the last function of the entry before, found, gives the end of that entry
                    pe = run[k - 1]
                    fs = funcs.get(pe["obj"], [])
                    if fs and pe["eu"] is not None:
                        name, addr, size = fs[-1]
                        p = self.find_func(addr, size, pe, gap)
                        if p is not None:
                            e["eu"], e["status"] = p + size, "differs"
                if e["eu"] is None:
                    for r in run[k:]:
                        r["status"] = "merged"
                    run[0]["merged"] = [r["name"] for r in run[k:]]
                    return
        else:
            for k in range(1, len(run)):
                e = run[k]
                d = self.sample_delta(e["vram"], e["vram"] + e["size"], first=True)
                rom = None if d is None else self.ot.rom(e["seg"], e["vram"] + d)
                if rom is None or not (gap[0] < rom < gap[1]) or rom < run[k - 1]["eu"]:
                    for r in run[k:]:
                        r["status"] = "merged"
                    run[0]["merged"] = [r["name"] for r in run[k:]]
                    return
                e["eu"], e["status"] = rom, "differs"

    def routine_ends_at(self, p):
        """A routine ends just before p: jr ra and its delay slot, then only nop padding (under 16 bytes)."""
        w = self.ot_words
        i = p // 4 - 1
        while i > p // 4 - 5 and w[i] == 0:
            i -= 1
        # w[i] is the last word that is not a nop: the delay slot after jr ra, or jr ra itself (nop delay slot)
        return w[i - 1] == 0x03E00008 or (w[i] == 0x03E00008 and i < p // 4 - 1)

    def find_func(self, addr, size, e, gap):
        """Where the US function at addr (in entry e) is equal in the other bin, inside gap; None if not."""
        mw, tail = self.masked_sub(e, addr, size)
        lo, hi = gap
        for p in range(lo, hi - size + 1, 4):
            if self.equal_at(mw, tail, p):
                return p
        return None

    def masked_sub(self, e, addr, size):
        rl = self.rel(e["obj"]).get(".text", [])
        base = e["vram"]
        mask = collections.defaultdict(int)
        for off, t, _ in rl:
            mask[off] |= MASK.get(t, 0xFFFFFFFF)
        r = self.us.rom(e["seg"], addr)
        n = size // 4
        words = struct.unpack(f">{n}I", self.us_bin[r:r + n * 4])
        o = addr - base
        return [(w & ~mask[o + i * 4] & 0xFFFFFFFF, ~mask[o + i * 4] & 0xFFFFFFFF) for i, w in enumerate(words)], b""

    # ---- relocation samples ----
    def collect_samples(self):
        """{US address: Counter(other address)} from every equal section's relocations."""
        s = collections.defaultdict(collections.Counter)
        for e in self.ents:
            if e["status"] != "same" or not e["obj"] or e["size"] == 0:
                continue
            rl = self.rel(e["obj"]).get(e["sec"], [])
            ur = self.us.rom(e["seg"], e["vram"])
            orr = e["eu"]
            def w(b, off):
                return struct.unpack(">I", b[off:off + 4])[0]
            his = {}
            for off, t, sym in rl:
                uw, ow = w(self.us_bin, ur + off), w(self.ot_bin, orr + off)
                if t == 2:
                    s[uw][ow] += 1
                elif t == 4:
                    ua = ((e["vram"] + off) & 0xF0000000) | ((uw & 0x3FFFFFF) << 2)
                    oa = ((e["vram"] + off) & 0xF0000000) | ((ow & 0x3FFFFFF) << 2)
                    s[ua][oa] += 1
                elif t == 5:
                    his[sym] = (uw & 0xFFFF, ow & 0xFFFF)
                elif t == 6 and sym in his:
                    uh, oh = his[sym]
                    sx = lambda x: x - 0x10000 if x & 0x8000 else x
                    s[((uh << 16) + sx(uw & 0xFFFF)) & 0xFFFFFFFF][((oh << 16) + sx(ow & 0xFFFF)) & 0xFFFFFFFF] += 1
        self.samples = s

    def infer_vram(self, seg):
        """The address of a segment that the ROM does not fix (the game data follows the init bss and the
        audio heap): the one that the samples of its placed entries agree on."""
        votes = collections.Counter()
        r0 = self.ot.segs[seg][0]
        for e in self.ents:
            if e["seg"] != seg or e["status"] != "same" or e["sec"] == ".bss":
                continue
            for a in range(e["vram"], e["vram"] + e["size"], 4):
                for b, n in self.samples.get(a, {}).items():
                    votes[b - (e["eu"] + (a - e["vram"]) - r0)] += n
        base, n = votes.most_common(1)[0]
        print(f"{seg}: address 0x{base:08X} ({n} of {sum(votes.values())} samples agree)")
        self.ot.segs[seg] = (r0, base)

    def sample_delta(self, lo, hi, first=False):
        """The delta (other - US) of the samples in [lo, hi): None if there are none or they disagree."""
        ds = collections.Counter()
        keys = [a for a in self.samples if lo <= a < hi]
        if first and keys:
            keys = [min(keys)]
        for a in keys:
            for b, n in self.samples[a].items():
                ds[b - a] += n
        if len(ds) != 1:
            return None
        return next(iter(ds))

    def place_bss(self):
        bss = [e for e in self.ents if e["sec"] == ".bss"]
        for seg in ("init_data", "game_data"):
            es = sorted((e for e in bss if e["seg"] == seg), key=lambda e: e["vram"])
            ends = [x["vram"] for x in es[1:]] + [self.bss_end_us[seg]]
            for e, end in zip(es, ends):
                e["size"] = end - e["vram"]
                d = self.sample_delta(e["vram"], end)
                e["delta"] = d
                e["consistent"] = d is not None
            # no samples: take the delta of the neighbours when they agree
            for i, e in enumerate(es):
                if e["delta"] is None and not any(e["vram"] <= a < e["vram"] + e["size"] for a in self.samples):
                    p = es[i - 1]["delta"] if i else None
                    n = es[i + 1]["delta"] if i + 1 < len(es) else None
                    if p is not None and p == n:
                        e["delta"] = p
            for e in es:
                if e["delta"] is not None:
                    e["eu"] = e["vram"] + e["delta"]
                    e["status"] = "same" if e["consistent"] else "guessed"
                else:
                    e["status"] = "differs"
            # an entry whose layout changed: the delta of the entry before, kept between its neighbours.
            # Asm bss is only space, so its boundaries change no byte; a C object needs its exact start.
            for i, e in enumerate(es):
                if e["eu"] is None:
                    prev = next((x for x in reversed(es[:i]) if x["eu"] is not None), None)
                    nxt = next((x for x in es[i + 1:] if x["eu"] is not None), None)
                    eu = e["vram"] + (prev["eu"] - prev["vram"] if prev else 0)
                    if prev:
                        eu = max(eu, prev["eu"])
                    if nxt:
                        eu = min(eu, nxt["eu"])
                    e["eu"] = eu
            end = self.samples.get(self.bss_end_us[seg])
            self.bss_end_ot[seg] = next(iter(end)) if end and len(end) == 1 else None
            # the linker lays bss objects end to end: an object is equal only if its span is too
            for i, e in enumerate(es):
                nxt_us = es[i + 1]["vram"] if i + 1 < len(es) else self.bss_end_us[seg]
                nxt_ot = es[i + 1]["eu"] if i + 1 < len(es) else self.bss_end_ot[seg]
                if e["status"] in ("same", "guessed") and nxt_ot - e["eu"] != nxt_us - e["vram"]:
                    e["status"] = "differs"

    def run(self):
        # functions of each object, from the US manifest
        self.funcs_by_obj = collections.defaultdict(list)
        for line in (REPO / "tools/accounting.tsv").read_text().splitlines():
            if line.startswith("#"):
                continue
            f = line.split("\t")
            self.funcs_by_obj[f[6]].append((f[0], int(f[1], 16), int(f[2])))
        self.unexplained = {}
        groups = collections.OrderedDict()
        for e in self.ents:
            if e["sec"] == ".bss":
                continue
            key = e["seg"] if e["sec"] == ".text" else e["seg"] + ":data"
            groups.setdefault(key, []).append(e)
        for key, es in groups.items():
            seg = es[0]["seg"]
            lo, hi = self.ot.segs[seg][0], self.ot.rom_end(seg)
            self.place_range(es, lo, hi)
        # the debugger segment holds code, then data: split the range at the first placed data entry
        ranges = {}
        for key, es in groups.items():
            seg = es[0]["seg"]
            lo, hi = self.ot.segs[seg][0], self.ot.rom_end(seg)
            if seg == "debugger":
                firsts = [e["eu"] for e in groups["debugger:data"] if e["eu"] is not None]
                cut = min(firsts) if firsts else hi
                if key == "debugger":
                    hi = cut
                else:
                    lo = cut
            ranges[key] = (lo, hi)
        self.collect_samples()
        for seg in SEG_ORDER:
            if self.ot.segs[seg][1] is None:
                self.infer_vram(seg)
        for key, es in groups.items():
            self.unexplained[key] = self.gaps(es, *ranges[key])
        # the end of the US bss of each data segment
        self.bss_end_us, self.bss_end_ot = {}, {}
        for s in self.cfg["segments"]:
            if isinstance(s, dict) and s.get("name") in ("init_data", "game_data"):
                vram = s["vram"]
                self.bss_end_us[s["name"]] = vram + (self.us.rom_end(s["name"]) - s["start"]) + s["bss_size"]
        self.place_bss()

    # ---- symbols ----
    def symbol_map(self):
        """{US name: other address} for the functions and globals whose place is known."""
        out = {}
        syms = symbols(M / "build/conker.us.elf")
        counts = collections.Counter(n for n, *_ in syms)
        # section ranges of the linked ELF by address: find the entry that holds an address
        spans = sorted(((e["vram"], e["vram"] + e["size"], e) for e in self.ents if e["obj"] and e["size"]),
                       key=lambda t: t[0])
        starts = [t[0] for t in spans]
        import bisect
        for name, val, size, typ, bind, sec in syms:
            if counts[name] > 1 or name.startswith(".") or name.startswith("$") or typ == 4:  # STT_FILE
                continue
            i = bisect.bisect_right(starts, val) - 1
            if i < 0:
                continue
            lo, hi, e = spans[i]
            if not lo <= val < hi:
                continue
            if typ != 2 and bind == 0 and e["sec"] == ".text":
                continue  # local labels inside code
            if e["sec"] != ".text" and bind == 0:
                continue  # file-local data: not needed across objects
            other = None
            if e["status"] == "same" and e["eu"] is not None:
                if e["sec"] == ".bss":
                    other = val + e["delta"]
                else:
                    other = self.ot.vram(e["seg"], e["eu"]) + (val - e["vram"])
            elif e["sec"] == ".text" and e["eu"] is not None:
                other = self.func_in_differing(e, name, val)
                ds = self.samples.get(val)  # a call or pointer from equal code names it exactly
                if ds and len(ds) == 1:
                    if other is not None and other != next(iter(ds)):
                        print(f"warning: {name}: placed at 0x{other:08X}, but equal code calls 0x{next(iter(ds)):08X}")
                    other = next(iter(ds))
            elif e["sec"] == ".bss" and e["status"] == "guessed":
                other = None
            elif e["sec"] != ".bss" and e["eu"] is not None and val == e["vram"] and e["status"] == "differs":
                other = self.ot.vram(e["seg"], e["eu"])  # the label at the start of a section that changed
            else:
                ds = self.samples.get(val)
                if ds and len(ds) == 1:
                    other = next(iter(ds))
            if other is not None:
                out[name] = (other, e["sec"] == ".text")
        return out

    def func_in_differing(self, e, name, val):
        """A function of an object that differs: its place when it is equal, or when it is the only one
        that is not equal between two that are (and its size is close)."""
        fs = self.funcs_by_obj.get(e["obj"], [])
        idx = [i for i, f in enumerate(fs) if f[1] == val]
        if not idx:
            return None
        if not hasattr(self, "_fcache"):
            self._fcache = {}
        key = e["obj"]
        if key not in self._fcache:
            end = e.get("eu_end") or self.next_start(e)
            gap = (e["eu"], end)
            found = []
            pos = gap[0]
            for fname, addr, size in fs:
                p = None
                mw, tail = self.masked_sub(e, addr, size)
                for q in range(pos, gap[1] - size + 1, 4):
                    if self.equal_at(mw, tail, q):
                        p = q
                        break
                found.append(p)
                if p is not None:
                    pos = p + size
            self._fcache[key] = (found, gap)
        found, gap = self._fcache[key]
        i = idx[0]
        if found[i] is not None:
            return self.ot.vram(e["seg"], found[i])
        if i == 0 and fs[0][1] == e["vram"]:
            return self.ot.vram(e["seg"], gap[0])  # the object's first function starts where the object does
        # bounded by equal neighbours (or the object's ends)
        start = gap[0] if i == 0 else (found[i - 1] + fs[i - 1][2] if found[i - 1] is not None else None)
        end = gap[1] if i == len(fs) - 1 else found[i + 1]
        if start is None or end is None:
            return None
        size = fs[i][2]
        if abs((end - start) - size) > max(16, size // 4):
            return None
        return self.ot.vram(e["seg"], start)

    def next_start(self, e):
        later = [x["eu"] for x in self.ents if x["seg"] == e["seg"] and x["sec"] == e["sec"] and x["eu"] is not None
                 and x["eu"] > e["eu"]]
        return min(later) if later else self.ot.rom_end(e["seg"])



# ---- function-level mapping (debug) ----
# The debug build (October 2000) moved code between segments (US init's audio and libultra code is in its
# game segment) and edited about 40% of the functions. Its split is mapped function by function: each US
# function is paired with a routine of the debug code, equal (relocations masked) or edited, and each US
# object gets the debug routines between its first and last partner.
JR_RA = 0x03E00008


def branch_target(pc, w):
    op = w >> 26
    if op in (4, 5, 6, 7, 0x14, 0x15, 0x16, 0x17) or (op == 1 and ((w >> 16) & 31) in (0, 1, 2, 3, 0x10, 0x11, 0x12, 0x13)) \
            or (op == 0x11 and ((w >> 21) & 31) == 8):
        s = w & 0xFFFF
        if s & 0x8000:
            s -= 0x10000
        return pc + 4 + s * 4
    return None


def opseq(ws):
    out = []
    for w in ws:
        op = w >> 26
        if op == 0:
            out.append(0x100 | (w & 0x3F))
        elif op == 1:
            out.append(0x200 | ((w >> 16) & 31))
        elif op in (0x10, 0x11):
            out.append(0x300 | ((w >> 21) & 31) << 6 | (w & 0x3F if (w >> 21) & 31 >= 16 else 0))
        else:
            out.append(op)
    return out


def find_functions(words, lo, hi, base, forced):
    """[(start, core end, padded end)] (bin offsets) of the routines in words[lo:hi): a routine ends at the
    jr ra (and its delay slot) that no branch of it passes, or before a forced start; zero words follow it."""
    out = []
    i = lo
    while i < hi:
        start, far, j, end = i, -1, i, None
        while j < hi:
            w = words[j // 4]
            pc = base + j - lo
            t = branch_target(pc, w)
            if t is not None:
                far = max(far, t - base + lo)
            if j > start and j in forced and far < j:
                end = j
                break
            if w == JR_RA and far <= j + 4:
                end = j + 8
                break
            j += 4
        if end is None:
            end = hi
        k = end
        while k < hi and words[k // 4] == 0 and k not in forced:
            k += 4
        out.append((start, end, k))
        i = k
    return out



class FuncMapper(Mapper):
    """vermap for a version mapped by function (VERSIONS[ver]["code"] gives its code ranges)."""

    def __init__(self, ver):
        super().__init__(ver)
        self.code = VERSIONS[ver]["code"]
        self.data = VERSIONS[ver]["data"]
        for e in self.ents:
            e["oseg"] = None

    def code_seg(self, p):
        for s, (lo, hi) in self.code.items():
            if lo <= p < hi:
                return s
        return None

    def us_functions(self):
        by_obj = {}
        for e in self.ents:
            if e["sec"] == ".text" and e["obj"]:
                by_obj[e["obj"]] = e
        fs = []
        for line in (REPO / "tools/accounting.tsv").read_text().splitlines():
            if line.startswith("#"):
                continue
            name, addr, size, seg, kind, proof, obj = line.split("\t")
            e = by_obj[obj]
            a, n = int(addr, 16), int(size)
            mw, _ = self.masked_sub(e, a, n)
            core = len(mw)
            while core and mw[core - 1] == (0, 0xFFFFFFFF):
                core -= 1   # IDO's zero padding at the end of an object
            ret = [i for i, (w, m) in enumerate(mw) if w == JR_RA and m == 0xFFFFFFFF]
            if ret and kind == "c":
                core = max(core, ret[-1] + 2)   # the nop in the delay slot of the last jr ra is code
            fs.append(dict(name=name, addr=a, size=n, seg=seg, kind=kind, obj=obj, e=e, mw=mw[:core],
                           core=core * 4, partner=None, how=None))
        return fs

    def anchor(self):
        idx = collections.defaultdict(list)
        for s, (lo, hi) in self.code.items():
            for p in range(lo, hi, 4):
                idx[self.ot_words[p // 4]].append(p)
        for f in self.uf:
            f["cands"] = []
            if f["core"] < 8:
                continue
            best = None
            for k, (w, m) in enumerate(f["mw"]):
                if m == 0xFFFFFFFF:
                    c = len(idx.get(w, ()))
                    if best is None or c < best[0]:
                        best = (c, k, w)
            if best is None:
                continue
            for p in idx.get(best[2], ()):
                q = p - 4 * best[1]
                s = self.code_seg(q)
                if s and q + f["core"] <= self.code[s][1] and self.equal_at(f["mw"], b"", q) and \
                        not self.branches_past(q, q + f["core"]):
                    f["cands"].append(q)
        for f in self.uf:
            if len(f["cands"]) == 1:
                f["partner"], f["how"] = f["cands"][0], "same"
        # neighbours (US order) decide between several places
        for _ in range(8):
            for i, f in enumerate(self.uf):
                if f["partner"] is not None or len(f["cands"]) < 2:
                    continue
                exp = set()
                if i and self.uf[i - 1]["partner"] is not None:
                    pv = self.uf[i - 1]
                    exp |= {pv["partner"] + pv["core"] + k for k in range(0, 16, 4)}
                if i + 1 < len(self.uf) and self.uf[i + 1]["partner"] is not None:
                    nx = self.uf[i + 1]
                    exp |= {nx["partner"] - f["core"] - k for k in range(0, 16, 4)}
                c = [x for x in f["cands"] if x in exp]
                if len(c) == 1:
                    f["partner"], f["how"] = c[0], "same"
        # an anchor between two anchored US neighbours that sit close together in the other order, but
        # not between them, is a copy of a small function elsewhere: drop it
        for _ in range(3):
            an = [i for i, f in enumerate(self.uf) if f["partner"] is not None]
            for k in range(1, len(an) - 1):
                p, i, n = (self.uf[x] for x in an[k - 1:k + 2])
                if p["partner"] is None or n["partner"] is None:
                    continue
                if self.code_seg(p["partner"]) == self.code_seg(n["partner"]) and \
                        0 < n["partner"] - p["partner"] < 0x8000 and not p["partner"] < i["partner"] < n["partner"]:
                    i["partner"], i["how"] = None, None
        # a small anchor inside the span of two consecutive anchored functions of another object
        an = sorted(((f["partner"], f) for f in self.uf if f["partner"] is not None), key=lambda t: t[0])
        pos = [a for a, _ in an]
        for i in range(len(self.uf) - 1):
            a, b = self.uf[i], self.uf[i + 1]
            if a["obj"] != b["obj"] or a["partner"] is None or b["partner"] is None:
                continue
            if not 0 < b["partner"] - a["partner"] < 0x4000:
                continue
            for k in range(bisect.bisect_right(pos, a["partner"]), bisect.bisect_left(pos, b["partner"])):
                g = an[k][1]
                if g["obj"] != a["obj"] and g["core"] <= 64:
                    g["partner"], g["how"] = None, None
        # two US functions on one place: keep neither
        seen = collections.Counter(f["partner"] for f in self.uf if f["partner"] is not None)
        for f in self.uf:
            if f["partner"] is not None and seen[f["partner"]] > 1:
                f["partner"], f["how"] = None, None

    def branches_past(self, lo, hi):
        """A branch in [lo, hi) of the other bin goes to hi or later: the code there is only the start of a
        longer routine."""
        for p in range(lo, hi, 4):
            t = branch_target(p, self.ot_words[p // 4])
            if t is not None and t >= hi:
                return True
        return False

    def debug_functions(self):
        """Every routine of the debug code: the anchored US functions, and the finder's routines in between."""
        forced = set()
        for s, (lo, hi) in self.code.items():
            base = self.ot.vram(s, lo)
            for p in range(lo, hi, 4):
                w = self.ot_words[p // 4]
                if w >> 26 == 3:
                    t = ((w & 0x3FFFFFF) << 2) | ((base + p - lo) & 0xF0000000)
                    q = self.ot.rom(s, t)
                    if lo <= q < hi:
                        forced.add(q)
        spans = sorted((f["partner"], f["partner"] + f["core"], f) for f in self.uf if f["partner"] is not None)
        out = []
        for s, (lo, hi) in self.code.items():
            pos = lo
            ss = [x for x in spans if lo <= x[0] < hi]
            for a, b, f in ss + [(hi, hi, None)]:
                if a > pos:
                    # the finder's routines in the gap (zero words at the gap start are padding of the routine before)
                    q = pos
                    while q < a and self.ot_words[q // 4] == 0:
                        q += 4
                    if out and q > pos and out[-1]["seg"] == s:
                        out[-1]["pend"] = q
                    if q < a:
                        for st, ce, pe in find_functions(self.ot_words, q, a, self.ot.vram(s, q), forced):
                            out.append(dict(start=st, cend=ce, pend=pe, seg=s, us=None))
                if f is None:
                    break
                k = b
                while k < hi and self.ot_words[k // 4] == 0 and k not in forced and k < (a + 0x100000):
                    k += 4
                out.append(dict(start=a, cend=b, pend=k, seg=s, us=f))
                f["dfunc"] = out[-1]
                pos = max(pos, k)
        self.df = out

    def pair_gaps(self):
        """US functions without a place: pair them, in order, with the unpaired routines between their
        anchored neighbours (by the similarity of their operation sequences)."""
        starts = [d["start"] for d in self.df]
        n = len(self.uf)
        i = 0
        while i < n:
            if self.uf[i]["partner"] is not None:
                i += 1
                continue
            j = i
            while j < n and self.uf[j]["partner"] is None:
                j += 1
            run = self.uf[i:j]
            pv = self.uf[i - 1] if i else None
            nx = self.uf[j] if j < n else None
            lo = pv["dfunc"]["pend"] if pv else None
            hi = nx["partner"] if nx else None
            if lo is not None and hi is not None and not (lo <= hi and self.code_seg(lo) == self.code_seg(hi)):
                # the neighbours are in two places: search after the one before, and before the one after
                cands = self.window(lo, None, len(run)) + self.window(None, hi, len(run))
            else:
                cands = self.window(lo, hi, len(run))
            cands = sorted({id(d): d for d in cands}.values(), key=lambda d: d["start"])
            self.align(run, cands)
            i = j

    def drop_intruders(self):
        """A small function paired inside the span of two consecutive paired functions of another object
        (in both orders) is a copy elsewhere: unpair it."""
        idx = {id(d): i for i, d in enumerate(self.df)}
        objs = collections.defaultdict(list)
        for f in self.uf:
            if f["partner"] is not None:
                objs[f["obj"]].append(f)
        for fs in objs.values():
            for a, b in zip(fs, fs[1:]):
                if a["partner"] is None or b["partner"] is None:
                    continue
                x, y = idx[id(a["dfunc"])], idx[id(b["dfunc"])]
                if not 0 < y - x < 24:
                    continue
                for d in self.df[x + 1:y]:
                    g = d["us"]
                    if g is not None and g["obj"] != a["obj"] and g["core"] <= 64:
                        g["partner"], g["how"], g["dfunc"] = None, None, None
                        d["us"] = None

    def pair_in_order(self):
        """Between two paired functions of one object, as many unpaired US functions as unpaired routines:
        pair them in order."""
        objs = collections.defaultdict(list)
        for f in self.uf:
            objs[f["obj"]].append(f)
        idx = {id(d): i for i, d in enumerate(self.df)}
        for fs in list(objs.values()) + [self.uf]:
            paired = [k for k, f in enumerate(fs) if f["partner"] is not None]
            bounds = [-1] + paired + [len(fs)]
            for x, y in zip(bounds, bounds[1:]):
                run = fs[x + 1:y]
                if not run:
                    continue
                lo = idx[id(fs[x]["dfunc"])] + 1 if x >= 0 else None
                hi = idx[id(fs[y]["dfunc"])] if y < len(fs) else None
                if lo is None or hi is None or hi < lo:
                    continue
                ds = self.df[lo:hi]
                if len(ds) == len(run) and all(d["us"] is None for d in ds) and \
                        len({d["seg"] for d in ds}) == 1:
                    for f, d in zip(run, ds):
                        if min(f["core"], d["cend"] - d["start"]) * 2 >= max(f["core"], d["cend"] - d["start"]):
                            f["partner"], f["how"], f["dfunc"] = d["start"], "differs", d
                            d["us"] = f

    def window(self, lo, hi, n):
        free = [d for d in self.df if d["us"] is None]
        if lo is not None and hi is not None:
            return [d for d in free if lo <= d["start"] < hi]
        if lo is not None:
            s = self.code_seg(lo)
            return [d for d in free if lo <= d["start"] and d["seg"] == s][:n + 8]
        s = self.code_seg(hi)
        return [d for d in free if d["start"] < hi and d["seg"] == s][-(n + 8):]

    def align(self, run, cands):
        if not run or not cands:
            return
        uw = [opseq([w for w, _ in f["mw"]]) for f in run]
        dw = [opseq(self.ot_words[d["start"] // 4:d["cend"] // 4]) for d in cands]

        def score(a, b):
            la, lb = len(a), len(b)
            if a == b:
                return 1.0
            if not la or not lb or min(la, lb) * 3 < max(la, lb):
                return 0
            sm = difflib.SequenceMatcher(None, a, b, autojunk=False)
            if sm.real_quick_ratio() < 0.5 or sm.quick_ratio() < 0.5:
                return 0
            r = sm.ratio()
            return r if r >= 0.5 else 0
        R, C = len(run), len(cands)
        if R * C > 40000:
            return
        sc = [[score(uw[a], dw[b]) for b in range(C)] for a in range(R)]
        best = [[0.0] * (C + 1) for _ in range(R + 1)]
        for a in range(R - 1, -1, -1):
            for b in range(C - 1, -1, -1):
                best[a][b] = max(best[a + 1][b], best[a][b + 1], (sc[a][b] + best[a + 1][b + 1]) if sc[a][b] else 0)
        a = b = 0
        while a < R and b < C:
            if sc[a][b] and best[a][b] == sc[a][b] + best[a + 1][b + 1]:
                f, d = run[a], cands[b]
                f["partner"], f["how"], f["ratio"] = d["start"], "differs", sc[a][b]
                d["us"] = f
                f["dfunc"] = d
                a += 1
                b += 1
            elif best[a][b] == best[a + 1][b]:
                a += 1
            else:
                b += 1


    # ---- the run ----
    def run(self):
        self.funcs_by_obj = collections.defaultdict(list)
        self.uf = self.us_functions()
        for f in self.uf:
            self.funcs_by_obj[f["obj"]].append((f["name"], f["addr"], f["size"]))
        self.anchor()
        self.debug_functions()
        self.pair_gaps()
        self.drop_intruders()
        self.pair_in_order()
        self.pair_by_calls()
        self.check_calls()
        self.unsplit()
        self.regions()
        # the data of a US object whose code this version does not have is not that object's here
        coded = {r["owner"] for r in self.rows}
        self.absent = {e["name"] for e in self.ents if e["sec"] == ".text" and e["obj"] and e["obj"] not in coded}
        self.place_data()
        self.collect_samples()
        for seg in SEG_ORDER:
            if self.ot.segs[seg][1] is None:
                self.infer_vram(seg)
        self.check_data()
        self.data_gaps()
        self.bss_end_us, self.bss_end_ot = {}, {}
        for s in self.cfg["segments"]:
            if isinstance(s, dict) and s.get("name") in ("init_data", "game_data"):
                self.bss_end_us[s["name"]] = s["vram"] + (self.us.rom_end(s["name"]) - s["start"]) + s["bss_size"]
        self.place_bss()

    def place_bss(self):
        """Each .bss section by the samples of its addresses (delta other - US); a section with no samples
        takes the delta of the one before. Then, in the other version's order, a section is equal when its
        span is."""
        es_all = []
        for seg in ("init_data", "game_data"):
            es = sorted((e for e in self.ents if e["sec"] == ".bss" and e["seg"] == seg), key=lambda e: e["vram"])
            ends = [x["vram"] for x in es[1:]] + [self.bss_end_us[seg]]
            for e, end in zip(es, ends):
                e["size"] = end - e["vram"]
                e["delta"] = self.sample_delta(e["vram"], end)
                e["consistent"] = e["delta"] is not None
            for i, e in enumerate(es):
                if e["delta"] is None:
                    p = next((x["delta"] for x in reversed(es[:i]) if x["consistent"]), None)
                    if p is None:
                        p = next((x["delta"] for x in es[i + 1:] if x["consistent"]), 0)
                    e["delta"] = p
                e["eu"] = e["vram"] + e["delta"]
            es_all += es
        self.bss_end_ot = dict(VERSIONS[self.ver]["bss_end"])
        for e in es_all:
            e["oseg"] = self.oseg_of_vram(e["eu"])
        for seg in ("init_data", "game_data"):
            lo = self.ot.vram(seg, self.ot.rom_end(seg))
            for e in es_all:   # bss that this version's bss does not hold
                if e["oseg"] == seg and not lo <= e["eu"] < self.bss_end_ot[seg]:
                    e["oseg"] = None
            es = sorted((e for e in es_all if e["oseg"] == seg), key=lambda e: e["eu"])
            for i, e in enumerate(es):
                nxt = es[i + 1]["eu"] if i + 1 < len(es) else self.bss_end_ot[seg]
                e["status"] = "same" if e["consistent"] and nxt - e["eu"] == e["size"] else "differs"

    def pair_by_calls(self):
        """A US function without a partner that equal code calls (jal) at one place: the routine there."""
        self.data_ents = []
        self.collect_samples()
        at = {d["start"]: d for d in self.df}
        for f in self.uf:
            if f["partner"] is not None or not re.fullmatch(r"\w+", f["name"]):
                continue
            ts = self.samples.get(f["addr"])
            if not ts or len(ts) != 1:
                continue
            t = next(iter(ts))
            seg = next((sg for sg, (lo, hi) in self.code.items() if self.ot.vram(sg, lo) <= t < self.ot.vram(sg, hi)), None)
            d = at.get(self.ot.rom(seg, t)) if seg else None
            if d is not None and d["us"] is not None and d["us"]["how"] != "same" and \
                    not self.samples.get(d["us"]["addr"]):   # the calls are better evidence than the order
                g = d["us"]
                g["partner"], g["how"], g["dfunc"] = None, None, None
                d["us"] = None
            if d is not None and d["us"] is None:
                eq = self.equal_at(f["mw"], b"", d["start"]) and d["cend"] - d["start"] == f["core"]
                f["partner"], f["how"], f["dfunc"] = d["start"], "same" if eq else "differs", d
                d["us"] = f

    def check_calls(self):
        """An equal function (relocations masked) whose call goes to another function than the partner of the
        US callee differs: the masked compare cannot see it."""
        by_addr = {f["addr"]: f for f in self.uf}
        for f in self.uf:
            if f["how"] != "same":
                continue
            e = f["e"]
            o = f["addr"] - e["vram"]
            for off, t, _ in self.rel(e["obj"]).get(".text", []):
                if t != 4 or not o <= off < o + f["core"]:
                    continue
                uw = struct.unpack(">I", self.us_bin[self.us.rom(e["seg"], e["vram"]) + off:][:4])[0]
                ow = struct.unpack(">I", self.ot_bin[f["partner"] + off - o:][:4])[0]
                ua = ((e["vram"] + off) & 0xF0000000) | ((uw & 0x3FFFFFF) << 2)
                oa = 0x10000000 | ((ow & 0x3FFFFFF) << 2)
                g = by_addr.get(ua)
                if g is None:
                    continue
                if g["partner"] is None or self.ot.vram(g["dfunc"]["seg"], g["partner"]) != oa:
                    f["how"] = "differs"
                    break

    def unsplit(self):
        """An object whose partners are not one run of routines (another object's routine between two of
        them): unpair its edited partners, then keep only its longest run."""
        for _ in range(2):
            idx = {id(d): i for i, d in enumerate(self.df)}
            objs = collections.defaultdict(list)
            for f in self.uf:
                if f["partner"] is not None:
                    objs[f["obj"]].append(f)
            for o, fs in objs.items():
                ps = sorted(idx[id(f["dfunc"])] for f in fs)
                if self.contiguous(o, ps) and [idx[id(f["dfunc"])] for f in fs] == ps:
                    continue
                if _ == 0:
                    drop = [f for f in fs if f["how"] != "same"]
                else:   # the longest run of the object's own routines, in order
                    runs, cur = [], [fs[0]]
                    for a, b in zip(fs, fs[1:]):
                        ia, ib = idx[id(a["dfunc"])], idx[id(b["dfunc"])]
                        if ib > ia and self.contiguous(o, [ia, ib]):
                            cur.append(b)
                        else:
                            runs.append(cur)
                            cur = [b]
                    runs.append(cur)
                    keep = max(runs, key=lambda r: sum(f["core"] for f in r))
                    drop = [f for f in fs if f not in keep]
                for f in drop:
                    f["dfunc"]["us"] = None
                    f["partner"], f["how"], f["dfunc"] = None, None, None

    def contiguous(self, o, ps):
        lo, hi = min(ps), max(ps)
        return all(d["us"] is None or d["us"]["obj"] == o for d in self.df[lo:hi + 1]) and \
            len({d["seg"] for d in self.df[lo:hi + 1]}) == 1

    def regions(self):
        """The code entries of the other version: each US object gets the routines from its first partner to
        its last; a routine next to them with no 16-byte boundary between (IDO pads each object's code to 16
        bytes) is the object's too; the other routines are code that only this version has."""
        idx = {id(d): i for i, d in enumerate(self.df)}
        for d in self.df:
            d["owner"] = None
        self.objs = collections.OrderedDict()
        for f in self.uf:
            self.objs.setdefault(f["obj"], []).append(f)
        for o, fs in self.objs.items():
            ps = [idx[id(f["dfunc"])] for f in fs if f["partner"] is not None]
            if ps:
                for d in self.df[min(ps):max(ps) + 1]:
                    d["owner"] = o
        df = self.df
        for i in range(1, len(df)):      # forwards: a routine that continues the one before
            p, d = df[i - 1], df[i]
            if d["owner"] is None and p["owner"] and p["seg"] == d["seg"] and d["start"] == p["cend"] and p["cend"] % 16:
                d["owner"] = p["owner"]
        for i in range(len(df) - 2, -1, -1):  # backwards: a routine that the next one continues
            d, n = df[i], df[i + 1]
            if d["owner"] is None and n["owner"] and n["seg"] == d["seg"] and n["start"] == d["cend"] and n["start"] % 16:
                d["owner"] = n["owner"]
        # the rest: code that only this version has, one entry from each start after padding
        for i, d in enumerate(df):
            if d["owner"] is None:
                p = df[i - 1] if i else None
                if p is not None and p["owner"] and p["owner"].startswith("+") and p["seg"] == d["seg"] and \
                        not (p["pend"] > p["cend"] and d["start"] % 16 == 0):
                    d["owner"] = p["owner"]
                else:
                    d["owner"] = f"+{self.ot.vram(d['seg'], d['start']):08X}"
        # rows: runs of one owner
        self.rows = []
        for i, d in enumerate(df):
            if i and df[i - 1]["pend"] != d["start"] and df[i - 1]["seg"] == d["seg"]:
                raise SystemExit(f"routines not contiguous at 0x{d['start']:X}")
            if self.rows and self.rows[-1]["owner"] == d["owner"] and self.rows[-1]["seg"] == d["seg"]:
                self.rows[-1]["routines"].append(d)
                continue
            self.rows.append(dict(owner=d["owner"], seg=d["seg"], start=d["start"], routines=[d]))
        seen = collections.Counter(r["owner"] for r in self.rows)
        for o, n in seen.items():
            if n > 1:
                raise SystemExit(f"{o}: {n} pieces")

    # ---- data ----
    def place_data(self):
        """.data and .rodata: where they are equal (relocations masked), in the segments that may hold them."""
        ents = [e for e in self.ents if e["sec"] in (".data", ".rodata")]
        moves = VERSIONS[self.ver].get("moves", {})
        idx = collections.defaultdict(list)
        for seg, (lo, hi) in self.data.items():
            for p in range(lo, hi, 4):
                idx[self.ot_words[p // 4]].append((p, seg))
        for e in ents:
            e["cands"] = []
            ok = moves.get(e["seg"], (e["seg"],))
            if e["size"] < 4 or not e["obj"]:
                continue
            mw, tail = self.masked(e)
            best = None
            for k, (w, m) in enumerate(mw):
                if m == 0xFFFFFFFF:
                    c = len(idx.get(w, ()))
                    if best is None or c < best[0]:
                        best = (c, k, w)
            if best is None:
                continue
            for p, seg in idx.get(best[2], ()):
                q = p - 4 * best[1]
                lo, hi = self.data[seg]
                if seg in ok and lo <= q and q + e["size"] <= hi and self.equal_at(mw, tail, q):
                    e["cands"].append((q, seg))
        for e in ents:
            if len(e["cands"]) == 1:
                (e["eu"], e["oseg"]), e["status"] = e["cands"][0], "same"
                e["by"] = "unique"
        for _ in range(6):
            for i, e in enumerate(ents):
                if e["eu"] is not None or not e["cands"]:
                    continue
                exp = set()
                if i and ents[i - 1]["eu"] is not None:
                    exp.add(ents[i - 1]["eu"] + ents[i - 1]["size"])
                if i + 1 < len(ents) and ents[i + 1]["eu"] is not None:
                    exp.add(ents[i + 1]["eu"] - e["size"])
                c = [x for x in e["cands"] if x[0] in exp]
                if len(c) == 1:
                    (e["eu"], e["oseg"]), e["status"] = c[0], "same"
                    e["by"] = "neighbour"
        # two placed sections that overlap (small sections of zeros fit in many places): the one that a
        # neighbour placed goes, or the smaller one
        for seg in self.data:
            ps = sorted((e for e in ents if e["eu"] is not None and e["oseg"] == seg), key=lambda e: e["eu"])
            for a, b in zip(ps, ps[1:]):
                if a["eu"] is not None and b["eu"] is not None and a["eu"] + a["size"] > b["eu"]:
                    # (the game's private copies of libultra, *2, are not in a build that has one copy)
                    drop = min((a, b), key=lambda e: (e.get("by") == "unique", not (e["name"] or "").endswith("2"),
                                                      e["size"]))
                    drop["eu"], drop["status"], drop["oseg"] = None, None, None
        # the segment of the others: that of the placed neighbour before (else after) in US order
        for k, e in enumerate(ents):
            if e["oseg"] is None:
                ok = moves.get(e["seg"], (e["seg"],))
                near = [x["oseg"] for x in reversed(ents[:k]) if x["oseg"] in ok][:1] or \
                       [x["oseg"] for x in ents[k + 1:] if x["oseg"] in ok][:1]
                e["oseg"] = near[0] if near else e["seg"]
        self.data_ents = ents

    def check_data(self):
        """A placed section whose addresses equal code reaches elsewhere (a small section of zeros fits in
        many places): it goes where that code reaches it, if its bytes are equal there."""
        moves = VERSIONS[self.ver].get("moves", {})
        for e in self.data_ents:
            if e["status"] not in ("same", None) or not e["size"]:
                continue
            votes = collections.Counter()
            for a in range(e["vram"], e["vram"] + e["size"]):
                for b, k in self.samples.get(a, {}).items():
                    votes[b - a] += k
            if not votes:
                continue
            d, _ = votes.most_common(1)[0]
            here = self.ot.vram(e["oseg"], e["eu"]) - e["vram"] if e["eu"] is not None else None
            if d == here:
                continue
            target = e["vram"] + d
            seg = next((sg for sg, (lo, hi) in self.data.items()
                        if self.ot.vram(sg, lo) <= target < self.ot.vram(sg, hi)), None)
            e["eu"], e["status"], e["oseg"] = None, None, None
            if seg in moves.get(e["seg"], (e["seg"],)):
                q = self.ot.rom(seg, target)
                mw, tail = self.masked(e)
                if self.equal_at(mw, tail, q):
                    e["eu"], e["status"], e["oseg"], e["by"] = q, "same", seg, "moved"
                else:
                    e["oseg"] = seg
        # the others' segment again (some lost their place)
        for k, e in enumerate(self.data_ents):
            if e["oseg"] is None:
                ok = moves.get(e["seg"], (e["seg"],))
                near = [x["oseg"] for x in reversed(self.data_ents[:k]) if x["oseg"] in ok][:1] or \
                       [x["oseg"] for x in self.data_ents[k + 1:] if x["oseg"] in ok][:1]
                e["oseg"] = near[0] if near else e["seg"]
        # an equal section whose pointer to a function goes to another function than that one's partner differs
        by_addr = {f["addr"]: f for f in self.uf}
        for e in self.data_ents:
            if e["status"] != "same":
                continue
            ur = self.us.rom(e["seg"], e["vram"])
            for off, t, _ in self.rel(e["obj"]).get(e["sec"], []):
                if t != 2:
                    continue
                g = by_addr.get(struct.unpack(">I", self.us_bin[ur + off:ur + off + 4])[0])
                if g is None:
                    continue
                ow = struct.unpack(">I", self.ot_bin[e["eu"] + off:e["eu"] + off + 4])[0]
                if g["partner"] is None or self.ot.vram(g["dfunc"]["seg"], g["partner"]) != ow:
                    e["status"] = "differs"
                    break
        for seg in self.data:   # overlaps after the moves: the moved one stays
            ps = sorted((e for e in self.data_ents if e["eu"] is not None and e["oseg"] == seg), key=lambda e: e["eu"])
            for a, b in zip(ps, ps[1:]):
                if a["eu"] is not None and b["eu"] is not None and a["eu"] + a["size"] > b["eu"]:
                    drop = a if b.get("by") != "moved" else b
                    drop["eu"], drop["status"] = None, None

    def data_gaps(self):
        """The unplaced sections between placed ones (in US order) take the gap after the placed one before
        them; a gap that no section explains is data that only this version has."""
        self.unexplained = {}
        for seg, (lo, hi) in self.data.items():
            es = [e for e in self.data_ents if e["oseg"] == seg]
            placed = sorted((e for e in es if e["eu"] is not None), key=lambda e: e["eu"])
            free, pos = [], lo
            for e in placed:
                if e["eu"] > pos:
                    free.append((pos, e["eu"]))
                pos = max(pos, e["eu"] + e["size"])
            if pos < hi:
                free.append((pos, hi))
            used = set()
            run, runs = [], []
            for e in es:
                if e["eu"] is None and e["size"]:
                    run.append(e)
                elif run:
                    runs.append(run)
                    run = []
            if run:
                runs.append(run)
            order = {id(e): i for i, e in enumerate(es)}
            for run in runs:
                i = order[id(run[0])]
                prev = next((es[j] for j in range(i - 1, -1, -1) if es[j]["eu"] is not None and es[j]["size"]), None)
                start = prev["eu"] + prev["size"] if prev else lo
                g = next((g for g in free if g[0] == start), None)
                if g is None or g in used:
                    for e in run:
                        e["status"] = "missing"
                    continue
                used.add(g)
                if g[1] - g[0] == sum(e["size"] for e in run) or \
                        g[1] - g[0] - sum(e["size"] for e in run) in range(0, 16):
                    p = g[0]
                    for e in run:
                        e["eu"], e["status"] = p, "differs"
                        p += e["size"]
                else:
                    run[0]["eu"], run[0]["status"] = g[0], "differs"
                    for e in run[1:]:
                        e["status"] = "merged"
                    run[0]["merged"] = [e["name"] for e in run[1:]]
            self.unexplained[seg] = [g for g in free if g not in used]

    def collect_samples(self):
        """{US address: Counter(other address)} from the relocations of every equal data section and equal
        function."""
        s = collections.defaultdict(collections.Counter)
        sx = lambda x: x - 0x10000 if x & 0x8000 else x

        def w(b, off):
            return struct.unpack(">I", b[off:off + 4])[0]

        def take(e, sec, lo, hi, ur, orr, base):
            """relocations of e's section at [lo, hi) (section offsets); ur/orr: ROM of offset 0 in each bin"""
            his = {}
            for off, t, sym in self.rel(e["obj"]).get(sec, []):
                if not lo <= off < hi:
                    continue
                uw, ow = w(self.us_bin, ur + off), w(self.ot_bin, orr + off)
                if t == 2:
                    s[uw][ow] += 1
                elif t == 4:
                    ua = ((base + off) & 0xF0000000) | ((uw & 0x3FFFFFF) << 2)
                    oa = ((base + off) & 0xF0000000) | ((ow & 0x3FFFFFF) << 2)
                    s[ua][oa] += 1
                elif t == 5:
                    his[sym] = (uw & 0xFFFF, ow & 0xFFFF)
                elif t == 6 and sym in his:
                    uh, oh = his[sym]
                    s[((uh << 16) + sx(uw & 0xFFFF)) & 0xFFFFFFFF][((oh << 16) + sx(ow & 0xFFFF)) & 0xFFFFFFFF] += 1
        for e in self.data_ents:
            if e["status"] == "same" and e["size"]:
                take(e, e["sec"], 0, e["size"], self.us.rom(e["seg"], e["vram"]), e["eu"], e["vram"])
        for f in self.uf:
            if f["how"] == "same":
                e = f["e"]
                o = f["addr"] - e["vram"]
                take(e, ".text", o, o + f["core"], self.us.rom(e["seg"], e["vram"]), f["partner"] - o, e["vram"])
        self.samples = s

    def infer_vram(self, seg):
        votes = collections.Counter()
        r0 = self.ot.segs[seg][0]
        for e in self.data_ents:
            if e["oseg"] != seg or e["status"] != "same":
                continue
            for a in range(e["vram"], e["vram"] + e["size"], 4):
                for b, n in self.samples.get(a, {}).items():
                    votes[b - (e["eu"] + (a - e["vram"]) - r0)] += n
        base, n = votes.most_common(1)[0]
        print(f"{seg}: address 0x{base:08X} ({n} of {sum(votes.values())} samples agree)")
        self.ot.segs[seg] = (r0, base)

    def oseg_of_vram(self, a):
        """The other version's data segment whose data or bss holds address a."""
        best = None
        for seg in ("init_data", "game_data"):
            v0 = self.ot.vram(seg, self.data[seg][0])
            if a >= v0 and (best is None or v0 > best[1]):
                best = (seg, v0)
        return best[0] if best else None

    # ---- symbols ----
    def symbol_map(self):
        out = {}
        for d in self.df:   # every routine without a US partner: splat then cuts the functions where this does
            if d["us"] is None:
                a = self.ot.vram(d["seg"], d["start"])
                out[f"func_{self.ver}_{a:08X}"] = (a, True)
        counts = collections.Counter(f["name"] for f in self.uf)
        for f in self.uf:
            if f["partner"] is not None and counts[f["name"]] == 1 and re.fullmatch(r"\w+", f["name"]):
                out[f["name"]] = (self.ot.vram(f["dfunc"]["seg"], f["partner"]), True)
        syms = symbols(M / "build/conker.us.elf")
        counts = collections.Counter(n for n, *_ in syms)
        spans = sorted(((e["vram"], e["vram"] + e["size"], e) for e in self.ents
                        if e["obj"] and e["size"] and e["sec"] != ".text"), key=lambda t: t[0])
        starts = [t[0] for t in spans]
        import bisect as _b
        for name, val, size, typ, bind, sec in syms:
            if name in out or counts[name] > 1 or name.startswith(".") or name.startswith("$") or typ == 4:
                continue
            i = _b.bisect_right(starts, val) - 1
            if i < 0:
                continue
            lo, hi, e = spans[i]
            if not lo <= val < hi or bind == 0:
                continue
            other = None
            if e["status"] == "same" and e["eu"] is not None:
                other = val + e["delta"] if e["sec"] == ".bss" else self.ot.vram(e["oseg"], e["eu"]) + (val - e["vram"])
            elif e["sec"] != ".bss" and e["eu"] is not None and val == e["vram"] and e["status"] == "differs":
                other = self.ot.vram(e["oseg"], e["eu"])
            else:
                ds = self.samples.get(val)
                if ds and len(ds) == 1:
                    other = next(iter(ds))
                else:
                    # code reaches it only at offsets, or in two places: the delta that most samples inside it
                    # give (then the one nearest its start). A wrong guess fails the sha1 of the code that
                    # reaches it, which is then the ROM's asm
                    ds = collections.Counter()
                    for a in (x for x in self.samples if val <= x < val + max(size, 4)):
                        for b, k in self.samples[a].items():
                            ds[(b - a, a)] += k
                    if ds:
                        (d, _), _ = min(ds.items(), key=lambda t: (-t[1], t[0][1], t[0][0]))
                        other = val + d
            if other is not None:
                out[name] = (other, False)
        return out


# ---- outputs ----
def hx(n):
    return f"0x{n:X}"


def entry_line(typ, start, name, extra=None, vram=None):
    if vram is not None or extra:
        parts = [f"start: {hx(start)}", f"type: {typ}"]
        if vram is not None:
            parts.append(f"vram: {hx(vram)}")
        if name:
            parts.append(f"name: {name}")
        parts += [f"{k}: {v}" for k, v in (extra or {}).items()]
        return "      - {" + ", ".join(parts) + "}"
    return f"      - [{hx(start)}, {typ}" + (f", {name}]" if name else "]")


def write_yaml(mp, path):
    ver, ot = mp.ver, mp.ot
    cfgsegs = {s["name"]: s for s in mp.cfg["segments"] if isinstance(s, dict) and "name" in s}
    extra_names = VERSIONS[ver].get("names", {})
    out = [f"sha1: {(M / f'conker.{ver}.sha1').read_text().split()[0]}", "",
           f"# The {ver.upper()} split: the US objects at their {ver.upper()} addresses, in {ver.upper()} link order. Written by",
           f"# tools/vermap.py {ver}, then kept by hand like conker.us.yaml. The objects in unmatched.{ver}.txt",
           "# are built from this ROM's asm: tools/unmatched.py turns their entries into asm, data, rodata and",
           "# bss for splat. An unnamed entry is code or data that no US object explains.",
           "", "options:", "  platform: n64", "  basename: conker", f"  target_path: conker.{ver}.bin",
           "  base_path: .", "  compiler: IDO", "  hasm_in_src_path: True", "  generated_c_preamble: |",
           "    #include <ultra64.h>", '    #include "structs.h"', f"  symbol_addrs_path:   symbol_addrs.{ver}.txt",
           f"  undefined_funcs_auto_path: undefined_funcs_auto.{ver}.txt",
           f"  undefined_syms_auto_path: undefined_syms_auto.{ver}.txt",
           f"  build_path: build/{ver}", f"  asm_path: asm/{ver}", f"  ld_script_path: conker.{ver}.ld",
           f"  # a symbol with no US name is named by its {ver.upper()} address with a version tag: func_{ver}_<addr>,",
           f"  # D_{ver}_<addr> (an untagged address name is a US name: tools/RENAMING.md)",
           f"  symbol_name_format: {ver}_$VRAM", f"  symbol_name_format_no_rom: {ver}_$VRAM",
           "", "  auto_link_sections: []", "  string_encoding: ASCII", "", "segments:",
           "  - name:  header", "    type:  header", "    start: 0x00000000",
           "  - name:  boot", "    type:  bin", "    start: 0x00000040"]
    for seg in SEG_ORDER:
        us = cfgsegs[seg]
        r0, v0 = ot.segs[seg]
        out += [f"  - name:  {seg}", "    type:  code", f"    start: 0x{r0:08X}", f"    vram:  0x{v0:08X}"]
        for k in ("vram_symbol", "align", "subalign"):
            if k in us:
                out.append(f"    {k}: {us[k]}")
        if "bss_size" in us:
            bss_lo = ot.vram(seg, ot.rom_end(seg))
            out.append(f"    bss_size: {hx(mp.bss_end_ot[seg] - bss_lo)}")
        out.append("    subsegments:")
        es = [e for e in mp.ents if e["seg"] == seg and e["sec"] != ".bss" and e["eu"] is not None
              and e["status"] in ("same", "differs")]
        gaps = [(lo, hi, k) for k, g in mp.unexplained.items() if k.split(":")[0] == seg for lo, hi in g]
        rows = [(e["eu"], 0, e) for e in es] + [(lo, 1, (lo, hi, k)) for lo, hi, k in gaps]
        rows.sort(key=lambda r: (r[0], r[1]))
        for pos, kind, x in rows:
            if kind == 1:
                lo, hi, k = x
                if k.endswith(":data"):
                    before = [e for e in es if e["eu"] < lo and e["sec"] != ".text"]
                    typ = "rodata" if before and before[-1]["sec"] == ".rodata" else "data"
                else:
                    typ = "asm"
                nm = extra_names.get(lo)
                out.append(entry_line(typ, lo, nm) + f"  # {hx(hi - lo)} bytes that no US object has")
                continue
            e = x
            out.append(entry_line(e["type"], e["eu"], e["name"], e["extra"]))
            if e.get("merged"):
                out.append(f"      # also inside the entry above (boundary not found): {', '.join(e['merged'])}")
        bss = sorted((e for e in mp.ents if e["seg"] == seg and e["sec"] == ".bss"), key=lambda e: e["eu"])
        for i, e in enumerate(bss):
            nxt = bss[i + 1]["eu"] if i + 1 < len(bss) else mp.bss_end_ot[seg]
            if nxt == e["eu"]:  # no bss here (splat would put the next object's labels in an empty entry)
                out.append(f"      # {e['name'] or 'bss'}: no bss in this version (0x{e['size']:X} bytes in US)")
                continue
            name = e["name"]
            if e["type"] == "bss" and name and re.fullmatch(r"bss_[0-9A-F]{8}", name):
                name = f"bss_{e['eu']:08X}"  # an unnamed asm block is named by its address in this version
            out.append(entry_line(e["type"], ot.rom_end(seg), name, e["extra"], vram=e["eu"]))
    out += ["", f"  - [0x{ot.end:X}] # end of file", ""]
    path.write_text("\n".join(out))


def objects_status(mp):
    """{object name: [(section, status)]} of the named entries."""
    st = collections.defaultdict(list)
    for e in mp.ents:
        if e["name"] and e["type"] not in ("asm", "data", "rodata", "bss"):
            st[e["name"]].append((e["sec"], e["status"]))
    return st


def write_unmatched(mp, path):
    st = objects_status(mp)
    bad = sorted(n for n, ss in st.items() if any(x != "same" for _, x in ss))
    head = [f"# The objects that the {mp.ver.upper()} build takes from this ROM's asm, not from conker/src (one per line).",
            "# tools/unmatched.py turns their entries in conker." + mp.ver + ".yaml into asm, data, rodata and bss.",
            "# Remove a line when the shared source builds that object byte-identically for this version too.",
            "# The list only shrinks: CONTRIBUTING.md, \"Versions\"."]
    path.write_text("\n".join(head + bad) + "\n")
    return st, bad


def opt_flags():
    """(name -> OPT_FLAGS of the objects the Makefile sets them for, [(pattern, flags)]) and the ultralib
    sources (libc/ and gu/ at -O3, os/ and io/ at -O1)."""
    mk = (M / "Makefile").read_text()
    exact, pats = {}, []
    for path, flags in re.findall(r"^\$\(BUILD_DIR\)/\$\(SRC_DIR\)/(\S+?)(?:\.c)?\.o: OPT_FLAGS := (.+)$", mk, re.M):
        (pats.append((path, flags.strip())) if "%" in path else exact.__setitem__(path, flags.strip()))
    for s in re.findall(r"\b((?:libc|gu|os|io)/\w+)\b", (M / "ultralib.mk").read_text()):
        exact.setdefault(f"libultra/{s}", "-O3" if s.split("/")[0] in ("libc", "gu") else "-O1")
    return exact, pats


def min_insns(name, flags):
    """The fewest instructions that asm-processor puts in a C copy for one function of the object (None:
    it does not support the object's flags)."""
    import fnmatch
    exact, pats = flags
    f = exact.get(name) or next((fl for p, fl in pats if fnmatch.fnmatch(name, p.replace("%", "*"))), "-O2 -g3")
    if "-O3" in f:
        return None
    return 4 if f.split()[0] == "-g" else 2


def folded(name, us_names):
    """True if the C file of object `name` defines a function that the US build has no symbol for (a static
    function that IDO declared before defining it, or an empty pad): the version's asm cuts the functions
    elsewhere than the US names do, so the C copy of tools/unmatched.py cannot swap them one by one."""
    import unmatched
    import devicecheck
    src = M / "src" / f"{name}.c"
    values = devicecheck.version_values(M)
    defs = unmatched.functions_in(src.read_text(), values["VERSION_US"], values)
    return any(n not in us_names for n, *_ in defs)


def classify(mp):
    """{object yaml name: (kind, [function lines], data from the ROM)} of the objects of the other version's
    split. kind: "shared" (shared source, with the listed functions from the ROM) or "whole" (the ROM's asm)."""
    flags = opt_flags()
    ent = {e["obj"]: e for e in mp.ents if e["sec"] == ".text" and e["obj"]}
    data = collections.defaultdict(list)
    for e in mp.ents:
        if e["sec"] != ".text" and e["name"] and e["type"] in (".data", ".rodata", ".bss"):
            data[e["name"]].append(e)
    out = {}
    for i, r in enumerate(mp.rows):
        nxt = mp.rows[i + 1]["start"] if i + 1 < len(mp.rows) and mp.rows[i + 1]["seg"] == r["seg"] else \
            mp.code[r["seg"]][1]
        r["size"] = nxt - r["start"]
    kinds = {e["obj"]: e["type"] for e in mp.ents if e["sec"] == ".text" and e["obj"]}
    for i, r in enumerate(mp.rows):
        r["prev_hasm"] = i > 0 and kinds.get(mp.rows[i - 1]["owner"]) == "hasm"
    for r in mp.rows:
        if r["owner"].startswith("+"):
            continue
        e = ent[r["owner"]]
        fs = mp.objs[r["owner"]]
        own = [d for d in r["routines"] if d["us"] is None]
        same = [f for f in fs if f["how"] == "same"]
        lines = [f["name"] for f in fs if f["how"] != "same"] + \
                [f"func_{mp.ver}_{mp.ot.vram(d['seg'], d['start']):08X}" for d in own]
        mi = min_insns(e["name"], flags)
        swap_bad = e["type"] == "c" and lines and (mi is None or any(not re.fullmatch(r"\w+", n) for n in lines) or
                              folded(e["name"], {f["name"] for f in fs}) or
                              any((d["cend"] - d["start"]) // 4 < mi for d in r["routines"]
                                  if d["us"] is None or d["us"]["how"] != "same"))
        rom_data = bool(lines) or any(x["status"] != "same" for x in data[e["name"]])
        # a hand-written .s file holds its data too: it is shared only when all of it is equal
        # IDO puts no padding between the functions of one object: zero words inside the routines of a C
        # object's span are a file boundary, so the object is two files in this version
        if e["type"] == "c" and any(d["pend"] > d["cend"] for d in r["routines"][:-1]):
            swap_bad = True
        # an IDO object's code starts on a 16-byte address (the one before is padded), unless the code before
        # is hand-written: a start elsewhere is inside another object of this version
        if e["type"] == "c" and r["start"] % 16 and not r["prev_hasm"]:
            swap_bad = True
        # an object with nothing listed is the US object: its code has the US size
        whole = bool(e["type"] == "hasm" and (lines or rom_data) or e["type"] == "c" and (not same or swap_bad)
                     or not lines and r["size"] != e["size"])
        out[e["name"]] = ("whole" if whole else "shared", [] if whole else lines, rom_data)
    # hand-written files that branch to each other's labels are shared together or not at all
    defs, refs = {}, collections.defaultdict(set)
    for p in (M / "src").rglob("*.s"):
        n = str(p.relative_to(M / "src"))[:-2]
        t = p.read_text(errors="replace")
        for lab in re.findall(r"^\s*(?:glabel|\.globl)\s+(\.L\w+)", t, re.M):
            defs[lab] = n
        refs[n] = set(re.findall(r"[\s,](\.L[0-9A-F]{8}\w*)\b", t))
    changed = True
    while changed:
        changed = False
        for n, rs in refs.items():
            others = {defs[x] for x in rs if x in defs and defs[x] != n}
            for o in others:
                a, b = out.get(n), out.get(o)
                if (a is None or a[0] == "whole") != (b is None or b[0] == "whole"):
                    for k in (n, o):
                        if k in out and out[k][0] != "whole":
                            out[k] = ("whole", [], out[k][2])
                            changed = True
    # objects with data and no code (a C file of tables): their data is the ROM's unless all of it is equal
    texts = {e["name"] for e in mp.ents if e["sec"] == ".text"}
    for n, es in data.items():
        if n not in texts and n not in mp.absent and any(x["eu"] is not None for x in es):
            out[n] = ("shared", [], any(x["status"] != "same" for x in es))
    return out


def write_yaml_func(mp, path, cls):
    ver, ot = mp.ver, mp.ot
    V = ver.upper()
    cfgsegs = {s["name"]: s for s in mp.cfg["segments"] if isinstance(s, dict) and "name" in s}
    ent = {e["obj"]: e for e in mp.ents if e["sec"] == ".text" and e["obj"]}
    out = [f"sha1: {(M / f'conker.{ver}.sha1').read_text().split()[0]}", "",
           f"# The {V} split: the US objects at their {V} addresses, in {V} link order, mapped function by",
           f"# function (tools/vermap.py {ver}), then kept by hand like conker.us.yaml. unmatched.{ver}.txt lists",
           "# what the shared source does not build yet: whole objects, single functions (tools/unmatched.py",
           "# swaps each one for this ROM's asm) and objects whose data is the ROM's. An entry named",
           f"# {ver}_<address> is code or data that only this version has.",
           "", "options:", "  platform: n64", "  basename: conker", f"  target_path: conker.{ver}.bin",
           "  base_path: .", "  compiler: IDO", "  hasm_in_src_path: True", "  generated_c_preamble: |",
           "    #include <ultra64.h>", '    #include "structs.h"', f"  symbol_addrs_path:   symbol_addrs.{ver}.txt",
           f"  undefined_funcs_auto_path: undefined_funcs_auto.{ver}.txt",
           f"  undefined_syms_auto_path: undefined_syms_auto.{ver}.txt",
           f"  build_path: build/{ver}", f"  asm_path: asm/{ver}", f"  ld_script_path: conker.{ver}.ld",
           f"  # a symbol with no US name is named by its {V} address with a version tag: func_{ver}_<addr>,",
           f"  # D_{ver}_<addr> (an untagged address name is a US name: tools/RENAMING.md)",
           f"  symbol_name_format: {ver}_$VRAM", f"  symbol_name_format_no_rom: {ver}_$VRAM",
           "  # the asm of every function of a C object (asm/" + ver + "/matchings/): tools/unmatched.py swaps a",
           "  # listed function for it. A C object's .rodata is its own or the ROM's, never moved into functions.",
           "  disassemble_all: True", "  migrate_rodata_to_functions: False",
           "", "  auto_link_sections: []", "  string_encoding: ASCII", "", "segments:",
           "  - name:  header", "    type:  header", "    start: 0x00000000",
           "  - name:  boot", "    type:  bin", "    start: 0x00000040"]
    for seg in SEG_ORDER:
        us = cfgsegs[seg]
        r0, v0 = ot.segs[seg]
        out += [f"  - name:  {seg}", "    type:  code", f"    start: 0x{r0:08X}", f"    vram:  0x{v0:08X}"]
        for k in ("vram_symbol", "align", "subalign"):
            if k in us:
                out.append(f"    {k}: {VERSIONS[ver].get(k, {}).get(seg, us[k])}")
        if "bss_size" in us:
            out.append(f"    bss_size: {hx(mp.bss_end_ot[seg] - ot.vram(seg, ot.rom_end(seg)))}")
        out.append("    subsegments:")
        rows = []
        if seg in mp.code:
            for r in mp.rows:
                if r["seg"] != seg:
                    continue
                if r["owner"].startswith("+"):
                    rows.append((r["start"], entry_line("asm", r["start"], f"{ver}_{r['owner'][1:]}")
                                 + f"  # only {V} has this code"))
                else:
                    e = ent[r["owner"]]
                    rows.append((r["start"], entry_line(e["type"], r["start"], e["name"])))
        # splat links a segment's .data entries before its .rodata entries; a .data entry at or after the
        # first .rodata (in this version's order) goes with them (linker_section_order), an unnamed one is rodata
        des = [e for e in mp.data_ents if e["oseg"] == seg and e["eu"] is not None and e["status"] in ("same", "differs")]
        first_ro = min([e["eu"] for e in des if e["sec"] == ".rodata" or e["extra"].get("linker_section_order")]
                       + [lo for lo, hi in mp.unexplained.get(seg, []) if any(
                           x["eu"] < lo and x["sec"] == ".rodata" for x in des)] + [1 << 32])
        for e in des:
            late = e["eu"] >= first_ro
            if e["name"] in mp.absent:   # data of an object that this version's code does not have
                typ = "rodata" if late or e["sec"] == ".rodata" else "data"
                rows.append((e["eu"], entry_line(typ, e["eu"], None) + f"  # in US: {e['name']}"))
                continue
            extra = {k: v for k, v in e["extra"].items() if k != "linker_section_order"}
            if late and e["sec"] == ".data":
                line = "      - {" + f"start: {hx(e['eu'])}, type: {e['type']}, name: {e['name']}, " \
                       "linker_section_order: .rodata}"
            else:
                line = entry_line(e["type"], e["eu"], e["name"], extra)
            if e.get("merged"):
                line += f"  # also holds: {', '.join(n or 'data' for n in e['merged'])}"
            rows.append((e["eu"], line))
        for lo, hi in mp.unexplained.get(seg, []):
            typ = "rodata" if lo >= first_ro else "data"
            rows.append((lo, entry_line(typ, lo, None) + f"  # {hx(hi - lo)} bytes that no US object has"))
        rows.sort(key=lambda t: t[0])
        out += [l for _, l in rows]
        if seg in ("init_data", "game_data"):
            bss = sorted((e for e in mp.ents if e["sec"] == ".bss" and e["oseg"] == seg), key=lambda e: e["eu"])
            lo = ot.vram(seg, ot.rom_end(seg))
            if bss and bss[0]["eu"] > lo:   # bss that no US object explains
                out.append(entry_line("bss", ot.rom_end(seg), f"bss_{lo:08X}", None, vram=lo))
            for i, e in enumerate(bss):
                nxt = bss[i + 1]["eu"] if i + 1 < len(bss) else mp.bss_end_ot[seg]
                if nxt <= e["eu"]:
                    out.append(f"      # {e['name'] or 'bss'}: no bss in this version (0x{e['size']:X} bytes in US)")
                    continue
                name, typ = e["name"], e["type"]
                if typ == "bss" and name and re.fullmatch(r"bss_[0-9A-F]{8}", name) or name in mp.absent:
                    name, typ = f"bss_{e['eu']:08X}", "bss"
                out.append(entry_line(typ, ot.rom_end(seg), name, e["extra"], vram=e["eu"]))
    out += ["", f"  - [0x{ot.end:X}] # end of file", ""]
    path.write_text("\n".join(out))


def write_unmatched_func(mp, path, cls):
    V, ver = mp.ver.upper(), mp.ver
    whole = sorted([n for n, c in cls.items() if c[0] == "whole"] +
                   [f"{ver}_{r['owner'][1:]}" for r in mp.rows if r["owner"].startswith("+")])
    funcs = sorted(f"{n}:{f}" for n, c in cls.items() for f in c[1])
    data = sorted(f"{n}:.data" for n, c in cls.items() if c[0] == "shared" and c[2])
    lines = [f"# What the {V} build takes from this ROM's asm, not from conker/src (tools/unmatched.py). The list only",
             "# shrinks: CONTRIBUTING.md, \"Versions\". Remove a line when the shared source builds that part",
             "# byte-identically for this version too.",
             "#",
             "# Whole objects (yaml names): their code and data are the ROM's asm."] + whole + [
             "",
             "# Functions (object:function): the build swaps each one for its asm (asm/" + ver + "/matchings/) in a",
             f"# copy of the object's C file. A US function that {V} does not have is left out of that copy; a",
             f"# function that only {V} has (func_{ver}_<address>) is added there."] + funcs + [
             "",
             "# Data (object:.data): the object's .data, .rodata and .bss are the ROM's."] + data
    path.write_text("\n".join(lines) + "\n")
    return whole, funcs, data


LINKER_NAME = re.compile(r"^\w+_(TEXT|DATA|RODATA|BSS|ROM|VRAM|bss_VRAM)(_START|_END|_SIZE)?$|_VRAM_END$")


def write_symbols(mp, sm, path):
    """symbol_addrs.<v>.txt (one name per address: splat refuses two). Returns the second names of an
    address (labels like fsin of __sinf), which undefined_syms.<v>.txt aliases to the first."""
    extra = VERSIONS[mp.ver].get("symbols", {})
    us_names = set(re.findall(r"^\s*(\w+)\s*=", (M / "symbol_addrs.us.txt").read_text(), re.M))
    hand = set(re.findall(r"^\s*(\.?\w+)\s*=", (M / "undefined_syms.us.txt").read_text(), re.M))
    by_addr = collections.defaultdict(list)
    for n, (a, f) in sm.items():
        if not LINKER_NAME.search(n) and n not in hand:
            by_addr[a].append((n, f))
    for n, a in extra.items():
        by_addr[a].append((n, True))
    lines = [f"// The US names at their {mp.ver.upper()} addresses (tools/vermap.py {mp.ver}; kept by hand after).",
             "// A shared function or global keeps its US name, even an address name (func_/D_): see tools/RENAMING.md."]
    aliases = []
    for a in sorted(by_addr):
        names = sorted(by_addr[a], key=lambda t: (t[0] not in us_names, t[0]))
        n, f = names[0]
        lines.append(f"{n} = 0x{a:08X};" + (" // type:func" if f else ""))
        aliases += [(m, n) for m, _ in names[1:]]
    path.write_text("\n".join(lines) + "\n")
    return aliases


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("version", choices=sorted(VERSIONS))
    ap.add_argument("--write", action="store_true")
    ap.add_argument("--force", action="store_true", help="replace the committed (hand-edited) files")
    a = ap.parse_args()
    mp = (FuncMapper if VERSIONS[a.version].get("func") else Mapper)(a.version)
    mp.run()
    st = collections.Counter((e["sec"], e["status"]) for e in mp.ents)
    for k in sorted(st, key=str):
        print(k, st[k])
    for k, g in mp.unexplained.items():
        for lo, hi in g:
            print(f"unexplained {k}: 0x{lo:X}-0x{hi:X} ({hi - lo:#x})")
    sm = mp.symbol_map()
    print("symbols mapped", len(sm), "functions", sum(1 for v in sm.values() if v[1]))
    if a.write:
        names = (f"conker.{a.version}.yaml", f"symbol_addrs.{a.version}.txt", f"unmatched.{a.version}.txt")
        out = M
        if any((M / n).exists() for n in names) and not a.force:
            out = M / "build" / a.version / "vermap"
            out.mkdir(parents=True, exist_ok=True)
            print(f"the committed files exist (and are edited by hand): writing to {out} (--force replaces them)")
        if isinstance(mp, FuncMapper):
            cls = classify(mp)
            write_yaml_func(mp, out / names[0], cls)
            aliases = write_symbols(mp, sm, out / names[1])
            whole, funcs, data = write_unmatched_func(mp, out / names[2], cls)
            print(f"objects: {len(cls)} US objects, {sum(1 for c in cls.values() if c[0] == 'shared')} shared; "
                  f"listed: {len(whole)} whole, {len(funcs)} functions, {len(data)} data")
        else:
            write_yaml(mp, out / names[0])
            aliases = write_symbols(mp, sm, out / names[1])
            st, bad = write_unmatched(mp, out / names[2])
            print(f"objects: {len(st)}, equal in every section {len(st) - len(bad)}, listed as unmatched {len(bad)}")
        print("second names (alias them in undefined_syms):", ", ".join(f"{x} = {y}" for x, y in aliases))
    return mp, sm


if __name__ == "__main__":
    main()
