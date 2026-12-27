"""Tests of the IR rewrite of float-to-unsigned conversions (port/tools/idorewrite.py) and of its count check
(port/tools/idoconvcheck.py). Each form that the rewrite must refuse has a test."""
import json
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

import checkutil  # noqa: F401 (puts port/tools on the path)
import applecheck
import gamedefs
import idoconvcheck
import idorewrite as rw

HEAD = 'define i32 @f(float %0, double %1) #0 {\n'
TAIL = '  ret i32 0\n}\n'


def body(*lines):
    return HEAD + "".join("  %s\n" % line for line in lines) + TAIL


class Rewrite(unittest.TestCase):
    def test_constrained_widths(self):
        text = body(
            '%3 = call i8 @llvm.experimental.constrained.fptoui.i8.f32(float %0, metadata !"fpexcept.maytrap") #2',
            '%4 = tail call i16 @llvm.experimental.constrained.fptoui.i16.f32(float %0, metadata !"fpexcept.strict") #2, !dbg !7',
            '%5 = call i32 @llvm.experimental.constrained.fptoui.i32.f64(double %1, metadata !"fpexcept.maytrap") #2')
        out, n = rw.rewrite(text)
        self.assertEqual(n, 3)
        self.assertIn("%ido.f2u.0 = call i32 @port_idoF2U(float %0) #2", out)
        self.assertIn("%3 = trunc i32 %ido.f2u.0 to i8", out)
        self.assertIn("%ido.f2u.1 = call i32 @port_idoF2U(float %0) #2, !dbg !7", out)
        self.assertIn("%4 = trunc i32 %ido.f2u.1 to i16, !dbg !7", out)
        self.assertIn("%5 = call i32 @port_idoD2U(double %1) #2", out)
        self.assertIn("declare i32 @port_idoF2U(float)", out)
        self.assertIn("declare i32 @port_idoD2U(double)", out)
        self.assertNotIn("constrained.fptoui", out)

    def test_plain_and_constant_operand(self):
        out, n = rw.rewrite(body('%3 = fptoui float %0 to i16, !dbg !9',
                                 '%4 = fptoui double -2.500000e+00 to i32'))
        self.assertEqual(n, 2)
        self.assertIn("%ido.f2u.0 = call i32 @port_idoF2U(float %0), !dbg !9", out)
        self.assertIn("%4 = call i32 @port_idoD2U(double -2.500000e+00)", out)

    def test_declarations_stay_and_no_conversion(self):
        text = body('%3 = fptosi float %0 to i32') + \
            'declare i8 @llvm.experimental.constrained.fptoui.i8.f32(float, metadata)\n'
        out, n = rw.rewrite(text)
        self.assertEqual((out, n), (text, 0))

    def test_refused_forms(self):
        refused = [
            '%3 = fptoui float %0 to i64',                                    # 64 bits: IDO calls a library routine
            '%3 = fptoui <2 x float> %v to <2 x i32>',                        # a vector
            '%3 = call i64 @llvm.experimental.constrained.fptoui.i64.f32(float %0, metadata !"fpexcept.maytrap")',
            '%3 = call i16 @llvm.experimental.constrained.fptoui.i8.f32(float %0, metadata !"fpexcept.maytrap")',
            '%3 = call i8 @llvm.experimental.constrained.fptoui.i8.f32(double %1, metadata !"fpexcept.maytrap")',
            '%3 = call i8 @llvm.fptoui.sat.i8.f32(float %0)',                 # a saturating conversion
            '%3 = call i8 @something(i8 fptoui (float 1.0 to i8))',           # a constant expression
        ]
        for line in refused:
            with self.subTest(line=line), self.assertRaises(rw.RewriteError):
                rw.rewrite(body(line))

    def test_global_constant_expression_refused(self):
        with self.assertRaises(rw.RewriteError):
            rw.rewrite('@g = global i8 fptoui (float -3.0 to i8)\n')


PHEAD = 'define ptr @g(i32 %0, i64 %1) #0 {\n'
PTAIL = '  ret ptr null\n}\n'


def pbody(*lines):
    return PHEAD + "".join("  %s\n" % line for line in lines) + PTAIL


class ZextPointers(unittest.TestCase):
    """The 64-bit build's rewrite of integer-to-pointer conversions (--zext-pointers)."""

    def test_sign_extension(self):
        out, n = rw.zext_pointers(pbody('%3 = sext i32 %0 to i64', '%4 = inttoptr i64 %3 to ptr, !dbg !5'))
        self.assertEqual(n, 1)
        self.assertIn("%ptr32.0.t = trunc i64 %3 to i32\n  %ptr32.0.z = zext i32 %ptr32.0.t to i64\n"
                      "  %4 = inttoptr i64 %ptr32.0.z to ptr, !dbg !5", out)
        self.assertIn("%3 = sext i32 %0 to i64", out)  # the sext stays for its other users

    def test_wide_sum(self):
        # rain.c: (QuadFx **)(gRainDrops + i * sizeof(QuadFx *)), a sign-extended s32 inside a 64-bit sum
        out, n = rw.zext_pointers(pbody('%3 = sext i32 %0 to i64', '%a = zext i32 %1 to i64', '%m = mul i64 %a, 4',
                                        '%4 = add nsw i64 %3, %m, !dbg !7', '%5 = inttoptr i64 %4 to ptr',
                                        '%s = sub i64 %4, 8', '%x = and i64 %s, -16', '%y = or i64 %x, 1',
                                        '%z = xor i64 %y, 3', '%w = shl i64 %z, 2', '%6 = inttoptr i64 %w to ptr'))
        self.assertEqual(n, 2)
        for k, val in enumerate(("%4", "%w")):
            self.assertIn("%%ptr32.%d.t = trunc i64 %s to i32" % (k, val), out)

    def test_chain_stops(self):
        # Each of these can give low 32 bits that are not the N64's, or comes from where the rewrite cannot see.
        # ((base + sizeof(u32)) / 2) with base (s32)0x80001000: the host gives 0xC0000802, the N64 0x40000802.
        stops = [
            ('%3 = sext i32 %0 to i64', '%4 = add i64 %3, 4', '%5 = udiv i64 %4, 2'),
            ('%3 = sext i32 %0 to i64', '%5 = sdiv i64 %3, 2'),
            ('%3 = sext i32 %0 to i64', '%4 = add i64 %3, 4', '%5 = lshr i64 %4, 1'),
            ('%3 = sext i32 %0 to i64', '%5 = ashr i64 %3, 1'),
            ('%3 = sext i32 %0 to i64', '%5 = urem i64 %3, 7'),
            ('%3 = ptrtoint ptr %p to i64', '%5 = add i64 %3, 4'),
            ('%3 = sext i32 %0 to i64', '%5 = shl i64 %3, %n'),
            ('%5 = load i64, ptr %p',),
            ('%3 = sext i32 %0 to i64', '%5 = add i64 %3, %1'),   # %1: an argument
            ('%5 = zext i40 %x to i64',),
            ('%5 = phi i64 [ 0, %a ], [ 4, %b ]',),
        ]
        for lines in stops:
            with self.subTest(lines=lines), self.assertRaisesRegex(rw.RewriteError, "is not a chain"):
                rw.zext_pointers(pbody(*lines, '%6 = inttoptr i64 %5 to ptr'))

    def test_zero_extension_stays(self):
        text = pbody('%3 = zext i32 %0 to i64', '%4 = inttoptr i64 %3 to ptr', '%5 = zext i16 %x to i64',
                     '%6 = inttoptr i64 %5 to ptr', '%7 = inttoptr i32 %0 to ptr', '%8 = inttoptr i64 %9 to ptr',
                     '%9 = zext i32 %0 to i64')  # %9 is defined after its use, in a later block
        out, n = rw.zext_pointers(text)
        self.assertEqual((out, n), (text, 0))

    def test_constants(self):
        text = ('@a = global ptr inttoptr (i64 -1 to ptr), align 8\n'
                '@b = global [2 x ptr] [ptr inttoptr (i64 -2 to ptr), ptr inttoptr (i64 2147483648 to ptr)]\n'
                '@c = global ptr inttoptr (i64 -2147483648 to ptr)\n'
                '@d = global ptr inttoptr (i32 -1 to ptr)\n'
                + pbody('%3 = icmp eq ptr %p, inttoptr (i64 -1 to ptr)', '%4 = inttoptr i64 -5 to ptr',
                        '%5 = inttoptr i64 4294967295 to ptr'))
        out, n = rw.zext_pointers(text)
        self.assertEqual(n, 5)
        self.assertIn("@a = global ptr inttoptr (i64 4294967295 to ptr), align 8", out)
        self.assertIn("[ptr inttoptr (i64 4294967294 to ptr), ptr inttoptr (i64 2147483648 to ptr)]", out)
        self.assertIn("@c = global ptr inttoptr (i64 2147483648 to ptr)", out)
        self.assertIn("@d = global ptr inttoptr (i32 -1 to ptr)", out)
        self.assertIn("icmp eq ptr %p, inttoptr (i64 4294967295 to ptr)", out)
        self.assertIn("%4 = inttoptr i64 4294967291 to ptr", out)
        self.assertIn("%5 = inttoptr i64 4294967295 to ptr", out)

    def test_32_bit_ir_unchanged(self):
        text = pbody('%3 = inttoptr i32 %0 to ptr', '%4 = icmp eq ptr %3, inttoptr (i32 -1 to ptr)',
                     '%5 = inttoptr i32 -1 to ptr')
        self.assertEqual(rw.zext_pointers(text), (text, 0))

    def test_refused_forms(self):
        refused = [
            '%3 = inttoptr i64 -2147483649 to ptr',                         # below the 32-bit range
            '%3 = inttoptr i64 4294967296 to ptr',                          # above it
            '%3 = inttoptr <2 x i64> %v to <2 x ptr>',                      # a vector
            '%3 = inttoptr i128 %v to ptr',
            '%3 = icmp eq ptr %p, inttoptr (i64 add (i64 1, i64 2) to ptr)',  # a constant expression
            '%3 = inttoptr i64 %1 to ptr addrspace(1)',
        ]
        for line in refused:
            with self.subTest(line=line), self.assertRaises(rw.RewriteError):
                rw.zext_pointers(pbody(line))

    def test_no_inttoptr(self):
        text = pbody('%3 = sext i32 %0 to i64', '%4 = getelementptr i8, ptr %p, i64 %3')
        self.assertEqual(rw.zext_pointers(text), (text, 0))


H = 0x100100000000
X86 = 'target triple = "x86_64-unknown-linux-gnu"\n'
ARM = 'target triple = "arm64-apple-macosx11.0.0"\n'


def hmodule(triple, *lines, decls=""):
    return triple + decls + pbody(*lines)


def table(**functions):
    return {name: {"params": params, "ret": "i32", "variadic": False} for name, params in functions.items()}


class HighPointers(unittest.TestCase):
    """R1 of the high mode (--high-pointers): each integer-to-pointer conversion gives H + the low 32 bits, 0 NULL."""

    def test_variable(self):
        out, n = rw.high_pointers(pbody('%3 = sext i32 %0 to i64', '%4 = inttoptr i64 %3 to ptr, !dbg !5'), H)
        self.assertEqual(n, 1)
        self.assertIn("%hp.0.t = trunc i64 %3 to i32\n  %hp.0.z = zext i32 %hp.0.t to i64\n"
                      "  %hp.0.o = or i64 %hp.0.z, 17596481011712\n", out)
        self.assertIn("%hp.0.q = inttoptr i64 %hp.0.o to ptr\n", out)

    def test_zero_stays_null(self):
        # The low 32 bits 0 give NULL, not H.
        out, _ = rw.high_pointers(pbody('%3 = sext i32 %0 to i64', '%4 = inttoptr i64 %3 to ptr, !dbg !5'), H)
        self.assertIn("%hp.0.c = icmp eq i64 %hp.0.z, 0\n", out)
        self.assertIn("%4 = select i1 %hp.0.c, ptr null, ptr %hp.0.q, !dbg !5", out)

    def test_every_conversion(self):
        # Unlike --zext-pointers, a zero extension and a narrow operand get H too.
        out, n = rw.high_pointers(pbody('%3 = zext i32 %0 to i64', '%4 = inttoptr i64 %3 to ptr',
                                        '%5 = inttoptr i32 %0 to ptr', '%6 = trunc i32 %0 to i16',
                                        '%7 = inttoptr i16 %6 to ptr'), H)
        self.assertEqual(n, 3)
        self.assertIn("%hp.1.w = zext i32 %0 to i64\n  %hp.1.t = trunc i64 %hp.1.w to i32", out)
        self.assertIn("%hp.2.w = zext i16 %6 to i64", out)
        self.assertEqual(out.count("ptr null, ptr %hp."), 3)

    def test_constants(self):
        text = ('@a = global ptr inttoptr (i64 -1 to ptr), align 8\n'
                '@b = global [2 x ptr] [ptr inttoptr (i64 2147488308 to ptr), ptr inttoptr (i64 0 to ptr)]\n'
                '@d = global ptr inttoptr (i32 -1 to ptr)\n'
                + pbody('%3 = icmp eq ptr %p, inttoptr (i64 -1 to ptr)', '%4 = inttoptr i64 -5 to ptr',
                        '%5 = inttoptr i64 0 to ptr', '%6 = inttoptr i16 -1 to ptr'))
        out, n = rw.high_pointers(text, H)
        self.assertEqual(n, 8)
        self.assertIn("@a = global ptr inttoptr (i64 %d to ptr), align 8" % (H + 0xFFFFFFFF), out)
        self.assertIn("[ptr inttoptr (i64 %d to ptr), ptr null]" % (H + 0x80001234), out)
        self.assertIn("@d = global ptr inttoptr (i64 %d to ptr)" % (H + 0xFFFFFFFF), out)
        self.assertIn("icmp eq ptr %%p, inttoptr (i64 %d to ptr)" % (H + 0xFFFFFFFF), out)
        self.assertIn("%%4 = inttoptr i64 %d to ptr" % (H + 0xFFFFFFFB), out)
        self.assertIn("%5 = inttoptr i64 0 to ptr", out)            # 0 stays NULL
        self.assertIn("%%6 = inttoptr i64 %d to ptr" % (H + 0xFFFF), out)

    def test_chain_stops(self):
        for lines in (('%3 = sext i32 %0 to i64', '%4 = add i64 %3, 4', '%5 = udiv i64 %4, 2'),
                      ('%3 = ptrtoint ptr %p to i64', '%5 = add i64 %3, 4'),
                      ('%5 = load i64, ptr %p',)):
            with self.subTest(lines=lines), self.assertRaisesRegex(rw.RewriteError, "is not a chain"):
                rw.high_pointers(pbody(*lines, '%6 = inttoptr i64 %5 to ptr'), H)

    def test_refused_forms(self):
        for line in ('%3 = inttoptr i64 4294967296 to ptr', '%3 = inttoptr <2 x i64> %v to <2 x ptr>',
                     '%3 = inttoptr i128 %v to ptr', '%3 = icmp eq ptr %p, inttoptr (i64 add (i64 1, i64 2) to ptr)'):
            with self.subTest(line=line), self.assertRaises(rw.RewriteError):
                rw.high_pointers(pbody(line), H)

    def test_check_refuses_a_conversion_without_h(self):
        for line in ('%4 = inttoptr i64 %3 to ptr', '%4 = inttoptr i64 2147483648 to ptr'):
            with self.subTest(line=line), self.assertRaisesRegex(rw.RewriteError, "left after the rewrite"):
                rw.check_high_pointers(pbody('%3 = zext i32 %0 to i64', line), H)


def call_args(out, callee):
    """The argument list of the call of callee in out."""
    line = next(x for x in out.split("\n") if " call " in x and callee + "(" in x)
    return line[line.index(callee + "(") + len(callee) + 1:line.rindex(")")]


class HighCalls(unittest.TestCase):
    """R2, R4 and R5 of the high mode: i32 arguments that go as i64 with H on top."""

    def test_indirect_register_arguments(self):
        out, c = rw.high_calls(hmodule(X86, '%5 = call i32 %4(i32 noundef %0, ptr noundef %p, i32 noundef 0, '
                                            'i32 noundef -2147478988, float noundef 1.0)'), {}, H)
        self.assertEqual(c["r2_arguments"], 3)
        self.assertEqual(call_args(out, "%4"), "i64 noundef %%hc.0.v, ptr noundef %%p, i64 noundef 0, i64 noundef %d, "
                         "float noundef 1.0" % (H + 0x80001234))
        self.assertIn("%hc.0.z = zext i32 %0 to i64\n  %hc.0.o = or i64 %hc.0.z, 17596481011712\n", out)

    def test_zero_argument_stays_zero(self):
        out, _ = rw.high_calls(hmodule(X86, '%5 = call i32 %4(i32 noundef %0)'), {}, H)
        self.assertIn("%hc.0.c = icmp eq i32 %0, 0\n  %hc.0.v = select i1 %hc.0.c, i64 0, i64 %hc.0.o\n", out)
        out, _ = rw.high_calls(hmodule(X86, '%5 = call i32 %4(i32 noundef 0)'), {}, H)
        self.assertEqual(call_args(out, "%4"), "i64 noundef 0")

    def seven(self, triple):
        # 9 i32 arguments with 2 floats between them: the floats take no integer register
        args = ", ".join(["i32 noundef %d" % k for k in range(1, 4)] + ["float noundef 1.0", "double noundef 2.0"]
                         + ["i32 noundef %d" % k for k in range(4, 10)])
        return rw.high_calls(hmodule(triple, '%5 = call i32 %4(' + args + ')'), {}, H)

    def test_indirect_stack_arguments_x86(self):
        # x86-64: 6 integer registers. The 7th to 9th integer arguments are on the stack and stay 32-bit (R4).
        out, c = self.seven(X86)
        self.assertEqual((c["r2_arguments"], c["r4_stack_kept"]), (6, 3))
        self.assertTrue(call_args(out, "%4").endswith("i64 noundef %d, i32 noundef 7, i32 noundef 8, i32 noundef 9"
                                                       % (H + 6)))

    def test_indirect_stack_arguments_arm64(self):
        # Apple arm64: 8 integer registers. The 9th integer argument is on the stack and stays 32-bit (R4).
        out, c = self.seven(ARM)
        self.assertEqual((c["r2_arguments"], c["r4_stack_kept"]), (8, 1))
        self.assertTrue(call_args(out, "%4").endswith("i64 noundef %d, i64 noundef %d, i32 noundef 9"
                                                       % (H + 7, H + 8)))

    def test_direct_call_by_the_table(self):
        decls = "declare i32 @f(...)\ndeclare i32 @g(i32, i32)\n"
        out, c = rw.high_calls(hmodule(ARM, '%5 = call i32 @f(i32 noundef %0, i32 noundef %0)',
                                       '%6 = call i32 @g(i32 noundef %0, i32 noundef %0)',
                                       '%7 = call i32 @h(i32 noundef %0)', decls=decls),
                               table(f=["ptr", "i32"], g=["i32", "i32"]), H)
        self.assertEqual((c["r2_arguments"], c["r5_arguments"]), (1, 0))
        self.assertEqual(call_args(out, "@f"), "i64 noundef %hc.0.v, i32 noundef %0")
        self.assertEqual(call_args(out, "@g"), "i32 noundef %0, i32 noundef %0")   # the definition takes ints
        self.assertEqual(call_args(out, "@h"), "i32 noundef %0")                     # not in the table: a port function

    def test_x86_unprototyped_call_type(self):
        # x86-64 calls a function with no prototype through a variadic type that lists every argument.
        out, c = rw.high_calls(hmodule(X86, '%5 = call i32 (i32, ptr, ...) @knr(i32 noundef %0, ptr noundef %p)',
                                       decls="declare i32 @knr(...)\n"), table(knr=["ptr", "ptr"]), H)
        self.assertEqual(c["r2_arguments"], 1)
        self.assertIn("call i32 (i64, ptr, ...) @knr(i64 noundef %hc.0.v, ptr noundef %p)", out)

    def steam(self, triple):
        # R5, the form of particle_spawnSteamParticle in blood.c: the prototype says s32 at argument 12, where the
        # definition takes a pointer. With 4 float arguments, argument 12 is the 8th integer argument.
        types = ["ptr", "ptr", "i32", "float", "i32", "i32", "float", "i32", "float", "float", "i32", "i32", "i32", "i32"]
        args = ", ".join("%s noundef %s" % (t, "1.0" if t == "float" else "%p" if t == "ptr" else "0") for t in types)
        decls = "declare void @steam(%s)\n" % ", ".join(types)
        params = list(types)
        params[11] = "ptr"
        return rw.high_calls(hmodule(triple, 'call void @steam(' + args + ')', decls=decls), table(steam=params), H)

    def test_r5_x86_stack(self):
        out, c = self.steam(X86)
        self.assertEqual((c["r2_arguments"], c["r5_arguments"], c["r4_stack_widened"]), (1, 1, 1))
        self.assertIn("i32 noundef 0, i64 noundef 0, i32 noundef 0", call_args(out, "@steam"))

    def test_r5_arm64_register(self):
        out, c = self.steam(ARM)
        self.assertEqual((c["r2_arguments"], c["r5_arguments"], c["r4_stack_widened"]), (1, 1, 0))
        self.assertIn("i32 noundef 0, i64 noundef 0, i32 noundef 0", call_args(out, "@steam"))

    def test_r8_direct_tail(self):
        # R8: each i32 of a variadic tail goes as an i64 with H on top, 0 stays 0. i64, double and ptr do not change.
        out, c = rw.high_calls(hmodule(X86, '%6 = call i32 (ptr, ptr, ...) @fmt(ptr noundef %p, ptr noundef %q, '
                                            'i32 noundef %0, i64 noundef %1, double noundef 2.5, i32 noundef 0, '
                                            'i32 noundef -5, ptr noundef %p)', decls="declare i32 @fmt(ptr, ptr, ...)\n"),
                               {}, H)
        self.assertEqual((c["r8_tail_arguments"], c["r2_arguments"]), (3, 0))
        self.assertIn("call i32 (ptr, ptr, ...) @fmt(ptr noundef %%p, ptr noundef %%q, i64 noundef %%hc.0.v, "
                      "i64 noundef %%1, double noundef 2.5, i64 noundef 0, i64 noundef %d, ptr noundef %%p)"
                      % (H + 0xFFFFFFFB), out)
        self.assertIn("%hc.0.z = zext i32 %0 to i64\n  %hc.0.o = or i64 %hc.0.z, 17596481011712\n"
                      "  %hc.0.c = icmp eq i32 %0, 0\n  %hc.0.v = select i1 %hc.0.c, i64 0, i64 %hc.0.o\n", out)

    def test_r8_indirect_tail(self):
        # At an indirect call the tail is widened too, also past the integer registers (R8 is not limited by R4).
        args = ", ".join(["i32 noundef %d" % k for k in range(1, 7)])
        out, c = rw.high_calls(hmodule(X86, '%5 = call i32 (i32, ...) %4(i32 noundef %0, ' + args + ')'), {}, H)
        self.assertEqual((c["r2_arguments"], c["r8_tail_arguments"], c["r4_stack_kept"]), (1, 6, 0))
        self.assertIn("(i64, ...) %%4(i64 noundef %%hc.0.v, i64 noundef %d, " % (H + 1), out)
        self.assertTrue(call_args(out, "%4").endswith("i64 noundef %d" % (H + 6)))

    def test_r8_tail_of_the_definition(self):
        # x86-64 calls a function with no prototype through a type that lists every argument. When the definition is
        # variadic, its own fixed parameters start the tail.
        out, c = rw.high_calls(hmodule(X86, '%5 = call i32 (ptr, i32, ...) @tp(ptr noundef %p, i32 noundef %0)',
                                       decls="declare i32 @tp(...)\n"),
                               {"tp": {"params": ["ptr"], "ret": "i32", "variadic": True}}, H)
        self.assertEqual(c["r8_tail_arguments"], 1)
        self.assertIn("call i32 (ptr, i64, ...) @tp(ptr noundef %p, i64 noundef %hc.0.v)", out)

    def test_r8_no_tail(self):
        # Fixed i32 arguments of a variadic function stay 32-bit, unless R2 widens them.
        text = hmodule(ARM, '%5 = call i32 (i32, ...) @va(i32 noundef %0, double noundef 1.0)',
                       decls="declare i32 @va(i32, ...)\n")
        out, c = rw.high_calls(text, {"va": {"params": ["i32"], "ret": "i32", "variadic": True}}, H)
        self.assertEqual((out, c["r8_tail_arguments"]), (text, 0))

    def test_local_definition_first(self):
        text = (X86 + 'define internal i32 @s(ptr %0) {\n  ret i32 0\n}\n'
                + pbody('%5 = call i32 @s(i32 noundef %0)'))
        out, c = rw.high_calls(text, table(s=["i32"]), H)   # another object's s is not this one
        self.assertEqual(c["r2_arguments"], 1)

    def test_stale_table(self):
        text = X86 + 'define i32 @f(i32 noundef %0) {\n  ret i32 0\n}\n'
        with self.assertRaisesRegex(rw.RewriteError, "stale"):
            rw.high_rewrite(text, table(f=["ptr"]), H)
        with self.assertRaisesRegex(rw.RewriteError, "no entry for f"):
            rw.high_rewrite(text, table(g=["i32"]), H)
        rw.high_rewrite(text, {"f": {"params": ["i32"], "ret": "i32", "variadic": False}}, H)

    def test_refused(self):
        cases = [
            ('', '%5 = call i32 %4(i32 noundef %0)'),                                   # no target triple
            ('target triple = "x86_64-w64-windows-gnu"\n', '%5 = call i32 %4(i32 noundef %0)'),
            (X86, '%5 = call i32 %4(i32 noundef %0, i128 noundef %w)'),                  # cannot place
            (X86, '%5 = call i32 %4(i32 noundef signext %0)'),                          # an attribute
            (X86, '%5 = call i32 (i32) %4(i32 noundef %0)'),                            # a type that is not variadic
        ]
        for triple, line in cases:
            with self.subTest(line=line, triple=triple), self.assertRaises(rw.RewriteError):
                rw.high_calls(triple + pbody(line), {}, H)

    def test_unchanged(self):
        text = hmodule(X86, 'call void @llvm.memcpy.p0.p0.i64(ptr %p, ptr %q, i64 4, i1 false)',
                       'call void asm sideeffect "nop", ""()', '%5 = call i32 %4(ptr noundef %p, i64 %1)',
                       '%6 = call ptr @f(i32 noundef %0)')
        self.assertEqual(rw.high_calls(text, {}, H), (text, dict.fromkeys(rw.HIGH_KEYS + rw.INFO_KEYS, 0)))


class AppleNarrowCalls(unittest.TestCase):
    """R9 uses the narrow fixed parameters of four Apple arm64 definitions."""

    def test_definition_extensions_and_stale_table(self):
        ir = ARM + "define void @f(i8 noundef zeroext %a, ptr %p, i16 signext %b, ...) {\n  ret void\n}\n"
        entry = rw.definition_entries(ir)["f"]
        self.assertEqual(entry, {"params": ["i8", "ptr", "i16"], "ret": "void", "variadic": True,
                                 "extensions": ["zeroext", None, "signext"]})
        with self.assertRaisesRegex(rw.RewriteError, "stale"):
            rw.check_table(ir.replace("signext", "zeroext"), {"f": entry})

    def test_r9_register_stack_and_pointer(self):
        for name in ("particle_spawnImpactMark", "particle_spawnJitterParticle",
                     "particle_newStyleParticle", "particle_newSpriteEmitter"):
            with self.subTest(name=name):
                middle = "i32 7, " * 6
                params = "".join(f"i32 %x{i}, " for i in range(6))
                defs = rw.definition_entries(f"define void @{name}(i8 zeroext %a, ptr %p, {params}i16 signext %b) {{")
                text = hmodule(ARM, f"call void @{name}(i32 noundef %0, i32 0, {middle}i32 -65537), !dbg !7")
                out, counts = rw.high_calls(text, defs, H)
                self.assertEqual((counts["r9_narrow_arguments"], counts["r2_arguments"]), (2, 1))
                self.assertIn("%hn.0 = trunc i32 %0 to i8", out)
                self.assertIn("%hn.1 = trunc i32 -65537 to i16", out)
                self.assertIn(f"call void @{name}(i8 noundef zeroext %hn.0, i64 0, {middle}i16 signext %hn.1), !dbg !7", out)

    def test_r9_variadic_boundary(self):
        name = "particle_spawnImpactMark"
        defs = rw.definition_entries(f"define void @{name}(i16 zeroext %x, i8 signext %y) {{")
        text = hmodule(ARM, f"call void (i32, ...) @{name}(i32 65537, i32 1)")
        out, counts = rw.high_calls(text, defs, H)
        self.assertEqual((counts["r9_narrow_arguments"], counts["r8_tail_arguments"]), (1, 1))
        self.assertIn("%hn.0 = trunc i32 65537 to i16", out)
        self.assertIn(f"call void (i16, ...) @{name}(i16 zeroext %hn.0, i64 {H + 1})", out)

    def test_r9_scope(self):
        name = "particle_newStyleParticle"
        defs = rw.definition_entries(f"define void @{name}(i8 signext %a) {{")
        line = f"call void @{name}(i32 %0)"
        for triple in (X86, 'target triple = "aarch64-linux-gnu"\n', 'target triple = "x86_64-apple-macosx11"\n', ''):
            text = hmodule(triple, line)
            with self.subTest(triple=triple):
                self.assertEqual(rw.high_calls(text, defs, H)[0], text)
        text = hmodule(ARM, line)
        self.assertEqual(rw.zext_calls(text, defs), (text, 0))
        self.assertEqual(rw.high_calls(text, {}, H)[0], text)
        other = hmodule(ARM, "call void @other(i32 %0)", f"call void @{name}(i8 signext %1)")
        self.assertEqual(rw.high_calls(other, dict(defs, other=defs[name]), H)[0], other)
        indirect = hmodule(ARM, f"call void %{name}(i32 1)")
        self.assertEqual(rw.high_calls(indirect, defs, H), rw.high_calls(indirect, {}, H))
        local = ARM + f"define internal void @{name}(i8 signext %a) {{\n  ret void\n}}\n" + pbody(line)
        self.assertEqual(rw.high_calls(local, defs, H)[0], local)

    def test_r9_missing_extension(self):
        text = hmodule(ARM, "call void @particle_spawnImpactMark(i32 1)")
        with self.assertRaisesRegex(rw.RewriteError, "extension"):
            rw.high_calls(text, table(particle_spawnImpactMark=["i8"]), H)

    def test_r9_definition_in_caller(self):
        name = "particle_spawnJitterParticle"
        ir = (ARM + f"define void @{name}(i8 signext %a) {{\n  ret void\n}}\n"
              + pbody(f"call void @{name}(i32 -128)"))
        out, counts = rw.high_rewrite(ir, rw.definition_entries(ir), H)
        self.assertEqual(counts["r9_narrow_arguments"], 1)
        self.assertIn("%hn.0 = trunc i32 -128 to i8", out)
        self.assertEqual(call_args(out, "@" + name), "i8 signext %hn.0")

    def test_r9_rejects_unknown_attributes(self):
        name = "particle_newSpriteEmitter"
        defs = rw.definition_entries(f"define void @{name}(i16 signext %a) {{")
        text = hmodule(ARM, f"call void @{name}(i32 inreg %0)")
        with self.assertRaisesRegex(rw.RewriteError, "attributes"):
            rw.high_calls(text, defs, H)

    def test_apple_check_scopes_truncations_to_the_caller(self):
        name = "particle_spawnImpactMark"
        defs = table(particle_spawnImpactMark=["i32"] * 7 + ["i8"] * 3)
        defs[name]["extensions"] = [None] * 7 + ["zeroext"] * 3
        call = f'call i32 @{name}(' + 'i32 0, ' * 7 + 'i32 42, i32 2, i32 3), !dbg !7'
        before = hmodule(ARM, call) + body("%hn.0 = trunc i32 42 to i8") + "!7 = !DILocation(line: 619)\n"
        after, _ = rw.high_calls(before, defs, H)
        # Only the second function still truncates the right value.
        wrong = after.replace("trunc i32 42", "trunc i32 0", 1)
        registers = [f"x{i}" for i in range(8)]
        locations = {("i32",) * 10: registers + [0, 4], tuple(defs[name]["params"]): registers + [0, 1]}
        with patch.object(applecheck, "places", lambda clang, types: locations[types]):
            self.assertEqual(len(list(applecheck.compare(None, "sightbeam.c", before, after, defs))), 1)
            with self.assertRaisesRegex(SystemExit, "sightbeam.c:619: R9 failed at argument 8"):
                list(applecheck.compare(None, "sightbeam.c", before, wrong, defs))

    def test_apple_check_rejects_r9_mutants(self):
        old = [rw.parse_arg("i32 noundef %0")]

        def check(arg, value="%0", width="i8"):
            return applecheck.check_narrow("test", "f", old, [rw.parse_arg(arg)], ["i8"], ["zeroext"],
                                           {("f", "%hn.0"): (value, width)})

        good = "i8 noundef zeroext %hn.0"
        self.assertEqual(check(good), [0])
        for mutant in ("i32 noundef %0", "i16 noundef zeroext %hn.0", "i8 noundef signext %hn.0",
                       "i8 noundef %hn.0", "i8 zeroext %hn.0", "i8 noundef zeroext %hn.1"):
            with self.subTest(mutant=mutant), self.assertRaisesRegex(SystemExit, "R9 failed"):
                check(mutant)
        with self.assertRaisesRegex(SystemExit, "R9 failed"):
            check(good, value="%1")
        with self.assertRaisesRegex(SystemExit, "R9 failed"):
            check(good, width="i16")


class ZextCalls(unittest.TestCase):
    """R2 with H = 0 in the plain 64-bit build (--zext-pointers --defs): an i32 argument where the
    definition takes a pointer, or memcpy's size_t, goes as an i64 with its top half 0, at direct calls only."""

    def test_direct_call_by_the_table(self):
        decls = "declare i32 @f(...)\ndeclare i32 @g(i32, i32)\n"
        out, n = rw.zext_calls(hmodule(X86, '%5 = call i32 @f(i32 noundef %0, i32 noundef %0)',
                                       '%6 = call i32 @g(i32 noundef %0, i32 noundef %0)',
                                       '%7 = call i32 @h(i32 noundef %0)', decls=decls),
                               table(f=["ptr", "i32"], g=["i32", "i32"]))
        self.assertEqual(n, 1)
        self.assertIn("  %az.0 = zext i32 %0 to i64\n  %5 = call i32 @f(i64 noundef %az.0, i32 noundef %0)\n", out)
        self.assertEqual(call_args(out, "@g"), "i32 noundef %0, i32 noundef %0")   # the definition takes ints
        self.assertEqual(call_args(out, "@h"), "i32 noundef %0")                     # not in the table: a port function

    def test_constants_are_their_low_32_bits(self):
        out, n = rw.zext_calls(hmodule(X86, 'call void @f(i32 noundef 0, i32 noundef -2147478988, i32 noundef 5)'),
                               table(f=["ptr", "ptr", "ptr"]))
        self.assertEqual(n, 3)
        self.assertEqual(call_args(out, "@f"), "i64 noundef 0, i64 noundef 2147488308, i64 noundef 5")
        self.assertNotIn("zext", out)

    def test_steam_prototype_on_the_stack(self):
        # The form of particle_spawnSteamParticle in blood.c: the prototype says s32 at argument 12, where the
        # definition takes a pointer. The stack argument is widened, unlike in R4 of an indirect call.
        types = ["ptr", "ptr", "i32", "float", "i32", "i32", "float", "i32", "float", "float", "i32", "i32", "i32", "i32"]
        args = ", ".join("%s noundef %s" % (t, "1.0" if t == "float" else "%p" if t == "ptr" else "0") for t in types)
        params = list(types)
        params[11] = "ptr"
        out, n = rw.zext_calls(hmodule(X86, 'call void @steam(' + args + '), !dbg !7',
                                       decls="declare void @steam(%s)\n" % ", ".join(types)), table(steam=params))
        self.assertEqual(n, 1)
        self.assertIn("i32 noundef 0, i64 noundef 0, i32 noundef 0", call_args(out, "@steam"))
        self.assertIn("), !dbg !7", out)

    def test_x86_unprototyped_call_type(self):
        out, n = rw.zext_calls(hmodule(X86, '%5 = call i32 (i32, ptr, ...) @knr(i32 noundef %0, ptr noundef %p)',
                                       decls="declare i32 @knr(...)\n"), table(knr=["ptr", "ptr"]))
        self.assertEqual(n, 1)
        self.assertIn("%5 = call i32 (i64, ptr, ...) @knr(i64 noundef %az.0, ptr noundef %p)", out)

    def test_memcpy_size(self):
        defs = {"memcpy": {"params": ["ptr", "ptr", "i64"], "ret": "ptr", "variadic": False},
                "other": {"params": ["ptr", "ptr", "i64"], "ret": "ptr", "variadic": False}}
        out, n = rw.zext_calls(hmodule(X86, '%5 = call i32 (ptr, ptr, i32, ...) @memcpy(ptr noundef %p, ptr noundef %q, '
                                            'i32 noundef %0)', '%6 = call i32 (ptr, ptr, i32, ...) @memcpy(ptr noundef '
                                            '%p, ptr noundef %q, i32 noundef -4)',
                                       '%7 = call i32 (ptr, ptr, i32, ...) @other(ptr noundef %p, ptr noundef %q, '
                                       'i32 noundef %0)', decls="declare i32 @memcpy(...)\ndeclare i32 @other(...)\n"),
                               defs)
        self.assertEqual(n, 2)
        self.assertIn("%5 = call i32 (ptr, ptr, i64, ...) @memcpy(ptr noundef %p, ptr noundef %q, i64 noundef %az.0)",
                      out)
        self.assertIn("@memcpy(ptr noundef %p, ptr noundef %q, i64 noundef 4294967292)", out)
        self.assertIn("@other(ptr noundef %p, ptr noundef %q, i32 noundef %0)", out)   # only memcpy's size_t

    def test_local_definition_first(self):
        text = (X86 + 'define internal i32 @s(ptr %0) {\n  ret i32 0\n}\n' + pbody('%5 = call i32 @s(i32 noundef %0)'))
        self.assertEqual(rw.zext_calls(text, table(s=["i32"]))[1], 1)   # another object's s is not this one

    def test_unchanged(self):
        # Indirect calls, variadic tails, intrinsics, asm and calls with no i32 at a pointer stay as they are.
        text = hmodule(X86, 'call void @llvm.memcpy.p0.p0.i64(ptr %p, ptr %q, i64 4, i1 false)',
                       'call void asm sideeffect "nop", ""()', '%5 = call i32 %4(i32 noundef %0, i64 %1)',
                       '%6 = call i32 (ptr, ...) @fmt(ptr noundef %p, i32 noundef %0)',
                       '%7 = call ptr @f(ptr noundef %p)', decls="declare i32 @fmt(ptr, ...)\n")
        defs = {"fmt": {"params": ["ptr"], "ret": "i32", "variadic": True},
                "f": {"params": ["ptr"], "ret": "ptr", "variadic": False}}
        self.assertEqual(rw.zext_calls(text, defs), (text, 0))

    def test_stale_table(self):
        text = X86 + 'define i32 @f(i32 noundef %0) {\n  ret i32 0\n}\n'
        with self.assertRaisesRegex(rw.RewriteError, "stale"):
            rw.zext_rewrite(text, table(f=["ptr"]))
        with self.assertRaisesRegex(rw.RewriteError, "no entry for f"):
            rw.zext_rewrite(text, table(g=["i32"]))
        rw.zext_rewrite(text, {"f": {"params": ["i32"], "ret": "i32", "variadic": False}})

    def test_refused(self):
        for line in ('%5 = call i32 @f(i32 noundef signext %0)', '%5 = call i32 (i32) @f(i32 noundef %0)'):
            with self.subTest(line=line), self.assertRaises(rw.RewriteError):
                rw.zext_calls(X86 + pbody(line), table(f=["ptr"]))

    def test_windows_target(self):
        # The rule places no argument, so it has no target rule: the Windows build takes it too.
        out, n = rw.zext_calls(hmodule('target triple = "x86_64-w64-windows-gnu"\n', 'call void @f(i32 noundef %0)'),
                               table(f=["ptr"]))
        self.assertEqual(n, 1)


class HighResults(unittest.TestCase):
    """R3 of the high mode: the pointer result of an indirect call keeps its 64 bits inside the image."""

    def test_indirect_result(self):
        out, c = rw.high_calls(hmodule(X86, '%5 = call ptr %4(), !dbg !3'), {}, H)
        self.assertEqual(c["r3_results"], 1)
        want = ["%hr.0.r = call ptr %4(), !dbg !3",
                "%hr.0.i = ptrtoint ptr %hr.0.r to i64",
                "%hr.0.sp = load ptr, ptr @port_imageStart",
                "%hr.0.s = ptrtoint ptr %hr.0.sp to i64",
                "%hr.0.ep = load ptr, ptr @port_imageEnd",
                "%hr.0.e = ptrtoint ptr %hr.0.ep to i64",
                "%hr.0.a = icmp uge i64 %hr.0.i, %hr.0.s",
                "%hr.0.b = icmp ult i64 %hr.0.i, %hr.0.e",
                "%hr.0.k = and i1 %hr.0.a, %hr.0.b",
                "%hr.0.t = trunc i64 %hr.0.i to i32",
                "%hr.0.z = zext i32 %hr.0.t to i64",
                "%hr.0.o = or i64 %hr.0.z, 17596481011712",
                "%hr.0.c = icmp eq i64 %hr.0.z, 0",
                "%hr.0.q = inttoptr i64 %hr.0.o to ptr",
                "%hr.0.p = select i1 %hr.0.c, ptr null, ptr %hr.0.q",
                "%5 = select i1 %hr.0.k, ptr %hr.0.r, ptr %hr.0.p"]
        self.assertIn("\n".join("  " + x for x in want), out)
        self.assertIn("@port_imageStart = external global ptr", out)
        self.assertIn("@port_imageEnd = external global ptr", out)

    def test_direct_result_unchanged(self):
        text = hmodule(X86, '%5 = call ptr @f()', '%6 = call i32 %4()')
        out, c = rw.high_calls(text, table(f=[]), H)
        self.assertEqual((out, c["r3_results"]), (text, 0))


class HighCommand(unittest.TestCase):
    def test_options(self):
        with tempfile.TemporaryDirectory() as tmp:
            defs = Path(tmp) / "defs.json"
            defs.write_text('{"functions": {}}')
            self.assertEqual(rw.parse_high(["--high-pointers=0x100100000000", "--defs=%s" % defs]), (H, {}))
            for bad in (["--high-pointers=0x100100001000", "--defs=%s" % defs], ["--high-pointers=0", "--defs=%s" % defs],
                        ["--high-pointers=0x100100000000"]):
                with self.subTest(bad=bad), self.assertRaises(SystemExit):
                    rw.parse_high(bad)


class DefinitionTable(unittest.TestCase):
    """The table of the game's definitions for R2 (port/tools/gamedefs.py)."""

    def test_entries(self):
        text = ('define dso_local noundef ptr @f(ptr noundef nonnull align 4 %0, i32 noundef %1, ...) #0 {\n'
                'define internal void @s(ptr %0) {\n'
                'define available_externally i32 @inl(i32 %0) {\n'
                'define dso_local { i64, i64 } @pair(<2 x float> %0, ptr byval(%struct.S) align 8 %1) {\n'
                'declare i32 @d(ptr)\n')
        self.assertEqual(rw.definition_entries(text), {
            "f": {"ret": "ptr", "params": ["ptr", "i32"], "variadic": True},
            "pair": {"ret": "{ i64, i64 }", "params": ["<2 x float>", "ptr"], "variadic": False}})

    def test_game_objects_only(self):
        with tempfile.TemporaryDirectory() as tmp:
            entries = [{"directory": tmp, "file": "/s/a.c", "command": "clang -O3 -o CMakeFiles/game.dir/s/a.c.o -c /s/a.c"},
                       {"directory": tmp, "file": "/s/a.c", "arguments": ["clang", "-o", "CMakeFiles/game_taskset.dir/a.o",
                                                                           "-c", "/s/a.c"]},
                       {"directory": tmp, "file": "/p/h.c", "command": "clang -o CMakeFiles/port_host.dir/h.c.o -c /p/h.c"}]
            (Path(tmp) / "compile_commands.json").write_text(json.dumps(entries))
            found = gamedefs.game_commands(tmp)
        self.assertEqual([(src, args[-1]) for _, args, src in found], [("/s/a.c", "/s/a.c")])

    def test_front_end(self):
        cmd = gamedefs.front_end(["clang", "-O3", "-MD", "-MT", "x", "-MF", "x.d", "-o", "a.o", "-c", "a.c"], "a.ll", "a.d")
        self.assertEqual(cmd, ["clang", "-O3", "-o", "a.ll", "-S", "-emit-llvm", "-Xclang", "-disable-llvm-passes",
                               "a.c", "-MD", "-MF", "a.d", "-MT", "gamedefs"])

    def test_merge(self):
        e = {"ret": "void", "params": ["ptr"], "variadic": False}
        self.assertEqual(gamedefs.merge([("a.c", {"f": e}), ("b.c", {"f": e, "a": e})]), {"a": e, "f": e})
        with self.assertRaisesRegex(SystemExit, "f is defined as"):
            gamedefs.merge([("a.c", {"f": e}), ("b.c", {"f": dict(e, params=["i32"])})])


class Command(unittest.TestCase):
    def test_split(self):
        args = ["-DX=1", "-Ia", "-O3", "-MD", "-MT", "o/a.c.o", "-MF", "o/a.c.o.d", "-o", "o/a.c.o", "-c", "src/a.c"]
        self.assertEqual(rw.split_command(args), ("o/a.c.o", "src/a.c"))

    def test_not_a_compile(self):
        self.assertIsNone(rw.split_command(["-o", "conker", "a.o", "b.o"]))
        self.assertIsNone(rw.split_command(["-E", "a.c"]))
        self.assertIsNone(rw.split_command(["-c", "a.c", "b.c", "-o", "x.o"]))


class Check(unittest.TestCase):
    def tree(self, tmp, counts):
        game = Path(tmp) / "CMakeFiles" / "game.dir" / "src"
        game.mkdir(parents=True)
        for i, n in enumerate(counts):
            (game / ("f%d.c.o" % i)).write_bytes(b"")
            if n is not None:
                (game / ("f%d.c.o.ido" % i)).write_text("%d\n" % n)
        limits = Path(tmp) / "idoconv.txt"
        limits.write_text("# test\nido_conversions 5\n")
        return str(limits)

    def test_equal_passes(self):
        with tempfile.TemporaryDirectory() as tmp:
            limits = self.tree(tmp, [2, 0, 3])
            self.assertEqual(idoconvcheck.main(["--builds", tmp, "--limits", limits]), 0)

    def test_other_count_fails(self):
        for counts in ([2, 0, 4], [1, 0, 3]):
            with self.subTest(counts=counts), tempfile.TemporaryDirectory() as tmp:
                limits = self.tree(tmp, counts)
                self.assertEqual(idoconvcheck.main(["--builds", tmp, "--limits", limits]), 1)

    def test_object_without_count_fails(self):
        with tempfile.TemporaryDirectory() as tmp:
            limits = self.tree(tmp, [2, None, 3])
            self.assertEqual(idoconvcheck.main(["--builds", tmp, "--limits", limits]), 1)

    def tree64(self, tmp, zexts, calls=None):
        limits = self.tree(tmp, [1] * len(zexts))
        (Path(tmp) / "CMakeCache.txt").write_text("PORT_64BIT:BOOL=ON\n")
        game = Path(tmp) / "CMakeFiles" / "game.dir" / "src"
        for i, n in enumerate(zexts):
            if n is not None:
                (game / ("f%d.c.o.zext" % i)).write_text("%d\n" % n)
        for i, n in enumerate(calls if calls is not None else [1] * len(zexts)):
            if n is not None:
                (game / ("f%d.c.o.argzext" % i)).write_text("%d\n" % n)
        Path(limits).write_text("ido_conversions %d\npointer_zexts 7\ncall_arg_zexts 2\n" % len(zexts))
        return limits

    def test_64bit_tree_checks_zexts(self):
        for zexts, result in (([3, 4], 0), ([3, 5], 1), ([3, None], 1)):
            with self.subTest(zexts=zexts), tempfile.TemporaryDirectory() as tmp:
                limits = self.tree64(tmp, zexts)
                self.assertEqual(idoconvcheck.main(["--builds", tmp, "--limits", limits]), result)

    def test_64bit_tree_checks_call_zexts(self):
        for calls, result in (([2, 0], 0), ([2, 1], 1), ([2, None], 1)):
            with self.subTest(calls=calls), tempfile.TemporaryDirectory() as tmp:
                limits = self.tree64(tmp, [3, 4], calls)
                self.assertEqual(idoconvcheck.main(["--builds", tmp, "--limits", limits]), result)

    def test_32bit_tree_has_no_zexts(self):
        with tempfile.TemporaryDirectory() as tmp:
            limits = self.tree(tmp, [2, 3])
            (Path(tmp) / "CMakeCache.txt").write_text("PORT_64BIT:BOOL=OFF\n")
            self.assertEqual(idoconvcheck.main(["--builds", tmp, "--limits", limits]), 0)

    def test_64bit_tree_ignores_ido_counts(self):
        # The 64-bit build is not complete, so its .ido sum is not the 32-bit gate's number (here 2 against 99).
        with tempfile.TemporaryDirectory() as tmp:
            limits = self.tree64(tmp, [3, 4])
            Path(limits).write_text("ido_conversions 99\npointer_zexts 7\ncall_arg_zexts 2\n")
            self.assertEqual(idoconvcheck.main(["--builds", tmp, "--limits", limits]), 0)

    def test_write_zexts(self):
        with tempfile.TemporaryDirectory() as tmp:
            limits = self.tree64(tmp, [2, 2], [3, 0])
            Path(limits).write_text("ido_conversions 99\npointer_zexts 7\ncall_arg_zexts 9\n")
            self.assertEqual(idoconvcheck.main(["--builds", tmp, "--limits", limits, "--write"]), 0)
            self.assertEqual(Path(limits).read_text(), "ido_conversions 99\npointer_zexts 4\ncall_arg_zexts 3\n")

    def tree_window(self, tmp, counts):
        limits = self.tree(tmp, [1] * len(counts))
        (Path(tmp) / "CMakeCache.txt").write_text("PORT_64BIT:BOOL=ON\nPORT_WINDOW_H:BOOL=ON\n")
        game = Path(tmp) / "CMakeFiles" / "game.dir" / "src"
        for i, n in enumerate(counts):
            if n is not None:
                (game / ("f%d.c.o.high" % i)).write_text(
                    "".join("%s %d\n" % (k, n) for k in rw.WINDOW_KEYS)
                    + "r9_narrow_arguments 0\ninfo_direct_result_not_pointer 9\n")
        Path(limits).write_text("pointer_zexts 99\n" + "".join("window_%s 5\n" % k for k in rw.WINDOW_KEYS))
        return limits

    def test_window_tree_checks_high_counts(self):
        for counts, result in (([2, 3], 0), ([2, 4], 1), ([2, None], 1)):
            with self.subTest(counts=counts), tempfile.TemporaryDirectory() as tmp:
                limits = self.tree_window(tmp, counts)
                self.assertEqual(idoconvcheck.main(["--builds", tmp, "--limits", limits]), result)

    def test_linux_window_rejects_r9(self):
        with tempfile.TemporaryDirectory() as tmp:
            limits = self.tree_window(tmp, [5])
            side = next(Path(tmp).rglob("*.high"))
            side.write_text(side.read_text().replace("r9_narrow_arguments 0", "r9_narrow_arguments 1"))
            self.assertEqual(idoconvcheck.main(["--builds", tmp, "--limits", limits]), 1)

    def test_write_window(self):
        with tempfile.TemporaryDirectory() as tmp:
            limits = self.tree_window(tmp, [1, 1])
            self.assertEqual(idoconvcheck.main(["--builds", tmp, "--limits", limits, "--write"]), 0)
            self.assertEqual(Path(limits).read_text(),
                             "pointer_zexts 99\n" + "".join("window_%s 2\n" % k for k in rw.WINDOW_KEYS))

    def test_write(self):
        with tempfile.TemporaryDirectory() as tmp:
            limits = self.tree(tmp, [2, 2])
            self.assertEqual(idoconvcheck.main(["--builds", tmp, "--limits", limits, "--write"]), 0)
            self.assertIn("ido_conversions 4", Path(limits).read_text())


if __name__ == "__main__":
    unittest.main()
