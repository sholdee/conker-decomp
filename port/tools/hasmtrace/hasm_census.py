#!/usr/bin/env python3
"""Make the US assembly census from entries.py, the attract trace, and the matching ELF."""

import argparse
import csv
import json
import re
import struct
import subprocess
import sys
from bisect import bisect_right
from collections import defaultdict
from pathlib import Path

import entries
from analyze import HARDWARE

sys.path.insert(0, str(entries.REPO / "port/tools/equiv"))
from deep import defined_functions
from harness import load_specs
from image import Elf


# entries.py attaches the first label to the next annotated instruction. The second
# label is spelled as a nop but holds sample zero. Both are read as data by the bones code.
TEXT_DATA = {"gQuarterSineTable", "gQuarterSineTableStart"}

# The first census measured the C callers of these direct calls. The call itself
# could take a branch that did not run. Keep that distinction in the class column.
ATTRACT_CALLERS = {
    "boot_debugTrap": "n_alAdpcmPull",
    "collision_updateActorHitMesh": "actor_updateObject",
    "gfx_copyDlCulled": "view_buildWorldDisplayList",
    "math_mtxIdentity": "gfx_updateObjectMatrices",
    "math_dot3": "camera_updateFollow",
    "math_seedRandom": "game_beginFrame",
    "debug_fatalTrap": "heap_alloc",
}
WAVES = ("prop_waveVerticesWeighted", "prop_waveVertices", "prop_waveVerticesMode1",
         "prop_waveVerticesMode1Weighted", "prop_waveVerticesMode2Weighted")
ATTRACT_CALLERS.update(dict.fromkeys(WAVES, "prop_updateWaveDeformers"))

# Source paths for entries that the trace can miss. The first element is also the
# owning routine for a continuation when the owner is hand-written.
STATIC = {
    "view_getQuadViewDepth": "env_drawSky -> gSkyDrawFuncs[4] -> env_drawSkybox -> env_drawSkyFace",
    "effect_drawStarField": "env_drawSky -> gSkyDrawFuncs[1] -> screen_drawStarSky",
    "colourfb_toGreyscale": "colourfb_drawScreenEffects -> gScreenEffectDrawProcs[2] -> particle_drawGreyscaleScreen",
    "script_exitTask": "script_command -> gScriptCommandHandlers -> script_taskCommand",
    "anim_copyRootMtx": "anim_buildBoneMatrices -> branch on empty bone count",
    "D_150A4AF4": "collision_transformPropTris -> return via $ra from shared ground code",
    "D_150A5070": "collision_gatherActorGroundTris -> return via $ra from shared ground code",
    "func_150ABD20": "collision_resolveMapWalls -> jal from the wall test",
    "func_150AC480": "collision_findLedge -> frame slot 0x1D8 -> jr",
}
WAVE_TAILS = ("D_150A75BC", "D_150A75F0", "D_150A760C", "D_150A7624", "D_150A763C", "D_150A7654")
STATIC.update(dict.fromkeys(WAVE_TAILS, "prop_waveVerticesMode2Weighted -> func_150A76F0 -> jr $v0"))

DEAD = {"libc_fillBytes", "math_mtxScale"}
WALL_MAP = {"D_150AB4A8", "D_150AB5C8", "func_150AB644", "func_150AB6F0", "D_150AB988", "func_150ABD20",
            "func_150AC1C4", "D_150AC2AC", "func_150AC344"}
OWNERS = {name: "collision_resolveMapWalls" for name in WALL_MAP}
OWNERS.update(dict.fromkeys(("D_150AB40C", "D_150AB60C", "func_150AC480", "D_150AC9B0"), "collision_findLedge"))
OWNERS.update(dict.fromkeys(WAVE_TAILS, "prop_waveVerticesMode2Weighted"))
OWNERS.update({"D_150A3B88": "collision_gatherGroundTris", "D_150A44DC": "collision_gatherPropGroundTris",
               "D_150A4AF4": "collision_transformPropTris", "D_150A5070": "collision_gatherActorGroundTris",
               "math_storeTransformW": "math_transformPointW", "anim_copyRootMtx": "anim_buildBoneMatrices"})
PILOT_ORDER = ("func_150183D0", "zone_buildCodeTree", "collision_findPropsAt", "effect_drawQuadFx", *WAVES,
               "collision_updateActorHitMesh", "gfx_copyDlCulled")

# The site selects this field of the table. Counts and strides come from the US
# initializers and ObjType in include/structs.h. The rows include null slots.
TABLE_SITES = {
    0x15013078: ("gZoneSpawnHandlers", 26, 4, 0),
    0x1509BF90: ("gScriptQueryHandlers", 15, 4, 0),
    0x1509C100: ("gScriptCommandHandlers", 15, 4, 0),
    0x150A986C: ("gAnimModAngle", 5, 8, 8),  # indices 1 through 5, the five angle callbacks
    0x150ADFFC: ("gScriptBuiltins", 15, 4, 0),
    0x1511027C: ("gSkyDrawFuncs", 5, 4, 0),
    0x1515FEF0: ("gScreenEffectDrawProcs", 3, 4, 0),
    0x15160058: ("gScreenEffectUpdateProcs", 2, 4, 0),
    0x151600C0: ("gScreenEffectMessageProcs", 3, 4, 0),
    0x15167098: ("gObjectFrameHooks", 3, 4, 0),
}
for site, offset in ((0x15167170, 0), (0x15167298, 4), (0x1516746C, 12), (0x15167784, 20),
                     (0x151677F8, 8), (0x151678B0, 8), (0x15167918, 32), (0x1516916C, 28),
                     (0x15169360, 28), (0x15169520, 28), (0x15169774, 40), (0x151697DC, 44)):
    TABLE_SITES[site] = ("gObjectTypes", 0x68, 0x34, offset)


def tsv(path, fields, rows):
    with path.open("w", newline="") as stream:
        writer = csv.writer(stream, delimiter="\t", lineterminator="\n")
        writer.writerow(fields.split())
        writer.writerows(rows)


def rows(path):
    with path.open(newline="") as stream:
        return list(csv.DictReader(stream, delimiter="\t"))


def symbols(elf):
    text = (entries.REPO / "conker/symbol_addrs.us.txt").read_text()
    out = {name: int(addr, 16) for name, addr in re.findall(r"(?m)^([.\w]+) = (0x[\da-fA-F]+);", text)}
    nm = subprocess.check_output(["nm", "-n", str(elf)], text=True)
    for line in nm.splitlines():
        addr, _, name = line.split(maxsplit=2)
        out[name] = int(addr, 16)
    return out


def chunks(elf, start, end):
    """Yield the aligned, loaded words in the requested half-open range."""
    for base, data in elf.sections:
        lo, hi = max(base, start), min(base + len(data), end)
        if lo < hi:
            for i, (word,) in enumerate(struct.iter_unpack(">I", data[lo - base:hi - base])):
                yield lo + 4 * i, word


def data_references(elf, addresses, syms):
    code_ranges = [(syms[seg + "_TEXT_START"], syms[seg + "_TEXT_END"]) for seg in ("init", "game", "debugger")]
    refs = defaultdict(list)
    for base, data in elf.sections:
        if base < 0x10001000:
            continue
        for site, word in chunks(elf, base, base + len(data)):
            if word in addresses and not any(lo <= site < hi for lo, hi in code_ranges):
                refs[word].append(site)
    return refs


def loaded_references(elf, addresses, syms):
    """Find address candidates formed by nearby lui and addiu, daddiu, or ori."""
    refs = defaultdict(list)
    for seg in ("init", "game", "debugger"):
        upper = {}
        for site, word in chunks(elf, syms[seg + "_TEXT_START"], syms[seg + "_TEXT_END"]):
            op, rs, rt, imm = word >> 26, (word >> 21) & 31, (word >> 16) & 31, word & 0xFFFF
            if op == 15:
                upper[rt] = (site, imm << 16)
            elif op in (9, 13, 25) and rs in upper and site - upper[rs][0] <= 48:
                lo = imm - 0x10000 if imm >= 0x8000 and op != 13 else imm
                addr = (upper[rs][1] + lo) & 0xFFFFFFFF
                if addr in addresses:
                    refs[addr].append(site)
                upper.pop(rt, None)
    return refs


def source_references(names, files):
    """Find any use of a dead candidate in a US C or assembly source."""
    refs = defaultdict(list)
    pattern = re.compile(r"\b(?:" + "|".join(sorted(names)) + r")\b")
    src = entries.REPO / "conker/src"
    for path in sorted([*src.rglob("*.c"), *(src / (name + ".s") for name in files)]):
        code = re.sub(r"/\*.*?\*/|//[^\n]*", "", path.read_text(), flags=re.S)
        # Label definitions do not use their own address.
        code = re.sub(r"(?m)^\s*(?:glabel|\.globl)\s+\S+", "", code)
        for name in sorted(set(pattern.findall(code))):
            refs[name].append(path.relative_to(entries.REPO).as_posix())
    return refs


def trace_evidence(hits, sites):
    """Find observed entries and call targets with a matching return address."""
    first, observed = {}, defaultdict(set)
    for hit in hits:
        target, pc = int(hit["entry"], 16), int(hit["ra"], 16) - 8
        frame = int(hit["first_frame"])
        first[target] = min(frame, first.get(target, frame))
        if (sites.get(pc) == "jalr" and hit["name"] not in OWNERS
                and hit["name"] not in {"__osException", "__osExceptionPreamble"}):
            observed[pc].add(target)
    return first, observed


def register_value(read_word, site, reg, lower):
    """Follow nearby register definitions. Values are (constant, has unknown index, memory load)."""
    if reg == 0:
        return 0, False, False
    for pc in range(site - 4, lower - 1, -4):
        word = read_word(pc)
        if word is None:
            break
        op, rs, rt = word >> 26, (word >> 21) & 31, (word >> 16) & 31
        rd, fn, imm = (word >> 11) & 31, word & 63, word & 0xFFFF
        lo = imm - 0x10000 if imm >= 0x8000 else imm
        if op in (2, 3) or (op == 0 and fn in (8, 9)):
            break
        if op == 15 and rt == reg:
            return imm << 16, False, False
        if op in (8, 9, 13, 25, 35, 39) and rt == reg:
            base, indexed, loaded = register_value(read_word, pc, rs, lower)
            if loaded:
                break
            value = base | imm if op == 13 else base + lo
            return value & 0xFFFFFFFF, indexed, op in (35, 39)
        if op == 0 and fn in (32, 33, 37, 44, 45) and rd == reg:
            left, left_index, left_load = register_value(read_word, pc, rs, lower)
            right, right_index, right_load = register_value(read_word, pc, rt, lower)
            if left_load or right_load or (left_index and right_index):
                break
            value = left | right if fn == 37 else left + right
            return value & 0xFFFFFFFF, left_index or right_index, False
        # Stop at writes we do not model. Branches and stores have no result
        # here. A branch can affect the origin, so this pass only gives hints.
        if ((op == 0 and rd == reg) or (op in (10, 11, 12, 14, 24, 26, 27, 32, 33, 34, 36, 37, 38, 55)
                                       and rt == reg) or (op in (16, 17) and rs in (0, 1, 2) and rt == reg)):
            break
    return 0, True, False


def pointer_hint(elf, site, read_word, names, data_symbols, lower):
    """Report data that can supply a pointer. The memory can change before the call."""
    reg = (read_word(site) >> 21) & 31
    base, indexed, loaded = register_value(read_word, site, reg, lower)
    if not base:
        return set(), ""
    if not loaded:
        return ({base}, "nearby code address") if base in names and not indexed else (set(), "")
    if not indexed:
        target = read_word(base)
        return {target} & names.keys(), f"word loaded from {data_symbols.get(base, f'0x{base:08X}')}"
    if base not in data_symbols:
        return set(), f"indexed load from 0x{base:08X}"
    # The next data symbol limits the scan. A non-pointer ends the run.
    end = data_symbols.next_after(base)
    candidates = set()
    for _, target in chunks(elf, base, min(end, base + 512)):
        if target in names:
            candidates.add(target)
        elif target:
            break
    return candidates, "indexed load from " + data_symbols[base]


class DataSymbols(dict):
    def __init__(self, syms):
        super().__init__((pc, name) for name, pc in syms.items() if pc >= 0x80000000 and pc % 4 == 0)
        self.starts = sorted(self)

    def next_after(self, address):
        i = bisect_right(self.starts, address)
        return self.starts[i] if i < len(self.starts) else address + 4


def hardware(name, path, definitions):
    if name in {"debug_fatalTrap", "boot_debugTrap"}:
        return "platform stop through genstubs.py when referenced"
    if name == "boot_romEntry":
        return "port/src/platform/main.c enters boot_entry directly"
    if definitions.get(name):
        return "host replacement in " + ", ".join(definitions[name])
    if path.startswith("init/Boot/FaultDebugger") or name.startswith("boot_draw"):
        return "native fault handling replaces the N64 fault debugger"
    if "Paging/" in path or "TLB" in name:
        return "flat game memory in port/src/platform/main.c and host paging in port/src/platform/paging.c"
    if name == "__osSetCompare":
        return "host timer queue in port/src/platform/os.c"
    return "host thread and interrupt handling in port/src/platform/os.c"


def implementations():
    definitions = defaultdict(list)
    for path in sorted((entries.REPO / "port/src").rglob("*.c")):
        for name in defined_functions(path.read_text()):
            definitions[name].append(path.relative_to(entries.REPO).as_posix())
    specs = defaultdict(list)
    for spec in load_specs([]):
        module = spec.cases.__module__
        for name in {spec.entry, *spec.cover}:
            for path in definitions.get(spec.c_name, definitions.get(spec.entry, [])):
                specs[name].append(f"{path}; port/tools/equiv/specs/{module}.py:{spec.name}")
            if spec.entry == "sqrtf":
                specs[name].append("host sqrtf builtin; port/tools/equiv/specs/mathasm.py:sqrtf")
    return definitions, specs


def implementation(name, definitions, specs, wip):
    if name in wip:
        return "wip", wip[name]
    if name in WALL_MAP:
        # The wall spec compares the combined routine. These fragments have no
        # separate spec, and the ledge paths share some of their instructions.
        return "E", "port/src/asm/wallcollide.c; port/tools/equiv/specs/wallcollide.py:collision_resolveMapWalls (map path)"
    candidates = specs.get(name) or specs.get(OWNERS.get(name))
    if candidates:
        return "E", " | ".join(sorted(set(candidates)))
    if definitions.get(name):
        return "C", ", ".join(definitions[name])
    return "-", "no C version"


def summarize(group, insns):
    reached = set().union(*(r["seen"] for r in group))
    return {"rows": len(group), "routines": sum(not r["owner"] and r["cls"] != "data" for r in group),
            "instructions": len(reached), "files": len({insns[pc][0] for pc in reached})}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--elf", type=Path, default=entries.REPO / "conker/build/conker.us.elf")
    parser.add_argument("--out", type=Path, default=entries.REPO / "build/hasmtrace")
    parser.add_argument("--wip", action="append", default=[], metavar="NAME=EVIDENCE")
    args = parser.parse_args()
    out = args.out
    wip = dict(item.split("=", 1) for item in args.wip)
    files = entries.hasm_files()
    insns, order, labels, glabels, jlabels, _ = entries.parse(files)
    syms = symbols(args.elf)
    elf = Elf(args.elf)
    addresses = {syms.get(name, pc) for name, pc, _ in glabels}
    for name in TEXT_DATA:
        labels.pop(name, None)
        if syms[name] in insns:
            del insns[syms[name]]
            order.remove(syms[name])
    data = data_references(elf, addresses, syms)
    loaded = loaded_references(elf, addresses, syms)
    uses = source_references(DEAD, files)
    base = {r["name"]: r for r in rows(out / "routines.tsv")}
    tables = {name: [int(pc, 16) for pc in pcs.split()] for name, pcs in
              (line.split("\t") for line in (out / "tables.tsv").read_text().splitlines())}
    for name, count in (("gScriptOpHandlers", 31), ("gScriptBuiltins", 15)):
        tables[name] = [pc for _, pc in chunks(elf, syms[name], syms[name] + count * 4) if pc in insns]

    site_rows = [line.split("\t") for line in (out / "sites.tsv").read_text().splitlines()]
    site_kind = {int(pc, 16): op for pc, op, _, _ in site_rows}
    first, observed = trace_evidence(rows(out / "hits.tsv"), site_kind)
    direct = defaultdict(list)
    for site, op, operands, caller in site_rows:
        if op == "jal":
            direct[int(operands.split()[0], 16)].append((site, caller))

    names = {pc: name for name, pc in syms.items() if pc in insns}
    entries_by_addr = {pc: name for name, pc, _ in glabels if name not in TEXT_DATA}
    fn_names = {int(pc, 16): name for pc, _, name in (line.split("\t") for line in
                (out / "funcs.tsv").read_text().splitlines())}
    names.update(fn_names)
    names.update(entries_by_addr)
    names[syms["__osCleanupThread"] + 12] = "__osCleanupThread+0xC"
    data_symbols = DataSymbols(syms)
    read_word = entries.elf_reader(args.elf)
    start_by_function = {name: pc for pc, name in fn_names.items()}
    for name, pc, file in glabels:
        if name not in base and pc in data and not name.startswith("."):
            base[name] = {"name": name, "address": f"{pc:08X}", "file": file, "entered": "data pointer"}

    indirect = []
    reviewed_sites, unresolved = set(), set()
    for raw_pc, op, operands, caller in site_rows:
        if op != "jalr":
            continue
        pc = int(raw_pc, 16)
        targets = observed[pc]
        possible = set()
        source = "target register " + operands.split(",")[-1]
        reviewed = True
        if pc in TABLE_SITES:
            table, count, stride, offset = TABLE_SITES[pc]
            possible = {elf.word(syms[table] + i * stride + offset) for i in range(count)} - {0}
            source = f"{table} + 0x{offset:X} in each row"
        elif pc == 0x150AE180:
            script_tables = ("gScriptStartHandlers", "gScriptEndHandlers", "gScriptQueryHandlers",
                             "gScriptCommandHandlers")
            possible = {elf.word(syms[table] + i * 4) for table in script_tables for i in range(15)} - {0}
            source = ", ".join(script_tables)
        elif pc in (0x10007C80, 0x10007CCC):
            possible = {syms["__osCleanupThread"] + 12}
            source = "exceptasm.s loads __osCleanupThread + 0xC into $t0"
        else:
            reviewed = False
            lower = max(pc - 96, start_by_function.get(caller, 0))
            possible, detail = pointer_hint(elf, pc, read_word, names, data_symbols, lower)
            if detail:
                source += "; " + detail
        if reviewed and possible and targets <= possible:
            status = "I resolved"
            reviewed_sites.add(pc)
        else:
            status = "I unresolved"
            unresolved.add(pc)
        possible_names = " ".join(names.get(a, f"0x{a:08X}") for a in sorted(possible))
        observed_names = " ".join(names.get(a, f"0x{a:08X}") for a in sorted(targets))
        indirect.append((raw_pc, caller, "assembly" if pc in insns else "C", status, possible_names,
                         observed_names, source))
    tsv(out / "indirect.tsv", "site caller source_kind status possible_targets observed_targets evidence", indirect)

    definitions, specs = implementations()
    census = []
    for name, row in sorted(base.items(), key=lambda item: (item[1]["address"], item[0])):
        pc, file = int(row["address"], 16), row["file"]
        owner = OWNERS.get(name, "")
        seen = set()
        if name in TEXT_DATA:
            pc = syms[name]
            cls, reason = "data", "I sine-table data read by the bone code"
        else:
            seen, _, _ = entries.walk(pc, insns, order, labels, jlabels, tables)
            if file.startswith(HARDWARE):
                cls, reason = "hardware", "I " + hardware(name, file, definitions)
            elif pc in first:
                cls, reason = "attract", f"M first recorded at frame {first[pc]}"
            elif name == "debugger_readTlb":
                cls, reason = "debug", "I debugger_run in the ROM debugger segment"
            elif name in DEAD and not (direct[pc] or data[pc] or loaded[pc] or uses[name]):
                cls, reason = "dead", "I no direct call, loaded address, source use, or linked data pointer"
            elif name in ATTRACT_CALLERS or name in STATIC or owner:
                cls = "static"
                if name in ATTRACT_CALLERS:
                    reason = "I direct call from " + ATTRACT_CALLERS[name] + " (M caller ran in the first census)"
                else:
                    reason = "I " + STATIC.get(name, owner + " -> continuation or shared code")
            elif row["entered"] == "data pointer" and pc in tables["gScriptBuiltins"]:
                cls, reason = "static", "I taskset.c -> script_runTask -> gScriptBuiltins -> jalr at 150ADFFC"
            else:
                cls, reason = "unresolved", "I no reviewed path"
        if direct[pc]:
            reason += "; M jal from " + ", ".join(sorted({caller for _, caller in direct[pc]}))
        if data[pc]:
            reason += "; M linked data slots " + ", ".join(f"{slot:08X}" for slot in data[pc])
        if loaded[pc]:
            reason += "; M address-formation candidates at " + ", ".join(f"{site:08X}" for site in loaded[pc])
        if seen & unresolved:
            reason += "; I unresolved jalr at " + ", ".join(f"{site:08X}" for site in sorted(seen & unresolved))
        if seen & reviewed_sites:
            reason += "; I reviewed jalr at " + ", ".join(f"{site:08X}" for site in sorted(seen & reviewed_sites))
        status, version = implementation(name, definitions, specs, wip)
        census.append(dict(name=name, pc=pc, file=file + ".s", seen=seen, cls=cls, status=status, owner=owner,
                           evidence=reason + "; I " + version))

    tsv(out / "census.tsv", "routine address file instructions class status owner evidence",
        ((r["name"], f'{r["pc"]:08X}', r["file"], len(r["seen"]), r["cls"], r["status"], r["owner"], r["evidence"])
         for r in census))
    need = [r for r in census if r["cls"] in ("attract", "static")]
    priority = {name: i for i, name in enumerate(PILOT_ORDER)}
    missing = sorted((r for r in need if r["status"] == "-" and not r["owner"]),
                     key=lambda r: (r["cls"] != "attract" and r["name"] not in WAVES,
                                    priority.get(r["name"], len(priority)), len(r["seen"]), r["file"], r["name"]))
    tsv(out / "order.tsv", "routine file instructions class",
        ((r["name"], r["file"], len(r["seen"]), r["cls"]) for r in missing))
    totals = {cls: summarize([r for r in census if r["cls"] == cls], insns)
              for cls in sorted({r["cls"] for r in census})}
    totals.update(need=summarize(need, insns), status={status: summarize([r for r in need if r["status"] == status],
                  insns) for status in ("E", "C", "-", "wip")},
                  indirect={"sites": len(indirect), "unresolved": len(unresolved),
                            "with_candidates": sum(bool(row[4] or row[5]) for row in indirect)})
    output = json.dumps(totals, indent=2) + "\n"
    (out / "census-totals.json").write_text(output)
    print(output, end="")


if __name__ == "__main__":
    main()
