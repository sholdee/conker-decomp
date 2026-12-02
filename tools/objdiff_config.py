#!/usr/bin/env python3
"""objdiff_config.py — the objdiff project file of a matching build, for objdiff-cli's progress report.

    objdiff_config.py [--repo DIR] [--version V] [--copy]

Run it after a build whose sha1 checks pass. It reads the link map (conker/build/conker.us.map, or
conker/build/<v>/conker.<v>.map) and writes the objdiff project conker/objdiff/<v>/objdiff.json, with one
unit for each object that the init, game and debugger segments link:

- an object of src/ (C or hand-written asm): its target and its base are copies of the object,
  target/<object> and base/<object>. Its metadata gives the source file, `complete` (it is linked from
  source) and the categories: its segment, and "asm" for a hand-written .s file.
- an object of asm/ (data that stays extracted, or a version's ROM asm in conker/unmatched.<v>.txt): a
  target with no base, so the report counts it as not decompiled.
- except an extracted data object (conker/asm/data) that the data figures of tools/progress.py leave out:
  an asset or a piece of padding (ASSET_DATA and PADDING_DATA, by the ROM start in <start>.data.s or
  <start>.rodata.s, or the address in bss_<address>.bss.s; progress.set_aside). It gets no unit. Its linked
  size must be the one that progress.py lists, and each listed key must be the key of one linked object, or
  the script fails: a stale or renamed key would otherwise give the piece a unit without a word.
- an object of src/ with functions on that version's list (OBJECT:FUNCTION lines, debug and ECTS): the C copy of
  tools/unmatched.py holds the ROM's asm of those functions, so its base copy has no symbol for them
  (undefine_functions) and its unit is not `complete`. The report counts them as not matched, as
  tools/accounting.py does.

A section that the link discards (the map's "Discarded input sections") is not in the ROM, but its object
still has it; the copies give such a section of code or data the size 0, drop its relocations and put its
symbols at its start with the size 0 (drop_sections). EU discards the
0x10 .bss of n_synthesizer.c.o, which only US has. So the report's data figures are those of progress.json
and ACCOUNTING.md: total_data is the data in source plus the data still in extracted asm (US 519,304 bytes,
of which 518,136 are matched; EU 519,560, of which 518,392; the 1,168 others are the extracted pieces that
no object owns).

With --copy it also writes the copies (it replaces conker/objdiff/<v>/). The build's ROM matches the
original byte for byte, so its objects are the targets; CI makes the copies only after the sha1 checks
pass. Then:

    objdiff-cli report generate -p conker/objdiff/us -o report.json

The copies differ from the objects in two ways: a discarded section of code or data is empty (above), and a
symbol that ends past its section is cut at the section's end (clamp_symbol_sizes), because objdiff refuses
such an object. That cuts 22 symbols in US and 24 in EU: gFontBitmaps, and section symbols (.data, .rodata,
.bss, and in EU two .text) whose size runs 4 to 12 bytes past their section, which is about the alignment
padding that tools/rodata_extern.py trims. (The symbols of an emptied section are already at its start with
the size 0.) No byte
of the ROM's code or data changes. No ROM bytes go into objdiff.json or the report: they hold names, sizes,
addresses and match percentages. conker/expected/ (the golden objects of asm-differ) is not
touched.
"""
import argparse
import json
import re
import shutil
import struct
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))  # -I leaves the script's directory out
import progress  # noqa: E402  (its set_aside: the assets and padding that the data figures leave out)

SEGMENTS = ("init", "game", "debugger")
# debug links its base spawn tables (basespawns.c, ROM-only data) in their own output section after the
# debugger's; US, EU and ECTS have them in the debugger segment. They count as debugger data, as in progress.py.
SEGMENT_OF = {"basespawns": "debugger"}
CATEGORIES = [
    {"id": "init", "name": "Init segment (boot, audio, OS, libultra)"},
    {"id": "game", "name": "Game segment"},
    {"id": "debugger", "name": "Debugger segment"},
    {"id": "asm", "name": "Hand-written assembly"},
]


MAP_SECTION = re.compile(r"^ (\.\S+)?\s+0x[0-9a-f]+\s+0x([0-9a-f]+)\s+(\S+\.o)$")


def linked_objects(map_path):
    """[(object, segment, size)] in link order, for the objects in the init, game and debugger output
    sections; size is the sum of the object's input sections there (for an extracted data object, its one
    .data, .rodata or .bss)."""
    out, sizes, seg, in_map = [], {}, None, False
    for line in map_path.read_text().splitlines():
        in_map = in_map or line.startswith("Linker script and memory map")
        if not in_map:
            continue  # the map lists the discarded input sections first: only the memory map is linked
        m = re.match(r"^\.(\w+)\s", line)
        if m:  # an output section: .init, .init_data, .init_data_bss, .game, ..., .debugger
            seg = m.group(1).split("_")[0]
            seg = SEGMENT_OF.get(seg, seg)
            seg = seg if seg in SEGMENTS else None
            continue
        m = MAP_SECTION.match(line)
        if m and m.group(1) and seg and int(m.group(2), 16):
            obj = m.group(3)
            if obj not in sizes:
                sizes[obj] = 0
                out.append([obj, seg])
            sizes[obj] += int(m.group(2), 16)
    return [(obj, seg, sizes[obj]) for obj, seg in out]


def discarded_sections(map_path):
    """{object: {section: size}}: the input sections with bytes that the link discards (the map's "Discarded
    input sections"; /DISCARD/ in the linker script). An object keeps them, so the copies drop them
    (drop_sections): EU discards the 0x10 .bss of n_synthesizer.c.o, which EU does not have."""
    out, name, in_list = {}, None, False
    for line in map_path.read_text().splitlines():
        if line.startswith("Discarded input sections"):
            in_list = True
            continue
        if line.startswith(("Memory Configuration", "Linker script and memory map")):
            break
        if not in_list:
            continue
        m = re.match(r"^ (\.\S+)$", line)  # a long name: its address, size and object are on the next line
        if m:
            name = m.group(1)
            continue
        m = MAP_SECTION.match(line)
        if m:
            sec = m.group(1) or name
            if sec and int(m.group(2), 16):
                out.setdefault(m.group(3), {})[sec] = int(m.group(2), 16)
        name = None
    return out


def elf_sections(data):
    """[(name, header offset, sh_type, sh_flags, sh_size)] of the ELF object `data` (big-endian ELF32)."""
    shoff, = struct.unpack_from(">I", data, 0x20)
    shentsize, shnum, shstrndx = struct.unpack_from(">HHH", data, 0x2E)
    strtab = struct.unpack_from(">10I", data, shoff + shstrndx * shentsize)[4]
    out = []
    for i in range(shnum):
        off = shoff + i * shentsize
        st_name, sh_type, sh_flags, _, _, sh_size = struct.unpack_from(">6I", data, off)
        name = data[strtab + st_name:data.index(b"\0", strtab + st_name)].decode()
        out.append((name, off, sh_type, sh_flags, sh_size))
    return out


SHF_ALLOC, SHT_PROGBITS, SHT_SYMTAB, SHT_NOBITS, SHT_RELA, SHT_REL = 0x2, 1, 2, 8, 4, 9


def drop_sections(data, discarded):
    """The ELF object `data` with each section of code or data (allocated PROGBITS or NOBITS: what the report
    counts) that `discarded` names ({name: size}, from the map) made empty (size 0), so that the report counts
    only the bytes that the ROM has; clamp_symbol_sizes then cuts its symbols. [(name, size)]. Fails if the
    map's size is not the section's. Other discarded sections (.reginfo, .mdebug, ...) are not counted and
    stay as they are."""
    cut, emptied = [], set()
    secs = elf_sections(data)
    for i, (name, off, sh_type, flags, size) in enumerate(secs):
        if name in discarded and flags & SHF_ALLOC and sh_type in (SHT_PROGBITS, SHT_NOBITS) and size:
            if size != discarded[name]:
                raise SystemExit(f"objdiff_config.py: discarded {name} is 0x{discarded[name]:X} bytes in the map, "
                                 f"0x{size:X} in the object")
            struct.pack_into(">I", data, off + 20, 0)
            cut.append((name, size))
            emptied.add(i)
    # The relocations and the symbols of an emptied section go too (the .data of an object whose data is the
    # ROM's, OBJECT:.data in conker/unmatched.<v>.txt, has both): objdiff fails on a relocation past its
    # section's end, and on a symbol whose size, given or taken from the next symbol, runs past it. A symbol of
    # an emptied section is put at its start with the size 0.
    for name, off, sh_type, flags, size in secs:
        sh_offset, sh_size = struct.unpack_from(">II", data, off + 16)
        if sh_type in (SHT_REL, SHT_RELA) and struct.unpack_from(">I", data, off + 28)[0] in emptied:
            struct.pack_into(">I", data, off + 20, 0)
        elif sh_type == SHT_SYMTAB and emptied:
            for sym in range(sh_offset, sh_offset + sh_size, 16):
                if struct.unpack_from(">H", data, sym + 14)[0] in emptied:
                    struct.pack_into(">II", data, sym + 4, 0, 0)
    return cut


def clamp_symbol_sizes(data):
    """The ELF object `data` (big-endian ELF32) with every symbol that ends past its section cut at the section's
    end: [(name, old size, new size)]. IDO gives `u8 (*gFontBitmaps[])[0xE0]` the size of the array it points
    to, and some section symbols keep a size past their section (see the module docstring)."""
    shoff, = struct.unpack_from(">I", data, 0x20)
    shentsize, shnum, _ = struct.unpack_from(">HHH", data, 0x2E)
    sh = [struct.unpack_from(">10I", data, shoff + i * shentsize) for i in range(shnum)]
    cut = []
    for symtab in (s for s in sh if s[1] == 2):  # SHT_SYMTAB
        strtab = sh[symtab[6]][4]
        for off in range(symtab[4], symtab[4] + symtab[5], 16):
            st_name, value, size, _, _, shndx = struct.unpack_from(">IIIBBH", data, off)
            if 0 < shndx < shnum and size and value + size > sh[shndx][5]:
                new = max(sh[shndx][5] - value, 0)
                struct.pack_into(">I", data, off + 8, new)
                name = data[strtab + st_name:data.index(b"\0", strtab + st_name)].decode()
                cut.append((name, size, new))
    return cut


# an extracted data object: <ROM start>.data.s or <ROM start>.rodata.s, or bss_<address>.bss.s, under
# asm/data/ (asm/<v>/data/ in another version). The bss_ prefix goes with the .bss suffix and only with it.
EXTRACTED_DATA = re.compile(r"(?:[a-z]+/)?data/(?:([0-9A-F]+)\.(?:data|rodata)|bss_([0-9A-F]+)\.bss)\.s")


def extracted_key(obj, build_dir):
    """(key, bss) of an extracted data object, the key being its ROM start or, for .bss, its address; else
    None."""
    asm = build_dir + "/asm/"
    m = EXTRACTED_DATA.fullmatch(obj[len(asm):-len(".o")]) if obj.startswith(asm) and obj.endswith(".o") else None
    if not m:
        return None
    return (int(m.group(1), 16), False) if m.group(1) else (int(m.group(2), 16), True)


def left_out(obj, build_dir, version, size):
    """'asset' or 'padding' for an object of extracted data that the data figures leave out, as
    tools/progress.py decides it (progress.set_aside, by the key of extracted_key and the object's linked
    size); else None. Fails if the object is at a listed key with another size."""
    k = extracted_key(obj, build_dir)
    if not k:
        return None
    try:
        return progress.set_aside(version, k[0], size, bss=k[1])
    except ValueError as e:
        raise SystemExit(f"objdiff_config.py: {obj}: {e}") from None


def keep_units(objects, build_dir, version):
    """The (object, segment, size) of `objects` that get a unit: all but the assets and padding (left_out).
    Fails unless each key of tools/progress.py's ASSET_DATA and PADDING_DATA for `version` is the key of
    exactly one of them."""
    keys = set(progress.ASSET_DATA.get(version, {})) | set(progress.PADDING_DATA.get(version, {}))
    kept, dropped = [], {}
    for obj, seg, size in objects:
        kind = left_out(obj, build_dir, version, size)
        if not kind:
            kept.append((obj, seg, size))
            continue
        print(f"objdiff_config.py: {obj}: {kind}, 0x{size:X} bytes, left out of the report as of the data figures")
        key = extracted_key(obj, build_dir)[0]
        if key in dropped:
            raise SystemExit(f"objdiff_config.py: {obj} and {dropped[key]} both have the key 0x{key:X}")
        dropped[key] = obj
    missing = keys - set(dropped)
    if missing:
        raise SystemExit(f"objdiff_config.py: no linked object of {version} has the asset or padding key "
                         + ", ".join(f"0x{k:X}" for k in sorted(missing))
                         + " of tools/progress.py: fix ASSET_DATA or PADDING_DATA, or this script's EXTRACTED_DATA")
    return kept


def listed_functions(conker, version):
    """{object: set of functions} of the OBJECT:FUNCTION lines of conker/unmatched.<version>.txt: in the C copy
    of tools/unmatched.py, each of these functions is the ROM's asm, not compiled C."""
    path = conker / f"unmatched.{version}.txt"
    if version == "us" or not path.is_file():
        return {}
    import unmatched  # noqa: E402  (plain Python, next to this script)
    _, funcs, _ = unmatched.parse(path.read_text(), path.name)
    return {o: set(fs) for o, fs in funcs.items()}


def undefine_functions(data, names):
    """The ELF object `data` with each function symbol of `names` made undefined (no section, value and size
    0): the base copy of an object whose listed functions are the ROM's asm has no such function, so the report
    counts them as not matched. [names found]"""
    shoff, = struct.unpack_from(">I", data, 0x20)
    shentsize, shnum, _ = struct.unpack_from(">HHH", data, 0x2E)
    sh = [struct.unpack_from(">10I", data, shoff + i * shentsize) for i in range(shnum)]
    found = []
    for symtab in (s for s in sh if s[1] == SHT_SYMTAB):
        strtab = sh[symtab[6]][4]
        for off in range(symtab[4], symtab[4] + symtab[5], 16):
            st_name, _, _, info, _, shndx = struct.unpack_from(">IIIBBH", data, off)
            name = data[strtab + st_name:data.index(b"\0", strtab + st_name)].decode()
            if name in names and info & 0xF == 2 and shndx:   # STT_FUNC
                struct.pack_into(">II", data, off + 4, 0, 0)
                struct.pack_into(">H", data, off + 14, 0)
                found.append(name)
    return found


def units(objects, build_dir, listed=None):
    src, asm = build_dir + "/src/", build_dir + "/asm/"
    listed = listed or {}
    out = []
    for obj, seg, _size in objects:
        if obj.startswith(src):
            source = obj[len(src):-len(".o")]   # game/Effects/PipeExplode/pipeexplode.c
            cats = [seg] + (["asm"] if source.endswith(".s") else [])
            # an object with listed functions is not built from its source alone
            complete = source.rsplit(".", 1)[0] not in listed
            out.append({"name": source, "target_path": f"target/{obj}", "base_path": f"base/{obj}",
                        "metadata": {"complete": complete, "source_path": f"conker/src/{source}",
                                     "progress_categories": cats}})
        elif obj.startswith(asm):
            out.append({"name": "extracted/" + obj[len(asm):-len(".o")], "target_path": f"target/{obj}",
                        "metadata": {"complete": False, "progress_categories": [seg]}})
        else:
            raise SystemExit(f"objdiff_config.py: {obj} is neither src/ nor asm/; give it a unit")
    return out


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--repo", default=str(Path(__file__).resolve().parent.parent),
                    help="the tree whose build to describe (default: the one this script is in). CI runs the "
                         "trusted copy of this script on the tree under test.")
    ap.add_argument("--version", default="us", help="the build (default us)")
    ap.add_argument("--copy", action="store_true", help="also write the target and base copies of the objects")
    a = ap.parse_args()
    conker = Path(a.repo).resolve() / "conker"
    build_dir = "build" if a.version == "us" else f"build/{a.version}"
    objects = linked_objects(conker / build_dir / f"conker.{a.version}.map")
    if not objects:
        raise SystemExit(f"objdiff_config.py: the map of {a.version} links no object")
    objects = keep_units(objects, build_dir, a.version)
    listed = listed_functions(conker, a.version)
    project = {
        "$schema": "https://raw.githubusercontent.com/encounter/objdiff/main/config.schema.json",
        "min_version": "3.0.0",
        "build_target": False,
        "build_base": False,
        "units": units(objects, build_dir, listed),
        "progress_categories": CATEGORIES,
    }
    out = conker / "objdiff" / a.version
    if a.copy:
        discarded = discarded_sections(conker / build_dir / f"conker.{a.version}.map")
        shutil.rmtree(out, ignore_errors=True)
        for obj, _, _ in objects:
            data = bytearray((conker / obj).read_bytes())
            for name, size in drop_sections(data, discarded.get(obj, {})):
                print(f"objdiff_config.py: {obj}: {name} (0x{size:X} bytes) emptied, the link discards it")
            for name, old, new in clamp_symbol_sizes(data):
                print(f"objdiff_config.py: {obj}: symbol {name} cut from {old} to {new} bytes, the end of its section")
            for side in ("target", "base") if obj.startswith(build_dir + "/src/") else ("target",):
                dest = out / side / obj
                dest.parent.mkdir(parents=True, exist_ok=True)
                fs = listed.get(obj[len(build_dir) + 5:-len(".c.o")], set()) if obj.endswith(".c.o") else set()
                if side == "base" and fs:
                    # (a listed US function that the version does not have is not in the copy at all)
                    base = bytearray(data)
                    undefine_functions(base, fs)
                    dest.write_bytes(base)
                    continue
                dest.write_bytes(data)
    out.mkdir(parents=True, exist_ok=True)
    (out / "objdiff.json").write_text(json.dumps(project, indent=2) + "\n")
    print(f"objdiff_config.py: {len(project['units'])} units for {a.version} in conker/objdiff/{a.version}/objdiff.json")


if __name__ == "__main__":
    main()
