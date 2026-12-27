"""port/tools/spirvcheck.py on made modules, and on the built library if there is one. No ROM and no GPU."""
from pathlib import Path
import struct
import sys
import unittest

PORT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(PORT / "tools"))
import spirvcheck  # noqa: E402

STENCIL = "SPV_EXT_shader_stencil_export"


def module(capabilities, extensions=()):
    words = [0x07230203, 0x10000, 14, 50, 0]
    for number in capabilities:
        words += [2 << 16 | 17, number]
    data = struct.pack(f"<{len(words)}I", *words)
    for name in extensions:
        text = name.encode() + b"\0" * (4 - len(name) % 4)
        data += struct.pack("<I", (1 + len(text) // 4) << 16 | 10) + text
    return data + struct.pack("<3I", 3 << 16 | 14, 0, 1)


class SpirvCheck(unittest.TestCase):
    def test_good(self):
        # A module can start at any byte, and the code that reads SPIR-V holds the magic number too.
        data = b"abc" + module([1, 50]) + b"x" + module([1, 5301], ["SPV_EXT_descriptor_indexing"]) + spirvcheck.MAGIC + b"\1" * 40
        found, uses, problems = spirvcheck.check(data)
        self.assertEqual((found, dict(problems)), (2, {}))
        self.assertEqual(uses["Shader"], 2)

    def test_the_stencil_from_a_shader(self):
        found, _, problems = spirvcheck.check(module([1]) + module([1, 5013], [STENCIL]))
        self.assertEqual((found, dict(problems)), (2, {"capability 5013": 1, STENCIL: 1}))

    def test_a_module_that_ends_early(self):
        with self.assertRaisesRegex(ValueError, "memory model"):
            list(spirvcheck.modules(module([1])[:-12]))

    def test_the_sum(self):
        # The probe (error_cases.h) has the first one for the sum of plume-stencil.patch.
        self.assertEqual([f"{spirvcheck.sum_of(data):08x}" for data in (bytes(4), b"", b"a")], ["4b95f515", "811c9dc5", "e40c292c"])

    def test_the_patches(self):
        """No shader source and no compiler flag of the port asks for the stencil value of a shader."""
        for patch in [*(PORT / "rt64/patches").glob("*.patch"), PORT / "rt64/plume-stencil.patch"]:
            text = "\n".join(line for line in patch.read_text().splitlines() if line.startswith("+"))
            for name in ("SV_StencilRef", STENCIL, "STENCIL_EXPORT_EXTENSION"):
                self.assertNotIn(name, text, patch.name)

    def test_the_library(self):
        library = PORT / "build/rt64/libconker-gpu.so"
        if not library.exists():
            self.skipTest("no library. Run port/rt64/build.sh")
        found, _, problems = spirvcheck.check(library.read_bytes())
        self.assertGreater(found, 40)
        self.assertEqual(dict(problems), {})


if __name__ == "__main__":
    unittest.main()
