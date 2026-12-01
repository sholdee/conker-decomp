#!/usr/bin/env python3
"""Tests of tools/objdiff_config.py: which extracted data objects it leaves out of the objdiff report.

    python3 tools/test_objdiff_config.py

They need no build and no ROM. An extracted asset or piece of padding gets no unit, by the rule of the data
figures (progress.set_aside); the data that no object owns keeps its unit, as do C and hand-written asm.
"""
import sys
import unittest
from pathlib import Path

import yaml

sys.path.insert(0, str(Path(__file__).resolve().parent))
import objdiff_config as oc  # noqa: E402
import progress  # noqa: E402

REPO = Path(__file__).resolve().parent.parent


class LeftOut(unittest.TestCase):
    def test_us(self):
        cases = {
            "build/asm/data/2293F0.data.s.o": "asset",           # font texture
            "build/asm/data/242F30.rodata.s.o": "asset",         # resource manifest lists and names
            "build/asm/data/24CAC8.rodata.s.o": "padding",       # end of the actoremitter unit's .rodata
            "build/asm/data/bss_8003BC28.bss.s.o": "padding",    # the scheduler unit's .bss
            "build/asm/data/22CFF0.rodata.s.o": None,            # no object owns it: stays, unmatched
            "build/asm/data/bss_80035510.bss.s.o": None,
            "build/src/game/Effects/PipeExplode/pipeexplode.c.o": None,
            "build/asm/header.s.o": None,
        }
        for obj, kind in cases.items():
            self.assertEqual(oc.left_out(obj, "build", "us"), kind, obj)

    def test_eu_uses_its_own_positions(self):
        # EU's extracted data is in asm/eu/data
        self.assertEqual(oc.left_out("build/eu/asm/eu/data/229F40.data.s.o", "build/eu", "eu"), "asset")
        self.assertEqual(oc.left_out("build/eu/asm/eu/data/bss_8003BFC8.bss.s.o", "build/eu", "eu"), "padding")
        self.assertIsNone(oc.left_out("build/eu/asm/eu/data/22DB50.rodata.s.o", "build/eu", "eu"))
        self.assertIsNone(oc.left_out("build/eu/asm/eu/data/2293F0.data.s.o", "build/eu", "eu"))  # a US position

    def test_bss_address_is_not_a_rom_start(self):
        # an asset is .data/.rodata by ROM start; a .bss file with that number is not one
        self.assertIsNone(oc.left_out("build/asm/data/bss_2293F0.bss.s.o", "build", "us"))

    def test_every_key_names_an_extracted_entry(self):
        """Each asset and padding position of progress.py is an unnamed data entry of the committed yaml (the
        file name that objdiff_config.py reads), so no left-out piece is missed by a stale position."""
        for ver in ("us", "eu"):
            y = yaml.safe_load((REPO / "conker" / f"conker.{ver}.yaml").read_text())
            starts, vrams = set(), set()
            for s in y["segments"]:
                for e in (s.get("subsegments", []) if isinstance(s, dict) else []):
                    if isinstance(e, dict) and e.get("type") == "bss" and str(e.get("name", "")).startswith("bss_"):
                        vrams.add(e["vram"])
                    elif isinstance(e, list) and len(e) == 2 and e[1] in ("data", "rodata"):
                        starts.add(e[0])
            for key in progress.ASSET_DATA[ver]:
                self.assertIn(key, starts, f"{ver} asset 0x{key:X}")
            for key in progress.PADDING_DATA[ver]:
                self.assertIn(key, vrams if key >= 0x80000000 else starts, f"{ver} padding 0x{key:X}")


if __name__ == "__main__":
    unittest.main()
