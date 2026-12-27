"""An interpreter of the MIPS III instructions that the game's hand-written routines use, from their words.

Project code, written from the VR4300 user's manual (U10504EJ7V0UM00: chapter 16 for the CPU instructions,
chapter 17 for the FPU's). It decodes each 32-bit word itself, so `nop` runs as `sll`, `beqz` as `beq` and
`move` as `or`. What it models:

- 64-bit general registers, HI and LO. A 32-bit operation sign-extends its result. add, addi and sub trap on
  a 32-bit signed overflow ("Ov"). A load or store at an unaligned address traps ("AdEL", "AdES").
- Big-endian byte memory. A read of a byte that neither the case nor the routine wrote is an error that names
  the address: the spec of the routine misses an input.
- Branch delay slots. A "likely" branch that is not taken skips its delay slot.
- The FPU in the game's FR=1 mode (bootmain.c sets SR_FR; the reference has Status.FR 1 at each call of
  gfx_copyLevelDlCulled, port/tools/hasmtrace/cullprobe.py): 32 registers of 64 bits, odd ones too. A single
  operation reads and writes the low word. A double operation uses the whole register. After a write of the low
  word alone, the high word is undefined, so a double read of it is an error.
  Arithmetic, conversions and compares go through fpu.FPU, which keeps FCR31.
- A read of a register that nobody set is an error too. The harness sets the inputs of the spec and gives
  sentinel values to sp, ra, s0-s8, gp and $f20-$f31, which must come back unchanged.

A run ends when the routine jumps to the return marker that the harness put in ra, or with a trap.
"""
from fpu import FPU, Trap, GAME_FCR31

RETURN = 0xFFFFFFF0
MASK64 = (1 << 64) - 1
REG_NAMES = ("zero at v0 v1 a0 a1 a2 a3 t0 t1 t2 t3 t4 t5 t6 t7 s0 s1 s2 s3 s4 s5 s6 s7 t8 t9 k0 k1 gp sp "
             "fp ra").split()
REG = {n: i for i, n in enumerate(REG_NAMES)}
REG["s8"] = 30
COND_NAMES = "f un eq ueq olt ult ole ule sf ngle seq ngl lt nge le ngt".split()


class SpecError(Exception):
    """The case does not give what the routine reads, or the routine does something the tool does not model."""


def sx32(v):
    v &= 0xFFFFFFFF
    return (v | ~0xFFFFFFFF) & MASK64 if v & 0x80000000 else v


def sx16(v):
    v &= 0xFFFF
    return v - 0x10000 if v & 0x8000 else v


def s64(v):
    v &= MASK64
    return v - (1 << 64) if v >> 63 else v


def s32(v):
    v &= 0xFFFFFFFF
    return v - (1 << 32) if v >> 31 else v


SPECIAL = {0: "sll", 2: "srl", 3: "sra", 4: "sllv", 6: "srlv", 7: "srav", 8: "jr", 9: "jalr", 12: "syscall",
           13: "break", 15: "sync", 16: "mfhi", 17: "mthi", 18: "mflo", 19: "mtlo", 20: "dsllv", 22: "dsrlv",
           23: "dsrav", 24: "mult", 25: "multu", 26: "div", 27: "divu", 28: "dmult", 29: "dmultu", 30: "ddiv",
           31: "ddivu", 32: "add", 33: "addu", 34: "sub", 35: "subu", 36: "and", 37: "or", 38: "xor", 39: "nor",
           42: "slt", 43: "sltu", 44: "dadd", 45: "daddu", 46: "dsub", 47: "dsubu", 56: "dsll", 58: "dsrl",
           59: "dsra", 60: "dsll32", 62: "dsrl32", 63: "dsra32"}
REGIMM = {0: "bltz", 1: "bgez", 2: "bltzl", 3: "bgezl"}
OPCODE = {2: "j", 3: "jal", 4: "beq", 5: "bne", 6: "blez", 7: "bgtz", 8: "addi", 9: "addiu", 10: "slti",
          11: "sltiu", 12: "andi", 13: "ori", 14: "xori", 15: "lui", 20: "beql", 21: "bnel", 22: "blezl",
          23: "bgtzl", 24: "daddi", 25: "daddiu", 26: "ldl", 27: "ldr", 32: "lb", 33: "lh", 34: "lwl", 35: "lw",
          36: "lbu", 37: "lhu", 38: "lwr", 39: "lwu", 40: "sb", 41: "sh", 42: "swl", 43: "sw", 44: "sdl",
          45: "sdr", 46: "swr", 49: "lwc1", 53: "ldc1", 55: "ld", 57: "swc1", 61: "sdc1", 63: "sd"}
COP1_MOVE = {0: "mfc1", 1: "dmfc1", 2: "cfc1", 4: "mtc1", 5: "dmtc1", 6: "ctc1"}
FMT = {16: "s", 17: "d", 20: "w", 21: "l"}
FUNC_S = {0: "add", 1: "sub", 2: "mul", 3: "div", 4: "sqrt", 5: "abs", 6: "mov", 7: "neg", 12: "round.w",
          13: "trunc.w", 14: "ceil.w", 15: "floor.w", 36: "cvt.w"}


def decode(word):
    """The mnemonic of a word, by its encoding (as the survey counts them), and its fields."""
    op = word >> 26
    rs, rt, rd, sa, funct = (word >> 21) & 31, (word >> 16) & 31, (word >> 11) & 31, (word >> 6) & 31, word & 63
    name = None
    if op == 0:
        name = SPECIAL.get(funct)
    elif op == 1:
        name = REGIMM.get(rt)
    elif op == 17:
        if rs in COP1_MOVE:
            name = COP1_MOVE[rs]
        elif rs == 8:
            name = ("bc1f", "bc1t", "bc1fl", "bc1tl")[rt & 3]
        elif rs in FMT:
            fmt = FMT[rs]
            if funct >= 48 and fmt in "sd":
                name = "c.%s.%s" % (COND_NAMES[funct & 15], fmt)
            elif fmt == "s" and funct in FUNC_S:
                name = FUNC_S[funct] + ".s"
            elif fmt == "d" and funct == 6:
                name = "mov.d"
            elif fmt == "w" and funct == 32:
                name = "cvt.s.w"
    else:
        name = OPCODE.get(op)
    if name is None:
        raise SpecError("word %08X: an instruction the interpreter does not decode" % word)
    return name, rs, rt, rd, sa, sx16(word), word & 0x3FFFFFF


class Memory:
    """Big-endian bytes. `defined` holds what may be read; `written` what the routine stored."""

    def __init__(self, base=None):
        self.b = {}
        self.base = base or {}  # the image's bytes, shared and never written
        self.written = set()

    def put(self, addr, data):
        for i, v in enumerate(data):
            self.b[(addr + i) & 0xFFFFFFFF] = v

    def _byte(self, a):
        v = self.b.get(a)
        if v is None:
            v = self.base.get(a)
            if v is None:
                raise SpecError("read of byte %08X, which the case does not give" % a)
        return v

    def get(self, addr, n):
        return bytes(self._byte((addr + i) & 0xFFFFFFFF) for i in range(n))

    def read(self, addr, n):
        return int.from_bytes(self.get(addr, n), "big")

    def write(self, addr, n, value):
        for i in range(n):
            a = (addr + i) & 0xFFFFFFFF
            self.b[a] = (value >> (8 * (n - 1 - i))) & 0xFF
            self.written.add(a)


class Machine:
    def __init__(self, code, fcr31=GAME_FCR31, base=None, decoded=None, reference=False):
        """code: {address: word} of the routine and of what it reaches. base: the bytes that the routine may read
        and that no case gives (the code words and the data of the image; built from code if not given).
        decoded: a cache of decoded instructions to share between machines of the same code. reference: the
        FPU's reference rule for denormals (fpu.py)."""
        self.code = code
        self.decoded = {} if decoded is None else decoded
        if base is None:
            base = {}
            for a, w in code.items():
                for i, v in enumerate(w.to_bytes(4, "big")):
                    base[a + i] = v
        self.mem = Memory(base)
        self.r = [0] * 32
        self.rset = {0}
        self.f = [0] * 32
        self.fset = set()
        self.fhi = [0] * 32  # FR=1: the high word of each register, defined only after a double write
        self.fhset = set()
        self.hi = self.lo = None
        self.fpu = FPU(fcr31, reference)
        self.seen = set()
        self.steps = 0
        self.pc = 0
        # A div by zero: the manual leaves HI and LO undefined, so by default it stops the case (a Trap). A spec can
        # choose the reported VR4300 result instead (op_div); div0 counts the divisions by zero then.
        self.div0_reported = False
        self.div0 = 0
        # C functions that the routine calls: {address: model} (callees.py). A model reads the argument registers
        # and memory and returns v0 (or None for a void function).
        self.callees = {}

    # Registers -------------------------------------------------------------------------------------------
    def setreg(self, name, value):
        i = REG[name] if isinstance(name, str) else name
        if i:
            self.r[i] = value & MASK64
            self.rset.add(i)

    def setfreg(self, i, bits):
        self.f[i] = bits & 0xFFFFFFFF
        self.fset.add(i)
        self.fhset.discard(i)

    def g(self, i):
        if i not in self.rset:
            raise SpecError("read of $%s at %08X, which the case does not set" % (REG_NAMES[i], self.pc))
        return self.r[i]

    def fg(self, i):
        if i not in self.fset:
            raise SpecError("read of $f%d at %08X, which the case does not set" % (i, self.pc))
        return self.f[i]

    def fgd(self, i):
        low = self.fg(i)
        if i not in self.fhset:
            raise SpecError("double read of $f%d at %08X, whose high word is not set (FR=1)" % (i, self.pc))
        return low | (self.fhi[i] << 32)

    def fsd(self, i, v):
        self.setfreg(i, v)
        self.fhi[i] = (v >> 32) & 0xFFFFFFFF
        self.fhset.add(i)

    # Run -------------------------------------------------------------------------------------------------
    def call(self, entry, max_steps=2000000):
        """Run from entry until the routine returns to RETURN (which the caller puts in ra). Raises Trap for an
        exception that the VR4300 takes, SpecError for a case that misses an input."""
        pc, npc = entry, (entry + 4) & 0xFFFFFFFF
        while pc != RETURN:
            self.steps += 1
            if self.steps > max_steps:
                raise SpecError("more than %d steps" % max_steps)
            if pc in self.callees:  # a call of C code: its model, then back to ra
                self.pc = pc
                self.call_c(self.callees[pc])
                pc = self.g(31) & 0xFFFFFFFF
                npc = (pc + 4) & 0xFFFFFFFF
                continue
            if pc not in self.code:
                raise SpecError("jump to %08X, which is not in the loaded code" % pc)
            self.pc = pc
            self.seen.add(pc)
            ins = self.decoded.get(pc)
            if ins is None:
                ins = self.decoded[pc] = _prepare(self.code[pc])
            self.npc = npc
            self.branch = None  # set by a branch: ("to", target) or ("skip",)
            ins[0](self, *ins[1])
            if self.branch is None:
                pc, npc = npc, (npc + 4) & 0xFFFFFFFF
            elif self.branch[0] == "skip":
                pc, npc = (npc + 4) & 0xFFFFFFFF, (npc + 8) & 0xFFFFFFFF
            else:  # run the delay slot, then the target
                slot, target = npc, self.branch[1]
                self.pc = slot
                if slot not in self.code:
                    raise SpecError("delay slot at %08X is not loaded" % slot)
                self.seen.add(slot)
                s = self.decoded.get(slot)
                if s is None:
                    s = self.decoded[slot] = _prepare(self.code[slot])
                self.branch = None
                self.npc = (slot + 4) & 0xFFFFFFFF
                s[0](self, *s[1])
                if self.branch is not None:
                    raise SpecError("a branch in the delay slot at %08X" % slot)
                pc, npc = target, (target + 4) & 0xFFFFFFFF
        return self

    # The registers that a C function may change (o32): at, v0, v1, a0-a3, t0-t9, HI, LO and $f0-$f19.
    CALLER_SAVED = [1, 2, 3] + list(range(4, 16)) + [24, 25]

    def call_c(self, model):
        """Runs the model of a C callee. After it, every caller-saved register is unset, so a routine that reads
        one before it writes it fails (SpecError), except v0 when the model returns a value, and the registers
        that the model names in its attributes `keeps` and `fkeeps` (float registers)."""
        result = model(self)
        keeps = getattr(model, "keeps", ())  # registers that the callee's compiled code leaves as they were
        for i in self.CALLER_SAVED:
            if i not in keeps:
                self.rset.discard(i)
        fkeeps = getattr(model, "fkeeps", ())  # float registers that the callee's compiled code does not write
        for i in range(20):
            if i not in fkeeps:
                self.fset.discard(i)
        self.hi = self.lo = None
        if result is not None:
            self.setreg(2, sx32(result))

    def _branch(self, taken, imm, likely=False):
        if taken:
            self.branch = ("to", (self.pc + 4 + (imm << 2)) & 0xFFFFFFFF)
        elif likely:
            self.branch = ("skip",)

    # Integer arithmetic and logic ------------------------------------------------------------------------
    def _rd32(self, rd, v):
        self.setreg(rd, sx32(v))

    def _ovf32(self, v):
        if v > 0x7FFFFFFF or v < -0x80000000:
            raise Trap("Ov", "integer overflow at %08X" % self.pc)
        return v

    def op_sll(self, rs, rt, rd, sa, imm, t):
        if rd == 0 and rt == 0 and sa == 0:
            return  # nop
        self._rd32(rd, self.g(rt) << sa)

    def op_srl(self, rs, rt, rd, sa, imm, t):
        self._rd32(rd, (self.g(rt) & 0xFFFFFFFF) >> sa)

    def op_sra(self, rs, rt, rd, sa, imm, t):
        self._rd32(rd, s32(self.g(rt)) >> sa)

    def op_sllv(self, rs, rt, rd, sa, imm, t):
        self._rd32(rd, self.g(rt) << (self.g(rs) & 31))

    def op_srlv(self, rs, rt, rd, sa, imm, t):
        self._rd32(rd, (self.g(rt) & 0xFFFFFFFF) >> (self.g(rs) & 31))

    def op_srav(self, rs, rt, rd, sa, imm, t):
        self._rd32(rd, s32(self.g(rt)) >> (self.g(rs) & 31))

    def op_dsll(self, rs, rt, rd, sa, imm, t):
        self.setreg(rd, self.g(rt) << sa)

    def op_dsrl(self, rs, rt, rd, sa, imm, t):
        self.setreg(rd, self.g(rt) >> sa)

    def op_dsra(self, rs, rt, rd, sa, imm, t):
        self.setreg(rd, s64(self.g(rt)) >> sa)

    def op_dsll32(self, rs, rt, rd, sa, imm, t):
        self.setreg(rd, self.g(rt) << (sa + 32))

    def op_dsrl32(self, rs, rt, rd, sa, imm, t):
        self.setreg(rd, self.g(rt) >> (sa + 32))

    def op_dsra32(self, rs, rt, rd, sa, imm, t):
        self.setreg(rd, s64(self.g(rt)) >> (sa + 32))

    def op_dsllv(self, rs, rt, rd, sa, imm, t):
        self.setreg(rd, self.g(rt) << (self.g(rs) & 63))

    def op_dsrlv(self, rs, rt, rd, sa, imm, t):
        self.setreg(rd, self.g(rt) >> (self.g(rs) & 63))

    def op_dsrav(self, rs, rt, rd, sa, imm, t):
        self.setreg(rd, s64(self.g(rt)) >> (self.g(rs) & 63))

    def op_add(self, rs, rt, rd, sa, imm, t):
        self._rd32(rd, self._ovf32(s32(self.g(rs)) + s32(self.g(rt))))

    def op_addu(self, rs, rt, rd, sa, imm, t):
        self._rd32(rd, self.g(rs) + self.g(rt))

    def op_sub(self, rs, rt, rd, sa, imm, t):
        self._rd32(rd, self._ovf32(s32(self.g(rs)) - s32(self.g(rt))))

    def op_subu(self, rs, rt, rd, sa, imm, t):
        self._rd32(rd, self.g(rs) - self.g(rt))

    def op_daddu(self, rs, rt, rd, sa, imm, t):
        self.setreg(rd, self.g(rs) + self.g(rt))

    def op_dsubu(self, rs, rt, rd, sa, imm, t):
        self.setreg(rd, self.g(rs) - self.g(rt))

    def op_and(self, rs, rt, rd, sa, imm, t):
        self.setreg(rd, self.g(rs) & self.g(rt))

    def op_or(self, rs, rt, rd, sa, imm, t):
        self.setreg(rd, self.g(rs) | self.g(rt))

    def op_xor(self, rs, rt, rd, sa, imm, t):
        self.setreg(rd, self.g(rs) ^ self.g(rt))

    def op_nor(self, rs, rt, rd, sa, imm, t):
        self.setreg(rd, ~(self.g(rs) | self.g(rt)))

    def op_slt(self, rs, rt, rd, sa, imm, t):
        self.setreg(rd, int(s64(self.g(rs)) < s64(self.g(rt))))

    def op_sltu(self, rs, rt, rd, sa, imm, t):
        self.setreg(rd, int(self.g(rs) < self.g(rt)))

    def op_addi(self, rs, rt, rd, sa, imm, t):
        self._rd32(rt, self._ovf32(s32(self.g(rs)) + imm))

    def op_addiu(self, rs, rt, rd, sa, imm, t):
        self._rd32(rt, self.g(rs) + imm)

    def op_daddiu(self, rs, rt, rd, sa, imm, t):
        self.setreg(rt, self.g(rs) + imm)

    def op_slti(self, rs, rt, rd, sa, imm, t):
        self.setreg(rt, int(s64(self.g(rs)) < imm))

    def op_sltiu(self, rs, rt, rd, sa, imm, t):
        self.setreg(rt, int(self.g(rs) < (imm & MASK64)))

    def op_andi(self, rs, rt, rd, sa, imm, t):
        self.setreg(rt, self.g(rs) & (imm & 0xFFFF))

    def op_ori(self, rs, rt, rd, sa, imm, t):
        self.setreg(rt, self.g(rs) | (imm & 0xFFFF))

    def op_xori(self, rs, rt, rd, sa, imm, t):
        self.setreg(rt, self.g(rs) ^ (imm & 0xFFFF))

    def op_lui(self, rs, rt, rd, sa, imm, t):
        self._rd32(rt, (imm & 0xFFFF) << 16)

    # Multiply and divide ---------------------------------------------------------------------------------
    def op_mult(self, rs, rt, rd, sa, imm, t):
        p = s32(self.g(rs)) * s32(self.g(rt))
        self.lo, self.hi = sx32(p), sx32(p >> 32)

    def op_multu(self, rs, rt, rd, sa, imm, t):
        p = (self.g(rs) & 0xFFFFFFFF) * (self.g(rt) & 0xFFFFFFFF)
        self.lo, self.hi = sx32(p), sx32(p >> 32)

    def _div0(self):
        raise Trap("DIV0", "division by zero at %08X: the manual leaves HI and LO undefined" % self.pc)

    def op_div(self, rs, rt, rd, sa, imm, t):
        a, b = s32(self.g(rs)), s32(self.g(rt))
        if b == 0:
            if not self.div0_reported:
                self._div0()
            # LO is 1 for a negative dividend and -1 otherwise, HI the dividend. Source: the expected values of the
            # test ROM nemu64-test (src/tests/arithmetic/div.rs), for dividends 0x01234567, 0 and 0xF1234567. The
            # reference emulator gave LO -1 for dividend 0, 3 hits, in the cached interpreter.
            self.div0 += 1
            self.lo, self.hi = sx32(1 if a < 0 else -1), sx32(a)
            return
        q = abs(a) // abs(b) * (1 if (a < 0) == (b < 0) else -1)  # toward zero
        self.lo, self.hi = sx32(q), sx32(a - q * b)

    def op_divu(self, rs, rt, rd, sa, imm, t):
        a, b = self.g(rs) & 0xFFFFFFFF, self.g(rt) & 0xFFFFFFFF
        if b == 0:
            self._div0()
        self.lo, self.hi = sx32(a // b), sx32(a % b)

    def op_dmult(self, rs, rt, rd, sa, imm, t):
        p = s64(self.g(rs)) * s64(self.g(rt))
        self.lo, self.hi = p & MASK64, (p >> 64) & MASK64

    def op_ddiv(self, rs, rt, rd, sa, imm, t):
        a, b = s64(self.g(rs)), s64(self.g(rt))
        if b == 0:
            self._div0()
        q = abs(a) // abs(b) * (1 if (a < 0) == (b < 0) else -1)
        self.lo, self.hi = q & MASK64, (a - q * b) & MASK64

    def op_mfhi(self, rs, rt, rd, sa, imm, t):
        if self.hi is None:
            raise SpecError("mfhi at %08X before HI was set" % self.pc)
        self.setreg(rd, self.hi)

    def op_mflo(self, rs, rt, rd, sa, imm, t):
        if self.lo is None:
            raise SpecError("mflo at %08X before LO was set" % self.pc)
        self.setreg(rd, self.lo)

    # Branches and jumps ----------------------------------------------------------------------------------
    def op_beq(self, rs, rt, rd, sa, imm, t):
        self._branch(self.g(rs) == self.g(rt), imm)

    def op_bne(self, rs, rt, rd, sa, imm, t):
        self._branch(self.g(rs) != self.g(rt), imm)

    def op_beql(self, rs, rt, rd, sa, imm, t):
        self._branch(self.g(rs) == self.g(rt), imm, True)

    def op_bnel(self, rs, rt, rd, sa, imm, t):
        self._branch(self.g(rs) != self.g(rt), imm, True)

    def op_blez(self, rs, rt, rd, sa, imm, t):
        self._branch(s64(self.g(rs)) <= 0, imm)

    def op_bgtz(self, rs, rt, rd, sa, imm, t):
        self._branch(s64(self.g(rs)) > 0, imm)

    def op_blezl(self, rs, rt, rd, sa, imm, t):
        self._branch(s64(self.g(rs)) <= 0, imm, True)

    def op_bgtzl(self, rs, rt, rd, sa, imm, t):
        self._branch(s64(self.g(rs)) > 0, imm, True)

    def op_bltz(self, rs, rt, rd, sa, imm, t):
        self._branch(s64(self.g(rs)) < 0, imm)

    def op_bgez(self, rs, rt, rd, sa, imm, t):
        self._branch(s64(self.g(rs)) >= 0, imm)

    def op_bltzl(self, rs, rt, rd, sa, imm, t):
        self._branch(s64(self.g(rs)) < 0, imm, True)

    def op_bgezl(self, rs, rt, rd, sa, imm, t):
        self._branch(s64(self.g(rs)) >= 0, imm, True)

    def op_j(self, rs, rt, rd, sa, imm, t):
        self.branch = ("to", ((self.pc + 4) & 0xF0000000) | (t << 2))

    def op_jal(self, rs, rt, rd, sa, imm, t):
        self.setreg(31, sx32(self.pc + 8))
        self.op_j(rs, rt, rd, sa, imm, t)

    def op_jr(self, rs, rt, rd, sa, imm, t):
        self.branch = ("to", self.g(rs) & 0xFFFFFFFF)

    def op_jalr(self, rs, rt, rd, sa, imm, t):
        target = self.g(rs) & 0xFFFFFFFF
        self.setreg(rd, sx32(self.pc + 8))
        self.branch = ("to", target)

    def op_syscall(self, *a):
        raise Trap("Sys", "syscall at %08X" % self.pc)

    def op_break(self, *a):
        raise Trap("Bp", "break at %08X" % self.pc)

    # Loads and stores ------------------------------------------------------------------------------------
    def _addr(self, rs, imm, size, store=False):
        a = (self.g(rs) + imm) & 0xFFFFFFFF
        if a & (size - 1):
            raise Trap("AdES" if store else "AdEL", "unaligned %d-byte access to %08X at %08X" % (size, a, self.pc))
        return a

    def op_lb(self, rs, rt, rd, sa, imm, t):
        v = self.mem.read(self._addr(rs, imm, 1), 1)
        self.setreg(rt, v - 0x100 if v & 0x80 else v)

    def op_lbu(self, rs, rt, rd, sa, imm, t):
        self.setreg(rt, self.mem.read(self._addr(rs, imm, 1), 1))

    def op_lh(self, rs, rt, rd, sa, imm, t):
        self.setreg(rt, sx16(self.mem.read(self._addr(rs, imm, 2), 2)))

    def op_lhu(self, rs, rt, rd, sa, imm, t):
        self.setreg(rt, self.mem.read(self._addr(rs, imm, 2), 2))

    def op_lw(self, rs, rt, rd, sa, imm, t):
        self.setreg(rt, sx32(self.mem.read(self._addr(rs, imm, 4), 4)))

    def op_lwu(self, rs, rt, rd, sa, imm, t):
        self.setreg(rt, self.mem.read(self._addr(rs, imm, 4), 4))

    def op_ld(self, rs, rt, rd, sa, imm, t):
        self.setreg(rt, self.mem.read(self._addr(rs, imm, 8), 8))

    def op_sb(self, rs, rt, rd, sa, imm, t):
        self.mem.write(self._addr(rs, imm, 1, True), 1, self.g(rt))

    def op_sh(self, rs, rt, rd, sa, imm, t):
        self.mem.write(self._addr(rs, imm, 2, True), 2, self.g(rt))

    def op_sw(self, rs, rt, rd, sa, imm, t):
        self.mem.write(self._addr(rs, imm, 4, True), 4, self.g(rt))

    def op_sd(self, rs, rt, rd, sa, imm, t):
        self.mem.write(self._addr(rs, imm, 8, True), 8, self.g(rt))

    def op_lwc1(self, rs, rt, rd, sa, imm, t):
        self.setfreg(rt, self.mem.read(self._addr(rs, imm, 4), 4))

    def op_swc1(self, rs, rt, rd, sa, imm, t):
        self.mem.write(self._addr(rs, imm, 4, True), 4, self.fg(rt))

    def op_ldc1(self, rs, rt, rd, sa, imm, t):
        self.fsd(rt, self.mem.read(self._addr(rs, imm, 8), 8))

    def op_sdc1(self, rs, rt, rd, sa, imm, t):
        self.mem.write(self._addr(rs, imm, 8, True), 8, self.fgd(rt))

    # Unaligned loads and stores, big-endian (chapter 16, LWL/LWR/LDL/LDR/SWL/SWR/SDL/SDR). k is the byte offset
    # in the aligned unit; "left" works on the most significant bytes of the register.
    def _left_load(self, rs, rt, imm, n):
        a = (self.g(rs) + imm) & 0xFFFFFFFF
        k = a & (n - 1)
        mem = self.mem.read(a, n - k)  # the bytes from a to the end of the unit
        sh = 8 * k
        if sh == 0 or (rt not in self.rset and self._right_pair(rs, rt, imm, n)):
            old = 0  # no byte of the register is kept, or the right load that follows replaces the kept bytes
        else:
            old = self.g(rt) & ((1 << (8 * n)) - 1)
        return (mem << sh) | (old & ((1 << sh) - 1))

    def _right_pair(self, rs, rt, imm, n):
        """Whether the right load of the pair (LWR or LDR of the same registers, at the last byte of the unit) runs
        next on the straight path, so that it replaces every byte that the left load keeps from the register. The
        path may hold up to three other instructions that name neither register, and one unconditional `b`
        (scriptinterp.s puts the LWR in the delay slot of a `b`)."""
        pc, last = self.pc, False
        for _ in range(4):
            if last:
                return False
            pc = (pc + 4) & 0xFFFFFFFF
            w = self.code.get(pc)
            if w is None:
                return False
            if (w >> 26 == (38 if n == 4 else 27) and (w >> 21) & 31 == rs and (w >> 16) & 31 == rt
                    and ((w & 0xFFFF) ^ 0x8000) - 0x8000 == imm + n - 1):
                return True
            if w >> 16 == 0x1000:  # b: the delay slot is the last instruction of the path
                last = None
                continue
            if last is None:
                last = True
            if w >> 26 in (0, 2, 3) and (w >> 26 or w & 0x3F in (8, 9, 12, 13)):
                return False  # a jump, a call, syscall or break
            if w >> 26 in range(4, 8) or w >> 26 in range(20, 24) or w >> 26 == 1:
                return False  # a conditional branch
            if rt in ((w >> 21) & 31, (w >> 16) & 31, (w >> 11) & 31) or rs in ((w >> 16) & 31, (w >> 11) & 31):
                return False
        return False

    def _right_load(self, rs, rt, imm, n):
        a = (self.g(rs) + imm) & 0xFFFFFFFF
        k = a & (n - 1)
        mem = self.mem.read(a - k, k + 1)  # the bytes from the start of the unit to a
        sh = 8 * (k + 1)
        old = self.g(rt) & ((1 << (8 * n)) - 1)
        if sh == 8 * n:
            return mem, True
        return (old & ~((1 << sh) - 1) & ((1 << (8 * n)) - 1)) | mem, False

    def op_lwl(self, rs, rt, rd, sa, imm, t):
        self._rd32(rt, self._left_load(rs, rt, imm, 4))

    def op_lwr(self, rs, rt, rd, sa, imm, t):
        v, whole = self._right_load(rs, rt, imm, 4)
        if whole:
            self._rd32(rt, v)
        else:  # a partial LWR keeps the upper 32 bits of the register
            self.setreg(rt, (self.g(rt) & ~0xFFFFFFFF) | v)

    def op_ldl(self, rs, rt, rd, sa, imm, t):
        self.setreg(rt, self._left_load(rs, rt, imm, 8))

    def op_ldr(self, rs, rt, rd, sa, imm, t):
        self.setreg(rt, self._right_load(rs, rt, imm, 8)[0])

    def _left_store(self, rs, rt, imm, n):
        a = (self.g(rs) + imm) & 0xFFFFFFFF
        k = a & (n - 1)
        v = self.g(rt) & ((1 << (8 * n)) - 1)
        self.mem.write(a, n - k, v >> (8 * k))

    def _right_store(self, rs, rt, imm, n):
        a = (self.g(rs) + imm) & 0xFFFFFFFF
        k = a & (n - 1)
        self.mem.write(a - k, k + 1, self.g(rt))

    def op_swl(self, rs, rt, rd, sa, imm, t):
        self._left_store(rs, rt, imm, 4)

    def op_swr(self, rs, rt, rd, sa, imm, t):
        self._right_store(rs, rt, imm, 4)

    def op_sdl(self, rs, rt, rd, sa, imm, t):
        self._left_store(rs, rt, imm, 8)

    def op_sdr(self, rs, rt, rd, sa, imm, t):
        self._right_store(rs, rt, imm, 8)

    # COP1 moves ------------------------------------------------------------------------------------------
    def op_mfc1(self, rs, rt, rd, sa, imm, t):
        self.setreg(rt, sx32(self.fg(rd)))

    def op_mtc1(self, rs, rt, rd, sa, imm, t):
        # A move of a register that the case does not set leaves the target unset: only a use of it is an error.
        # math_triCubeOverlap moves the $a0 and $a1 that its caller left into $f20 and $f21, which
        # collision_resolveMapWalls writes again before it reads them.
        if rt in self.rset:
            self.setfreg(rd, self.r[rt])
        else:
            self.fset.discard(rd)

    def op_dmfc1(self, rs, rt, rd, sa, imm, t):
        self.setreg(rt, self.fgd(rd))

    def op_dmtc1(self, rs, rt, rd, sa, imm, t):
        self.fsd(rd, self.g(rt))

    def op_cfc1(self, rs, rt, rd, sa, imm, t):
        if rd != 31:
            raise SpecError("cfc1 of FCR%d" % rd)
        self.setreg(rt, sx32(self.fpu.fcr31))

    def op_ctc1(self, rs, rt, rd, sa, imm, t):
        if rd != 31:
            raise SpecError("ctc1 to FCR%d" % rd)
        self.fpu.fcr31 = self.g(rt) & 0x0183FFFF
        cause = (self.fpu.fcr31 >> 12) & 0x3F
        if cause & ((self.fpu.fcr31 >> 7) & 0x1F | 0x20):  # a cause bit with its enable set (E always)
            raise Trap("ctc1", "ctc1 sets an enabled cause bit at %08X" % self.pc)

    def _bc1(self, want, imm, likely):
        self._branch(bool(self.fpu.fcr31 & (1 << 23)) == want, imm, likely)

    def op_bc1f(self, rs, rt, rd, sa, imm, t):
        self._bc1(False, imm, False)

    def op_bc1t(self, rs, rt, rd, sa, imm, t):
        self._bc1(True, imm, False)

    def op_bc1fl(self, rs, rt, rd, sa, imm, t):
        self._bc1(False, imm, True)

    def op_bc1tl(self, rs, rt, rd, sa, imm, t):
        self._bc1(True, imm, True)

    # FPU arithmetic (fs = rd field, ft = rt field, fd = sa field) ------------------------------------------
    def _fop(self, fd, value):
        self.setfreg(fd, value)

    def op_add_s(self, rs, ft, fs, fd, imm, t):
        self._fop(fd, self.fpu.add(self.fg(fs), self.fg(ft)))

    def op_sub_s(self, rs, ft, fs, fd, imm, t):
        self._fop(fd, self.fpu.sub(self.fg(fs), self.fg(ft)))

    def op_mul_s(self, rs, ft, fs, fd, imm, t):
        self._fop(fd, self.fpu.mul(self.fg(fs), self.fg(ft)))

    def op_div_s(self, rs, ft, fs, fd, imm, t):
        self._fop(fd, self.fpu.div(self.fg(fs), self.fg(ft)))

    def op_sqrt_s(self, rs, ft, fs, fd, imm, t):
        self._fop(fd, self.fpu.sqrt(self.fg(fs)))

    def op_abs_s(self, rs, ft, fs, fd, imm, t):
        self._fop(fd, self.fpu.abs(self.fg(fs)))

    def op_neg_s(self, rs, ft, fs, fd, imm, t):
        self._fop(fd, self.fpu.neg(self.fg(fs)))

    def op_mov_s(self, rs, ft, fs, fd, imm, t):
        self.setfreg(fd, self.fg(fs))

    def op_mov_d(self, rs, ft, fs, fd, imm, t):
        self.fsd(fd, self.fgd(fs))

    def op_cvt_s_w(self, rs, ft, fs, fd, imm, t):
        self._fop(fd, self.fpu.cvt_s_w(self.fg(fs)))

    def op_cvt_w_s(self, rs, ft, fs, fd, imm, t):
        self._fop(fd, self.fpu.to_word(self.fg(fs), "cvt.w.s"))

    def op_round_w_s(self, rs, ft, fs, fd, imm, t):
        self._fop(fd, self.fpu.to_word(self.fg(fs), "round.w.s", 0))

    def op_trunc_w_s(self, rs, ft, fs, fd, imm, t):
        self._fop(fd, self.fpu.to_word(self.fg(fs), "trunc.w.s", 1))

    def op_ceil_w_s(self, rs, ft, fs, fd, imm, t):
        self._fop(fd, self.fpu.to_word(self.fg(fs), "ceil.w.s", 2))

    def op_floor_w_s(self, rs, ft, fs, fd, imm, t):
        self._fop(fd, self.fpu.to_word(self.fg(fs), "floor.w.s", 3))


def _compare_op(cond, double):
    def op(self, rs, ft, fs, fd, imm, t):
        if double:
            self.fpu.compare(cond, self.fgd(fs), self.fgd(ft), True)
        else:
            self.fpu.compare(cond, self.fg(fs), self.fg(ft))
    return op


for _i, _n in enumerate(COND_NAMES):
    setattr(Machine, "op_c_%s_s" % _n, _compare_op(_i, False))
    setattr(Machine, "op_c_%s_d" % _n, _compare_op(_i, True))


def _prepare(word):
    """A decoded word as (the Machine method that runs it, its fields)."""
    d = decode(word)
    return getattr(Machine, "op_" + d[0].replace(".", "_")), d[1:]
