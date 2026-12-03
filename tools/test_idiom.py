#!/usr/bin/env python3
"""Tests of tools/idiom: the rule loader, the rules' edits on a small function, and the text helpers.

    python3 tools/test_idiom.py

They need no build, no ROM, no container and no ast-grep: the procedural rules read the recorded node queries
of tools/idiom/testdata/listwalk.c, groups.c and shifts.c (testdata/*.nodes.json, written with the pinned ast-grep). Where
the pinned ast-grep is installed, more tests run it on the same files: the recordings are still what it gives,
and a declarative rule gives its fix. The fixtures are made-up C, not game code.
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
GSRC = (DATA / "groups.c").read_text()
GNODES = [tuple(n) for n in json.loads((DATA / "groups.nodes.json").read_text())]
SSRC = (DATA / "shifts.c").read_text()
SNODES = [tuple(n) for n in json.loads((DATA / "shifts.nodes.json").read_text())]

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


def variants(rule, src=SRC, nodes=NODES):
    T = rules.Tree(src, nodes=nodes)
    return [v for v in rules.p_variants(T, dict(tmp=None), {rule})]


def gvariants(rule):
    return variants(rule, GSRC, GNODES)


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
                    "cond-nest.split", "cast.drop", "same-line.if-join", "truthy.add-ne0", "guard.to-nest",
                    "mul-shift.to-shift", "mul-shift.to-mul"):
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
        """No variant of the default rules adds a pad, an empty statement, a goto label, a cast or volatile.
        (A `case` label is natural code: the case-label rules move those.)"""
        import re
        meta = rules.all_rules()
        for src, nodes, least in ((SRC, NODES, 20), (GSRC, GNODES, 40), (SSRC, SNODES, 10)):
            T = rules.Tree(src, nodes=nodes)
            vs = list(rules.p_variants(T, dict(tmp=None), rules.enabled_rules(meta)))
            self.assertGreater(len(vs), least)
            for v in vs:
                out = rules.apply_edits(src, v.edits)
                self.assertIsNotNone(out, v.rule)
                self.assertIsNone(re.search(r"\bpad\w*\b|\bvolatile\b|if \([01]\)|\{\s*\}|^\s*;\s*$|^\s*(?!default\b)\w+:\s*;?\s*$|\bgoto\b"
                                            r"|\((?:s|u|f)(?:8|16|32|64)\s*\*?\)", out, re.M), f"{v.rule}@{v.site}")
                self.assertEqual(out.count("("), out.count(")"), v.rule)
                self.assertEqual(out.count("{"), out.count("}"), v.rule)

    def test_split_a_group_of_assignments(self):
        """The loops of the if and the else have one shape: they get one new local, and the main loop and
        `h = grid->scale` keep h."""
        vs = gvariants("local-reuse.split-group")
        self.assertEqual([v.site for v in vs], ["L27:h.loops.new", "L27:h.loops.spare"])
        out = rules.apply_edits(GSRC, vs[0].edits)
        self.assertIn("    f32 h;\n    f32 h2;\n", out)
        self.assertIn("            h2 = grid->cells[i].height / 256.0f;\n            if (h2 < limit) {\n                limit = h2;\n", out)
        self.assertIn("            h2 = grid->cells[i].bottom / 256.0f;\n            if (h2 < top) {\n", out)
        self.assertIn("        h = grid->cells[i].height / 256.0f;\n        if (limit < h) {\n", out)
        self.assertIn("    h = grid->scale;\n", out)
        self.assertIn("grid->top = limit + h;", out)
        # in the unused local of the same type: no new declaration
        out = rules.apply_edits(GSRC, vs[1].edits)
        self.assertEqual(out.count("spare = grid->cells[i]."), 2)
        self.assertEqual(out.count("\n"), GSRC.count("\n"))
        # `limit = h` is a value too, but a later read can see either value: no variant for limit
        self.assertFalse([v for v in vs if ":limit." in v.site])

    def test_split_by_value(self):
        """When the three loops store the same value: all three, and the three less one that the text test allows
        (the if loop's value must not reach the else loop, so only the set without the main loop)."""
        src = GSRC.replace("bottom", "height")  # same length: the recorded nodes still fit
        vs = variants("local-reuse.split-group", src, GNODES)
        self.assertEqual([v.site for v in vs], ["L16:h.value.new", "L16:h.value.spare", "L27:h.value-L16.new", "L27:h.value-L16.spare"])
        out = rules.apply_edits(src, vs[0].edits)
        self.assertEqual(out.count("h2 = grid->cells[i].height / 256.0f;"), 3)
        self.assertIn("    h = grid->scale;\n", out)

    def test_loop_shape(self):
        T = rules.Tree(GSRC, nodes=GNODES)
        d = next(x for x in rules.decls(T) if x.name == "h")
        shapes = [rules._loop_shape(T, st)[1] for st in rules._stmt_assigns(T, d)]
        self.assertEqual(len(shapes), 4)
        self.assertEqual(shapes[1], shapes[2])      # the two loops of the if and the else
        self.assertNotEqual(shapes[0], shapes[1])   # the main loop has another body
        self.assertIsNone(shapes[3])                # not in a loop

    def test_retype_a_group(self):
        """flags and extraFlags are masked and compared with the same constants; best and mode only with 0."""
        (v,) = gvariants("local-type.width-sign-group")
        self.assertEqual(v.site, "L5:flags+extraFlags:u32")
        out = rules.apply_edits(GSRC, v.edits)
        self.assertIn("    u32 flags;\n    u32 extraFlags;\n", out)
        self.assertIn("    s32 mode;\n", out)

    def test_case_labels_on_the_default_body(self):
        drop = gvariants("case-label.drop-default")
        self.assertEqual([v.site for v in drop], ["L49", "L50"])
        self.assertIn("    case 0:\n        best += 1;\n        break;\n    case 5:\n    default:\n", rules.apply_edits(GSRC, drop[0].edits))
        add = gvariants("case-label.add-default")
        self.assertEqual([v.site for v in add], ["L51:1", "L51:3", "L51:4", "L51:6"])  # the gaps, and one above
        self.assertIn("    case 5:\n    case 6:\n    default:\n", rules.apply_edits(GSRC, add[-1].edits))
        self.assertEqual(rules._int_literal("0x1F"), 31)
        self.assertEqual(rules._int_literal("8U"), 8)
        self.assertIsNone(rules._int_literal("KIND_NONE"))

    def test_multiply_and_shift(self):
        """A multiply by 2 to 256 against a shift, both ways (off by default). Every copy of an expression on a line
        changes together (a macro argument is copied into its expansion), and a line with more than one gets one more
        variant."""
        to_shift = variants("mul-shift.to-shift", SSRC, SNODES)
        self.assertEqual([v.site for v in to_shift], ["L7:118", "L8:140", "L11:233", "L11:241", "L11:271", "L20:482", "L11.line"])
        out = lambda v: rules.apply_edits(SSRC, v.edits)  # noqa: E731
        self.assertIn("    w = x << 2;\n", out(to_shift[0]))
        self.assertIn("    cells[0] = (y << 3) + n;\n", out(to_shift[1]))           # the literal first; parentheses under +
        self.assertIn("(y << 2 > 0 ? y << 2 : 0)", out(to_shift[3]))                  # both copies
        self.assertIn("    return w + (1 << 3) + (y << 8);\n", out(to_shift[5]))
        self.assertIn("    rect_put(r, x << 1, (y << 2 > 0 ? y << 2 : 0), (x + n) << 1);\n", out(to_shift[6]))
        # not a site: a float parameter, a float cast, 3, a factor with a suffix (4U), a constant (1 << 3)
        for v in to_shift:
            self.assertIn("    w += n * 4U;\n", out(v))
            self.assertNotIn("scale << ", out(v))
            self.assertNotIn("(float)n << ", out(v))
            self.assertIn("i < n * 3;", out(v))
        to_mul = variants("mul-shift.to-mul", SSRC, SNODES)
        self.assertEqual([v.site for v in to_mul], ["L9:178", "L10:209", "L18:431", "L18:426"])
        self.assertIn("    cells[1] = (x + r->left) * 4;\n", out(to_mul[0]))
        self.assertIn("    cells[2] = r->bottom * 32;\n", out(to_mul[1]))
        self.assertIn("    w += (x << 2) * 2;\n", out(to_mul[2]))               # a shift operand keeps its parentheses
        self.assertIn("    w += x * 4 << 1;\n", out(to_mul[3]))
        # not a site: a shift by a variable (cells[i & 3] << n), by 9, or of a constant
        self.assertFalse([v for v in to_mul if "<< n" not in out(v) or "<< 9" not in out(v) or "(1 << 3)" not in out(v)])
        for v in to_shift + to_mul:  # off by default, so the device test does not see them
            self.assertEqual(out(v).count("("), out(v).count(")"), v.site)
            self.assertEqual(out(v).count("\n"), SSRC.count("\n"), v.site)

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
    def test_the_recordings_are_current(self):
        with tempfile.TemporaryDirectory() as td:
            self.assertEqual(sorted(rules.query_nodes(SRC, td)), sorted(NODES))
            self.assertEqual(sorted(rules.query_nodes(GSRC, td)), sorted(GNODES))
            self.assertEqual(sorted(rules.query_nodes(SSRC, td)), sorted(SNODES))

    def test_a_declarative_rule(self):
        with tempfile.TemporaryDirectory() as td:
            T = rules.Tree(SRC, td)
            vs = list(rules.d_variants(T, td))
            self.assertEqual(sorted((v.rule, v.note) for v in vs),
                             [("eq-swap.eq", "`node->id == id` -> `id == node->id`"), ("truthy.drop-ne0", "`node != 0` -> `node`")])
            self.assertEqual(list(rules.d_variants(T, td, rules.enabled_rules(rules.all_rules()))), [])  # both are off by default


if __name__ == "__main__":
    unittest.main()
