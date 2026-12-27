"""script_runTask, script_callStartHandler and the builtins (conker/src/game/Script/ScriptInterp/scriptinterp.s) and
script_exitTask (TaskExit/taskexit.s) against port/src/asm/scriptinterp.c.

A case is a generated task: an IdRecord header, a script of random instructions (docs/formats/script.md), its data
and its BSS. The script is the main function and up to three script functions that it calls, with forward jumps
only, so every case ends. It reaches every addressing mode, the long immediate, the stale reads of mode 5 as
operand 1 and of mode 2 as operand 3, every opcode that the machine defines, every builtin, the handlers of every
table (callees.py, script_handler) and the exit of script_exitTask from a handler. The .bss of scriptinterp.s is
at its N64 address on both sides (equiv_runner.c), so the addresses in the script stack are the same numbers.
"""
from callees import SCRIPT_EXIT, SCRIPT_HANDLERS, regions as callee_regions
from gen import words_be
from harness import Case, Region, Spec
from image import symbol_addrs

SPECS = []

TASK = 0x80300000
STACK = 0x800D3860           # gScriptStack
STACK_LO, STACK_HI = STACK + 0xC00, STACK + 0x1810
RESULT_BLOCK = 0x800D3840    # gScriptCmdWordCount, gScriptPushCount, gScriptResult, D_800D384C
ARGS = 0x80310000
# rotatearoundy.c: 1 + the operand count of each opcode
SLOTS = [1, 4, 4, 4, 4, 4, 3, 3, 3, 4, 4, 4, 4, 4, 3, 2, 3, 3, 4, 4, 4, 4, 4, 4, 2, 2, 2, 2, 1, 4, 4] + [0] * 9
BINARY = [1, 2, 3, 4, 5, 9, 10, 11, 12, 13, 18, 19, 20, 21, 22, 23]
UNARY = [6, 7, 8, 14]
EDGES = [0, 1, -1, 2, 3, 0x7FFF, -0x8000, 0x7FFFFFFF, -0x80000000, 0x7FFFFFFE, -0x7FFFFFFF, 0x10000, 31, 32, 33]
SYMS = symbol_addrs()
TABLES = ("gScriptStartHandlers", "gScriptEndHandlers", "gScriptQueryHandlers", "gScriptCommandHandlers")


def s16(v):
    v &= 0xFFFF
    return v - 0x10000 if v & 0x8000 else v


def halves_be(hs):
    return b"".join((h & 0xFFFF).to_bytes(2, "big") for h in hs)


def table_regions():
    """The four handler tables of cmdtables.c, with the N64 addresses of the handlers: the original's data only."""
    out = []
    for t, name in enumerate(TABLES):
        words = [SYMS[SCRIPT_HANDLERS[t][c]] if c in SCRIPT_HANDLERS[t] else 0 for c in range(1, 16)]
        out.append(Region(words_be(words), name=name, scratch=True))
    return out


class Asm:
    """A task's code: halfwords, with labels for forward targets (byte offsets from the task's start)."""

    def __init__(self, rnd):
        self.rnd, self.h, self.fix, self.labels = rnd, [], [], {}

    def pos(self):
        return 0x20 + 2 * len(self.h)

    def ins(self, op, operands, long_imm=False):
        """operands: (mode, value) or (mode, ("label", name)), as many as SLOTS[op] - 1."""
        word = op | (int(long_imm) << 6)
        for k, (mode, _) in enumerate(operands):
            word |= mode << (13 - 3 * k)
        self.h.append(word)
        first_imm = True
        for mode, value in operands:
            if mode in (3, 4, 6) and long_imm and first_imm:
                first_imm = False
                if isinstance(value, tuple):
                    self.fix.append((len(self.h), value[1], True))
                    value = 0
                self.h += [(value >> 16) & 0xFFFF, value & 0xFFFF]
                continue
            if mode in (3, 4, 6):
                first_imm = False
            if isinstance(value, tuple):
                self.fix.append((len(self.h), value[1], False))
                value = 0
            self.h.append(value & 0xFFFF)

    def place(self, name):
        self.labels[name] = self.pos()

    def finish(self):
        for at, name, is_long in self.fix:
            v = self.labels[name]
            if is_long:
                self.h[at], self.h[at + 1] = (v >> 16) & 0xFFFF, v & 0xFFFF
            else:
                self.h[at] = v
        return self.h


def task_case(rnd, stale=True):
    a = Asm(rnd)
    data_words = rnd.randint(8, 24)
    bss_words = rnd.randint(4, 16)
    results, label_n = [], [0]
    exit_used = [False]

    def new_label():
        label_n[0] += 1
        return "L%d" % label_n[0]

    def imm(rnd):
        return rnd.choice(EDGES) if rnd.random() < 0.3 else rnd.randint(-0x8000, 0x7FFF)

    def source(f, allow_result=True):
        r = rnd.random()
        if r < 0.3:
            return (0, f["local"]())
        if r < 0.5:
            return (1, 4 * rnd.randrange(bss_words))
        if r < 0.6:
            return (2, rnd.randint(-0x8000, 0x7FFF))
        if r < 0.9 or not allow_result:
            return (rnd.choice((3, 4, 6)), imm(rnd))
        return (5, 0)

    def dest(f):
        r = rnd.random()
        if r < 0.4:
            return (0, f["local"]())
        if r < 0.7:
            return (1, 4 * rnd.randrange(bss_words))
        if r < 0.9:
            return (2, 4 * rnd.randrange(data_words))
        return (5, 0)

    def long_flag(ops):
        if any(m in (3, 4, 6) for m, _ in ops) and rnd.random() < 0.25:
            # the long immediate: replace the first immediate by a 32-bit value
            for k, (m, v) in enumerate(ops):
                if m in (3, 4, 6):
                    ops[k] = (m, rnd.choice(EDGES + [rnd.getrandbits(32) - (1 << 31)]))
                    break
            return True
        return False

    def push(f, value=None):
        if value is not None:
            ops = [(4, value)]
            lf = not -0x8000 <= value <= 0x7FFF
            a.ins(24, ops, lf)
            return
        r = rnd.random()
        if r < 0.15:
            a.ins(24, [(2, 4 * rnd.randrange(data_words))])  # the address of a data word
        elif r < 0.2 and stale:
            a.ins(24, [(5, 0)])  # mode 5 as operand 1: the stale $t2 (6)
        else:
            ops = [source(f, allow_result=False)]
            a.ins(24, ops, long_flag(ops))

    def command_word(table):
        classes = sorted(SCRIPT_HANDLERS[table]) + [0]
        return (rnd.choice(classes) << 12) | rnd.getrandbits(12) | (rnd.getrandbits(4) << 16 if rnd.random() < 0.3
                                                                     else 0)

    def builtin(f):
        n = rnd.choice([0, 1, 2, 13, 3, 4, 5, 6, 5, 6, 7, 8, 9, 10, 11, 12])
        if n in (0, 1, 2, 13):
            for _ in range(rnd.randint(0, 2)):
                push(f)
        elif n in (3, 4):
            for _ in range(rnd.randint(0, 2)):
                push(f)
            push(f, command_word(n - 3))
            results.append(SCRIPT_EXIT if rnd.random() < 0.03 else rnd.getrandbits(32))
        elif n in (5, 6):
            for _ in range(rnd.randint(0, 2)):
                push(f)
            push(f)
            w = command_word(n - 3)
            push(f, w)
            if not exit_used[0] and rnd.random() < 0.08:
                results.append(SCRIPT_EXIT)
                exit_used[0] = True
            else:
                results.append(rnd.getrandbits(32))
        elif n == 7:
            push(f, rnd.choice([1, 2, 3, 7, 100, 0x7FFFFFFF, -1, -0x80000000]))
        elif n in (9, 10):
            push(f, rnd.choice([-3, -2, -1, 0, 1, 2, 3, 4, 5, -0x80000000, 0x7FFFFFFF, 0x7FFFFFFE, -0x7FFFFFFF]
                               + [rnd.randint(-100, 100)]))
        elif n == 11:
            push(f, rnd.choice(EDGES + [rnd.getrandbits(32) - (1 << 31)]))
            push(f, rnd.choice(EDGES + [rnd.getrandbits(32) - (1 << 31)]))
        elif n == 12:
            push(f, rnd.choice([1, -1, 2, 3, 0x10000, -0x10000, 0x7FFFFFFF, -0x80000000, 77]))
            push(f, rnd.choice(EDGES + [rnd.getrandbits(32) - (1 << 31)]))
        ops = [(6, n)]
        a.ins(25, ops, rnd.random() < 0.1)

    def body(f, subs):
        pending = []
        for _ in range(rnd.randint(4, 30)):
            while pending and rnd.random() < 0.3:
                a.place(pending.pop(rnd.randrange(len(pending))))
            r = rnd.random()
            if r < 0.35:
                op = rnd.choice(BINARY)
                ops = [dest(f), source(f), source(f)]
                if stale and rnd.random() < 0.05:
                    ops[2] = (2, rnd.getrandbits(16))  # mode 2 as operand 3: the stale $t4 (5)
                a.ins(op, ops, long_flag(ops))
            elif r < 0.45:
                op = rnd.choice(UNARY)
                ops = [dest(f), source(f)]
                a.ins(op, ops, long_flag(ops))
            elif r < 0.55:
                lab = new_label()
                pending.append(lab)
                op = rnd.choice((15, 16, 16, 17))
                if op == 15:
                    a.ins(15, [(3, ("label", lab))], rnd.random() < 0.2)
                else:
                    cond = source(f, allow_result=False)
                    if stale and rnd.random() < 0.1:
                        cond = (5, 0)  # the stale $t2 (6): jz never jumps, jnz always does
                    a.ins(op, [cond, (3, ("label", lab))], rnd.random() < 0.15)
            elif r < 0.75:
                builtin(f)
            elif r < 0.85 and subs:
                name, nargs = rnd.choice(subs)
                for _ in range(nargs):
                    push(f)
                a.ins(25, [(3, ("label", name))], rnd.random() < 0.2)
            else:
                # ldx / stx: a word array at a local, BSS, data or result address
                op = rnd.choice((29, 30))
                kind = rnd.random()
                if kind < 0.3:
                    base, top = (0, -f["n"]), f["n"] // 4
                elif kind < 0.55:
                    base, top = (1, 0), bss_words
                elif kind < 0.9:
                    base, top = (2, 0), data_words
                else:
                    base, top = (5, 0), 2
                index = (4, rnd.randrange(top))
                if base[0] == 2 and stale and rnd.random() < 0.2:
                    index = (2, rnd.getrandbits(16))  # stale $t4 = 5: data[5]
                first = dest(f) if op == 29 else source(f, allow_result=False)
                if op == 30 and first[0] == 2:
                    first = (2, rnd.randint(-0x8000, 0x7FFF))
                a.ins(op, [first, base, index])
        for lab in pending:
            a.place(lab)

    def function(name, nargs, subs, main=False):
        n = 4 * rnd.randint(2, 8)
        f = {"n": n}

        def pick():
            if nargs and rnd.random() < 0.35:
                return 8 + 4 * rnd.randrange(nargs)  # an argument
            return -4 * rnd.randint(1, n // 4)  # a local
        f["local"] = pick
        a.place(name)
        a.ins(27, [(4, n)])
        body(f, subs)
        if main or rnd.random() < 0.5:
            a.ins(28, [])
        else:
            ops = [source(f)]
            a.ins(26, ops, long_flag(ops))

    subs = [("F%d" % k, rnd.randint(0, 3)) for k in range(rnd.randint(0, 3))]
    function("main", 0, subs, main=True)
    for k, (name, nargs) in enumerate(subs):
        function(name, nargs, subs[k + 1:])
    code = a.finish()
    if len(code) % 2:
        code.append(0)
    data_off = 0x20 + 2 * len(code)
    bss_off = data_off + 4 * data_words
    entry = rnd.randrange(5)
    starts = [a.labels["main"]] + [rnd.choice([a.labels["main"]] + [a.labels[s] for s, n in subs if n == 0])
                                   for _ in range(4)]
    header = [0x1000, 33, bss_off + 4 * bss_words, 4 * bss_words, data_off, bss_off, 0] + starts[1:] + [0]
    regions = [Region(halves_be(header) + bytes(8), addr=TASK, layout=[("h", 12), ("w", 2)]),
               Region(halves_be(code), addr=TASK + 0x20, layout="h"),
               Region(words_be([rnd.getrandbits(32) for _ in range(data_words)]), addr=TASK + data_off, out=True),
               Region(words_be([rnd.getrandbits(32) for _ in range(bss_words)]), addr=TASK + bss_off, out=True),
               Region(words_be([rnd.getrandbits(32) for _ in range((STACK_HI - STACK_LO) // 4)]), addr=STACK_LO,
                      out=True),
               Region(words_be([rnd.getrandbits(32) for _ in range(4)]), addr=RESULT_BLOCK, out=True),
               Region(bytes(4), name="gScriptSavedSp", scratch=True),
               Region(bytes(SLOTS), name="gScriptOperandSlots", layout="b"),
               Region(bytes([rnd.choice([1, 2, 3, 0, 255])]), name="gFrameSteps", layout="b"),
               Region(rnd.getrandbits(64).to_bytes(8, "big"), name="gRandomState", layout="d", out=True)]
    # a script function that runs more than once calls its handlers again: spare results
    results += [rnd.getrandbits(32) for _ in range(len(results) * 64 + 64)]  # a loop can run a handler again and again
    regions += table_regions() + callee_regions(results, len(results) + 400)
    return Case([TASK, entry], regions, note="%d halfwords, %d functions, entry %d, %d handler results" % (
        len(code), 1 + len(subs), entry, len(results)))


def task_cases(rnd, count):
    for _ in range(1500 * count):
        yield task_case(rnd)


SPECS.append(Spec("script_runTask", ["i", "i"], "v", task_cases,
                  cover=["script_runTask", "script_callStartHandler", "script_builtinRandom",
                         "script_builtinFrameSteps", "script_builtinCountUp", "script_builtinCountDown",
                         "script_builtinFixMul", "script_builtinFixDiv", "script_exitTask"],
                  unreachable={"script_exitTask": [0x18, 0x1C]},
                  callees=[n for t in SCRIPT_HANDLERS.values() for n in t.values()]
                  + ["script_alwaysTrue%d" % n for n in (0, 1, 2, 13)],
                  div0_reported=True))


# The builtins alone, with the edge values of their one or two arguments -----------------------------------------
def builtin_cases(values, pairs=False, frame_steps=False, state=False):
    def cases(rnd, count):
        for _ in range(300 * count):
            a = rnd.choice(values) if rnd.random() < 0.6 else rnd.getrandbits(32) - (1 << 31)
            b = rnd.choice(values) if rnd.random() < 0.6 else rnd.getrandbits(32) - (1 << 31)
            if state and a == 0:
                a = 1
            if pairs and b == 0:
                b = 1
            regions = [Region(words_be([a, b]), addr=ARGS)]
            if frame_steps:
                regions.append(Region(bytes([rnd.choice([0, 1, 2, 3, 4, 255])]), name="gFrameSteps", layout="b"))
            if state:
                regions.append(Region(rnd.getrandbits(64).to_bytes(8, "big"), name="gRandomState", layout="d",
                                      out=True))
            yield Case([ARGS], regions)
    return cases


SMALL = [-0x80000000, -0x7FFFFFFF, -256, -255, -3, -2, -1, 0, 1, 2, 3, 4, 254, 255, 256, 0x7FFFFFFE, 0x7FFFFFFF,
         0x10000, -0x10000, 0x8000, 0xFFFF]
SPECS.append(Spec("script_builtinCountUp", ["i"], "i", builtin_cases(SMALL, frame_steps=True)))
SPECS.append(Spec("script_builtinCountDown", ["i"], "i", builtin_cases(SMALL, frame_steps=True)))
SPECS.append(Spec("script_builtinFixMul", ["i"], "i", builtin_cases(SMALL)))
SPECS.append(Spec("script_builtinFixDiv", ["i"], "i", builtin_cases(SMALL, pairs=True)))
# script_builtinRandom keeps $ra in $s7 and does not restore it, as script_callStartHandler does: only
# script_runTask calls them, and its epilogue restores $s7. So they are compared inside script_runTask only.
