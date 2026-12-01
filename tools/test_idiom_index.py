#!/usr/bin/env python3
"""Tests of tools/idiom/index.py: signature tokens, BM25 ranking, and the committed index file.

    python3 tools/test_idiom_index.py

They need no build, no ROM and no container. The rows below are written for the tests in objdump's form (a
handful of generic MIPS instructions), not taken from a ROM.
"""
import difflib
import json
import sys
import tempfile
import unittest
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE / "idiom"))
import index  # noqa: E402
import rules  # noqa: E402


def sig(tgt, cand, src=None):
    mn = lambda rows: [r.split("\t")[0] for r in rows]  # noqa: E731
    ops = difflib.SequenceMatcher(None, mn(tgt), mn(cand), autojunk=False).get_opcodes()
    return index.signature(tgt, cand, ops, src)


HEAD = ["addiu\tsp,sp,-0x28", "sw\tra,0x14(sp)"]
TAIL = ["lw\tra,0x14(sp)", "jr\tra", "addiu\tsp,sp,0x28"]


class Signature(unittest.TestCase):
    def test_equal_code_has_only_its_size(self):
        rows = HEAD + ["lw\tt6,0x20(sp)"] + TAIL
        self.assertEqual(sig(rows, rows), {"same-length": 1, "size:small": 1})

    def test_stack_slot_shift(self):
        tgt = HEAD + ["sw\ta0,0x24(sp)", "lw\tt6,0x24(sp)", "swc1\t$f4,0x1c(sp)", "addiu\ta1,sp,0x24"] + TAIL
        cand = HEAD + ["sw\ta0,0x20(sp)", "lw\tt6,0x20(sp)", "swc1\t$f4,0x18(sp)", "addiu\ta1,sp,0x20"] + TAIL
        s = sig(tgt, cand)
        self.assertEqual(s["stack:shift"], 4)
        self.assertEqual(s["stack:+4"], 4)   # the target's slots are 4 higher
        self.assertEqual((s["stack@store"], s["stack@load"], s["stack@fp"], s["stack@addr"]), (1, 1, 1, 1))
        self.assertEqual(s["only:stack"], 1)
        self.assertNotIn("only:registers", s)

    def test_frame_size(self):
        tgt = ["addiu\tsp,sp,-0x30", "sw\tra,0x14(sp)", "lw\tra,0x14(sp)", "jr\tra", "addiu\tsp,sp,0x30"]
        s = sig(tgt, HEAD + TAIL)
        self.assertEqual((s["frame:differs"], s["frame:larger"], s["frame:+8"]), (1, 1, 1))  # counted once, at the prologue

    def test_register_choice(self):
        tgt = HEAD + ["lw\tv0,0(a0)", "move\ta1,v0", "jal\tf", "nop"] + TAIL
        cand = HEAD + ["lw\tv1,0(a0)", "move\ta2,v1", "jal\tf", "nop"] + TAIL
        s = sig(tgt, cand)
        self.assertEqual(s["reg:v"], 2)            # v0 against v1, twice
        self.assertEqual(s["reg:a"], 1)
        self.assertEqual(s["reg:before-call"], 2)
        self.assertEqual(s["only:registers"], 1)
        swapped = sig(HEAD + ["move\ts1,a0"] + TAIL, HEAD + ["move\tv0,a0"] + TAIL)
        self.assertEqual(swapped["reg:s>v"], 1)    # a saved register in the target, a value register in the build

    def test_branch_likely_latch(self):
        """The list-walk residue: the target fills the latch's delay slot with a branch-likely."""
        tgt = HEAD + ["lw\tv0,0(a0)", "beqz\tv0,2c", "nop", "lw\ta1,8(v0)", "sw\tzero,4(v0)", "move\tv0,a1",
                      "bnezl\ta1,14", "lw\ta1,8(v0)"] + TAIL
        cand = HEAD + ["lw\tv0,0(a0)", "beqz\tv0,2c", "nop", "lw\ta1,8(v0)", "sw\tzero,4(v0)",
                       "bnez\ta1,10", "move\tv0,a1"] + TAIL
        s = sig(tgt, cand, "for (p = head; p != 0; p = next) {\n    next = p->next;\n}")
        self.assertEqual(s["tgt+branch-likely"], 1)
        self.assertEqual(s["build+branch"], 1)
        self.assertEqual(s["tgt:latch-likely"], 1)          # it branches backward
        self.assertEqual(s["tgt:likely-delay@load"], 1)
        self.assertEqual(s["src:next-walk"], 1)
        self.assertNotIn("branch:target", s)                # a moved target only follows the size change

    def test_moved_instruction(self):
        tgt = HEAD + ["sw\tzero,0(a0)", "addiu\tv0,v0,1", "sw\tzero,4(a0)"] + TAIL
        cand = HEAD + ["addiu\tv0,v0,1", "sw\tzero,0(a0)", "sw\tzero,4(a0)"] + TAIL
        s = sig(tgt, cand)
        self.assertEqual(s.get("only:order"), 1)
        self.assertTrue(any(t.startswith(("moved@", "reorder@")) for t in s))
        self.assertFalse(any(t.startswith(("tgt+", "build+")) for t in s))

    def test_extra_reload(self):
        tgt = HEAD + ["sw\ta0,0(v0)", "sw\ta1,4(v0)"] + TAIL
        cand = HEAD + ["sw\ta0,0(v0)", "lw\tv0,0x20(sp)", "sw\ta1,4(v0)"] + TAIL
        s = sig(tgt, cand)
        self.assertEqual((s["build+load"], s["build+reload"]), (1, 1))

    def test_tokens_hold_no_rows(self):
        tgt = HEAD + ["lui\tat,%hi(SYM)", "lwc1\t$f4,%lo(SYM)(at)", "bc1fl\t30", "mov.s\t$f0,$f4"] + TAIL
        cand = HEAD + ["lui\tat,%hi(SYM)", "lwc1\t$f6,%lo(SYM)(at)", "bc1f\t30", "nop"] + TAIL
        for t in sig(tgt, cand, "x = &y[2];\nswitch (x) {\n}"):
            self.assertRegex(t, index.TOKEN_RE)
            self.assertNotIn("SYM", t)


class Rank(unittest.TestCase):
    DOCS = [{"stack:shift": 6, "stack:+4": 6, "only:stack": 1, "size:medium": 1},
            {"tgt+branch-likely": 2, "build+branch": 2, "tgt:latch-likely": 1, "src:next-walk": 1, "size:small": 1},
            {"reg:v": 4, "reg@load": 3, "only:registers": 1, "size:medium": 1},
            {"tgt+branch-likely": 1, "build+branch": 1, "tgt:latch-likely": 1, "src:next-walk": 1, "size:medium": 1}]

    def test_bm25(self):
        q = {"tgt+branch-likely": 3, "build+branch": 3, "tgt:latch-likely": 1, "src:next-walk": 1, "size:medium": 1}
        s = index.bm25(q, self.DOCS)
        self.assertEqual(len(s), 4)
        self.assertEqual(set(sorted(range(4), key=lambda i: -s[i])[:2]), {1, 3})  # the two list walks
        self.assertEqual(s[2] > 0, True)                                      # shares only the size token
        self.assertLess(s[2], s[1])
        self.assertEqual(index.bm25({"frame:+8": 1}, self.DOCS), [0.0] * 4)
        self.assertEqual(index.bm25(q, []), [])
        # a token seen 40 times in the query does not drown the others
        big = dict(q, **{"size:medium": 40})
        self.assertGreater(index.bm25(big, self.DOCS)[1], index.bm25(big, self.DOCS)[0])

    def entries(self):
        mk = lambda f, o, t, r=(): dict(function=f, outcome=o, tokens=t, rules=list(r), where=[f"permuter-results/x/{f}"])  # noqa: E731
        return [mk("walk_a", "match", self.DOCS[1], ["list-walk.block-next"]), mk("slots", "device", self.DOCS[0]),
                mk("regs", "open", self.DOCS[2]), mk("walk_b", "match", self.DOCS[3], ["list-walk.block-next", "decl-order.move"])]

    def test_closest_and_rules(self):
        es = self.entries()
        hits = index.closest(self.DOCS[1], es, 3, skip="walk_a")           # the case itself is left out
        self.assertEqual(hits[0][1]["function"], "walk_b")
        self.assertNotIn("walk_a", [e["function"] for _, e in hits])
        self.assertEqual(index.precedent_rules(hits), ["decl-order.move", "list-walk.block-next"])
        # only cases that a rule matched name rules; a device case tells the reader what to expect
        hits = index.closest(self.DOCS[0], es, 3)
        self.assertEqual(hits[0][1]["function"], "slots")
        self.assertEqual(index.precedent_rules(hits[:1]), [])
        self.assertIn("only a device matched", index.describe(hits[0][1]))
        self.assertIn("NOT a match", index.describe(dict(es[0], outcome="zero-alone")))

    def test_local_entries_replace_committed_ones(self):
        with tempfile.TemporaryDirectory() as td:
            p = Path(td) / "precedents.jsonl"
            first = index.read_index(index.COMMITTED)[0]
            mine = dict(first, outcome="open", note="mine", rules=[])
            index.write_index(p, [mine, dict(first, function="a_new_case")])
            merged = {e["function"]: e for e in index.load_index(p)}
            self.assertEqual(merged[first["function"]]["note"], "mine")
            self.assertIn("a_new_case", merged)
            self.assertEqual(len(merged), len(index.read_index(index.COMMITTED)) + 1)


class File(unittest.TestCase):
    def test_committed_index(self):
        """Every entry is tokens and pointers: no rows, no file names, and rules that exist."""
        es = index.read_index(index.COMMITTED)  # check_entry runs on each
        self.assertGreater(len(es), 40)
        self.assertEqual(len({e["function"] for e in es}), len(es))
        known = set(rules.all_rules())
        for e in es:
            self.assertTrue(set(e.get("rules", [])) <= known, e["function"])
            self.assertTrue(e["where"], e["function"])
            if e["outcome"] == "match" and not e["rules"]:
                self.assertTrue(e["note"], e["function"])  # a match that no rule finds says where to read
        raw = index.COMMITTED.read_text()
        self.assertNotIn("\\t", raw)        # an asm row has a tab between mnemonic and operands
        self.assertNotRegex(raw, r"\(sp\)|%hi|%lo|0x[0-9a-fA-F]{6,}")

    OK = dict(function="f", version="debug", outcome="match", tokens={"stack:shift": 2, "reg:v>a": 1}, symptoms=["stack"],
              rules=["decl-order.move"], note="landed by the wave; a per-version declaration order",
              where=["permuter-results/game/A/a/f", "idiom/runs/f"])

    def refused(self, **change):
        with self.assertRaises(ValueError, msg=json.dumps(change)):
            index.check_entry(dict(self.OK, **change))

    def test_check_entry_takes_a_good_entry(self):
        self.assertEqual(index.check_entry(dict(self.OK)), self.OK)
        self.assertEqual(index.check_entry(dict(function="g", outcome="open", tokens={"same-length": 1}))["function"], "g")
        for v in ("us", "eu", "debug"):
            index.check_entry(dict(self.OK, version=v))

    def test_the_four_entries_of_the_review(self):
        """The entries that the first check let through (review of #205)."""
        self.refused(note="lui at,0x8010 ; jal func_80012345")            # asm in the note
        self.refused(tokens={"rom:3c0e8010a5c01234": 1})                  # bytes as a token
        self.refused(symptoms=["the target has lw t6,0x20(sp) here"])     # free text as a symptom
        self.refused(where=["permuter-results/game/A/a/f/notes.txt"])     # a file, not a folder
        self.refused(version="the October 2000 build, bytes 3c0e8010")    # any text as a version

    def test_tokens_are_an_allowlist(self):
        for t in ("lw\tt6,0x20(sp)", "sw ra,20(sp)", "rom:3c0e", "bytes:deadbeef", "stack:shift:0x20", "reg:t6", "reg:v>x",
                  "tgt+lw", "note:anything", "frame:+123456", "src:actor_selectLod", "stack@sp", "x", ""):
            self.refused(tokens={t: 1})
        for n in (0, -1, 1.5, True, "2", None, 10 ** 9):
            self.refused(tokens={"stack:shift": n})
        self.refused(tokens={})
        self.refused(tokens=["stack:shift"])
        # every form that signature() gives is on the list
        for t in ("frame:differs", "frame:-16", "stack:+4", "stack@fp", "stack@addr", "reg:s", "reg:zero>t", "reg:before-call",
                  "reg@branch-likely", "imm@const", "row@other", "reorder@store", "tgt+branch-likely", "build+reload",
                  "moved@spill", "tgt:likely-delay@load", "build:likely-delay@nop", "tgt:latch", "tgt:latch-likely",
                  "only:order", "same-length", "size:large", "src:addr-of-local"):
            index.check_entry(dict(self.OK, tokens={t: 3}))

    def test_fields_are_checked_against_lists(self):
        self.refused(outcome="solved")
        self.refused(version="ects")                    # no targets are made for it
        self.refused(symptoms=["stack", "speed"])
        self.refused(symptoms="stack")
        self.refused(rules=["decl order"])
        self.refused(rules=["decl-order.no-such-rule"])  # a rule id must exist
        self.refused(function="")
        self.refused(function="f; rm")
        self.refused(asm="lw t6")                        # no other key
        self.refused(bytes=[60, 14])

    def test_where_is_folders_under_two_roots(self):
        for w in ("/home/x/permuter-results/a/f", "~/conker-ws/permuter-results/a/f", "permuter-results/../x",
                  "permuter-results/a/f/base.c", "permuter-results/a/f/target.s", "permuter-results/a/f/notes.md",
                  "permuter-results/a/f/output-0-1/source.c", "permuter-results", "ws-other/runs/f", "conker/asm/debug/x",
                  "idiom/runs/f/summary.json", "permuter-results/a b/f", ""):
            self.refused(where=[w])
        self.refused(where="permuter-results/a/f")

    def test_a_note_is_plain_words(self):
        for note in ("lui at,0x8010 ; jal func_80012345", "the target loads 0x24(sp) first", "bytes 3c0e8010a5c01234",
                     "v0 and a3 are swapped", "$f12 holds it", "reads D_800A6495 twice", "see func_1502C410", "beqzl then nop",
                     "%lo(gSettings) differs", "addiu sp,sp,-0x50", "the word at 8002ac64", "a\ttab", "two\nlines", "x" * 161,
                     "non-ascii \u00e9"):
            self.refused(note=note)
        self.refused(note=None)
        for note in ("", "gated in the pilot; US keeps node = node->next under #if", "landed with a pad; no used local gives the two slots",
                     "an s32 flag and a named index local", "the form changes the vertex reloads of a later function of the file",
                     "only a statement written twice matched", "one form for every version (2026-12-01)"):
            index.check_entry(dict(self.OK, note=note))


if __name__ == "__main__":
    unittest.main()
