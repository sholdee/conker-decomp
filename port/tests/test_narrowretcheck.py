"""Tests of the narrow-return check (port/tools/narrowretcheck.py)."""
import contextlib
import io
import json
import tempfile
import unittest
from pathlib import Path

import checkutil  # noqa: F401 (puts port/tools on the path)
import narrowretcheck

# Messages in the form of Clang 18 with -fdiagnostics-show-option (the census keeps the text before the [-W...] tag)
FLICKER = ("incompatible function pointer types initializing 's32 (*)()' (aka 'int (*)()') with an expression of "
           "type 's8 (FlickerSprite *)' (aka 'signed char (struct FlickerSprite *)')")
DUST = ("incompatible function pointer types initializing 's32 (*)()' (aka 'int (*)()') with an expression of type "
        "'u8 (DustParticle *, Vec3f *)' (aka 'unsigned char (struct DustParticle *, struct Vec3f *)')")
VOID_TABLE = ("incompatible function pointer types initializing 'void (*)(Emitter *, Vec3f *, f32, u8)' (aka 'void "
              "(*)(struct Emitter *, struct Vec3f *, float, unsigned char)') with an expression of type 'void (Spawner "
              "*, Vec3f *, f32, s32)' (aka 'void (struct Spawner *, struct Vec3f *, float, int)')")
PARAMS_ONLY = ("incompatible function pointer types initializing 's32 (*)(void *)' (aka 'int (*)(void *)') with an "
               "expression of type 's32 (Actor *)' (aka 'int (struct Actor *)')")
NARROW_TABLE = ("incompatible function pointer types initializing 'u8 (*)(void)' (aka 'unsigned char (*)(void)') "
                "with an expression of type 's8 (void)' (aka 'signed char (void)')")
SHORT = ("incompatible function pointer types assigning to 's32 (*)()' (aka 'int (*)()') from 'u16 (void *)' "
         "(aka 'unsigned short (void *)')")
PASSING = ("incompatible function pointer types passing 'u8 (Actor *)' (aka 'unsigned char (struct Actor *)') to "
           "parameter of type 's32 (*)(Actor *)' (aka 'int (*)(struct Actor *)')")
RETURNING_NARROW_POINTER = ("incompatible function pointer types returning 's32 (void)' (aka 'int (void)') from a "
                            "function with result type 'u8 (*)(void)' (aka 'unsigned char (*)(void)')")
UNKNOWN = "incompatible function pointer types frobbing 's32 (*)()' (aka 'int (*)()') and 'u8 (void)'"


def run(summary):
    with tempfile.TemporaryDirectory() as d:
        if summary is not None:
            (Path(d) / "clang").mkdir()
            (Path(d) / "clang" / "summary.json").write_text(json.dumps(summary))
        out = io.StringIO()
        with contextlib.redirect_stdout(out):
            rc = narrowretcheck.main(["--census", d])
        return rc, out.getvalue()


def sites(*msgs):
    return {"game": {"function_pointer_type_sites": [["src/a.c:%d" % (i + 1), m] for i, m in enumerate(msgs)]}}


class NarrowReturns(unittest.TestCase):
    def test_narrow_return_in_int_table_fails(self):
        rc, out = run(sites(FLICKER, DUST, SHORT))
        self.assertEqual(rc, 1)
        self.assertIn("src/a.c:1: a function that returns signed char in a pointer that returns int", out)
        self.assertIn("src/a.c:2: a function that returns unsigned char", out)
        self.assertIn("src/a.c:3: a function that returns unsigned short", out)
        self.assertIn("3 narrow returns in a wider pointer, 0 unread: FAIL", out)

    def test_function_first_forms(self):
        rc, out = run(sites(PASSING))
        self.assertEqual(rc, 1)
        self.assertIn("src/a.c:1: a function that returns unsigned char in a pointer that returns int", out)
        # the function returns int and the pointer returns u8: a narrow pointer is not this hazard
        self.assertEqual(run(sites(RETURNING_NARROW_POINTER))[0], 0)

    def test_unknown_form_fails(self):
        rc, out = run(sites(UNKNOWN, "no types here"))
        self.assertEqual(rc, 1)
        self.assertIn("0 narrow returns in a wider pointer, 2 unread: FAIL", out)

    def test_other_mismatches_pass(self):
        rc, out = run(sites(VOID_TABLE, PARAMS_ONLY, NARROW_TABLE))
        self.assertEqual(rc, 0, out)
        self.assertIn("3 function-pointer type sites, 0 narrow returns in a wider pointer, 0 unread: PASS", out)

    def test_no_sites_pass(self):
        self.assertEqual(run(sites())[0], 0)

    def test_missing_census_fails(self):
        rc, out = run(None)
        self.assertEqual(rc, 1)
        self.assertIn("does not exist", out)

    def test_old_census_fails(self):
        rc, out = run({"game": {"warnings": {}}})
        self.assertEqual(rc, 1)
        self.assertIn("has no function_pointer_type_sites", out)


if __name__ == "__main__":
    unittest.main()
