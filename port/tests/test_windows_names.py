"""No C or C++ file of port/rt64 uses a macro name of the Windows headers as its own name. No ROM and no build.

The Windows headers define short words as macros. "far" and "near" are empty, "interface" is "struct" and "rad1" is a
number. A variable with such a name compiles on Linux, and the Windows build of RT64 stops at it. That build does not
run in the quick check, so this test looks for the names in the source and in the lines that the RT64 patches add.

This is a partial guard: it knows the common names, not every macro of the headers. MAX_PATH, for example, passes. The
Windows build in the gate is the real check. The names come from the headers of the Windows toolchain image (clang -E
-dM of windows.h, shlobj.h and shellscalingapi.h). "min" and "max" are not in the list, because the RT64 build sets
NOMINMAX. "small" is not in the list, because these headers do not define it."""
from pathlib import Path
import re
import subprocess
import unittest

ROOT = Path(__file__).resolve().parents[2]
SOURCE = re.compile(r"\.(?:c|cpp|h|hpp|inl)$")
NAME = re.compile(r"\b(?:near|far|cdecl|pascal|hyper|interface"
                  r"|NEAR|FAR|CDECL|PASCAL|IN|OUT|OPTIONAL|THIS|STRICT"
                  r"|ERROR|DELETE|OPAQUE|TRANSPARENT|ABSOLUTE|RELATIVE|DIFFERENCE"
                  r"|(?:chx|cmb|ctl|edt|frm|grp|ico|lst|psh|rad|rct|scr|stc)[1-9]\d?)\b")
# Comments, raw strings, strings and characters. A digit separator (1'000) is not the start of a character.
TEXT = re.compile(r"//[^\n]*|/\*.*?(?:\*/|\Z)|\b(?:u8|[uUL])?R\"([^()\\\s]{0,16})\(.*?(?:\)\1\"|\Z)"
                  r"|\"(?:\\.|[^\"\\\n])*\"|(?<![0-9A-Za-z])'(?:\\.|[^'\\\n])+'", re.S)


def names(source):
    """Return (line number, name) for each Windows name in the code, without comments, strings and #include lines."""
    code = TEXT.sub(lambda text: " " + "\n" * text[0].count("\n"), source)
    return [(number, name) for number, line in enumerate(code.split("\n"), 1)
            if not re.match(r"\s*#\s*include\b", line) for name in NAME.findall(line)]


def added(patch):
    """Return [(file, name)] for each Windows name in the added lines of the C and C++ files of a patch. The unchanged
    lines count for the start and the end of a comment. A hunk that starts inside a comment is read as code."""
    found, file, hunk, new, left = [], "", [], set(), 0
    for line in patch.split("\n"):
        start = re.match(r"@@ -\S+ \+\d+(?:,(\d+))? @@", line)
        if start:
            hunk, new, left = [], set(), int(start[1] or 1)
        elif left > 0 and line[:1] not in ("-", "\\"):
            left -= 1
            hunk.append(line[1:])
            if line[:1] == "+":
                new.add(len(hunk))
            if not left and SOURCE.search(file):
                found += [(file, name) for number, name in names("\n".join(hunk)) if number in new]
        elif left <= 0 and line.startswith("+++ "):
            file = line[4:].split("\t")[0]
    return found


class WindowsNames(unittest.TestCase):
    def test_source(self):
        listed = subprocess.run(["git", "ls-files", "port/rt64"], cwd=ROOT, check=True, capture_output=True, text=True)
        files = [file for file in listed.stdout.split("\n") if SOURCE.search(file)]
        self.assertIn("port/rt64/conker/test/sample_cases.h", files)
        found = [f"{file}:{number}: {name}" for file in files
                 for number, name in names((ROOT / file).read_text(encoding="utf-8"))]
        self.assertEqual(found, [], "Windows headers define these names as macros. Use other words.")

    def test_patches(self):
        patches = sorted((ROOT / "port/rt64/patches").glob("*.patch"))
        self.assertGreater(len(patches), 1)
        for patch in (*patches, ROOT / "port/rt64/rt64-windows.patch"):
            text = patch.read_text(encoding="utf-8")
            # These two patches change only CMake files and shaders. Each other patch must show C++ to the search.
            other = {"03-build.patch": r"CMakeLists\.txt", "12-decal-twins.patch": r"\.hlsl"}.get(patch.name)
            self.assertRegex(text, rf"(?m)^\+\+\+ .*{other or r'[.](?:cpp|h)'}$", patch.name)
            self.assertEqual(added(text), [], f"{patch.name}: Windows headers define these names as macros. Use other words.")

    def test_renderer_functions(self):
        # A weak call to a function that Windows does not forward is silently gone there.
        used = set()
        for file in (ROOT / "port/src").rglob("*.[ch]"):
            if file.name not in ("gpu_win32.c", "gpu_win32.h"):
                used |= set(re.findall(r"\bconker_gpu_\w+(?=\()", TEXT.sub(" ", file.read_text(encoding="utf-8"))))
        header = TEXT.sub(" ", (ROOT / "port/rt64/inproc.h").read_text(encoding="utf-8"))
        declared = set(re.findall(r"\bconker_gpu_\w+(?=\()", header))
        self.assertIn("conker_gpu_task", used)
        self.assertLessEqual(used, declared)
        exports = set(re.findall(r"(?m)^    (conker_gpu_\w+)$", (ROOT / "port/rt64/gpu.def").read_text(encoding="utf-8")))
        self.assertEqual(exports, declared, "port/rt64/gpu.def")
        source = (ROOT / "port/src/play/gpu_win32.c").read_text(encoding="utf-8")
        loaded = re.search(r"#define EACH_FUNCTION\(DO\)((?:.*\\\n)*.*)", source)[1]
        self.assertEqual({"conker_gpu_" + word for word in re.findall(r"DO\((\w+)\)", loaded)}, declared, "gpu_win32.c, EACH_FUNCTION")
        forwarded = set(re.findall(r"(?m)^\w[\w *]*\b(conker_gpu_\w+)\(", source))
        self.assertEqual(forwarded, declared - {"conker_gpu_interface"}, "gpu_win32.c, the functions")

    def test_names(self):
        self.assertEqual(names("int a;\nstd::mt19937 far(2212);\nf(near, rad1);"), [(2, "far"), (3, "near"), (3, "rad1")])
        self.assertEqual(names('// far\n/* near\nfar */ int farther = 1\'000; // "\nputs("a \\" far"); char c = \'"\';\n'
                               '#include "far.h"\nint far;'), [(6, "far")])
        # In a raw string of C++, a quote does not end the string, and /* starts no comment.
        self.assertEqual(names('auto a = R"(" /* )"; int far;\nauto b = u8R"x(\nnear)" near)x"; int hyper;'),
                         [(1, "far"), (3, "hyper")])

    def test_added(self):
        patch = ("--- a/x.cpp\n+++ b/x.cpp\n@@ -1,2 +1,2 @@\n int near;\n-int far;\n+int hyper;\n"
                 "--- a/x.cmake\n+++ b/x.cmake\n@@ -0,0 +1 @@\n+interface\n")
        self.assertEqual(added(patch), [("b/x.cpp", "hyper")])
        # The end of the comment is an unchanged line.
        patch = "--- a/x.h\n+++ b/x.h\n@@ -1,2 +1,3 @@\n-/* old far\n+/* new far\n */\n+int far;\n"
        self.assertEqual(added(patch), [("b/x.h", "far")])


if __name__ == "__main__":
    unittest.main()
