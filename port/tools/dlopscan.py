#!/usr/bin/env python3
"""Count the display list commands that collision_addDlTris can read, in every file of the US ROM that it reads.

    dlopscan.py ROM [--opcode HEX ...]

collision_addDlTris (quadtree.c) walks a display list up to G_ENDDL. level_buildCollisionTris gives it the
display lists of the level's models (bank 0x04, gLevelDisplayLists) and of the world objects (bank 0x03,
db_Object_array[i].displayList). This script reads each file of the two banks as the converter rules of
port/src/data/convert_level.c read it (port_convertLevelModels and port_convertModelAsset): the same parts, the same
bounds, the same end of each list. It does not depend on what a level loads, so it covers every level.

It prints, for each opcode that the arguments name, the number of commands and the files that hold one, and the
number of G_VTX commands that load more than 31 vertices. It reads the ROM only, and writes nothing.
"""
import argparse
import struct
import sys
import zlib

ROOT_US = 0xAB1950  # assets_offsets_table_ROM_START (port/src/data/convert.c)
G_ENDDL = 0xDF
G_VTX = 0x01


def be32(b, off):
    return struct.unpack_from(">I", b, off)[0]


def table_files(rom, bank):
    """The files of a bank of depth 1: (index, bytes), unpacked."""
    off = be32(rom, ROOT_US + bank * 8)
    table = ROOT_US + off
    n = be32(rom, table) // 8
    for i in range(n):
        o, info = struct.unpack_from(">iI", rom, table + i * 8)
        size = info & 0x0FFFFFFF
        if o == -1 or size == 0:
            continue
        data = rom[table + o:table + o + size]
        if (info >> 28) & 7 == 1:  # rzip: a big-endian size word, then raw DEFLATE
            want = be32(data, 0)
            data = zlib.decompressobj(wbits=-15).decompress(data[4:])
            if len(data) != want:
                sys.exit(f"bank 0x{bank:02X} file {i}: unpacked to {len(data)} bytes, not {want}")
        yield i, data


def model_lists(a):
    """The display list of a ModelAsset (port_convertModelAsset): commands from its offset up to G_ENDDL."""
    dl = be32(a, 0)
    if dl == 0:
        return
    off = dl
    while True:
        if off + 8 > len(a):
            raise ValueError(f"display list at +0x{dl:X} runs past the model")
        w0, w1 = struct.unpack_from(">II", a, off)
        yield w0, w1
        off += 8
        if w0 >> 24 == G_ENDDL:
            return


def level_models(data):
    """The ModelAssets of a bank 0x04 file (port_convertLevelModels)."""
    i = 0
    while True:
        off, info = struct.unpack_from(">II", data, i * 8)
        size = info & 0x0FFFFFFF
        if off != 0xFFFFFFFF and size != 0:
            yield i, data[off:off + size]
        if info & 0x80000000:
            return
        i += 1


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("rom")
    ap.add_argument("--opcode", action="append", default=[], help="an opcode to count (hex); default 05")
    args = ap.parse_args()
    ops = [int(o, 16) for o in args.opcode] or [0x05]
    with open(args.rom, "rb") as f:
        rom = f.read()
    if be32(rom, ROOT_US) // 8 != 30:
        sys.exit("not the US ROM (the root table does not have 30 banks)")

    found = {op: [] for op in ops}
    lists = cmds = vtx32 = 0
    vtx32_where = []

    def scan(where, model):
        nonlocal lists, cmds, vtx32
        lists += 1
        for w0, w1 in model_lists(model):
            cmds += 1
            op = w0 >> 24
            if op in found:
                found[op].append(where)
            if op == G_VTX and ((w0 >> 12) & 0xFF) > 31:
                vtx32 += 1
                vtx32_where.append(where)

    for idx, data in table_files(rom, 0x04):
        for m, model in level_models(data):
            scan(f"04/{idx} model {m}", model)
    for idx, data in table_files(rom, 0x03):
        scan(f"03/{idx}", data)

    print(f"{lists} display lists, {cmds} commands (banks 0x03 and 0x04)")
    for op in ops:
        where = sorted(set(found[op]))
        print(f"opcode 0x{op:02X}: {len(found[op])} commands in {len(where)} lists" + (": " + ", ".join(where[:20]) if where else ""))
    print(f"G_VTX of more than 31 vertices: {vtx32} commands in {len(set(vtx32_where))} lists")


if __name__ == "__main__":
    main()
