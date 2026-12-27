"""ROM-free checks of the linked pointer scan and the assembly census."""

import struct
import sys
import unittest
from pathlib import Path
from types import SimpleNamespace

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools/hasmtrace"))
import hasm_census as census  # noqa: E402


class HasmCensusTest(unittest.TestCase):
    def setUp(self):
        self.symbols = {"init_TEXT_START": 0x1000, "init_TEXT_END": 0x1000,
                        "game_TEXT_START": 0x15000000, "game_TEXT_END": 0x15000010,
                        "debugger_TEXT_START": 0x16000000, "debugger_TEXT_END": 0x16000004}

    def test_linked_data_scan_ignores_code_and_reads_debugger_rodata(self):
        target = 0x1500000C
        elf = SimpleNamespace(sections=[(0x15000000, struct.pack(">4I", target, 0, 0, 0)),
                                        (0x16000000, struct.pack(">2I", target, target)),
                                        (0x80000000, struct.pack(">3I", 0, target, target))])
        self.assertEqual(census.data_references(elf, {target}, self.symbols),
                         {target: [0x16000004, 0x80000004, 0x80000008]})

    def test_register_origin_follows_a_table_index(self):
        words = {0: 0x3C198009,     # lui t9,0x8009
                 4: 0x27398840,     # addiu t9,t9,-0x77C0
                 8: 0x0324C821,     # addu t9,t9,a0
                 12: 0x8F390000,    # lw t9,0(t9)
                 16: 0x0320F809}    # jalr t9
        self.assertEqual(census.register_value(words.get, 16, 25, 0), (0x80088840, True, True))
        self.assertEqual(census.register_value(words.get, 16, 25, 4), (0, True, True))

    def test_trace_targets_exclude_continuations_and_exceptions(self):
        hits = [{"entry": "150A6860", "ra": "151677FC", "first_frame": "997", "name": "effect_drawQuadFx"},
                {"entry": "150A5070", "ra": "151677FC", "first_frame": "998", "name": "D_150A5070"},
                {"entry": "100071D0", "ra": "151677FC", "first_frame": "0", "name": "__osException"}]
        first, observed = census.trace_evidence(hits, {0x151677F4: "jalr"})
        self.assertEqual(first, {0x150A6860: 997, 0x150A5070: 998, 0x100071D0: 0})
        self.assertEqual(observed, {0x151677F4: {0x150A6860}})

    def test_totals_count_shared_instructions_once(self):
        insns = {0: ("first",), 4: ("first",), 8: ("second",)}
        group = [{"seen": {0, 4}, "owner": "", "cls": "attract"},
                 {"seen": {4, 8}, "owner": "entry", "cls": "attract"}]
        self.assertEqual(census.summarize(group, insns), {"rows": 2, "routines": 1, "instructions": 3, "files": 2})

    def test_walk_enters_a_loaded_label_at_its_offset(self):
        insns = {
            0x1000: ("test", "lui", "$t0, %hi(helper + 0xC)", ""),
            0x1004: ("test", "addiu", "$t0, $t0, %lo(helper+0xC)", ""),
            0x1008: ("test", "jalr", "$t3, $t0", ""),
            0x100C: ("test", "nop", "", ""),
            0x1010: ("test", "jr", "$ra", ""),
            0x1014: ("test", "nop", "", ""),
            0x1018: ("test", "jal", "unreachable", ""),
            0x101C: ("test", "nop", "", ""),
            0x1020: ("test", "nop", "", ""),
            0x1024: ("test", "jr", "$t3", ""),
            0x1028: ("test", "nop", "", ""),
        }
        seen, calls, _ = census.entries.walk(0x1000, insns, list(insns), {"helper": 0x1018}, {"test": []})
        self.assertEqual(seen, {0x1000, 0x1004, 0x1008, 0x100C, 0x1010, 0x1014, 0x1024, 0x1028})
        self.assertFalse(calls)

    def test_boot_entry_walk_follows_the_code_alias(self):
        files = ["init/Boot/EntryPoint/entrypoint", "init/Boot/Paging/pagesetup"]
        insns, order, labels, _, jlabels, _ = census.entries.parse(files)
        seen, _, _ = census.entries.walk(labels["boot_romEntry"], insns, order, labels, jlabels)
        self.assertIn(labels["boot_mapCodeSegment"], seen)

    def test_setup_alone_does_not_prove_a_c_version(self):
        definitions, specs = census.implementations()
        self.assertEqual(census.implementation("boot_initInflateFixedTables", definitions, specs, {}),
                         ("C", "port/src/data/inflate.c"))
        self.assertEqual(census.implementation("boot_decompress", definitions, specs, {})[0], "E")

    def test_status_checks_the_base_and_wip_separately(self):
        definitions = {"outer": ["port/src/asm/outer.c"], "unproven": ["port/src/asm/unproven.c"]}
        specs = {"outer": ["port/src/asm/outer.c; port/tools/equiv/specs/outer.py:outer"]}
        wip = {"open_branch": "another pull request"}
        self.assertEqual(census.implementation("outer", definitions, specs, wip)[0], "E")
        self.assertEqual(census.implementation("unproven", definitions, specs, wip)[0], "C")
        self.assertEqual(census.implementation("open_branch", definitions, specs, wip)[0], "wip")
        self.assertEqual(census.implementation("missing", definitions, specs, wip)[0], "-")
