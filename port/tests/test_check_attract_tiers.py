"""The quick tier and the parallel builds of port/oracle/check_attract.py."""
import contextlib
import io
from pathlib import Path
import re
import sys
import tempfile
import time
import unittest
import unittest.mock

import checkutil

PORT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(PORT / "oracle"))
import check_attract  # noqa: E402


def fake_check(name, binary, job):
    """A build check that ends in the reverse order of BUILDS, and fails for the names in JOB."""
    time.sleep(0.05 * (len(check_attract.BUILDS) - check_attract.BUILDS.index(name)))
    return name not in job, [f"{name} ran {binary}"]


class NativeChangeTest(unittest.TestCase):
    def test_documents_tests_and_tools_cannot_change_a_native_run(self):
        for path in ("port/README.md", "port/GLOSSARY.md", "port/docs/research/apple-stack.md", "docs/x.txt",
                     "port/tests/test_argorder.py", "port/tests/test_framecheck.c", "port/oracle/test_orc.py",
                     "tools/devicecheck.py", "port/tools/argorder.py", "port/tools/argorder_sites.tsv",
                     "port/tools/equiv/specs/rand64.py", "port/ci.sh", "port/toolchain/cilock.sh",
                     "port/portedits_max.txt", "port/warnings_max.txt", "port/gamedata_allow.tsv"):
            with self.subTest(path=path):
                self.assertFalse(check_attract.can_change_native_run(path))

    def test_game_source_port_code_oracle_and_build_inputs_can(self):
        for path in ("conker/src/game/x.c", "conker/include/effects.h", "conker/Makefile", "port/src/asm/libc.c",
                     "port/include/PR/ultratypes.h", "port/oracle/oracle.c", "port/oracle/check_attract.py",
                     "port/oracle/state.us.tsv", "port/CMakeLists.txt", "port/gamebuild.tsv", "port/nobuiltin.txt",
                     "port/toolchain/Containerfile", "port/tools/gamebuild.py", "port/tools/census.py",
                     "port/tools/orccompare.py", "some/new/file.c"):
            with self.subTest(path=path):
                self.assertTrue(check_attract.can_change_native_run(path))

    def test_native_tools_cover_the_tools_that_the_build_runs(self):
        # Each port/tools script that port/CMakeLists.txt runs outside a test, and each port/tools module that
        # one of them imports, must be in NATIVE_TOOLS.
        named = set()
        for line in (PORT / "CMakeLists.txt").read_text().splitlines():
            line = line.split("#")[0]
            if "add_test" not in line:
                named.update(f"port/tools/{name}.py" for name in re.findall(r"\btools/(\w+)\.py", line))
        self.assertIn("port/tools/genstubs.py", named)
        todo = sorted(named)
        while todo:
            path = todo.pop()
            for module in re.findall(r"^(?:import|from) (\w+)", (PORT.parent / path).read_text(), re.M):
                imported = f"port/tools/{module}.py"
                if (PORT.parent / imported).is_file() and imported not in named:
                    named.add(imported)
                    todo.append(imported)
        self.assertLessEqual(named, check_attract.NATIVE_TOOLS)

    def test_changed_files_has_committed_changed_and_untracked_files(self):
        with tempfile.TemporaryDirectory() as tmp:
            repo = Path(tmp)
            checkutil.repo_with_base(repo, {"a.md": "a", "b.c": "b", "c.c": "c"})
            (repo / "a.md").write_text("changed")
            checkutil.git(repo, "commit", "-qam", "change")
            (repo / "b.c").write_text("not committed")
            (repo / "new.c").write_text("untracked")
            base = check_attract.portbase.find(repo, "port")
            self.assertEqual(check_attract.portbase.changed_files(base), ["a.md", "b.c", "new.c"])


class ParallelTest(unittest.TestCase):
    def test_default_jobs_keep_the_memory_budget(self):
        for count in (1, 2, 4):
            with self.subTest(count=count):
                jobs = check_attract.default_jobs(check_attract.BUILDS[:count])
                self.assertTrue(1 <= jobs <= count)
                self.assertLessEqual(jobs * check_attract.JOB_MEMORY_GIB, check_attract.MEMORY_BUDGET_GIB)
        # The budget stays well under 12 GB, so a computer with 16 GB can run the check.
        self.assertLessEqual(check_attract.MEMORY_BUDGET_GIB, 8)
        with unittest.mock.patch.object(check_attract, "JOB_MEMORY_GIB", 3):
            self.assertEqual(check_attract.default_jobs(check_attract.BUILDS), 2)
        with unittest.mock.patch.object(check_attract, "JOB_MEMORY_GIB", 20):
            self.assertEqual(check_attract.default_jobs(check_attract.BUILDS), 1)

    def test_messages_come_in_the_order_of_builds(self):
        binaries = {name: f"/bin/{name}" for name in reversed(check_attract.BUILDS)}
        with contextlib.redirect_stdout(io.StringIO()) as printed:
            results = check_attract.run_builds(binaries, 4, fake_check, ("gcc-debug",))
        self.assertEqual(printed.getvalue().splitlines(), [f"{name} ran /bin/{name}" for name in check_attract.BUILDS])
        self.assertEqual(results, {name: name != "gcc-debug" for name in check_attract.BUILDS})


class QuickVerdictTest(unittest.TestCase):
    def verdict(self, results, quick):
        with contextlib.redirect_stdout(io.StringIO()) as printed:
            status = check_attract.verdict(results, quick)
        return status, printed.getvalue()

    def test_quick_tier_gates_on_clang_release_and_says_quick(self):
        status, printed = self.verdict({"clang-release": True}, True)
        self.assertEqual(status, 0)
        self.assertNotIn("clang-debug", printed)
        self.assertEqual(printed.splitlines()[-1],
                         "attract check (QUICK tier: Clang Release only, not a merge gate): PASS")
        self.assertEqual(self.verdict({"clang-release": False}, True)[0], 1)
        self.assertEqual(self.verdict({}, True)[0], 1)

    def test_full_check_does_not_say_quick(self):
        status, printed = self.verdict({"clang-debug": True, "clang-release": True}, False)
        self.assertEqual(status, 0)
        self.assertEqual(printed.splitlines()[-1], "attract check: PASS")
        self.assertEqual(self.verdict({"clang-release": True}, False)[0], 1)


if __name__ == "__main__":
    unittest.main()
