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
   conker/unmatched.VERSION.txt: every object that is not equal in all its sections.

The split is a starting point that later waves edit by hand like the US yaml. Run it again only to
start over: --write puts the files in conker/build/VERSION/vermap/ when the committed ones exist, and
replaces the committed ones only with --force. Nothing here reads or writes ROM bytes into the
repository: the outputs are addresses.
"""
import argparse, collections, re, struct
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
    mp = Mapper(a.version)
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
        write_yaml(mp, out / names[0])
        aliases = write_symbols(mp, sm, out / names[1])
        print("second names (alias them in undefined_syms):", ", ".join(f"{x} = {y}" for x, y in aliases))
        st, bad = write_unmatched(mp, out / names[2])
        print(f"objects: {len(st)}, equal in every section {len(st) - len(bad)}, listed as unmatched {len(bad)}")
    return mp, sm


if __name__ == "__main__":
    main()
