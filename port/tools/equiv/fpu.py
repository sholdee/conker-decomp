"""The VR4300's single-precision arithmetic and its control/status register FCR31, in exact integer maths.

Source: NEC, "VR4300, VR4305, VR4310 64-Bit Microprocessor User's Manual", document U10504EJ7V0UM00 (7th
edition, August 2000). Section numbers and pages below are from that edition.

- FCR31 (section 7.2.3, figure 7-3): RM in bits 1:0 (0 nearest, 1 toward zero, 2 toward +inf, 3 toward -inf),
  the flags in bits 6:2, the enables in bits 11:7 and the causes in bits 17:12 (I, U, O, Z, V, and E for the
  cause only), C in bit 23, FS in bit 24. The game sets 0x01000800: round to nearest, FS on, V enabled.
- NaNs (section 7.3, page 215): a NaN whose most significant fraction bit is set is signaling; otherwise it is
  quiet. The default quiet NaN (table 8-1) is 0x7FBFFFFF.
- Operands (section 8.2.7, page 243, and table 8-2): an arithmetic or conversion instruction whose operand is
  denormalized or a quiet NaN raises the unimplemented operation exception (E). E has no enable bit, so it always
  traps, and FS does not change it. Compares and transfers (mov, mtc1, mfc1, lwc1, swc1) are exempt. A signaling
  NaN operand raises the invalid operation exception (V). abs.fmt and neg.fmt are arithmetic: their pages
  (chapter 17, pages 559 and 598) list E and V.
- Results (section 7.2.3, "FS bit", page 213, table 7-2; section 8.2.6, page 242): underflow is detected after
  rounding. A tiny non-zero result, when FS is set and the underflow and inexact enables are clear, is flushed by
  table 7-2 (to +0 or -0, or to +2^Emin under RP for a positive result, or to -2^Emin under RM for a negative one),
  and the U and I flags are set. Otherwise a tiny result raises E. (The FS paragraph on page 213 names the
  "underflow exception and illegal exception" enables; section 8.2.6 and note 2 of table 8-2 name underflow and
  inexact. This model follows 8.2.6. Under the game's 0x01000800 both readings flush.)
- Conversion to an integer out of the 32-bit range, or of an infinity: table 8-2 gives E; the CVT.W.fmt page
  (page 579) gives V. Both trap under the game's FCR31. This model raises E.
- Compares (C.cond.fmt, page 565): unordered when an operand is a NaN; the conditions with the top bit of cond
  set (c.sf ... c.ngt, which includes c.lt and c.le) raise V on any NaN. Others raise V for a signaling NaN only.

A trap is an outcome, not an error: the operation raises Trap, and the machine stops and reports it.

The reference rule (FPU(reference=True)): the reference that made the recordings keeps denormals, and the port does
the same by default. Under this rule a denormal operand is used as it is, with no E. A tiny
result is rounded to a denormal (gradual underflow, IEEE 754), whatever FS says. Tininess is detected after
rounding, as SSE does, and U and I are set when the denormal result is inexact. Quiet NaNs keep the VR4300 rule.
"""
import math
import struct

RN, RZ, RP, RM = 0, 1, 2, 3
FLAG_I, FLAG_U, FLAG_O, FLAG_Z, FLAG_V = 1 << 2, 1 << 3, 1 << 4, 1 << 5, 1 << 6
CAUSE_SHIFT, ENABLE_SHIFT = 10, 5  # flag bit k: enable bit k + 5, cause bit k + 10
CAUSE_E = 1 << 17
COND = 1 << 23
FS = 1 << 24
GAME_FCR31 = 0x01000800
DEFAULT_NAN = 0x7FBFFFFF
FLAG_NAMES = {FLAG_I: "I", FLAG_U: "U", FLAG_O: "O", FLAG_Z: "Z", FLAG_V: "V"}


class Trap(Exception):
    """An exception that the VR4300 takes: kind is "V", "Z", "O", "U", "I" (an enabled IEEE exception) or "E"
    (unimplemented operation), with the reason."""

    def __init__(self, kind, reason):
        super().__init__("%s: %s" % (kind, reason))
        self.kind = kind
        self.reason = reason


def f2b(f):
    return struct.unpack("<I", struct.pack("<f", f))[0]


def b2f(b):
    return struct.unpack("<f", struct.pack("<I", b & 0xFFFFFFFF))[0]


def is_nan(b):
    return (b & 0x7F800000) == 0x7F800000 and (b & 0x7FFFFF) != 0


def is_snan(b):  # MIPS: the top fraction bit set means signaling (page 215)
    return is_nan(b) and (b & 0x400000) != 0


def is_qnan(b):
    return is_nan(b) and (b & 0x400000) == 0


def is_denormal(b):
    return (b & 0x7F800000) == 0 and (b & 0x7FFFFF) != 0


def is_inf(b):
    return (b & 0x7FFFFFFF) == 0x7F800000


def decode(b):
    """A finite binary32 as (sign, mantissa, exponent): its value is (-1)^sign * mantissa * 2^exponent."""
    s, e, f = b >> 31, (b >> 23) & 0xFF, b & 0x7FFFFF
    if e == 0:
        return s, f, -149
    return s, f | 0x800000, e - 150


class FPU:
    def __init__(self, fcr31=GAME_FCR31, reference=False):
        self.fcr31 = fcr31
        self.reference = reference  # the reference rule for denormals (see the top of this file)

    @property
    def rm(self):
        return self.fcr31 & 3

    def _enabled(self, flag):
        return self.fcr31 & (flag << ENABLE_SHIFT)

    def begin(self):
        """Every computational and conversion instruction clears the cause field first (page 213)."""
        self.fcr31 &= ~(0x3F << 12)

    def _raise(self, flags, reason):
        """Set the causes of flags. If one of them is enabled, trap (flags stay as they were). Else set the flags."""
        self.fcr31 |= flags << CAUSE_SHIFT
        for flag in (FLAG_V, FLAG_Z, FLAG_O, FLAG_U, FLAG_I):
            if flags & flag and self._enabled(flag):
                raise Trap(FLAG_NAMES[flag], reason)
        self.fcr31 |= flags

    def unimplemented(self, reason):
        self.fcr31 |= CAUSE_E
        raise Trap("E", reason)

    def check_operands(self, op, *bits):
        """The operand rule of section 8.2.7: denormal or quiet NaN -> E; signaling NaN -> V (and a quiet NaN
        result if V is not enabled). With the reference rule (reference=True) a denormal operand is
        used as it is, as the reference does, and does not trap. Returns True if the result is the default NaN."""
        for b in bits:
            if is_denormal(b) and not self.reference:
                self.unimplemented("%s of a denormalized operand %08X" % (op, b))
            if is_qnan(b):
                self.unimplemented("%s of a quiet NaN operand %08X" % (op, b))
        if any(is_snan(b) for b in bits):
            self._raise(FLAG_V, "%s of a signaling NaN" % op)
            return True
        return False

    # Rounding --------------------------------------------------------------------------------------------
    def _round(self, sign, num, den, op):
        """Round the exact value (-1)^sign * num / den (num > 0, den > 0) to binary32 bits, with the flags and
        traps of an operation result."""
        e = num.bit_length() - den.bit_length()
        if (num << max(0, -e)) < (den << max(0, e)):
            e -= 1  # now 2^e <= num/den < 2^(e+1)
        sh = 23 - e
        n2, d2 = (num << sh, den) if sh >= 0 else (num, den << -sh)
        m, rem = divmod(n2, d2)
        inexact = rem != 0
        if inexact:
            rm = self.rm
            if rm == RN:
                c = 2 * rem - d2
                up = c > 0 or (c == 0 and (m & 1))
            elif rm == RZ:
                up = False
            elif rm == RP:
                up = not sign
            else:
                up = bool(sign)
            if up:
                m += 1
                if m == 1 << 24:
                    m >>= 1
                    e += 1
        if e > 127:  # overflow: O and I (table 8-1 gives the value by the mode)
            self._raise(FLAG_O | FLAG_I, "%s overflows" % op)
            rm = self.rm
            to_inf = rm == RN or (rm == RP and not sign) or (rm == RM and sign)
            return (sign << 31) | (0x7F800000 if to_inf else 0x7F7FFFFF)
        if e < -126 and self.reference:  # tiny after rounding: a denormal, in steps of 2^-149
            return self._denormal(sign, num, den, op)
        if e < -126:  # tiny after rounding: FS flushes it (table 7-2), else E
            if not (self.fcr31 & FS) or self._enabled(FLAG_U) or self._enabled(FLAG_I):
                self.unimplemented("%s has a denormalized result" % op)
            self._raise(FLAG_U | FLAG_I, "%s flushed" % op)
            rm = self.rm
            if rm == RP and not sign:
                return 0x00800000
            if rm == RM and sign:
                return 0x80800000
            return sign << 31
        if inexact:
            self._raise(FLAG_I, "%s is inexact" % op)
        return (sign << 31) | ((e + 127) << 23) | (m & 0x7FFFFF)

    def _denormal(self, sign, num, den, op):
        """The reference rule: round (-1)^sign * num / den to a multiple of 2^-149 in the mode. The result can be
        2^-126 (bits 0x00800000), and it can be zero."""
        m, rem = divmod(num << 149, den)
        if rem:
            rm = self.rm
            if rm == RN:
                c = 2 * rem - den
                up = c > 0 or (c == 0 and (m & 1))
            else:
                up = rm == RP and not sign or rm == RM and bool(sign)
            m += up
            self._raise(FLAG_U | FLAG_I, "%s has an inexact denormalized result" % op)
        return (sign << 31) | m

    def _exact(self, value_sign, num, exp, op):
        """Round (-1)^sign * num * 2^exp, num an integer (maybe 0)."""
        if num == 0:
            return None
        return self._round(value_sign, num << max(0, exp), 1 << max(0, -exp), op)

    # Arithmetic ------------------------------------------------------------------------------------------
    def add(self, a, b, op="add.s"):
        self.begin()
        if self.check_operands(op, a, b):
            return DEFAULT_NAN
        if is_inf(a) or is_inf(b):
            if is_inf(a) and is_inf(b) and (a ^ b) >> 31:
                self._raise(FLAG_V, "%s of opposite infinities" % op)
                return DEFAULT_NAN
            return a if is_inf(a) else b
        sa, ma, ea = decode(a)
        sb, mb, eb = decode(b)
        e = min(ea, eb)
        total = (-ma if sa else ma) * (1 << (ea - e)) + (-mb if sb else mb) * (1 << (eb - e))
        if total == 0:
            if ma == 0 and mb == 0 and sa == sb:
                return a  # (+0) + (+0), (-0) + (-0)
            return 0x80000000 if self.rm == RM else 0
        return self._exact(1 if total < 0 else 0, abs(total), e, op)

    def sub(self, a, b):
        self.begin()
        if self.check_operands("sub.s", a, b):  # before the sign flip: a NaN b keeps its kind
            return DEFAULT_NAN
        return self.add(a, b ^ 0x80000000, "sub.s")

    def mul(self, a, b):
        self.begin()
        if self.check_operands("mul.s", a, b):
            return DEFAULT_NAN
        sign = (a ^ b) >> 31
        za, zb = (a & 0x7FFFFFFF) == 0, (b & 0x7FFFFFFF) == 0
        if is_inf(a) or is_inf(b):
            if za or zb:
                self._raise(FLAG_V, "mul.s of zero and infinity")
                return DEFAULT_NAN
            return (sign << 31) | 0x7F800000
        if za or zb:
            return sign << 31
        _, ma, ea = decode(a)
        _, mb, eb = decode(b)
        return self._exact(sign, ma * mb, ea + eb, "mul.s")

    def div(self, a, b):
        self.begin()
        if self.check_operands("div.s", a, b):
            return DEFAULT_NAN
        sign = (a ^ b) >> 31
        za, zb = (a & 0x7FFFFFFF) == 0, (b & 0x7FFFFFFF) == 0
        if is_inf(a):
            if is_inf(b):
                self._raise(FLAG_V, "div.s of two infinities")
                return DEFAULT_NAN
            return (sign << 31) | 0x7F800000
        if is_inf(b):
            return sign << 31
        if zb:
            if za:
                self._raise(FLAG_V, "div.s of 0 by 0")
                return DEFAULT_NAN
            self._raise(FLAG_Z, "div.s by 0")
            return (sign << 31) | 0x7F800000
        if za:
            return sign << 31
        _, ma, ea = decode(a)
        _, mb, eb = decode(b)
        num, den = ma, mb
        if ea - eb >= 0:
            num <<= ea - eb
        else:
            den <<= eb - ea
        return self._round(sign, num, den, "div.s")

    def sqrt(self, a):
        self.begin()
        if self.check_operands("sqrt.s", a):
            return DEFAULT_NAN
        if (a & 0x7FFFFFFF) == 0:
            return a  # sqrt(-0) = -0
        if a >> 31:
            self._raise(FLAG_V, "sqrt.s of a negative number")
            return DEFAULT_NAN
        if is_inf(a):
            return a
        _, m, e = decode(a)
        if e & 1:
            m, e = m << 1, e - 1
        s = 64  # enough bits below the 24 of the result for a sticky bit, and a whole denominator
        n = m << (2 * s)
        r = math.isqrt(n)
        sticky = 1 if r * r != n else 0
        return self._round(0, 2 * r + sticky, 1 << (s - e // 2 + 1), "sqrt.s")

    def neg(self, a):
        self.begin()
        if self.check_operands("neg.s", a):
            return DEFAULT_NAN
        return a ^ 0x80000000

    def abs(self, a):
        self.begin()
        if self.check_operands("abs.s", a):
            return DEFAULT_NAN
        return a & 0x7FFFFFFF

    # Conversions -----------------------------------------------------------------------------------------
    def cvt_s_w(self, w):
        self.begin()
        w &= 0xFFFFFFFF
        if w == 0:
            return 0
        sign = w >> 31
        return self._round(sign, (1 << 32) - w if sign else w, 1, "cvt.s.w")

    def to_word(self, a, op, mode=None):
        """cvt.w.s (mode None: the FCR31 mode), trunc.w.s (RZ), floor.w.s (RM), ceil.w.s (RP), round.w.s (RN)."""
        self.begin()
        if self.check_operands(op, a):
            return 0x7FFFFFFF
        if is_inf(a):
            self.unimplemented("%s of an infinity" % op)
        rm = self.rm if mode is None else mode
        s, m, e = decode(a)
        if e >= 0:
            q, rem, den = m << e, 0, 1
        else:
            q, rem, den = m >> -e, m & ((1 << -e) - 1), 1 << -e
        if rem:
            if rm == RN:
                c = 2 * rem - den
                up = c > 0 or (c == 0 and (q & 1))
            else:
                up = (rm == RP and not s) or (rm == RM and s)
            q += up
        v = -q if s else q
        if v > 0x7FFFFFFF or v < -0x80000000:
            self.unimplemented("%s out of the 32-bit range" % op)
        if rem:
            self._raise(FLAG_I, "%s is inexact" % op)
        return v & 0xFFFFFFFF

    def cvt_w_s(self, a):
        return self.to_word(a, "cvt.w.s")

    def trunc_w_s(self, a):
        return self.to_word(a, "trunc.w.s", RZ)

    # Compares --------------------------------------------------------------------------------------------
    def compare(self, cond, a, b, double=False):
        """C.cond.fmt with cond 0..15 (page 565). a and b are bits (64-bit for double). Sets and returns C."""
        if double:
            x, y = (struct.unpack("<d", struct.pack("<Q", v))[0] for v in (a, b))
            snan = any(math.isnan(v) and ((bits >> 51) & 1) for v, bits in ((x, a), (y, b)))
        else:
            x, y = b2f(a), b2f(b)
            snan = is_snan(a) or is_snan(b)
        self.begin()
        unordered = x != x or y != y
        if unordered and ((cond & 8) or snan):
            self._raise(FLAG_V, "c.cond %d of a NaN" % cond)
        less = not unordered and x < y
        equal = not unordered and x == y
        c = bool(((cond & 4) and less) or ((cond & 2) and equal) or ((cond & 1) and unordered))
        if c:
            self.fcr31 |= COND
        else:
            self.fcr31 &= ~COND
        return c
