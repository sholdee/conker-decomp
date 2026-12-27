"""Single FPU operations: the interpreter's arithmetic (fpu.py) against the host's SSE, in all four rounding
modes, near the smallest normal (2^-126) and at ties. This measures the VR4300 rules against the host's modes: by
default denormals kept on both sides, as host_setFloatModes leaves them; with --flush the
VR4300's FS rule against FTZ and DAZ, as the build option PORT_FLUSH_DENORMALS sets them. It is not a routine."""
from fpu import GAME_FCR31, f2b
from gen import FLOAT_EDGES, ordinary
from harness import Case, Spec


def near_min_normal(rnd):
    """Two operands whose exact product or quotient is near 2^-126: around 2^-63 each, a few ulps apart."""
    a = f2b(2.0 ** -63) + rnd.randint(-40, 40)
    b = f2b(2.0 ** -63) + rnd.randint(-40, 40)
    return a, b


def boundary(rnd):
    """A product whose exact value is 2^-126 (1 - 2^-26): tiny before rounding, 2^-126 after (the VR4300 detects
    tininess after rounding, section 8.2.6), or 2^-126 (1 - 2^-24): tiny either way. Signs and the split of the
    exponent vary."""
    u = rnd.choice([2.0 ** -13, 2.0 ** -12])
    k = rnd.randint(-80, -46)
    a, b = f2b((1 + u) * 2.0 ** k), f2b((1 - u) * 2.0 ** (-126 - k))
    if rnd.random() < 0.5:
        a ^= 0x80000000
    return a, b


def binary(op, modes):
    def cases(rnd, count):
        for i in range(400 * count):
            rm = modes[i % len(modes)]
            if op == "mul" and rnd.random() < 0.1:
                yield Case(list(boundary(rnd)), fcr31=GAME_FCR31 | rm, note="the 2^-126 boundary")
                continue
            k = rnd.random()
            if k < 0.6:
                a, b = ordinary(rnd), ordinary(rnd)
            elif k < 0.8:
                a, b = near_min_normal(rnd)
                if op in ("add", "sub"):  # a sum near 2^-126: two values just around it
                    a, b = f2b(2.0 ** -125) + rnd.randint(-8, 8), f2b(-(2.0 ** -126)) - rnd.randint(-8, 8)
                if op == "div":
                    b = f2b(2.0 ** 63) + rnd.randint(-40, 40)
            else:
                a, b = rnd.choice(FLOAT_EDGES), rnd.choice(FLOAT_EDGES + [ordinary(rnd)])
            yield Case([a, b], fcr31=GAME_FCR31 | rm, note="rounding mode %d" % rm)
    return cases


def unary(values, modes):
    def cases(rnd, count):
        for i in range(400 * count):
            rm = modes[i % len(modes)]
            yield Case([values(rnd)], fcr31=GAME_FCR31 | rm, note="rounding mode %d" % rm)
    return cases


def any_float(rnd):
    return rnd.choice(FLOAT_EDGES) if rnd.random() < 0.2 else ordinary(rnd, -3e9, 3e9)


def specs(suffix, modes):
    cvt = lambda r: r.choice([r.getrandbits(32), r.randint(-1 << 25, 1 << 25), 0x7FFFFFFF, 0x80000000, 0x01000001])
    return [Spec("fop.%s%s" % (op, suffix), ["f", "f"], "f", binary(op, modes), op=op, c_name="fop." + op)
            for op in ("add", "sub", "mul", "div")] + [
        Spec("fop.sqrt" + suffix, ["f"], "f", unary(lambda r: any_float(r) & 0x7FFFFFFF, modes), op="sqrt",
             c_name="fop.sqrt"),
        Spec("fop.cvt_s_w" + suffix, ["i"], "f", unary(cvt, modes), op="cvt_s_w", c_name="fop.cvt_s_w"),
        Spec("fop.cvt_w_s" + suffix, ["f"], "i", unary(any_float, modes), op="cvt_w_s", c_name="fop.cvt_w_s"),
        Spec("fop.trunc_w_s" + suffix, ["f"], "i", unary(any_float, modes), op="trunc_w_s", c_name="fop.trunc_w_s"),
    ]


# The game's mode (round to nearest), then the three directed modes, which ctc1 could select (the game never does).
SPECS = specs("", [0]) + specs(".directed", [1, 2, 3])
