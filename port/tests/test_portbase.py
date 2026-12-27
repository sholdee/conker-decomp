"""The base commit of the checks (port/tools/portbase.py), in small copies of the published repository: one commit of
the decompilation, one commit that adds the port, and clones whose only remote is `origin`."""
import contextlib
import io
import os
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

from checkutil import TOOLS, git
import census  # noqa: F401  (before oracle.py puts tools/dyntrace, with another census.py, first)
import portbase
import porteditcheck as pc
import ratchet

PORT = TOOLS.parent
sys.path[:0] = [str(PORT / "package"), str(PORT / "oracle"), str(TOOLS / "equiv")]
import allowcheck  # noqa: E402
import check_attract  # noqa: E402
import deep  # noqa: E402

GAME = "#include \"b.h\"\n#if VERSION\nint v;\n#endif\nint f(void) {\n    return 1;\n}\n"
HEADER = "/* the opcode byte */\n#define OPCODE(cmd) (cmd).b[0]\nint g(void);\n"
SITE = "/* port: the host has no PI */\n#ifdef NATIVE_PORT\n    return 2;\n#else\n    return 1;\n#endif\n"
PORTED = GAME.replace("    return 1;\n", SITE)
PORTED_HEADER = HEADER.replace("#define OPCODE(cmd) (cmd).b[0]\n", "#ifndef NATIVE_PORT /* port: the word order */\n"
                               "#define OPCODE(cmd) (cmd).b[0]\n#else\n#define OPCODE(cmd) ((cmd).w >> 24)\n#endif\n")
LIMITS = "port/portedits_max.txt"
TRAILER = "\n\nAllow-List-Approval: the first list of the port"


class Published(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.tmp = Path(folder.name)
        self.up = self.tmp / "up"
        self.up.mkdir()
        git(self.up, "init", "-q", "-b", "master")
        self.commit(self.up, "decompilation", {"conker/src/a.c": GAME, "conker/include/b.h": HEADER, "README.md": "x\n",
                                               "tools/t.py": "x = 1\n"})
        self.commit(self.up, "port" + TRAILER, {
            "conker/src/a.c": PORTED, "conker/include/b.h": PORTED_HEADER, LIMITS: "port_edits 2\n",
            "README.md": "x\nport\n", "port/a.txt": "a\n", allowcheck.LIST: "a\ttest\n"})
        self.clone = self.fresh("clone")
        env = {name: value for name, value in os.environ.items() if name != portbase.VARIABLE}
        environment = patch.dict(os.environ, env, clear=True)
        environment.start()
        self.addCleanup(environment.stop)

    def commit(self, repo, message, files):
        for rel, text in files.items():
            (repo / rel).parent.mkdir(parents=True, exist_ok=True)
            (repo / rel).write_text(text)
        git(repo, "add", "-A")
        git(repo, "commit", "-q", "-m", message)

    def fresh(self, name, *args):
        git(self.tmp, "clone", "-q", *args, self.up.as_uri(), str(self.tmp / name))
        return self.tmp / name

    def hash(self, repo, ref):
        return portbase.git(repo, "rev-parse", ref).stdout.strip()

    def edits(self, repo, **options):
        return pc.run(repo, repo / LIMITS, options.get("base_ref"), options.get("source_base"))


class Find(Published):
    def test_the_order_of_the_names(self):
        self.assertEqual(portbase.branch(self.clone), "origin/master")
        with patch.dict(os.environ, PORT_BASE_REF="other"):
            self.assertEqual(portbase.branch(self.clone), "other")
            self.assertEqual(portbase.branch(self.clone, "option"), "option")
        with patch.dict(os.environ, PORT_BASE_REF=""):
            self.assertEqual(portbase.branch(self.clone), "origin/master")
        git(self.clone, "remote", "add", "private", "nowhere")
        self.assertEqual(portbase.branch(self.clone), "private/port")
        with patch.dict(os.environ, PORT_BASE_REF="private/topic"):
            self.assertEqual(portbase.branch(self.clone), "private/topic")

    def test_a_fresh_clone_compares_with_the_commit_before(self):
        base = portbase.find(self.clone)
        self.assertEqual((base.commit, base.name), (self.hash(self.up, "HEAD^"), "the commit before origin/master"))
        self.assertIn("port/a.txt", portbase.changed_files(base))
        # Also if the variable or the option names the same commit.
        self.assertEqual(portbase.find(self.clone, "origin/master").commit, base.commit)
        with patch.dict(os.environ, PORT_BASE_REF="HEAD"):
            self.assertEqual(portbase.find(self.clone).commit, base.commit)

    def test_a_change_compares_with_the_published_commit(self):
        for name, change in (("commit", lambda repo: self.commit(repo, "x", {"port/a.txt": "b\n"})),
                             ("work", lambda repo: (repo / "port/a.txt").write_text("b\n"))):
            with self.subTest(name):
                repo = self.fresh(name)
                change(repo)
                base = portbase.find(repo)
                self.assertEqual((base.commit, base.name), (self.hash(self.up, "HEAD"), "origin/master"))
                self.assertEqual(portbase.changed_files(base), ["port/a.txt"])

    def test_a_new_file_does_not_choose_the_base(self):
        (self.clone / "local.txt").write_text("x\n")
        base = portbase.find(self.clone)
        self.assertEqual(base.commit, self.hash(self.up, "HEAD^"))
        self.assertIn("local.txt", portbase.changed_files(base))
        shallow = self.fresh("shallow", "--depth", "1")
        (shallow / "local.txt").write_text("x\n")
        with self.assertRaisesRegex(portbase.BaseError, "git fetch --unshallow"):
            portbase.find(shallow)

    def test_an_empty_commit_is_not_the_last_change(self):
        for repo in self.up, self.clone:
            git(repo, "commit", "-q", "--allow-empty", "-m", "empty")
        for repo in self.fresh("empty"), self.clone:
            base = portbase.find(repo)
            self.assertEqual(base.commit, self.hash(repo, "HEAD~2"))
            self.assertIn("port/a.txt", portbase.changed_files(base))
        only = self.tmp / "only"
        only.mkdir()
        git(only, "init", "-q", "-b", "master")
        self.commit(only, "first", {"a": "a\n"})
        git(only, "commit", "-q", "--allow-empty", "-m", "empty")
        with self.assertRaisesRegex(portbase.BaseError, "no commit before it to compare with"):
            portbase.find(only, "master")

    def test_a_local_branch_or_tag_does_not_take_the_place_of_a_remote_branch(self):
        self.commit(self.clone, "x", {"port/a.txt": "b\n"})
        for kind in "heads", "tags":
            for name in "origin/master", "private/port", "private/topic":
                git(self.clone, "update-ref", f"refs/{kind}/{name}", "HEAD")
        self.assertEqual(portbase.find(self.clone).commit, self.hash(self.up, "HEAD"))
        git(self.clone, "remote", "add", "private", self.up.as_uri())
        for name in None, "private/port", "private/topic":
            with self.subTest(name), self.assertRaisesRegex(portbase.BaseError, "is not a commit of this repository"):
                portbase.find(self.clone, name)
            git(self.clone, "update-ref", f"refs/remotes/{name or 'private/other'}", self.hash(self.up, "HEAD"))
        for name in None, "private/port", "private/topic":
            self.assertEqual(portbase.find(self.clone, name).commit, self.hash(self.up, "HEAD"))

    def test_a_branch_without_the_port_is_refused(self):
        git(self.clone, "update-ref", "refs/remotes/origin/master", "HEAD^")  # the decompilation without the port
        with self.assertRaisesRegex(portbase.BaseError, "has port/, but its merge base with origin/master .* has none"):
            portbase.find(self.clone)
        self.assertRegex(" ".join(self.edits(self.clone)[2]), "^no base: this repository has port/")
        self.assertEqual(portbase.find(self.clone, "origin/master").commit, self.hash(self.up, "HEAD^"))

    def test_paths_with_other_letters(self):
        names = ["port/é.txt", "port/a b\t\"c\".txt"]
        self.commit(self.clone, "x", {names[0]: "1\n"})
        (self.clone / names[1]).write_text("2\n")
        base = portbase.find(self.clone)
        self.assertEqual(portbase.changed_files(base), sorted(names))
        self.assertEqual(ratchet.changed_paths(self.clone, base.commit), sorted(names))

    def test_a_reason_has_three_words(self):
        for text, good in (("a ! !", False), ("a b c", False), ("yes yes yes", False), ("same size", False), ("1 2 3 go", False),
                           ("yes yes. yes!", False), ("a new name", False), ("one more table", True), ("f_new is the name", True)):
            self.assertEqual(portbase.is_reason(text), good, text)

    def test_a_change_that_is_taken_back_is_no_change(self):
        self.commit(self.clone, "x", {"port/a.txt": "b\n"})
        self.commit(self.clone, "y", {"port/a.txt": "a\n"})
        self.assertEqual(portbase.find(self.clone).commit, self.hash(self.up, "HEAD^"))

    def test_a_published_merge_compares_with_its_first_parent(self):
        git(self.up, "switch", "-q", "-c", "side")
        self.commit(self.up, "one", {"port/one.txt": "1\n"})
        self.commit(self.up, "two", {"port/two.txt": "2\n"})
        git(self.up, "switch", "-q", "master")
        git(self.up, "merge", "-q", "--no-ff", "-m", "merge", "side")
        base = portbase.find(self.fresh("merged"))
        self.assertEqual(portbase.changed_files(base), ["port/one.txt", "port/two.txt"])

    def test_a_clone_with_a_remote_named_private(self):
        git(self.clone, "remote", "add", "private", self.up.as_uri())
        with self.assertRaisesRegex(portbase.BaseError, r"private/port is not a commit .*\(git fetch private\)"):
            portbase.find(self.clone)  # it does not go on with origin/master
        git(self.clone, "update-ref", "refs/remotes/private/port", "HEAD")
        base = portbase.find(self.clone)
        self.assertEqual((base.commit, base.name), (self.hash(self.up, "HEAD"), "private/port"))

    def test_a_base_that_git_cannot_give_is_an_error(self):
        with patch.dict(os.environ, PORT_BASE_REF="no-such-branch"), \
                self.assertRaisesRegex(portbase.BaseError, "no-such-branch is not a commit"):
            portbase.find(self.clone)  # it does not go on with origin/master
        git(self.clone, "update-ref", "-d", "refs/remotes/origin/master")
        with self.assertRaisesRegex(portbase.BaseError, r"\(git fetch origin\).* PORT_BASE_REF=REF"):
            portbase.find(self.clone)
        with self.assertRaisesRegex(portbase.BaseError, "git fetch --unshallow"):
            portbase.find(self.fresh("shallow", "--depth", "1"))
        first = self.tmp / "first"
        first.mkdir()
        git(first, "init", "-q", "-b", "master")
        self.commit(first, "first", {"a": "a\n"})
        with self.assertRaisesRegex(portbase.BaseError, "no commit before it to compare with.$"):
            portbase.find(first, "master")
        git(first, "fetch", "-q", self.up.as_uri(), "master:other")
        with self.assertRaisesRegex(portbase.BaseError, "no merge base"):
            portbase.find(first, "other")
        with self.assertRaisesRegex(portbase.BaseError, "cannot read the repository"):
            portbase.find(self.tmp)


class Checks(Published):
    """Each check on a fresh clone, on a change, and without a base."""

    def run_main(self, main):
        out = io.StringIO()
        with contextlib.redirect_stdout(out):
            try:
                status = main()
            except SystemExit as e:
                status = e.code
        return status, out.getvalue()

    def deep(self, repo):
        with patch.object(deep, "REPO", repo), patch.object(deep, "spec_sources", return_value={
                "one": {"port/a.txt"}, "two": {"port/other.txt"}}):
            return self.run_main(lambda: deep.main([]))

    def attract(self, repo):
        """The quick tier, up to the check of its first input: there is no ROM `c` in a run that does not skip."""
        with patch.object(check_attract, "ROOT", repo), patch.object(sys, "argv", ["x", "--quick", "a", "b", "c"]):
            return self.run_main(check_attract.main)

    def test_deep_and_attract_do_not_take_a_fresh_clone_for_no_change(self):
        self.assertRegex(self.deep(self.clone)[1], r"deep run: every spec \(conker/include/b.h changed\)\n$")
        with self.assertRaises(FileNotFoundError):
            self.attract(self.clone)
        self.commit(self.clone, "a text", {"port/x.md": "x\n"})
        self.assertRegex(self.deep(self.clone)[1], r"deep run: none \(.*since the merge base with origin/master\)")
        status, text = self.attract(self.clone)
        self.assertEqual(status, 0)
        self.assertIn("skipped. No change since the merge base with origin/master", text)

    def test_every_check_fails_without_a_base(self):
        shallow = self.fresh("shallow", "--depth", "1")
        self.assertRegex(str(self.deep(shallow)[0]), "deep.py: no base: .*--unshallow")
        with self.assertRaisesRegex(portbase.BaseError, "--unshallow"):
            self.attract(shallow)
        with self.assertRaisesRegex(SystemExit, "allowcheck: .*--unshallow"):
            allowcheck.problems(repo=shallow)
        with self.assertRaisesRegex(ratchet.BaseError, "--unshallow"):
            ratchet.base_limits(shallow / LIMITS)
        rows, _, failures = self.edits(shallow)
        self.assertEqual(rows, [])
        self.assertRegex(" ".join(failures), "^no base: .*--unshallow")

    def test_the_scripts_end_with_an_error(self):
        """The whole programs, with a base that does not exist."""
        env = dict(os.environ, PORT_BASE_REF="refs/heads/no-such-branch", PYTHONDONTWRITEBYTECODE="1")
        for script in ("tools/porteditcheck.py", "tools/equiv/deep.py", "package/allowcheck.py"):
            with self.subTest(script):
                run = subprocess.run([sys.executable, str(PORT / script)], capture_output=True, text=True, env=env)
                self.assertEqual(run.returncode, 1)
                self.assertIn("refs/heads/no-such-branch is not a commit", run.stderr)

    def test_allowcheck_reads_the_published_commit(self):
        self.assertEqual(allowcheck.problems(repo=self.clone), [])
        self.commit(self.up, "a row", {allowcheck.LIST: "a\ttest\nb\ttest\n"})
        self.assertRegex(" ".join(allowcheck.problems(repo=self.fresh("next"))), "a row: changes .* has no trailer")

    def test_allowcheck_reads_commits_and_not_the_working_tree(self):
        self.commit(self.up, "a row", {allowcheck.LIST: "a\ttest\nb\ttest\n"})
        repo = self.fresh("next")
        (repo / "README.md").write_text("mine\n")
        self.assertRegex(" ".join(allowcheck.problems(repo=repo)), "a row: changes .* has no trailer")
        git(self.up, "commit", "-q", "--allow-empty", "-m", "empty")
        self.assertRegex(" ".join(allowcheck.problems(repo=self.fresh("empty"))), "a row: changes .* has no trailer")

    def test_allowcheck_fails_in_a_part_of_the_history(self):
        git(self.up, "switch", "-q", "-c", "side")
        self.commit(self.up, "a row", {allowcheck.LIST: "a\ttest\nb\ttest\n"})
        self.commit(self.up, "a text" + TRAILER, {"port/x.md": "x\n"})
        git(self.up, "switch", "-q", "master")
        git(self.up, "merge", "-q", "--no-ff", "-m", "merge", "side")
        with self.assertRaisesRegex(SystemExit, "reads every commit of the change.*--unshallow"):
            allowcheck.problems(repo=self.fresh("two", "--depth", "2"))
        self.assertRegex(" ".join(allowcheck.problems(repo=self.fresh("all"))), "a row: changes .* has no trailer")

    def test_with_a_remote_named_private_only_the_older_trailer_counts(self):
        for message, public, private in (("Allow-List-Approval: the table grew by one", True, False),
                                         ("Allow-List-Approval: a ! !", False, False), ("Owner-Ruling: 12", True, True),
                                         ("Allow-List-Approval: the table grew by one\nOwner-Ruling: 12", True, True),
                                         ("Allow-List-Approval: See number\nOwner-Ruling: 12", False, True)):
            repo = self.fresh("r" + str(len(message)))
            self.commit(repo, "a row\n\n" + message, {allowcheck.LIST: "a\ttest\nb\ttest\n"})
            self.assertEqual(allowcheck.problems(repo=repo) == [], public, message)
            git(repo, "remote", "add", "private", self.up.as_uri())
            git(repo, "update-ref", "refs/remotes/private/port", "HEAD^")
            found = allowcheck.problems(repo=repo)
            self.assertEqual(found == [], private, message)
            if not private:
                self.assertIn("has no trailer line 'Owner-Ruling: N'", found[0])

    def test_the_limits_of_a_fresh_clone(self):
        limits, note = ratchet.base_limits(self.clone / LIMITS)
        self.assertIsNone(limits)
        self.assertIn("is new (not in the commit before origin/master", note)


class PortEdits(Published):
    """porteditcheck.py in the published repository, where no commit has the present game source without port edits."""

    def change(self, files, message="change"):
        self.commit(self.clone, message, files)
        return self.edits(self.clone)

    def test_the_port_commit_and_the_absolute_check_pass(self):
        for options in {}, {"source_base": "HEAD^"}:
            rows, notes, failures = self.edits(self.clone, **options)
            self.assertEqual((rows, failures), ([("port_edits", 2, 2)], []))
        self.assertIn("game source: no change of the decompilation", self.edits(self.clone)[1])

    def test_a_source_base_with_port_edits_fails(self):
        """The trap: the published commit as its own source base has no difference, so every rule would pass."""
        self.commit(self.clone, "text", {"port/a.txt": "b\n"})
        for ref in "origin/master", "HEAD":
            _, _, failures = self.edits(self.clone, source_base=ref)
            self.assertRegex(" ".join(failures), "has port edits, so it cannot be a source base", ref)

    def test_a_published_commit_with_a_change_outside_a_site_fails(self):
        self.commit(self.up, "bad", {"conker/src/a.c": PORTED.replace("int v;", "long v;"), "port/a.txt": "b\n"})
        _, _, failures = self.edits(self.fresh("next"))
        self.assertEqual(len(failures), 1)
        self.assertRegex(failures[0], r"^conker/src/a.c: changed outside a port edit in 1 place \(the first: `long v;`\)")

    def test_a_new_site_and_a_removed_site(self):
        more = PORTED + "int h(void);\n"
        self.assertRegex(" ".join(self.change({"conker/src/a.c": more, "port/a.txt": "b\n"})[2]), "`int h")
        site = "/* port: a second one */\n#ifdef NATIVE_PORT\nint h(void);\n#endif\n"
        _, _, failures = self.change({"conker/src/a.c": PORTED + site, LIMITS: "port_edits 3\n"})
        self.assertEqual([f for f in failures if not f.startswith("port_edits:")], [])
        self.assertTrue(failures)  # the limit goes up first, in a change of its own
        self.assertEqual(self.change({"conker/src/a.c": GAME, LIMITS: "port_edits 1\n"})[2], [])

    def test_the_original_side_of_a_site_cannot_change(self):
        text = PORTED.replace("#else\n    return 1;", "#else\n    return 3;")
        self.assertRegex(" ".join(self.change({"conker/src/a.c": text})[2]), "a.c: changed outside a port edit in 1 place")

    def test_a_change_of_the_decompilation_alone_passes_with_a_note(self):
        _, notes, failures = self.change({"conker/src/a.c": PORTED.replace("int v;", "long v;"),
                                          "conker/src/new.c": "int n;\n", "tools/t.py": "x = 2\n"})
        self.assertEqual(failures, [])
        self.assertIn("NOTE: this change changes the decompilation, the port does not change. The matching build must "
                      "prove it.", notes)
        self.assertIn("  conker/src/new.c: a new file of the game source", notes)

    def test_after_a_change_of_the_decompilation_the_next_change_passes(self):
        """A recorded source commit would fail here: it does not have the new line."""
        self.commit(self.up, "decompilation", {"conker/src/a.c": PORTED.replace("int v;", "long v;")})
        repo = self.fresh("later")
        self.assertEqual(self.edits(repo)[2], [])
        self.commit(repo, "port", {"port/a.txt": "b\n"})
        self.assertEqual(self.edits(repo)[2], [])

    def test_a_blank_line_is_no_change_of_the_decompilation(self):
        text = PORTED.replace("int v;", "\nint v;  ") + "\n"
        _, notes, failures = self.change({"conker/src/a.c": text, "port/a.txt": "b\n"})
        self.assertEqual(failures, [])
        self.assertIn("game source: no change of the decompilation", notes)

    def test_a_port_edit_at_another_place_is_a_change_of_the_port(self):
        """A moved port edit runs at another time, so a change of the decompilation in the same pull request needs a reason."""
        hook = "#ifdef NATIVE_PORT /* port: the host waits here */\n    hook();\n#endif\n"
        text = ("void f(void) {\n    int i; // old\n\n    i = 0;\n" + hook + "    while (i < 4) {\n        i++;\n        g(i);\n    }\n}\n")
        self.commit(self.up, "a hook\n\nDecompilation-Change: a file for the test",
                    {"conker/src/loop.c": text, LIMITS: "port_edits 3\n"})
        self.clone = self.fresh("loop")
        moved = text.replace(hook, "").replace("        i++;\n", "        i++;\n" + hook)
        self.assertEqual(self.change({"conker/src/loop.c": text.replace("// old", "// new")})[2], [])
        self.assertEqual(self.change({"conker/src/loop.c": text.replace("// old", "// new\n    int k;")})[2], [])
        git(self.clone, "reset", "-q", "--hard", "origin/master")
        self.assertEqual(self.change({"conker/src/loop.c": moved})[2], [])  # a change of the port alone
        failures = " ".join(self.change({"conker/src/loop.c": moved.replace("// old", "// new")})[2])
        self.assertRegex(failures, r"loop.c: changed outside a port edit in 1 place .*also touches the port "
                                   r"\(conker/src/loop.c: a port edit moved, or the text next to it changed\)")
        reason = "x\n\nDecompilation-Change: the build needs this"
        self.assertEqual(self.change({"conker/src/loop.c": moved.replace("// old", "// newer")}, reason)[2], [])
        git(self.clone, "reset", "-q", "--hard", "origin/master")
        self.assertRegex(" ".join(self.change({"conker/src/loop.c": text.replace("while (i < 4)", "while (i < 5)")})[2]), "moved, or")

    def test_a_file_that_git_ignores(self):
        """A build can leave an object file in the folders of the game source. A header there can hide a tracked one."""
        source = self.fresh("source")
        git(source, "reset", "-q", "--hard", "HEAD^")
        self.commit(source, "x", {LIMITS: "port_edits 0\n"})
        for repo, options in ((self.clone, {}), (source, {"base_ref": "HEAD", "source_base": "HEAD"})):
            (repo / ".git/info/exclude").write_text("*.o\n")
            expected = self.edits(repo, **options)
            (repo / "conker/src/probe.o").write_bytes(b"\x7fELF\0NATIVE_PORT \0")
            self.assertEqual(self.edits(repo, **options), expected)
            self.assertEqual([f for f in expected[2] if "limit" not in f], [])
            (repo / "conker/src/probe.bin").write_bytes(b"\0")  # a new file that git does not ignore
            self.assertIn("probe.bin:1: a byte order mark, a NUL", " ".join(self.edits(repo, **options)[2]))
            (repo / "conker/src/probe.bin").unlink()
            (repo / ".git/info/exclude").write_text("*.o\nshadow.*\n")
            (repo / "conker/src/shadow.h").write_text("#if NATIVE_PORT\n#endif\n")
            found = " ".join(self.edits(repo, **options)[2])
            self.assertIn("conker/src/shadow.h: git ignores this file", found)
            self.assertIn("conker/src/shadow.h:1: NATIVE_PORT in `#if NATIVE_PORT`", found)
            (repo / "conker/src/shadow.h").unlink()
            (repo / "conker/src/shadow.c").symlink_to("/dev/null")
            self.assertIn("conker/src/shadow.c: git ignores this file", " ".join(self.edits(repo, **options)[2]))
            (repo / "conker/src/shadow.c").unlink()

    def test_text_that_compilers_read_in_two_ways_is_refused(self):
        """In both modes. git does not end a line at a lone carriage return, so a line after the #endif counted as part of the
        port edit."""
        source = self.fresh("source")
        site = "#ifdef NATIVE_PORT /* port: track calls */\n    static int hits;\r    hits++;\n#endif\n++ calls;\n"
        git(source, "reset", "-q", "--hard", "HEAD^")
        self.commit(source, "x", {LIMITS: "port_edits 0\n"})
        repos = {"public": (self.clone, PORTED, {}), "source base": (source, GAME, {"base_ref": "HEAD", "source_base": "HEAD"})}
        for mode, (repo, text, options) in repos.items():
            for name, new in (("BOM", "\ufeff#ifdef PORT_64BIT\nint q;\n#endif\n" + text), ("BOM only", "\ufeff" + text),
                              ("NUL", text + "\0#ifdef PORT_64BIT\nint q;\n#endif\n"), ("CR in a port edit", text + site),
                              ("CR", text + "int p;\r#ifdef PORT_64BIT\rint q;\r#endif\n"), ("two CR", text + "int p;\r\r\n"),
                              ("trigraph", text + "??=ifdef PORT_64BIT\nint q;\n??=endif\n")):
                with self.subTest(name, mode=mode):
                    (repo / "conker/src/a.c").write_bytes(new.encode())
                    line = 1 if "BOM" in name else text.count("\n") + (2 if "edit" in name else 1)
                    self.assertRegex(" ".join(self.edits(repo, **options)[2]), f"a.c:{line}: a byte order mark, a NUL, a lone "
                                     "carriage return or a trigraph")
            (repo / "conker/src/a.c").write_bytes(text.replace("\n", "\r\n").encode())
            self.assertNotIn("byte order mark", " ".join(self.edits(repo, **options)[2]))

    def test_a_new_file_does_not_borrow_the_approval_of_the_published_commit(self):
        self.commit(self.up, "both\n\nDecompilation-Change: the port calls the new name", {
            "conker/src/a.c": PORTED + "int one;\n", "port/a.txt": "b\n"})
        repo = self.fresh("approved")
        self.assertEqual(self.edits(repo)[2], [])
        for name in "conker/src/added.h", "port/added.c":
            (repo / name).write_text("int two;\n")
        self.assertRegex(" ".join(self.edits(repo)[2]), "added.h: a new file of the game source. The change also touches the port")
        git(repo, "add", "-A")
        self.assertRegex(" ".join(self.edits(repo)[2]), "added.h: a new file of the game source. The change also touches the port")
        # A new file of the port is no reason to refuse a published change of the decompilation alone.
        self.commit(self.up, "decompilation", {"conker/src/a.c": PORTED + "int two;\n"})
        repo = self.fresh("alone")
        (repo / "port/added.c").write_text("int two;\n")
        self.assertEqual(self.edits(repo)[2], [])

    def test_the_configuration_of_git_does_not_hide_a_change(self):
        """With a source base: the hunks of git diff, and the messages of git log, in every configuration."""
        source = self.fresh("source")
        git(source, "reset", "-q", "--hard", "HEAD^")
        self.commit(source, "names", {"conker/src/a b.c": "int n;\n", LIMITS: "port_edits 0\n"})
        tool = self.tmp / "tool"
        tool.write_text("#!/bin/sh\nexit 0\n")
        tool.chmod(0o755)
        for name, value in (("diff.noprefix", "true"), ("diff.mnemonicPrefix", "true"), ("color.ui", "always"), ("diff.external", str(tool)),
                            ("diff.srcPrefix", "x/"), ("diff.dstPrefix", "y/"), ("diff.interHunkContext", "50")):
            for file, text in (("conker/src/a.c", GAME), ("conker/src/a b.c", "int n;\n")):
                with self.subTest(name, file=file):
                    git(source, "reset", "-q", "--hard")
                    (source / file).write_text(text + "#ifdef PORT_64BIT\nint q;\n#endif\n")
                    git(source, "config", name, value)
                    failures = self.edits(source, base_ref="HEAD", source_base="HEAD")[2]
                    git(source, "config", "--unset", name)
                    self.assertIn(f"{file}: 3 changed lines outside a port edit", " ".join(failures))

    def test_a_changed_line_that_looks_like_a_file_header(self):
        """git prints the added line `++ calls;` as `+++ calls;`, and the removed line `-- calls;` as `--- calls;`."""
        source = self.fresh("source")
        git(source, "reset", "-q", "--hard", "HEAD^")
        old = "int calls;\nvoid f(void) {\n-- calls;\n++ calls;\n}\n"
        self.commit(source, "file", {"conker/src/calls.c": old, LIMITS: "port_edits 0\n"})
        site = "#ifdef NATIVE_PORT /* port: the host counts more */\n%s#endif\n"
        lines = "++ calls;\n-- calls;\n++ b/conker/src/a.c;\n@@ -1 +1 @@\n"
        inside = old.replace("-- calls;\n", "-- calls;\n" + site % lines)
        replaced = old.replace("-- calls;\n++ calls;\n", "#ifndef NATIVE_PORT /* port: the host counts more */\n-- calls;\n++ calls;\n"
                               "#else\n++ calls;\n#endif\n")
        outside = {"added": (old.replace("}", "++ calls;\n-- calls;\n}"), 2), "removed": (old.replace("-- calls;\n++ calls;\n", ""), 1),
                   "changed": (old.replace("-- calls;\n", "++ b/conker/src/a.c;\n"), 1)}

        def found(repo, **options):
            return [f for f in self.edits(repo, **options)[2] if "limit" not in f]
        for text in inside, replaced:
            (source / "conker/src/calls.c").write_text(text)
            self.assertEqual(found(source, base_ref="HEAD", source_base="HEAD"), [])
        for name, (text, count) in outside.items():
            with self.subTest(name):
                (source / "conker/src/calls.c").write_text(text)
                self.assertRegex(" ".join(found(source, base_ref="HEAD", source_base="HEAD")),
                                 f"^conker/src/calls.c: {count} changed lines outside a port edit")
        self.commit(self.up, "file\n\nDecompilation-Change: a file for the test", {"conker/src/calls.c": old})
        repo = self.fresh("public")
        for text in inside, replaced:
            self.commit(repo, "x", {"conker/src/calls.c": text, "port/a.txt": text})
            self.assertEqual(found(repo), [])
        for name, (text, _) in outside.items():
            with self.subTest(name + ", public"):
                self.commit(repo, "x", {"conker/src/calls.c": text, "port/a.txt": text})
                self.assertRegex(" ".join(found(repo)), "calls.c: changed outside a port edit in 1 place")

    def test_a_moved_port_edit_with_a_source_base(self):
        """The maintainer's form allows a port edit at each place. It refuses the other change of the pull request."""
        source = self.fresh("source")
        hook = "#ifdef NATIVE_PORT /* port: the host waits here */\n    hook();\n#endif\n"
        text = "void f(void) { // old\n    while (g()) {\n        h();\n    }\n}\n"
        git(source, "reset", "-q", "--hard", "HEAD^")
        self.commit(source, "loop", {"conker/src/loop.c": text, LIMITS: "port_edits 0\n"})
        git(source, "branch", "base")
        self.commit(source, "hook", {"conker/src/loop.c": text.replace("    while", hook + "    while"), LIMITS: "port_edits 1\n"})
        moved = text.replace("        h();\n", "        h();\n" + hook)
        for new, expected in ((moved, ""), (moved.replace("old", "new"), "loop.c: 1 changed lines outside a port edit")):
            self.commit(source, "x", {"conker/src/loop.c": new})
            failures = self.edits(source, base_ref="base", source_base="base")[2]
            found = [f for f in failures if "loop.c" in f]  # the others are about the limit of this small repository
            self.assertEqual(len(found), bool(expected), found)
            self.assertIn(expected, " ".join(found))

    def test_every_git_call_gives_the_same_with_other_settings(self):
        repo = self.fresh("settings")
        self.commit(repo, "x\n\nDecompilation-Change: See note", {"conker/src/b.c": GAME, "port/a.txt": "b\n",
                                                                  allowcheck.LIST: "a\ttest\nb\ttest\n"})
        (repo / "port/new.txt").write_text("x\n")
        tool = self.tmp / "tool"
        tool.write_text("#!/bin/sh\necho gpg: Signature made by a tool >&2\nexit 0\n")
        tool.chmod(0o755)

        def results():
            base = portbase.find(repo)
            return (base, portbase.changed_files(base), portbase.changed_files(base._replace(top=repo / "port")),
                    ratchet.changed_paths(repo / "port", base.commit), pc.base_sites(repo, base.commit),
                    pc.base_condition_names(repo, self.hash(repo, "HEAD")), pc.changed_paths(repo / "port", base.commit, ":/"),
                    self.edits(repo), allowcheck.problems(repo=repo))
        expected = results()
        self.assertEqual(len(expected[4]), 2)
        for name, value in (("diff.noprefix", "true"), ("diff.mnemonicPrefix", "true"), ("diff.external", str(tool)),
                            ("diff.relative", "true"), ("diff.renames", "copies"), ("diff.context", "9"), ("color.ui", "always"),
                            ("color.diff", "always"), ("color.grep", "always"), ("grep.lineNumber", "true"), ("grep.column", "true"),
                            ("grep.fullName", "true"), ("grep.patternType", "fixed"), ("grep.extendedRegexp", "true"),
                            ("log.showSignature", "true"), ("log.decorate", "full"), ("log.follow", "true"),
                            ("format.pretty", "oneline"), ("status.showUntrackedFiles", "no"), ("core.quotePath", "false")):
            with self.subTest(name):
                git(repo, "config", name, value)
                try:
                    found = results()
                finally:
                    git(repo, "config", "--unset", name)
                self.assertEqual(found, expected)

    def test_a_hunk_with_another_number_of_lines_is_an_error(self):
        (self.clone / "conker/src/a.c").write_text(PORTED + "int q;\n")
        real, head = pc.git, "--- a/conker/src/a.c\n+++ b/conker/src/a.c\n"
        for text in (head + "@@ -9,0 +10,2 @@\n+int q;\n", head + "@@ -9,0 +10 @@\n int q;\n", head + "@@ changed @@\n+int q;\n",
                     head + "@@ -9,0 +10 @@\n+int q;\n+int r;\n", "@@ -9,0 +10 @@\n+int q;\n"):
            with self.subTest(text), patch.object(pc, "git", lambda repo, *args, **k: text if "-U0" in args else real(repo, *args, **k)):
                self.assertRegex(" ".join(pc.diff_hunks(self.clone, "HEAD", ["conker/src/a.c"])[1]), "cannot read")
        self.assertEqual(pc.diff_hunks(self.clone, "HEAD", ["conker/src/a.c"])[1], [])

    def test_a_tool_that_reads_port_edits_needs_a_reason(self):
        """These files guard the match of the ROMs, so both modes ask for the line, in a commit after the base."""
        source = self.fresh("source")
        git(source, "reset", "-q", "--hard", "HEAD^")
        self.commit(source, "x", {LIMITS: "port_edits 0\n"})
        git(source, "branch", "decompilation")
        reason = "\n\nDecompilation-Change: the tool must know the port edits"
        for mode, repo, base in (("public", self.clone, "origin/master"), ("source base", source, "limits")):
            options = {"base_ref": base, "source_base": None if mode == "public" else "decompilation"}

            def publish():
                git(repo, "update-ref", "refs/remotes/origin/master" if mode == "public" else "refs/heads/limits", "HEAD")
            with self.subTest(mode):
                self.commit(repo, "old" + reason, {"tools/unmatched.py": "0\n"})
                publish()
                self.commit(repo, "tool", {"tools/devicecheck.py": "1\n", "viewer/scripts/gen.ts": "1\n"})
                rows, notes, failures = self.edits(repo, **options)
                self.assertRegex(" ".join(failures), "^tools/devicecheck.py: this file .* the trailer line `Decompilation-Change: "
                                                     "REASON`.* viewer/scripts/gen.ts: this file ")
                self.assertEqual(len(failures), 2, failures)
                self.commit(repo, "x\n\nDecompilation-Change: yes yes yes", {"port/a.txt": mode})
                self.assertEqual(len(self.edits(repo, **options)[2]), 2)
                self.commit(repo, "y" + reason, {"port/a.txt": mode + "2"})
                rows, notes, failures = self.edits(repo, **options)
                self.assertEqual(failures, [])
                self.assertIn("NOTE: this change changes 2 tools of the matching build, with the reason: the tool must know the "
                              "port edits. A person must read them: tools/devicecheck.py, viewer/scripts/gen.ts", notes)
                publish()  # the line of a commit that is merged does not count for the next change
                for text in "2\n", "3\n":
                    (repo / "tools/devicecheck.py").write_text(text)
                    self.assertEqual(len(self.edits(repo, **options)[2]), 1)
                    self.commit(repo, "next", {})
        # A clone of the published commit reads the last published change with that commit's own line.
        self.commit(self.up, "tool" + reason, {"tools/devicecheck.py": "1\n"})
        repo = self.fresh("published")
        self.assertEqual(self.edits(repo)[2], [])
        git(repo, "rm", "-q", "--cached", "tools/devicecheck.py")
        self.assertRegex(" ".join(self.edits(repo)[2]), "tools/devicecheck.py: this file ")

    def test_a_blank_line_after_a_continued_macro_is_a_change(self):
        for end in "\n\n", " \n", "\r\n":
            with self.subTest(end):
                before = PORTED + f"#define TWO 1 + \\{end}int after;\n"
                self.commit(self.clone, "macro", {"conker/src/a.c": before})
                git(self.clone, "update-ref", "refs/remotes/origin/master", "HEAD")
                _, _, failures = self.change({"conker/src/a.c": before.replace(f"\\{end}", "\\\n"), "port/a.txt": end})
                self.assertRegex(" ".join(failures), "a.c: changed outside a port edit in 1 place")

    def test_a_byte_that_is_not_utf_8_is_compared(self):
        for byte in b"\xe9", b"\xe8":
            (self.clone / "conker/src/a.c").write_bytes(PORTED.encode() + b'char s[] = "' + byte + b'";\n')
            _, _, failures = self.change({"port/a.txt": repr(byte)})
            self.assertRegex(" ".join(failures), "a.c: changed outside a port edit in 1 place")
            git(self.clone, "update-ref", "refs/remotes/origin/master", "HEAD")

    def test_a_file_name_with_other_letters_is_found(self):
        _, _, failures = self.change({"conker/src/é.c": "int n;\n", "port/a.txt": "b\n"})
        self.assertRegex(" ".join(failures), "é.c: a new file of the game source. The change also touches the port")
        git(self.clone, "update-ref", "refs/remotes/origin/master", "HEAD")
        self.assertRegex(" ".join(self.change({"conker/src/é.c": "long n;\n", "port/a.txt": "c\n"})[2]), "é.c: changed outside")
        # With a source base too: the hunks of such a file are read.
        source = self.fresh("source")
        git(source, "reset", "-q", "--hard", "HEAD^")
        self.commit(source, "names", {"conker/src/é.c": "int n;\n", 'conker/src/"q".c': "int q;\n"})
        self.commit(source, "x", {"conker/src/é.c": "int n;\nint more;\n", 'conker/src/"q".c': "int r;\n", LIMITS: "port_edits 0\n"})
        failures = " ".join(self.edits(source, base_ref="HEAD^", source_base="HEAD^")[2])
        self.assertIn("conker/src/é.c: 1 changed lines outside a port edit", failures)
        self.assertRegex(failures, "q.*: a file name with a control character, a quote or a backslash")

    def test_text_that_only_another_compiler_reads_is_refused(self):
        """Also in a change of the decompilation alone, and also with the trailer."""
        reason = "x\n\nDecompilation-Change: the build needs this"
        good = ("#if VERSION == VERSION_EU\nint q;\n#elif defined(VERSION_US) && !(VERSION >= 3)\nint r;\n#endif\n",
                "#ifndef NEW_H\n#define NEW_H\nint q;\n#endif\n", "#if 0\nint q;\n#endif\n",
                '#pragma GLOBAL_ASM("asm/f.s")\n', "// #ifdef PORT_64BIT\n")
        bad = ("#ifdef PORT_64BIT\nint q;\n#endif\n", "#if defined(__x86_64__)\nint q;\n#endif\n", "%:ifndef __sgi\nint q;\n#endif\n",
               "#if VERSION == VERSION_US && __GNUC__\nint q;\n#endif\n", "#if 0\n#elif PORT_64BIT\nint q;\n#endif\n",
               "#if 0xFFFFFFFF + 1\nint q;\n#endif\n", "#if '\\377' < 0\nint q;\n#endif\n", "#if\\\ndef _WIN32\nint q;\n#endif\n",
               "#ifndef PORT_X_H\n#define PORT_X_H\nint q;\n#endif\n", "#ifndef NEW_H\nint q;\n#endif\n",
               "#if VERSION == VERSION_US\n#ifdef PORT_64BIT\nint q;\n#endif\n#endif\n", "#pragma pack(4)\n",
               '_Pragma("pack(4)")\n', "#ifdef PORT_64BIT\nint q;\n")
        for text in good + bad:
            for name, other in (("conker/src/a.c", {}), ("conker/src/new.c", {}), ("conker/src/a.c", {"port/a.txt": "b\n"})):
                with self.subTest(text=text, name=name, other=other):
                    git(self.clone, "reset", "-q", "--hard", "origin/master")
                    _, _, failures = self.change({name: (PORTED if name.endswith("a.c") else "") + text, **other}, reason)
                    self.assertEqual(failures == [], text in good, failures)
                    if text in bad:
                        self.assertRegex(" ".join(failures), "is new or changed outside a port edit")

    def test_a_conditional_of_the_original_stays_and_cannot_change(self):
        old = "#ifdef __GNUC__\n#define PACKED 1\n#endif\n"
        self.commit(self.up, "decompilation", {"conker/include/b.h": PORTED_HEADER + old})
        self.clone = self.fresh("old")
        self.assertEqual(self.change({"conker/include/b.h": PORTED_HEADER, "conker/include/c.h": old})[2], [])  # moved
        self.assertRegex(" ".join(self.change({"conker/include/c.h": old.replace("1", "2")})[2]), "c.h: `#ifdef __GNUC__`")
        self.assertRegex(" ".join(self.change({"conker/include/c.h": old, "conker/src/d.c": old})[2]), "#ifdef __GNUC__")

    def test_a_symbolic_link_is_refused(self):
        (self.clone / "conker/src/link.h").symlink_to("../../port/a.txt")
        self.assertRegex(" ".join(self.edits(self.clone)[2]), "link.h: a symbolic link in the game source")

    def test_a_change_of_both_needs_a_reason(self):
        files = {"conker/src/a.c": PORTED.replace("int f(", "int game_f("), "port/a.txt": "game_f\n"}
        self.assertRegex(" ".join(self.change(files)[2]), "Decompilation-Change: REASON")
        for value, passes in (("yes", False), ("game_f is the new name of f", True)):
            with self.subTest(value):
                git(self.clone, "commit", "-q", "--amend", "-m", f"rename\n\nDecompilation-Change: {value}")
                _, notes, failures = self.edits(self.clone)
                self.assertEqual(failures == [], passes)
        self.assertRegex(" ".join(notes), "with the reason: game_f is the new name of f")

    def test_a_new_file_of_port_code_only_fails(self):
        for text in SITE, PORTED:
            repo = self.fresh("new" + str(len(text)))
            self.commit(repo, "new", {"conker/src/new.c": text})
            _, _, failures = self.edits(repo)
            self.assertRegex(" ".join(failures), "new.c: a new file of the game source. The change also touches the port")
        repo = self.fresh("deleted")
        git(repo, "rm", "-q", "conker/src/a.c")
        git(repo, "commit", "-q", "-m", "x")
        self.assertRegex(" ".join(self.edits(repo)[2]), "a.c: a deleted file")

    def test_the_rules_of_a_site_use_the_original_text(self):
        bad = PORTED_HEADER.replace("#endif\n", "#endif\n#ifdef NATIVE_PORT /* port: a second name */\n#define NEW 1\n#endif\n")
        self.assertRegex(" ".join(self.change({"conker/include/b.h": bad})[2]), "#define NEW in a port edit")
        site = "/* port: a new condition */\n#ifdef NATIVE_PORT\n#if NEW_NAME\nint q;\n#endif\n#endif\n"
        self.assertRegex(" ".join(self.change({"conker/include/b.h": PORTED_HEADER + site})[2]), "tests NEW_NAME, which no")


class OriginalText(unittest.TestCase):
    def test_forms(self):
        for text, expected in (
                (PORTED, GAME), (PORTED_HEADER, HEADER), (GAME, GAME),
                ("a;\n#ifdef NATIVE_PORT /* port: only here */\nb;\n#endif\nc;", "a;\nc;"),
                ("a;\n#ifndef NATIVE_PORT /* port: not here */\nb;\n#endif\nc;", "a;\nb;\nc;"),
                ("a;\n/* port: two\n   lines */\n#ifdef NATIVE_PORT\nb;\n#if X\nq;\n#else\nr;\n#endif\n#else\nd;\n#endif\n", "a;\nd;\n"),
                ("a; /* port: beside code */\n#ifdef NATIVE_PORT\nb;\n#endif\nc;", "a; \nc;"),
                ("/* the game's own comment */\n#ifdef NATIVE_PORT /* port: x y */\nb;\n#endif\n", "/* the game's own comment */\n")):
            with self.subTest(text):
                self.assertEqual(pc.original_text(text), expected)



if __name__ == "__main__":
    unittest.main()
