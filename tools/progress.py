#!/usr/bin/env python3
"""progress.py — progress figures, maps of the code and badges, from committed files only.

    progress.py OUTDIR [--linked yes|no]

Reads tools/accounting.tsv (every function: size, origin, object), conker/conker.us.yaml (every data
slice), tools/padding.tsv (the nop padding of the other versions), the headers and sources, and
viewer/coverage.json (Conker Explorer's figures, numbers only). No
ROM and no build are needed. Writes into OUTDIR:
  progress.json          the figures (code, function names, field names, data names, data in source)
  treemap.svg            one rectangle per source file, sized by its code bytes, grouped by segment and
                         area, coloured by how it matches (C or hand-written asm), with the naming figures
  versions-light.svg,    one row per version (US, EU, debug, ECTS): code matched, data in source and whether
  versions-dark.svg      it is linked, each figure as a bar; for GitHub's light and dark themes
  badge-*.svg            US figures: code matched, fully linked, functions named, fields named, symbols
                         named (data symbols), data in source, and Conker Explorer's identified share (when
                         coverage.json exists)
`--linked` comes from the caller (CI runs it only after the gate, whose linkcheck passed).

progress.json also has a "versions" entry: for each other version with a split (conker/conker.<v>.yaml),
the code bytes that are shared C or hasm and the bytes that are still that ROM's asm (an object or a
function in conker/unmatched.<v>.txt, or code that no US object has), and its data figures by the US
method, in which the data of a listed object (OBJECT or OBJECT:.data) counts as asm (data_unmatched_bytes),
from the committed yaml and list. The versions table covers every version; the treemap and the badges are
US only.
"""
import argparse
import json
import math
import re
from pathlib import Path

import yaml

REPO = Path(__file__).resolve().parent.parent
# an address name: func_XXXXXXXX, an asm label D_XXXXXXXX, or a name that only adds a word to an address
ADDR_NAME = re.compile(r"^(?:func|D)_[0-9A-F]{8}$|_[0-9A-F]{8}$")
# Data that stays extracted on purpose (assets and game text, see tools/PERFILE.md rule 5), by ROM start,
# per version: (size, what it is). EU and debug have the same pieces, with the same bytes, at their own positions
# (conker/conker.<v>.yaml; debug's manifest slice is shorter, and debug has one of the padding pieces). The size is the yaml slice's, which is also the extracted object's in the link map.
ASSET_DATA = {
    "us": {
        0x290D0: (0x1A00, "rspboot and audio microcode text"),
        0x2AC84: (0x168, "crash screen font"),
        0x2C960: (0xB50, "audio microcode data"),
        0x2293F0: (0x1000, "font texture"),
        0x259560: (0x300, "debugger font"),
        0x242F30: (0xC60, "resource manifest lists and names"),
    },
    "eu": {
        0x29400: (0x1A00, "rspboot and audio microcode text"),
        0x2AFD4: (0x168, "crash screen font"),
        0x2CCC0: (0xB50, "audio microcode data"),
        0x229F40: (0x1000, "font texture"),
        0x25A130: (0x300, "debugger font"),
        0x243AC0: (0xC60, "resource manifest lists and names"),
    },
    "debug": {
        0xA4E0: (0x1A00, "rspboot and audio microcode text"),
        0xC048: (0x168, "crash screen font"),
        0xC760: (0xB50, "audio microcode data"),
        0x21AFC0: (0x1000, "font texture"),
        0x253950: (0x300, "debugger font"),
        0x23553C: (0xC44, "resource manifest lists and names"),
    },
}
# Gaps that are padding, not data (reviewed): ROM start for .data/.rodata, address for .bss; (size, what it is).
PADDING_DATA = {
    "us": {
        0x24CAC8: (0x8, "unit padding at the end of the actoremitter unit's .rodata"),
        0x25A1E0: (0x8, "ROM fill between the debugger code and the 8-aligned spawn tables"),
        0x8003BC28: (0x8, "unit padding in the .bss of the scheduler unit"),
    },
    "eu": {
        0x24D668: (0x8, "unit padding at the end of the actoremitter unit's .rodata"),
        0x25ADB0: (0x8, "ROM fill between the debugger code and the 8-aligned spawn tables"),
        0x8003BFC8: (0x8, "unit padding in the .bss of the scheduler unit"),
    },
    "debug": {
        0x23F1F8: (0x8, "padding after the anchoremitter unit's .rodata"),
    },
}
# Data that no object owns (ACCOUNTING.md, "EU": six pieces, the same in every built version): ROM start for
# .data/.rodata, address for .bss; (size, what it is). They count as asm in the data figures, as before; only
# the check of a version with nothing left over reads this table (leftover_data).
UNOWNED_DATA = {
    "us": {
        0x80035510: (0x400, ".bss between xprintf and pimgr"),
        0x22CFF0: (0x10, "\"%d\\n\" after timercmd's gTimerUnitWraps"),
        0x22D630: (0x10, "zeros between delayedburst and launcher"),
        0x800D9A30: (0x10, ".bss between emissionsource and boneburst"),
        0x800D9A60: (0x40, ".bss between castbeam and areaspray"),
        0x800E09E0: (0x20, ".bss between bonefollower and rumble"),
    },
    "eu": {
        0x80035870: (0x400, ".bss between xprintf and pimgr"),
        0x22DB50: (0x10, "\"%d\\n\" after timercmd's gTimerUnitWraps"),
        0x22E190: (0x10, "zeros between delayedburst and launcher"),
        0x800D9E50: (0x10, ".bss between emissionsource and boneburst"),
        0x800D9E80: (0x40, ".bss between castbeam and areaspray"),
        0x800E0E10: (0x20, ".bss between bonefollower and rumble"),
    },
    "debug": {
        0x80015370: (0x400, ".bss between xprintf and pimgr"),
        0x21EBE0: (0x10, "\"%d\\n\" after timercmd's gTimerUnitWraps"),
        0x21F190: (0x10, "zeros between delayedburst and launcher"),
        0x800B4680: (0x10, ".bss between emissionsource and castbeam (debug's boneburst has no .bss)"),
        0x800B46A0: (0x40, ".bss between castbeam and areaspray"),
        0x800C13C0: (0x20, ".bss between bonefollower and steam"),
        # debug only, no reference (owner decision 2026-12-02; ACCOUNTING.md, debug)
        0x236750: (0x10, "unreferenced .rodata between quadinview and mtxrotaterpy"),
        0x800ADE00: (0x10, "unreferenced .bss between misccmd and taskcmd"),
        0x800B4590: (0x10, "unreferenced .bss after game_data_800D9920 (debug's block is 0x10 longer)"),
    },
}
COLOURS = {"c": "#3fb950", "hasm": "#388bfd"}


def set_aside(ver, key, size, bss=False):
    """'asset' or 'padding' for a data slice that the data figures leave out, else None. `key` is the slice's
    ROM start, or its address for a .bss slice (a .bss slice is never an asset), and `size` its size in bytes.
    A slice at a listed position must have the listed size, else ValueError: if the yaml moves the end of a
    piece (a split that names part of it, or a merge with its neighbour), the figures would count the wrong
    bytes. tools/objdiff_config.py uses the same rule for the units of conker/asm/data."""
    table = None
    if not bss and key in ASSET_DATA.get(ver, {}):
        kind, table = "asset", ASSET_DATA[ver]
    elif key in PADDING_DATA.get(ver, {}):
        kind, table = "padding", PADDING_DATA[ver]
    if table is None:
        return None
    want, what = table[key]
    if size != want:
        raise ValueError(f"the {ver} {kind} at 0x{key:X} ({what}) is 0x{size:X} bytes, not 0x{want:X}: fix "
                         f"ASSET_DATA or PADDING_DATA in tools/progress.py, or the yaml")
    return kind


# ---------------------------------------------------------------- figures
CODE_SEGS = ("init", "game", "debugger")


def padding_rows(text):
    """{version: {object: bytes}} of the text of tools/padding.tsv: the nop padding that each version's build
    links, by object (see code_split)."""
    out = {}
    for line in text.splitlines():
        if line.strip() and not line.startswith("#"):
            ver, obj, _label, size = line.split("\t")[:4]
            out.setdefault(ver, {})
            out[ver][obj] = out[ver].get(obj, 0) + int(size)
    return out


def code_split(m, ver, padding):
    """The code figures of version `ver` (not US) of the conker/ tree `m`, from its conker.<v>.yaml,
    unmatched.<v>.txt and symbol_addrs.<v>.txt (the sizes of the listed functions), as tools/listcheck.py
    counts them: (figures, the list's whole objects, the list's OBJECT:.data objects). `padding` is the text of
    tools/padding.tsv. The code bytes leave out the nop padding between objects, as the US figures do. A
    version's padding is its own rows of padding.tsv: the pad rows that `tools/accounting.py --version <v>`
    finds in that version's build (a GLOBAL_ASM block of nops in a C file, from its label to the next symbol
    or the end of the object). accounting.py fails if the rows are not its build's, or if this function does
    not give its totals. That ROM's asm has no pad labels, so its padding counts as asm, as accounting.py
    counts it. accounting.py passes the tree that it checks: REPO is not that tree in CI."""
    import sys
    sys.path.insert(0, str(Path(__file__).resolve().parent))
    import listcheck
    import unmatched
    yp, lp = m / f"conker.{ver}.yaml", m / f"unmatched.{ver}.txt"
    whole, funcs, data = unmatched.parse(lp.read_text(), lp.name)
    code = listcheck.code_entries(yp.read_text(), yp.name)
    bad = []
    fbytes = listcheck.listed_bytes(m, ver, code, funcs, bad, "", listcheck.func_addrs(m, ver))
    pads = padding_rows(padding).get(ver, {})
    fig = {"code_bytes": 0, "shared_bytes": 0, "asm_bytes": 0, "pad_bytes": 0, "objects": 0,
           "objects_shared": 0,
           "functions_listed": sum(map(len, funcs.values())), "listed_function_bytes": sum(fbytes.values()),
           "objects_rom_data": len(data)}
    for name, (start, size, typ) in code.items():
        fig["objects"] += 1
        if typ in ("c", "hasm") and name not in whole:
            fig["objects_shared"] += 1
            pad = pads.get(name, 0)
            fig["pad_bytes"] += pad
            fig["shared_bytes"] += size - pad - sum(v for k, v in fbytes.items() if k[0] == name)
    # code entries without a name (code that only this version has) are the ROM's asm too
    tot = sum(listcheck.code_bytes(yp.read_text(), yp.name).values()) - fig["pad_bytes"]
    fig["code_bytes"] = tot
    fig["asm_bytes"] = tot - fig["shared_bytes"]
    fig["shared_pct"] = round(100 * fig["shared_bytes"] / tot, 2) if tot else 0.0
    return fig, whole, data


def version_figures():
    """{version: figures} of the code split (code_split) and the data of every other version."""
    out = {}
    m = REPO / "conker"
    padding = (REPO / "tools" / "padding.tsv").read_text()
    for yp in sorted(m.glob("conker.*.yaml")):
        ver = yp.name.split(".")[1]
        if ver == "us" or not (m / f"unmatched.{ver}.txt").exists():
            continue
        fig, whole, data = code_split(m, ver, padding)
        data = data_figures(ver, set(whole) | set(data))
        fig.update(data)
        denom = data["data_in_source_bytes"] + data["data_asm_bytes"]
        fig["data_in_source_pct"] = round(100 * data["data_in_source_bytes"] / denom, 2) if denom else 100.0
        out[ver] = fig
    return out


def code_figures():
    rows = []
    for line in (REPO / "tools" / "accounting.tsv").read_text().splitlines():
        if not line or line.startswith("#"):
            continue
        name, _addr, size, seg, origin, _proof, obj = line.split("\t")[:7]
        rows.append((name, int(size), seg, origin, obj))
    funcs = [r for r in rows if r[3] in ("c", "hasm")]
    total = sum(r[1] for r in rows if r[3] != "pad")
    matched = sum(r[1] for r in funcs)
    named = sum(1 for r in funcs if not ADDR_NAME.match(r[0]))
    return rows, {
        "code_bytes": total, "matched_bytes": matched, "pad_bytes": sum(r[1] for r in rows if r[3] == "pad"),
        "c_bytes": sum(r[1] for r in funcs if r[3] == "c"),
        "hasm_bytes": sum(r[1] for r in funcs if r[3] == "hasm"),
        "functions": len(funcs), "functions_named": named,
    }


def data_slices(y):
    """[(key, size, bss, type, name)] for every data slice of the init_data, game_data and debugger segments of
    a parsed conker.<ver>.yaml: key is the ROM start of a .data/.rodata slice, which runs to the next
    subsegment start (any type) or the segment end, or the address of a .bss slice, which runs to the next
    .bss address (the last one to vram + bss_size). type is the yaml's: an unnamed entry's has no dot."""
    segs = y["segments"]
    starts = [s["start"] if isinstance(s, dict) else s[0] for s in segs]
    out = []
    for i, s in enumerate(segs):
        if not isinstance(s, dict) or "subsegments" not in s:
            continue
        rom_end = next((x for x in starts[i + 1:] if isinstance(x, int)), None)
        subs = []
        for e in s["subsegments"]:
            if isinstance(e, dict):
                subs.append((e.get("start"), e.get("type"), e.get("vram"), e.get("name")))
            else:
                subs.append((e[0], e[1], None, e[2] if len(e) > 2 else None))
        data = [x for x in subs if str(x[1]).lstrip(".") in ("data", "rodata")]
        bss = [x for x in subs if str(x[1]).lstrip(".") == "bss" and x[2] is not None]
        if not data and not bss:
            continue
        all_starts = sorted({x[0] for x in subs if isinstance(x[0], int)} | ({rom_end} if rom_end else set()))
        for start, typ, _vram, name in data:
            nxt = next((a for a in all_starts if a > start), None)
            if nxt is not None:
                out.append((start, nxt - start, False, typ, name))
        if bss and "bss_size" in s:
            vram0 = s["vram"] + (rom_end - s["start"])
            end = vram0 + s["bss_size"]
            vrams = sorted(x[2] for x in bss)
            for _start, typ, vram, name in bss:
                nxt = next((v for v in vrams if v > vram), end)
                out.append((vram, nxt - vram, True, typ, name))
    return out


def data_figures(ver="us", listed=frozenset()):
    """Sizes of the data slices in the init_data, game_data and debugger segments of conker.<ver>.yaml. The
    data of an object in `listed` (unmatched.<ver>.txt) is that ROM's asm: it counts as asm, and also as
    data_unmatched_bytes."""
    y = yaml.safe_load((REPO / "conker" / f"conker.{ver}.yaml").read_text())
    out = {"in_source": 0, "asm": 0, "asset": 0, "padding": 0, "unmatched": 0}
    seen = set()  # the positions of ASSET_DATA and PADDING_DATA that a slice has: each must have one

    def owned(typ, name, size):
        """'in_source' or 'asm' for a slice that is not an asset or padding"""
        if not str(typ).startswith("."):
            return "asm"
        if name in listed:
            out["unmatched"] += size
            return "asm"
        return "in_source"
    for key, size, bss, typ, name in data_slices(y):
        try:
            kind = set_aside(ver, key, size, bss=bss)
        except ValueError as e:
            raise SystemExit(f"progress.py: conker.{ver}.yaml: {e}") from None
        if kind:
            seen.add(key)
        out[kind or owned(typ, name, size)] += size
    missing = (set(ASSET_DATA.get(ver, {})) | set(PADDING_DATA.get(ver, {}))) - seen
    if missing:
        raise SystemExit(f"progress.py: no data slice of conker.{ver}.yaml starts at "
                         + ", ".join(f"0x{k:X}" for k in sorted(missing)) + "; fix ASSET_DATA or PADDING_DATA")
    total = out["in_source"] + out["asm"]
    fig = {"data_bytes": total + out["asset"] + out["padding"], "data_in_source_bytes": out["in_source"],
           "data_asm_bytes": out["asm"], "data_asset_bytes": out["asset"], "data_padding_bytes": out["padding"]}
    if ver != "us":
        fig["data_unmatched_bytes"] = out["unmatched"]
    return fig


def leftover_data(ver, y):
    """The problems of a version with nothing left over (ACCOUNTING.md; tools/accounting.py runs it for the
    versions of its NOTHING_LEFT): every unnamed data slice of its parsed yaml `y` is an asset or padding
    (ASSET_DATA, PADDING_DATA) or a piece that no object owns (UNOWNED_DATA), at its pinned size, and every
    pinned position of the version has a slice. A slice of a listed object is not checked here: the list
    must be empty."""
    problems, seen = [], set()
    for key, size, bss, typ, _name in data_slices(y):
        try:
            kind = set_aside(ver, key, size, bss=bss)
        except ValueError as e:
            problems.append(f"conker.{ver}.yaml: {e}")
            continue
        if kind:
            seen.add(key)
            continue
        if key in UNOWNED_DATA.get(ver, {}):
            seen.add(key)
            want, what = UNOWNED_DATA[ver][key]
            if size != want:
                problems.append(f"conker.{ver}.yaml: the {ver} piece that no object owns at 0x{key:X} ({what}) is "
                                f"0x{size:X} bytes, not 0x{want:X}")
            continue
        if not str(typ).startswith("."):
            problems.append(f"conker.{ver}.yaml: the unnamed {typ} slice at 0x{key:X} (0x{size:X} bytes) is not an "
                            f"asset, padding or a piece that no object owns (tools/progress.py): give it its object")
    pinned = set(ASSET_DATA.get(ver, {})) | set(PADDING_DATA.get(ver, {})) | set(UNOWNED_DATA.get(ver, {}))
    for k in sorted(pinned - seen):
        problems.append(f"conker.{ver}.yaml: no data slice starts at 0x{k:X}, which tools/progress.py pins for {ver}")
    return problems


# ---------------------------------------------------------------- names of fields and data
# an unnamed field: unk, unk_1C, unk1C, unknown, unk1CRange (a guess on top of an offset is still unknown)
UNK_FIELD = re.compile(r"^unk(?:nown)?(?:_?[0-9A-Fa-f]|$|_?$)")
PAD_FIELD = re.compile(r"^pad")


def strip_c(text):
    """The text with comments, strings and character constants blanked, and continued lines joined. A port edit (port/)
    is read as its original side, so the figures of the decompilation do not count the code of the port."""
    import sys
    sys.path.insert(0, str(REPO / "port" / "tools"))
    import porteditcheck
    text = porteditcheck.original_text(text)
    text = re.sub(r"(\\|\?\?/)\r?\n", "", text)
    text = re.sub(r"^[ \t]*#.*$", "", text, flags=re.M)  # preprocessor lines
    out, i, n = [], 0, len(text)
    while i < n:
        if text.startswith("/*", i):
            j = text.find("*/", i + 2)
            j = n if j < 0 else j + 2
            out.append(" " + "\n" * text.count("\n", i, j))
            i = j
        elif text.startswith("//", i):
            j = text.find("\n", i)
            i = n if j < 0 else j
        elif text[i] in "\"'":
            q, j = text[i], i + 1
            while j < n and text[j] != q and text[j] != "\n":
                j += 2 if text[j] == "\\" else 1
            out.append(q + q)
            i = j + 1
        else:
            out.append(text[i])
            i += 1
    return "".join(out)


TAG_ONLY = re.compile(r"^\s*(?:(?:static|const|volatile|typedef)\s+)*(?:struct|union|enum)\s+\w+\s*$")


def declarator_names(stmt):
    """The names that a declaration statement (without its ';') declares, at its top level. A struct,
    union or enum definition without a declarator (`struct Tag { ... };`) declares none."""
    if TAG_ONLY.match(stmt):
        return []
    depth, parts, cur = 0, [], []
    for c in stmt:
        if c in "([{":
            depth += 1
        elif c in ")]}":
            depth -= 1
        if c == "," and depth == 0:
            parts.append("".join(cur))
            cur = []
        else:
            cur.append(c)
    parts.append("".join(cur))
    names = []
    for part in parts:
        part = part.split("=", 1)[0]
        m = re.search(r"\(\s*\*+\s*(\w+)\s*(?:\[[^\]]*\]\s*)*\)", part)  # (*name)(...) or (*name[4])(...)
        if m:
            names.append(m.group(1))
            continue
        part = re.sub(r"\[[^\]]*\]", "", part.split(":", 1)[0])
        ids = re.findall(r"[A-Za-z_]\w*", part)
        if ids:
            names.append(ids[-1])
    return names


def statements(text):
    """(kind of the innermost block, statement) for each ';'-terminated statement of C text, where the kind
    is 'file', 'aggregate' (a struct or union body), 'enum' or 'other' (a function body or initializer).
    A statement after a struct body (`} name;`) keeps the head before the body (`typedef struct X`), and the
    parameter declarations of a K&R definition are not file-level statements."""
    stack, out, start, prefix, kr = [("file", "")], [], 0, "", []
    for i, c in enumerate(text):
        if c == "{":
            head = prefix + text[start:i]
            outer = stack[-1][0]
            kind = ("other" if outer in ("enum", "other") or (outer == "file" and "=" in head) else
                    "aggregate" if re.search(r"\b(struct|union)\b[^;{}()]*$", head) else
                    "enum" if re.search(r"\benum\b[^;{}()]*$", head) else "other")
            if outer == "file" and kind == "other" and kr:
                out = out[:len(out) - len(kr)]  # the K&R parameter declarations of this function
            kr = []
            stack.append((kind, head))
            start, prefix = i + 1, ""
        elif c == "}":
            kind, head = stack.pop() if len(stack) > 1 else ("file", "")
            start, prefix = i + 1, (re.sub(r"\{.*", "", head, flags=re.S) + " " if kind == "aggregate" else "")
        elif c == ";":
            stmt = prefix + text[start:i]
            out.append((stack[-1][0], stmt))
            if stack[-1][0] == "file" and (kr or re.search(r"\)\s*[A-Za-z_]", stmt)):
                kr.append(stmt)  # declarator `f(a, b)` followed by a type: a K&R parameter list
            start, prefix = i + 1, ""
    return out


def field_figures():
    """Members of the game's structs and unions (the SDK headers excluded). A field named pad* that no
    source file uses is padding and is not counted."""
    inc = REPO / "conker" / "include"
    headers = [inc / "structs.h", inc / "effects.h"] + sorted((inc / "conker").glob("*.h"))
    fields = []
    for h in headers:
        for kind, stmt in statements(strip_c(h.read_text())):
            if kind == "aggregate" and not stmt.lstrip().startswith("#"):
                fields += declarator_names(stmt)
    used = set()
    for p in (REPO / "conker" / "src").rglob("*"):
        if p.suffix in (".c", ".h"):
            used |= set(re.findall(r"(?:\.|->)\s*(pad\w*)", strip_c(p.read_text(errors="replace"))))
    counted = [f for f in fields if not (PAD_FIELD.match(f) and f not in used)]
    named = sum(1 for f in counted if not UNK_FIELD.match(f))
    return {"fields": len(counted), "fields_named": named}


def data_symbols():
    """{source file: [data symbols it defines]}: file-scope variables of the C files and the labels in the
    .data, .rodata and .bss sections of the hand-written .s files (the extracted assets are not source)."""
    out = {}
    src = REPO / "conker" / "src"
    for p in sorted(src.rglob("*")):
        rel = str(p.relative_to(src)).rsplit(".", 1)[0]
        if p.suffix == ".c":
            names = []
            for kind, stmt in statements(strip_c(p.read_text(errors="replace"))):
                s = stmt.strip()
                if kind != "file" or not s or s.startswith("#") or re.match(r"(typedef|extern)\b", s):
                    continue
                s = s.split("=", 1)[0]
                if re.search(r"\b\w+\s*\((?!\s*\*)", s):  # a function prototype, not a pointer to one
                    continue
                names += [n for n in declarator_names(s) if n not in ("struct", "union", "enum")]
            if names:
                out[rel] = names
        elif p.suffix == ".s":
            section, names = None, []
            for line in p.read_text(errors="replace").splitlines():
                m = re.match(r"\s*\.section\s+(\.\w+)", line)
                if m:
                    section = m.group(1)
                m = re.match(r"\s*glabel\s+(\w+)", line)
                if m and section in (".data", ".rodata", ".bss"):
                    names.append(m.group(1))
            if names:
                out[rel] = names
    return out


# ---------------------------------------------------------------- treemap
def squarify(items, x, y, w, h):
    """items: [(value, payload)] sorted descending. Returns [(x, y, w, h, payload)]."""
    out, items = [], [i for i in items if i[0] > 0]
    total = sum(v for v, _ in items)
    if not items or w <= 0 or h <= 0:
        return out
    scale = w * h / total
    vals = [(v * scale, p) for v, p in items]

    def worst(row, side):
        s = sum(v for v, _ in row)
        return max(max(side * side * v / (s * s), (s * s) / (side * side * v)) for v, _ in row)

    while vals:
        side = min(w, h)
        row = [vals.pop(0)]
        while vals and worst(row + [vals[0]], side) <= worst(row, side):
            row.append(vals.pop(0))
        s = sum(v for v, _ in row)
        if w >= h:
            cw = s / h
            cy = y
            for v, p in row:
                out.append((x, cy, cw, v / cw, p))
                cy += v / cw
            x, w = x + cw, w - cw
        else:
            ch = s / w
            cx = x
            for v, p in row:
                out.append((cx, y, v / ch, ch, p))
                cx += v / ch
            y, h = y + ch, h - ch
    return out


def esc(s):
    return s.replace("&", "&amp;").replace("<", "&lt;").replace(">", "&gt;")


def file_stats(rows):
    """{source file: {bytes, origin, funcs, named}} for the files that hold code. A function is named when
    its name is not an address name, as for functions_named."""
    files = {}
    for name, size, _seg, origin, obj in rows:
        if origin not in ("c", "hasm"):
            continue
        path = re.sub(r"^build/src/|\.[cs]\.o$", "", obj)
        f = files.setdefault(path, {"bytes": 0, "origin": origin, "funcs": 0, "named": 0})
        f["bytes"] += size
        f["funcs"] += 1
        f["named"] += not ADDR_NAME.match(name)
    return files


def file_group(path):
    parts = path.split("/")
    if parts[0] in ("game", "init", "debugger") and len(parts) > 2:
        return f"{parts[0]}/{parts[1]}"
    if parts[0] == "libultra":
        return "libultra"
    return f"{parts[0]}" if len(parts) > 1 else "address-named files"


def tooltip(path, f, syms):
    kind = "C" if f["origin"] == "c" else "hand-written asm"
    text = f'{path}: {f["bytes"]:,} bytes, {kind}, {f["named"]}/{f["funcs"]} functions named'
    ds = (syms or {}).get(path)
    if ds:
        text += f', {sum(1 for n in ds if not ADDR_NAME.match(n))}/{len(ds)} data symbols named'
    return esc(text)


def naming_line(fig):
    """The naming figures as one line: functions, struct fields and data symbols, each as % and n/m."""
    def part(label, n, m):
        return f"{label} {100 * n / m:.1f}% ({n:,}/{m:,})" if m else f"{label}: none"
    return esc("Named: " + " · ".join((
        part("functions", fig["functions_named"], fig["functions"]),
        part("struct fields", fig["fields_named"], fig["fields"]),
        part("data symbols", fig["data_symbols_named"], fig["data_symbols"]))))


CHAR_EM = 0.64  # a safe upper bound on the average width of a character of these names, in ems (Verdana: about 0.56)


def file_label(label, x, y, w, h, ink):
    """The label of a file rectangle: the whole name at 9, 8 or 7 px if it fits across, else down a tall narrow
    rectangle, else cut with an ellipsis when four characters or more fit (the tooltip has the whole path).
    The text sits in a nested <svg> of the rectangle's size, which clips it: a wider font never spills over."""
    def clip(inner):
        return [f'<svg x="{x:.1f}" y="{y:.1f}" width="{max(w, 0):.1f}" height="{max(h, 0):.1f}" '
                f'pointer-events="none">{inner}</svg>']
    for size in (9, 8, 7):
        if h >= size + 4 and w >= CHAR_EM * size * len(label) + 5:
            return clip(f'<text x="3" y="{size + 2}" font-size="{size}" fill="{ink}">{esc(label)}</text>')
    if w >= 11 and h >= CHAR_EM * 8 * len(label) + 5:
        return clip(f'<text transform="translate({max((w - 8) / 2, 1):.1f},3) rotate(90)" font-size="8" '
                    f'fill="{ink}">{esc(label)}</text>')
    fit = int((w - 5) / (CHAR_EM * 7)) - 1
    if h >= 11 and fit >= 4:
        return clip(f'<text x="3" y="9" font-size="7" fill="{ink}">{esc(label[:fit])}\u2026</text>')
    return []


def file_map(files, syms, top, shade, head=62, width=1200, height=720):
    """One rectangle per source file, sized by its code bytes and grouped by segment and area, under the
    header elements `top` (`head` pixels high). shade(file) gives the (fill, label ink) of a file."""
    groups = {}
    for p, f in files.items():
        groups.setdefault(file_group(p), []).append((f["bytes"], (p, f)))
    svg = [f'<svg xmlns="http://www.w3.org/2000/svg" width="{width}" height="{height + head}" '
           f'font-family="Verdana,DejaVu Sans,sans-serif">',
           f'<rect width="{width}" height="{height + head}" fill="#0d1117"/>'] + top
    gitems = sorted(((sum(v for v, _ in g), (name, g)) for name, g in groups.items()), key=lambda t: -t[0])
    for gx, gy, gw, gh, (gname, members) in squarify(gitems, 0, head, width, height):
        pad = 14 if gw > 60 and gh > 30 else 0
        svg.append(f'<g><rect x="{gx:.1f}" y="{gy:.1f}" width="{gw:.1f}" height="{gh:.1f}" fill="#161b22" '
                   f'stroke="#0d1117" stroke-width="2"/>')
        if pad:
            svg.append(f'<text x="{gx + 3:.1f}" y="{gy + 11:.1f}" font-size="10" fill="#8b949e">'
                       f'{esc(gname)}</text>')
        for fx, fy, fw, fh, (path, f) in squarify(sorted(members, key=lambda t: -t[0]),
                                                  gx + 1, gy + pad, gw - 2, gh - pad - 1):
            fill, ink = shade(f)
            svg.append(f'<rect x="{fx:.1f}" y="{fy:.1f}" width="{max(fw - 1, 0):.1f}" height="{max(fh - 1, 0):.1f}" '
                       f'fill="{fill}"><title>{tooltip(path, f, syms)}</title></rect>')
            svg.extend(file_label(path.split("/")[-1], fx, fy, fw - 1, fh - 1, ink))
        svg.append("</g>")
    svg.append("</svg>")
    return "\n".join(svg)


def legend(x, fill, text):
    return (f'<rect x="{x}" y="45" width="12" height="12" fill="{fill}"/>'
            f'<text x="{x + 17}" y="56" font-size="11" fill="#e6edf3">{esc(text)}</text>')


def treemap(files, fig, syms):
    """The code map: each file coloured by how it matches (C or hand-written asm)."""
    top = [f'<text x="10" y="18" font-size="14" fill="#e6edf3">Conker\'s Bad Fur Day (US): code by source file '
           f'({fig["code_bytes"]:,} bytes)</text>',
           f'<text x="10" y="36" font-size="11" fill="#e6edf3">{naming_line(fig)}</text>',
           legend(10, COLOURS["c"], f'C, byte-identical ({fig["c_bytes"]:,} bytes)'),
           legend(300, COLOURS["hasm"], f'hand-written asm ({fig["hasm_bytes"]:,} bytes)')]
    return file_map(files, syms, top, lambda f: (COLOURS[f["origin"]], "#0d1117"))



# ---------------------------------------------------------------- versions table
# The rows of the versions table: (key in progress.json's "versions", label). US has the top-level figures.
VERSION_ROWS = (("us", "US"), ("eu", "EU"), ("debug", "Debug (Oct 2000)"), ("ects", "ECTS (Aug 2000)"))
# The versions whose emulator shift test passes (tools/shifttest/shift_test.sh --version us|eu|debug --levels;
# ACCOUNTING.md, "EU"). The test is run by hand, not in CI: this is the recorded result.
SHIFT_TEST_PASSES = ("us", "eu", "debug")
# Colour rule. A version that is still being decompiled (its code or data is still partly its ROM's asm, as
# conker/unmatched.<v>.txt lists it: the debug prototype now, ECTS once it has a split) is in progress: its
# bars in the table are violet whatever the percentage, because a low figure there is expected, not a
# failure. The other versions (US, EU) have green bars. The code-matched badge (US) uses pct_colour, or
# violet by the same rule.
IN_PROGRESS = "#8250df"   # violet: not the treemap's C green or hand-written-asm blue
# Ink, muted ink, rules, bar track, bar fill and in-progress bar fill, for GitHub's light (#ffffff) and dark
# (#0d1117) themes. The dark fills are the treemap's C green and a violet; the light ones are darker steps of
# them, for contrast on white.
THEMES = {
    "light": {"ink": "#1f2328", "muted": "#59636e", "rule": "#d1d9e0", "track": "#e6eaef", "bar": "#1f883d",
              "busy": IN_PROGRESS},
    "dark": {"ink": "#e6edf3", "muted": "#9198a1", "rule": "#30363d", "track": "#262c36", "bar": COLOURS["c"],
             "busy": "#a371f7"},
}


def pct_text(n, d):
    """n/d as a percentage to two decimals, never rounded up to 100% unless n == d."""
    if n >= d:
        return "100%"
    return f"{min(100 * n / d, 99.99):.2f}".rstrip("0").rstrip(".") + "%"


def has_split(ver):
    """Whether a version other than US has a split (a list of what is still its ROM's asm): version_figures
    gives figures for exactly these."""
    return (REPO / "conker" / f"unmatched.{ver}.txt").exists()


def version_rows(fig):
    """[(ver, label, code, data, linked, in_progress)] for the versions table and the US code badge, each version
    from its own figures (US: the top level, the others: fig["versions"][ver]). code and data are (n, d), or
    None for a version without a split; linked is (yes, text). A version with a split but no figures, or a
    figure that disagrees with progress.json's percentage, is an error."""
    rows = []
    for ver, label in VERSION_ROWS:
        if ver == "us":
            v, code_key = fig, "matched"
            code = (fig["matched_bytes"], fig["code_bytes"])
            busy = False
        elif has_split(ver):
            if ver not in fig["versions"]:
                raise SystemExit(f"progress.py: {ver} has a split but no figures in progress.json")
            v, code_key = fig["versions"][ver], "shared"
            code = (v["shared_bytes"], v["code_bytes"])
            busy = bool(v["asm_bytes"] or v["data_unmatched_bytes"] or v["functions_listed"]
                        or v["objects_rom_data"])
        else:
            rows.append((ver, label, None, None, (False, "Extracted and relinked only"), False))
            continue
        data = (v["data_in_source_bytes"], v["data_in_source_bytes"] + v["data_asm_bytes"])
        for name, (n, d), key, places in (("code", code, f"{code_key}_pct", 2),
                                          ("data", data, "data_in_source_pct", 1 if ver == "us" else 2)):
            if round(100 * n / d, places) != v[key]:
                raise SystemExit(f"progress.py: {ver} {name}: {n}/{d} does not give {key} = {v[key]}")
        # A version in progress builds part of its code and data from its ROM's asm: it is linked once that asm
        # names symbols where the ROM holds addresses, which the recorded shift test shows (its linkcheck gates
        # every change after that).
        if not fig["linked"]:
            linked = (False, "Not linked yet")
        elif ver in SHIFT_TEST_PASSES:
            linked = (True, "Linked, shift test passes")
        elif busy:
            linked = (False, "Not linked yet")
        else:
            linked = (True, "Linked")
        rows.append((ver, label, code, data, linked, busy))
    return rows


def versions_table(rows, theme):
    """The versions table as an SVG for one theme: a row per version, with a bar and a figure for code matched
    and data in source, and whether the code and data can move. The background is transparent."""
    t = THEMES[theme]
    width, head, row_h = 860, 34, 40
    cols = (16, 184, 404, 624)          # version, code matched, data in source, linked
    bar_w = 130
    height = head + row_h * len(rows) + 2
    summary = "; ".join(
        f"{label}: code matched {pct_text(*code) if code else 'not split yet'}, data in source "
        f"{pct_text(*data) if data else 'not split yet'}, {linked[1].lower()}"
        f"{', in progress' if busy else ''}" for _ver, label, code, data, linked, busy in rows)
    svg = [f'<svg xmlns="http://www.w3.org/2000/svg" width="{width}" height="{height}" viewBox="0 0 {width} {height}" '
           f'role="img" aria-label="{esc(summary)}" font-family="Verdana,DejaVu Sans,sans-serif">',
           f'<title>{esc(summary)}</title>']
    for x, text in zip(cols, ("Version", "Code matched", "Data in source", "Linked / shift test")):
        svg.append(f'<text x="{x}" y="21" font-size="12" fill="{t["muted"]}">{text}</text>')
    svg.append(f'<rect x="0" y="{head - 1}" width="{width}" height="1" fill="{t["rule"]}"/>')

    def meter(x, y, nd, fill_colour):
        if nd is None:
            return [f'<text x="{x}" y="{y + 5}" font-size="13" fill="{t["muted"]}">not split yet</text>']
        n, d = nd
        fill = bar_w * n / d if d else 0
        out = [f'<rect x="{x}" y="{y - 3}" width="{bar_w}" height="6" rx="3" fill="{t["track"]}"/>']
        if fill > 0:
            out.append(f'<rect x="{x}" y="{y - 3}" width="{max(fill, 6):.1f}" height="6" rx="3" fill="{fill_colour}"/>')
        out.append(f'<text x="{x + bar_w + 10}" y="{y + 5}" font-size="13" fill="{t["ink"]}">'
                   f'<title>{n:,} of {d:,} bytes</title>{pct_text(n, d)}</text>')
        return out
    for i, (_ver, label, code, data, (ok, text), busy) in enumerate(rows):
        y = head + row_h * i + row_h / 2
        colour = t["busy"] if busy else t["bar"]
        svg.append(f'<text x="{cols[0]}" y="{y + 5}" font-size="13" font-weight="bold" fill="{t["ink"]}">'
                   f'{esc(label)}</text>')
        svg += meter(cols[1], y, code, colour) + meter(cols[2], y, data, colour)
        x = cols[3]
        if ok:  # a check mark in a filled circle
            svg.append(f'<circle cx="{x + 7}" cy="{y}" r="7" fill="{t["bar"]}"/>'
                       f'<path d="M{x + 3.5} {y + 0.2} l2.4 2.4 l4.6 -4.8" fill="none" stroke="#fff" '
                       f'stroke-width="1.8" stroke-linecap="round" stroke-linejoin="round"/>')
        else:   # an open circle
            svg.append(f'<circle cx="{x + 7}" cy="{y}" r="6" fill="none" stroke="{t["muted"]}" stroke-width="1.5"/>')
        svg.append(f'<text x="{x + 20}" y="{y + 5}" font-size="13" fill="{t["ink"] if ok else t["muted"]}">'
                   f'{esc(text)}</text>')
        if i < len(rows) - 1:
            svg.append(f'<rect x="0" y="{head + row_h * (i + 1)}" width="{width}" height="1" fill="{t["rule"]}" '
                       f'opacity="0.6"/>')
    svg.append("</svg>")
    return "\n".join(svg) + "\n"


# ---------------------------------------------------------------- badges
def badge(label, value, colour):
    def width(s):
        return int(6.6 * len(s)) + 12
    lw, vw = width(label), width(value)
    return (f'<svg xmlns="http://www.w3.org/2000/svg" width="{lw + vw}" height="20" role="img" '
            f'aria-label="{esc(label)}: {esc(value)}"><title>{esc(label)}: {esc(value)}</title>'
            f'<linearGradient id="s" x2="0" y2="100%"><stop offset="0" stop-color="#bbb" stop-opacity=".1"/>'
            f'<stop offset="1" stop-opacity=".1"/></linearGradient>'
            f'<clipPath id="r"><rect width="{lw + vw}" height="20" rx="3" fill="#fff"/></clipPath>'
            f'<g clip-path="url(#r)"><rect width="{lw}" height="20" fill="#555"/>'
            f'<rect x="{lw}" width="{vw}" height="20" fill="{colour}"/>'
            f'<rect width="{lw + vw}" height="20" fill="url(#s)"/></g>'
            f'<g fill="#fff" text-anchor="middle" font-family="Verdana,DejaVu Sans,sans-serif" font-size="11">'
            f'<text x="{lw / 2:.1f}" y="14">{esc(label)}</text>'
            f'<text x="{lw + vw / 2:.1f}" y="14">{esc(value)}</text></g></svg>')


def pct_colour(p):
    return "#3fb950" if p >= 99.95 else "#2da44e" if p >= 90 else "#d29922" if p >= 60 else "#e5534b"


def explorer_identified():
    """The share of the US ROM that Conker Explorer identifies, from viewer/coverage.json (it holds numbers
    only), to two decimals. None when the file or the figure is missing."""
    try:
        pct = json.loads((REPO / "viewer" / "coverage.json").read_text())["us"]["identifiedPct"]
    except (OSError, ValueError, KeyError, TypeError):
        return None
    ok = isinstance(pct, (int, float)) and not isinstance(pct, bool) and math.isfinite(pct)
    return round(pct, 2) if ok else None


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("outdir")
    ap.add_argument("--linked", choices=("yes", "no"), default="yes")
    a = ap.parse_args()
    out = Path(a.outdir)
    out.mkdir(parents=True, exist_ok=True)
    rows, code = code_figures()
    data = data_figures()
    syms = data_symbols()
    names = [n for ns in syms.values() for n in ns]
    fig = {**code, **data, **field_figures(), "data_symbols": len(names),
           "data_symbols_named": sum(1 for n in names if not ADDR_NAME.match(n)), "linked": a.linked == "yes"}
    fig["matched_pct"] = round(100 * code["matched_bytes"] / code["code_bytes"], 2)
    fig["named_pct"] = round(100 * code["functions_named"] / code["functions"], 1)
    fig["fields_named_pct"] = round(100 * fig["fields_named"] / fig["fields"], 1) if fig["fields"] else 100.0
    fig["data_named_pct"] = (round(100 * fig["data_symbols_named"] / fig["data_symbols"], 1)
                             if fig["data_symbols"] else 100.0)
    denom = data["data_in_source_bytes"] + data["data_asm_bytes"]
    fig["data_in_source_pct"] = round(100 * data["data_in_source_bytes"] / denom, 1) if denom else 100.0
    explorer = explorer_identified()
    if explorer is not None:
        fig["explorer_us_identified_pct"] = explorer
    fig["versions"] = version_figures()
    (out / "progress.json").write_text(json.dumps(fig, indent=2) + "\n")
    files = file_stats(rows)
    (out / "treemap.svg").write_text(treemap(files, fig, syms))
    rows = version_rows(fig)
    for theme in THEMES:
        (out / f"versions-{theme}.svg").write_text(versions_table(rows, theme))
    _ver, _label, code, _data, _linked, busy = next(r for r in rows if r[0] == "us")
    (out / "badge-matched.svg").write_text(badge("code matched", pct_text(*code),
                                                 IN_PROGRESS if busy else pct_colour(100 * code[0] / code[1])))
    (out / "badge-linked.svg").write_text(badge("fully linked", "yes" if fig["linked"] else "no",
                                                "#3fb950" if fig["linked"] else "#e5534b"))
    n = fig["named_pct"]
    (out / "badge-named.svg").write_text(badge("functions named", f"{n:g}%", pct_colour(n)))
    n = fig["fields_named_pct"]
    (out / "badge-fields.svg").write_text(badge("fields named", f"{n:g}%", pct_colour(n)))
    n = fig["data_named_pct"]
    (out / "badge-datasyms.svg").write_text(badge("symbols named", f"{n:g}%", pct_colour(n)))
    d = fig["data_in_source_pct"]
    (out / "badge-data.svg").write_text(badge("data in source (excl. assets)", f"{d:g}%", pct_colour(d)))
    if explorer is not None:
        (out / "badge-explorer.svg").write_text(badge("ROM identified", f"{explorer:g}%", pct_colour(explorer)))
    print(json.dumps({k: fig[k] for k in ("matched_pct", "named_pct", "fields_named_pct", "data_named_pct",
                                          "data_in_source_pct", "linked")}))


if __name__ == "__main__":
    main()
