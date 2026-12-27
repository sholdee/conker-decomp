"""Exercise the assembly .bss layout in both builds."""
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path


GENSTUBS = Path(__file__).resolve().parents[1] / "tools" / "genstubs.py"


class AsmBssTest(unittest.TestCase):
    def test_only_64bit_pointers_get_separate_slots(self):
        pointers = ("gShadowFaceFlags", "gShadowFaceFlagsEnd", "gShadowFaceTris", "gShadowFaceBitsEnd")
        labels = ("before", *pointers, "after")
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            (root / "labels.s").write_text(".section .bss\n" + "".join(
                f"glabel {name}\n/* {0x80001000 + i * 4:08X} */ .space 4\n" for i, name in enumerate(labels)))
            obj = root / "refs.o"
            subprocess.run(["as", "-o", obj], input="".join(f".long {name}\n" for name in labels),
                           text=True, check=True)
            for flags in ([], ["--m64"]):
                with self.subTest(flags=flags):
                    subprocess.run([sys.executable, GENSTUBS, root, "--asm-root", root, *flags, "--", obj],
                                   check=True, stdout=subprocess.DEVNULL)
                    ld = (root / "stubs.ld").read_text().splitlines()
                    c = (root / "stubs.c").read_text()
                    for i, name in enumerate(labels):
                        assignments = [line for line in ld if line.startswith(name + " = ")]
                        if flags and name in pointers:
                            self.assertEqual(assignments, [f"{name} = port_asmBss_{name};"])
                            self.assertIn(f"port_asmBss_{name}[8] __attribute__((aligned(8)))", c)
                        else:
                            self.assertEqual(assignments, [f"{name} = port_asmBss_80001000 + 0x{i * 4:X};"])


class WindowBaseTest(unittest.TestCase):
    """--window-base H puts the trap slots at H plus their 32-bit address (the macOS layout, port/memory.h)."""

    def stubs_ld(self, root, obj, *flags):
        subprocess.run([sys.executable, GENSTUBS, root, *flags, "--", obj], check=True, stdout=subprocess.DEVNULL)
        return (root / "stubs.ld").read_text().splitlines()

    def test_trap_slots_move_by_the_base(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            obj = root / "refs.o"
            subprocess.run(["as", "-o", obj], input=".long dataA\n.long dataB\n", text=True, check=True)
            self.assertIn("dataB = 0x70001000;", self.stubs_ld(root, obj))
            self.assertEqual(self.stubs_ld(root, obj, "--window-base", "0"), self.stubs_ld(root, obj))
            ld = self.stubs_ld(root, obj, "--window-base", "0x100100000000")
            self.assertIn("dataA = 0x100170000000;", ld)
            self.assertIn("dataB = 0x100170001000;", ld)

    def test_base_must_be_a_multiple_of_4gb(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            obj = root / "refs.o"
            subprocess.run(["as", "-o", obj], input=".long dataA\n", text=True, check=True)
            run = subprocess.run([sys.executable, GENSTUBS, root, "--window-base", "0x100000", "--", obj],
                                 capture_output=True, text=True)
            self.assertNotEqual(run.returncode, 0)
            self.assertIn("multiple of 4 GB", run.stderr)
