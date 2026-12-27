"""Tests of the port-edit check (port/tools/porteditcheck.py). Each known way around the check
has a test that must fail."""
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

from checkutil import TOOLS, git, repo_with_base
import porteditcheck as pc

GOOD = """\
#include "x.h"
/* port: the host reads the ROM file instead */
#ifdef NATIVE_PORT
int a;
#else
int b;
#endif
#ifndef NATIVE_PORT /* port: N64 hardware only */
int c;
#endif
"""
BASE_C = '#include "x.h"\n#if VERSION >= 3\nint v;\n#endif\n'
LIMITS = "port_edits 0\n"
PHASE6_SITE = "#ifdef NATIVE_PORT /* port: phase 6, four-byte slot (question 7) */\nint slot;\n#endif\n"


def scan(text, base_names=frozenset({"VERSION", "X"})):
    return pc.scan_file("conker/src/a.c", text, set(base_names))


class TreeForms(unittest.TestCase):
    def test_phase6_checks_all_site_comments(self):
        for text in ("/* port: original reason\n * STALE (question 69) */\n" + PHASE6_SITE,
                     "int x; /* port: STALE */\n" + PHASE6_SITE,
                     "// STALE\n// original reason\n" + PHASE6_SITE,
                     PHASE6_SITE.replace(" */", " */ /* STALE */"),
                     PHASE6_SITE.replace("int slot;", "// STALE\nint slot;"),
                     PHASE6_SITE.replace("#endif", "#else\nint x; /* STALE */\n#endif")):
            with self.subTest(text=text):
                _, failures = scan(text)
                self.assertTrue(any("phase 6" in f and "STALE" in f for f in failures), failures)

    def test_phase6_question_forms(self):
        for marker in ("questions 64 and 77", "questions 7 and 77", "Q64", "Question 69", "stale",
                       "question #64", "questions 7 & 69", "#64", "questions #7, 32, 69",
                       "Q7, 32, & 69", "StAlE_bytes",
                       "question\n * 64", "question 50", "questions 32, 33 and 80", "questions 49 and 55"):
            with self.subTest(marker=marker):
                _, failures = scan(PHASE6_SITE.replace("question 7", marker))
                self.assertTrue(any("phase 6" in f for f in failures), failures)
        _, failures = scan(PHASE6_SITE.replace("int slot;", "// question\n// 64\nint slot;"))
        self.assertTrue(any("phase 6" in f for f in failures), failures)

    def test_phase6_allows_its_questions_and_ignores_unrelated_text(self):
        text = "/* STALE */\n\n" + PHASE6_SITE.replace("question 7", "Q7, 64-bit slots, questions 32, 33 and\n * 34")
        text = text.replace("int slot;", 'const char *s = "STALE question 69";')
        self.assertEqual(scan(text + "// STALE\n")[1], [])
        self.assertEqual(scan("int x; // questions #7, 32 & #34\n" + PHASE6_SITE)[1], [])

    def test_phase6_allows_round_8_questions(self):
        for marker in ("question 49", "question 51", "Q52", "question 53", "question #54",
                       "questions 49, 51, 52, 53 and 54"):
            with self.subTest(marker=marker):
                self.assertEqual(scan(PHASE6_SITE.replace("question 7", marker))[1], [])

    def test_phase6_allows_question_81(self):
        # A missing return value, in the question 81 form, is a phase 6 kind.
        site = ("#ifdef NATIVE_PORT /* port: phase 6, missing return value (question 81): return 1 */\n"
                "    return 1;\n#endif\n")
        for text in (site, PHASE6_SITE.replace("question 7", "question 81"),
                     PHASE6_SITE.replace("question 7", "questions 7 and 81")):
            with self.subTest(text=text):
                sites, failures = scan(text)
                self.assertEqual(failures, [])
                self.assertEqual([s.kind for s in sites], ["phase6_edits"])

    def test_phase6_comment_rejects_phase5_references(self):
        for marker in ("question 64", "question 69", "STALE"):
            with self.subTest(marker=marker):
                _, failures = scan(PHASE6_SITE.replace("question 7", marker))
                self.assertTrue(any("phase 6" in f and marker in f for f in failures))

    def test_allowed_forms_count_one_site_each(self):
        sites, failures = scan(GOOD)
        self.assertEqual(failures, [])
        self.assertEqual([(s[1], s[2]) for s in sites], [(2, 7), (8, 10)])

    def test_site_needs_a_port_comment_with_a_reason(self):
        for text in ("#ifdef NATIVE_PORT\n#endif\n", "/* port: */\n#ifdef NATIVE_PORT\n#endif\n",
                     "/* for the port: x y z */\n#ifdef NATIVE_PORT\n#endif\n",
                     "/* port: too far up */\n\n#ifdef NATIVE_PORT\n#endif\n"):
            self.assertTrue(scan(text)[1], text)

    def test_other_spellings_fail(self):
        for text in ("/* port: x y z */\n#if NATIVE_PORT\n#endif\n",
                     "/* port: x y z */\n#if defined(NATIVE_PORT)\n#endif\n",
                     "/* port: x y z */\n#if !defined(NATIVE_PORT)\n#endif\n",
                     "/* port: x y z */\n#if NATIVE_PORT && VERSION == 3\n#endif\n",
                     "#if defined(NATIVE_\\\nPORT)\nint x;\n#endif\n",
                     "/* port: x y z */\n#ifdef NATIVE_\\\nPORT\n#endif\n"):
            self.assertTrue(scan(text)[1], text)

    def test_elif_define_undef_and_code_fail(self):
        for text in ("#if X\n#elif NATIVE_PORT\n#endif\n", "#define NATIVE_PORT 1\n", "#undef NATIVE_PORT\n",
                     "int x = NATIVE_PORT;\n", "#define ALIAS NATIVE_PORT\n"):
            self.assertTrue(scan(text)[1], text)

    def test_a_conditional_that_is_cut_fails(self):
        site = "#ifdef NATIVE_PORT /* port: x y z */\nint p;\n"
        for text in (site + "#el\\\nse\nint o;\n#endif\n", site + "#else \\\n\nint o;\n#endif\n",
                     site + "%:else\nint o;\n#endif\n", site + "/* end\n*/ #endif\nint b;\n",
                     site + "# /* a\n*/ else\nint o;\n#endif\n", site + "#else /* a\nb */\nint o;\n#endif\n",
                     site + "int q; \\\n#endif\n#endif\n",
                     "#ifndef NATIVE_PORT /* port: x y z,\n   aligned, N64 */\nint o;\n#endif\n"):
            with self.subTest(text):
                self.assertTrue(any("each conditional is on one line" in f for f in scan(text)[1]))
        self.assertEqual(scan("#ifdef NATIVE_PORT /* port: x y z,\n   and more */\nint p;\n#endif\n")[1], [])

    def test_elif_in_a_site_fails(self):
        _, failures = scan("/* port: x y z */\n#ifdef NATIVE_PORT\nint a;\n#elif FOO\nint b;\n#endif\n")
        self.assertTrue(any("#elif in a port edit" in f for f in failures))

    def test_define_in_a_site_fails(self):
        _, failures = scan("/* port: x y z */\n#ifdef NATIVE_PORT\n#define HOSTY 1\n#endif\n#if HOSTY\n#endif\n")
        self.assertTrue(any("#define HOSTY in a port edit" in f for f in failures))

    def test_new_macro_name_in_a_site_fails(self):
        for name in ("__i386", "__SIZEOF_POINTER__ == 4", "__GNUC_MINOR__", "__has_include(<port/buildinfo.h>)"):
            _, failures = scan(f"/* port: x y z */\n#ifdef NATIVE_PORT\n#if {name}\n#endif\n#endif\n")
            self.assertTrue(any("no conditional of the base" in f for f in failures), name)
        _, failures = scan("/* port: x y z */\n#ifdef NATIVE_PORT\n#if VERSION >= 3\n#endif\n#endif\n")
        self.assertEqual(failures, [])

    def test_include_and_pragma_in_a_site_fail(self):
        for line in ('#include "port/hostmacros.h"', "#include_next <x.h>", '#pragma GCC diagnostic ignored "-Wall"',
                     '_Pragma("GCC diagnostic ignored \\"-Wall\\"")', '%:include "port/hostmacros.h"',
                     "%:pragma GCC system_header", "%:define HOSTY 1"):
            _, failures = scan(f"/* port: x y z */\n#ifdef NATIVE_PORT\n{line}\n#endif\n")
            self.assertTrue(any("in a port edit" in f for f in failures), line)

    def test_comments_and_strings_are_not_code(self):
        self.assertEqual(scan('/* NATIVE_PORT */\nconst char *s = "NATIVE_PORT";\n// #ifdef NATIVE_PORT\n'),
                         ([], []))

    def test_unclosed_site_fails(self):
        self.assertTrue(scan("/* port: x y z */\n#ifdef NATIVE_PORT\nint a;\n")[1])


ACCESSOR = "#define GFX_OPCODE(cmd) (*(s8 *)&(cmd))\n"
BASE_H = "/* the opcode byte */\n" + ACCESSOR + "int h;\n"


def accessor_site(native="#define GFX_OPCODE(cmd) ((s8)((cmd).w0 >> 24))", other=ACCESSOR.strip()):
    return ("/* the opcode byte */\n/* port: a command is two host-order words */\n#ifndef NATIVE_PORT\n"
            f"{other}\n#else\n{native}\n#endif\nint h;\n")


class RedefinedMacros(unittest.TestCase):
    """The rule of question 45 (port/docs/questions.md), on a synthetic header."""

    def scan(self, text, base_names=frozenset({"VERSION"}), base_text=BASE_H):
        return pc.scan_file("conker/include/a.h", text, set(base_names), base_text)

    def test_accessor_redefinition_passes(self):
        sites, failures = self.scan(accessor_site())
        self.assertEqual(failures, [])
        self.assertEqual(sites[0][4], [("GFX_OPCODE", 6)])

    def test_new_macro_name_fails(self):
        for text in (accessor_site(native="#define HOST_ONLY 1", other="int keep;"),
                     accessor_site(native="#define NEWNAME(cmd) (cmd)", other="#define NEWNAME(cmd) 0")):
            _, failures = self.scan(text)
            self.assertTrue(any("in a port edit" in f for f in failures), text)

    def test_changed_parameter_list_fails(self):
        _, failures = self.scan(accessor_site(native="#define GFX_OPCODE(cmd, n) ((s8)((cmd).w0 >> n))"))
        self.assertTrue(any("parameter list" in f for f in failures))
        _, failures = self.scan(accessor_site(native="#define GFX_OPCODE 0"))
        self.assertTrue(any("parameter list" in f for f in failures))

    def test_changed_base_side_fails(self):
        _, failures = self.scan(accessor_site(other="#define GFX_OPCODE(cmd) (*(u8 *)&(cmd))"))
        self.assertTrue(any("not the base file's definition" in f for f in failures))

    def test_macro_tested_by_a_base_conditional_fails(self):
        _, failures = self.scan(accessor_site(), base_names={"VERSION", "GFX_OPCODE"})
        self.assertTrue(any("a conditional of the base's game source tests it" in f for f in failures))

    def test_denied_tokens_in_the_port_body_fail(self):
        for body in ('_Pragma("GCC diagnostic ignored \\"-Wall\\"") ((cmd).w0)', "__pragma(warning) (cmd).w0",
                     "({ asm(\"nop\"); (cmd).w0; })", "(__attribute__((unused)) int)(cmd).w0", "#cmd",
                     "cmd##_w0"):
            _, failures = self.scan(accessor_site(native=f"#define GFX_OPCODE(cmd) {body}"))
            self.assertTrue(any("which a port edit must not hold" in f for f in failures), body)

    def test_site_away_from_the_base_definition_fails(self):
        # the base definition stays at its line, and a site at the end redefines the name
        moved = BASE_H + accessor_site().split("\n", 1)[1]
        _, failures = self.scan(moved)
        self.assertTrue(any("#define GFX_OPCODE in a port edit" in f for f in failures))
        # the definition moved into a site at another place
        _, failures = self.scan("/* the opcode byte */\nint h;\n" + accessor_site().split("\n", 1)[1])
        self.assertTrue(any("not where the base defined it" in f for f in failures))
        # the site in place, and a second site at the end that redefines the name again
        _, failures = self.scan(accessor_site() + accessor_site(native="#define GFX_OPCODE(cmd) 0").split("\n", 1)[1])
        self.assertTrue(any("#define GFX_OPCODE in a port edit" in f for f in failures))

    def test_two_sites_with_the_same_name_fail(self):
        with tempfile.TemporaryDirectory() as d:
            tmp = Path(d)
            repo_with_base(tmp, {"conker/include/a.h": BASE_H, "conker/include/b.h": BASE_H})
            for rel in ("conker/include/a.h", "conker/include/b.h"):
                (tmp / rel).write_text(accessor_site())
            _, failures = pc.scan(tmp, {"VERSION"}, "port")
            self.assertTrue(any("in a second port edit (the first is conker/include/a.h:6)" in f for f in failures))

    def test_undef_and_nested_define_still_fail(self):
        _, failures = self.scan(accessor_site(native="#undef GFX_OPCODE\n#define GFX_OPCODE(cmd) 0"))
        self.assertTrue(any("#undef in a port edit" in f for f in failures))
        _, failures = self.scan(accessor_site(native="#if VERSION\n#define GFX_OPCODE(cmd) 0\n#endif"))
        self.assertTrue(any("in a port edit" in f for f in failures))

    def test_uses_are_listed(self):
        with tempfile.TemporaryDirectory() as d:
            tmp = Path(d)
            uses = ("#include \"a.h\"\nint f(Gfx g) { return GFX_OPCODE(g); }\nint k(Gfx g) { return GFX_OPCODE(g); }\n"
                    "#define OP2(c) GFX_OPCODE(c)\nint w(Gfx g) { return OP2(g); }\n#undef GFX_OPCODE\n")
            repo_with_base(tmp, {"conker/include/a.h": BASE_H, "conker/src/b.c": uses,
                                 "port/portedits_max.txt": "port_edits 1 pending=1\n"})
            (tmp / "conker/include/a.h").write_text(accessor_site())
            (tmp / "port/portedits_max.txt").write_text("port_edits 1\n")
            _, notes, failures = pc.run(tmp, tmp / "port/portedits_max.txt", "port", "port")
            self.assertEqual(failures, [])
            self.assertIn("redefined macro GFX_OPCODE (conker/include/a.h:6): used on 2 lines, in 1 file", notes)
            self.assertIn("    conker/src/b.c: 2 lines", notes)
            self.assertIn("  through macro OP2 (conker/src/b.c:4), whose body names GFX_OPCODE: used on 1 line, in "
                          "1 file", notes)
            out = subprocess.run([sys.executable, str(TOOLS / "porteditcheck.py"), "--repo", str(tmp), "--list",
                                  "--source-base", "port"], capture_output=True, text=True).stdout
            self.assertIn("(redefines GFX_OPCODE)", out)
            self.assertIn("conker/src/b.c: 2 lines", out)


class Changes(unittest.TestCase):
    """The change part, in a repository whose branch `port` is both the source base and the limit base."""

    def run_check(self, edit, limits=LIMITS, source_base="port"):
        with tempfile.TemporaryDirectory() as d:
            tmp = Path(d)
            repo_with_base(tmp, {"conker/src/a.c": BASE_C, "conker/lib/ultralib/include/PR/os.h": "int os;\n",
                                 "tools/t.py": "x = 1\n", "port/portedits_max.txt": LIMITS})
            edit(tmp)
            (tmp / "port/portedits_max.txt").write_text(limits)
            return pc.run(tmp, tmp / "port/portedits_max.txt", "port", source_base)

    def test_no_change_passes(self):
        rows, _, failures = self.run_check(lambda tmp: None)
        self.assertEqual(failures, [])
        self.assertEqual(rows, [("port_edits", 0, 0)])

    def test_the_root_texts_that_describe_the_port_may_change(self):
        for name, passes in (("README.md", True), ("THIRD_PARTY.md", True), ("LICENSE", True), ("docs/decompilation.md", True),
                             ("docs/README.md", False)):
            def edit(tmp):
                (tmp / name).parent.mkdir(exist_ok=True)
                (tmp / name).write_text("the port\n")
            with self.subTest(name):
                self.assertEqual(self.run_check(edit)[2] == [], passes)

    def test_the_tools_that_read_port_edits_need_a_reason(self):  # test_portbase.py has the cases with a reason
        for name, message in (("tools/devicecheck.py", "devicecheck.py: this file .* give a commit the trailer line"),
                              ("viewer/scripts/gen.ts", "gen.ts: this file .* give a commit the trailer line"),
                              ("tools/listcheck.py", "listcheck.py: changed outside port/")):
            def edit(tmp):
                (tmp / name).parent.mkdir(parents=True, exist_ok=True)
                (tmp / name).write_text("reads a site\n")
            with self.subTest(name):
                failures = self.run_check(edit)[2]
                self.assertEqual(len(failures), 1, failures)
                self.assertRegex(failures[0], message)

    def test_counted_site_passes_with_its_limit_raised_on_the_base_first(self):
        def edit(tmp):
            (tmp / "conker/src/a.c").write_text(BASE_C + "/* port: the host has no PI */\n#ifdef NATIVE_PORT\n"
                                                "int host;\n#endif\n")
        _, _, failures = self.run_check(edit)
        self.assertTrue(any("1 is 1 above the base limit 0" in f for f in failures))
        self.assertFalse(any("outside a port edit" in f for f in failures))  # the change is inside the site

    SITE = "/* port: the host has no PI */\n#ifdef NATIVE_PORT\nint host;\n#endif\n"

    def merge_into_base(self, tmp, files):
        """Commit files on the base branch `port` and merge it into `work`. `master` stays the source base."""
        git(tmp, "branch", "master", "port")
        git(tmp, "checkout", "-q", "port")
        for rel, text in files.items():
            (tmp / rel).write_text(text)
        git(tmp, "commit", "-qam", "on the base")
        git(tmp, "checkout", "-q", "work")
        git(tmp, "merge", "-q", "port")

    def test_raise_only_change_passes(self):
        _, notes, failures = self.run_check(lambda tmp: None, limits="port_edits 2 pending=2\n")
        self.assertEqual(failures, [])
        self.assertTrue(any("raise-only" in n for n in notes))

    def test_raise_with_new_sites_fails(self):
        _, _, failures = self.run_check(lambda tmp: (tmp / "conker/src/a.c").write_text(BASE_C + self.SITE),
                                        limits="port_edits 1\n")
        self.assertTrue(any("1 is 1 above the base limit 0" in f for f in failures))

    def test_raise_with_a_change_to_a_check_script_fails(self):
        # a raise-only change that also weakens a check
        _, _, failures = self.run_check(lambda tmp: (tmp / "tools/t.py").write_text("x = 2\n"),
                                        limits="port_edits 3 pending=3\n")
        self.assertTrue(any("also changes 1 other files (tools/t.py)" in f for f in failures))
        def edit(tmp):
            (tmp / "port/tools").mkdir()
            (tmp / "port/tools/porteditcheck.py").write_text("# weakened\n")
        _, _, failures = self.run_check(edit, limits="port_edits 3 pending=3\n")
        self.assertTrue(any("port/tools/porteditcheck.py" in f for f in failures))

    def test_headroom_that_no_raise_gave_fails(self):
        # the base has 0 sites and a limit of 1 with no pending amount
        def edit(tmp):
            self.merge_into_base(tmp, {"port/portedits_max.txt": "port_edits 1\n"})
            (tmp / "conker/src/a.c").write_text(BASE_C + self.SITE)
        _, _, failures = self.run_check(edit, limits="port_edits 1\n", source_base="master")
        self.assertTrue(any("headroom that no raise gave" in f for f in failures))

    def test_pilot_sequence_passes(self):
        # the raise is merged into the base first; then the change adds the site
        def edit(tmp):
            self.merge_into_base(tmp, {"port/portedits_max.txt": "port_edits 1 pending=1\n"})
            (tmp / "conker/src/a.c").write_text(BASE_C + self.SITE)
        _, _, failures = self.run_check(edit, limits="port_edits 1\n", source_base="master")
        self.assertEqual(failures, [])

    def test_base_with_a_pending_raise_passes_a_change_that_adds_no_site(self):
        def edit(tmp):
            self.merge_into_base(tmp, {"port/portedits_max.txt": "port_edits 1 pending=1\n"})
            (tmp / "port/notes.txt").write_text("x\n")
        _, _, failures = self.run_check(edit, limits="port_edits 1 pending=1\n", source_base="master")
        self.assertEqual(failures, [])

    def test_removed_site_fails_until_the_limit_is_lowered(self):
        def edit(tmp):
            self.merge_into_base(tmp, {"port/portedits_max.txt": "port_edits 1\n",
                                       "conker/src/a.c": BASE_C + self.SITE})
            (tmp / "conker/src/a.c").write_text(BASE_C)
        _, _, failures = self.run_check(edit, limits="port_edits 1\n", source_base="master")
        self.assertTrue(any("Write `port_edits 0`" in f for f in failures))
        _, _, failures = self.run_check(edit, limits="port_edits 0\n", source_base="master")
        self.assertEqual(failures, [])

    def test_phase6_counts_only_opening_line_prefixes(self):
        def edit(tmp):
            self.merge_into_base(tmp, {"port/portedits_max.txt": "port_edits 3 pending=3\nphase6_edits 2 pending=2\n"})
            (tmp / "conker/src/a.c").write_text(
                BASE_C + PHASE6_SITE +
                "#ifndef NATIVE_PORT // port: phase 6, cast\n#endif\n"
                "/* port: phase 6, on the preceding line */\n#ifdef NATIVE_PORT\n#endif\n"
                "#ifdef NATIVE_PORT /* port: question 64, before phase 6 */\n#endif\n"
                "#ifdef NATIVE_PORT /* port: phase 60 */\n#endif\n")
        rows, _, failures = self.run_check(edit, "port_edits 3\nphase6_edits 2\n", source_base="master")
        self.assertEqual(failures, [])
        self.assertEqual(rows, [("port_edits", 3, 3), ("phase6_edits", 2, 2)])

    def test_phase6_site_needs_its_own_row(self):
        def edit(tmp):
            self.merge_into_base(tmp, {"port/portedits_max.txt": "port_edits 1 pending=1\n"})
            (tmp / "conker/src/a.c").write_text(BASE_C + PHASE6_SITE)
        _, _, failures = self.run_check(edit, "port_edits 1\n", source_base="master")
        self.assertTrue(any("phase6_edits" in f and "no row" in f for f in failures))

    def test_relabeling_a_site_cannot_spend_the_other_reservation(self):
        fidelity = "#ifdef NATIVE_PORT /* port: host slot */\nint slot;\n#endif\n"
        for old, new, extra, limits in (
                (fidelity, PHASE6_SITE, self.SITE, "port_edits 1\nphase6_edits 1 pending=1\n"),
                (PHASE6_SITE, fidelity, PHASE6_SITE.replace("slot", "other"),
                 "port_edits 1 pending=1\nphase6_edits 1\n")):
            with self.subTest(old=old):
                def edit(tmp):
                    self.merge_into_base(tmp, {"port/portedits_max.txt": limits, "conker/src/a.c": BASE_C + old})
                    (tmp / "conker/src/a.c").write_text(BASE_C + new + extra)
                _, _, failures = self.run_check(edit, "port_edits 1\nphase6_edits 1\n", source_base="master")
                self.assertTrue(any("a.c:5" in f and "port_edits" in f and "phase6_edits" in f
                                    for f in failures), failures)

    def test_new_site_before_an_existing_site_passes(self):
        def edit(tmp):
            self.merge_into_base(tmp, {"port/portedits_max.txt": "port_edits 1\nphase6_edits 1 pending=1\n",
                                       "conker/src/a.c": BASE_C + self.SITE})
            (tmp / "conker/src/a.c").write_text(BASE_C + PHASE6_SITE + self.SITE)
        _, _, failures = self.run_check(edit, "port_edits 1\nphase6_edits 1\n", source_base="master")
        self.assertEqual(failures, [])

    def add_phase6_site(self, old, new):
        def edit(tmp):
            self.merge_into_base(tmp, {"port/portedits_max.txt": "port_edits 1\nphase6_edits 1 pending=1\n",
                                       "conker/src/a.c": old + BASE_C})
            (tmp / "conker/src/a.c").write_text(new + BASE_C)
        return self.run_check(edit, "port_edits 1\nphase6_edits 1\n", source_base="master")[2]

    def test_adjacent_addition_after_a_port_only_site(self):
        # As in hoverupdates.c, Git can pair the old #endif with the second site.
        old = "        /* port: first reason */\n#ifdef NATIVE_PORT\n        int first;\n#endif\n"
        extra = old.replace("first", "second")
        changed = PHASE6_SITE.replace("int slot;", "        int first;")
        with self.subTest("relabel"):
            failures = self.add_phase6_site(old, changed + extra)
            self.assertTrue(any("must keep its row" in f for f in failures), failures)
        with self.subTest("addition"):
            valid = extra.replace("NATIVE_PORT", "NATIVE_PORT /* port: phase 6 */")
            self.assertEqual(self.add_phase6_site(old, old + valid), [])

    def test_original_side_identifies_a_site_across_moves(self):
        old = "#ifndef NATIVE_PORT /* port: original */\nint x;\n#else\nint y;\n#endif\n"
        changed = PHASE6_SITE.replace("#endif", "#else\nint   x;\n#endif")
        failures = self.add_phase6_site(old, self.SITE + changed)
        self.assertTrue(any("must keep its row" in f for f in failures), failures)
        self.assertEqual(self.add_phase6_site(old, self.SITE + changed.replace("x;", "z;")), [])

    def test_identical_original_sides_match_by_count(self):
        old = "#ifndef NATIVE_PORT /* port: original */\nint x;\n#endif\n"
        other = old.replace("original", "phase 6")
        limits = "port_edits 2\nphase6_edits 1\n"
        def edit(tmp):
            self.merge_into_base(tmp, {"port/portedits_max.txt": limits, "conker/src/a.c": old + old + other + BASE_C})
            (tmp / "conker/src/a.c").write_text(other + old + old + BASE_C)
        self.assertEqual(self.run_check(edit, limits, source_base="master")[2], [])

    def test_upstream_rename_cannot_change_a_row(self):
        def edit(tmp):
            self.merge_into_base(tmp, {"port/portedits_max.txt": "port_edits 1\nphase6_edits 1 pending=1\n",
                                       "conker/src/a.c": BASE_C + self.SITE})
            git(tmp, "checkout", "-q", "master")
            git(tmp, "mv", "conker/src/a.c", "conker/src/b.c")
            git(tmp, "commit", "-qm", "rename upstream")
            git(tmp, "checkout", "-q", "work")
            git(tmp, "merge", "-q", "master")
            changed = PHASE6_SITE.replace("int slot;", "int   host;")
            (tmp / "conker/src/b.c").write_text(BASE_C + changed + self.SITE.replace("host", "extra"))
        _, _, failures = self.run_check(edit, "port_edits 1\nphase6_edits 1\n", source_base="master")
        self.assertTrue(any("b.c:5" in f and "must keep its row" in f for f in failures), failures)

    def test_relabel_after_an_insertion_and_a_changed_endif_fails(self):
        def edit(tmp):
            self.merge_into_base(tmp, {"port/portedits_max.txt": "port_edits 1\nphase6_edits 1 pending=1\n",
                                       "conker/src/a.c": BASE_C + self.SITE})
            changed = self.SITE.replace("NATIVE_PORT", "NATIVE_PORT /* port: phase 6 */")
            extra = self.SITE.replace("int host;", "int extra;").replace("#endif", "#endif /* extra */")
            (tmp / "conker/src/a.c").write_text(BASE_C + extra + changed.replace("#endif", "#endif /* host */"))
        _, _, failures = self.run_check(edit, "port_edits 1\nphase6_edits 1\n", source_base="master")
        self.assertTrue(any("a.c:9" in f and "port_edits" in f and "phase6_edits" in f for f in failures), failures)

    def test_removing_phase6_row_requires_zero_base_count_and_limit(self):
        for row, site in (("1", ""), ("1 pending=1", ""), ("1", PHASE6_SITE), ("0", PHASE6_SITE), ("0", "")):
            with self.subTest(row=row, site=site):
                def edit(tmp):
                    self.merge_into_base(tmp, {"port/portedits_max.txt": LIMITS + f"phase6_edits {row}\n",
                                               "conker/src/a.c": BASE_C + site})
                    (tmp / "conker/src/a.c").write_text(BASE_C)
                _, _, failures = self.run_check(edit, LIMITS, source_base="master")
                if row == "0" and not site:
                    self.assertEqual(failures, [])
                else:
                    self.assertTrue(any("phase6_edits: cannot remove" in f for f in failures), failures)

    def test_new_phase6_row_uses_the_base_count_without_pending(self):
        def edit(tmp):
            self.merge_into_base(tmp, {"conker/src/a.c": BASE_C + PHASE6_SITE})
        rows, _, failures = self.run_check(edit, LIMITS + "phase6_edits 1\n", source_base="master")
        self.assertEqual(failures, [])
        self.assertIn(("phase6_edits", 1, 1), rows)

    def test_phase6_raise_needs_pending(self):
        _, _, failures = self.run_check(lambda tmp: None, LIMITS + "phase6_edits 2\n")
        self.assertTrue(any("phase6_edits: a raise must raise the limit and pending" in f for f in failures))
        _, notes, failures = self.run_check(lambda tmp: None, LIMITS + "phase6_edits 2 pending=2\n")
        self.assertEqual(failures, [])
        self.assertTrue(any("phase6_edits" in n and "raise-only" in n for n in notes))

    def test_removing_phase6_site_lowers_only_its_limit(self):
        limits = "port_edits 1\nphase6_edits 2 pending=1\n"
        def edit(tmp):
            self.merge_into_base(tmp, {"port/portedits_max.txt": limits,
                                       "conker/src/a.c": BASE_C + self.SITE + PHASE6_SITE})
            (tmp / "conker/src/a.c").write_text(BASE_C + self.SITE)
        _, _, failures = self.run_check(edit, limits, source_base="master")
        self.assertTrue(any("Write `phase6_edits 1 pending=1`" in f for f in failures))
        _, _, failures = self.run_check(edit, "port_edits 1\nphase6_edits 1 pending=1\n", source_base="master")
        self.assertEqual(failures, [])

    def test_list_shows_each_site_kind(self):
        with tempfile.TemporaryDirectory() as d:
            tmp = Path(d)
            repo_with_base(tmp, {"conker/src/a.c": self.SITE + PHASE6_SITE})
            out = subprocess.run([sys.executable, str(TOOLS / "porteditcheck.py"), "--repo", str(tmp), "--list",
                                  "--source-base", "port"], check=True, capture_output=True, text=True).stdout
            self.assertIn("conker/src/a.c:1-4: port_edits", out)
            self.assertIn("conker/src/a.c:5-7: phase6_edits", out)

    def test_conditional_on_another_macro_fails(self):
        def edit(tmp):
            (tmp / "conker/src/a.c").write_text(BASE_C + "#ifdef PORT_HOST\nint port_host_only;\n#endif\n")
        _, _, failures = self.run_check(edit)
        self.assertTrue(any("outside a port edit" in f for f in failures))

    def test_token_pasting_fails(self):
        def edit(tmp):
            (tmp / "conker/src/a.c").write_text(BASE_C + "#define CAT(a, b) a##b\n#if CAT(NATIVE_, PORT)\nint x;\n"
                                                "#endif\n")
        _, _, failures = self.run_check(edit)
        self.assertTrue(any("outside a port edit" in f for f in failures))

    def test_host_macro_conditional_and_pragma_fail(self):
        for extra in ("#ifdef __i386\nint x;\n#endif\n", "#pragma GCC diagnostic ignored \"-Wall\"\n",
                      "#if __SIZEOF_POINTER__ == 4\n#endif\n"):
            _, _, failures = self.run_check(lambda tmp: (tmp / "conker/src/a.c").write_text(BASE_C + extra))
            self.assertTrue(any("outside a port edit" in f for f in failures), extra)

    def test_changed_declaration_and_removed_line_fail(self):
        _, _, failures = self.run_check(lambda tmp: (tmp / "conker/src/a.c").write_text(BASE_C.replace("int v", "long v")))
        self.assertTrue(failures)
        _, _, failures = self.run_check(lambda tmp: (tmp / "conker/src/a.c").write_text(BASE_C.replace("int v;\n", "")))
        self.assertTrue(failures)

    def test_ultralib_header_is_game_source(self):
        def edit(tmp):
            (tmp / "conker/lib/ultralib/include/PR/os.h").write_text("int os;\n#ifdef NATIVE_PORT\nint x;\n#endif\n")
        _, _, failures = self.run_check(edit, limits="port_edits 1\n")
        self.assertTrue(any("without a `port:` comment" in f for f in failures))

    def test_new_file_and_change_outside_port_fail(self):
        _, _, failures = self.run_check(lambda tmp: (tmp / "conker/src/new.c").write_text("int n;\n"))
        self.assertTrue(any("a new file" in f for f in failures))
        _, _, failures = self.run_check(lambda tmp: (tmp / "tools/t.py").write_text("x = 2\n"))
        self.assertTrue(any("outside port/" in f for f in failures))

    def test_change_under_port_passes(self):
        _, _, failures = self.run_check(lambda tmp: (tmp / "port/new.txt").write_text("x\n"))
        self.assertEqual(failures, [])

    def test_no_source_base_fails(self):
        _, _, failures = self.run_check(lambda tmp: None, source_base="no-such-branch")
        self.assertTrue(any("no base" in f for f in failures))

    def test_committed_change_is_seen_too(self):
        def edit(tmp):
            (tmp / "conker/src/a.c").write_text(BASE_C + "int sneaky;\n")
            git(tmp, "commit", "-qam", "sneak")
        _, _, failures = self.run_check(edit)
        self.assertTrue(any("outside a port edit" in f for f in failures))


class Overlay(unittest.TestCase):
    """The header overlay: every file under port/include is in the manifest, with the right kind, and the
    files that replace a game or SDK header have a limit."""
    MANIFEST = "PR/ultratypes.h\treplaces\tthe SDK's long types\nport/b.h\tadds\tthe port library's header\n"

    def run_check(self, edit, limits="port_edits 0\noverlay_replaces 1\n"):
        with tempfile.TemporaryDirectory() as d:
            tmp = Path(d)
            repo_with_base(tmp, {"conker/src/a.c": BASE_C, "conker/include/ultra64.h": "int u;\n",
                                 "conker/include/PR/ultratypes.h": "typedef long s32;\n",
                                 "port/include/PR/ultratypes.h": "typedef int s32;\n",
                                 "port/include/port/b.h": "int b;\n",
                                 "port/overlay.tsv": self.MANIFEST, "port/portedits_max.txt": limits})
            edit(tmp)
            overlay = (tmp / "port/include", tmp / "port/overlay.tsv", [tmp / "conker/include"])
            return pc.run(tmp, tmp / "port/portedits_max.txt", "port", "port", overlay)

    def add(self, tmp, rel, text, row=None):
        (tmp / "port/include" / rel).parent.mkdir(parents=True, exist_ok=True)
        (tmp / "port/include" / rel).write_text(text)
        if row:
            with open(tmp / "port/overlay.tsv", "a") as f:
                f.write(row + "\n")

    def test_listed_overlay_passes(self):
        rows, _, failures = self.run_check(lambda tmp: None)
        self.assertEqual(failures, [])
        self.assertIn(("overlay_replaces", 1, 1), rows)

    def test_unlisted_shadow_header_fails(self):
        # port/include/ultra64.h with #error replaces the SDK's ultra64.h
        _, _, failures = self.run_check(lambda tmp: self.add(tmp, "ultra64.h", "#error shadow\n"))
        self.assertTrue(any("ultra64.h: not in overlay.tsv" in f and "conker/include/ultra64.h" in f for f in failures))
        self.assertTrue(any("2 is 1 above the base limit 1" in f for f in failures))

    def test_listed_shadow_header_is_over_the_limit(self):
        _, _, failures = self.run_check(lambda tmp: self.add(tmp, "ultra64.h", "#error shadow\n",
                                                             "ultra64.h\treplaces\tfor a test"))
        self.assertTrue(any("2 is 1 above the base limit 1" in f for f in failures))

    def test_shadow_header_listed_as_added_fails(self):
        _, _, failures = self.run_check(lambda tmp: self.add(tmp, "ultra64.h", "#error shadow\n",
                                                             "ultra64.h\tadds\tfor a test"))
        self.assertTrue(any("listed as `adds`, but it replaces" in f for f in failures))

    def test_row_without_file_and_bad_rows_fail(self):
        for row, message in (("gone.h\tadds\tno such file", "has no file"), ("x.h\tswaps\treason", "kind must be"),
                             ("x.h\tadds\t", "has no reason"), ("PR/ultratypes.h\treplaces\ttwice", "named twice"),
                             ("x.h adds reason", "expected HEADER")):
            _, _, failures = self.run_check(lambda tmp: self.add(tmp, "port/b.h", "int b;\n", row))
            self.assertTrue(any(message in f for f in failures), row)

    def test_new_file_that_replaces_nothing_needs_a_row(self):
        _, _, failures = self.run_check(lambda tmp: self.add(tmp, "port/new.h", "int n;\n"))
        self.assertTrue(any("port/new.h: not in overlay.tsv" in f for f in failures))
        _, _, failures = self.run_check(lambda tmp: self.add(tmp, "port/new.h", "int n;\n", "port/new.h\tadds\ta test"))
        self.assertEqual(failures, [])

    def test_overlay_room_that_no_raise_gave_fails(self):
        # the base has 1 replacing file and overlay_replaces 2 with no pending amount
        # (run_check commits the limits on the base too)
        edit = lambda tmp: self.add(tmp, "ultra64.h", "#error shadow\n", "ultra64.h\treplaces\tfor a test")
        _, _, failures = self.run_check(edit, limits="port_edits 0\noverlay_replaces 2\n")
        self.assertTrue(any("overlay_replaces: at the base" in f and "no raise gave" in f for f in failures))

    def test_real_overlay_is_listed(self):
        count, failures = pc.check_overlay(pc.OVERLAY, pc.MANIFEST, pc.game_include_dirs())
        self.assertEqual((count, failures), (2, []))


GAME_C = """\
#include "x.h"
#if VERSION >= 3
static u8 gReady;          /* the lists are set up */
static struct Rec *gLoaded;
#endif
s32 gCount;
void f(a) s32 a; { gReady = a; }
static void g(void) { gLoaded = 0; }
"""
ALLOWED_H = """\
/* the N64 layout of two variables of a.c */
static u8 gReady __attribute__((used, section("port_a0")));
static struct Rec *gLoaded __attribute__((__used__, section("port_a1"), aligned(4)));
s32 gCount __attribute__((aligned));
"""


PLACED = {"port_a0", "port_a1"}
LINKER_SCRIPT = "/* *(port_zz) is a comment */\nSECTIONS { .port_a : { KEEP(*(port_a0)) KEEP(*(port_a1)) } }\n"
LINK_CMAKE = "target_link_options(conker PRIVATE -no-pie -Wl,-T,${CMAKE_CURRENT_SOURCE_DIR}/src/l.ld)\n"


class LayoutHeaders(unittest.TestCase):
    """The rule of question 47: a forced port header only re-declares the variables of its game file
    with attributes that keep or place them (used, section, aligned), and each one counts."""

    def check(self, header):
        return pc.check_layout_header("port/include/port/l.h", header, {"src/a.c": GAME_C}, placed=PLACED)

    def test_allowed_header_passes(self):
        self.assertEqual(self.check(ALLOWED_H), [])

    def test_define_fails(self):
        for text in ("#define gReady gOther\n", "#ifndef L_H\n#define L_H\n" + ALLOWED_H + "#endif\n"):
            self.assertTrue(any("a macro (#define) in a layout header" in f for f in self.check(text)), text)

    def test_function_body_fails(self):
        failures = self.check(ALLOWED_H + "static int hook(void) { return 1; }\n")
        self.assertTrue(any("a function body" in f for f in failures))
        failures = self.check("void f(s32 a) __attribute__((used));\n")
        self.assertTrue(any("a function declaration" in f for f in failures))

    def test_changed_type_fails(self):
        for decl in ("static u32 gReady __attribute__((used));", "static volatile u8 gReady __attribute__((used));",
                     "static u8 gReady[2] __attribute__((used));", "u8 gReady __attribute__((used));",
                     "static u8 gNew __attribute__((used));", "typedef int u8;",
                     "static u8 gReady __attribute__((mode(SI)));", "s32 a;"):
            self.assertTrue(any("is not a file-scope declaration of src/a.c" in f or "`mode`" in f or "typedef" in f
                                for f in self.check(decl + "\n")), decl)

    def test_asm_fails(self):
        for text in ('static u8 gReady __asm__("gOther") __attribute__((used));\n', 'asm(".globl x");\n'):
            self.assertTrue(any("inline asm" in f for f in self.check(text)), text)

    def test_initializer_pragma_and_include_fail(self):
        for text, message in (("static u8 gReady = 1;\n", "an initializer"), ("#pragma pack(1)\n", "a pragma"),
                              ('_Pragma("pack(1)")\n', "a pragma"), ('#include "port/other.h"\n', "#include"),
                              ('#include "../../conker/include/x.h"\n', "#include"),
                              (ALLOWED_H + "static\n", "code after the last `;`"),
                              (ALLOWED_H + "__attribute__((constructor))\n", "code after the last `;`")):
            self.assertTrue(any(message in f for f in self.check(text)), text)

    def run_check(self, header, row="src/a.c\t-include port/l.h\tfor a test\n", limits="port_edits 0\n",
                  cmake=LINK_CMAKE):
        with tempfile.TemporaryDirectory() as d:
            tmp = Path(d)
            repo_with_base(tmp, {"conker/src/a.c": GAME_C, "conker/include/x.h": "int x;\n",
                                 "port/gamebuild.tsv": "# FILE FLAGS REASON\n", "port/portedits_max.txt": limits})
            (tmp / "port/include/port").mkdir(parents=True)
            (tmp / "port/include/port/l.h").write_text(header)
            with open(tmp / "port/gamebuild.tsv", "a") as f:
                f.write(row)
            (tmp / "port/portedits_max.txt").write_text("port_edits 0\nlayout_headers 0\n")
            (tmp / "port/src").mkdir()
            (tmp / "port/src/l.ld").write_text(LINKER_SCRIPT)
            (tmp / "port/CMakeLists.txt").write_text(cmake)
            layout = (tmp / "port/gamebuild.tsv", tmp / "port/include", [tmp / "conker/include"], tmp / "conker",
                      tmp / "port")
            return pc.check_layout_headers(*layout), pc.run(tmp, tmp / "port/portedits_max.txt", "port", "port",
                                                            layout=layout)

    def test_forced_header_counts_against_the_new_row(self):
        (count, failures), (rows, _, all_failures) = self.run_check(ALLOWED_H)
        self.assertEqual((count, failures), (1, []))
        self.assertIn(("layout_headers", 1, 0), rows)
        self.assertTrue(any("layout_headers: 1 is 1 above the base limit 0" in f for f in all_failures))

    def test_star_row_imacros_and_unknown_header_fail(self):
        for row, message in (("*\t-include port/l.h\tall\n", "a `*` row forces"), ("src/a.c\t-imacros port/l.h\tm\n",
                             "-imacros"), ("src/a.c\t-include nowhere.h\tm\n", "neither a port header"),
                             ("src/a.c\t-include ../include/x.h\tm\n", "no `..`"),
                             ("src/a.c\t-include /etc/hostname\tm\n", "no `..`")):
            (_, failures), _ = self.run_check(ALLOWED_H, row)
            self.assertTrue(any(message in f for f in failures), row)

    def test_game_header_is_not_a_layout_header(self):
        (count, failures), _ = self.run_check(ALLOWED_H, "src/a.c\t-include x.h\tcomplete types first\n")
        self.assertEqual((count, failures), (0, []))

    def test_real_layout_headers_pass(self):
        dirs = pc.game_include_dirs()
        self.assertEqual(pc.check_layout_headers(pc.GAMEBUILD, pc.OVERLAY, dirs)[1], [])
        self.assertIn("port_bank4", pc.linker_sections(pc.linked_scripts()))  # banklayout.h's names are placed
        self.assertIn("port_blood8", pc.linker_sections(pc.linked_scripts()))  # and bloodlayout.h's

    def test_script_that_the_build_does_not_link_places_nothing(self):
        for cmake in ("", "# target_link_options(conker PRIVATE src/l.ld)\n",
                      "set_target_properties(conker PROPERTIES LINK_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/src/l.ld)\n"):
            (_, failures), _ = self.run_check(ALLOWED_H, cmake=cmake)
            self.assertTrue(any("is not placed by a linker script" in f for f in failures), cmake)


class LayoutSections(unittest.TestCase):
    """A section name matches port_[a-z0-9_]+ and a port linker script places it."""

    def check(self, attribute):
        header = f"static u8 gReady __attribute__((used, {attribute}));\n"
        return pc.check_layout_header("port/include/port/l.h", header, {"src/a.c": GAME_C}, placed=PLACED)

    def test_compiler_and_linker_sections_fail(self):
        for name in (".text", ".rodata", ".init_array", ".fini_array", ".ctors", "port_A0", "data", "port_"):
            failures = self.check(f'section("{name}")')
            self.assertTrue(any("A section name matches port_[a-z0-9_]+" in f for f in failures), name)
        self.assertTrue(any("matches port_" in f for f in self.check('__section__(".text")')))

    def test_section_name_is_one_literal(self):
        for attribute in ('section("port_" "a0")', 'section("port_a0" ".text")'):
            self.assertTrue(any("not one string literal" in f for f in self.check(attribute)), attribute)

    def test_unplaced_section_fails(self):
        self.assertTrue(any("is not placed by a linker script" in f for f in self.check('section("port_zz")')))
        self.assertEqual(self.check('section("port_a1")'), [])

    def test_linker_sections_skip_comments(self):
        with tempfile.TemporaryDirectory() as d:
            (Path(d) / "l.ld").write_text(LINKER_SCRIPT)
            self.assertEqual(pc.linker_sections([Path(d) / "l.ld"]), PLACED)

    def test_only_port_output_sections_place(self):
        """A pattern in /DISCARD/, .init_array or another section of the linker, or
        outside SECTIONS, places nothing."""
        with tempfile.TemporaryDirectory() as d:
            script = Path(d) / "l.ld"
            for out in ("/DISCARD/", ".init_array", ".fini_array", ".ctors", ".dtors", ".text", ".rodata", ".data",
                        ".text.port_a", ".port_A"):
                for body in (f"{out} : {{ *(port_a0) }}", f"{out} : {{ KEEP(*(port_a0)) }}",
                             f".port_b : {{ *(port_a1) }} {out} (NOLOAD) : {{ *(port_a0) }}"):
                    script.write_text(f"SECTIONS {{ {body} }}\n")
                    self.assertNotIn("port_a0", pc.linker_sections([script]), body)
            script.write_text("*(port_a0)\nSECTIONS { .port_b (NOLOAD) : { KEEP(*(port_a1)) } }\n")
            self.assertEqual(pc.linker_sections([script]), {"port_a1"})

    def test_an_other_pattern_takes_the_name_first(self):
        """ld puts an input section in the first output section whose pattern
        matches it. So a pattern of another output section, in any linked script, before or after, places the
        name nowhere for the check."""
        with tempfile.TemporaryDirectory() as d:
            script, other = Path(d) / "l.ld", Path(d) / "m.ld"
            port = ".port_x : { KEEP(*(port_a0)) KEEP(*(port_a1)) }"
            for out in ("/DISCARD/ : { *(port_a0) }", ".text : { *(port_a0) }", ".data : { *(.data port_a0*) }",
                        ".init_array : { KEEP(*(SORT(port_a0))) }", ".port_y : { *(port_a0) }",
                        "/DISCARD/ : { foo.o(port_a0) }", "/DISCARD/ : { *(EXCLUDE_FILE(*crt0.o) port_a0) }",
                        ".text : { KEEP(*(SORT(EXCLUDE_FILE(*crt0.o) port_a0))) }"):
                for body in (f"{out} {port}", f"{port} {out}"):
                    script.write_text(f"SECTIONS {{ {body} }}\n")
                    self.assertEqual(pc.linker_sections([script]), {"port_a1"}, body)
                script.write_text(f"SECTIONS {{ {port} }}\n")
                other.write_text(f"SECTIONS {{ {out} }}\nINSERT AFTER .data;\n")
                self.assertEqual(pc.linker_sections([other, script]), {"port_a1"}, out)
                self.assertEqual(pc.linker_sections([script]), PLACED)

    def test_port_section_gives_memory_and_holds_only_patterns(self):
        """A type other than NOLOAD gives no memory (INFO, COPY, DSECT, OVERLAY),
        and an assignment in the section can give it another meaning."""
        with tempfile.TemporaryDirectory() as d:
            script = Path(d) / "l.ld"
            for head, body in ((".port_x (INFO) :", "*(port_a0)"), (".port_x (COPY) :", "*(port_a0)"),
                               (".port_x (DSECT) :", "*(port_a0)"), (".port_x (OVERLAY) :", "*(port_a0)"),
                               (".port_x 0x1000 :", "*(port_a0)"), (".port_x : AT(0)", "*(port_a0)"),
                               (".port_x :", "*(port_a0) PROVIDE(__init_array_end = .);"),
                               (".port_x :", ". = ALIGN(4); *(port_a0)"), (".port_x :", "BYTE(1) *(port_a0)")):
                script.write_text(f"SECTIONS {{ {head} {{ {body} }} }}\n")
                self.assertEqual(pc.linker_sections([script]), set(), head + body)
            for head in (".port_x :", ".port_x (NOLOAD) :", ".port_x(NOLOAD):"):
                script.write_text(f"SECTIONS {{ {head} {{ KEEP(*(port_a0)) *(port_a1) }} }}\n")
                self.assertEqual(pc.linker_sections([script]), PLACED, head)

    def test_linked_scripts_are_the_link_options(self):
        """Only the scripts that a target_link_options call passes, bare or with -T, count."""
        with tempfile.TemporaryDirectory() as d:
            for name in "abcde":
                (Path(d) / "src").mkdir(exist_ok=True)
                (Path(d) / f"src/{name}.ld").write_text(LINKER_SCRIPT)
            (Path(d) / "CMakeLists.txt").write_text(
                "# target_link_options(x PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src/a.ld)\n"
                "set_target_properties(x PROPERTIES LINK_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/src/b.ld)\n"
                "target_link_options(x PRIVATE -Wl,-Trodata-segment=0x80800000 ${CMAKE_CURRENT_SOURCE_DIR}/src/c.ld\n"
                "                    -Wl,-T,${CMAKE_CURRENT_SOURCE_DIR}/src/d.ld)  # src/e.ld\n")
            self.assertEqual([p.name for p in pc.linked_scripts(d)], ["c.ld", "d.ld"])


GAME_VERSIONS_C = """\
#include "version.h"
#if VERSION == VERSION_DEBUG
static u8 gDebugOnly;
static s32 gReady;
#else
static u8 gReady;
#endif
#ifdef FROM_HEADER
static u8 gMaybe;
#endif
#ifndef FROM_HEADER
static u8 gMaybeNot;
#elif VERSION >= VERSION_US
static u8 gElif;
#endif
#define LOCAL 1
#if LOCAL && !defined(GONE)
#else
static u8 gLocalElse;
#endif
#undef GONE
#if LOCAL && !defined(GONE)
static u8 gLocal;
#endif
#ifdef FROM_HEADER
#undef LOCAL
#endif
#ifdef LOCAL
static u8 gStale;
#endif
#if VERSION == VERSION_US || VERSION == VERSION_EU
static u8 gRelease;
#endif
"""


GAME_INIT_C = """\
#include "x.h"
const BloodProfile gProfiles[2] = {
    { { 0.0f, 30.0f, 8.0f }, 0x3A, 0, 0 },
    { { 0.0f, 20.0f, 30.0f }, 0x30, 0, 0 },
};
const BloodProfile gMoreProfiles[1] = { { { 0.0f, 30.0f, 8.0f }, 0x44, 1, 0 } };
static s32 gPair = 1, gOther = 2;
static s32 gA, gB = 2;
static s32 gC, gD[2] = { 1, 2 };
static s32 gCounter = 3;
"""


class LayoutInitializers(unittest.TestCase):
    """A layout header may repeat a file's definition of one variable without its initializer. The rest of the
    declaration is still token for token (the blood profile tables of blood.c). Nothing else of the rule changes."""

    def check(self, header, game=GAME_INIT_C):
        return pc.check_layout_header("port/include/port/l.h", header, {"src/a.c": game}, placed=PLACED)

    def test_definition_without_initializer_passes(self):
        header = ('const BloodProfile gProfiles[2] __attribute__((used, section("port_a0")));\n'
                  'const BloodProfile gMoreProfiles[1] __attribute__((used, section("port_a1")));\n'
                  'static s32 gCounter __attribute__((used, section("port_a0"), aligned(4)));\n')
        self.assertEqual(self.check(header), [])

    def test_changed_type_name_size_or_qualifier_fails(self):
        for decl in ("const s32 gProfiles[2]", "const BloodProfile gProfilez[2]", "const BloodProfile gProfiles[3]",
                     "const BloodProfile gProfiles[]", "BloodProfile gProfiles[2]", "volatile const BloodProfile "
                     "gProfiles[2]", "static const BloodProfile gProfiles[2]", "const BloodProfile *gProfiles",
                     "extern const BloodProfile gProfiles[2]", "s32 gCounter", "static s32 gCounter[1]"):
            failures = self.check(decl + ' __attribute__((used, section("port_a0")));\n')
            self.assertTrue(any("is not a file-scope declaration of src/a.c" in f for f in failures), decl)

    def test_initializer_in_the_header_still_fails(self):
        for text, message in (("static s32 gCounter = 3;\n", "an initializer"),
                              ("static s32 gCounter __attribute__((used)) = 3;\n", "an initializer"),
                              ("const BloodProfile gMoreProfiles[1] = { { { 0.0f, 30.0f, 8.0f }, 0x44, 1, 0 } };\n",
                               "initializer body")):
            self.assertTrue(any(message in f for f in self.check(text)), text)

    def test_a_definition_of_two_variables_is_not_shortened(self):
        """`a = 1, b = 2`, `a, b = 2` and `a, b[2] = { ... }`: a comma before or after the `=` keeps the whole
        definition."""
        for decl in ("static s32 gPair", "static s32 gOther", "static s32 gPair, gOther", "static s32 gA, gB",
                     "static s32 gA", "static s32 gB", "static s32 gC, gD[2]", "static s32 gD[2]"):
            failures = self.check(decl + " __attribute__((used));\n")
            self.assertTrue(any("is not a file-scope declaration of src/a.c" in f for f in failures), decl)

    def test_without_initializer(self):
        self.assertEqual(pc.without_initializer(("s32", "a", "=", "1")), ("s32", "a"))
        self.assertEqual(pc.without_initializer(("s32", "a", "[", "2", "]", "=", "{", "1", ",", "2", "}")),
                         ("s32", "a", "[", "2", "]"))
        self.assertIsNone(pc.without_initializer(("s32", "a", "=", "1", ",", "b", "=", "2")))
        self.assertIsNone(pc.without_initializer(("s32", "a")))
        self.assertIsNone(pc.without_initializer(("static", "s32", "gA", ",", "gB", "=", "2")))
        self.assertIsNone(pc.without_initializer(("s32", "c", ",", "d", "[", "2", "]", "=", "{", "1", ",", "2", "}")))
        self.assertEqual(pc.without_initializer(("void", "(", "*", "fp", ")", "(", "s32", ",", "s32", ")", "=", "0")),
                         ("void", "(", "*", "fp", ")", "(", "s32", ",", "s32", ")"))
        self.assertIsNone(pc.without_initializer(("enum", "E", "{", "A", "=", "1", "}")))

    def test_blood_profile_tables(self):
        blood = (Path(TOOLS).parent.parent / "conker/src/game/Effects/Blood/blood.c").read_text()
        names = ("gBloodProfiles[2]", "gTedizBloodProfiles[2]", "gUgaBugaBloodProfiles[1]",
                 "gVillagerHatBloodProfiles[1]", "gVillagerBonnetBloodProfiles[2]", "gZombieDressBloodProfiles[1]",
                 "gZombieSuitBloodProfiles[6]", "gBroadTedizBloodProfiles[3]", "D_800A40F8[2]")
        header = "".join(f'const BloodProfile {n} __attribute__((used, section("port_a0")));\n' for n in names)
        self.assertEqual(pc.check_layout_header("port/include/port/l.h", header, {"src/blood.c": blood},
                                                placed=PLACED), [])
        bad = header.replace("gZombieSuitBloodProfiles[6]", "gZombieSuitBloodProfiles[7]")
        self.assertTrue(pc.check_layout_header("port/include/port/l.h", bad, {"src/blood.c": blood}, placed=PLACED))


class LayoutConditionals(unittest.TestCase):
    """A declaration counts only in a branch that the port's build of the game file compiles (VERSION_US,
    NATIVE_PORT). A branch whose condition the check cannot know counts in no build."""

    def check(self, decl):
        return pc.check_layout_header("port/include/port/l.h", decl + " __attribute__((used));\n",
                                      {"src/a.c": GAME_VERSIONS_C}, placed=PLACED)

    def test_compiled_branch_passes(self):
        for decl in ("static u8 gReady", "static u8 gLocal", "static u8 gRelease"):
            self.assertEqual(self.check(decl), [], decl)

    def test_other_build_or_unknown_branch_fails(self):
        for decl in ("static u8 gDebugOnly", "static s32 gReady", "static u8 gMaybe", "static u8 gMaybeNot",
                     "static u8 gElif", "static u8 gLocalElse", "static u8 gStale"):
            self.assertTrue(any("is not a file-scope declaration of src/a.c" in f for f in self.check(decl)), decl)

    def test_condition_value(self):
        for expr, value in (("VERSION == VERSION_DEBUG", False), ("VERSION >= VERSION_US", True),
                            ("defined(NATIVE_PORT) && !0", True), ("!defined NATIVE_PORT", False),
                            ("defined(FROM_HEADER)", None), ("UNKNOWN == 0", None), ("1 < 2 < 3", None),
                            ("!(VERSION == 2)", None), ("4 & 4 == 4", None), ("1 == 1 == 1", None),
                            ("(VERSION == 3) == 1", True)):
            self.assertEqual(pc.condition_value(expr, pc.PORT_MACROS), value, expr)


class GamebuildOptions(unittest.TestCase):
    """Each option of a gamebuild.tsv row is in the allowed list."""

    def check(self, rows):
        with tempfile.TemporaryDirectory() as d:
            path = Path(d) / "gamebuild.tsv"
            path.write_text("# FILE FLAGS REASON\n" + rows)
            return pc.check_gamebuild(path)

    def test_other_options_fail(self):
        for row in ("src/a.c\t-Dva_start(v,l)=0\tr", "src/a.c\t-UNDEBUG\tr", "src/a.c\t-D NDEBUG\tr",
                    "src/a.c\t-Wp,-include,port/l.h\tr", "src/a.c\t-Xpreprocessor -include\tr",
                    "src/a.c\t--include=port/l.h\tr", "src/a.c\t-includeport/l.h\tr", "src/a.c\t-imacros port/l.h\tr",
                    "src/a.c\t-include conker/music.h\tr", "*\t-DGLOBAL_ASM(...)= -DX\tr", "*\t-include port/l.h\tr",
                    "src/a.c\t-include\tr", "src/a.c\t-DGLOBAL_ASM(...)=\tr"):
            report, failures = self.check(row + "\n")
            self.assertTrue(any("is not in the allowed list" in f for f in failures), row)

    def test_allowed_rows_are_reported(self):
        report, failures = self.check("src/a.c\t-include port/l.h\tlayout\n"
                                      "src/init/Audio/Tune/tune.c\t-include conker/music.h\ttypes\n")
        self.assertEqual(failures, [])
        self.assertTrue(any("`-include port/l.h`: allowed, a layout header" in r for r in report))
        self.assertTrue(any("`-include conker/music.h`: allowed, a dialect setting" in r for r in report))

    def test_real_gamebuild_passes(self):
        report, failures = pc.check_gamebuild(pc.GAMEBUILD)
        self.assertEqual(failures, [])
        self.assertTrue(any("port/banklayout.h`: allowed, a layout header" in r for r in report))

    def test_run_fails_on_an_option(self):
        _, (_, _, failures) = LayoutHeaders.run_check(None, ALLOWED_H, "src/a.c\t-UFOO -include port/l.h\tr\n")
        self.assertTrue(any("`-UFOO` is not in the allowed list" in f for f in failures))


if __name__ == "__main__":
    unittest.main()
