"""Tests of the sequencer sites of the clock observer (port/oracle/av-observer/clock.inc). They need no ROM.

Each site is the second instruction of its function in the US build (conker/symbol_addrs.us.txt). The call
numbers and names agree with port/src/replay/audiocalls.c, the wrappers of port/src/replay/oracleseq.c and the --wrap list
of port/CMakeLists.txt. The skipped range is the text of seqplayer.c: audio_init to the next function.
"""
from pathlib import Path
import re
import unittest

PORT = Path(__file__).resolve().parents[1]
ROOT = PORT.parent


def symbols():
    table = {}
    for line in (ROOT / "conker/symbol_addrs.us.txt").read_text().splitlines():
        match = re.match(r"(\w+) = 0x([0-9A-Fa-f]+);", line)
        if match:
            table[match[1]] = int(match[2], 16)
    return table


def sites():
    text = (PORT / "oracle/av-observer/clock.inc").read_text()
    rows = re.findall(r"0x([0-9a-f]{8}), /\* (\d+) (\w+)", text)
    bounds = re.search(r"SEQPLAYER_TEXT = 0x([0-9a-f]+), SEQPLAYER_END = 0x([0-9a-f]+)", text)
    return [(int(n), name, int(a, 16)) for a, n, name in rows], int(bounds[1], 16), int(bounds[2], 16)


class ClockSites(unittest.TestCase):
    def setUp(self):
        self.symbols = symbols()
        self.sites, self.text, self.end = sites()
        self.names = [name for _, name, _ in self.sites]

    def test_each_site_is_the_second_instruction(self):
        self.assertEqual(len(self.sites), 21)
        for number, name, address in self.sites:
            # An unnamed function has its address in its name and no line in the file.
            entry = self.symbols.get(name) or int(name[len("func_"):], 16)
            self.assertEqual(address, entry + 4, name)
            self.assertTrue(self.text < address < self.end, name)

    def test_numbers_and_names_agree(self):
        self.assertEqual([n for n, _, _ in self.sites], list(range(1, 22)))
        table = (PORT / "src/replay/audiocalls.c").read_text()
        table = table[table.index("gSequencerNames"):table.index("};")]
        self.assertEqual(re.findall(r'"(\w+)"', table), self.names)
        wrappers = re.findall(r"port_beforeSequencerCall\((\d+), player\);\n\s+(?:return )?__real_(\w+)\(",
                              (PORT / "src/replay/oracleseq.c").read_text())
        self.assertEqual([(int(n), name) for n, name in wrappers], [(n, name) for n, name, _ in self.sites])
        cmake = (PORT / "CMakeLists.txt").read_text()
        wrap = re.search(r"# The sequencer calls of src/replay/oracleseq.c.*?\n(target_link_options[^\n]*)", cmake, re.S)[1]
        self.assertEqual(re.findall(r"--wrap=(\w+)", wrap), self.names)

    def test_the_skipped_range_is_seqplayer_text(self):
        self.assertEqual(self.text, self.symbols["audio_init"])
        following = min(a for a in self.symbols.values() if a > self.symbols["audio_pauseSeq"])
        self.assertEqual(self.end, following)
        self.assertEqual(self.end, self.symbols["audio_createAudioMgr"])


if __name__ == "__main__":
    unittest.main()
