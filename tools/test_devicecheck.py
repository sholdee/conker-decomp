#!/usr/bin/env python3
"""Tests of tools/devicecheck.py's expression classes (which casts count, and in which class) and of its
allow-list (tools/devicecheck_allow.tsv).

    python3 tools/test_devicecheck.py

They need no code tree: each test reads a few lines of C written here. The Gate tests write a small tree to a
temporary directory and run the check on it as CI does.
"""
import contextlib, io, subprocess, sys, tempfile, unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import devicecheck  # noqa: E402


def classes(stmt):
    """The classes of the casts in one statement, in the order of the casts."""
    return [cls for cls, _, _ in devicecheck.expression_sites(devicecheck.tokenize(stmt))]


def file_sites(text, rel="src/game/X/x.c"):
    """[(class, path, line, where)] of a file's text, as devicecheck.scan gives them."""
    src = devicecheck.Source(rel, text, devicecheck.strip(text))
    return [(cls, rel, ln, where) for cls, ln, _, where in src.sites()]


class CastView(unittest.TestCase):
    def test_index_zero_forms_count(self):
        for stmt in ("y = *(s32 *)p;", "*(s32 *)p = 0;", "y = *((s32 *)p);", "y = *(((s32 *)(p)));",
                     "y = *(Vec3f *)pos;", "y = *(s32 *)p->q;", "f(*(u32 *)addr);", "return *(s16 *)p;"):
            self.assertEqual(classes(stmt), ["cast_view"], stmt)

    def test_older_forms_still_count(self):
        for stmt in ("y = ((s16 *)mtx)[12];", "y = *((s32 *)p + 2);", "q = &((s32 *)p)[3];", "y = ((s32 *)p)[0];"):
            self.assertEqual(classes(stmt), ["cast_view"], stmt)

    def test_variable_offset_in_the_operand_counts(self):
        # the view is read at index 0; the variable is in what the cast takes
        for stmt in ("y = *(s32 *)(timers + off);", "*(u16 *)((u8 *)tab + i * 8) = 0xFFFF;",
                     "y = ((s32 *)(timers + off))[0];"):
            self.assertEqual(classes(stmt), ["cast_view"], stmt)

    def test_array_pointer_view_counts(self):
        # `*` reads the array (index 0); the variable index after it is the array's
        self.assertEqual(classes("q = &(*(u16 (*)[])p)[i + 1];"), ["cast_view"])

    def test_not_counted(self):
        for stmt in ("q = (s32 *)p;", "y = a * (s32 *)p;", "y = ((s16 *)tab)[i * 3 + j];", "y = ((T *)p)->field;",
                     "y = *((s32 *)p + i);", "y = (s32)*p;", "y = (u8 *)p + i * 4;", "f((s32 *)p);"):
            self.assertEqual(classes(stmt), [], stmt)


class ClassOrder(unittest.TestCase):
    def test_address_is_byte_pun(self):
        for stmt in ("y = *(s32 *)&f;", "y = *(u8 *)&x;", "y = ((u8 *)&x)[3];", "y = *((u8 *)&x + 3);"):
            self.assertEqual(classes(stmt), ["byte_pun"], stmt)

    def test_byte_offset_is_raw_offset(self):
        self.assertEqual(classes("q = (u8 *)p + 0x24;"), ["raw_offset"])
        self.assertEqual(classes("y = *((u8 *)p + 8);"), ["raw_offset"])

    def test_volatile_is_only_volatile(self):
        self.assertEqual(classes("y = *(volatile u32 *)p;"), [])
        self.assertEqual(classes("y = *(volatile u8 *)&x;"), [])

    def test_outer_cast_is_a_cast_of_its_own(self):
        # master counts `((s16 *)((u8 *)p + 8))[0]` as cast_view (outer) and raw_offset (inner); the `*` form is
        # the same read (one class per access is a follow-up)
        self.assertEqual(classes("y = *(s16 *)((u8 *)p + 8);"), ["cast_view", "raw_offset"])
        self.assertEqual(classes("y = ((s16 *)((u8 *)p + 8))[0];"), ["cast_view", "raw_offset"])
        self.assertEqual(classes("*(s8 *)((u8 *)&g - 4) = 1;"), ["cast_view", "byte_pun"])


C_FILE = """\
#define OPCODE(g) (*(s8 *)(g))
void f(s32 *out, u8 *buf) {
    *(void **)out = NULL;
    if (*(u16 *)buf != 0) {
        *(void **)out = buf;
    }
}

s32 g(u8 *p) {
    return *(s32 *)p;
}
"""
REL = "src/game/X/x.c"
OUT = (REL, "f", "cast_view", "*(void**)out")
BUF = (REL, "f", "cast_view", "*(u16*)buf")
MACRO = (REL, "#define OPCODE", "cast_view", "*(s8*)(g)")
G = (REL, "g", "cast_view", "*(s32*)p")


class AllowList(unittest.TestCase):
    def setUp(self):
        self.sites = file_sites(C_FILE)

    def run_allow(self, base, own, gone=(), new=()):
        """allow() on the sites of C_FILE; gone: the words and paths that the tree no longer has, new: those that
        the base's tree did not have (by default every old name and path is still there, and no name is new)."""
        counted, allowed, failures, notes = devicecheck.allow(
            self.sites, base, own, lambda name: name not in gone, lambda path: path not in gone,
            lambda name: name not in new, lambda path: path not in new)
        return sorted(s[3][1] for s in counted), sorted(s[3][1] for s in allowed), failures, notes

    def test_keys(self):
        self.assertEqual(sorted((s[1], s[3][0], s[0], s[3][1]) for s in self.sites),
                         sorted([MACRO, OUT, OUT, BUF, G]))

    def test_rows_exempt_their_sites(self):
        rows = [OUT, OUT, MACRO]
        counted, allowed, failures, notes = self.run_allow(rows, rows)
        self.assertEqual(counted, ["*(s32*)p", "*(u16*)buf"])
        self.assertEqual(allowed, ["*(s8*)(g)", "*(void**)out", "*(void**)out"])
        self.assertEqual((failures, notes), ([], []))

    def test_one_row_for_two_equal_sites_exempts_one(self):
        counted, _, failures, _ = self.run_allow([OUT], [OUT])
        self.assertEqual(counted.count("*(void**)out"), 1)
        self.assertEqual(failures, [])

    def test_stale_row_fails(self):
        gone = (REL, "f", "cast_view", "*(s32*)gone")
        _, _, failures, _ = self.run_allow([OUT, gone], [OUT, gone])
        self.assertEqual(len(failures), 1)
        self.assertIn("1 row(s) for src/game/X/x.c, f, cast_view `*(s32*)gone`, which has 0 site(s)", failures[0])

    def test_more_rows_than_sites_fails(self):
        _, _, failures, _ = self.run_allow([G, G], [G, G])
        self.assertIn("2 row(s)", failures[0])

    def test_row_removed_with_its_site_passes(self):
        gone = (REL, "f", "cast_view", "*(s32*)gone")
        self.assertEqual(self.run_allow([OUT, gone], [OUT])[2:], ([], []))

    def test_row_removed_while_its_site_stays_fails(self):
        counted, _, failures, _ = self.run_allow([OUT, BUF], [OUT])
        self.assertNotIn("*(u16*)buf", counted)  # CI trusts the base's row ...
        self.assertIn("whose site is still there", failures[0])  # ... and fails the change

    def test_new_row_counts_until_it_merges(self):
        counted, _, failures, notes = self.run_allow([], [G])
        self.assertIn("*(s32*)p", counted)
        self.assertEqual(failures, [])
        self.assertIn("A new row changes the gate and needs the owner's approval", notes[0])

    def test_renamed_site_keeps_its_row(self):
        # the base names the function old_g; the change renamed it to g and its row with it
        old = (REL, "old_g", "cast_view", "*(s32*)p")
        counted, allowed, failures, notes = self.run_allow([old], [G], gone={"old_g"}, new={"g"})
        self.assertNotIn("*(s32*)p", counted)
        self.assertEqual(failures, [])
        self.assertIn("takes the place of the row for", notes[0])

    def test_renamed_site_is_noted_with_the_row_it_replaces(self):
        old = (REL, "old_g", "cast_view", "*(s32*)p")
        notes = self.run_allow([old], [G], gone={"old_g"}, new={"g"})[3]
        self.assertIn("for src/game/X/x.c, g, cast_view `*(s32*)p` takes the place of the row for "
                      "src/game/X/x.c, old_g, cast_view `*(s32*)p`", notes[0])

    def test_a_new_row_needs_a_moved_or_renamed_site(self):
        # a gone base row frees no slot for another site: another class, another access in another file, an
        # access that differs in more than one token or not in an identifier, or the same access in a function
        # or a file that is still there (the old site was rewritten, and a new one written elsewhere)
        for old in ((REL, "old_g", "byte_pun", "*(s32*)p"),
                    ("src/game/Y/y.c", "h", "cast_view", "*(s32*)q"),
                    (REL, "g", "cast_view", "*(u32*)q"),
                    (REL, "g", "cast_view", "*(s32*)(p+4)"),
                    (REL, "old_g", "cast_view", "*(s32*)p"),
                    ("src/game/Y/y.c", "g", "cast_view", "*(s32*)p"),
                    ("src/game/Y/y.c", "old_g", "cast_view", "*(s32*)p")):
            counted, _, failures, notes = self.run_allow([old], [G], gone={"q"})
            self.assertIn("*(s32*)p", counted, old)
            self.assertEqual(failures, [])
            self.assertIn("this change adds a row for", notes[0])

    def test_moved_file_keeps_its_row(self):
        old = ("src/game/Old/old.c", "g", "cast_view", "*(s32*)p")
        self.assertNotIn("*(s32*)p", self.run_allow([old], [G], gone={"src/game/Old/old.c"}, new={REL})[0])

    def test_renamed_and_moved_site_keeps_its_row(self):
        # rename.py, then mvfile.py: the function and the file both changed, and both old ones are gone
        old = ("src/game/Old/old.c", "old_g", "cast_view", "*(s32*)p")
        gone, new = {"src/game/Old/old.c", "old_g"}, {REL, "g"}
        self.assertNotIn("*(s32*)p", self.run_allow([old], [G], gone, new)[0])
        self.assertIn("*(s32*)p", self.run_allow([old], [G], {"src/game/Old/old.c"}, new)[0])
        self.assertIn("*(s32*)p", self.run_allow([old], [G], {"old_g"}, new)[0])
        self.assertIn("*(s32*)p", self.run_allow([old], [G], gone, {REL})[0])  # g was in the base already
        self.assertIn("*(s32*)p", self.run_allow([old], [G], gone, {"g"})[0])  # and so was x.c

    def test_renamed_macro_keeps_its_row(self):
        old = (REL, "#define OLD_OPCODE", "cast_view", "*(s8*)(g)")
        self.assertNotIn("*(s8*)(g)", self.run_allow([old], [MACRO], gone={"OLD_OPCODE"}, new={"OPCODE"})[0])
        self.assertIn("*(s8*)(g)", self.run_allow([old], [MACRO], gone={"OLD_OPCODE"})[0])
        self.assertIn("*(s8*)(g)", self.run_allow([old], [MACRO], new={"OPCODE"})[0])

    def test_renamed_global_keeps_its_row_only_if_the_old_name_is_gone(self):
        old = (REL, "g", "cast_view", "*(s32*)q")  # the base read *(s32 *)q; the change names it p
        keys = lambda sites: [(s[1], s[3][0], s[0], s[3][1]) for s in sites]
        no = lambda name: False
        counted, _, _, notes = devicecheck.allow(self.sites, [old], [G], appears=no, in_base=no)
        self.assertNotIn(G, keys(counted))
        self.assertIn("takes the place of the row for", notes[0])
        counted, _, _, notes = devicecheck.allow(self.sites, [old], [G], appears=lambda name: name == "q", in_base=no)
        self.assertIn(G, keys(counted))  # q is still there: not a rename
        self.assertIn("this change adds a row for", notes[0])
        counted, _, _, notes = devicecheck.allow(self.sites, [old], [G], appears=no, in_base=lambda name: name == "p")
        self.assertIn(G, keys(counted))  # the base had p: q was replaced by another variable, not renamed
        self.assertIn("this change adds a row for", notes[0])

    def test_one_gone_row_takes_one_new_row(self):
        # one gone row and two new rows of one key: one pairs, the other adds a row, and its site stays counted. A
        # move takes every site along, so the paired one fails and counts too.
        old = ("src/game/Old/old.c", "f", "cast_view", "*(void**)out")
        counted, _, failures, notes = self.run_allow([old], [OUT, OUT], gone={"src/game/Old/old.c"}, new={REL})
        self.assertEqual(counted.count("*(void**)out"), 2)
        self.assertEqual(sum("takes the place" in n for n in notes), 1)
        self.assertEqual(sum("adds a row" in n for n in notes), 1)
        self.assertEqual(len(failures), 1)
        self.assertIn("is paired with a gone row, but a site of the same class and access in its file is still counted",
                      failures[0])

    def test_read_allow(self):
        with tempfile.TemporaryDirectory() as d:
            p = Path(d) / "allow.tsv"
            p.write_text("# header\n\n" + "\t".join(OUT + ("a void * out-parameter",)) + "\n")
            self.assertEqual(devicecheck.read_allow(p), [OUT])
            self.assertEqual(devicecheck.read_allow(Path(d) / "missing.tsv"), [])
            for bad in ("\t".join(OUT) + "\n",                                       # no reason
                        "\t".join(OUT[:2] + ("volatile",) + OUT[3:] + ("r",)) + "\n"):  # not an expression class
                p.write_text(bad)
                with self.assertRaises(SystemExit), contextlib.redirect_stderr(io.StringIO()):
                    devicecheck.read_allow(p)


class PortEdits(unittest.TestCase):
    """The sites of port edits (`#ifdef NATIVE_PORT`): only the original side is read."""
    VALUES = {"VERSION_US": 3, "VERSION_EU": 4}

    def lines(self, text):
        """[(class, line)] of a file's text, read for each version as scan does."""
        with tempfile.TemporaryDirectory() as d:
            p = Path(d) / "x.c"
            p.write_text(text)
            return [(cls, ln) for cls, ln, _ in devicecheck.file_sites(p, "src/x.c", self.VALUES)]

    def body(self, *lines):
        return "void f(void) {\n" + "\n".join(lines) + "\n}\n"

    def test_a_device_on_the_port_side_is_not_read(self):
        self.assertEqual(self.lines(self.body("#ifdef NATIVE_PORT /* port: matching: no */", "a = *(s32 *)p; // matching: x",
                                              "#endif")), [("matching_comments", 2)])
        self.assertEqual(self.lines(self.body("#ifdef NATIVE_PORT /* port: a reason */", "a = *(s32 *)p; // matching: x",
                                              "#endif")), [])
        self.assertEqual(self.lines(self.body("#ifndef NATIVE_PORT", "a = 1;", "#else", "a = *(s32 *)p;", "#endif")), [])

    def test_a_device_on_the_original_side_is_found(self):
        self.assertEqual(self.lines(self.body("#ifdef NATIVE_PORT", "a = 1;", "#else", "a = *(s32 *)p; // matching: x",
                                              "#endif")), [("matching_comments", 5), ("cast_view", 5)])
        self.assertEqual(self.lines(self.body("#ifndef NATIVE_PORT", "a = *(s32 *)&f;", "#endif")), [("byte_pun", 3)])
        self.assertEqual(self.lines("#ifdef NATIVE_PORT\n#define R(p) (p)\n#else\n#define R(p) (*(s32 *)(p))\n#endif\n"),
                         [("cast_view", 4)])

    def test_version_conditionals_inside_and_around(self):
        inside = self.body("#ifdef NATIVE_PORT", "#if VERSION == VERSION_EU", "a = *(s32 *)p;", "#endif", "#else",
                           "#if VERSION == VERSION_EU", "a = *(s32 *)q;", "#else", "a = *(s32 *)&f;", "#endif", "#endif")
        self.assertEqual(sorted(self.lines(inside)), [("byte_pun", 10), ("cast_view", 8)])
        around = self.body("#if VERSION == VERSION_EU", "#ifdef NATIVE_PORT", "a = *(s32 *)p;", "#else", "a = *(s32 *)q;",
                           "#endif", "#else", "#ifndef NATIVE_PORT", "a = *(s32 *)&f;", "#else", "a = *(s32 *)p;", "#endif",
                           "#endif")
        self.assertEqual(sorted(self.lines(around)), [("byte_pun", 10), ("cast_view", 6)])

    def test_another_conditional_inside(self):
        self.assertEqual(self.lines(self.body("#ifdef NATIVE_PORT", "#else", "#ifdef FOO", "a = *(s32 *)p;", "#else",
                                              "a = *(s32 *)q;", "#endif", "#endif")), [("cast_view", 5)])

    def test_an_unknown_form_fails(self):
        for site in ("#if defined(NATIVE_PORT)\n#endif", "#if !defined NATIVE_PORT && VERSION == VERSION_EU\n#endif",
                     "#if NATIVE_PORT\n#endif", "#if 0\n#elif defined(NATIVE_PORT)\n#endif",
                     "#ifdef NATIVE_PORT\n#elif VERSION == VERSION_EU\n#endif", "#ifdef NATIVE_PORT\n#elif FOO\n#endif",
                     "#define NATIVE_PORT", "#undef NATIVE_PORT", "#ifdef NATIVE_PORT FOO\n#endif"):
            with self.subTest(site), self.assertRaises(SystemExit) as stop:
                self.lines("int a;\n" + site + "\n")
            self.assertRegex(str(stop.exception), r"^FAIL: src/x\.c:[23]: cannot read the port edit `#")

    CUT = (  # (the line that is reported, a text that the C preprocessor reads and a line reader does not)
        (4, "#ifdef NATIVE_PORT\nint p;\n#el\\\nse\nvoid original(void) { volatile int x; }\n#endif"),
        (4, "#ifdef NATIVE_PORT\nint p;\n#\\\nelse\nint o;\n#endif"), (3, "#ifdef NATIVE_PORT\n%:else\nint o;\n#endif"),
        (2, "#ifdef \\\nNATIVE_PORT\nint p;\n#endif"), (2, "#ifdef NATIVE_\\\nPORT\nint p;\n#endif"),
        (2, "#if FOO || \\\ndefined(NATIVE_PORT)\nint p;\n#endif"), (3, "#ifndef NATIVE_PORT\n#else \\\n\nint p;\n#endif"),
        (4, "#ifdef NATIVE_PORT\nint p; \\\n#else\nint o;\n#endif"), (3, "#ifdef NATIVE_PORT\n// p \\\n#else\nint o;\n#endif"),
        (5, "#ifndef NATIVE_PORT\nint o;\n/* end\n*/ #endif\nint b; /* next */"),
        (3, "#ifdef NATIVE_PORT\n# /* a\n*/ else\nint o;\n#endif"), 
        (3, "#ifdef NATIVE_PORT\n#else /* a\nb */\nint o;\n#endif"), (3, "#ifdef NATIVE_PORT\n#endif /* a\nb */"),
        (2, "#ifndef NATIVE_PORT /* port: a\nb */\nint o;\n#endif"))

    def test_a_conditional_that_is_cut_fails(self):
        import unmatched
        for line, text in self.CUT:
            with self.subTest(text), self.assertRaises(SystemExit) as stop:
                self.lines("int a;\n" + text + "\n")
            self.assertRegex(str(stop.exception), rf"^FAIL: src/x\.c:{line}: cannot read the port edits of this file: ")
            with self.subTest(text), self.assertRaises(SystemExit) as stop:
                unmatched.functions_in("int a;\n" + text + "\n", 3, self.VALUES, "src/x.c")
            self.assertRegex(str(stop.exception), rf"^FAIL: src/x\.c:{line}: ")

    def test_the_forms_that_are_not_cut(self):
        for text in ("#ifdef NATIVE_PORT /* port: a\n reason */\nint p;\n#endif /* one line */\n",
                     "#ifdef NATIVE_PORT\n#endif\n#define A \\\n  1\n/* a\n   b */\n#if 0 /* c */\n#endif\n",
                     "#el\\\nse NATIVE_PORTS\n",
                     "#ifdef NATIVE_PORT\n#endif\n#\n# /* one line */\n"):
            self.assertEqual(devicecheck.port_edit_faults(text), [])

    def test_the_progress_figures_leave_the_port_side_out(self):
        import importlib.util
        if importlib.util.find_spec("yaml") is None:
            self.skipTest("no PyYAML")
        import progress
        text = "struct A {\n#ifdef NATIVE_PORT /* port: a reason */\n    int p;\n#else\n    int o;\n#endif\n};\n"
        self.assertEqual([stmt.split() for _, stmt in progress.statements(progress.strip_c(text))], [["int", "o"], ["struct", "A"]])

    def test_a_longer_name_is_another_conditional(self):
        self.assertEqual(self.lines(self.body("#ifdef NATIVE_PORTS", "a = *(s32 *)p;", "#endif")), [("cast_view", 3)])


VERSION_H = "#define VERSION_US 2\n#define VERSION_EU 3\n"
CRASH = "src/debugger/Debugger/CrashScreen/crashscreen.c"
LIGHT = "src/game/Effects/Light/light.c"
SAVE = "src/game/Save/SaveData/savedata.c"
CRASH_C = "void func_debug_16000DB0(u32 physical) {\n    debugger_printValue(22, 0, *(u32 *)physical);\n}\n"
LIGHT_C = ("void light_handleEffectEvent(void *effect, u8 *message, u8 event) {\n"
           "    // matching: a byte-array read of unk12 makes IDO load *message first\n"
           "    if (*message != ((u8 *)effect)[0x12]) {\n        return;\n    }\n}\n")
SAVE_C = ("static u8 gEepromBuffer[0x80];\nstatic u8 gModeSettingsRecord[0x68];\n"
          "s32 save_readFile(u16 sum) {\n    return sum != *(u16 *)gEepromBuffer;\n}\n"
          "void save_clear(void) {\n    gEepromBuffer[2] = gModeSettingsRecord[2] = 0;\n}\n")
CRASH_ROW = (CRASH, "func_debug_16000DB0", "cast_view", "*(u32*)physical")
SAVE_ROW = (SAVE, "save_readFile", "cast_view", "*(u16*)gEepromBuffer")
BASE_FILES = {CRASH: CRASH_C, LIGHT: LIGHT_C, SAVE: SAVE_C}
BASE_ROWS = [CRASH_ROW, SAVE_ROW]
BASE_LIMITS = {"matching_comments": 1, "cast_view": 1}


class Gate(unittest.TestCase):
    """The check as CI runs it after this change merges: the base branch's limits and allow-list are the trusted
    ones, and the change brings its own code, limits and list. The base tree is BASE_FILES with BASE_ROWS."""

    def gate(self, files, rows, limits, base_rows=BASE_ROWS, base_limits=BASE_LIMITS, base_files=BASE_FILES,
             args=()):
        with tempfile.TemporaryDirectory() as d:
            d = Path(d)

            def write(path, text):
                path.parent.mkdir(parents=True, exist_ok=True)
                path.write_text(text)
            write(d / "conker/include/version.h", VERSION_H)
            for rel, text in files.items():
                write(d / "conker" / rel, text)
            allow_rows = lambda rs: "".join("\t".join(r + ("reason",)) + "\n" for r in rs)
            limit_text = lambda ls: "".join(f"{c} {ls.get(c, 0)}\n" for c in devicecheck.CLASSES)
            write(d / "tools/devicecheck_allow.tsv", allow_rows(rows))
            write(d / "tools/devices_max.txt", limit_text(limits))
            write(d / "base/devicecheck_allow.tsv", allow_rows(base_rows))
            write(d / "base/conker/include/version.h", VERSION_H)
            for rel, text in base_files.items():
                write(d / "base/conker" / rel, text)
            write(d / "base/devices_max.txt", limit_text(base_limits))
            r = subprocess.run([sys.executable, "-I", str(Path(devicecheck.__file__)), str(d / "conker"),
                                str(d / "tools/devices_max.txt"), "--base", str(d / "base/devices_max.txt"),
                                "--allow-base", str(d / "base/devicecheck_allow.tsv"),
                                "--base-tree", str(d / "base/conker"), *args],
                               capture_output=True, text=True)
            return r.returncode, r.stdout + r.stderr

    def test_base_passes(self):
        self.assertEqual(self.gate(BASE_FILES, BASE_ROWS, BASE_LIMITS)[0], 0)

    def test_a_port_edit_does_not_hide_a_new_device(self):
        site = "#ifdef NATIVE_PORT /* port: a reason */\n    x = %s;\n#else\n    x = %s;\n#endif\n"
        for port, original, status in (("*(s32 *)p", "y", 0), ("y", "*(s32 *)p", 1)):
            files = {**BASE_FILES, LIGHT: LIGHT_C + "void g(void) {\n" + site % (port, original) + "}\n"}
            rc, out = self.gate(files, BASE_ROWS, BASE_LIMITS)
            self.assertEqual((rc, "cast_view: 1 above the limit 1" in out), (status, bool(status)), out)

    def rewrite_crash_screen(self):
        # the review's case: the crash screen's read is rewritten, so its row goes, and its slot is free
        files = dict(BASE_FILES)
        files[CRASH] = CRASH_C.replace("*(u32 *)physical", "physical")
        return files

    def test_new_fake_cannot_take_a_freed_row(self):
        files = self.rewrite_crash_screen()
        files[LIGHT] = LIGHT_C.replace("    }\n}", "    }\n    *(s32 *)((s32)effect + 0x20) = 0;\n}")
        row = (LIGHT, "light_handleEffectEvent", "cast_view", "*(s32*)((s32)effect+0x20)")
        rc, out = self.gate(files, [SAVE_ROW, row],
                            BASE_LIMITS)
        self.assertEqual(rc, 1)
        self.assertIn("this change adds a row for src/game/Effects/Light/light.c, light_handleEffectEvent", out)
        self.assertIn("cast_view: 1 above the limit 1", out)

    def test_counted_device_cannot_launder_into_a_freed_row(self):
        # light.c's counted ((u8 *)effect)[0x12] rewritten as *(u8 *)((s32)effect + 0x12) with a row, limit lowered
        files = self.rewrite_crash_screen()
        files[LIGHT] = LIGHT_C.replace("((u8 *)effect)[0x12]", "*(u8 *)((s32)effect + 0x12)")
        row = (LIGHT, "light_handleEffectEvent", "cast_view", "*(u8*)((s32)effect+0x12)")
        rc, out = self.gate(files, [SAVE_ROW, row],
                            dict(BASE_LIMITS, cast_view=0))
        self.assertEqual(rc, 1)
        self.assertIn("this change adds a row for", out)
        self.assertIn("sets 0, below the count 1", out)

    def test_renamed_global_keeps_its_row(self):
        # tools/rename.py renames gEepromBuffer everywhere, and its row with it
        files = dict(BASE_FILES)
        files[SAVE] = SAVE_C.replace("gEepromBuffer", "gEepromRecord")
        rc, out = self.gate(files, [CRASH_ROW, SAVE_ROW[:3] + ("*(u16*)gEepromRecord",)], BASE_LIMITS)
        self.assertEqual(rc, 0, out)
        self.assertIn("takes the place of the row for src/game/Save/SaveData/savedata.c, save_readFile, cast_view "
                      "`*(u16*)gEepromBuffer`", out)

    def test_renamed_and_moved_function_keeps_its_row(self):
        # tools/rename.py renames save_readFile, then tools/mvfile.py moves its file
        moved = "src/game/Save/SaveFile/savefile.c"
        files = {CRASH: CRASH_C, LIGHT: LIGHT_C, moved: SAVE_C.replace("save_readFile", "save_readRecord")}
        rc, out = self.gate(files, [CRASH_ROW, (moved, "save_readRecord") + SAVE_ROW[2:]], BASE_LIMITS)
        self.assertEqual(rc, 0, out)
        self.assertIn("takes the place of the row for src/game/Save/SaveData/savedata.c, save_readFile", out)

    def test_same_access_in_another_function_of_the_file_is_not_a_rename(self):
        # the review's case A: one crash-screen read is rewritten, and the same read is written in another
        # function of the file, which is still there, as is func_debug_16000DB0
        dump = "void func_debug_16000DB0(u32 address) {\n    f(*(u32 *)address);\n    f(*(u32 *)address);\n}\n"
        other = "void func_16000304(u32 address) {\n    f(*(u32 *)address);\n}\n"
        row = (CRASH, "func_debug_16000DB0", "cast_view", "*(u32*)address")
        files = dict(BASE_FILES)
        files[CRASH] = dump.replace("f(*(u32 *)address);\n}", "f(address);\n}") + other
        rc, out = self.gate(files, [row, (CRASH, "func_16000304", "cast_view", "*(u32*)address"), SAVE_ROW],
                            BASE_LIMITS, base_rows=[row, row, SAVE_ROW])
        self.assertEqual(rc, 1)
        self.assertIn("this change adds a row for src/debugger/Debugger/CrashScreen/crashscreen.c, func_16000304", out)
        self.assertIn("cast_view: 1 above the limit 1", out)

    def test_same_access_in_another_file_that_is_still_there_is_not_a_move(self):
        # the review's case B: both files define osContGetReadData; the read of contreaddata.c is rewritten, and a
        # second one is written in contreaddata2.c
        one, two = "src/libultra/io/contreaddata.c", "src/libultra/io/contreaddata2.c"
        read = "void osContGetReadData(u8 *ptr) {\n    readformat = *(__OSContReadFormat *)ptr;\n}\n"
        row = lambda path: (path, "osContGetReadData", "cast_view", "*(__OSContReadFormat*)ptr")
        files = dict(BASE_FILES)
        files[one] = read.replace("*(__OSContReadFormat *)ptr", "ptr[0]")
        files[two] = read.replace("}\n", "    readformat = *(__OSContReadFormat *)ptr;\n}\n")
        rc, out = self.gate(files, BASE_ROWS + [row(two), row(two)], BASE_LIMITS,
                            base_rows=BASE_ROWS + [row(one), row(two)])
        self.assertEqual(rc, 1)
        self.assertIn("this change adds a row for src/libultra/io/contreaddata2.c, osContGetReadData", out)
        self.assertIn("cast_view: 1 above the limit 1", out)

    def test_replacing_a_global_by_another_one_is_not_a_rename(self):
        # every gEepromBuffer becomes gModeSettingsRecord: the old name is gone, but the base has the new one
        files = dict(BASE_FILES)
        files[SAVE] = SAVE_C.replace("gEepromBuffer", "gModeSettingsRecord")
        rc, out = self.gate(files, [CRASH_ROW, SAVE_ROW[:3] + ("*(u16*)gModeSettingsRecord",)], BASE_LIMITS)
        self.assertEqual(rc, 1)
        self.assertIn("this change adds a row for", out)

    def test_new_fake_cannot_take_the_row_of_a_renamed_site(self):
        # the third review's case: func_debug_16000DB0 is renamed with its rows, a fake is added in func_16000304,
        # which the base has, and a counted device is removed elsewhere. Only the renamed rows replace the old ones.
        dump = ("void func_debug_16000DB0(u32 address, u32 physical) {\n" + "    f(*(u32 *)address);\n" * 3
                + "    f(*(u32 *)physical);\n}\n")
        other = "void func_16000304(u32 address) {\n    g(address);\n}\n"
        base_files = dict(BASE_FILES, **{CRASH: dump + other})
        rows = lambda fn: [(CRASH, fn, "cast_view", "*(u32*)address")] * 3 + [(CRASH, fn, "cast_view",
                                                                                "*(u32*)physical")]
        files = dict(BASE_FILES)
        files[CRASH] = (dump.replace("func_debug_16000DB0", "func_debug_crashDump")
                        + other.replace("g(address);", "D_debug_1600AC98 = *(u32 *)address;"))
        files[LIGHT] = LIGHT_C.replace("((u8 *)effect)[0x12]", "effect->unk12")
        fake = (CRASH, "func_16000304", "cast_view", "*(u32*)address")
        gate = lambda *args: self.gate(files, rows("func_debug_crashDump") + [fake, SAVE_ROW], BASE_LIMITS,
                                       base_rows=rows("func_debug_16000DB0") + [SAVE_ROW], base_files=base_files,
                                       args=args)
        _, out = gate()
        self.assertIn("this change adds a row for src/debugger/Debugger/CrashScreen/crashscreen.c, func_16000304", out)
        self.assertEqual(out.count("takes the place of the row for"), 4)
        self.assertNotIn("func_16000304, cast_view `*(u32*)address` takes the place", out)
        _, listed = gate("--list", "cast_view")
        self.assertIn("conker/src/debugger/Debugger/CrashScreen/crashscreen.c:8: cast_view\n", listed)  # the fake

    def test_new_fake_cannot_take_a_row_by_a_second_rename(self):
        # the fourth review's case: two renames in one file, a fake in the second renamed function with a row, one
        # honest row dropped, and a counted device removed elsewhere
        dump = ("void func_debug_16000DB0(u32 address, u32 physical) {\n" + "    f(*(u32 *)address);\n" * 3
                + "    f(*(u32 *)physical);\n}\n")
        other = "void func_16000304(u32 address) {\n    g(address);\n}\n"
        row = lambda fn, acc="*(u32*)address": (CRASH, fn, "cast_view", acc)
        base_rows = [row("func_debug_16000DB0")] * 3 + [row("func_debug_16000DB0", "*(u32*)physical"), SAVE_ROW]
        files = dict(BASE_FILES)
        files[CRASH] = (dump.replace("func_debug_16000DB0", "func_debug_zDump")
                        + other.replace("func_16000304", "func_debug_aDump")
                        .replace("g(address);", "g(*(u32 *)address);"))
        files[LIGHT] = LIGHT_C.replace("((u8 *)effect)[0x12]", "effect->unk12")
        rows = [row("func_debug_zDump")] * 2 + [row("func_debug_zDump", "*(u32*)physical"), row("func_debug_aDump"),
                                                SAVE_ROW]
        rc, out = self.gate(files, rows, BASE_LIMITS, base_rows=base_rows,
                            base_files=dict(BASE_FILES, **{CRASH: dump + other}))
        self.assertEqual(rc, 1)
        self.assertIn("the new row for src/debugger/Debugger/CrashScreen/crashscreen.c, func_debug_aDump, cast_view "
                      "`*(u32*)address` is paired with a gone row, but a site of the same class and access in its file "
                      "is still counted", out)

    def test_new_fake_cannot_take_the_row_of_a_renamed_global_reader(self):
        # the one-row variant: save_readFile is renamed, save_clear is renamed to save_checkRecord and given a fake
        # read with a row, and the honest row is dropped
        files = dict(BASE_FILES)
        files[SAVE] = (SAVE_C.replace("save_readFile", "save_readRecord")
                       .replace("void save_clear(void) {\n",
                                "s32 save_checkRecord(void) {\n    h(*(u16 *)gEepromBuffer);\n"))
        rc, out = self.gate(files, [CRASH_ROW, (SAVE, "save_checkRecord") + SAVE_ROW[2:]], BASE_LIMITS)
        self.assertEqual(rc, 1)
        self.assertIn("the new row for src/game/Save/SaveData/savedata.c, save_checkRecord, cast_view "
                      "`*(u16*)gEepromBuffer` is paired with a gone row", out)

    def test_swap_to_another_variable_is_not_a_rename(self):
        files = dict(BASE_FILES)
        files[SAVE] = SAVE_C.replace("*(u16 *)gEepromBuffer", "*(u16 *)gModeSettingsRecord")
        rc, out = self.gate(files, [CRASH_ROW, SAVE_ROW[:3] + ("*(u16*)gModeSettingsRecord",)], BASE_LIMITS)
        self.assertEqual(rc, 1)
        self.assertIn("this change adds a row for", out)
        self.assertIn("cast_view: 1 above the limit 1", out)


if __name__ == "__main__":
    unittest.main()
