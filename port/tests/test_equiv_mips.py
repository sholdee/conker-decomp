"""The interpreter of the equivalence tool (port/tools/equiv/mips.py, fpu.py) on instructions with known results.

Each vector encodes its words here, runs them at 0x80001000 and checks the registers, memory or trap that the
VR4300 manual (U10504EJ7V0UM00) gives. Every instruction that the survey counts on the path of the routines that
need C (port/docs/research/hasm-equiv.md, "The interpreter": 101 kinds) must have a vector.
"""
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools" / "equiv"))
import fpu  # noqa: E402
import mips  # noqa: E402
from fpu import f2b  # noqa: E402

SURVEY = ("abs.s add.s addiu addu and andi bc1f bc1fl bc1t bc1tl beq bne c.eq.s c.ole.s c.olt.s c.ule.s c.ult.s "
          "div.s j jal jr lui lw lwc1 mfc1 mov.s mtc1 mul.s neg.s or ori sll sub.s subu sw swc1 "
          "add addi sub slt slti sltiu sltu xor xori nor srl sra srav sllv srlv mult div divu mflo mfhi "
          "dsll dsll32 dsllv dsrl dsrl32 dsrlv dsra32 ld sd ldl ldr sdl sdr dmtc1 ddiv dmult daddiu "
          "lb lbu lh lhu sb sh lwl lwr swl beql bnel bgez bgtz bgtzl blez bltz bltzl jalr "
          "cvt.s.w cvt.w.s trunc.w.s floor.w.s sqrt.s ldc1 sdc1 mov.d c.eq.d c.lt.s").split()
BASE, DATA = 0x80001000, 0x80002000
T0, T1, T2, V0, V1, A0, RA = 8, 9, 10, 2, 3, 4, 31
NOP = 0
FUNCT = {v: k for k, v in mips.SPECIAL.items()}
OPC = {v: k for k, v in mips.OPCODE.items()}


def R(name, rs=0, rt=0, rd=0, sa=0):
    return (rs << 21) | (rt << 16) | (rd << 11) | (sa << 6) | FUNCT[name]


def I(name, rs, rt, imm):
    return (OPC[name] << 26) | (rs << 21) | (rt << 16) | (imm & 0xFFFF)


def REGIMM(name, rs, imm):
    return (1 << 26) | (rs << 21) | ({v: k for k, v in mips.REGIMM.items()}[name] << 16) | (imm & 0xFFFF)


def COP1(sub, rt, fs):
    return (17 << 26) | (sub << 21) | (rt << 16) | (fs << 11)


def FP(funct, fd, fs, ft=0, fmt=16):
    return (17 << 26) | (fmt << 21) | (ft << 16) | (fs << 11) | (fd << 6) | funct


def C(cond, fs, ft, fmt=16):
    return FP(48 + mips.COND_NAMES.index(cond), 0, fs, ft, fmt)


def BC1(tf, imm):
    return (17 << 26) | (8 << 21) | (tf << 16) | (imm & 0xFFFF)


RET = [R("jr", RA), NOP]


def run(words, regs=None, fregs=None, mem=None, fcr31=fpu.GAME_FCR31):
    code = {BASE + 4 * i: w for i, w in enumerate(words + RET)}
    m = mips.Machine(code, fcr31)
    m.setreg(RA, mips.sx32(mips.RETURN))
    for k, v in (regs or {}).items():
        m.setreg(k, v)
    for k, v in (fregs or {}).items():
        m.setfreg(k, v)
    for a, data in (mem or {}).items():
        m.mem.put(a, data)
    m.call(BASE)
    return m


class Tested:
    names = set()


def covers(*names):
    Tested.names.update(names)


class IntegerTest(unittest.TestCase):
    def r(self, words, reg=V0, **kw):
        return run(words, **kw).r[reg]

    def test_arithmetic(self):
        covers("add", "addi", "addiu", "addu", "sub", "subu", "daddiu", "lui")
        self.assertEqual(self.r([R("add", T0, T1, V0)], regs={T0: 5, T1: 7}), 12)
        self.assertEqual(self.r([I("addi", T0, V0, 10)], regs={T0: mips.sx32(-3)}), 7)
        self.assertEqual(self.r([I("addiu", T0, V0, 1)], regs={T0: 0x7FFFFFFF}), 0xFFFFFFFF80000000)
        self.assertEqual(self.r([R("addu", T0, T1, V0)], regs={T0: 0x7FFFFFFF, T1: 1}), 0xFFFFFFFF80000000)
        self.assertEqual(self.r([R("sub", T0, T1, V0)], regs={T0: 3, T1: 5}), mips.MASK64 - 1)
        self.assertEqual(self.r([R("subu", T0, T1, V0)], regs={T0: mips.sx32(0x80000000), T1: 1}), 0x7FFFFFFF)
        self.assertEqual(self.r([I("daddiu", T0, V0, 2)], regs={T0: mips.MASK64}), 1)
        self.assertEqual(self.r([I("lui", 0, V0, 0x8000)]), 0xFFFFFFFF80000000)
        for words, regs in (([R("add", T0, T1, V0)], {T0: 0x7FFFFFFF, T1: 1}),
                            ([I("addi", T0, V0, 1)], {T0: 0x7FFFFFFF}),
                            ([R("sub", T0, T1, V0)], {T0: mips.sx32(0x80000000), T1: 1})):
            with self.assertRaises(fpu.Trap) as t:
                run(words, regs=regs)
            self.assertEqual(t.exception.kind, "Ov")

    def test_logic_and_compare(self):
        covers("and", "or", "xor", "nor", "andi", "ori", "xori", "slt", "sltu", "slti", "sltiu")
        regs = {T0: 0xF0F0, T1: 0xFF00}
        self.assertEqual(self.r([R("and", T0, T1, V0)], regs=regs), 0xF000)
        self.assertEqual(self.r([R("or", T0, T1, V0)], regs=regs), 0xFFF0)
        self.assertEqual(self.r([R("xor", T0, T1, V0)], regs=regs), 0x0FF0)
        self.assertEqual(self.r([R("nor", T0, T1, V0)], regs=regs), 0xFFFFFFFFFFFF000F)
        self.assertEqual(self.r([I("andi", T0, V0, 0x8001)], regs={T0: mips.MASK64}), 0x8001)
        self.assertEqual(self.r([I("ori", 0, V0, 0x8001)]), 0x8001)
        self.assertEqual(self.r([I("xori", T0, V0, 0x8001)], regs={T0: 0xFFFF}), 0x7FFE)
        self.assertEqual(self.r([R("slt", T0, T1, V0)], regs={T0: mips.MASK64, T1: 1}), 1)
        self.assertEqual(self.r([R("sltu", T0, T1, V0)], regs={T0: mips.MASK64, T1: 1}), 0)
        self.assertEqual(self.r([I("slti", T0, V0, -4)], regs={T0: mips.sx32(-5)}), 1)
        self.assertEqual(self.r([I("sltiu", T0, V0, 0xFFFF)], regs={T0: 5}), 1)  # imm sign-extends, then unsigned

    def test_shifts(self):
        covers("sll", "srl", "sra", "sllv", "srlv", "srav", "dsll", "dsll32", "dsllv", "dsrl", "dsrl32", "dsrlv",
               "dsra32")
        self.assertEqual(self.r([R("sll", 0, T0, V0, 31)], regs={T0: 1}), 0xFFFFFFFF80000000)
        neg = 0xFFFFFFFF80000000
        self.assertEqual(self.r([R("srl", 0, T0, V0, 4)], regs={T0: neg}), 0x08000000)
        self.assertEqual(self.r([R("sra", 0, T0, V0, 4)], regs={T0: neg}), 0xFFFFFFFFF8000000)
        self.assertEqual(self.r([R("sllv", T1, T0, V0)], regs={T0: 1, T1: 36}), 16)  # 36 & 31
        self.assertEqual(self.r([R("srlv", T1, T0, V0)], regs={T0: neg, T1: 36}), 0x08000000)
        self.assertEqual(self.r([R("srav", T1, T0, V0)], regs={T0: neg, T1: 36}), 0xFFFFFFFFF8000000)
        top = 1 << 63
        self.assertEqual(self.r([R("dsll", 0, T0, V0, 4)], regs={T0: 1}), 16)
        self.assertEqual(self.r([R("dsll32", 0, T0, V0, 0)], regs={T0: 1}), 1 << 32)
        self.assertEqual(self.r([R("dsllv", T1, T0, V0)], regs={T0: 1, T1: 104}), 1 << 40)  # 104 & 63
        self.assertEqual(self.r([R("dsrl", 0, T0, V0, 4)], regs={T0: top}), 1 << 59)
        self.assertEqual(self.r([R("dsrl32", 0, T0, V0, 0)], regs={T0: top}), 0x80000000)
        self.assertEqual(self.r([R("dsrlv", T1, T0, V0)], regs={T0: top, T1: 63}), 1)
        self.assertEqual(self.r([R("dsra32", 0, T0, V0, 0)], regs={T0: top}), 0xFFFFFFFF80000000)

    def test_multiply_divide(self):
        covers("mult", "div", "divu", "mflo", "mfhi", "dmult", "ddiv")
        m = run([R("mult", T0, T1), R("mflo", rd=V0), R("mfhi", rd=V1)], regs={T0: mips.sx32(-3), T1: 5})
        self.assertEqual((m.r[V0], m.r[V1]), (mips.sx32(-15), mips.MASK64))
        m = run([R("div", T0, T1), R("mflo", rd=V0), R("mfhi", rd=V1)], regs={T0: mips.sx32(-7), T1: 2})
        self.assertEqual((m.r[V0], m.r[V1]), (mips.sx32(-3), mips.MASK64))  # toward zero, remainder -1
        m = run([R("div", T0, T1), R("mflo", rd=V0), R("mfhi", rd=V1)], regs={T0: mips.sx32(0x80000000),
                                                                               T1: mips.MASK64})
        self.assertEqual((m.r[V0], m.r[V1]), (0xFFFFFFFF80000000, 0))  # the overflow does not trap
        m = run([R("divu", T0, T1), R("mflo", rd=V0), R("mfhi", rd=V1)], regs={T0: mips.MASK64, T1: 2})
        self.assertEqual((m.r[V0], m.r[V1]), (0x7FFFFFFF, 1))
        m = run([R("dmult", T0, T1), R("mflo", rd=V0), R("mfhi", rd=V1)], regs={T0: mips.MASK64 - 1, T1: 3})
        self.assertEqual((m.r[V0], m.r[V1]), (mips.MASK64 - 5, mips.MASK64))
        m = run([R("ddiv", T0, T1), R("mflo", rd=V0), R("mfhi", rd=V1)], regs={T0: mips.MASK64 - 6, T1: 2})
        self.assertEqual((m.r[V0], m.r[V1]), (mips.MASK64 - 2, mips.MASK64))
        with self.assertRaises(fpu.Trap):
            run([R("div", T0, 0)], regs={T0: 1})

    def test_loads_stores(self):
        covers("lb", "lbu", "lh", "lhu", "lw", "ld", "sb", "sh", "sw", "sd")
        mem = {DATA: bytes([0x80, 0x01, 0x80, 0x02, 0x81, 0x82, 0x83, 0x84, 1, 2, 3, 4, 5, 6, 7, 8])}
        regs = {A0: mips.sx32(DATA)}
        self.assertEqual(self.r([I("lb", A0, V0, 0)], regs=regs, mem=mem), mips.sx32(-128))
        self.assertEqual(self.r([I("lbu", A0, V0, 0)], regs=regs, mem=mem), 0x80)
        self.assertEqual(self.r([I("lh", A0, V0, 0)], regs=regs, mem=mem), mips.sx32(0xFFFF8001))
        self.assertEqual(self.r([I("lhu", A0, V0, 0)], regs=regs, mem=mem), 0x8001)
        self.assertEqual(self.r([I("lw", A0, V0, 4)], regs=regs, mem=mem), 0xFFFFFFFF81828384)
        self.assertEqual(self.r([I("ld", A0, V0, 8)], regs=regs, mem=mem), 0x0102030405060708)
        m = run([I("sb", A0, T0, 0), I("sh", A0, T0, 2), I("sw", A0, T0, 4), I("sd", A0, T1, 8)],
                regs={A0: mips.sx32(DATA), T0: 0x11223344, T1: 0x0102030405060708}, mem={DATA: bytes(16)})
        self.assertEqual(m.mem.get(DATA, 16), bytes.fromhex("4400334411223344 0102030405060708"))
        with self.assertRaises(fpu.Trap) as t:
            run([I("lw", A0, V0, 2)], regs=regs, mem=mem)
        self.assertEqual(t.exception.kind, "AdEL")
        with self.assertRaises(mips.SpecError):  # a byte that the case does not give
            run([I("lw", A0, V0, 16)], regs=regs, mem=mem)

    def test_unaligned(self):
        covers("lwl", "lwr", "ldl", "ldr", "swl", "sdl", "sdr")
        mem = {DATA: bytes(range(0x80, 0x90))}
        regs = {A0: mips.sx32(DATA), V0: 0}
        for k in range(4):  # every alignment of the word pair
            m = run([I("lwl", A0, V0, k), I("lwr", A0, V0, k + 3)], regs=regs, mem=mem)
            self.assertEqual(m.r[V0], mips.sx32(int.from_bytes(bytes(range(0x80 + k, 0x84 + k)), "big")), k)
        for k in range(8):
            m = run([I("ldl", A0, V0, k), I("ldr", A0, V0, k + 7)], regs=regs, mem=mem)
            self.assertEqual(m.r[V0], int.from_bytes(bytes(range(0x80 + k, 0x88 + k)), "big"), k)
        for k in range(8):  # a pair into an unset register reads nothing of it
            m = run([I("ldl", A0, V1, k), I("ldr", A0, V1, k + 7)], regs={A0: mips.sx32(DATA)}, mem=mem)
            self.assertEqual(m.r[V1], int.from_bytes(bytes(range(0x80 + k, 0x88 + k)), "big"), k)
        with self.assertRaises(mips.SpecError):  # alone, an unaligned left load keeps bytes of the register
            run([I("ldl", A0, V1, 1)], regs={A0: mips.sx32(DATA)}, mem=mem)
        with self.assertRaises(mips.SpecError):  # a right load at another place is not the pair
            run([I("ldl", A0, V1, 1), I("ldr", A0, V1, 7)], regs={A0: mips.sx32(DATA)}, mem=mem)
        m = run([I("lwl", A0, V0, 1)], regs={A0: mips.sx32(DATA), V0: 0x11223344}, mem=mem)
        self.assertEqual(m.r[V0], mips.sx32(0x81828344))  # bytes 1-3 into the top, the low byte kept
        m = run([I("lwr", A0, V0, 1)], regs={A0: mips.sx32(DATA), V0: 0x11223344}, mem=mem)
        self.assertEqual(m.r[V0], 0x11228081)  # bytes 0-1 into the bottom
        for k in range(8):
            m = run([I("sdl", A0, T0, k), I("sdr", A0, T0, k + 7)],
                    regs={A0: mips.sx32(DATA), T0: 0x0102030405060708}, mem={DATA: bytes(16)})
            want = bytes(k) + bytes(range(1, 9)) + bytes(8 - k)
            self.assertEqual(m.mem.get(DATA, 16), want, k)
        m = run([I("swl", A0, T0, 1)], regs={A0: mips.sx32(DATA), T0: 0xAABBCCDD}, mem={DATA: bytes(8)})
        self.assertEqual(m.mem.get(DATA, 8), bytes.fromhex("00AABBCC00000000"))


class BranchTest(unittest.TestCase):
    def branch(self, word, regs=None, fregs=None, fcr31=fpu.GAME_FCR31):
        """0: the branch to 5; 1: its delay slot sets v1; 2: the fall-through sets v0 = 7; 5: the target, v0 = 9.
        Returns (v0, v1 or None if the slot did not run)."""
        words = [word, I("addiu", 0, V1, 1), I("addiu", 0, V0, 7)] + RET + [I("addiu", 0, V0, 9)]
        m = run(words, regs=regs, fregs=fregs, fcr31=fcr31)
        return m.r[V0], (m.r[V1] if V1 in m.rset else None)

    def test_conditional(self):
        covers("beq", "bne", "beql", "bnel", "bgez", "bgtz", "bgtzl", "blez", "bltz", "bltzl")
        eq, ne = {T0: 3, T1: 3}, {T0: 3, T1: 4}
        self.assertEqual(self.branch(I("beq", T0, T1, 4), eq), (9, 1))
        self.assertEqual(self.branch(I("beq", T0, T1, 4), ne), (7, 1))
        self.assertEqual(self.branch(I("bne", T0, T1, 4), ne), (9, 1))
        self.assertEqual(self.branch(I("beql", T0, T1, 4), eq), (9, 1))
        self.assertEqual(self.branch(I("beql", T0, T1, 4), ne), (7, None))  # likely, not taken: no slot
        self.assertEqual(self.branch(I("bnel", T0, T1, 4), eq), (7, None))
        self.assertEqual(self.branch(I("bnel", T0, T1, 4), ne), (9, 1))
        neg, zero, pos = {T0: mips.MASK64}, {T0: 0}, {T0: 1}
        self.assertEqual(self.branch(REGIMM("bgez", T0, 4), zero), (9, 1))
        self.assertEqual(self.branch(REGIMM("bgez", T0, 4), neg), (7, 1))
        self.assertEqual(self.branch(REGIMM("bltz", T0, 4), neg), (9, 1))
        self.assertEqual(self.branch(REGIMM("bltzl", T0, 4), zero), (7, None))
        self.assertEqual(self.branch(I("bgtz", T0, 0, 4), zero), (7, 1))
        self.assertEqual(self.branch(I("bgtz", T0, 0, 4), pos), (9, 1))
        self.assertEqual(self.branch(I("bgtzl", T0, 0, 4), zero), (7, None))
        self.assertEqual(self.branch(I("blez", T0, 0, 4), zero), (9, 1))

    def test_jumps(self):
        covers("j", "jal", "jr", "jalr")
        target = ((BASE + 5 * 4) >> 2) & 0x3FFFFFF
        self.assertEqual(self.branch((2 << 26) | target), (9, 1))
        m = run([(3 << 26) | (((BASE + 4 * 4) >> 2) & 0x3FFFFFF), NOP, NOP, NOP, R("addu", RA, 0, V0),
                 R("addu", T2, 0, RA)], regs={T2: mips.sx32(mips.RETURN)})
        self.assertEqual(m.r[V0], mips.sx32(BASE + 8))  # jal links the instruction after its delay slot
        m = run([R("jalr", T0, 0, V1), NOP, NOP, I("addiu", 0, V0, 5)] + RET, regs={T0: mips.sx32(BASE + 12)})
        self.assertEqual((m.r[V0], m.r[V1]), (5, mips.sx32(BASE + 8)))

    def test_jump_through_an_address_stored_in_memory(self):
        # collision_resolveMapWalls stores code addresses in its frame and jumps through them (jr of a loaded
        # register). The stored address must decide where the run goes: here a stored 1 or 2 selects one of two
        # tails, and a stored address outside the loaded code is a spec error.
        def stored(target):
            words = [I("lui", 0, T1, target >> 16), I("ori", T1, T1, target & 0xFFFF), I("sw", 29, T1, 0),
                     I("lw", 29, T2, 0), R("jr", T2), NOP,
                     I("addiu", 0, V0, 1)] + RET + [I("addiu", 0, V0, 2)] + RET
            return run(words, regs={29: mips.sx32(DATA)})
        self.assertEqual(stored(BASE + 4 * 6).r[V0], 1)
        self.assertEqual(stored(BASE + 4 * 9).r[V0], 2)
        with self.assertRaises(mips.SpecError):
            stored(BASE + 0x1000)


class FloatTest(unittest.TestCase):
    def f(self, words, fregs, reg=0, **kw):
        return run(words, fregs=fregs, **kw).f[reg]

    def test_arithmetic(self):
        covers("add.s", "sub.s", "mul.s", "div.s", "sqrt.s", "abs.s", "neg.s", "mov.s")
        x, y = {2: f2b(1.5), 4: f2b(2.25)}, None
        self.assertEqual(self.f([FP(0, 0, 2, 4)], x), f2b(3.75))
        self.assertEqual(self.f([FP(1, 0, 2, 4)], x), f2b(-0.75))
        self.assertEqual(self.f([FP(2, 0, 2, 4)], x), f2b(3.375))
        self.assertEqual(self.f([FP(3, 0, 2, 4)], {2: f2b(1.0), 4: f2b(3.0)}), 0x3EAAAAAB)
        self.assertEqual(self.f([FP(4, 0, 2)], {2: f2b(2.0)}), 0x3FB504F3)
        self.assertEqual(self.f([FP(5, 0, 2)], {2: f2b(-2.0)}), f2b(2.0))
        self.assertEqual(self.f([FP(7, 0, 2)], {2: f2b(2.0)}), f2b(-2.0))
        self.assertEqual(self.f([FP(6, 0, 2)], {2: fpu.DEFAULT_NAN}), fpu.DEFAULT_NAN)  # a move never traps
        self.assertIsNone(y)
        # (16777216 + 1) - 16777216 is 0 in binary32 (ADR 0010)
        self.assertEqual(self.f([FP(0, 0, 2, 4), FP(1, 0, 0, 2)], {2: f2b(16777216.0), 4: f2b(1.0)}), 0)

    def test_conversions(self):
        covers("cvt.s.w", "cvt.w.s", "trunc.w.s", "floor.w.s")
        self.assertEqual(self.f([FP(32, 0, 2, fmt=20)], {2: 16777217}), 0x4B800000)  # a tie: to even
        self.assertEqual(self.f([FP(36, 0, 2)], {2: f2b(2.5)}), 2)
        self.assertEqual(self.f([FP(36, 0, 2)], {2: f2b(3.5)}), 4)
        self.assertEqual(self.f([FP(36, 0, 2)], {2: f2b(2.5)}, fcr31=fpu.GAME_FCR31 | fpu.RP), 3)
        self.assertEqual(self.f([FP(13, 0, 2)], {2: f2b(-2.5)}), 0xFFFFFFFE)
        self.assertEqual(self.f([FP(15, 0, 2)], {2: f2b(-2.5)}), 0xFFFFFFFD)
        with self.assertRaises(fpu.Trap) as t:  # out of the 32-bit range: E (table 8-2)
            run([FP(36, 0, 2)], fregs={2: f2b(2.0 ** 31)})
        self.assertEqual(t.exception.kind, "E")

    def test_moves(self):
        covers("mtc1", "mfc1", "dmtc1", "lwc1", "swc1", "ldc1", "sdc1", "mov.d")
        m = run([COP1(4, T0, 2), COP1(0, V0, 2)], regs={T0: 0x80000000})
        self.assertEqual(m.r[V0], 0xFFFFFFFF80000000)  # mfc1 sign-extends
        # FR=1: each register has 64 bits, odd ones too, and a single operation uses the low word
        m = run([COP1(5, T0, 5), FP(6, 7, 5, fmt=17), COP1(5, T1, 4), COP1(1, V0, 5), COP1(0, V1, 7)],
                regs={T0: 0x1122334455667788, T1: 0})
        self.assertEqual((m.f[7], m.fhi[7], m.f[4], m.fhi[4]), (0x55667788, 0x11223344, 0, 0))
        self.assertEqual((m.r[V0], m.r[V1]), (0x1122334455667788, 0x55667788))  # $f4 did not touch $f5
        mem = {DATA: bytes.fromhex("3FF00000000000003F800000")}
        m = run([I("ldc1", A0, 3, 0), (49 << 26) | (A0 << 21) | (6 << 16) | 8, I("sdc1", A0, 3, 16),
                 (57 << 26) | (A0 << 21) | (6 << 16) | 24], regs={A0: mips.sx32(DATA)}, mem=mem)
        self.assertEqual((m.f[3], m.fhi[3], m.f[6]), (0, 0x3FF00000, 0x3F800000))
        self.assertEqual(m.mem.get(DATA + 16, 12), bytes.fromhex("3FF00000000000003F800000"))
        with self.assertRaises(mips.SpecError):  # the high word is undefined after a single write
            run([COP1(4, T0, 6), I("sdc1", A0, 6, 0)], regs={T0: 1, A0: mips.sx32(DATA)})

    def test_compares_and_branches(self):
        covers("c.eq.s", "c.olt.s", "c.ole.s", "c.ult.s", "c.ule.s", "c.lt.s", "c.eq.d", "bc1t", "bc1f", "bc1tl",
               "bc1fl")
        one, two, nan = f2b(1.0), f2b(2.0), fpu.DEFAULT_NAN
        cases = [("eq", one, one, True), ("eq", one, two, False), ("olt", one, two, True), ("olt", nan, two, False),
                 ("ole", two, two, True), ("ult", nan, two, True), ("ule", two, one, False),
                 ("ule", nan, one, True), ("eq", 0x80000000, 0, True)]
        for cond, a, b, want in cases:
            m = run([C(cond, 2, 4)], fregs={2: a, 4: b})
            self.assertEqual(bool(m.fpu.fcr31 & fpu.COND), want, (cond, a, b))
        with self.assertRaises(fpu.Trap) as t:  # c.lt.s signals on a quiet NaN, and the game enables V
            run([C("lt", 2, 4)], fregs={2: nan, 4: one})
        self.assertEqual(t.exception.kind, "V")
        m = run([COP1(5, T0, 3), COP1(5, T1, 4), C("eq", 3, 4, fmt=17)],
                regs={T0: 0x3FF0000000000000, T1: 0x3FF0000000000000})  # FR=1: odd $f3 is a whole double
        self.assertTrue(m.fpu.fcr31 & fpu.COND)
        b = BranchTest.branch
        self.assertEqual(b(self, BC1(1, 4), fcr31=fpu.GAME_FCR31 | fpu.COND), (9, 1))
        self.assertEqual(b(self, BC1(0, 4), fcr31=fpu.GAME_FCR31 | fpu.COND), (7, 1))
        self.assertEqual(b(self, BC1(3, 4), fcr31=fpu.GAME_FCR31), (7, None))
        self.assertEqual(b(self, BC1(2, 4), fcr31=fpu.GAME_FCR31), (9, 1))

    def test_vr4300_rules(self):
        """The rules of fpu.py's header, each from the manual."""
        def outcome(op, *args, fcr31=fpu.GAME_FCR31):
            f = fpu.FPU(fcr31)
            try:
                return getattr(f, op)(*args), (f.fcr31 >> 2) & 0x1F
            except fpu.Trap as t:
                return t.kind, None
        self.assertEqual(outcome("div", 0, 0), ("V", None))  # invalid, enabled by the game
        self.assertEqual(outcome("div", 0, 0, fcr31=fpu.FS), (fpu.DEFAULT_NAN, 0x10))  # not enabled: the QNaN
        self.assertEqual(outcome("div", f2b(1.0), 0), (0x7F800000, 0x08))  # Z is not enabled: inf, Z flag
        self.assertEqual(outcome("add", 1, f2b(1.0)), ("E", None))  # a denormal operand
        self.assertEqual(outcome("add", fpu.DEFAULT_NAN, f2b(1.0)), ("E", None))  # a quiet NaN operand
        self.assertEqual(outcome("neg", 1), ("E", None))  # neg.s is arithmetic
        tiny = f2b(2.0 ** -70)
        self.assertEqual(outcome("mul", tiny, tiny), (0, 0x03))  # FS: flushed, U and I
        self.assertEqual(outcome("mul", tiny, tiny, fcr31=fpu.FS | fpu.RP), (0x00800000, 0x03))  # table 7-2
        self.assertEqual(outcome("mul", tiny, tiny ^ 0x80000000, fcr31=fpu.FS | fpu.RM), (0x80800000, 0x03))
        self.assertEqual(outcome("mul", tiny, tiny, fcr31=0), ("E", None))  # no FS: E
        near = f2b((1 + 2.0 ** -13) * 2.0 ** -63), f2b((1 - 2.0 ** -13) * 2.0 ** -63)
        self.assertEqual(outcome("mul", *near), (0x00800000, 0x01))  # tiny before rounding, not after
        big = f2b(2.0 ** 100)
        self.assertEqual(outcome("mul", big, big), (0x7F800000, 0x05))  # overflow: O and I
        self.assertEqual(outcome("mul", big, big, fcr31=fpu.FS | fpu.RZ), (0x7F7FFFFF, 0x05))
        self.assertEqual(outcome("sqrt", f2b(-1.0)), ("V", None))
        self.assertEqual(outcome("compare", 2, fpu.DEFAULT_NAN, f2b(1.0)), (False, 0))  # c.eq: quiet

    def test_reference_rule(self):
        """The reference rule of fpu.py's header: denormals as IEEE 754 gives them, whatever FS says."""
        def outcome(op, *args, fcr31=fpu.GAME_FCR31):
            f = fpu.FPU(fcr31, reference=True)
            try:
                return getattr(f, op)(*args), (f.fcr31 >> 2) & 0x1F
            except fpu.Trap as t:
                return t.kind, None
        self.assertEqual(outcome("add", 1, f2b(1.0)), (0x3F800000, 0x01))  # a denormal operand: no E
        self.assertEqual(outcome("neg", 1), (0x80000001, 0))
        self.assertEqual(outcome("add", fpu.DEFAULT_NAN, f2b(1.0)), ("E", None))  # a quiet NaN operand: as before
        tiny = f2b(2.0 ** -70)
        self.assertEqual(outcome("mul", tiny, tiny), (0x200, 0))  # 2^-140, exact: no flags
        self.assertEqual(outcome("mul", tiny, tiny, fcr31=0), (0x200, 0))  # FS does not change it
        odd = f2b(1.5 * 2.0 ** -75), f2b(2.0 ** -75)  # 0.75 * 2^-149
        self.assertEqual(outcome("mul", *odd), (1, 0x03))  # rounded up: U and I
        self.assertEqual(outcome("mul", *odd, fcr31=fpu.FS | fpu.RZ), (0, 0x03))
        self.assertEqual(outcome("mul", odd[0] ^ 0x80000000, odd[1], fcr31=fpu.FS | fpu.RM), (0x80000001, 0x03))
        near = f2b((1 + 2.0 ** -13) * 2.0 ** -63), f2b((1 - 2.0 ** -13) * 2.0 ** -63)
        self.assertEqual(outcome("mul", *near), (0x00800000, 0x01))  # tiny before rounding, not after
        self.assertEqual(outcome("mul", 0x00800000, f2b(0.5)), (0x00400000, 0))  # 2^-127, exact


class CalleeTest(unittest.TestCase):
    """A jal to a C function runs its model (callees.py), then returns to ra with the caller-saved registers
    unset."""
    CALLEE = 0x80003000

    def call(self, after, model, regs=None):
        jal = (OPC["jal"] << 26) | ((self.CALLEE >> 2) & 0x3FFFFFF)
        words = [R("addu", RA, 0, 17), jal, NOP] + after + [R("jr", 17), NOP]  # ra kept in s1 across the call
        code = {BASE + 4 * i: w for i, w in enumerate(words)}
        m = mips.Machine(code, fpu.GAME_FCR31)
        m.callees = {self.CALLEE: model}
        m.setreg(RA, mips.sx32(mips.RETURN))
        for k, v in (regs or {}).items():
            m.setreg(k, v)
        m.call(BASE)
        return m

    def test_result_and_return(self):
        seen = []
        m = self.call([R("addu", V0, 0, V1)], lambda m: seen.append(m.g(A0)) or 0x1234, {A0: 7, 16: 5})
        self.assertEqual((seen, m.r[V1], m.r[16]), ([7], 0x1234, 5))  # s0 survives the call

    def test_caller_saved_registers_are_unset(self):
        with self.assertRaises(mips.SpecError):
            self.call([R("addu", T0, 0, V1)], lambda m: 0, {T0: 3})
        with self.assertRaises(mips.SpecError):  # a void function leaves no v0
            self.call([R("addu", V0, 0, V1)], lambda m: None)

    def test_a_model_keeps_the_registers_that_it_names(self):
        def model(m):
            return None
        model.keeps = (7,)  # a3, as the model of collision_selectMap
        m = self.call([R("addu", 7, 0, V1)], model, {7: 0x55})
        self.assertEqual(m.r[V1], 0x55)
        with self.assertRaises(mips.SpecError):  # a2 is not kept
            self.call([R("addu", 6, 0, V1)], model, {6: 1})

    def test_a_model_keeps_the_float_registers_that_it_names(self):
        def model(m):
            return None
        model.fkeeps = (12,)  # as the model of actor_computeSize
        def mov(fs, fd):  # mov.s fd, fs
            return (0x11 << 26) | (16 << 21) | (fs << 11) | (fd << 6) | 6
        self.call_f(model, [mov(12, 4)], {12: 0x3F800000})
        with self.assertRaises(mips.SpecError):  # $f14 is not kept
            self.call_f(model, [mov(14, 4)], {14: 0x40000000})

    def call_f(self, model, after, fregs):
        jal = (OPC["jal"] << 26) | ((self.CALLEE >> 2) & 0x3FFFFFF)
        words = [R("addu", RA, 0, 17), jal, NOP] + after + [R("jr", 17), NOP]
        m = mips.Machine({BASE + 4 * i: w for i, w in enumerate(words)}, fpu.GAME_FCR31)
        m.callees = {self.CALLEE: model}
        m.setreg(RA, mips.sx32(mips.RETURN))
        for k, v in fregs.items():
            m.setfreg(k, v)
        m.call(BASE)
        return m

    def test_mtc1_of_an_unset_register_leaves_it_unset(self):
        mtc1 = (0x11 << 26) | (4 << 21) | (A0 << 16) | (20 << 11)  # mtc1 $a0, $f20
        add = (0x11 << 26) | (16 << 21) | (20 << 16) | (20 << 11) | (4 << 6)  # add.s $f4, $f20, $f20
        self.assertNotIn(20, run([mtc1]).fset)  # a dead move is no error
        with self.assertRaises(mips.SpecError):  # a use of it is
            run([mtc1, add])
        self.assertEqual(run([mtc1, add], regs={A0: 0x3F800000}).f[4], 0x40000000)

    def test_models_check_the_script_and_the_contract(self):
        sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools" / "equiv"))
        import callees

        def machine(script, align=0, mode=2):
            m = mips.Machine({}, fpu.GAME_FCR31)
            for r in callees.regions(script, 4):
                m.mem.put(r.addr, r.data)
            for k, v in ((4, 0x40), (5, 1), (6, align), (7, mode)):
                m.setreg(k, v)
            return m
        m = machine([0x80400000, 0x80400010])
        self.assertEqual(callees.allocate_memory(m), 0x80400000)
        self.assertEqual(callees.allocate_memory(m), 0x80400010)
        self.assertEqual(m.mem.read(callees.LOG, 4), 2)
        self.assertEqual([m.mem.read(callees.LOG + 8 + 4 * k, 4) for k in range(6)], [1, 0x40, 1, 0, 2, 0x80400000])
        with self.assertRaises(mips.SpecError):  # no result left
            callees.allocate_memory(m)
        with self.assertRaises(mips.SpecError):  # class 2 needs 16-byte alignment
            callees.allocate_memory(machine([0x80400008], align=2))
        with self.assertRaises(mips.SpecError):  # mode 0 never returns NULL
            callees.allocate_memory(machine([0], mode=0))


class CoverageTest(unittest.TestCase):
    def test_every_survey_instruction_has_a_vector(self):
        loader = unittest.TestLoader()
        for case in (IntegerTest, BranchTest, FloatTest):
            unittest.TextTestRunner(stream=open("/dev/null", "w")).run(loader.loadTestsFromTestCase(case))
        self.assertEqual(len(SURVEY), 101)
        self.assertEqual(sorted(set(SURVEY) - Tested.names), [])


if __name__ == "__main__":
    unittest.main()
