"""The folders of port/src (port/README.md, "Layout"): each file is in a folder, and no two files have one name.

tests/strict_graphics.py checks the other rule: no strict program compiles a file of src/play/."""
from pathlib import Path
import re
import unittest

PORT = Path(__file__).resolve().parents[1]


def folder_problems(names):
    """names: the paths below port/src. The build and the package tools know an object by its file name alone."""
    seen, problems = {}, []
    for name in sorted(names):
        path = Path(name)
        if len(path.parts) != 2:
            problems.append(f"{name}: put each file in one folder of port/src")
        if path.name in seen:
            problems.append(f"{name} and {seen[path.name]}: two files with one name")
        seen[path.name] = name
    return problems


class SrcFoldersTest(unittest.TestCase):
    def test_files(self):
        src = PORT / "src"
        self.assertEqual(folder_problems(p.relative_to(src).as_posix() for p in src.rglob("*") if p.is_file()), [])

    def test_the_build_and_the_readme_name_the_folders(self):
        folders = sorted(p.name for p in (PORT / "src").iterdir())
        cmake = re.search(r"^set\(PORT_SRC_DIRS ([^)]*)\)", (PORT / "CMakeLists.txt").read_text(), re.M)[1]
        self.assertEqual(sorted([d.removeprefix("src/") for d in cmake.split()] + ["asm"]), folders)
        self.assertEqual(sorted(re.findall(r"^\| `src/(\w+)/` \|", (PORT / "README.md").read_text(), re.M)), folders)

    def test_problems(self):
        self.assertEqual(folder_problems(["data/rom.c", "asm/shared.c"]), [])
        for names in (["rom.c"], ["data/deep/rom.c"], ["data/rom.c", "play/rom.c"]):
            with self.subTest(names=names):
                self.assertEqual(len(folder_problems(names)), 1)


if __name__ == "__main__":
    unittest.main()
