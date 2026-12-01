#!/usr/bin/env python3
"""Tests of the committed-source checks of tools/accounting.py (ACCOUNTING.md, "Committed sources").

    python3 tools/test_accounting.py

They need no build and no ROM: each test writes a small conker/ tree and a link map into a temporary directory.
"""
import hashlib, subprocess, sys, tempfile, unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import accounting  # noqa: E402

MACRO_INC = (Path(__file__).resolve().parent.parent / "conker/include/macro.inc").read_text()
GOOD_S = '.include "macro.inc"\n\n.section .text, "ax"\n\n/* the ROM\'s bytes; # is fine here */\n' \
         'glabel func_debug_16008BC0\n    jr $ra  # return\n    nop\n'


class Tree:
    """A conker/ tree with a debug link map that links build/debug/src/<name>.s.o for each .s file given."""

    def __init__(self, case, files, macro_inc=MACRO_INC):
        tmp = tempfile.TemporaryDirectory()
        case.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)
        m = self.root / "conker"
        files = dict(files, **{"include/macro.inc": macro_inc})
        for rel, text in files.items():
            (m / rel).parent.mkdir(parents=True, exist_ok=True)
            (m / rel).write_text(text)
        (m / "build/debug").mkdir(parents=True)
        objs = [f"build/debug/{rel[:-2]}.s.o" for rel in files if rel.endswith(".s")]
        (m / "build/debug/conker.debug.map").write_text(
            "Discarded input sections\n\nLinker script and memory map\n\n" +
            "".join(f" .text          0x{0x16008BC0 + 0x10 * i:08x}       0x10 {o}\n" for i, o in enumerate(objs)))
        accounting.M, accounting.VERSION = m, "debug"

    def listing(self, rels):
        """A git ls-tree -r -z listing that commits the files `rels` with their current contents."""
        out = b""
        for rel in rels:
            data = (self.root / "conker" / rel).read_bytes()
            oid = hashlib.sha1(b"blob %d\0" % len(data) + data).hexdigest()
            out += f"100644 blob {oid}\tconker/{rel}".encode() + b"\0"
        p = self.root / "src.tree"
        p.write_bytes(out)
        return p

    def problems(self, committed=None):
        linked = accounting.linked_sources()
        out = accounting.asm_source_problems(linked)
        if committed is not None:
            out += accounting.uncommitted_sources(self.listing(committed), linked)
        return out


class CommittedSources(unittest.TestCase):
    def test_clean(self):
        t = Tree(self, {"src/f_debug.s": GOOD_S})
        self.assertEqual(t.problems(["src/f_debug.s", "include/macro.inc"]), [])

    def test_uncommitted_s(self):
        # the reproduction of the review of #119: a hasm entry whose .s splat writes during the build
        t = Tree(self, {"src/f_debug.s": GOOD_S})
        self.assertIn("is not a committed file", " ".join(t.problems(["include/macro.inc"])))

    def test_changed_after_commit(self):
        t = Tree(self, {"src/f_debug.s": GOOD_S})
        listing = t.listing(["src/f_debug.s", "include/macro.inc"])
        (t.root / "conker/src/f_debug.s").write_text(GOOD_S + "    nop\n")
        self.assertIn("not the committed blob",
                      " ".join(accounting.uncommitted_sources(listing, accounting.linked_sources())))

    def test_uncommitted_macro_inc(self):
        t = Tree(self, {"src/f_debug.s": GOOD_S})
        self.assertIn("include/macro.inc is not a committed file", " ".join(t.problems(["src/f_debug.s"])))

    def test_incbin(self):
        # the reproduction of the review of #120: a committed .s whose code is the ROM's bytes
        for line in ('.incbin "conker.debug.bin", 0x2510D0, 0xA0', '.INCBIN "conker.debug.bin"',
                     'nop; .incbin "x"', 'x: .Incbin "x"', '/* c */ .incbin "x"'):
            with self.subTest(line=line):
                t = Tree(self, {"src/f_debug.s": GOOD_S + line + "\n"})
                self.assertTrue(t.problems(), line)

    def test_include(self):
        for line in ('.include "src/f_debug.s.orig"', '.include "asm/debug/f.s"', '.INCLUDE "macro.inc" ; .incbin "x"',
                     'glabel "x: .include"'):
            with self.subTest(line=line):
                self.assertTrue(Tree(self, {"src/f_debug.s": GOOD_S + line + "\n"}).problems(), line)

    def test_macros(self):
        # a macro defined in the .s could join two arguments into a directive name
        for text in ('.macro m a b\n    .\\a\\b "x"\n.endm\nm inc bin\n', '.altmacro\n', '.irp d, x\n.endr\n',
                     ".byte '#; .incbin \"x\"\n"):
            with self.subTest(text=text):
                self.assertTrue(Tree(self, {"src/f_debug.s": GOOD_S + text}).problems(), text)

    def test_comments_hide_nothing_they_should_not(self):
        t = Tree(self, {"src/f_debug.s": GOOD_S + "# .incbin \"x\"\n/* .include \"y\"; it's */\n"})
        self.assertEqual(t.problems(), [])

    def test_macro_inc(self):
        for extra in ('.macro inc a b\n    .\\a\\b "x"\n.endm\n', '.include "other.inc"\n', '.altmacro\n'):
            with self.subTest(extra=extra):
                self.assertTrue(Tree(self, {"src/f_debug.s": GOOD_S}, MACRO_INC + extra).problems(), extra)

    def test_macro_inc_in_current_directory(self):
        t = Tree(self, {"src/f_debug.s": GOOD_S, "macro.inc": MACRO_INC})
        self.assertIn("conker/macro.inc exists", " ".join(t.problems()))

    def test_repository_sources(self):
        """Every committed .s and macro.inc of the repository passes the scan."""
        repo = Path(__file__).resolve().parent.parent
        files = subprocess.run(["git", "-C", str(repo), "ls-files", "conker/src/*.s"], capture_output=True,
                               text=True, check=True).stdout.split()
        self.assertTrue(files)
        accounting.M = repo / "conker"
        linked = {f"build/{f[len('conker/'):-2]}.s.o": f[len("conker/"):] for f in files}
        self.assertEqual(accounting.asm_source_problems(linked), [])


if __name__ == "__main__":
    unittest.main()
