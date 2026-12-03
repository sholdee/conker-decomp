#!/usr/bin/env python3
"""Tests of the committed-source checks of tools/accounting.py (ACCOUNTING.md, "Committed sources").

    python3 tools/test_accounting.py

They need no build and no ROM: each test writes a small conker/ tree and a link map into a temporary directory.
"""
import hashlib, subprocess, sys, tempfile, unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import accounting  # noqa: E402

# an allow list for the region tests: a table and a string in src/f_debug.s, pinned in debug at 0x16008BC8
ALLOW = {("src/f_debug.s", "tbl"): (".Lstr", {".float"}, {"debug": (0x16008BC8, 8)}, "a table"),
         ("src/f_debug.s", ".Lstr"): (".Lend", {".asciz", ".space"}, {"debug": (0x16008BD0, 7)}, "a string")}
MACRO_INC = (Path(__file__).resolve().parent.parent / "conker/include/macro.inc").read_text()
GOOD_S = '.include "macro.inc"\n\n.section .text, "ax"\n\n/* the ROM\'s bytes; # is fine here */\n' \
         'glabel func_debug_16008BC0\n    jr $ra  # return\n    nop\n'


class Tree:
    """A conker/ tree with a debug link map that links build/debug/src/<name>.s.o for each .s file given."""

    def __init__(self, case, files, macro_inc=MACRO_INC):
        tmp = tempfile.TemporaryDirectory()
        case.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)
        m = self.root / "conker"
        files = dict(files, **{"include/macro.inc": macro_inc})
        for rel, text in files.items():
            (m / rel).parent.mkdir(parents=True, exist_ok=True)
            (m / rel).write_text(text)
        (m / "build/debug").mkdir(parents=True)
        objs = [f"build/debug/{rel[:-2]}.s.o" for rel in files if rel.endswith(".s")]
        (m / "build/debug/conker.debug.map").write_text(
            "Discarded input sections\n\nLinker script and memory map\n\n" +
            "".join(f" .text          0x{0x16008BC0 + 0x10 * i:08x}       0x10 {o}\n" for i, o in enumerate(objs)))
        accounting.M, accounting.VERSION = m, "debug"

    def listing(self, rels):
        """A git ls-tree -r -z listing that commits the files `rels` with their current contents."""
        out = b""
        for rel in rels:
            data = (self.root / "conker" / rel).read_bytes()
            oid = hashlib.sha1(b"blob %d\0" % len(data) + data).hexdigest()
            out += f"100644 blob {oid}\tconker/{rel}".encode() + b"\0"
        p = self.root / "src.tree"
        p.write_bytes(out)
        return p

    def problems(self, committed=None):
        linked = accounting.linked_sources()
        out = accounting.asm_source_problems(linked)
        if committed is not None:
            out += accounting.uncommitted_sources(self.listing(committed), linked)
        return out


class CommittedSources(unittest.TestCase):
    def test_clean(self):
        t = Tree(self, {"src/f_debug.s": GOOD_S})
        self.assertEqual(t.problems(["src/f_debug.s", "include/macro.inc"]), [])

    def test_uncommitted_s(self):
        # the reproduction of the review of #119: a hasm entry whose .s splat writes during the build
        t = Tree(self, {"src/f_debug.s": GOOD_S})
        self.assertIn("is not a committed file", " ".join(t.problems(["include/macro.inc"])))

    def test_changed_after_commit(self):
        t = Tree(self, {"src/f_debug.s": GOOD_S})
        listing = t.listing(["src/f_debug.s", "include/macro.inc"])
        (t.root / "conker/src/f_debug.s").write_text(GOOD_S + "    nop\n")
        self.assertIn("not the committed blob",
                      " ".join(accounting.uncommitted_sources(listing, accounting.linked_sources())))

    def test_uncommitted_macro_inc(self):
        t = Tree(self, {"src/f_debug.s": GOOD_S})
        self.assertIn("include/macro.inc is not a committed file", " ".join(t.problems(["src/f_debug.s"])))

    def test_incbin(self):
        # the reproduction of the review of #120: a committed .s whose code is the ROM's bytes
        for line in ('.incbin "conker.debug.bin", 0x2510D0, 0xA0', '.INCBIN "conker.debug.bin"',
                     'nop; .incbin "x"', 'x: .Incbin "x"', '/* c */ .incbin "x"'):
            with self.subTest(line=line):
                t = Tree(self, {"src/f_debug.s": GOOD_S + line + "\n"})
                self.assertTrue(t.problems(), line)

    def test_include(self):
        for line in ('.include "src/f_debug.s.orig"', '.include "asm/debug/f.s"', '.INCLUDE "macro.inc" ; .incbin "x"',
                     'glabel "x: .include"'):
            with self.subTest(line=line):
                self.assertTrue(Tree(self, {"src/f_debug.s": GOOD_S + line + "\n"}).problems(), line)

    def test_macros(self):
        # a macro defined in the .s could join two arguments into a directive name
        for text in ('.macro m a b\n    .\\a\\b "x"\n.endm\nm inc bin\n', '.altmacro\n', '.irp d, x\n.endr\n',
                     ".byte '#; .incbin \"x\"\n"):
            with self.subTest(text=text):
                self.assertTrue(Tree(self, {"src/f_debug.s": GOOD_S + text}).problems(), text)

    def test_comments_hide_nothing_they_should_not(self):
        t = Tree(self, {"src/f_debug.s": GOOD_S + "# .incbin \"x\"\n/* .include \"y\"; it's */\n"})
        self.assertEqual(t.problems(), [])

    def test_macro_inc(self):
        for extra in ('.macro inc a b\n    .\\a\\b "x"\n.endm\n', '.include "other.inc"\n', '.altmacro\n'):
            with self.subTest(extra=extra):
                self.assertTrue(Tree(self, {"src/f_debug.s": GOOD_S}, MACRO_INC + extra).problems(), extra)

    def test_macro_inc_in_current_directory(self):
        t = Tree(self, {"src/f_debug.s": GOOD_S, "macro.inc": MACRO_INC})
        self.assertIn("conker/macro.inc exists", " ".join(t.problems()))

    def test_bypasses_of_the_review_of_123(self):
        for text in ('.ident "\\"#"; .word 0x3C013F80, 0x44816000, 0\n',   # an escaped quote hid the rest of the line
                     '.ident "\\"#"; .incbin "baserom.us.z64"\n',
                     'nop; .ident "x\\\\"#"\n.incbin "x"\n',
                     '.text; .pushsection .data; .popsection; .previous; .word 0x44816000; .text\n',   # section stack
                     '.set w, 0x44816000\nnop\n.reloc .-4, R_MIPS_32, w\n',   # a relocation over a nop
                     '.asciz "x\n.word 1\n"\n'):   # the assembler ends an unterminated string at the end of its line
            with self.subTest(text=text):
                self.assertTrue(Tree(self, {"src/f_debug.s": GOOD_S + text}).problems(), text)

    def test_grammar_rejects(self):
        # the follow-up of the review of #120: hand-written code committed as the ROM's words, and what else the
        # grammar leaves out
        for line in ("    /* D7CC4 150AA814 3C013F80 */ .word 0x3C013F80 /* invalid instruction */", ".WORD 1",
                     ".byte 1", ".half 1", ".short 1", ".hword 1", ".4byte 1", ".int 1", ".long 1", ".dword 1",
                     ".fill 4, 1, 0", ".space 4", ".space 4, 0xFF", '.ascii "x"', '.asciz "x"', '.string "x"',
                     ".float 1.0", ".double 1.0", ".dc.l 1", ".gpword x", ".balign 8", ".balign 8, 0x27",
                     "nop; .word 0", "x: .word 0", ".L1: .word 0", "x = 1", "x = .", ".set x, 1", ".equ x, 1",
                     ".type f, @function", ".globl f", ".global f", ".ident \"x\"", ".insn", ".reloc 0, R_MIPS_32, x",
                     ".section .text.x", '.section .data, "ax"', ".data", ".text", ".previous", ".popsection",
                     ".pushsection .text", ".if 0", ".set reorder", ".set at", ".org 0x10", ".align 2",
                     "li $at, 0x3F800000", "lui $at, %hi(x)+4", "lui $at, x+4", "lw $t0, 4($t0)+1", "NOP",
                     "addiu $sp, $sp, (-0x18 + 1)", "jal .", "j .+8", "x$: nop", "lui $q0, 1",
                     ".section .rodata\n.word x + 4", ".section .rodata\n.word 0x10, 1 << 2",
                     ".section .rodata\n.asciz \"x\"",
                     ".section .bss\n.space 4, 1", 'glabel "x: .include"', "glabel", "glabel a b"):
            with self.subTest(line=line):
                self.assertTrue(Tree(self, {"src/f_debug.s": GOOD_S + line + "\n"}).problems(), line)

    def test_grammar_accepts(self):
        text = GOOD_S + """
glabel func_debug_16008BD0
    lui        $at, %hi(gSym + 0x10)
    lw         $t0, %lo(gSym + 0x10)($at)
    addiu      $sp, $sp, -0x18
    lui        $at, (0x3F800000 >> 16)
    ori        $at, $at, (0x3F800000 & 0xFFFF)
    mtc0       $t0, $0
    c.ule.s    $f3, $f7
    bnez       $t0, .L16008BF0
  .L16008BF0:
    jr         $ra
     nop
.globl .L16008BF0
.section .rodata
glabel D_debug_tbl
    .word 0x3BA3D70A, func_debug_16008BD0, .L16008BF0
    .float 1.5, -0.25
    .half 0x1, 2
    .balign 16
.section .data
    .byte 1, 0xFF
.section .bss
    .space 0x10
"""
        self.assertEqual(Tree(self, {"src/f_debug.s": text}).problems(), [])

    def test_comments_and_strings(self):
        for line in ("# .word 0", "/* .word 1 */", "nop # .incbin \"x\"", "nop /* \" */"):
            with self.subTest(line=line):
                self.assertEqual(Tree(self, {"src/f_debug.s": GOOD_S + line + "\n"}).problems(), [], line)

    def test_data_in_text_allowed(self):
        """A tools/textdata_allow.tsv line allows its directives from its start label to its end label."""
        saved = accounting.textdata_allow
        self.addCleanup(setattr, accounting, "textdata_allow", saved)
        accounting.textdata_allow = lambda: ALLOW
        ok = GOOD_S + 'glabel tbl\n    .float 0.5, 1.0\n  .Lstr:\n    .asciz "%d\\n"\n    .space 3\n  .Lend:\n'
        self.assertEqual(Tree(self, {"src/f_debug.s": ok}).problems(), [])
        for bad in (ok.replace(".float 0.5", ".word 1"),                          # .word is not listed
                    ok.replace("  .Lend:\n", ""),                                  # the region does not end
                    ok.replace("1.0\n", "1.0\n.L1:\n.float 1.0\n"),                # another label inside
                    ok.replace("1.0\n", "1.0\nglabel fn\n.float 1.0\n"),
                    ok.replace("1.0\n", "1.0\n.globl fn; .type fn,@function; fn = .\n.float 1.0\n"),   # review of #123
                    ok.replace("1.0\n", "1.0\nnop\n"),                             # an instruction inside
                    ok.replace("1.0\n", "1.0\n.globl tbl\n"),                     # any other statement
                    ok.replace("1.0\n", "1.0\n.section .rodata\n.section .text, \"ax\"\n"),   # a section switch
                    ok.replace('"%d\\n"', '"\\x41"'),                              # an escape other than \n
                    ok.replace('"%d\\n"', '"%d\x01"'),                              # a control byte
                    ok.replace('"%d\\n"', '"%d\u00e9"'),                            # not ASCII
                    ok.replace("glabel tbl", "glabel tbl2"),                       # an entry that is not used
                    ok.replace("glabel tbl\n", "glabel tbl\n.section .rodata\n")):   # the start is not in .text
            with self.subTest(text=bad):
                self.assertTrue(Tree(self, {"src/f_debug.s": bad}).problems(), bad)
        self.assertTrue(Tree(self, {"src/g_debug.s": ok}).problems(), "an entry is for its own file only")

    def test_region_placement(self):
        """The bytes of an allowed region must be the linked bytes at the address that the trusted list pins."""
        saved = accounting.textdata_allow, accounting.VERSION
        self.addCleanup(lambda: (setattr(accounting, "textdata_allow", saved[0]),
                                 setattr(accounting, "VERSION", saved[1])))
        accounting.textdata_allow = lambda: ALLOW
        ok = GOOD_S + 'glabel tbl\n    .float 0.5, 1.0\n  .Lstr:\n    .asciz "%d\\n"\n    .space 3\n  .Lend:\n'
        Tree(self, {"src/f_debug.s": ok})
        regions = {}
        self.assertEqual(accounting.asm_source_problems(accounting.linked_sources(), regions), [])
        self.assertEqual(regions, {("src/f_debug.s", "tbl"): bytes.fromhex("3F000000 3F800000"),
                                   ("src/f_debug.s", ".Lstr"): b"%d\n\0" + bytes(3)})
        rom = {0x16008BC8: bytes.fromhex("3F000000 3F800000") + b"%d\n\0" + bytes(3)}
        objs = [(0x16008BC0, 0x16008BE0, "build/debug/src/f_debug.s.o")]

        def read(a, n):
            base, data = next(iter(rom.items()))
            return data[a - base:a - base + n] if base <= a and a + n <= base + len(data) else None
        linked = accounting.linked_sources()
        self.assertEqual(accounting.region_placement_problems(linked, regions, ALLOW, read, objs), [])
        rom[0x16008BC8] = bytes.fromhex("3F000000 3F800001") + b"%d\n\0" + bytes(3)   # other bytes there
        self.assertTrue(accounting.region_placement_problems(linked, regions, ALLOW, read, objs))
        rom[0x16008BC8] = bytes.fromhex("3F000000 3F800000") + b"%d\n\0" + bytes(3)
        small = [(0x16008BC0, 0x16008BCC, objs[0][2])]   # the object ends inside the region
        self.assertTrue(accounting.region_placement_problems(linked, regions, ALLOW, read, small))
        regions[("src/f_debug.s", "tbl")] += b"\0" * 4   # a region that grew over the next bytes
        self.assertTrue(accounting.region_placement_problems(linked, regions, ALLOW, read, objs))
        accounting.VERSION = "eu"   # no place for this version
        self.assertTrue(accounting.region_placement_problems(linked, regions, ALLOW, read, objs))

    def test_moved_region_label(self):
        """The re-attack of #123: the region's start moved up over `jr $t9; addiu $v0, $zero, 1`, written as
        raw-byte strings. The bytes 03 20 00 08 24 02 00 01 cannot be .asciz text."""
        repo = Path(__file__).resolve().parent.parent
        rel = "src/game/Math/TriBoxPointInTri/triboxpointintri.s"
        text = (repo / "conker" / rel).read_text()
        old = text[text.index("  .L150AA984:"):text.index("  .L150AA98C:\n") + len("  .L150AA98C:\n")]
        new = ('  .L150AA984:\n  .L150AA98C:\n    .asciz "\x03 "\n    .asciz ""\n    .asciz "\x08$\x02"\n'
               '    .asciz ""\n    .asciz "\x01"\n')
        self.assertIn("jr         $t9", old)
        t = Tree(self, {rel: text.replace(old, new)})
        self.assertTrue(t.problems())

    def test_macro_inc_is_fixed(self):
        for extra in (".macro w x\n    .word \\x\n.endm\n", ".set K3BASE, 0xE0000000\n", "nop\n"):
            with self.subTest(extra=extra):
                self.assertTrue(Tree(self, {"src/f_debug.s": GOOD_S}, MACRO_INC + extra).problems(), extra)
        self.assertTrue(Tree(self, {"src/f_debug.s": GOOD_S}, MACRO_INC.replace("glabel", "glabel2")).problems())

    def test_repository_sources(self):
        """Every committed .s and macro.inc of the repository passes the scan, and every line of
        tools/textdata_allow.tsv is used."""
        repo = Path(__file__).resolve().parent.parent
        files = subprocess.run(["git", "-C", str(repo), "ls-files", "conker/src/*.s"], capture_output=True,
                               text=True, check=True).stdout.split()
        self.assertTrue(files)
        accounting.M = repo / "conker"
        linked = {f"build/{f[len('conker/'):-2]}.s.o": f[len("conker/"):] for f in files}
        self.assertEqual(accounting.asm_source_problems(linked), [])

class SplitHolds(unittest.TestCase):
    """accounting.split_holds: which foreign functions a listed object's asm may hold after a split or a merge."""
    US = {"game/R/r": {"r_one", "r_two"}, "game/U/u": {"u_one"}, "game/I/i": {"i_one"}, "game/C/c": {"c_one"}}
    WHOLE = {"game/R/r", "game/U/u", "game/I/i"}   # the base lists these whole; game/C/c is shared

    # the code objects of the change's US yaml: R, U, I and C unless a test removes or renames one
    def holds(self, func, holder, head_objects, base_listed=None, moved=None):
        return accounting.split_holds(func, holder, self.US, self.WHOLE,
                                      self.WHOLE if base_listed is None else base_listed, head_objects, moved)

    def test_split_off_a_new_object(self):   # levelsetupreset -> levelsetuptraining (#254)
        self.assertTrue(self.holds("r_two", "game/T/t", self.WHOLE | {"game/T/t"}))

    def test_merge_into_an_object_the_base_lists(self):   # textureuse merged into textureload
        self.assertTrue(self.holds("u_one", "game/R/r", {"game/R/r", "game/I/i"}))

    def test_boundary_moved_between_two_listed_objects(self):   # levelinit takes a levelsetupreset function
        self.assertFalse(self.holds("r_one", "game/I/i", self.WHOLE))

    def test_function_of_a_shared_object(self):
        self.assertFalse(self.holds("c_one", "game/T/t", self.WHOLE | {"game/T/t"}))

    def test_boundary_moved_after_renaming_the_old_object(self):   # levelsetupreset renamed, then levelinit takes a function
        self.assertFalse(self.holds("r_one", "game/I/i", {"game/R/rx", "game/U/u", "game/I/i"}, moved={"game/R/r": "game/R/rx"}))

    def test_boundary_moved_into_a_renamed_holder(self):   # levelinit renamed, then it takes a levelsetupreset function
        self.assertFalse(self.holds("r_one", "game/I/ix", {"game/R/r", "game/U/u", "game/I/ix"}, moved={"game/I/i": "game/I/ix"}))

    def test_rename_with_the_old_file_left_in_place(self):
        # levelsetupreset renamed in the yamls (same start) while its old .c file stays: listcheck's moves miss it,
        # renames_by_start does not, and the moved boundary is refused
        base = {"game/R/r": (0x100, 0x80, "c"), "game/I/i": (0x80, 0x80, "c"), "game/C/c": (0x200, 0x40, "c")}
        head = {"game/R/rx": (0x100, 0x80, "c"), "game/I/i": (0x80, 0x80, "c"), "game/C/c": (0x200, 0x40, "c")}
        renamed = accounting.renames_by_start(base, head)
        self.assertEqual(renamed, {"game/R/r": "game/R/rx"})
        self.assertFalse(self.holds("r_one", "game/I/i", {"game/R/rx", "game/U/u", "game/I/i"}, moved=renamed))

    def test_merge_and_split_are_no_renames(self):
        # S5: textureuse merged away (nothing starts at its address), texturetint split off at textureload's start
        base = {"game/R/r": (0x100, 0x80, "c"), "game/U/u": (0x180, 0x40, "c")}
        head = {"game/T/t": (0x100, 0x30, "c"), "game/R/r": (0x130, 0x90, "c")}
        self.assertEqual(accounting.renames_by_start(base, head), {})

    def test_boundary_moved_after_relisting_the_old_object_by_function(self):
        # levelsetupreset's whole line becomes function and .data lines (it leaves the whole list but stays in the
        # US yaml), and levelinit's asm takes func_1500E70C: no merge, refused
        self.assertFalse(self.holds("r_one", "game/I/i", {"game/R/r", "game/U/u", "game/I/i", "game/C/c"}))

    def test_holder_listed_by_function_in_the_base(self):
        self.assertFalse(self.holds("r_one", "game/F/f", self.WHOLE, base_listed=self.WHOLE | {"game/F/f"}))



class NothingLeft(unittest.TestCase):
    """leftover_problems: a version of NOTHING_LEFT has no list line and no unpinned unnamed data slice."""
    # a game_data segment: one shared .data slice, one asset, one piece that no object owns, two .bss slices
    YAML = """segments:
  - name: game_data
    type: code
    start: 0x1000
    vram: 0x80001000
    bss_size: 0x40
    subsegments:
      - [0x1000, .data, game/A/a]
      - [0x1010, data]
      - [0x1030, rodata]
      - {start: 0x1040, type: bss, vram: 0x80001040, name: bss_80001040}
      - {start: 0x1040, type: .bss, vram: 0x80001060, name: game/A/a}
  - [0x1040]
"""
    TABLES = {"ASSET_DATA": {"x": {0x1010: (0x20, "a font")}}, "PADDING_DATA": {},
              "UNOWNED_DATA": {"x": {0x1030: (0x10, "a gap"), 0x80001040: (0x20, "a bss gap")}}}

    def setUp(self):
        import progress
        for name, table in self.TABLES.items():
            self.addCleanup(setattr, progress, name, getattr(progress, name))
            setattr(progress, name, table)

    def test_pinned_slices_pass(self):
        self.assertEqual(accounting.leftover_problems("x", self.YAML), [])
        self.assertEqual(accounting.leftover_problems("x", self.YAML, "# nothing\n\n"), [])

    def test_list_lines_fail(self):
        out = accounting.leftover_problems("x", self.YAML, "game/A/a:.data\ngame/B/b\ngame/C/c:func\n")
        self.assertEqual(len(out), 3)
        self.assertTrue(all("unmatched.x.txt lists game/" in p for p in out))

    def test_unpinned_slice_fails(self):
        import progress
        progress.UNOWNED_DATA = {"x": {0x80001040: (0x20, "a bss gap")}}
        out = accounting.leftover_problems("x", self.YAML)
        self.assertEqual(len(out), 1)
        self.assertIn("unnamed rodata slice at 0x1030 (0x10 bytes)", out[0])

    def test_wrong_size_and_missing_position_fail(self):
        import progress
        progress.UNOWNED_DATA = {"x": {0x1030: (0x20, "a gap"), 0x80001040: (0x20, "a bss gap"),
                                       0x2000: (0x10, "elsewhere")}}
        out = accounting.leftover_problems("x", self.YAML)
        self.assertEqual(len(out), 2)
        self.assertIn("0x1030 (a gap) is 0x10 bytes, not 0x20", out[0])
        self.assertIn("no data slice starts at 0x2000", out[1])

    def test_unnamed_bss_is_not_an_asset(self):
        import progress
        progress.ASSET_DATA = {"x": {0x1010: (0x20, "a font"), 0x80001040: (0x20, "not a bss asset")}}
        progress.UNOWNED_DATA = {"x": {0x1030: (0x10, "a gap")}}
        out = accounting.leftover_problems("x", self.YAML)
        self.assertTrue(any("unnamed bss slice at 0x80001040" in p for p in out), out)

    def test_versions(self):
        self.assertEqual(accounting.NOTHING_LEFT, ("us", "eu", "debug"))


class CodeFigures(unittest.TestCase):
    """figure_problems: tools/padding.tsv has exactly the pad rows of the build, and tools/progress.py gives the
    code bytes and the shared bytes that accounting.py counts, for every version other than US."""
    # 0x3000 code bytes: init/I/i (0x1000, with 0x40 of padding), game/G/g (0x800; its function g_two, 0x400, is
    # listed), game/H/h (0x800, listed whole) and debugger/D/d (0x1000)
    YAML = ("segments:\n"
            "  - name: init\n    type: code\n    start: 0x1000\n    vram: 0x10001000\n    subsegments:\n"
            "      - [0x1000, c, init/I/i]\n"
            "  - name: game\n    type: code\n    start: 0x2000\n    vram: 0x15000000\n    subsegments:\n"
            "      - [0x2000, c, game/G/g]\n"
            "      - [0x2800, c, game/H/h]\n"
            "  - name: debugger\n    type: code\n    start: 0x3000\n    vram: 0x16000000\n    subsegments:\n"
            "      - [0x3000, c, debugger/D/d]\n"
            "  - [0x4000]\n")
    PADDING = ("# version\tobject\tlabel\tbytes\n"
               "x\tinit/I/i\tpad_10001FC0\t64\n"
               "y\tgame/G/g\tpad_150007C0\t64\n")
    FOUND = [("init/I/i", "pad_10001FC0", 0x40)]
    TOTAL, SHARED = 0x3000 - 0x40, 0x3000 - 0x40 - 0x800 - 0x400

    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.m = Path(tmp.name)
        (self.m / "conker.x.yaml").write_text(self.YAML)
        (self.m / "unmatched.x.txt").write_text("game/G/g:g_two\ngame/H/h\n")
        (self.m / "symbol_addrs.x.txt").write_text("g_one = 0x15000000; // type:func\n"
                                                   "g_two = 0x15000400; // type:func\n")

    def problems(self, padding=PADDING, found=FOUND, total=TOTAL, shared=SHARED):
        return accounting.figure_problems("x", self.m, padding, found, total, shared)

    def test_same_figures_pass(self):
        self.assertEqual(self.problems(), [])

    def test_a_missing_row_fails_and_names_it(self):
        out = self.problems(padding=self.PADDING.replace("x\t", "z\t"))
        self.assertEqual(len(out), 2, out)
        self.assertIn("x\tinit/I/i\tpad_10001FC0\t64", out[0])
        self.assertIn("tools/progress.py counts 9,216 of 12,288 x code bytes", out[1])

    def test_a_row_that_the_build_does_not_have_fails(self):
        out = self.problems(found=[])
        self.assertEqual(len(out), 1, out)
        self.assertIn("The build's rows are: (none)", out[0])

    def test_another_total_fails(self):
        out = self.problems(total=self.TOTAL + 4, shared=self.SHARED + 4)
        self.assertEqual(len(out), 1, out)
        self.assertIn("but this build has 9,156 of 12,228", out[0])

    def test_another_shared_figure_fails(self):
        self.assertEqual(len(self.problems(shared=self.SHARED - 4)), 1)

    def test_a_bad_row_fails(self):
        out = self.problems(padding=self.PADDING + "x\tgame/G/g\t64\n")
        self.assertEqual(len(out), 1, out)
        self.assertIn("tools/padding.tsv:4:", out[0])

    def test_committed_rows_are_c_objects_of_their_version(self):
        sys.path.insert(0, str(Path(__file__).resolve().parent))
        import listcheck
        import progress
        tools = Path(__file__).resolve().parent
        for ver, pads in progress.padding_rows((tools / "padding.tsv").read_text()).items():
            code = listcheck.code_entries((tools.parent / f"conker/conker.{ver}.yaml").read_text(), ver)
            for obj in pads:
                self.assertEqual(code.get(obj, (0, 0, None))[2], "c", f"padding.tsv: {ver} {obj}")


DOC = """| | US | Debug |
|---|---:|---:|
| Debug-only data that no object owns (the three pieces below) | - | 32 |
| Unnamed data slices that no object has yet (below) | 0 | 4,128 |

| Piece (debug) | Size | Before | After | Bytes |
|---|---:|---|---|---|
| `.rodata` 0x236750 | 0x10 | a | b | - |
| `.bss` 0x800ADE00 | 0x10 | c | d | - |

| Slice | Size | Before | After | Owner (by its references) |
|---|---:|---|---|---|
| `.data` 0xBFB0 | 0x1000 | e | f | g |
| `.rodata` 0x21F1F0 | 0x10 | h | i | j |
| `.bss` 0x80098AF0 | 0x10 | k | l | m |

Text after the table.
"""


class DocTotals(unittest.TestCase):
    def test_totals_match(self):
        self.assertEqual(accounting.doc_total_problems(DOC), [])

    def test_identical_edit_merge(self):
        # two pull requests each delete a different 0x10 row and make the same edit to the total (4,128 to
        # 4,112): each one alone is right, and git merges both without a conflict
        total = ("| 0 | 4,128 |", "| 0 | 4,112 |")
        row_a = "| `.rodata` 0x21F1F0 | 0x10 | h | i | j |\n"
        row_b = "| `.bss` 0x80098AF0 | 0x10 | k | l | m |\n"
        self.assertEqual(accounting.doc_total_problems(DOC.replace(*total).replace(row_a, "")), [])
        self.assertEqual(accounting.doc_total_problems(DOC.replace(*total).replace(row_b, "")), [])
        p = accounting.doc_total_problems(DOC.replace(*total).replace(row_a, "").replace(row_b, ""))
        self.assertEqual(len(p), 1)
        self.assertIn("gives 4,112 bytes, but the 1 rows", p[0])
        self.assertIn("add up to 4,096", p[0])

    def test_dash_and_empty_table(self):
        doc = DOC.replace("| - | 32 |", "| - | - |")
        doc = doc.replace("| `.rodata` 0x236750 | 0x10 | a | b | - |\n| `.bss` 0x800ADE00 | 0x10 | c | d | - |\n", "")
        self.assertEqual(accounting.doc_total_problems(doc), [])

    def test_missing_summary_row(self):
        doc = DOC.replace("| Unnamed data slices that no object has yet (below) | 0 | 4,128 |\n", "")
        self.assertEqual(len(accounting.doc_total_problems(doc)), 1)

    def test_wrong_piece_total(self):
        p = accounting.doc_total_problems(DOC.replace("| - | 32 |", "| - | 48 |"))
        self.assertEqual(len(p), 1)
        self.assertIn("Debug-only data", p[0])

if __name__ == "__main__":
    unittest.main()
