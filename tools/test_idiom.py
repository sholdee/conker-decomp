#!/usr/bin/env python3
"""Tests of tools/idiom: the rule loader, the rules' edits on a small function, and the text helpers.

    python3 tools/test_idiom.py

They need no build, no ROM, no container and no ast-grep: the procedural rules read the recorded node queries
of tools/idiom/testdata/listwalk.c (testdata/listwalk.nodes.json, written with the pinned ast-grep). Where the
pinned ast-grep is installed, two more tests run it on the same file: the recording is still what it gives,
and a declarative rule gives its fix. The fixture is made-up C, not game code.
"""
import json
import sys
import tempfile
import unittest
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE / "idiom"))
import idiom  # noqa: E402
import rules  # noqa: E402

DATA = HERE / "idiom" / "testdata"
SRC = (DATA / "listwalk.c").read_text()
NODES = [tuple(n) for n in json.loads((DATA / "listwalk.nodes.json").read_text())]

RULE = """# symptoms: regalloc branch
# source: a test
id: demo.swap
language: c
rule: {pattern: $A == $B}
fix: $B == $A
"""


def have_astgrep():
    import os
    import shutil
    cand = os.environ.get("CONKER_ASTGREP") or shutil.which("ast-grep") or str(Path.home() / ".local/bin/ast-grep")
    return Path(cand).exists() and rules.astgrep_version(cand) == rules.ASTGREP_VERSION


def variants(rule):
    T = rules.Tree(SRC, nodes=NODES)
    return [v for v in rules.p_variants(T, dict(tmp=None), {rule})]


class Loader(unittest.TestCase):
    def test_every_rule_has_its_metadata(self):
        meta = rules.all_rules()
        self.assertGreater(len(rules.load_rules()), 40)
        for rid, m in meta.items():
            self.assertRegex(rid, r"^[a-z][a-z0-9-]*\.[a-z0-9-]+$")
            self.assertTrue(m["symptoms"] and set(m["symptoms"]) <= set(rules.SYMPTOMS), rid)
            self.assertTrue(m["source"], rid)
        # the procedural rules are in the same table, under their own ids
        self.assertIn("list-walk.block-next", meta)
        self.assertEqual(meta["list-walk.block-next"]["kind"], "node queries + Python edit")
        self.assertEqual(meta["chain-assign.split"]["kind"], "ast-grep fix")

    def test_operand_order_and_spelling_rules_are_off_by_default(self):
        meta = rules.all_rules()
        on = rules.enabled_rules(meta)
        for rid in ("eq-swap.eq", "rel-mirror.lt", "truthy.drop-ne0", "compound.make-add", "incdec.inc-to-plus1",
                    "cond-nest.split", "cast.drop", "same-line.if-join", "truthy.add-ne0", "guard.to-nest"):
            self.assertNotIn(rid, on)
        for rid in ("list-walk.block-next", "decl-order.move", "stmt-order.swap", "name-value.local",
                    "zero-literal.float-to-int", "truthy.drop-ne0f", "loop-form.for-to-while", "inline-local.all"):
            self.assertIn(rid, on)
        self.assertEqual(rules.enabled_rules(meta, all_rules_on=True), set(meta))
        # --rules takes ids and families, also ones that are off by default
        self.assertEqual(rules.enabled_rules(meta, only={"eq-swap", "cast.drop"}), {"eq-swap.eq", "eq-swap.ne", "cast.drop"})
        # no device rule runs by default
        self.assertEqual([k for k in on if meta[k]["cls"] != "natural"], [])

    def test_the_yaml_parses(self):
        try:
            import yaml
        except ImportError:
            self.skipTest("no PyYAML")
        docs = [d for d in yaml.safe_load_all(rules.RULES.read_text()) if d]
        self.assertEqual({d["id"] for d in docs}, set(rules.load_rules()))
        for d in docs:
            self.assertEqual(d["language"], "c")
            self.assertIn("rule", d)
            self.assertIsInstance(d["fix"], str)
        queries = [d for d in yaml.safe_load_all(rules.QUERIES.read_text()) if d]
        self.assertTrue(all(d["id"] == "q." + d["rule"]["kind"] for d in queries))

    def load(self, text):
        with tempfile.TemporaryDirectory() as td:
            p = Path(td) / "r.yml"
            p.write_text(text)
            return rules.load_rules(p)

    def test_loader_reads_a_rule(self):
        self.assertEqual(self.load(RULE), {"demo.swap": dict(symptoms=["regalloc", "branch"], source="a test", cls="natural",
                                                               kind="ast-grep fix", default=True)})
        off = self.load(RULE.replace("# source: a test", "# source: a test\n# default: off"))
        self.assertFalse(off["demo.swap"]["default"])

    def test_loader_refuses_a_broken_rule(self):
        for bad in (RULE.replace("# symptoms: regalloc branch\n", ""),           # no symptoms
                    RULE.replace("regalloc branch", "regalloc speed"),            # an unknown symptom
                    RULE.replace("# source: a test\n", ""),                       # no source
                    RULE.replace("demo.swap", "demo"),                            # no family.variant
                    RULE.replace("fix: $B == $A\n", ""),                          # no fix
                    RULE.replace("language: c\n", ""),
                    RULE + "---\n" + RULE,                                        # an id twice
                    "# a comment\nrule: {pattern: $A}\nfix: $A\n"):               # no id
            with self.assertRaises(ValueError, msg=bad):
                self.load(bad)


class Rules(unittest.TestCase):
    def test_list_walk_block_next(self):
        vs = variants("list-walk.block-next")
        self.assertEqual([v.site for v in vs], ["L7.init", "L7.assign"])
        out = rules.apply_edits(SRC, vs[0].edits)
        self.assertIn("""    for (i = 0; i < 2; i++) {
        node = list->heads[i];
        while (node != 0) {
            Node *next = node->next;
            if (node->id == id) {
                return node;
            }
            node = next;
        }
    }
""", out)
        # the function-level declaration is gone; the for header became two statements and `node = next;`
        self.assertNotIn("    Node *next;\n", out)
        self.assertEqual(out.count("\n"), SRC.count("\n") + 1)
        self.assertIn("            Node *next;\n            next = node->next;\n", rules.apply_edits(SRC, vs[1].edits))

    def test_declaration_order(self):
        vs = variants("decl-order.move")
        self.assertEqual(len(vs), 12)  # 4 declarations, each to the 3 other places
        out = rules.apply_edits(SRC, next(v for v in vs if v.site == "L5->0").edits)
        self.assertTrue(out.startswith("Node *list_find(List *list, s32 id) {\n    f32 scale;\n    s32 i;\n"))

    def test_statement_order(self):
        vs = variants("stmt-order.swap")
        self.assertEqual(len(vs), 2)
        self.assertIn("    list->count = 0;\n    scale = 0.0f;\n    list->last = 0;\n", rules.apply_edits(SRC, vs[0].edits))

    def test_float_zero_literal(self):
        (v,) = variants("zero-literal.float-to-int")  # only the comparison, not the assignment
        self.assertIn("if (list->scale > 0) {", rules.apply_edits(SRC, v.edits))
        self.assertIn("scale = 0.0f;", rules.apply_edits(SRC, v.edits))

    def test_no_rule_writes_a_device(self):
        """No variant of the default rules adds a pad, an empty statement, a label, a cast or volatile."""
        import re
        meta = rules.all_rules()
        T = rules.Tree(SRC, nodes=NODES)
        vs = list(rules.p_variants(T, dict(tmp=None), rules.enabled_rules(meta)))
        self.assertGreater(len(vs), 20)
        for v in vs:
            out = rules.apply_edits(SRC, v.edits)
            self.assertIsNotNone(out, v.rule)
            self.assertIsNone(re.search(r"\bpad\w*\b|\bvolatile\b|if \([01]\)|\{\s*\}|^\s*;\s*$|^\s*\w+:\s*;?\s*$|\bgoto\b", out, re.M),
                              f"{v.rule}@{v.site}")
            self.assertEqual(out.count("("), out.count(")"), v.rule)
            self.assertEqual(out.count("{"), out.count("}"), v.rule)

    def test_name_value_needs_the_container(self):
        self.assertEqual(variants("name-value.local"), [])  # the types come from the container's gcc


class Text(unittest.TestCase):
    def test_edits(self):
        self.assertEqual(rules.apply_edits("abcdef", [(4, 5, "E"), (0, 1, ""), (2, 2, "X")]), "bXcdEf")
        self.assertIsNone(rules.apply_edits("abcdef", [(0, 3, "x"), (2, 4, "y")]))  # overlapping edits
        self.assertTrue(rules.overlap([(0, 3, "")], [(2, 4, "")]))
        self.assertFalse(rules.overlap([(0, 2, "")], [(2, 4, "")]))
        self.assertFalse(rules.overlap([(5, 5, "a")], [(5, 5, "b")]))  # two insertions at one place: in order
        self.assertTrue(rules.overlap([(5, 5, "a")], [(5, 7, "")]))

    def test_negate(self):
        for c, n in (("a == b", "a != b"), ("x < 3", "x >= 3"), ("p", "!p"), ("!p", "p"), ("a && b", "!a || !b"),
                     ("a || b == 2", "!a && b != 2"), ("f(x) > g(y, z)", "f(x) <= g(y, z)"), ("a + b", "!(a + b)"),
                     ("p->q[2]", "!p->q[2]"), ("(a & 4) != 0", "(a & 4) == 0")):
            self.assertEqual(rules.negate(c), n, c)

    def test_function_text(self):
        src = ("int g(int);\nint f(a, b)\n    int a;\n    char *b;\n{\n    return a;\n}\nstruct S { int x; } s = { 1 };\n"
               "static int t[2] = { 1, 2 };\nint h(int x) {\n    if (x) { return 1; }\n    return g(x);\n}\n"
               "int g(int v) {\n    return v + 1;\n}\n")
        s, e = idiom.find_def(src, "g")
        self.assertEqual(src[s:e], "int g(int v) {\n    return v + 1;\n}")
        pre = idiom.strip_defs(src[:s])
        # other bodies are gone (K&R: unprototyped declaration), data and lines stay
        self.assertEqual(pre, "int g(int);\nint f();\n\n\n\n\n\nstruct S { int x; } s = { 1 };\n"
                              "static int t[2] = { 1, 2 };\nint h(int x);\n\n\n\n")
        self.assertEqual(idiom.find_def(src, "f"), (src.index("int f("), src.index("}\nstruct") + 1))
        self.assertIsNone(idiom.find_def("int g(int);\n", "g"))

    def test_symptoms(self):
        self.assertEqual(idiom.symptoms_of(dict(stack=2, frame=0, regalloc=0, ins=0, dele=0, branch=0, likely=0)), {"stack"})
        self.assertEqual(idiom.symptoms_of(dict(dele=3, likely=1)), {"insdel", "branch"})

    def test_object_listing(self):
        asm = ("00000010 <f>:\n  10:\tbeqz\tv0,20 <.Ldebug_1>\n  14:\tlui\tat,0x0\n\t\t\t14: R_MIPS_HI16\tD_1\n"
               "  18:\tlw\tv0,0(at)\n\t\t\t18: R_MIPS_LO16\tD_1\n  1c:\tjal\t0 <f>\n\t\t\t1c: R_MIPS_26\tg\n"
               "00000020 <.Ldebug_1>:\n  20:\tjr\tra\n  24:\tnop\n  28:\tnop\n")
        c = ("00000030 <f>:\n  30:\tbeqz\tv0,40 <f+0x10>\n  34:\tlui\tat,0x0\n\t\t\t34: R_MIPS_HI16\t.data\n"
             "  38:\tlw\tv0,128(at)\n\t\t\t38: R_MIPS_LO16\t.data\n  3c:\tjal\t0 <e>\n\t\t\t3c: R_MIPS_26\tg\n"
             "  40:\tjr\tra\n  44:\tnop\n")
        self.assertEqual(idiom.split_functions(asm), idiom.split_functions(c))
        self.assertEqual(idiom.split_functions(c)["f"], ["beqz\tv0,@+0x10", "lui\tat,R", "lw\tv0,R(at)", "jal\tR", "jr\tra"])
        self.assertNotEqual(idiom.split_functions(c), idiom.split_functions(c.replace("lw\tv0", "lw\tv1")))


@unittest.skipUnless(have_astgrep(), f"needs ast-grep {rules.ASTGREP_VERSION}")
class Live(unittest.TestCase):
    def test_the_recording_is_current(self):
        with tempfile.TemporaryDirectory() as td:
            self.assertEqual(sorted(rules.query_nodes(SRC, td)), sorted(NODES))

    def test_a_declarative_rule(self):
        with tempfile.TemporaryDirectory() as td:
            T = rules.Tree(SRC, td)
            vs = list(rules.d_variants(T, td))
            self.assertEqual(sorted((v.rule, v.note) for v in vs),
                             [("eq-swap.eq", "`node->id == id` -> `id == node->id`"), ("truthy.drop-ne0", "`node != 0` -> `node`")])
            self.assertEqual(list(rules.d_variants(T, td, rules.enabled_rules(rules.all_rules()))), [])  # both are off by default


if __name__ == "__main__":
    unittest.main()
