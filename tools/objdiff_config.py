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
  an asset or a piece of padding (ASSET_DATA and PADDING_DATA, by the ROM start or the .bss address in the
  file name; progress.set_aside). It gets no unit, so the report's data figures are those of progress.json
  and ACCOUNTING.md: total_data is the data in source plus the data still in extracted asm (US 519,304
  bytes, of which 518,136 are matched; the 1,168 others are the extracted pieces that no object owns).

With --copy it also writes the copies (it replaces conker/objdiff/<v>/). The build's ROM matches the
original byte for byte, so its objects are the targets; CI makes the copies only after the sha1 checks
pass. Then:

    objdiff-cli report generate -p conker/objdiff/us -o report.json

The copies differ from the objects in one way: a symbol that ends past its section is cut at the section's
end (clamp_symbol_sizes), because objdiff refuses such an object. That cuts 22 symbols in US and 24 in EU:
gFontBitmaps, and section symbols (.data, .rodata, .bss, and in EU two .text) whose size runs 4 to 12 bytes
past their section, which is about the alignment padding that tools/rodata_extern.py trims. No code or data
byte changes. No ROM bytes go into objdiff.json or the report: they hold
names, sizes, addresses and match percentages. conker/expected/ (the golden objects of asm-differ) is not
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
CATEGORIES = [
    {"id": "init", "name": "Init segment (boot, audio, OS, libultra)"},
    {"id": "game", "name": "Game segment"},
    {"id": "debugger", "name": "Debugger segment"},
    {"id": "asm", "name": "Hand-written assembly"},
]


def linked_objects(map_path):
    """[(object, segment)] in link order, for the objects in the init, game and debugger output sections."""
    out, seen, seg, in_map = [], set(), None, False
    for line in map_path.read_text().splitlines():
        in_map = in_map or line.startswith("Linker script and memory map")
        if not in_map:
            continue  # the map lists the discarded input sections first: only the memory map is linked
        m = re.match(r"^\.(\w+)\s", line)
        if m:  # an output section: .init, .init_data, .init_data_bss, .game, ..., .debugger
            seg = m.group(1).split("_")[0]
            seg = seg if seg in SEGMENTS else None
            continue
        m = re.match(r"^ \.\S+\s+0x[0-9a-f]+\s+0x([0-9a-f]+)\s+(\S+\.o)$", line)
        if m and seg and int(m.group(1), 16) and m.group(2) not in seen:
            seen.add(m.group(2))
            out.append((m.group(2), seg))
    return out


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


EXTRACTED_DATA = re.compile(r"(?:[a-z]+/)?data/(bss_)?([0-9A-F]+)\.(?:data|rodata|bss)\.s")


def left_out(obj, build_dir, version):
    """'asset' or 'padding' for an object of extracted data (asm/data/<ROM start>.<section>.s.o, or
    asm/data/bss_<address>.bss.s.o; asm/<v>/data/ in another version) that the data figures leave out, as tools/progress.py decides it; else None."""
    asm = build_dir + "/asm/"
    m = EXTRACTED_DATA.fullmatch(obj[len(asm):-len(".o")]) if obj.startswith(asm) else None
    return progress.set_aside(version, int(m.group(2), 16), bss=bool(m.group(1))) if m else None


def units(objects, build_dir):
    src, asm = build_dir + "/src/", build_dir + "/asm/"
    out = []
    for obj, seg in objects:
        if obj.startswith(src):
            source = obj[len(src):-len(".o")]   # game/Effects/PipeExplode/pipeexplode.c
            cats = [seg] + (["asm"] if source.endswith(".s") else [])
            out.append({"name": source, "target_path": f"target/{obj}", "base_path": f"base/{obj}",
                        "metadata": {"complete": True, "source_path": f"conker/src/{source}",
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
    kept = []
    for obj, seg in objects:
        kind = left_out(obj, build_dir, a.version)
        if kind:
            print(f"objdiff_config.py: {obj}: {kind}, left out of the report as of the data figures")
        else:
            kept.append((obj, seg))
    objects = kept
    project = {
        "$schema": "https://raw.githubusercontent.com/encounter/objdiff/main/config.schema.json",
        "min_version": "3.0.0",
        "build_target": False,
        "build_base": False,
        "units": units(objects, build_dir),
        "progress_categories": CATEGORIES,
    }
    out = conker / "objdiff" / a.version
    if a.copy:
        shutil.rmtree(out, ignore_errors=True)
        for obj, _ in objects:
            data = bytearray((conker / obj).read_bytes())
            for name, old, new in clamp_symbol_sizes(data):
                print(f"objdiff_config.py: {obj}: symbol {name} cut from {old} to {new} bytes, the end of its section")
            for side in ("target", "base") if obj.startswith(build_dir + "/src/") else ("target",):
                dest = out / side / obj
                dest.parent.mkdir(parents=True, exist_ok=True)
                dest.write_bytes(data)
    out.mkdir(parents=True, exist_ok=True)
    (out / "objdiff.json").write_text(json.dumps(project, indent=2) + "\n")
    print(f"objdiff_config.py: {len(project['units'])} units for {a.version} in conker/objdiff/{a.version}/objdiff.json")


if __name__ == "__main__":
    main()
