/*
 * The C versions of the hand-written task script interpreter (conker/src/game/Script/ScriptInterp/scriptinterp.s;
 * ADR 0008): script_runTask, script_callStartHandler with its three other entries, and the builtins. The file also
 * holds script_exitTask (conker/src/game/Script/TaskExit/taskexit.s). That routine has no code of its own after its
 * first two instructions: it branches into the epilogue of script_runTask (.L150AE0AC) with the stack pointer that
 * script_runTask saved, so it is the far end of script_runTask's own exit. The equivalence tool (port/tools/equiv,
 * spec scriptinterp.py) compares each routine with the original. docs/formats/script.md describes the machine.
 *
 * Each local variable below holds the register of the same name, so that the C keeps the original's reads of
 * registers that the instruction did not set (the stale reads, port/docs/research/hasm-equiv.md, "script_runTask").
 * Addresses are 32-bit (ADR 0005), and the script stack holds them as words, as on the N64.
 */

#include "port/memory.h"
#include <setjmp.h>
#include <stdint.h>
#include <ultra64.h>
#include "structs.h"
#include "conker/collision.h"
#include "conker/game.h"
#include "conker/math.h"
#include "conker/script.h"
#include "port/host.h"
#include "shared.h"

/* The .bss of scriptinterp.s, which the program places with its N64 layout (port/tools/genstubs.py). */
extern s32 gScriptPushCount, gScriptResult;
extern u32 D_800D384C;     /* the address of the result register, written with it */
extern u8 gScriptStack[];  /* 0x6000 bytes; the interpreter uses 0x1800 of them, from +0x17FC down */

s32 script_alwaysTrue0(s32 arg0);
s32 script_alwaysTrue1(s32 arg0);
s32 script_alwaysTrue2(s32 arg0);
s32 script_alwaysTrue13(s32 arg0);
s32 script_callStartHandler(u32 args);
s32 script_builtinRandom(u32 args);
s32 script_builtinFrameSteps(u32 args);
s32 script_builtinCountUp(u32 args);
s32 script_builtinCountDown(u32 args);
s32 script_builtinFixMul(u32 args);
s32 script_builtinFixDiv(u32 args);

#define WORD(a) (*(s32 *)port_hostPtr((u32)(a)))
#define HALF(a) (*(u16 *)port_hostPtr((u32)(a)))
#define SHALF(a) (*(s16 *)port_hostPtr((u32)(a)))
#define ADDR(p) ((u32)(uintptr_t)(p))

/* The handler tables (cmdtables.c) are declared without a prototype. A start or end handler takes (id, cmd), a query
   or command handler (id, arg, cmd). cmd is the address of the arguments on the script stack. Most handlers take it as
   a pointer, and a few declare it as an s32 that they do not read. So with the window base PORT_H (port/memory.h) the
   calls pass the host pointer of the word. Without it they pass the word, as before. */
#if PORT_H
typedef s32 (*StartHandler)(u32, void *);
typedef s32 (*QueryHandler)(u32, s32, void *);
#define HANDLER_CMD(word) port_hostPtr(word)
#else
typedef s32 (*StartHandler)(u32, u32);
typedef s32 (*QueryHandler)(u32, s32, u32);
#define HANDLER_CMD(word) (word)
#endif

/* The 32-bit immediate that lwl and lwr read at a halfword address. The code of a task is in host halfwords
   (port/src/data/convert.c, bank 0x14), so the high half is the first one. */
#define LONG_IMM(a) ((s32)(((u32)HALF(a) << 16) | HALF((a) + 2)))

/* The remainder of MIPS `div` (HI), next to divN64 (shared.h): the dividend for a divisor of 0 (the same source),
   and 0 for INT_MIN / -1. */
static s32 remN64(s32 n, s32 d) {
    if (d == 0) {
        return n;
    }
    if (d == -1) {
        return 0;
    }
    return n % d;
}

/* A builtin of gScriptBuiltins, by its number. a0 is the script stack pointer. The start and end handlers get the
   interpreter's $a2 as a third argument; their compiled code reads two arguments only. */
static s32 runBuiltin(s32 index, u32 sp) {
    switch (index) {
    case 0:
        return script_alwaysTrue0((s32)sp);
    case 1:
        return script_alwaysTrue1((s32)sp);
    case 2:
        return script_alwaysTrue2((s32)sp);
    case 3:
        return script_callStartHandler(sp);
    case 4:
    case 5:
    case 6: {
        /* .L150AE108, .L150AE118 and .L150AE12C: the other tables, through the code of script_callStartHandler */
        u32 cmd = (u32)WORD(sp);
        u32 cls = (cmd & 0xF000) >> 12;
        if (cls == 0) {
            return 0;
        }
        if (index == 4) {
            return ((StartHandler)gScriptEndHandlers[cls - 1])(cmd & 0xFFFF0FFF, HANDLER_CMD(sp));
        }
        if (index == 5) {
            return ((QueryHandler)gScriptQueryHandlers[cls - 1])(cmd & 0xFFFF0FFF, WORD(sp + 4), HANDLER_CMD(sp));
        }
        return ((QueryHandler)gScriptCommandHandlers[cls - 1])(cmd & 0xFFFF0FFF, WORD(sp + 4), HANDLER_CMD(sp));
    }
    case 7:
        return script_builtinRandom(sp);
    case 8:
        return script_builtinFrameSteps(sp);
    case 9:
        return script_builtinCountUp(sp);
    case 10:
        return script_builtinCountDown(sp);
    case 11:
        return script_builtinFixMul(sp);
    case 12:
        return script_builtinFixDiv(sp);
    case 13:
        return script_alwaysTrue13((s32)sp);
    default: /* 14 is 0 in the table, and the table ends there: the N64 jumps to that word */
        port_fatal("script_runTask: builtin %d", index);
    }
}

/* The body of script_runTask, after it saved its stack pointer. */
static void runScript(IdRecord *task, s32 entry) {
    u32 s0 = ADDR(task), s1, s2, s3, s4, s5, a1, a2 = 0, a3 = 0, t0 = 0, w, mode, slots, top;
    s32 t2 = 0, t3 = 0, t4 = 0, s6 = 0, op;

    s5 = s4 = ADDR(gScriptStack) + 0x17FC;
    s2 = s0 + HALF(s0 + 0xA);
    s3 = s0 + HALF(s0 + 0x8);
    switch (entry) { /* jtbl_800885C0 */
    case TASK_ENTRY_START:
        s1 = s0 + 0x20;
        break;
    case TASK_ENTRY_INIT:
        s1 = s0 + HALF(s0 + 0xE);
        break;
    case TASK_ENTRY_RUN:
        s1 = s0 + HALF(s0 + 0x10);
        break;
    case TASK_ENTRY_PURGE:
        s1 = s0 + HALF(s0 + 0x12);
        break;
    case TASK_ENTRY_DONE:
        s1 = s0 + HALF(s0 + 0x14);
        break;
    default:
        port_fatal("script_runTask: entry %d", entry);
    }
    gScriptCmdWordCount = 0;
    gScriptPushCount = 0;
    a1 = (u32)entry << 2;

    for (;;) {
        /* .L150ADBC4: the instruction word, then the operands that gScriptOperandSlots gives */
        w = HALF(s1);
        s1 += 2;
        op = w & 0x3F;
        slots = gScriptOperandSlots[op];
        if (slots != 1) {
            mode = (w & 0xE000) >> 13;
            s6 = (w & 0x40) >> 6;
            a1 = mode;
            switch (mode) { /* jtbl_800885D4: operand 1, in $a2 and $t2 */
            case 0:
                t2 = SHALF(s1);
                s1 += 2;
                a2 = s4 + t2;
                t2 = WORD(a2);
                break;
            case 1:
                t2 = SHALF(s1);
                s1 += 2;
                a2 = s2 + t2;
                t2 = WORD(a2);
                break;
            case 2: /* the address; $t2 keeps the offset */
                t2 = SHALF(s1);
                s1 += 2;
                a2 = s3 + t2;
                break;
            case 5: /* the result register: the original loads no value, so $t2 keeps the shift count 6 */
                a2 = ADDR(&gScriptResult);
                s1 += 2;
                D_800D384C = a2;
                t2 = 6;
                break;
            case 3:
            case 4:
            case 6:
                a2 = s1;
                if (s6 == 0) {
                    s1 += 2;
                    t2 = SHALF(a2);
                } else {
                    t2 = LONG_IMM(a2);
                    s1 += 4;
                    s6 = 0;
                }
                break;
            default: /* 7 reads the word after the table */
                port_fatal("script_runTask: mode 7");
            }
            if (slots != 2) {
                mode = (w & 0x1C00) >> 10;
                switch (mode) { /* jtbl_800885F0: operand 2, in $a3 and $t3 */
                case 0:
                    t3 = SHALF(s1);
                    s1 += 2;
                    a3 = s4 + t3;
                    t3 = WORD(a3);
                    break;
                case 1:
                    t3 = SHALF(s1);
                    s1 += 2;
                    a3 = s2 + t3;
                    t3 = WORD(a3);
                    break;
                case 2:
                    t3 = SHALF(s1);
                    s1 += 2;
                    a3 = s3 + t3;
                    break;
                case 5:
                    a3 = ADDR(&gScriptResult);
                    s1 += 2;
                    D_800D384C = a3;
                    t3 = WORD(a3);
                    break;
                case 3:
                case 4:
                case 6:
                    a3 = s1;
                    if (s6 == 0) {
                        s1 += 2;
                        t3 = SHALF(a3);
                    } else {
                        t3 = LONG_IMM(a3);
                        s1 += 4;
                        s6 = 0;
                    }
                    break;
                default:
                    port_fatal("script_runTask: mode 7");
                }
                if (slots != 3) {
                    mode = (w & 0x380) >> 7;
                    switch (mode) { /* jtbl_8008860C: operand 3, in $t0 and $t4 */
                    case 0:
                        t4 = SHALF(s1);
                        s1 += 2;
                        t0 = s4 + t4;
                        t4 = WORD(t0);
                        break;
                    case 1:
                        t4 = SHALF(s1);
                        s1 += 2;
                        t0 = s2 + t4;
                        t4 = WORD(t0);
                        break;
                    case 2: /* .L150ADDFC reads no halfword: $t4 keeps the shift count 5 */
                        s1 += 2;
                        t4 = 5;
                        t0 = s3 + t4;
                        break;
                    case 5:
                        t0 = ADDR(&gScriptResult);
                        s1 += 2;
                        D_800D384C = t0;
                        t4 = WORD(t0);
                        break;
                    case 3:
                    case 4:
                    case 6:
                        t0 = s1;
                        if (s6 == 0) {
                            s1 += 2;
                            t4 = SHALF(t0);
                        } else {
                            t4 = LONG_IMM(t0);
                            s1 += 4;
                            s6 = 0;
                        }
                        break;
                    default:
                        port_fatal("script_runTask: mode 7");
                    }
                }
            }
        }

        switch (op) { /* gScriptOpHandlers */
        case 1: /* add: the N64 traps on a signed overflow */
            WORD(a2) = (s32)((u32)t3 + (u32)t4);
            break;
        case 2: /* sub: the same */
            WORD(a2) = (s32)((u32)t3 - (u32)t4);
            break;
        case 3:
            WORD(a2) = MUL(t3, t4);
            break;
        case 4:
            WORD(a2) = divN64(t3, t4);
            break;
        case 5:
            WORD(a2) = remN64(t3, t4);
            break;
        case 6: /* neg: the N64 traps on -2^31 */
            WORD(a2) = (s32)(0u - (u32)t3);
            break;
        case 7:
            WORD(a2) = t3 == 0;
            break;
        case 8:
            WORD(a2) = ~t3;
            break;
        case 9:
            WORD(a2) = t3 & t4;
            break;
        case 10:
            WORD(a2) = t3 | t4;
            break;
        case 11:
            WORD(a2) = t3 ^ t4;
            break;
        case 12:
            WORD(a2) = (s32)((u32)t3 << (t4 & 31));
            break;
        case 13:
            WORD(a2) = t3 >> (t4 & 31);
            break;
        case 14:
            WORD(a2) = t3;
            break;
        case 15:
            s1 = (u32)t2 + s0;
            break;
        case 16:
            if (t2 == 0) {
                s1 = (u32)t3 + s0;
            }
            break;
        case 17:
            if (t2 != 0) {
                s1 = (u32)t3 + s0;
            }
            break;
        case 18:
            WORD(a2) = t3 < t4;
            break;
        case 19:
            WORD(a2) = t4 < t3;
            break;
        case 20:
            WORD(a2) = !(t4 < t3);
            break;
        case 21:
            WORD(a2) = !(t3 < t4);
            break;
        case 22:
            WORD(a2) = t3 == t4;
            break;
        case 23:
            WORD(a2) = t3 != t4;
            break;
        case 24: /* push: the address for a data operand, else the value */
            s5 -= 4;
            gScriptPushCount++;
            WORD(s5) = a1 == 2 ? (s32)a2 : t2;
            break;
        case 25: /* call */
            gScriptCmdWordCount = gScriptPushCount;
            if (a1 == 6) { /* a builtin, with the pushed words as its arguments; they stay on the stack */
                gScriptPushCount = 0;
                gScriptResult = runBuiltin(t2, s5);
                D_800D384C = ADDR(&gScriptResult);
            } else { /* a script function: push the return pc */
                s5 -= 4;
                WORD(s5) = (s32)s1;
                gScriptPushCount = 0;
                s1 = (u32)t2 + s0;
            }
            break;
        case 27: /* enter: the N64 traps if sp - n overflows */
            s5 -= 4;
            WORD(s5) = (s32)s4;
            s4 = s5;
            s5 -= (u32)t2;
            break;
        case 26: /* retv, then ret */
            gScriptResult = t2;
            D_800D384C = ADDR(&gScriptResult);
            /* fall through */
        case 28: /* ret: leave when the stack is empty again */
            s5 = s4;
            s4 = (u32)WORD(s5);
            s5 += 4;
            s1 = (u32)WORD(s5);
            s5 += 4;
            gScriptCmdWordCount = 0;
            top = ADDR(gScriptStack) + 0x17FC;
            gScriptPushCount = 0;
            if ((s32)s5 < (s32)top) {
                break;
            }
            return;
        case 29: /* ldx */
            t4 <<= 2;
            a3 += (u32)t4;
            t2 = WORD(a3);
            WORD(a2) = t2;
            break;
        case 30: /* stx */
            t4 <<= 2;
            a3 += (u32)t4;
            WORD(a3) = t2;
            break;
        default: /* 0 in the table (opcode 0), or past its end: the N64 jumps to that word */
            port_fatal("script_runTask: opcode %d", op);
        }
    }
}

/*
 * script_runTask: runs the script of `task` from entry point `entry` (enum TaskEntry) until the `ret` that empties
 * the script stack, or until a command handler calls script_exitTask. gScriptSavedSp holds the address of the jump
 * buffer where the original holds its stack pointer. A nested run overwrites it and does not restore it, as the
 * original does; the attract run has no nested run and no call of script_exitTask (tools/hasmtrace/scriptprobe.py).
 * sLiveRun is the jump buffer of the innermost run that has not returned. It is the port's own: the original has
 * no such word.
 */
static jmp_buf *sLiveRun;

void script_runTask(IdRecord *task, s32 entry) {
    jmp_buf exitJump;
    jmp_buf *outer = sLiveRun; /* not changed after setjmp, so longjmp keeps it */
    sLiveRun = &exitJump;
    gScriptSavedSp = (s32)ADDR(&exitJump);
    if (setjmp(exitJump) == 0) {
        runScript(task, entry);
    }
    sLiveRun = outer;
}

/* script_exitTask: leaves the running script_runTask from a command handler. The original sets $sp to
   gScriptSavedSp and runs the epilogue of script_runTask; with gScriptSavedSp 0 it faults. After a nested run
   returns, gScriptSavedSp still names the frame of that run, which is dead. The original then restores the saved
   registers from a dead frame, and the C would jump into a dead jump buffer. So the port stops by name there. The
   game cannot depend on that case. */
void script_exitTask(void) {
    s32 saved = gScriptSavedSp;
    gScriptSavedSp = 0;
    if (saved == 0) {
        port_fatal("script_exitTask: no script runs");
    }
    if (sLiveRun == NULL || (u32)saved != ADDR(sLiveRun)) {
        port_fatal("check: script_exitTask: gScriptSavedSp 0x%08x is not the innermost live script_runTask (0x%08x):"
                   " a nested run returned", (u32)saved, ADDR(sLiveRun));
    }
#ifdef PORT_64BIT
    /* The script word identifies the live frame. A host stack can be above 4 GB. */
    longjmp(*sLiveRun, 1);
#else
    longjmp(*(jmp_buf *)port_hostPtr((u32)saved), 1);
#endif
}

/* script_callStartHandler: the start handler of the command word args[0]: bits 12-15 select the class, 0 has none. */
s32 script_callStartHandler(u32 args) {
    u32 cmd = (u32)WORD(args);
    u32 cls = (cmd & 0xF000) >> 12;
    if (cls == 0) {
        return 0;
    }
    return ((StartHandler)gScriptStartHandlers[cls - 1])(cmd & 0xFFFF0FFF, HANDLER_CMD(args));
}

/* math_random() % args[0]. The original reads args[0] before the call. divu by 0 gives the dividend in HI (an
   assumption: no case of the tool and no call of the attract run divides by 0). */
s32 script_builtinRandom(u32 args) {
    u32 d = (u32)WORD(args);
    u32 r = math_random();
    return d == 0 ? (s32)r : (s32)(r % d);
}

s32 script_builtinFrameSteps(u32 args) {
    (void)args;
    return gFrameSteps;
}

/* args[0] + gFrameSteps: 0 when the sum crosses from below 0, 1 when args[0] is 0, else the sum. The add traps on
   a signed overflow on the N64. */
s32 script_builtinCountUp(u32 args) {
    s32 t2 = WORD(args);
    s32 t3 = (s32)((u32)t2 + gFrameSteps);
    if (t2 < 0 && t3 >= 0) {
        return 0;
    }
    if (t2 == 0) {
        return 1;
    }
    return t3;
}

/* args[0] - gFrameSteps: 1 when it falls below 2 from 2 or more, 0 when args[0] is 1, else the difference. */
s32 script_builtinCountDown(u32 args) {
    s32 t2 = WORD(args);
    s32 t3 = (s32)((u32)t2 - gFrameSteps);
    if (t2 >= 2 && t3 < 2) {
        return 1;
    }
    if (t2 == 1) {
        return 0;
    }
    return t3;
}

/* (args[0] * args[1]) >> 16 in 64 bits (dmult, dsrlv); the low word. */
s32 script_builtinFixMul(u32 args) {
    s64 p = (s64)WORD(args) * (s64)WORD(args + 4);
    return (s32)(u32)((u64)p >> 16);
}

/* (args[0] << 16) / args[1] in 64 bits (dsll, ddiv); the low word. For a divisor of 0 the quotient follows the
   rule of divN64 (an assumption, as for script_builtinRandom). */
s32 script_builtinFixDiv(u32 args) {
    s64 n = (s64)WORD(args) * 65536;
    s64 d = WORD(args + 4);
    if (d == 0) {
        return n < 0 ? 1 : -1;
    }
    return (s32)(u32)(u64)(n / d);
}
