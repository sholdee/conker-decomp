/* ---- port/oracle: the trace code (README.md, "The trace code"). oracle.py gen puts the state list's declarations
 * and constants before it and hooks.c after it, record.sh compiles it on its own with -O2 and links it at the alias
 * 0x10410000 of ORC_CODE against the symbols of the US build's ELF, and the emulator front end writes it into the
 * upper RAM before the first instruction. It is not in the ROM. The wrappers of hooks.c call it. ----
 * Record mode writes the inputs and the state trace of the reference run into a ring in the upper 4 MB of RDRAM,
 * which the game does not use (tools/dyntrace/runtime.c). The emulator front end (orarun.py) drains the ring
 * once per rendered frame. Replay mode (README.md, "Replay") reads the main thread's inputs back from a recording
 * that the front end loaded, gives them to the game in place of the real reads, and writes the records again.
 *   0x80400200 game  'ORC1' once a record was written
 *   0x80400204 game  the committed write offset (bytes, it only grows; the host reads up to here)
 *   0x80400208 host  the read offset (bytes; everything before it is drained)
 *   0x8040020C game  records dropped because the ring was full (sticky: after the first drop, all are dropped)
 *   0x80400210 game  the logic frames recorded (STATE records)
 *   0x80400214 game  the number of state entries, 0x80400218 the CRC32 of state.us.tsv (from state.c)
 *   0x8040021C game  the write cursor of the record that is being written
 *   0x80400220 host  (16 bits, a cheat poke) the mode: 0x5243 'RC' record, 0x5250 'RP' replay
 *   0x80400224 game  1: replay mode waits for the input (dyn_orInit)
 *   0x80400228 host  the input words loaded at ORC_IN, then 0x8040022C = 'LOAD' when they are complete
 *   0x80400230 game  replay: the input cursor (words)
 *   0x80400234 game  replay: the first error (kind | 0x100 a wrong key | 0x200 no input left | 0x300 too many
 *                    deferred messages), 0x80400238 the input cursor of the error
 *   0x8040023C game  scheduler writes of gFrameTicks while the main thread was in a frame (after a type 1 message)
 *   0x80400240 game  calls of an init-code wrapper before dyn_orInit set the words (unrecorded reads)
 *   0x80400244-0x8040026F  the entry words: the address of each function of ORC_ENTRIES (oracle.py), which
 *                    dyn_orInit writes. The wrappers of hooks.c test them to see if the trace code is ready
 *   0x80400270 game  the low word of the last osGetTime result (dyn_orTimeAt; hooks.c, orc_time, reads it)
 *   0x80400274 game  failed heap allocations (heap_alloc returned NULL), 0x80400278 failed sound-state
 *                    allocations (audio_allocSoundState returned NULL): hooks.tsv counts them on any thread
 *   0x80410000  host  this code (ORC_CODE, up to 0x8041C000), 0x8041C000 its statics (up to 0x80420000)
 *   0x80420000  host  the state table (orc_state), 2 words per entry of state.us.tsv (up to 8192 entries)
 *   0x80430000-0x806FFFFF  replay: the input (ORC_IN, the records that the main thread reads, as recorded)
 *   0x80780000-0x807FFFFF  the ring (512 KB), after the distinct-event table of runtime.c
 * A record: one header word (kind | payload words << 8 | thread id << 24), then the payload words.
 * Interrupts are off while a record is written, so a thread that preempts the writer cannot mix its words into the
 * record. No initialized statics: the front end writes the code again at each VI, so a static with a value would
 * be reset. dyn_orInit clears the statics.
 */
#define DYN_WORD(a) (*(volatile u32 *)(a))
#define DYN_FRAME_NOW DYN_WORD(0x8040003C)
#define DYN_IS_RAM(p) ((u32)(p) >= 0x80000400 && (u32)(p) < 0x80400000)
#define ORC(a) DYN_WORD(0x80400200 + (a))
#define ORC_RING 0x80780000
#define ORC_RING_SIZE 0x80000
#define ORC_IN 0x80430000
#define ORC_IN_WORDS 0xB4000
#define ORC_MAIN_THREAD 3
#define ORC_DEFER 8
#define ORC_TAB 0x80420000

extern s32 gTotalTicks;
extern s32 level;
extern Actor movement_obj[];
extern s8 gPlayerCount;
extern OSThread *__osRunningThread;
u32 __osDisableInt(void);
void __osRestoreInt(u32 mask);
extern s32 gFrameTicks;
extern OSMesgQueue gGameMesgQueue;
extern u32 orc_bssStart[];  /* trace.ld */
extern u32 orc_bssEnd[];

/* The SDK functions, called through these pointers (dyn_orInit sets them): a jal cannot reach them from here. */
static u32 (*orc_disableInt)(void);
static void (*orc_restoreInt)(u32 mask);
static s32 (*orc_recvMesg)(OSMesgQueue *q, OSMesg *m, s32 flag);

static u32 orc_mask;      /* the interrupt mask to restore when the record is closed */
static s32 orc_lastMsg;   /* the type of the last message that game_processMessage received */
static s32 orc_ran;       /* game_updateFrameTiming ran since the last sync */
static s32 orc_inFrame;   /* the main thread is between a type 1 message and the sync point */
static s32 orc_replay;    /* replay mode, from dyn_orInit */
static s32 orc_schedSaved; /* dyn_orSched: the gFrameTicks of the main thread while the scheduler stores its own */
static s16 *orc_defer[ORC_DEFER]; /* replay: messages received before the recording's turn for them */
static s32 orc_deferN;


static void orc_word(u32 w) {
    u32 at;

    at = ORC(0x1C);
    DYN_WORD(ORC_RING + (at & (ORC_RING_SIZE - 1))) = w;
    ORC(0x1C) = at + 4;
}

/* Opens a record of `n` payload words; returns 0 (and writes nothing) when the ring has no room. */
static s32 orc_open(s32 kind, s32 n) {
    u32 wr;

    orc_mask = orc_disableInt();
    ORC(0x00) = 0x4F524331;
    wr = ORC(0x04);
    if (ORC(0x0C) != 0 || wr - ORC(0x08) + (n + 1) * 4 > ORC_RING_SIZE) {
        ORC(0x0C) = ORC(0x0C) + 1;
        orc_restoreInt(orc_mask);
        return 0;
    }
    ORC(0x1C) = wr;
    orc_word(kind | (n << 8) | ((__osRunningThread->id & 0xFF) << 24));
    return 1;
}

/* Commits the record: the host sees it only now, so a drain never reads half a record. */
static void orc_close(void) {
    ORC(0x04) = ORC(0x1C);
    orc_restoreInt(orc_mask);
}

/* Replay: stops the replay at its first error. The hooks give the real values from then on, and the front end
 * stops the run at its next frame. */
static void orc_fail(s32 code) {
    if (ORC(0x34) == 0) {
        ORC(0x34) = code;
        ORC(0x38) = ORC(0x30);
    }
    orc_replay = 0;
}

/* Replay: the payload of the next input record, which must be of this kind, or 0 (not replay mode, not the main
 * thread, or an error). The caller checks the key (the payload's first word) with orc_key. */
static u32 *orc_in(s32 kind) {
    u32 at;
    u32 h;

    if (!orc_replay || __osRunningThread->id != ORC_MAIN_THREAD) {
        return 0;
    }
    at = ORC(0x30);
    h = DYN_WORD(ORC_IN + at * 4);
    if (at >= ORC(0x28)) {
        orc_fail(kind | 0x200);
        return 0;
    }
    if ((h & 0xFF) != kind) {
        orc_fail(kind | 0x100);
        return 0;
    }
    ORC(0x30) = at + 1 + ((h >> 8) & 0xFFFF);
    return (u32 *)(ORC_IN + at * 4 + 4);
}

static u32 *orc_key(s32 kind, u32 key) {
    u32 *p;

    p = orc_in(kind);
    if (p != 0 && p[0] != key) {
        ORC(0x30) = ORC(0x30) - 1 - ((DYN_WORD((u32)p - 4) >> 8) & 0xFFFF);
        orc_fail(kind | 0x100);
        return 0;
    }
    return p;
}

/* VALUE: a value that the main thread reads and another thread (or the hardware) writes: src (README.md,
 * "Values that other threads write") and the value that the game receives. */
s32 dyn_orValue(s32 src, s32 v) {
    u32 *p;

    p = orc_key(7, src);
    if (p != 0) {
        v = p[1];
    }
    if (orc_open(7, 2)) {
        orc_word(src);
        orc_word(v);
        orc_close();
    }
    return v;
}

/* DATA: bytes that the main thread reads, with the call's result: src, ret, the byte count, the bytes. */
s32 dyn_orData(s32 src, u8 *dst, s32 n, s32 ret) {
    u32 *p;
    u32 w;
    s32 i;
    s32 k;

    p = orc_key(8, src);
    if (p != 0) {
        ret = p[1];
        n = p[2];
        for (i = 0; i < n; i++) {
            dst[i] = ((u8 *)&p[3])[i];
        }
    }
    if (orc_open(8, 3 + ((n + 3) >> 2))) {
        orc_word(src);
        orc_word(ret);
        orc_word(n);
        for (i = 0; i < n; i += 4) {
            w = 0;
            for (k = 0; k < 4; k++) { /* the bytes after the n-th are 0, not what the buffer holds */
                w = (w << 8) | (i + k < n ? dst[i + k] : 0);
            }
            orc_word(w);
        }
        orc_close();
    }
    return ret;
}

/* osRecvMesg that does not block, for a queue that another thread fills: DATA with the message word. */
s32 dyn_orRecv(s32 src, OSMesgQueue *q, OSMesg *m, s32 flag) {
    s32 r;

    r = orc_recvMesg(q, m, flag);
    return dyn_orData(src, (u8 *)m, (r == 0 && m != NULL) ? 4 : 0, r);
}

/* sched_startGfxTask (scheduler thread), before (phase 0) and after (phase 1) it stores gFrameTicks. Record mode:
 * TICKW, the value and whether the main thread is in a frame (0x8040023C counts those). Replay: the store does not
 * reach the main thread, which sees only the recorded values. */
s32 dyn_orSched(s32 phase) {
    if (phase == 0) {
        orc_schedSaved = gFrameTicks;
        return 0;
    }
    if (orc_replay) {
        gFrameTicks = orc_schedSaved;
        return 0;
    }
    if (orc_inFrame) {
        ORC(0x3C) = ORC(0x3C) + 1;
    }
    if (orc_open(9, 2)) {
        orc_word(gFrameTicks);
        orc_word(orc_inFrame);
        orc_close();
    }
    return 0;
}

/* boot_runGame, after game_clearBss (hooks.tsv): the first call of the trace code, before any input, through the
 * word that the host wrote with the code. It clears the statics, sets the SDK pointers and the entry words of the
 * other hooks (ORC_ENTRIES, which oracle.py gen writes) and waits for the mode. Replay mode then waits until the
 * front end loaded the input. */
s32 dyn_orInit(void) {
    u32 *p;

    for (p = orc_bssStart; p < orc_bssEnd; p++) {
        *p = 0;
    }
    orc_disableInt = __osDisableInt;
    orc_restoreInt = __osRestoreInt;
    orc_recvMesg = osRecvMesg;
    ORC_ENTRIES;
    /* the front end's cheat poke writes the mode at a VI, a point of emulated time that the host does not move */
    while (*(volatile u16 *)0x80400220 == 0) {
    }
    if (*(volatile u16 *)0x80400220 == 0x5250) {
        ORC(0x24) = 1;
        while (ORC(0x2C) != 0x4C4F4144) {
        }
        orc_replay = 1;
    }
    return 0;
}

/* game_processMessage, after osRecvMesg (hooks.tsv): MSG, the message type and gFrameTicks as received; returns
 * the message to handle. Replay: the message of the recording's type, and its gFrameTicks. A message of another
 * type waits in orc_defer for its turn. */
s32 dyn_orMsg(s16 *m) {
    u32 *p;
    s32 i;

    p = orc_in(1);
    if (p != 0) {
        orc_defer[orc_deferN++] = m;
        for (;;) {
            for (i = 0; i < orc_deferN && *orc_defer[i] != (s32)p[0]; i++) {
            }
            if (i < orc_deferN) {
                m = orc_defer[i];
                for (orc_deferN--; i < orc_deferN; i++) {
                    orc_defer[i] = orc_defer[i + 1];
                }
                gFrameTicks = p[1];
                break;
            }
            if (orc_deferN == ORC_DEFER) {
                orc_fail(0x301);
                m = orc_defer[--orc_deferN];
                break;
            }
            orc_recvMesg(&gGameMesgQueue, (OSMesg *)&orc_defer[orc_deferN++], OS_MESG_BLOCK);
        }
    }
    orc_lastMsg = *m;
    if (*m == 1) {
        orc_inFrame = 1;
    }
    if (orc_open(1, 2)) {
        orc_word(*m);
        orc_word(gFrameTicks);
        orc_close();
    }
    return (s32)m;
}

/* cont_readPads, after osContGetReadData (hooks.tsv): PADS, the four pads as the SI returned them. A pad with an
 * error holds old stack bytes (osContGetReadData writes only the error), and cont_readPads clears it next: its
 * word is 0 here. */
s32 dyn_orPads(OSContPad *pads) {
    s32 i;
    u32 err;
    u32 *p;

    p = orc_in(2);
    for (i = 0; p != 0 && i < 4; i++) {
        pads[i].button = p[i] >> 16;
        pads[i].stick_x = p[i] >> 8;
        pads[i].stick_y = p[i];
        pads[i].errno = p[4] >> (i * 8);
    }
    if (orc_open(2, 5)) {
        err = 0;
        for (i = 0; i < 4; i++) {
            if (pads[i].errno != 0) {
                orc_word(0);
            } else {
                orc_word((pads[i].button << 16) | ((pads[i].stick_x & 0xFF) << 8) | (pads[i].stick_y & 0xFF));
            }
            err |= (pads[i].errno & 0xFF) << (i * 8);
        }
        orc_word(err);
        orc_close();
    }
    return 0;
}

/* game_updateFrameTiming, at its entry (hooks.tsv): TICKS, the gFrameTicks that the frame's logic uses (after a
 * demo playback replaced the scheduler's value). Not an input: replay writes it again from the game's value. */
s32 dyn_orTicks(void) {
    orc_ran = 1;
    if (orc_open(3, 1)) {
        orc_word(gFrameTicks);
        orc_close();
    }
    return 0;
}

/* osGetCount() at a call site of game code, through the
 * wrapper of the site (orc_count of hooks.c), which reads the count: COUNT, the site and the value that the game
 * receives. site: the file index << 16 | the line (oracle.py pack maps it to the recording's site table). */
s32 dyn_orCountAt(s32 site, u32 v) {
    u32 *p;

    p = orc_key(4, site);
    if (p != 0) {
        v = p[1];
    }
    if (orc_open(4, 2)) {
        orc_word(site);
        orc_word(v);
        orc_close();
    }
    return v;
}

/* osGetTime() at a call site of game code, through the wrapper of the site (orc_time of hooks.c): TIME, the site
 * and the 64-bit value. Returns the high word; the low word goes to 0x80400270, where orc_time reads it. */
s32 dyn_orTimeAt(s32 site, u32 hi, u32 lo) {
    u32 *p;

    p = orc_key(5, site);
    if (p != 0) {
        hi = p[1];
        lo = p[2];
    }
    ORC(0x70) = lo;
    if (orc_open(5, 3)) {
        orc_word(site);
        orc_word(hi);
        orc_word(lo);
        orc_close();
    }
    return hi;
}

/* The number of actor slots in use (movement_obj[i].type != 0), a derived entry of state.us.tsv. */
s32 dyn_orLiveActors(void) {
    s32 i;
    s32 n;

    n = 0;
    for (i = 0; i < 26; i++) {
        if (movement_obj[i].type != 0) {
            n++;
        }
    }
    return n;
}

/* The state values of one STATE record, from the table at ORC_TAB that the front end writes (oracle.py check makes
 * it from state.us.tsv, with the addresses and offsets that the compiler and the linker gave): per entry the address
 * + flags << 24 (bits 0-2 the size in bytes, bit 4 a pointer: the address is the pointer's, and the second word
 * is the offset after it; bit 5 a function: the second word is its address), then the second word. An entry
 * behind a pointer that does not point into RAM is 0 and invalid. */
static void orc_state(u32 *invalid) {
    s32 i;
    u32 a;
    u32 f;
    u32 v;

    for (i = 0; i < ORC_STATE_N; i++) {
        a = DYN_WORD(ORC_TAB + i * 8);
        f = (a >> 24) & 0x7F;
        a = (a & 0xFFFFFF) | 0x80000000;
        if (f & 0x20) {
            v = ((s32 (*)(void))DYN_WORD(ORC_TAB + i * 8 + 4))();
        } else {
            if (f & 0x10) {
                a = DYN_WORD(a);
                if (!DYN_IS_RAM(a)) {
                    invalid[i >> 5] |= 1 << (i & 31);
                    orc_word(0);
                    continue;
                }
                a += DYN_WORD(ORC_TAB + i * 8 + 4);
            }
            v = (f & 4) ? *(u32 *)a : (f & 2) ? *(u16 *)a : *(u8 *)a;
        }
        orc_word(v);
    }
}

/* game_mainLoop, after each pass of its loop (hooks.tsv): the sync point. After a pass that handled a type 1
 * message (a logic frame), STATE: the logic frame index, the rendered frame, flags (bit 0: game_updateFrameTiming
 * ran in the pass), the state values, then the invalid-entry masks. */
s32 dyn_orSync(void) {
    u32 invalid[ORC_STATE_MASKS];
    s32 i;

    orc_inFrame = 0;
    if (orc_lastMsg != 1) {
        return 0;
    }
    orc_lastMsg = 0;
    ORC(0x14) = ORC_STATE_N;
    ORC(0x18) = ORC_STATE_CRC;
    if (orc_open(6, 3 + ORC_STATE_N + ORC_STATE_MASKS)) {
        orc_word(ORC(0x10));
        orc_word(DYN_FRAME_NOW);
        orc_word(orc_ran);
        for (i = 0; i < ORC_STATE_MASKS; i++) {
            invalid[i] = 0;
        }
        orc_state(invalid);
        for (i = 0; i < ORC_STATE_MASKS; i++) {
            orc_word(invalid[i]);
        }
        orc_close();
    }
    ORC(0x10) = ORC(0x10) + 1;
    orc_ran = 0;
    return 0;
}
