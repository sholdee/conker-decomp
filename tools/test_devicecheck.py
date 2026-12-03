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

    def run_allow(self, base, own):
        counted, allowed, failures, notes = devicecheck.allow(self.sites, base, own)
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
        counted, allowed, failures, notes = self.run_allow([old], [G])
        self.assertNotIn("*(s32*)p", counted)
        self.assertEqual(failures, [])
        self.assertIn("takes the place of the row for", notes[0])

    def test_renamed_site_is_noted_with_the_row_it_replaces(self):
        old = (REL, "old_g", "cast_view", "*(s32*)p")
        notes = self.run_allow([old], [G])[3]
        self.assertIn("for src/game/X/x.c, g, cast_view `*(s32*)p` takes the place of the row for "
                      "src/game/X/x.c, old_g, cast_view `*(s32*)p`", notes[0])

    def test_a_new_row_needs_a_moved_or_renamed_site(self):
        # a gone base row frees no slot for another site: another class, another access in another file, a file
        # and a function both changed, an access that differs in more than one token or not in an identifier
        for old in ((REL, "old_g", "byte_pun", "*(s32*)p"),
                    ("src/game/Y/y.c", "h", "cast_view", "*(s32*)q"),
                    ("src/game/Y/y.c", "old_g", "cast_view", "*(s32*)p"),
                    (REL, "g", "cast_view", "*(u32*)q"),
                    (REL, "g", "cast_view", "*(s32*)(p+4)")):
            counted, _, failures, notes = self.run_allow([old], [G])
            self.assertIn("*(s32*)p", counted, old)
            self.assertEqual(failures, [])
            self.assertIn("this change adds a row for", notes[0])

    def test_moved_file_keeps_its_row(self):
        old = ("src/game/Old/old.c", "g", "cast_view", "*(s32*)p")
        self.assertNotIn("*(s32*)p", self.run_allow([old], [G])[0])

    def test_renamed_global_keeps_its_row_only_if_the_old_name_is_gone(self):
        old = (REL, "g", "cast_view", "*(s32*)q")  # the base read *(s32 *)q; the change names it p
        counted, _, _, notes = devicecheck.allow(self.sites, [old], [G], appears=lambda name: False)
        self.assertNotIn(G, [(s[1], s[3][0], s[0], s[3][1]) for s in counted])
        self.assertIn("takes the place of the row for", notes[0])
        counted, _, _, notes = devicecheck.allow(self.sites, [old], [G], appears=lambda name: name == "q")
        self.assertIn(G, [(s[1], s[3][0], s[0], s[3][1]) for s in counted])  # q is still there: not a rename
        self.assertIn("this change adds a row for", notes[0])

    def test_one_gone_row_takes_one_new_row(self):
        old = ("src/game/Old/old.c", "f", "cast_view", "*(void**)out")
        counted, _, _, notes = self.run_allow([old], [OUT, OUT])
        self.assertEqual(counted.count("*(void**)out"), 1)
        self.assertEqual(sum("takes the place" in n for n in notes), 1)
        self.assertEqual(sum("adds a row" in n for n in notes), 1)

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

    def gate(self, files, rows, limits):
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
            write(d / "base/devicecheck_allow.tsv", allow_rows(BASE_ROWS))
            write(d / "base/devices_max.txt", limit_text(BASE_LIMITS))
            r = subprocess.run([sys.executable, "-I", str(Path(devicecheck.__file__)), str(d / "conker"),
                                str(d / "tools/devices_max.txt"), "--base", str(d / "base/devices_max.txt"),
                                "--allow-base", str(d / "base/devicecheck_allow.tsv")],
                               capture_output=True, text=True)
            return r.returncode, r.stdout + r.stderr

    def test_base_passes(self):
        self.assertEqual(self.gate(BASE_FILES, BASE_ROWS, BASE_LIMITS)[0], 0)

    def rewrite_crash_screen(self):
        # the review's case: the crash screen's read is rewritten, so its row goes, and its slot is free
        files = dict(BASE_FILES)
        files[CRASH] = CRASH_C.replace("*(u32 *)physical", "physical")
        return files

    def test_new_fake_cannot_take_a_freed_row(self):
        files = self.rewrite_crash_screen()
        files[LIGHT] = LIGHT_C.replace("    }\n}", "    }\n    *(s32 *)((s32)effect + 0x20) = 0;\n}")
        rc, out = self.gate(files, [SAVE_ROW, (LIGHT, "light_handleEffectEvent", "cast_view", "*(s32*)((s32)effect+0x20)")],
                            BASE_LIMITS)
        self.assertEqual(rc, 1)
        self.assertIn("this change adds a row for src/game/Effects/Light/light.c, light_handleEffectEvent", out)
        self.assertIn("cast_view: 1 above the limit 1", out)

    def test_counted_device_cannot_launder_into_a_freed_row(self):
        # light.c's counted ((u8 *)effect)[0x12] rewritten as *(u8 *)((s32)effect + 0x12) with a row, limit lowered
        files = self.rewrite_crash_screen()
        files[LIGHT] = LIGHT_C.replace("((u8 *)effect)[0x12]", "*(u8 *)((s32)effect + 0x12)")
        rc, out = self.gate(files, [SAVE_ROW, (LIGHT, "light_handleEffectEvent", "cast_view", "*(u8*)((s32)effect+0x12)")],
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

    def test_swap_to_another_variable_is_not_a_rename(self):
        files = dict(BASE_FILES)
        files[SAVE] = SAVE_C.replace("*(u16 *)gEepromBuffer", "*(u16 *)gModeSettingsRecord")
        rc, out = self.gate(files, [CRASH_ROW, SAVE_ROW[:3] + ("*(u16*)gModeSettingsRecord",)], BASE_LIMITS)
        self.assertEqual(rc, 1)
        self.assertIn("this change adds a row for", out)
        self.assertIn("cast_view: 1 above the limit 1", out)


if __name__ == "__main__":
    unittest.main()
