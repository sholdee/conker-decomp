import sys
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
import gpulayoutcheck as check

# Clang's form for C and for C++, which has more words after the size.
DUMP = """
*** Dumping AST Record Layout
         0 | struct (unnamed at /port/rt64/inproc.h:10:9)
         0 |   int interpolation
         {at} |   int[2] aspect
           | [sizeof={size}{more}, align=4]

*** Dumping AST Record Layout
         0 | struct Other
         0 |   int x
           | [sizeof=4, align=4]
"""


class LayoutCheck(unittest.TestCase):
    def test_a_moved_field_or_another_size_is_reported(self):
        names = {("inproc.h", 10): "ConkerGraphics"}
        dll = check.layouts(DUMP.format(at=8, size=16, more=", dsize=16"))
        self.assertEqual(dll, {("inproc.h", 10): (16, [(0, "int interpolation"), (8, "int[2] aspect")])})
        self.assertEqual(check.compare(names, {"main.c": dll, "other.c": {}}, dll), [])
        for at, size in ((4, 16), (8, 20)):
            game = {"main.c": check.layouts(DUMP.format(at=at, size=size, more=""))}
            self.assertRegex(check.compare(names, game, dll)[0], "ConkerGraphics: .* in main.c, 16 in the DLL")
        self.assertEqual(check.compare(names, {"main.c": {}}, dll), ["ConkerGraphics: no layout in the game"])
        self.assertEqual(check.compare(names, {"main.c": dll}, {}), ["ConkerGraphics: no layout in conker-gpu.dll"])

    def test_every_struct_of_the_headers_is_known(self):
        names = check.shared_structs()
        self.assertIn("ConkerGraphics", names.values())
        self.assertIn("ConkerSideList", names.values())
        self.assertEqual(len(names), sum(path.read_text().count("typedef struct {") for path in check.HEADERS))

    def test_another_header_with_shared_structs_is_refused(self):
        with tempfile.TemporaryDirectory() as folder:
            header = Path(folder) / "inproc.h"
            for include, refused in (('#include "side_list.h"', False), ('#  include "more.h"', True)):
                header.write_text(f"#include <stdint.h>\n{include}\n")
                with self.subTest(include=include), patch.object(check, "HEADERS", [header]):
                    if refused:
                        self.assertRaisesRegex(SystemExit, "more.h", check.shared_structs)
                    else:
                        self.assertEqual(check.shared_structs(), {})


if __name__ == "__main__":
    unittest.main()
