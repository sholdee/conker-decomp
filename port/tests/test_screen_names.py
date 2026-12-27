"""port/rt64/screen_names.h: the RT64 names of the pictures on the screen (kind 2d) of port/textures/names.txt.

RT64 play reads this list for "Text and menus only". After a change of names.txt, write it again with
`python3 port/tests/test_screen_names.py --write`."""
from pathlib import Path
import re
import sys
import unittest

ROOT = Path(__file__).resolve().parents[1]
HEADER = ROOT / "rt64/screen_names.h"


def kinds():
    """The kinds of each RT64 name, also of the smaller sizes."""
    found = {}
    for line in (ROOT / "textures/names.txt").read_text(encoding="utf-8").splitlines():
        if not line.startswith("#"):
            _, _, kind, _, *names = line.split()
            for name in names:
                if name != "+":
                    found.setdefault(name, set()).add(kind)
    return found


def header():
    names = sorted(name for name, kind in kinds().items() if kind == {"2d"})
    rows = [", ".join(f"0x{name}" for name in names[i:i + 6]) for i in range(0, len(names), 6)]
    return f"""// The RT64 names of the game's text, menus and other pictures on the screen.
// Made from the kind 2d of port/textures/names.txt by port/tests/test_screen_names.py --write. Do not edit it.
#pragma once

#include <algorithm>
#include <cstdint>

constexpr uint64_t screenNames[] = {{ // {len(names)}, sorted
    {''',
    '''.join(rows)}}};

inline bool screenName(uint64_t name) {{
    return std::binary_search(std::begin(screenNames), std::end(screenNames), name);
}}
"""


# All of tile_joins.h around its pairs.
JOINS = """\
// The menu words and pictures that consist of several tiles: which two tiles are side by side. "Sharper text" draws
// each tile with the edge of its neighbor, so a line has no step where two tiles meet. The names are RT64's. Each one is also
// in screen_names.h (port/tests/test_screen_names.py).
#pragma once

#include <cstdint>

struct TileJoin {
    uint64_t name;
    enum Side : uint8_t { ToRight, Under } side; // where the neighbor is
    uint64_t neighbor;
};

constexpr TileJoin tileJoins[] = { // 261, sorted
PAIRS};
"""
PAIR = r"\{0x([0-9a-f]{16}), TileJoin::(ToRight|Under), 0x([0-9a-f]{16})\}"


def joins(text):
    """The pairs of tile_joins.h. The file has two checksums and a side for each pair, and nothing else."""
    before, after = JOINS.split("PAIRS")
    pairs = text[len(before):-len(after)]
    if text != before + pairs + after or not re.fullmatch(rf"(?:    {PAIR},(?: {PAIR},)?\n)+", pairs):
        raise ValueError("port/rt64/tile_joins.h has more than pairs of checksums and a side")
    return re.findall(PAIR, pairs)


class ScreenNames(unittest.TestCase):
    def test_a_name_has_one_kind(self):
        self.assertEqual([name for name, kind in kinds().items() if len(kind) > 1], [])

    def test_the_header_is_the_one_of_the_table(self):
        self.assertEqual(HEADER.read_text(encoding="utf-8"), header(), "run this file with --write")

    def test_the_pictures_that_stay_original(self):
        """port/rt64/original_names.h: about 62 names, sorted, and each one is also in the table."""
        names = re.findall(r"0x([0-9a-f]{16})", (ROOT / "rt64/original_names.h").read_text(encoding="utf-8"))
        self.assertEqual(names, sorted(set(names)))
        self.assertEqual(len(names), 62)
        self.assertEqual([name for name in names if kinds().get(name) != {"2d"}], [])

    def test_the_tiles_that_are_side_by_side(self):
        """port/rt64/tile_joins.h: 261 pairs, sorted. Each name is in the table and has a new picture, no pair is
        there twice, and a tile has at most one neighbor on each side."""
        entries = joins((ROOT / "rt64/tile_joins.h").read_text(encoding="utf-8"))
        self.assertEqual(len(entries), 261)
        self.assertEqual(entries, sorted(entries, key=lambda entry: (entry[0], entry[1] == "Under")))
        original = re.findall(r"0x([0-9a-f]{16})", (ROOT / "rt64/original_names.h").read_text(encoding="utf-8"))
        names = {name for first, _, second in entries for name in (first, second)}
        self.assertEqual([name for name in sorted(names) if kinds().get(name) != {"2d"} or name in original], [])
        self.assertEqual([entry for entry in entries if entry[0] == entry[2]], [])
        self.assertEqual(len({frozenset((first, second)) for first, _, second in entries}), len(entries))
        self.assertEqual(len({(first, side) for first, side, _ in entries}), len(entries))
        self.assertEqual(len({(second, side) for _, side, second in entries}), len(entries))

    def test_the_list_of_tiles_has_only_checksums_and_sides(self):
        text = (ROOT / "rt64/tile_joins.h").read_text(encoding="utf-8")
        last = text.rindex("};")
        for name, bad in {
            "a number more": text[:last] + "    12345,\n" + text[last:],
            "a pair with a number more": text.replace("},", ", 7},", 1),
            "a short checksum": re.sub(r"0x[0-9a-f]{8}", "0x", text, count=1),
            "a decimal checksum": re.sub(r"\{0x[0-9a-f]{16}", "{1234567890123456", text, count=1),
            "a second list": text + "constexpr int more[] = {1, 2, 3};\n",
            "a number in a comment": text.replace("// 261, sorted", "// 261, sorted 98 76 54"),
        }.items():
            with self.subTest(name):
                self.assertNotEqual(bad, text)
                self.assertRaises(ValueError, joins, bad)


if __name__ == "__main__":
    if sys.argv[1:] == ["--write"]:
        HEADER.write_text(header(), encoding="utf-8", newline="\n")
    else:
        unittest.main()
