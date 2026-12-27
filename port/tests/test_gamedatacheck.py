"""Tests of the game-data check (port/tools/gamedatacheck.py). The ROM and the bad files are made here,
from random bytes; none is committed."""
import base64
import hashlib
import random
import tempfile
import unittest
import unittest.mock
from pathlib import Path

import checkutil  # noqa: F401 (puts port/tools on the path)
import gamedatacheck as g

# Printable bytes, as game text would be, so that a copy in a test file is text and only the copy fails.
ROM = bytes(random.Random(64).choices(range(32, 127), k=1 << 16))


class Fixture:
    def __init__(self, files):
        self.dir = tempfile.TemporaryDirectory()
        self.root = Path(self.dir.name) / "port"
        for rel, data in files.items():
            (self.root / rel).parent.mkdir(parents=True, exist_ok=True)
            (self.root / rel).write_bytes(data if isinstance(data, bytes) else data.encode())

    def check(self, rom=None, allowed=None, window=32, stride=32):
        index = None
        if rom is not None:
            index = g.Index(window, stride)
            index.add("rom.z64", rom)
        return g.check(self.root, index, allowed)[1]

    def __enter__(self):
        return self

    def __exit__(self, *exc):
        self.dir.cleanup()


def table(data, per_line=16):
    return "\n".join(", ".join(f"0x{b:02X}" for b in data[i:i + per_line]) + "," for i in range(0, len(data), per_line))


class FileRules(unittest.TestCase):
    def test_clean_tree_passes(self):
        with Fixture({"src/a.c": "int a[4] = {1, 2, 3, 4};\n", "README.md": "# x\n"}) as f:
            self.assertEqual(f.check(), [])

    def test_blocked_types_fail(self):
        for name in ("baserom.us.z64", "x.v64", "assets.o2r", "tex.png", "song.wav", "a.bin"):
            with Fixture({name: "text"}) as f:
                self.assertTrue(f.check(), name)

    def test_binary_fails(self):
        with Fixture({"a.c": b"int a;\0\n"}) as f:
            self.assertTrue(any("binary" in x for x in f.check()))
        with Fixture({"a.txt": b"\xff\xfe\x00"}) as f:
            self.assertTrue(any("binary" in x for x in f.check()))

    def test_large_table_fails_small_table_passes(self):
        with Fixture({"t.c": "u8 t[] = {\n" + table(bytes(2048)) + "\n};\n"}) as f:
            self.assertTrue(any("data table" in x for x in f.check()))
        with Fixture({"t.c": "u8 t[] = {\n" + table(bytes(512)) + "\n};\n"}) as f:
            self.assertEqual(f.check(), [])

    def test_blob_fails(self):
        with Fixture({"b.txt": "x = '" + "QUJD" * 300 + "'\n"}) as f:
            self.assertTrue(any("hex or base64" in x for x in f.check()))

    def test_split_tables_count_for_the_whole_file(self):
        arrays = "".join(f"u8 t{k}[] = {{\n" + table(bytes(range(200)) * 5) + "\n};\n" for k in range(3))
        with Fixture({"t.c": arrays}) as f:
            self.assertTrue(any("data tables of 3000 numbers" in x for x in f.check()))

    def test_one_number_per_line_counts(self):
        with Fixture({"t.c": "u8 t[] = {\n" + "\n".join(f"{i % 256}," for i in range(1100)) + "\n};\n"}) as f:
            self.assertTrue(any("data tables" in x for x in f.check()))

    def test_wrapped_base64_and_hex_count_across_lines(self):
        data = bytes(random.Random(1).randbytes(3000))
        b64 = base64.b64encode(data).decode()
        hexed = data.hex()
        for text in ("\n".join(b64[i:i + 76] for i in range(0, len(b64), 76)),
                     "\n".join(hexed[i:i + 60] for i in range(0, len(hexed), 60)),
                     "\n".join(" ".join(hexed[j:j + 2] for j in range(i, i + 32, 2)) for i in range(0, 4000, 32))):
            with Fixture({"d.txt": text + "\n"}) as f:
                self.assertTrue(any("hex or base64" in x for x in f.check()), text[:20])

    def test_hashes_and_paths_in_text_do_not_count(self):
        text = "".join(f"commit {random.Random(i).randbytes(20).hex()} in conker/src/game/A/b{i}/c.c\n"
                       for i in range(60))
        with Fixture({"notes.md": text}) as f:
            self.assertEqual(f.check(), [])

    def test_oversized_file_fails(self):
        with Fixture({"big.md": "word " * (g.MAX_FILE_BYTES // 5 + 1)}) as f:
            self.assertTrue(any("bytes, more than" in x for x in f.check()))

    def test_raster_table_has_its_own_limit(self):
        # Rows of the raster table's form, over 512 KiB: the raster table passes, a second file fails.
        rows = "".join(f"case-{i}\t{i * 2654435761 % 2**64:016x}\t{i * 40503 % 2**64:016x}\t{i % 97}\texact\t-\n"
                       for i in range(g.MAX_FILE_BYTES // 40))
        self.assertGreater(len(rows), g.MAX_FILE_BYTES)
        self.assertLess(len(rows), g.FILE_BYTE_LIMITS["port/tests/raster_table.tsv"])
        with Fixture({"tests/raster_table.tsv": rows}) as f:
            self.assertEqual(f.check(), [])
        with Fixture({"tests/raster_table.tsv": rows, "tests/rect_table.tsv": rows}) as f:
            self.assertEqual([x for x in f.check() if "bytes, more than" in x],
                             [f"port/tests/rect_table.tsv: {len(rows)} bytes, more than {g.MAX_FILE_BYTES}. "
                              "A source file this large is data."])
        # Over its own limit of 2 MiB, the raster table fails too.
        self.assertEqual(g.FILE_BYTE_LIMITS["port/tests/raster_table.tsv"], 2 * 1024 * 1024)
        big = rows * 4
        self.assertGreater(len(big), g.FILE_BYTE_LIMITS["port/tests/raster_table.tsv"])
        with Fixture({"tests/raster_table.tsv": big}) as f:
            self.assertTrue(any(x.startswith("port/tests/raster_table.tsv:") and "bytes, more than 2097152" in x
                                for x in f.check()))

    def test_raster_case_source_has_its_own_byte_limit(self):
        # Only the two raster files have their own size limit; every other path keeps 512 KiB.
        self.assertEqual(set(g.FILE_BYTE_LIMITS), {"port/tests/raster_table.tsv", "port/tests/test_raster_table.c"})
        self.assertEqual(g.FILE_BYTE_LIMITS["port/tests/test_raster_table.c"], 1024 * 1024)
        line = "/* a case builder comment line of plain words, about sixty four bytes */\n"
        src = line * (g.MAX_FILE_BYTES // len(line) + 100)
        self.assertGreater(len(src), g.MAX_FILE_BYTES)
        self.assertLess(len(src), g.FILE_BYTE_LIMITS["port/tests/test_raster_table.c"])
        with Fixture({"tests/test_raster_table.c": src}) as f:
            self.assertEqual(f.check(), [])
        for rel in ("tests/test_rect_table.c", "tests/test_other_table.c", "test_raster_table.c",
                    "src/test_raster_table.c", "tests/sub/test_raster_table.c", "tests/test_raster_table.h",
                    "src/tests/test_raster_table.c", "x/port/tests/test_raster_table.c"):
            with Fixture({rel: src}) as f:
                self.assertEqual([x for x in f.check() if "bytes, more than" in x],
                                 [f"port/{rel}: {len(src)} bytes, more than {g.MAX_FILE_BYTES}. "
                                  "A source file this large is data."], rel)
        # Over its own limit of 1 MiB, the case source fails too.
        big = src * 2
        self.assertGreater(len(big), g.FILE_BYTE_LIMITS["port/tests/test_raster_table.c"])
        with Fixture({"tests/test_raster_table.c": big}) as f:
            self.assertEqual([x for x in f.check() if "bytes, more than" in x],
                             [f"port/tests/test_raster_table.c: {len(big)} bytes, more than 1048576. "
                              "A source file this large is data."])

    def test_raster_table_still_gets_the_other_tests(self):
        # Under its own limit, the raster table still gets the number, blob and ROM-copy tests.
        with Fixture({"tests/raster_table.tsv": table(bytes(2048)) + "\n"}) as f:
            self.assertTrue(any("data tables of" in x for x in f.check()))
        dump = "\n".join(" ".join(f"{b:02x}" for b in random.Random(i).randbytes(16)) for i in range(200))
        with Fixture({"tests/raster_table.tsv": dump + "\n"}) as f:
            self.assertTrue(any("hex or base64" in x for x in f.check()))
        with Fixture({"tests/raster_table.tsv": b"case\t" + ROM[1000:1063] + b"\n"}) as f:
            self.assertTrue(any(x.startswith("port/tests/raster_table.tsv: bytes 5..68 are 63 bytes of rom.z64")
                                for x in f.check(ROM)))

    def test_case_sources_have_their_own_number_limit(self):
        # 1,122 numbers, one on each line: the two case sources pass, every other path fails at 1024.
        self.assertEqual(set(g.FILE_NUMBER_LIMITS), {"port/tests/test_raster_table.c", "port/tests/test_rect_table.c"})
        def numbers(n):
            return "u8 t[] = {\n" + "\n".join(f"{i % 256}," for i in range(n)) + "\n};\n"
        # The raster limit is higher than the rect limit.
        self.assertEqual(g.FILE_NUMBER_LIMITS["port/tests/test_raster_table.c"], 4608)
        self.assertEqual(g.FILE_NUMBER_LIMITS["port/tests/test_rect_table.c"], 4096)
        for rel in ("tests/test_raster_table.c", "tests/test_rect_table.c"):
            with Fixture({rel: numbers(1122)}) as f:
                self.assertEqual(f.check(), [], rel)
        others = ("tests/test_other_table.c", "test_raster_table.c", "src/test_raster_table.c",
                  "tests/sub/test_raster_table.c", "tests/xtest_raster_table.c", "tests/test_raster_table.c2",
                  "tests/test_raster_table.h", "tests/test_raster_table.cc", "tests/test_rect_table.c.orig",
                  "src/tests/test_raster_table.c", "x/port/tests/test_rect_table.c")
        for rel in others:
            with Fixture({rel: numbers(1122)}) as f:
                self.assertEqual(f.check(), [f"port/{rel}: data tables of 1122 numbers in all (the limit is 1024)."],
                                 rel)
        # Over its own limit, a case source fails too, and its limit passes.
        with Fixture({"tests/test_raster_table.c": numbers(4609)}) as f:
            self.assertEqual(f.check(), ["port/tests/test_raster_table.c: data tables of 4609 numbers in all "
                                         "(the limit is 4608)."])
        with Fixture({"tests/test_raster_table.c": numbers(4608)}) as f:
            self.assertEqual(f.check(), [])
        with Fixture({"tests/test_rect_table.c": numbers(4097)}) as f:
            self.assertEqual(f.check(), ["port/tests/test_rect_table.c: data tables of 4097 numbers in all "
                                         "(the limit is 4096)."])
        with Fixture({"tests/test_rect_table.c": numbers(4096)}) as f:
            self.assertEqual(f.check(), [])

    def test_case_sources_have_two_limits(self):
        # The data-line limit stays, and a second limit holds the wider count.
        # The values are invented, not game words.
        self.assertEqual(set(g.FILE_WORD_LIMITS), {"port/tests/test_raster_table.c", "port/tests/test_rect_table.c"})
        self.assertEqual(g.FILE_WORD_LIMITS["port/tests/test_raster_table.c"], 10445)
        self.assertEqual(g.FILE_WORD_LIMITS["port/tests/test_rect_table.c"], 4131)
        def source(table, words):
            return ("u8 t[] = {\n" + "\n".join(f"{i % 256}," for i in range(table)) + "\n};\n" +
                    "\n".join(f"    k->w = {0x1a2b3c00 + i % 256:#x};" for i in range(words)) + "\n")
        # Words on other lines alone can fail the wider limit while the data lines stay under theirs.
        for rel, table, limit in (("tests/test_raster_table.c", 4000, 10445), ("tests/test_rect_table.c", 3000, 4131)):
            with Fixture({rel: source(table, limit - table)}) as f:
                self.assertEqual(f.check(), [], rel)
            with Fixture({rel: source(table, limit - table + 1)}) as f:
                self.assertEqual(f.check(), [f"port/{rel}: {limit + 1} numbers and words in all: data tables of "
                                             f"{table} and {limit - table + 1} word literals on other lines (the "
                                             f"limit is {limit})."], rel)
        # The data lines alone still have their own limit, under the wider one: 4,609 fails, 4,608 passes.
        with Fixture({"tests/test_raster_table.c": source(4609, 0)}) as f:
            self.assertEqual(f.check(), ["port/tests/test_raster_table.c: data tables of 4609 numbers in all "
                                         "(the limit is 4608)."])
        with Fixture({"tests/test_raster_table.c": source(4608, 100)}) as f:
            self.assertEqual(f.check(), [])
        # Every other file keeps the count of data lines only.
        for rel in ("tests/test_other_table.c", "src/test_raster_table.c"):
            with Fixture({rel: source(0, 5000)}) as f:
                self.assertEqual(f.check(), [], rel)

    def test_word_literals(self):
        # The values are invented, not game words.
        words = [
            "    k->primitive = 0xa1b2c3d4;",                               # an assignment
            '    {0x0a1b2c, 0x1a2b3c4d, 0x2b3c4d, 0x3c4d5e6f, "x", 0, 1},',  # a row with a string: 4
            "    Case *k = add(name, 0x0b1c2d, 0x4d5e6f70, RGBA16);",       # a call: 2
            "    k->shade = 0x80808000 | (v >> 24);",                       # an operand
            "    k->z = 123456; k->d = 300;",                               # decimals of 256 or more: 2
            "    enum { ONE = 0x0c1d2e };",                                 # an enum
            "    uint32_t m = (uint32_t)0xf1e2d3c4u;",                      # a cast and a suffix
            "    s = 0x100; t = 0x0100; u = 0x000001a2;",                   # by value, whatever the padding: 3
            "    /* 0x1a2b3c4d in a comment */ x = 1; // 0x2b3c4d5e",       # comments: 2
            "    0x11, 0x22, /* 3a4b5c6d on a data line */",                # the comment of a data line
            "/* the row 1a2b3c 0a1b2c3d, as the notes write it",            # bare words in a comment: 2
            "   0x5e6f7081 inside a block */",                              # a block comment
        ]
        self.assertEqual(len(g.word_literals("\n".join(words))), 21)
        # Not words: a value under 256 (padded or not), strings and char literals, floats, bare words of 4 digits
        # or fewer, and bare words without a decimal digit (English words such as "faced").
        quiet = [
            "    x = y & 0xff; z = 255; w = 0x0; p = 0x000000ff; q = 0x00000000;",
            '    puts("0x3c4d5e6f 0x4d5e6f70"); c = \'"\';',
            "    double d = 1048576.0 * 2.5e10;",
            "    /* faced a decade, 1a2b, 0xff, 0x000000fe */",
        ]
        self.assertEqual(g.word_literals("\n".join(quiet)), [])
        # A `//` or `/*` inside a string does not start a comment, so the words after it count as code.
        self.assertEqual(g.word_literals('    s = "//"; t = 0x7a8b9cad;\n    u = "/*"; v = 0x8b9cadbe; w = "*/";'),
                         ["0x7a8b9cad", "0x8b9cadbe"])
        # A word of a data line counts once, as a byte token, and not again as a word literal.
        self.assertEqual(g.word_literals("    0x1a2b3c4d, 0x2b3c4d5e,\n    0x3c4d5e6f, 0x4d5e6f70,"), [])
        # A value of PORT_WORDS does not count, in code or in a comment.
        self.assertTrue(g.PORT_WORDS)
        pattern = min(g.PORT_WORDS)
        self.assertEqual(g.word_literals(f"    seed = {pattern:#010x}; k = 0x1a2b3c4d; /* {pattern:08x} */"),
                         ["0x1a2b3c4d"])

    def test_word_count_does_not_depend_on_the_form(self):
        # The same words in assignments, a row with a name, a call, a counted table, a comment, and with or
        # without padding give the same count.
        words = ["0x1a2b3c4d", "0x2b3c4d5e", "0x3c4d", "0x4d5"]
        padded = ["0x1a2b3c4d", "0x2b3c4d5e", "0x00003c4d", "0x000004d5"]
        forms = [
            "\n".join(f"    k->w[{i}] = {w};" for i, w in enumerate(words)),
            '    {"name", ' + ", ".join(words) + "},",
            "    k = add(name, " + ", ".join(padded) + ");",
            "static const uint32_t t[] = {\n    " + ", ".join(words) + ",\n};",
            "    /* the words " + " ".join(padded) + " */ k = 1;",
            "    /* the words 1a2b3c4d 2b3c4d5e 00003c4d 000004d5 */ k = 1;",
        ]
        counts = [sum(g.token_count(r) for r in g.data_runs(form)) + len(g.word_literals(form)) for form in forms]
        self.assertEqual(counts, [4] * len(forms))

    def test_case_sources_still_get_the_other_tests(self):
        # Under their own number limit, the case sources still get the blob and ROM-copy tests.
        for rel in ("tests/test_raster_table.c", "tests/test_rect_table.c"):
            with Fixture({rel: "x = '" + "QUJD" * 300 + "'\n"}) as f:
                self.assertTrue(any(x.startswith(f"port/{rel}:") and "hex or base64" in x for x in f.check()), rel)
            with Fixture({rel: b"/* " + ROM[1000:1063] + b" */\n"}) as f:
                self.assertTrue(any(x.startswith(f"port/{rel}: bytes 3..66 are 63 bytes of rom.z64")
                                    for x in f.check(ROM)), rel)


class OwnerArt(unittest.TestCase):
    """The project's own artwork (port/package/icon/README.md): files pinned by path and SHA-256 skip the file tests, and
    their bytes still get the copy check."""
    ART = bytes(random.Random(7).randrange(256) for _ in range(4096)) + b"\0"  # binary, as an image is

    def check(self, files, pins, rom=None):
        with unittest.mock.patch.object(g, "OWNER_ART", pins), Fixture(files) as f:
            return f.check(rom)

    def test_a_pinned_file_passes(self):
        pins = {"port/package/icon/a.png": hashlib.sha256(self.ART).hexdigest()}
        self.assertEqual(self.check({"package/icon/a.png": self.ART}, pins), [])
        self.assertEqual(self.check({"package/icon/a.png": self.ART}, pins, ROM), [])

    def test_other_bytes_fail(self):
        pinned, other = hashlib.sha256(self.ART).hexdigest(), self.ART[:-1] + b"\1"
        self.assertEqual(self.check({"package/icon/a.png": other}, {"port/package/icon/a.png": pinned}),
                         [f"port/package/icon/a.png: not the pinned file (SHA-256 "
                          f"{hashlib.sha256(other).hexdigest()}, pinned {pinned})."])

    def test_the_same_bytes_elsewhere_fail(self):
        pins = {"port/package/icon/a.png": hashlib.sha256(self.ART).hexdigest()}
        failures = self.check({"package/icon/a.png": self.ART, "package/icon/b.png": self.ART,
                               "package/icon/a.ico": self.ART}, pins)
        self.assertEqual(failures, ["port/package/icon/a.ico: a binary file (it holds a NUL byte).",
                                    "port/package/icon/b.png: a .png file. ROMs, archives, objects and assets never go "
                                    "into the repository."])

    def test_a_pinned_file_still_gets_the_copy_check(self):
        art = self.ART + ROM[1000:1063]
        pins = {"port/package/icon/a.ico": hashlib.sha256(art).hexdigest()}
        self.assertEqual(self.check({"package/icon/a.ico": art}, pins), [])
        failures = self.check({"package/icon/a.ico": art}, pins, ROM)
        self.assertEqual(len(failures), 1)
        self.assertRegex(failures[0], r"^port/package/icon/a\.ico: bytes 4097\.\.4160 are 63 bytes of rom\.z64 ")

    def test_the_pins_are_the_files_of_the_readme(self):
        icon = g.PORT / "package/icon"
        listed = {f"port/package/icon/{name}": digest
                  for digest, name in (line.split() for line in (icon / "README.md").read_text().splitlines()
                                       if len(line.split()) == 2 and len(line.split()[0]) == 64)}
        self.assertEqual(g.OWNER_ART, listed)
        for rel, digest in g.OWNER_ART.items():
            self.assertEqual(hashlib.sha256((g.PORT.parent / rel).read_bytes()).hexdigest(), digest, rel)


class RomCopies(unittest.TestCase):
    def test_copied_run_fails(self):
        with Fixture({"a.c": b"/* " + ROM[1000:1063] + b" */\n"}) as f:
            self.assertTrue(any("63 bytes of rom.z64 at offset 0x3e8" in x for x in f.check(ROM)))

    def test_short_run_is_below_the_guarantee(self):
        # 40 bytes at an offset that holds no whole window: not found (the documented limit)
        with Fixture({"a.c": b"/* " + ROM[1001:1041] + b" */\n"}) as f:
            self.assertEqual(f.check(ROM), [])

    def test_table_of_rom_bytes_fails(self):
        with Fixture({"t.c": "u8 t[] = {\n" + table(ROM[4096:4096 + 128]) + "\n};\n"}) as f:
            self.assertTrue(any("number table" in x for x in f.check(ROM)))

    def test_table_of_big_endian_words_fails(self):
        words = [int.from_bytes(ROM[i:i + 4], "big") for i in range(8192, 8192 + 128, 4)]
        text = "u32 t[] = {\n" + "\n".join(", ".join(f"0x{w:08X}" for w in words[i:i + 4]) + ","
                                          for i in range(0, len(words), 4)) + "\n};\n"
        with Fixture({"t.c": text}) as f:
            self.assertTrue(any("number table" in x for x in f.check(ROM)))

    def test_escaped_string_fails(self):
        text = 'char s[] = "' + "".join(f"\\x{b:02X}" for b in ROM[3000:3256]) + '";\n'
        with Fixture({"s.c": text}) as f:
            self.assertTrue(any("string literals hold 256 bytes" in x for x in f.check(ROM)))

    def test_backslash_x_without_hex_digits(self):
        # A Windows path in a Python raw string: an earlier check read "\\x" with no digit as int(""), and stopped
        # with a ValueError. It is the letter x, and the escaped bytes around it are still found.
        self.assertEqual(g.string_bytes('s = r"C:\\Program\\x"\n'), b"C:Programx")
        text = 'char s[] = "\\x' + "".join(f"\\x{b:02X}" for b in ROM[3000:3256]) + '";\n'
        with Fixture({"s.c": text}) as f:
            self.assertTrue(any("string literals hold" in x for x in f.check(ROM)))

    def test_one_number_per_line_table_fails(self):
        with Fixture({"t.c": "u8 t[] = {\n" + "\n".join(f"0x{b:02X}," for b in ROM[5000:5256]) + "\n};\n"}) as f:
            self.assertTrue(any("number table" in x for x in f.check(ROM)))

    def test_table_with_a_wide_value_fails(self):
        text = "u16 t[] = {\n" + table(ROM[6000:6256]) + "\n300, 4,\n};\n"
        with Fixture({"t.c": text}) as f:
            self.assertTrue(any("number table holds 256 bytes" in x for x in f.check(ROM)))

    def test_little_endian_words_fail(self):
        words = [int.from_bytes(ROM[i:i + 4], "little") for i in range(7000, 7256, 4)]
        text = "u32 t[] = {\n" + "\n".join(", ".join(f"0x{w:08X}" for w in words[i:i + 4]) + ","
                                          for i in range(0, len(words), 4)) + "\n};\n"
        with Fixture({"t.c": text}) as f:
            self.assertTrue(any("number table" in x for x in f.check(ROM)))

    def test_hex_and_base64_of_rom_bytes_fail(self):
        run = ROM[9000:9300]
        b64 = base64.b64encode(run).decode()
        for text in ("\n".join(b64[i:i + 76] for i in range(0, len(b64), 76)),
                     "\n".join(run.hex()[i:i + 60] for i in range(0, 600, 60))):
            with Fixture({"d.txt": text + "\n"}) as f:
                self.assertTrue(any("hex or base64 text holds" in x for x in f.check(ROM)), text[:10])

    def test_char_literal_table_fails(self):
        # {'\xNN', ...}, 16 to a line; printable bytes as plain char literals too
        run = ROM[10000:10400]
        lit = lambda b: f"'{chr(b)}'" if chr(b) not in "'\\" else f"'\\x{b:02x}'"
        for text in ("\n".join(", ".join(f"'\\x{b:02x}'" for b in run[i:i + 16]) + "," for i in range(0, 400, 16)),
                     "char t[] = {" + ", ".join(lit(b) for b in run) + "};"):
            with Fixture({"t.c": text + "\n"}) as f:
                self.assertTrue(any("its byte tokens hold 400 bytes" in x for x in f.check(ROM)), text[:20])
        big = "\n".join(", ".join(f"'\\x{b:02x}'" for b in ROM[i:i + 16]) + "," for i in range(0, 1040, 16))
        with Fixture({"t.c": big + "\n"}) as f:
            self.assertTrue(any("data tables of 1040 numbers" in x for x in f.check()))

    def test_spaced_hex_in_strings_fails(self):
        # "8a 3c ...", 32 bytes to a line
        run = ROM[11000:11320]
        text = "\n".join('"' + " ".join(f"{b:02x}" for b in run[i:i + 32]) + '",' for i in range(0, 320, 32))
        with Fixture({"h.c": text + "\n"}) as f:
            self.assertTrue(any("its hex words hold 320 bytes" in x for x in f.check(ROM)))
        rows = "\n".join(f'/* {i:02d} */ "' + " ".join(f"{b:02x}" for b in run[i:i + 32]) + '",' for i in range(0, 320, 32))
        with Fixture({"h.c": rows + "\n"}) as f:
            self.assertTrue(any("hex words outside comments hold 320 bytes" in x for x in f.check(ROM)))
        big = "\n".join('"' + " ".join(f"{b:02x}" for b in ROM[i:i + 32]) + '",' for i in range(0, 1056, 32))
        with Fixture({"h.c": big + "\n"}) as f:
            self.assertTrue(any("data tables of 1056 numbers" in x for x in f.check()))

    def test_byte_tokens_with_any_separator_and_comments_between_rows_fail(self):
        run = ROM[12000:12256]
        rows = ["/* row 0x%02x */ " % i + " | ".join(str(b) for b in run[i:i + 16]) for i in range(0, 256, 16)]
        with Fixture({"t.c": "\n".join(rows) + "\n"}) as f:
            self.assertTrue(any("number table holds 256 bytes" in x for x in f.check(ROM)))
        # not data lines (words between the rows), so only the byte tokens outside comments find it
        rows = ["x(); /* row 0x%02x */ " % i + " ; ".join(str(b) for b in run[i:i + 16]) for i in range(0, 256, 16)]
        with Fixture({"t.c": "\n".join(rows) + "\n"}) as f:
            self.assertTrue(any("outside comments hold" in x for x in f.check(ROM)))

    def test_fill_and_paths_do_not_match(self):
        rom = bytes(256) + b"game/Effects/Example/example.c" * 4 + ROM[:256]
        with Fixture({"a.c": "/* " + "game/Effects/Example/example.c" * 4 + " */\n"}) as f:
            self.assertEqual(f.check(rom), [])

    def test_allow_row_exempts_its_copy_and_a_stale_row_fails(self):
        run = ROM[2000:2100]
        with Fixture({"a.c": b"/* " + run + b" */\n"}) as f:
            digest = hashlib.sha1(run).hexdigest()
            self.assertEqual(f.check(ROM, {("port/a.c", digest): False}), [])
            self.assertTrue(any("matches no copy" in x for x in f.check(ROM, {("port/a.c", "0" * 40): False})))

    def test_byte_swapped_rom_is_normalized(self):
        rom = b"\x80\x37\x12\x40" + ROM[4:]
        with tempfile.TemporaryDirectory() as d:
            v64 = bytearray(rom)
            v64[0::2], v64[1::2] = rom[1::2], rom[0::2]
            n64 = bytearray(rom)
            for i in range(4):
                n64[i::4] = rom[3 - i::4]
            for name, data in (("a.v64", v64), ("a.n64", n64), ("a.z64", rom)):
                (Path(d) / name).write_bytes(bytes(data))
                self.assertEqual(g.rom_bytes(Path(d) / name), rom, name)


if __name__ == "__main__":
    unittest.main()
