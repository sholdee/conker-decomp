"""Tests of the census commands, builtin list and summary."""
import io
import tempfile
import unittest
from contextlib import redirect_stdout
from pathlib import Path
from types import SimpleNamespace
from unittest.mock import patch

import checkutil  # noqa: F401 (puts port/tools on the path)
import census


class Commands(unittest.TestCase):
    def test_default_targets(self):
        with tempfile.TemporaryDirectory() as out:
            with (patch.object(census.sys, "argv", ["census.py", "--out", out]),
                  patch.object(census, "builtin_names", return_value=census.read_nobuiltin()),
                  patch.object(census, "file_set", return_value=[]),
                  patch.object(census.subprocess, "run", return_value=SimpleNamespace(stdout="cc 1.0")),
                  redirect_stdout(io.StringIO())):
                census.main()
            targets = [p.parent.name for p in Path(out).glob("*/summary.json")]
            self.assertCountEqual(targets, ["gcc", "clang", "gcc64"])

    def test_gcc64_changes_only_the_target_and_define(self):
        opts = SimpleNamespace(std="gnu89", builtins=census.read_nobuiltin(), strict=False)
        flags = census.makefile_flags()
        for rel in ("src/game/a.c", "src/libultra/" + min(flags[2]) + ".c"):
            with self.subTest(rel=rel):
                gcc = census.command("gcc", rel, flags, "a.o", opts)
                gcc64 = census.command("gcc64", rel, flags, "a.o", opts)
                self.assertEqual(gcc[:2], ["gcc", "-m32"])
                self.assertIn("-DNATIVE_PORT=1", gcc)
                self.assertNotIn("-DPORT_64BIT=1", gcc)
                self.assertEqual(gcc64, ["gcc", "-m64", "-DPORT_64BIT=1"] + gcc[2:])


class NoBuiltin(unittest.TestCase):
    def test_file_matches_the_functions_that_the_game_defines(self):
        self.assertEqual(census.check_nobuiltin(census.read_nobuiltin(), census.builtin_names()), [])

    def test_sqrtf_stays_a_builtin(self):
        self.assertNotIn("sqrtf", census.read_nobuiltin())
        self.assertIn("sqrtf", census.builtin_names())

    def test_missing_extra_and_twice_named_fail(self):
        defined = ["memcpy", "sqrtf", "strlen"]
        self.assertTrue(census.check_nobuiltin(["memcpy"], defined))
        self.assertTrue(census.check_nobuiltin(["memcpy", "strlen", "sqrtf"], defined))
        self.assertTrue(census.check_nobuiltin(["memcpy", "strlen", "strlen"], defined))
        self.assertEqual(census.check_nobuiltin(["memcpy", "strlen"], defined), [])

    def test_summary_keeps_function_pointer_type_sites(self):
        fpt = "-Wincompatible-function-pointer-types"
        row = {"file": "src/a.c", "set": "game", "status": "compiled", "errors": [],
               "warnings": [("src/a.c:3", fpt, "msg b"), ("src/a.c:1", fpt, "msg a"), ("src/a.c:1", fpt, "msg a"),
                            ("src/a.c:2", "-Wunused-variable", "msg c")]}
        game = census.summarize([row])["game"]
        self.assertEqual(game["function_pointer_type_sites"], [["src/a.c:1", "msg a"], ["src/a.c:3", "msg b"]])


if __name__ == "__main__":
    unittest.main()
