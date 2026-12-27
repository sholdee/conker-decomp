#!/usr/bin/env python3
"""Tests of tools/listcheck.py: file splits and merges, and the ways around them that it must refuse.

    python3 tools/test_listcheck.py

They need no build and no ROM: each test writes a small base conker/ tree and a changed copy of it into a
temporary directory and runs the check on the two. The split cases follow the four splits of the debug
file-boundary pull request (#166); the refused cases are the review's reproductions on the real tree,
made small.
"""
import contextlib, io, sys, tempfile, unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import listcheck  # noqa: E402

# The tests' trees are not the real one: no row of the real tools/listcheck_reclass.tsv applies to them (a test that
# needs rows writes its own file, Splits.run_check)
listcheck.RECLASS = Path(__file__).resolve().parent / "testdata" / "no-listcheck_reclass.tsv"

# The game segment of every version: ROM 0x2000.., vram 0x15000000.. (one address space for all three).
GAME_VRAM = 0x15000000
GAME_ROM = 0x2000
# Objects of the base: name -> (game offset, type). Each ends where the next entry starts.
BASE = [
    ("game/A/a", 0x000, "c"),     # split like splashburst: a function at +0x100 starts another file
    ("game/B/b", 0x200, "c"),     # split like sequence: the first part takes listed functions and the data line
    ("game/C/c", 0x400, "c"),     # a shared object whose functions are not listed (the .data-line repro)
    ("game/D/d", 0x500, "hasm"),  # hand-written asm, next to C
    ("game/E/e", 0x600, "c"),
    ("game/G/g", 0x700, "c"),     # its function g_two is listed: the review's mainloop/views reproductions
]
DATA_AT = 0x800  # game .data entries start here (code ends)
# Functions of each version's symbol_addrs: name -> game offset
FUNCS = {"a_one": 0x000, "a_two": 0x100, "b_one": 0x200, "b_two": 0x280, "b_three": 0x300, "c_one": 0x400,
         "c_two": 0x480, "d_one": 0x500, "e_one": 0x600, "e_two": 0x680, "g_one": 0x700, "g_two": 0x780}
# The debug list of the base: b_one and b_two are the ROM's asm, and the data of A and B
BASE_LIST = ["game/B/b:b_one", "game/B/b:b_two", "game/G/g:g_two", "game/A/a:.data", "game/B/b:.data",
             "game/G/g:.data"]


def yaml(objs, data_at=DATA_AT):
    """A yaml with the three code segments; the game segment holds objs [(name, offset, type)] and a .data
    entry for each C object (the first at game offset data_at)."""
    ents = "".join(f"      - [0x{GAME_ROM + off:X}, {typ}, {name}]\n" for name, off, typ in sorted(objs, key=lambda x: x[1]))
    data = "".join(f"      - [0x{GAME_ROM + (data_at if i == 0 else DATA_AT + 0x10 * i):X}, .data, {name}]\n"
                   for i, (name, _, typ) in enumerate(sorted(objs, key=lambda x: x[1])) if typ == "c")
    return ("segments:\n"
            "  - name: init\n    type: code\n    start: 0x1000\n    vram: 0x10001000\n    subsegments:\n"
            "      - [0x1000, c, init/I/i]\n"
            "  - name: game\n    type: code\n    start: 0x2000\n    vram: 0x15000000\n    subsegments:\n"
            + ents + data +
            "  - name: debugger\n    type: code\n    start: 0x3000\n    vram: 0x16000000\n    subsegments:\n"
            "      - [0x3000, c, debugger/G/g]\n"
            "  - [0x4000]\n")


def symbols(extra=()):
    """The functions of FUNCS and extra [(name, game offset)]; a name of FUNCS in extra moves that function."""
    return "".join(f"{n} = 0x{GAME_VRAM + a:08X}; // type:func\n" for n, a in dict(FUNCS, **dict(extra)).items())


class Tree:
    """A conker/ tree: the three yamls, the debug and EU lists, symbol_addrs and src files."""

    def __init__(self, root, objs=BASE, debug_objs=None, eu_objs=None, debug_list=BASE_LIST, debug_syms=(),
                 debug_data_at=DATA_AT):
        self.m = root
        objs_all = set(objs) | set(debug_objs or ()) | set(eu_objs or ())
        for name, _, typ in objs_all:
            p = root / "src" / (name + (".c" if typ == "c" else ".s"))
            p.parent.mkdir(parents=True, exist_ok=True)
            p.write_text("")
        (root / "conker.us.yaml").write_text(yaml(objs))
        (root / "conker.debug.yaml").write_text(yaml(debug_objs or objs, debug_data_at))
        (root / "conker.eu.yaml").write_text(yaml(eu_objs or objs))
        (root / "unmatched.debug.txt").write_text("# list\n" + "".join(l + "\n" for l in debug_list))
        (root / "unmatched.eu.txt").write_text("# list\n")
        (root / "symbol_addrs.debug.txt").write_text(symbols(debug_syms))
        (root / "symbol_addrs.eu.txt").write_text(symbols())
        (root / "include").mkdir(exist_ok=True)
        (root / "include" / "version.h").write_text(VERSION_H)


class Splits(unittest.TestCase):
    def run_check(self, base_list=BASE_LIST, drop_src=(), link_src=None, link_dir=None, base_debug_objs=None,
                  base_debug_data_at=DATA_AT, reclass=None, **head):
        """listcheck's failures for the base tree (its debug list base_list) and a head tree made with Tree(**head)
        (without the source files drop_src, with the symlinks link_src {file: target}, and with the folder
        link_dir of src/ moved outside and linked)."""
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        base, change = Path(tmp.name) / "base", Path(tmp.name) / "head"
        Tree(base, debug_list=base_list, debug_objs=base_debug_objs, debug_data_at=base_debug_data_at)
        Tree(change, **head)
        # the trusted listcheck_reclass.tsv: an empty one unless the test gives rows
        rc = Path(tmp.name) / "listcheck_reclass.tsv"
        rc.write_text("\t".join(listcheck.RECLASS_COLS) + "\n" + "".join("\t".join(r) + "\n" for r in reclass or ()))
        old_rc, listcheck.RECLASS = listcheck.RECLASS, rc
        self.addCleanup(setattr, listcheck, "RECLASS", old_rc)
        for f in drop_src:
            (change / "src" / f).unlink()
        for f, target in (link_src or {}).items():
            (change / "src" / f).unlink()
            (change / "src" / f).symlink_to(target)
        if link_dir:   # the folder moves out of src/, and a symlink takes its place
            outside = Path(tmp.name) / "outside"
            (change / "src" / link_dir).rename(outside)
            (change / "src" / link_dir).symlink_to(outside)
        out = io.StringIO()
        argv = sys.argv
        sys.argv = ["listcheck.py", str(base), str(change)]
        try:
            with contextlib.redirect_stdout(out):
                listcheck.main()
        except SystemExit as e:
            if e.code:   # a failure: its report, and a message that stopped the check early
                return out.getvalue() + (e.code if isinstance(e.code, str) else "")
        finally:
            sys.argv = argv
        return ""

    def assertPasses(self, **head):
        self.assertEqual(self.run_check(**head), "")

    def assertFails(self, why, **head):
        self.assertIn(why, self.run_check(**head))

    def test_unchanged(self):
        self.assertPasses()

    # hand-written bytes that a change proves to be data (tools/listcheck_reclass.tsv): the debug hasm file H
    # ends the game code with 0x10 bytes that the change gives to A's .data (as crashscreen's gDebuggerPads)

    RECLASS_BASE = BASE + [("game/H/h_debug", 0x7F0, "hasm")]
    RECLASS_ROW = ("debug", "0x27F0", "0x2800", "game/H/h_debug", "game/A/a:.data", "A's first data")

    def test_reclass_listed_passes(self):
        self.assertPasses(base_debug_objs=self.RECLASS_BASE, debug_objs=BASE, debug_data_at=0x7F0,
                          reclass=[self.RECLASS_ROW])

    def test_reclass_unlisted_fails(self):
        self.assertFails("ROM 0x27F0-0x2800 of game/H/h_debug is hasm code in the base",
                         base_debug_objs=self.RECLASS_BASE, debug_objs=BASE, debug_data_at=0x7F0)

    def test_reclass_row_for_other_bytes_fails(self):
        # the row names 0x10 bytes more than the change gives up: they are still code
        row = ("debug", "0x27E0", "0x2800", "game/H/h_debug", "game/A/a:.data", "too wide")
        self.assertFails("not hasm code of game/H/h_debug in the base", base_debug_objs=self.RECLASS_BASE,
                         debug_objs=BASE, debug_data_at=0x7F0, reclass=[row])

    def test_reclass_row_for_another_object_fails(self):
        row = ("debug", "0x27F0", "0x2800", "game/H/h_debug", "game/B/b:.data", "wrong object")
        self.assertFails("not in the .data entry of game/B/b", base_debug_objs=self.RECLASS_BASE,
                         debug_objs=BASE, debug_data_at=0x7F0, reclass=[row])

    def test_reclass_row_after_it_landed_passes(self):
        # base == head, both with the bytes as A's .data: the row stays and changes nothing
        self.assertPasses(base_debug_objs=BASE, base_debug_data_at=0x7F0, debug_objs=BASE, debug_data_at=0x7F0,
                          reclass=[self.RECLASS_ROW])

    def test_reclass_row_for_bytes_of_neither_fails(self):
        # in the base the bytes are G's C code (neither H's hasm nor A's .data)
        self.assertFails("not hasm code of game/H/h_debug in the base", debug_objs=BASE, debug_data_at=0x7F0,
                         reclass=[self.RECLASS_ROW])

    def test_reclass_row_before_its_change_passes(self):
        # base == head, both with the bytes as H's hasm: the row is pending and changes nothing
        self.assertPasses(base_debug_objs=self.RECLASS_BASE, debug_objs=self.RECLASS_BASE,
                          reclass=[self.RECLASS_ROW])

    def test_reclass_pending_row_too_wide_fails(self):
        # base == head with H's hasm, but the row also names 0x10 bytes of G's C code
        row = ("debug", "0x27E0", "0x2800", "game/H/h_debug", "game/A/a:.data", "too wide")
        self.assertFails("not hasm code of game/H/h_debug in the base", base_debug_objs=self.RECLASS_BASE,
                         debug_objs=self.RECLASS_BASE, reclass=[row])

    def test_reclass_pending_row_for_another_entry_fails(self):
        # base == head with H's hasm, but the row's `from` is another object
        row = ("debug", "0x27F0", "0x2800", "game/G/g", "game/A/a:.data", "wrong from")
        self.assertFails("not hasm code of game/G/g in the base", base_debug_objs=self.RECLASS_BASE,
                         debug_objs=self.RECLASS_BASE, reclass=[row])

    def test_reclass_row_while_still_code_fails(self):
        # the change gives H's bytes to G's C code, not to A's .data: the row does not hold and moves nothing
        self.assertFails("still code in the change", base_debug_objs=self.RECLASS_BASE, debug_objs=BASE,
                         reclass=[self.RECLASS_ROW])

    # the four splits of #166, made small: each must pass

    def test_split_like_splashburst(self):
        # A at +0x100: a_two starts a new C file in every version
        objs = BASE + [("game/A2/a2", 0x100, "c")]
        self.assertPasses(objs=objs)

    def test_split_with_debug_only_file_like_levelstart(self):
        # a debug-only C file (its function was a listed line of A) and a new shared file after it, debug only
        objs = BASE + [("game/A2/a2", 0x180, "c")]
        dbg = objs + [("debug_15000100", 0x100, "c")]
        self.assertPasses(objs=objs, debug_objs=dbg,
                          debug_list=BASE_LIST, debug_syms=[("func_debug_15000100", 0x100)])

    def test_split_moves_a_listed_function_like_levelmusic(self):
        # B at +0x280: b_two, listed, moves to the new file with its line; b_one stays listed in B
        objs = BASE + [("game/B2/b2", 0x280, "c")]
        lst = ["game/B/b:b_one", "game/B2/b2:b_two", "game/G/g:g_two", "game/A/a:.data", "game/B/b:.data", "game/G/g:.data"]
        self.assertPasses(objs=objs, debug_list=lst)

    def test_split_moves_function_and_data_lines_like_sequence(self):
        # B's first part becomes a new file F (at B's start) with both listed functions and a .data line;
        # B keeps b_three (C-built) from +0x300 on
        objs = [o for o in BASE if o[0] != "game/B/b"] + [("game/F/f", 0x200, "c"), ("game/B/b", 0x300, "c")]
        lst = ["game/F/f:b_one", "game/F/f:b_two", "game/G/g:g_two", "game/A/a:.data", "game/B/b:.data", "game/F/f:.data",
               "game/G/g:.data"]
        self.assertPasses(objs=objs, debug_list=lst)

    # the review's ways around the split rules: each must fail

    def test_c_to_hasm_in_debug_only(self):
        # a new hasm file takes the second half of A in debug only (the US yaml keeps A whole)
        dbg = BASE + [("game/A/a_debug", 0x100, "hasm")]
        self.assertFails("game/A/a shares", debug_objs=dbg)

    def test_c_to_hasm_in_eu_only(self):
        eu = BASE + [("game/A/a_eu", 0x100, "hasm")]
        self.assertFails("game/A/a shares", eu_objs=eu)

    def test_existing_hasm_takes_c_code(self):
        # the boundary between D (hasm) and E (c) moves, so D takes E's first bytes in debug
        dbg = [o for o in BASE if o[0] != "game/E/e"] + [("game/E/e", 0x680, "c")]
        self.assertFails("game/E/e shares", debug_objs=dbg)

    def test_hasm_takes_the_first_function_of_a_c_object_that_keeps_its_size(self):
        # V1: D (hasm) takes E's first bytes; E moves on by as much into G, so E keeps its size and G's lost
        # bytes are c in the change (master's listcheck fails it: G shrinks)
        dbg = [o for o in BASE if o[0] not in ("game/E/e", "game/G/g")] + [("game/E/e", 0x680, "c"), ("game/G/g", 0x780, "c")]
        self.assertFails("of game/E/e is c code in the base", debug_objs=dbg)

    def test_hasm_takes_the_first_function_of_a_c_object_that_grows(self):
        # V2: as V1, but E absorbs G whole, with G's listed function and without G's .data line
        dbg = [o for o in BASE if o[0] not in ("game/E/e", "game/G/g")] + [("game/E/e", 0x680, "c")]
        lst = ["game/B/b:b_one", "game/B/b:b_two", "game/E/e:g_two", "game/A/a:.data", "game/B/b:.data"]
        self.assertFails("of game/E/e is c code in the base", debug_objs=dbg, debug_list=lst)

    def test_data_line_for_an_object_that_takes_only_c_code(self):
        # C's start moves back into B's C-built b_three (not listed), and C lists its own data
        objs = [o for o in BASE if o[0] != "game/C/c"] + [("game/C/c", 0x380, "c")]
        lst = BASE_LIST + ["game/C/c:.data"]
        self.assertFails("adds game/C/c:.data", debug_objs=objs, debug_list=lst)

    def test_function_line_the_base_does_not_list(self):
        objs = BASE + [("game/A2/a2", 0x100, "c")]
        self.assertFails("adds game/A2/a2:a_two", objs=objs, debug_list=BASE_LIST + ["game/A2/a2:a_two"])

    def test_split_off_object_as_rom_asm(self):
        objs = BASE + [("game/A2/a2", 0x100, "c")]
        dbg = BASE + [("game/A2/a2", 0x100, "asm")]
        self.assertFails("is shared in the base and the ROM's asm", objs=objs, debug_objs=dbg)

    def test_split_off_object_whole_listed(self):
        objs = BASE + [("game/A2/a2", 0x100, "c")]
        self.assertFails("adds game/A2/a2", objs=objs, debug_list=BASE_LIST + ["game/A2/a2"])

    # a split of an object that the base lists whole (as ECTS lists levelsetupreset): the new object's code was
    # all the ROM's asm, so it may be listed whole or by function

    def test_split_of_a_whole_listed_object(self):
        objs = BASE + [("game/E2/e2", 0x680, "c")]
        whole = BASE_LIST + ["game/E/e"]
        self.assertEqual(self.run_check(base_list=whole, objs=objs, debug_list=whole + ["game/E2/e2"]), "")

    def test_split_of_a_whole_listed_object_by_function(self):
        objs = BASE + [("game/E2/e2", 0x680, "c")]
        whole = BASE_LIST + ["game/E/e"]
        self.assertEqual(self.run_check(base_list=whole, objs=objs, debug_list=whole + ["game/E2/e2:e_two"]), "")

    def test_new_object_from_whole_and_shared_code(self):
        # E2 takes E's tail (whole-listed) and G's first function (shared C): it may not be listed whole
        objs = [o for o in BASE if o[0] != "game/G/g"] + [("game/E2/e2", 0x680, "c"), ("game/G/g", 0x780, "c")]
        whole = BASE_LIST + ["game/E/e"]
        self.assertIn("adds game/E2/e2", self.run_check(base_list=whole, objs=objs, debug_list=whole + ["game/E2/e2"]))


    # listed asm turned proven hasm (#1000390C, hardwarecheck): a listed function's bytes may become a hasm
    # entry of the version's own file (src/<path>_debug.s, not in the US yaml); nothing else may

    LIST_NO_G2 = [l for l in BASE_LIST if l != "game/G/g:g_two"]

    def test_listed_function_becomes_own_hasm(self):
        dbg = BASE + [("game/G/g_debug", 0x780, "hasm")]
        self.assertPasses(debug_objs=dbg, debug_list=self.LIST_NO_G2)

    def test_own_hasm_also_takes_shared_c_of_its_object(self):
        # b_debug starts at b_two (listed) and runs over b_three (shared C)
        dbg = BASE + [("game/B/b_debug", 0x280, "hasm")]
        lst = [l for l in BASE_LIST if l != "game/B/b:b_two"]
        self.assertFails("ROM 0x2300-0x2400 of game/B/b is c code in the base", debug_objs=dbg, debug_list=lst)

    def test_own_hasm_part_of_a_shared_function(self):
        # starts inside g_one (shared C) and runs over g_two (listed): the part of g_one fails
        dbg = BASE + [("game/G/g_debug", 0x740, "hasm")]
        self.assertFails("ROM 0x2740-0x2780 of game/G/g is c code in the base", debug_objs=dbg,
                         debug_list=self.LIST_NO_G2)

    def test_own_hasm_takes_a_neighbours_shared_c(self):
        # b_debug takes the tail of A (shared C) and b_one (listed); B starts at b_two
        dbg = [o for o in BASE if o[0] != "game/B/b"] + [("game/B/b_debug", 0x1C0, "hasm"), ("game/B/b", 0x280, "c")]
        lst = [l for l in BASE_LIST if l != "game/B/b:b_one"]
        self.assertFails("ROM 0x21C0-0x2200 of game/A/a is c code in the base", debug_objs=dbg, debug_list=lst)

    # owner rule 2026-12-02: a function start that a version's own split moves to the split's end (the debug
    # entry stub: entrypoint_debug.s takes 0x10001000..0x10001050 of bootmain, whose listed boot_entry then
    # starts at 0x10001050)
    LIST_G1 = BASE_LIST + ["game/G/g:g_one"]
    G_STUB = [o for o in BASE if o[0] != "game/G/g"] + [("game/D/d_debug", 0x700, "hasm"), ("game/G/g", 0x740, "c")]

    def test_own_split_moves_a_listed_function_start(self):
        self.assertPasses(base_list=self.LIST_G1, debug_objs=self.G_STUB, debug_list=self.LIST_G1,
                          debug_syms=[("g_stub", 0x700), ("g_one", 0x740)])

    def test_own_split_moves_a_shared_function_start(self):
        # g_one is shared C: the stub's bytes stay the ROM's asm in the base, so the split is refused anyway
        self.assertFails("ROM 0x2700-0x2740 of game/G/g is c code in the base", debug_objs=self.G_STUB,
                         debug_syms=[("g_stub", 0x700), ("g_one", 0x740)])

    def test_own_split_function_start_left_behind(self):
        # the change's symbol_addrs keeps g_one at the stub's start: nothing moves
        self.assertFails("lists game/G/g:g_one, which the base symbol_addrs.debug.txt does not put in that object",
                         base_list=self.LIST_G1, debug_objs=self.G_STUB, debug_list=self.LIST_G1,
                         debug_syms=[("g_stub", 0x740)])

    def test_own_split_function_start_moved_past_the_split(self):
        # g_one moves further than the split's end
        self.assertFails("lists game/G/g:g_one, which the base symbol_addrs.debug.txt does not put in that object",
                         base_list=self.LIST_G1, debug_objs=self.G_STUB, debug_list=self.LIST_G1,
                         debug_syms=[("g_stub", 0x700), ("g_one", 0x760)])

    def test_split_that_is_not_the_versions_own_moves_nothing(self):
        dbg = [o for o in BASE if o[0] != "game/G/g"] + [("game/G/stub", 0x700, "hasm"), ("game/G/g", 0x740, "c")]
        self.assertFails("lists game/G/g:g_one, which the base symbol_addrs.debug.txt does not put in that object",
                         base_list=self.LIST_G1, debug_objs=dbg, debug_list=self.LIST_G1,
                         debug_syms=[("g_stub", 0x700), ("g_one", 0x740)])

    def test_own_split_over_a_function_start_moves_nothing(self):
        # the split runs over g_two's start: g_one is not the one function in front of the split's end
        dbg = [o for o in BASE if o[0] != "game/G/g"] + [("game/D/d_debug", 0x700, "hasm"), ("game/G/g", 0x790, "c")]
        lst = self.LIST_G1 + []
        self.assertFails("lists game/G/g:g_one, which the base symbol_addrs.debug.txt does not put in that object",
                         base_list=lst, debug_objs=dbg, debug_list=lst,
                         debug_syms=[("g_stub", 0x700), ("g_one", 0x790), ("g_two", 0x7A0)])

    def test_own_split_inside_an_object_moves_nothing(self):
        # the split starts inside G (at g_two), not at its start: g_two's start does not move
        dbg = BASE + [("game/D/d_debug", 0x780, "hasm"), ("game/G/g2", 0x7C0, "c")]
        self.assertFails("which the base symbol_addrs.debug.txt does not put in that object",
                         debug_objs=dbg, debug_syms=[("g_stub", 0x780), ("g_two", 0x7C0)])

    def test_split_moves(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        base, head = Path(tmp.name) / "base", Path(tmp.name) / "head"
        Tree(base, debug_list=self.LIST_G1)
        Tree(head, debug_objs=self.G_STUB, debug_list=self.LIST_G1, debug_syms=[("g_stub", 0x700), ("g_one", 0x740)])
        self.assertEqual(listcheck.split_moves(base, head, "debug"), {GAME_VRAM + 0x700: GAME_VRAM + 0x740})
        self.assertEqual(listcheck.split_moves(base, head, "eu"), {})
        self.assertEqual(listcheck.split_moves(base, base, "debug"), {})

    def test_split_moves_needs_a_listed_function(self):
        # the same split over shared C (g_one not listed in the base, like xldtob): nothing moves
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        base, head = Path(tmp.name) / "base", Path(tmp.name) / "head"
        Tree(base)
        Tree(head, debug_objs=self.G_STUB, debug_syms=[("g_stub", 0x700), ("g_one", 0x740)])
        self.assertEqual(listcheck.split_moves(base, head, "debug"), {})

    def test_another_versions_file(self):
        dbg = BASE + [("game/G/g_eu", 0x780, "hasm")]
        self.assertFails("debug: ROM 0x2780-0x2800 of game/G/g is c code in the base", debug_objs=dbg,
                         debug_list=self.LIST_NO_G2)

    def test_hasm_file_that_is_not_the_versions_own(self):
        # a plain name: a shared hasm file, which only the US yaml's own change may make of C
        dbg = BASE + [("game/G/g2", 0x780, "hasm")]
        self.assertFails("debug: ROM 0x2780-0x2800 of game/G/g is c code in the base", debug_objs=dbg,
                         debug_list=self.LIST_NO_G2)

    def test_own_file_that_the_us_yaml_names(self):
        objs = BASE + [("game/G/g_debug", 0x780, "hasm")]
        self.assertFails("debug: ROM 0x2780-0x2800 of game/G/g is c code in the base", objs=objs, debug_objs=objs,
                         eu_objs=BASE, debug_list=self.LIST_NO_G2)

    def test_listed_in_debug_but_shared_in_eu(self):
        # g_two is the ROM's asm in debug only: EU shares it, so EU's own hasm file may not take it
        eu = BASE + [("game/G/g_eu", 0x780, "hasm")]
        self.assertFails("eu: ROM 0x2780-0x2800 of game/G/g is c code in the base", eu_objs=eu)

    def test_own_hasm_while_the_line_stays(self):
        dbg = BASE + [("game/G/g_debug", 0x780, "hasm")]
        self.assertFails("lists game/G/g:g_two, which the base symbol_addrs.debug.txt does not put in that object",
                         debug_objs=dbg)

    def test_own_hasm_source_is_a_symlink(self):
        dbg = BASE + [("game/G/g_debug", 0x780, "hasm")]
        out = self.run_check(debug_objs=dbg, debug_list=self.LIST_NO_G2, link_src={"game/G/g_debug.s": "g.c"})
        self.assertIn("debug: ROM 0x2780-0x2800 of game/G/g is c code in the base", out)

    def test_own_hasm_of_no_us_object(self):
        # any name that ends in _debug is not enough: it must be <a US object>_debug
        dbg = BASE + [("game/Z/zz_debug", 0x780, "hasm")]
        self.assertFails("debug: ROM 0x2780-0x2800 of game/G/g is c code in the base", debug_objs=dbg,
                         debug_list=self.LIST_NO_G2)

    def test_own_hasm_name_with_an_empty_part(self):
        # game/G//g_debug is no name of the yaml's forms (and not the US yaml's game/G/g_debug either)
        objs = BASE + [("game/G/g_debug", 0x780, "hasm")]
        dbg = BASE + [("game/G//g_debug", 0x780, "hasm")]
        out = self.run_check(objs=objs, debug_objs=dbg, eu_objs=BASE, debug_list=self.LIST_NO_G2)
        self.assertNotEqual(out, "")   # the yaml's line forms refuse it (and own_file would)

    def test_own_hasm_absolute_name(self):
        dbg = BASE + [("/tmp/game/G/g_debug", 0x780, "hasm")]
        with tempfile.TemporaryDirectory() as d:
            out = self.run_check(debug_objs=[(n.replace("/tmp", d), a, t) for n, a, t in dbg],
                                 debug_list=self.LIST_NO_G2)
        self.assertNotEqual(out, "")   # the yaml's line forms refuse it (and own_file would)

    def test_own_hasm_through_a_symlinked_folder(self):
        # src/game/G is a symlink to a folder outside src/: its g_debug.s is not the tree's own file
        dbg = BASE + [("game/G/g_debug", 0x780, "hasm")]
        out = self.run_check(debug_objs=dbg, debug_list=self.LIST_NO_G2, link_dir="game/G")
        self.assertIn("debug: ROM 0x2780-0x2800 of game/G/g is c code in the base", out)

    def test_own_file_names(self):
        with tempfile.TemporaryDirectory() as d:
            root = Path(d)
            (root / "src" / "game" / "G").mkdir(parents=True)
            (root / "src" / "game" / "G" / "g_debug.s").write_text("")
            us = {"game/G/g": None}
            self.assertTrue(listcheck.own_file(root, "game/G/g_debug", "debug", us))
            for name in ("game/G//g_debug", "/game/G/g_debug", "game/G/g_debug/", "game/G/g_eu", "game/Z/zz_debug",
                         "game/G/../G/g_debug"):
                self.assertFalse(listcheck.own_file(root, name, "debug", us), name)
            self.assertFalse(listcheck.own_file(root, "game/G/g_debug", "debug", {**us, "game/G/g_debug": None}))
            # the name form alone: even with such US names, an empty part or a leading / is refused
            odd = {"game/G//g": None, "/game/G/g": None}
            self.assertFalse(listcheck.own_file(root, "game/G//g_debug", "debug", odd))
            self.assertFalse(listcheck.own_file(root, "/game/G/g_debug", "debug", odd))
            outside = root / "outside"
            (root / "src" / "game" / "G").rename(outside)
            (root / "src" / "game" / "G").symlink_to(outside)
            self.assertFalse(listcheck.own_file(root, "game/G/g_debug", "debug", us))

    def test_own_hasm_without_its_source_file(self):
        dbg = BASE + [("game/G/g_debug", 0x780, "hasm")]
        out = self.run_check(debug_objs=dbg, debug_list=self.LIST_NO_G2, drop_src=["game/G/g_debug.s"])
        self.assertIn("ROM 0x2780-0x2800 of game/G/g is c code in the base", out)


VERSION_H = """#define VERSION_ECTS  1
#define VERSION_DEBUG 2
#define VERSION_US    3
#define VERSION_EU    4
"""
# a C file of one object: f_listed and f_other are both in it; the debug list names f_listed only. f_listed's
# head is under #if as prop_scatterPieces's is (a declaration, not the body)
BODY_C = """\
#include "version.h"

#if VERSION >= VERSION_US
int f_listed(int a, int id) {
#else
int f_listed(int a) {
#endif
    int x = a;
    {BODY}
    return x;
}

int f_other(int a) {
#if VERSION >= VERSION_US
    a++;
#else
    a--;
#endif
    return a;
}

/* the head's last parameters under #if, the opening brace in each branch: as collision_findFloorCore */
int f_split_head(int a,
#if VERSION >= VERSION_US
                 int b, int c) {
#else
                 int b) {
#endif
    int x = a + b;
    {BODY2}
    return x;
}
"""


class Bodies(unittest.TestCase):
    """listcheck.py --bodies: a listed function's C body holds no code that debug reads and US does not."""

    def bodies(self, body="x += 1;", listed=("game/X/x:f_listed",), body2="x += 2;"):
        with tempfile.TemporaryDirectory() as d:
            root = Path(d)
            (root / "include").mkdir()
            (root / "include" / "version.h").write_text(VERSION_H)
            (root / "src" / "game" / "X").mkdir(parents=True)
            (root / "src" / "game" / "X" / "x.c").write_text(BODY_C.replace("{BODY}", body).replace("{BODY2}", body2))
            (root / "unmatched.debug.txt").write_text("# debug\n" + "".join(l + "\n" for l in listed))
            (root / "unmatched.eu.txt").write_text("# eu\n")
            return listcheck.listed_bodies(root)

    def assertBad(self, body, n=1, **kw):
        bad = self.bodies(body, **kw)
        self.assertEqual(len(bad), n, bad)
        return bad

    # allowed
    def test_clean_body_and_head_conditional(self):
        # the #if around the definition's head is not in the body; f_other is not listed
        self.assertEqual(self.bodies(), [])

    def test_head_split_like_collision_findFloorCore(self):
        self.assertEqual(self.bodies(listed=("game/X/x:f_split_head",)), [])

    def test_us_only_guard_without_else(self):
        # it only hides US code (or a name that debug's headers lack): debug reads nothing of it
        self.assertEqual(self.bodies("#if VERSION >= VERSION_US\n    x += ID_US_ONLY;\n#endif"), [])
        self.assertEqual(self.bodies("#if VERSION == VERSION_US\n    x += 1;\n#elif VERSION == VERSION_EU\n"
                                     "    x += 2;\n#endif"), [])

    def test_eu_only_guard_and_eu_else(self):
        # the #else of an EU test is US code that debug reads too, and the EU build checks it
        self.assertEqual(self.bodies("#if VERSION == VERSION_EU\n    x = 2;\n#endif"), [])
        self.assertEqual(self.bodies("#if VERSION == VERSION_EU\n    x = 2;\n#else\n    x = 3;\n#endif"), [])
        self.assertEqual(self.bodies("#if VERSION < VERSION_EU\n    x = 3;\n#else\n    x = 2;\n#endif"), [])

    def test_commented_directive_is_not_read(self):
        self.assertEqual(self.bodies("/*\n#if VERSION < VERSION_US\n#endif\n*/"), [])

    def test_whole_object_line_is_not_read(self):
        # an OBJECT line takes the whole object from the ROM: the check is about function lines
        self.assertEqual(self.bodies("#if VERSION == VERSION_DEBUG\n    x = 0;\n#endif", listed=("game/X/x",)), [])

    def test_function_only_debug_has(self):
        # func_debug_<address> is not in the C file: nothing to read
        self.assertEqual(self.bodies(listed=("game/X/x:f_listed", "game/X/x:func_debug_15001234")), [])

    # forbidden: code that debug reads and US does not
    def test_else_of_a_us_guard(self):
        # also `#if VERSION == VERSION_US ... #else`: debug reads the #else. Write a US/EU difference as
        # `#if VERSION == VERSION_EU <EU> #else <US> #endif` (coordinator's ruling)
        bad = self.assertBad("#if VERSION >= VERSION_US\n    x += 1;\n#else\n    x -= 1;\n#endif")
        self.assertIn("debug: game/X/x:f_listed: src/game/X/x.c:9: #if VERSION >= VERSION_US", bad[0])
        self.assertBad("#if VERSION == VERSION_US\n    x += 1;\n#else\n    x -= 1;\n#endif")

    def test_tests_true_for_debug(self):
        for cond in ("VERSION < VERSION_US", "VERSION <= VERSION_DEBUG", "VERSION == VERSION_DEBUG",
                     "VERSION != VERSION_US && VERSION != VERSION_EU", "!(VERSION >= VERSION_US)"):
            self.assertBad(f"#if {cond}\n    x = 0;\n#endif")

    def test_elif_for_debug(self):
        # the #if is EU only, but its #elif gives debug a branch of its own
        self.assertBad("#if VERSION == VERSION_EU\n    x = 2;\n#elif VERSION == VERSION_DEBUG\n    x = 1;\n#endif")

    def test_nested_in_other_conditionals(self):
        # the #ifdef fails too (a test of something other than VERSION); #if 0 passes
        bad = self.assertBad("#ifdef SOMETHING\n#if VERSION < VERSION_US\n    x = 1;\n#endif\n#endif\n"
                             "#if 0\n    x = 5;\n#endif", n=2)
        self.assertIn("#ifdef SOMETHING (tests something other than VERSION)", bad[0])
        self.assertEqual(self.bodies("#if 0\n    x = 5;\n#endif"), [])

    def test_tests_of_other_names_fail(self):
        # a macro can hide a version test: #define DBG (VERSION < VERSION_US), then #if DBG
        for cond in ("#if DBG", "#ifdef DBG", "#ifndef DBG", "#if defined(DBG)"):
            bad = self.assertBad(f"{cond}\n    x = 0;\n#endif")
            self.assertIn("tests something other than VERSION", bad[0])
        # a version test mixed with another name: devicecheck.py's reader cannot read it, and fails
        with self.assertRaises(SystemExit):
            self.bodies("#if VERSION < VERSION_US || DBG\n    x = 0;\n#endif")
        self.assertBad("#if VERSION == VERSION_EU\n    x = 2;\n#elif DBG\n    x = 0;\n#endif")

    def test_comment_inside_a_directive(self):
        # read by lines, `#if VERSION /*` newline `*/ < VERSION_US` would be `#if VERSION`: it fails anywhere
        bad = self.assertBad("#if VERSION /*\n */ < VERSION_US\n    x = 0;\n#endif")
        self.assertIn("a comment runs past the directive's line", bad[0])
        self.assertIn("src/game/X/x.c:9:", bad[0])
        # a one-line comment in a directive, and a block comment after code, are fine
        self.assertEqual(self.bodies("#if VERSION == VERSION_EU /* PAL */\n    x = 2;\n#endif\n/*\n note\n */"), [])

    def test_comment_before_the_hash(self):
        bad = self.assertBad("/**/ #if VERSION /*\n */ < VERSION_US\n    x = 0;\n#endif")
        self.assertIn("a comment runs past the directive's line", bad[0])

    def test_unknown_version_name(self):
        # VERSION_DBG is no name of version.h (a macro, say #define VERSION_DBG VERSION_DEBUG): it reads as 0
        bad = self.assertBad("#if VERSION == VERSION_DBG\n    x = 0;\n#endif")
        self.assertIn("tests something other than VERSION", bad[0])

    def test_continuation_in_a_directive(self):
        # the preprocessor splices `#i\` newline `f` to `#if`
        bad = self.bodies("#i\\\nf VERSION < VERSION_US\n    x = 0;\n#endif")
        self.assertTrue(any("a continuation splits the directive's word" in b for b in bad), bad)
        self.assertTrue(any("#if VERSION < VERSION_US" in b for b in bad), bad)
        # a continuation inside a name: devicecheck.py's reader (a space for the splice) cannot read it, and fails
        with self.assertRaises(SystemExit):
            self.bodies("#if VERSION < VERSION_\\\nUS\n    x = 0;\n#endif")
        self.assertEqual(self.bodies("#if VERSION >= \\\n    VERSION_US\n    x = 0;\n#endif"), [])

    def test_second_definition_on_its_brace_line(self):
        # the debug definition's body is on its brace line: `int f(int x) { return x - 1; }`
        bad = self.with_extra("#if VERSION >= VERSION_US\nint f_two(int x) { return x; }\n#else\n"
                              "int f_two(int x) { return x - 1; }\n#endif\n", "game/X/x:f_two")
        self.assertEqual(len(bad), 1, bad)
        self.assertIn("return x - 1; }", bad[0])

    def test_debug_head_with_code_after_its_brace(self):
        bad = self.with_extra("#if VERSION >= VERSION_US\nint f_two(int x) {\n#else\nint f_two(int x) { x -= 1;\n"
                              "#endif\n    return x;\n}\n", "game/X/x:f_two")
        self.assertEqual(len(bad), 1, bad)
        self.assertIn("x -= 1;", bad[0])

    def test_body_of_a_head_split(self):
        self.assertBad("x;", listed=("game/X/x:f_split_head",), body2="#if VERSION <= VERSION_DEBUG\n    x = 0;\n#endif")

    def test_second_definition_for_debug(self):
        # the head conditional holds two whole definitions: debug's is debug-only code
        body = "return x;\n}\n#else\nint f_two(int a) {\n    return a - 1;\n}\n#endif\n"
        text = ("#if VERSION >= VERSION_US\nint f_two(int a) {\n    return a + 1;\n}\n#else\n"
                "int f_two(int a) {\n    return a - 1;\n}\n#endif\n")
        bad = self.with_extra(text, "game/X/x:f_two")
        self.assertEqual(len(bad), 1, bad)
        self.assertIn("src/game/X/x.c:", bad[0])
        self.assertIn("return a - 1; (read by debug only, under no #if in the body)", bad[0])
        # a definition that only debug has, written in C under a debug test
        bad = self.with_extra("#if VERSION == VERSION_DEBUG\nint f_two(int a) {\n    return a;\n}\n#endif\n",
                              "game/X/x:f_two")
        self.assertEqual(len(bad), 1, bad)

    def test_statements_before_the_head_endif(self):
        text = ("int f_two(int a,\n#if VERSION >= VERSION_US\n    int b) {\n#else\n    int c) {\n    a = c;\n"
                "#endif\n    return a;\n}\n")
        bad = self.with_extra(text, "game/X/x:f_two")
        self.assertEqual(len(bad), 1, bad)
        self.assertIn("a = c;", bad[0])

    def with_extra(self, text, line):
        with tempfile.TemporaryDirectory() as d:
            root = Path(d)
            (root / "include").mkdir()
            (root / "include" / "version.h").write_text(VERSION_H)
            (root / "src" / "game" / "X").mkdir(parents=True)
            (root / "src" / "game" / "X" / "x.c").write_text(
                BODY_C.replace("{BODY}", "x;").replace("{BODY2}", "x;") + text)
            (root / "unmatched.debug.txt").write_text("# debug\n" + line + "\n")
            return listcheck.listed_bodies(root)

    def test_only_listed_functions_are_read(self):
        # f_other's #else counts once f_other is listed
        bad = self.assertBad("x += 1;", listed=("game/X/x:f_listed", "game/X/x:f_other"))
        self.assertIn("game/X/x:f_other:", bad[0])

    def test_listed_object_without_c_file(self):
        self.assertBad("x;", listed=("game/X/x:f_listed", "game/Y/y:f_y"))


class ListLines(unittest.TestCase):
    """A list line names an object by its path under src/: relative, with no empty or `..` part."""

    def test_functions_in_reads_the_original_side_of_a_port_edit(self):
        import unmatched
        text = ("#ifdef NATIVE_PORT /* port: a reason */\nvoid f(int a) {\n    port();\n}\n#else\nvoid f(void) {\n}\n#endif\n"
                "#ifndef NATIVE_PORT\nvoid g(void) {\n}\n#endif\n#ifdef NATIVE_PORT\nvoid port_only(void) {\n}\n#endif\n"
                "#if VERSION == VERSION_US\n#ifdef NATIVE_PORT\nvoid h(int a) {\n}\n#else\nvoid h(void) {\n}\n#endif\n#endif\n"
                "#ifdef OTHER\n#ifndef NATIVE_PORT\nvoid k(void) {\n}\n#endif\n#endif\n")
        values = {"VERSION_ECTS": 0, "VERSION_US": 2}
        for version, names in ((0, {"f": True, "g": True, "k": None}), (2, {"f": True, "g": True, "h": True, "k": None})):
            found = unmatched.functions_in(text, version, values)
            self.assertEqual({name: active for name, _st, _en, active, _brace in found}, names)
            for name, st, en, _active, _brace in found:
                self.assertEqual(text[st:en], f"void {name}(void) {{\n}}")

    def test_paths(self):
        import unmatched
        self.assertEqual(unmatched.parse("game/X/x:f\ngame/Y/y\n")[0], ["game/Y/y"])
        for line in ("/game/X/x:f", "game//X/x", "game/X/:f", "game/../X/x", "../x", "/etc/passwd"):
            with self.assertRaises(unmatched.ListError, msg=line):
                unmatched.parse(line + "\n")


class BodiesInTheComparison(unittest.TestCase):
    """The base-against-change check runs the body check on the change, by the base's version.h."""

    def run_check(self, body):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        base, change = Path(tmp.name) / "base", Path(tmp.name) / "head"
        Tree(base)
        Tree(change)
        (change / "src" / "game" / "B" / "b.c").write_text(
            "void b_one(void) {\n" + body + "\n}\nvoid b_two(void) {\n}\n")
        out = io.StringIO()
        argv, sys.argv = sys.argv, ["listcheck.py", str(base), str(change)]
        try:
            with contextlib.redirect_stdout(out):
                listcheck.main()
        except SystemExit as e:
            return out.getvalue() if e.code else ""
        finally:
            sys.argv = argv
        return ""

    def test_us_guard_passes(self):
        self.assertEqual(self.run_check("#if VERSION >= VERSION_US\n    f();\n#endif"), "")

    def test_debug_code_fails(self):
        self.assertIn("debug: game/B/b:b_one: src/game/B/b.c:2: #if VERSION == VERSION_DEBUG",
                      self.run_check("#if VERSION == VERSION_DEBUG\n    f();\n#endif"))

if __name__ == "__main__":
    unittest.main()
