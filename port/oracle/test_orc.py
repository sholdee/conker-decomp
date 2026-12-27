#!/usr/bin/env python3
"""Unit tests of the recording format (orc.py), the reader (dump.py) and the call-site scan (oracle.py).
Synthetic data only: no ROM, no emulator. Run: python3 port/oracle/test_orc.py"""
import os
import struct
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import orc  # noqa: E402
from oracle import branch_target, find_sites, nm_symbols, symbol_diff  # noqa: E402

TYPES = [orc.TYPES[t] for t in ("s32", "f32", "u8", "s8", "u16")]
SITES = orc.site_entry("game/X/x.c", "f", 0, (1 << 16) | 98) + \
    orc.site_entry("game/Os/ContInit/continit.c", "osContInit", 0, (2 << 16) | 71)


def f32(x):
    return struct.unpack("<I", struct.pack("<f", x))[0]


def sample():
    header = {"status": 0, "scenario": 1, "level": 4, "spawn": 0, "frames_requested": 3, "frames_run": 3,
              "input_crc": 0x1234, "state_crc": 0xCAFEF00D, "emu_mode": 2, "build_commit0": 0x80E01B31,
              "site_count": 2, "save_type": 1, "rom_crc": 0xC405D609}
    records = [
        (orc.SITES, 0, list(SITES)),
        (orc.MSG, 3, [1, 2]),
        (orc.PADS, 3, [0x80000000 | (0x7F << 8) | 0x81, 0, 0, 0, 0x08080800]),
        (orc.TICKS, 3, [2]),
        (orc.COUNT, 3, [0, 0x9BFA408E]),
        (orc.TIME, 3, [1, 0, 0x01234567]),
        (orc.VALUE, 3, [1, 5]),
        (orc.DATA, 3, [8, 6, 6, 0x41424344, 0x45460000]),
        (orc.TICKW, 0x14, [2, 1]),
        (orc.STATE, 3, [0, 0, 1, 0xFFFFFFFE, f32(1.5), 200, 0x80, 0xFFFF, 0]),
        (orc.STATE, 3, [1, 1, 0, 2, f32(-0.25), 0, 0, 0, 0x10]),
        (orc.END, 0, [3, 0]),
    ]
    return header, TYPES, records


def corrupt(data, word, value):
    """data with the 32-bit word at index word replaced."""
    b = bytearray(data)
    struct.pack_into("<I", b, 4 * word, value)
    return bytes(b)


class FormatTest(unittest.TestCase):
    def test_round_trip(self):
        header, types, records = sample()
        data = orc.encode(header, types, records)
        h, t, r = orc.decode(data)
        self.assertEqual(t, types)
        self.assertEqual(r, records)
        for k, v in header.items():
            self.assertEqual(h[k], v)
        self.assertEqual(h["magic"], orc.MAGIC)
        self.assertEqual(data[:4], b"ORC1")
        self.assertEqual(h["header_words"], orc.FIXED_WORDS + len(types))
        self.assertEqual(h["record_count"], len(records))
        self.assertEqual(orc.encode(h, t, r), data)  # a decoded file encodes to the same bytes

    def test_layout(self):
        """The first record starts right after the type codes, and its header word packs kind, length, thread."""
        header, types, records = sample()
        data = orc.encode(header, types, records)
        first = struct.unpack_from("<I", data, 4 * (orc.FIXED_WORDS + len(types)))[0]
        self.assertEqual(first, orc.SITES | (8 << 8))

    def test_values(self):
        """The game writes an entry's bytes zero-extended; the reader gives them their type's sign."""
        self.assertEqual(orc.decode_value(orc.TYPES["s32"], 0xFFFFFFFE), -2)
        self.assertEqual(orc.decode_value(orc.TYPES["s8"], 0x80), -128)
        self.assertEqual(orc.decode_value(orc.TYPES["s8"], 0x7F), 127)
        self.assertEqual(orc.decode_value(orc.TYPES["s16"], 0xFFFF), -1)
        self.assertEqual(orc.decode_value(orc.TYPES["u16"], 0xFFFF), 0xFFFF)
        self.assertEqual(orc.decode_value(orc.TYPES["f32"], f32(1.5)), 1.5)

    def test_bad_magic(self):
        data = orc.encode(*sample())
        with self.assertRaisesRegex(orc.FormatError, "magic"):
            orc.decode(corrupt(data, 0, 0x12345678))

    def test_bad_version(self):
        data = orc.encode(*sample())
        with self.assertRaisesRegex(orc.FormatError, "version"):
            orc.decode(corrupt(data, 1, orc.VERSION + 1))

    def test_header_words(self):
        data = orc.encode(*sample())
        with self.assertRaisesRegex(orc.FormatError, "header_words"):
            orc.decode(corrupt(data, orc.HEADER_FIELDS.index("header_words"), orc.FIXED_WORDS + 4))

    def test_record_count(self):
        header, types, records = sample()
        data = orc.encode(header, types, records)
        with self.assertRaisesRegex(orc.FormatError, "records, the header says"):
            orc.decode(corrupt(data, orc.HEADER_FIELDS.index("record_count"), len(records) + 1))

    def test_truncated(self):
        header, types, records = sample()
        data = orc.encode(header, types, records)
        for cut in (4, 8, len(data) // 2):
            with self.assertRaises(orc.FormatError):
                orc.decode(data[:-cut])

    def test_end_missing(self):
        header, types, records = sample()
        with self.assertRaisesRegex(orc.FormatError, "END is missing"):
            orc.decode(orc.encode(header, types, records[:-1]))

    def test_end_misplaced(self):
        header, types, records = sample()
        moved = records[:3] + [records[-1]] + records[3:-1]
        with self.assertRaisesRegex(orc.FormatError, "END is missing or not the last"):
            orc.decode(orc.encode(header, types, moved))
        with self.assertRaisesRegex(orc.FormatError, "END is missing or not the last"):
            orc.decode(orc.encode(header, types, records + [records[-1]]))

    def test_end_status(self):
        header, types, records = sample()
        records[-1] = (orc.END, 0, [3, 1])  # END says ring overflow, the header says complete
        with self.assertRaisesRegex(orc.FormatError, "END status"):
            orc.decode(orc.encode(header, types, records))

    def test_unknown_kind(self):
        header, types, records = sample()
        data = orc.encode(header, types, records)
        at = orc.FIXED_WORDS + len(types) + 1 + len(SITES)  # the header word of the MSG record
        with self.assertRaisesRegex(orc.FormatError, "unknown record kind 77"):
            orc.decode(corrupt(data, at, 77 | (2 << 8) | (3 << 24)))
        with self.assertRaises(orc.FormatError):
            orc.encode(header, types, [(77, 3, [])])

    def test_wrong_length(self):
        header, types, records = sample()
        with self.assertRaises(orc.FormatError):
            orc.encode(header, types, [(orc.STATE, 3, [0, 0, 1])])  # too short for 5 entries
        with self.assertRaises(orc.FormatError):
            orc.encode(header, types, [(orc.DATA, 3, [8, 6, 6, 0])])  # 6 bytes need 2 words

    def test_site_outside_table(self):
        header, types, records = sample()
        records[4] = (orc.COUNT, 3, [2, 0])
        with self.assertRaisesRegex(orc.FormatError, "site 2 of 2"):
            orc.decode(orc.encode(header, types, records))

    def test_incomplete(self):
        """status != 0 or drops != 0: the strict reader refuses, allow_incomplete reads."""
        header, types, records = sample()
        header["status"] = 1
        records[-1] = (orc.END, 0, [3, 1])
        data = orc.encode(header, types, records)
        with self.assertRaisesRegex(orc.FormatError, "incomplete recording: status 1"):
            orc.decode(data)
        self.assertEqual(orc.decode(data, allow_incomplete=True)[0]["status"], 1)
        header, types, records = sample()
        header["drops"] = 3
        data = orc.encode(header, types, records)
        with self.assertRaisesRegex(orc.FormatError, "dropped 3 records"):
            orc.decode(data)
        self.assertEqual(orc.decode(data, allow_incomplete=True)[0]["drops"], 3)

    def test_unknown_type(self):
        """A state type code that the reader does not know: refused, even with allow_incomplete, and by dump.py."""
        header, types, records = sample()
        data = orc.encode(header, types, records)
        bad = corrupt(data, orc.FIXED_WORDS + 2, 9)  # entry 2: u8 -> 9
        for allow in (False, True):
            with self.assertRaisesRegex(orc.FormatError, "unknown state type code 9 \\(entry 2\\)"):
                orc.decode(bad, allow_incomplete=allow)
        self.assertRaises(orc.FormatError, orc.decode, corrupt(data, orc.FIXED_WORDS, 0))
        with tempfile.TemporaryDirectory() as d:
            path = os.path.join(d, "t.orc")
            Path(path).write_bytes(bad)
            res = subprocess.run([sys.executable, str(HERE / "dump.py"), "--incomplete", path], capture_output=True,
                                 text=True)
            self.assertNotEqual(res.returncode, 0)
            self.assertIn("unknown state type code 9", res.stderr)

    def test_input_thread(self):
        """An input record of a thread other than the main thread: refused, even with allow_incomplete, and by
        dump.py and its replay check. The scheduler's TICKW (thread 0x14) and the host's records are not input."""
        header, types, records = sample()
        for k in (1, 2, 4, 5, 6, 7):  # MSG, PADS, COUNT, TIME, VALUE, DATA
            bad = list(records)
            kind, _, payload = bad[k]
            bad[k] = (kind, 4, payload)
            data = orc.encode(header, types, bad)
            for allow in (False, True):
                with self.assertRaisesRegex(orc.FormatError, "%s record of thread 4" % orc.KINDS[kind][0]):
                    orc.decode(data, allow_incomplete=allow)
        self.assertEqual(records[8][:2], (orc.TICKW, 0x14))
        orc.decode(orc.encode(header, types, records))
        with tempfile.TemporaryDirectory() as d:
            a, b = os.path.join(d, "a.orc"), os.path.join(d, "b.orc")
            orc.write(a, header, types, records)
            orc.write(b, header, types, bad)
            run = [sys.executable, str(HERE / "dump.py")]
            for args in ([b], ["--incomplete", b], ["--replay-check", a, b], ["--replay-check", b, a]):
                res = subprocess.run(run + args, capture_output=True, text=True)
                self.assertNotEqual(res.returncode, 0, args)
                self.assertIn("record of thread 4", res.stderr)

    def test_alloc_failures(self):
        """A failed heap or sound-state allocation: the strict reader refuses, allow_incomplete reads."""
        for field in ("heap_alloc_failures", "sound_alloc_failures"):
            header, types, records = sample()
            header[field] = 2
            data = orc.encode(header, types, records)
            with self.assertRaisesRegex(orc.FormatError, "allocations failed"):
                orc.decode(data)
            self.assertEqual(orc.decode(data, allow_incomplete=True)[0][field], 2)
        self.assertEqual(orc.HEADER_FIELDS.index("code_crc"), 35)
        self.assertEqual(orc.HEADER_FIELDS.index("sound_alloc_failures"), 37)

    def test_stream(self):
        """The ring's words (as orarun.py drains them) split into the same records."""
        _, types, records = sample()
        words = []
        for kind, thread, payload in records[1:-1]:
            words.append(kind | (len(payload) << 8) | (thread << 24))
            words.extend(payload)
        self.assertEqual(orc.split_stream(words, len(types)), records[1:-1])
        with self.assertRaises(orc.FormatError):
            orc.split_stream(words[:-1], len(types))

    def test_input_words(self):
        """The replay input: the main thread's input records in order, each site index back to its build code."""
        _, _, records = sample()
        w = orc.input_words(records)
        self.assertEqual(w[:3], [orc.MSG | (2 << 8) | (3 << 24), 1, 2])
        count = w.index(orc.COUNT | (2 << 8) | (3 << 24))
        self.assertEqual(w[count + 1:count + 3], [(1 << 16) | 98, 0x9BFA408E])
        kinds = []
        i = 0
        while i < len(w):
            kinds.append(w[i] & 0xFF)
            i += 1 + (w[i] >> 8 & 0xFFFF)
        self.assertEqual(kinds, [orc.MSG, orc.PADS, orc.COUNT, orc.TIME, orc.VALUE, orc.DATA])

    def test_dump(self):
        """dump.py prints every record, --diff names the state entry that differs and refuses two builds, and a
        replay of the same records passes --replay-check."""
        header, types, records = sample()
        with tempfile.TemporaryDirectory() as d:
            a, b, c, r = (os.path.join(d, x + ".orc") for x in "abcr")
            orc.write(a, header, types, records)
            changed = list(records)
            changed[10] = (orc.STATE, 3, [1, 1, 0, 3, f32(-0.25), 0, 0, 0, 0x10])
            orc.write(b, header, types, changed)
            run = [sys.executable, str(HERE / "dump.py"), "--src", d]
            out = subprocess.run(run + [a], capture_output=True, text=True, check=True).stdout
            self.assertEqual(len(out.splitlines()), 5 + len(records))  # 5 lines of header
            self.assertIn("#1=1.5", out)
            self.assertIn("#3=-128", out)
            self.assertIn("#4=-", out)  # invalid (mask bit 4 set)
            self.assertIn("mp3_popMessage = 6, 6 bytes 4142434445460000", out)
            res = subprocess.run(run + ["--diff", a, b], capture_output=True, text=True)
            self.assertEqual(res.returncode, 1)
            self.assertIn("#0: 2 / 3", res.stdout)
            res = subprocess.run(run + ["--diff", a, a], capture_output=True, text=True)
            self.assertEqual((res.returncode, res.stdout.strip()), (0, "no difference"))
            orc.write(c, dict(header, rom_crc=1), types, records)
            res = subprocess.run(run + ["--diff", a, c], capture_output=True, text=True)
            self.assertEqual(res.returncode, 1)
            self.assertIn("different builds (rom_crc)", res.stderr)
            # a replay: the same main-thread records, another rendered frame and other scheduler records
            import zlib
            rep = [x for x in records if x[0] != orc.TICKW]
            rep[8] = (orc.STATE, 3, [0, 7, 1, 0xFFFFFFFE, f32(1.5), 200, 0x80, 0xFFFF, 0])
            crc = zlib.crc32(Path(a).read_bytes())
            orc.write(r, dict(header, mode=1, replay_of_crc=crc, randomize_interrupt=1), types, rep)
            res = subprocess.run(run + ["--replay-check", a, r], capture_output=True, text=True)
            self.assertEqual(res.returncode, 0, res.stdout + res.stderr)
            self.assertIn("PASS", res.stdout)
            rep[6] = (orc.VALUE, 3, [1, 4])
            orc.write(r, dict(header, mode=1, replay_of_crc=crc), types, rep)
            res = subprocess.run(run + ["--replay-check", a, r], capture_output=True, text=True)
            self.assertEqual(res.returncode, 1)
            self.assertIn("first difference at the recording's record 6", res.stdout)
            # an incomplete file: refused, read with --incomplete
            header["status"] = 2
            recs = records[:-1] + [(orc.END, 0, [3, 2])]
            orc.write(c, header, types, recs)
            self.assertNotEqual(subprocess.run(run + [c], capture_output=True).returncode, 0)
            subprocess.run(run + ["--incomplete", c], capture_output=True, check=True)


class SiteTest(unittest.TestCase):
    def test_sites(self):
        text = ("#define RANDOM() (osGetCount() * math_random())\n"
                "#define RANDOM_U16() (RANDOM() & 0xFFFF)\n"
                "void f(void) {\n"
                "    a = RANDOM_U16();\n"
                "    b = osGetCount();\n"
                "    D_debug_x = osGetCount();\n"
                "    t = osGetTime();\n"
                "    /* osGetCount() in a comment\n"
                "     * osGetCount() here too */\n"
                "    c = 1; // osGetTime()\n"
                "    *(s32 *)p = osGetCount() & 3;\n"
                "    s = \"osGetCount()\";\n"
                "}\n")
        self.assertEqual(find_sites(text), [(4, "osGetCount"), (5, "osGetCount"), (7, "osGetTime"),
                                            (11, "osGetCount")])


class LayoutTest(unittest.TestCase):
    """The layout check (README.md, "The layout check") and the word checks of the patch plan."""

    US = ["10003c6c T heap_alloc", "800e9d10 B D_800E9D10", "8008fdf8 D gFrontEndStateHandlers",
          "10001000 t local_a", "10002000 t local_a"]

    def test_same(self):
        n, bad = symbol_diff(nm_symbols(self.US), nm_symbols(self.US + ["80410000 T orc_extra"]))
        self.assertEqual((n, bad), (4, []))

    def test_moved(self):
        ref = [l.replace("800e9d10", "800ea180") for l in self.US]  # the heap start of the old reference
        n, bad = symbol_diff(nm_symbols(self.US), nm_symbols(ref))
        self.assertEqual(bad, [("D_800E9D10", [0x800E9D10], [0x800EA180])])
        ref = self.US[:4] + ["10002010 t local_a"]  # one of two local symbols of the same name moved
        self.assertEqual(len(symbol_diff(nm_symbols(self.US), nm_symbols(ref))[1]), 1)

    def test_cli(self):
        with tempfile.TemporaryDirectory() as d:
            us, ref = Path(d, "us.txt"), Path(d, "ref.txt")
            us.write_text("\n".join(self.US) + "\n")
            ref.write_text("\n".join(l.replace("10003c6c", "10003c94") for l in self.US) + "\n")
            r = subprocess.run([sys.executable, str(Path(__file__).parent / "oracle.py"), "layout", "--us-nm", str(us),
                                "--nm", str(ref)], capture_output=True, text=True)
            self.assertEqual(r.returncode, 1)
            self.assertIn("1 of 4 symbols are not at their US address", r.stdout)

    def test_branches(self):
        self.assertIsNone(branch_target(0x27BDFFE8, 0x10003C6C))  # addiu sp, sp, -0x18
        self.assertEqual(branch_target(0x0C000F1B, 0x10000000), 0x10003C6C)  # jal
        self.assertEqual(branch_target(0x1000FFFF, 0x10003C70), 0x10003C70)  # b . (offset -1)
        self.assertEqual(branch_target(0x03E00008, 0), -1)  # jr ra
        self.assertEqual(branch_target(0x45010002, 0x100), 0x10C)  # bc1t


if __name__ == "__main__":
    unittest.main()
