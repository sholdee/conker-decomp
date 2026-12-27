"""port/rt64/patches.sh gives the patches of RT64 in the order of their numbers, makes the key of the source folder and
applies them. It must stop at an empty folder, a wrong name and a patch that does not apply. No ROM, no RT64 tree."""
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

RT64 = Path(__file__).resolve().parents[1] / "rt64"
KEYED = "build.sh", "patches.sh", "plume-stencil.patch", "Containerfile"


def change(old, new):
    return f"diff --git a/x.txt b/x.txt\n--- a/x.txt\n+++ b/x.txt\n@@ -1 +1 @@\n-{old}\n+{new}\n"


class Rt64PatchesTest(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.rt64, self.source = Path(temporary.name) / "rt64", Path(temporary.name) / "source"
        (self.rt64 / "patches").mkdir(parents=True)
        for name in KEYED:
            shutil.copy(RT64 / name, self.rt64)
        subprocess.run(["git", "init", "-q", self.source], check=True)
        (self.source / "x.txt").write_text("one\n")
        self.put("01-first.patch", change("one", "two"))
        self.put("02-second-topic.patch", change("two", "three"))

    def put(self, name, text):
        (self.rt64 / "patches" / name).write_text(text)

    def run_script(self, *arguments, **environment):
        return subprocess.run([self.rt64 / "patches.sh", *arguments], capture_output=True, text=True,
                              env={**os.environ, **environment})

    def stops(self, message, *arguments):
        for words in (arguments,) if arguments else (["list"], ["key"], ["apply", self.source]):
            with self.subTest(words=words):
                result = self.run_script(*words)
                self.assertNotEqual(result.returncode, 0)
                self.assertEqual(result.stdout, "")
                self.assertIn(message, result.stderr)

    def test_the_patches_of_the_port(self):
        result = subprocess.run([RT64 / "patches.sh", "list"], check=True, capture_output=True, text=True)
        self.assertEqual(result.stdout.split(), sorted(f"patches/{p.name}" for p in (RT64 / "patches").iterdir()))

    def test_order_and_key_do_not_depend_on_the_language(self):
        # en_US.UTF-8 ignores the hyphen when it sorts names.
        self.put("02a.patch", "")
        self.stops("patches/02a.patch is no patch")
        (self.rt64 / "patches/02a.patch").unlink()
        self.put("10-tenth.patch", change("three", "four"))
        for words in (["list"], ["key"]):
            results = {self.run_script(*words, LC_ALL=name, LANG=name).stdout for name in ("C", "en_US.UTF-8", "tr_TR.UTF-8")}
            self.assertEqual(len(results), 1)
        self.assertEqual(self.run_script("list").stdout,
                         "patches/01-first.patch\npatches/02-second-topic.patch\npatches/10-tenth.patch\n")

    def test_apply(self):
        # RT64's texture sampler goes. 19-own-shaders.patch has the port's own.
        sampler = self.source / "src/shaders/TextureSampler.hlsli"
        sampler.parent.mkdir(parents=True)
        sampler.write_text("filter\n")
        result = self.run_script("apply", self.source)
        self.assertEqual((result.returncode, result.stderr), (0, ""))
        self.assertEqual((self.source / "x.txt").read_text(), "three\n")
        self.assertFalse(sampler.exists())

    def test_a_patch_that_does_not_apply(self):
        self.put("02-second-topic.patch", change("other", "three"))
        self.put("03-third.patch", change("two", "never"))
        self.stops("patches/02-second-topic.patch does not apply", "apply", self.source)
        self.assertEqual((self.source / "x.txt").read_text(), "two\n")

    def test_no_source_tree(self):
        self.stops("apply needs the RT64 source tree", "apply")
        self.stops("apply needs the RT64 source tree", "apply", self.rt64)

    def test_a_broken_source_tree_inside_another_repository(self):
        # git apply would take the outer repository there, skip each file and end with status 0.
        subprocess.run(["git", "init", "-q", self.rt64.parent], check=True)
        shutil.rmtree(self.source / ".git")
        (self.source / ".git").mkdir()
        self.stops("apply needs the RT64 source tree", "apply", self.source)
        self.assertEqual((self.source / "x.txt").read_text(), "one\n")

    def test_empty_folder(self):
        for patch in (self.rt64 / "patches").iterdir():
            patch.unlink()
        self.stops("no patch in patches/")
        (self.rt64 / "patches").rmdir()
        self.stops("no patch in patches/")

    def test_wrong_names(self):
        for name, text in (("third.patch", "x"), ("03-third.patch.rej", "x"), (".03-third.patch.swp", "x"),
                           ("3-third.patch", "x"), ("03-third.patch", "")):
            with self.subTest(name=name):
                self.put(name, text)
                self.stops(f"patches/{name} is no patch")
                (self.rt64 / "patches" / name).unlink()
        self.put("02-other.patch", "x")
        self.stops("two patches have the number 02")

    def test_the_old_single_patch(self):
        (self.rt64 / "rt64.patch").write_text(change("one", "two"))
        self.stops("rt64.patch is there again")

    def test_each_input_changes_the_key(self):
        key = self.run_script("key").stdout
        self.assertRegex(key, r"^[0-9a-f]{16}\n$")
        for name in (*KEYED, "patches/01-first.patch"):
            with self.subTest(name=name):
                text = (self.rt64 / name).read_text()
                (self.rt64 / name).write_text(text + "\n# x\n")
                self.assertNotEqual(self.run_script("key").stdout, key)
                (self.rt64 / name).write_text(text)
        (self.rt64 / "patches/01-first.patch").rename(self.rt64 / "patches/03-first.patch")
        self.assertNotEqual(self.run_script("key").stdout, key)


class CallersTest(unittest.TestCase):
    def test_each_build_script_uses_it(self):
        for name, line in (("rt64/build.sh", 'key=$("$here/patches.sh" key)'),
                           ("rt64/build.sh", '    "$here/patches.sh" apply "$src"'),
                           ("rt64/build-windows.sh", 'key=$("$here/patches.sh" key)'),
                           ("package/release/build.sh", 'rt64_key=$("$port/rt64/patches.sh" key)'),
                           ("package/release/build.sh", '    "$port/rt64/patches.sh" apply "$src"')):
            with self.subTest(name=name, line=line):
                lines = (RT64.parent / name).read_text().splitlines()
                self.assertEqual(lines.count(line), 1)
                self.assertTrue(any(text.startswith("set -") and "e" in text.split()[1] for text in lines))


if __name__ == "__main__":
    unittest.main()
