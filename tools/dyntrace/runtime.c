
/* ---- tools/dyntrace runtime (added to a copy of the tree for a test build; never committed into src/) ----
 * The trace buffer is in the upper 4 MB of RDRAM (0x80400000-0x807FFFFF). The game uses only the lower
 * 4 MB (heap_clearExpansionPak always clears gExpansionPak, and boot clears memory up to 0x80400000),
 * and mupen64plus emulates 8 MB, so nothing else writes there. tools/dyntrace/report.py reads the layout.
 *   0x80400000  'DYNT', layout version, slot count, ring size
 *   0x80400010  the warp mailbox ('DYNW', s16 level, s16 spawn point), written by the emulator front end
 *   0x80400018  set to 1 by dyn_menuPagesHook once the warp ran
 *   0x80400020  ring write index, entries dropped (ring full), entries dropped (tag cap)
 *   0x80400030  the stub switch: u16 'ST' (0x5354), then a u16 mask with one bit per --stub function,
 *               written by the emulator front end in the +stub scenarios
 *   0x8040003C  the frame number, written by the emulator front end (m64run.py) every frame
 *   0x80400400  per-tag entry counts (256 words)
 *   0x80401000  one 128-byte slot per instrumented function (dyn_record)
 *   0x80430000  the event ring, 32-byte entries (dyn_log)
 */
#define DYN_WORD(a) (*(volatile u32 *)(a))
#define DYN_SLOTS 0x80401000
#define DYN_RING 0x80430000
#define DYN_RING_N ((0x807FF000 - DYN_RING) / 32)
#define DYN_TAG_CAP 3000
#define DYN_IS_RAM(p) ((u32)(p) >= 0x80000400 && (u32)(p) < 0x80400000)

extern s32 gTotalTicks;
extern s32 level;
extern void *gCurrentActor;

static void dyn_addDistinct(volatile u32 *n, volatile u32 *vals, u32 max, u32 v) {
    u32 i;

    for (i = 0; i < *n && i < max; i++) {
        if (vals[i] == v) {
            return;
        }
    }
    if (*n < max) {
        vals[*n] = v;
    }
    *n = *n + 1;
}

/* Called by dyn_hit (tools/dyntrace/runtime.s) at the entry of an instrumented function.
 * flags bit 0: arg is an Actor *, so its character_type (byte 4) is recorded instead of gCurrentActor's. */
void dyn_record(s32 id, s32 arg, s32 flags, u32 caller) {
    volatile u32 *s;
    u32 lv;
    u32 ctx;
    void *actor;

    DYN_WORD(0x80400000) = 0x44594E54;
    DYN_WORD(0x80400004) = 1;
    DYN_WORD(0x8040000C) = DYN_RING_N;
    if (id < 0 || id >= 1024) {
        return;
    }
    if ((u32)(id + 1) > DYN_WORD(0x80400008)) {
        DYN_WORD(0x80400008) = id + 1;
    }
    s = (volatile u32 *)(DYN_SLOTS + id * 128);
    if (s[0] == 0) {
        s[1] = gTotalTicks;
    }
    s[0] = s[0] + 1;
    s[2] = gTotalTicks;
    lv = level;
    if (lv < 96) {
        s[3 + (lv >> 5)] |= 1 << (lv & 31);
    }
    dyn_addDistinct(&s[6], &s[7], 8, caller);
    dyn_addDistinct(&s[15], &s[16], 8, (u32)arg);
    actor = (flags & 1) ? (void *)arg : gCurrentActor;
    ctx = 0xFFFF;
    if (actor != NULL && DYN_IS_RAM(actor)) {
        ctx = ((u8 *)actor)[4];
        if (!(flags & 1)) {
            ctx |= 0x100; /* from gCurrentActor */
        }
    }
    dyn_addDistinct(&s[24], &s[25], 7, ctx);
}

/* An event for a targeted observation: tick, frame and level, tag, caller-supplied values. */
s32 dyn_log(s32 tag, s32 a, s32 b, s32 c, s32 d) {
    volatile u32 *e;
    u32 i;

    tag &= 0xFF;
    if (DYN_WORD(0x80400400 + tag * 4) >= DYN_TAG_CAP) {
        DYN_WORD(0x80400028) = DYN_WORD(0x80400028) + 1;
        return 0;
    }
    i = DYN_WORD(0x80400020);
    if (i >= DYN_RING_N) {
        DYN_WORD(0x80400024) = DYN_WORD(0x80400024) + 1;
        return 0;
    }
    DYN_WORD(0x80400020) = i + 1;
    DYN_WORD(0x80400400 + tag * 4) = DYN_WORD(0x80400400 + tag * 4) + 1;
    e = (volatile u32 *)(DYN_RING + i * 32);
    e[0] = gTotalTicks;
    e[1] = (DYN_WORD(0x8040003C) << 8) | (level & 0xFF);
    e[2] = tag;
    e[3] = a;
    e[4] = b;
    e[5] = c;
    e[6] = d;
    e[7] = (u32)gCurrentActor;
    return 0;
}

/* The byte at p, or 0xFFFF when p is not a RAM address (for probes that follow pointers). */
s32 dyn_peek8(void *p, s32 off) {
    if (!DYN_IS_RAM(p)) {
        return 0xFFFF;
    }
    return ((u8 *)p)[off];
}

/* The word at p + off, or 0xDEAD0000 when p is not a RAM address. */
s32 dyn_peek32(void *p, s32 off) {
    if (!DYN_IS_RAM(p) || (off & 3)) {
        return 0xDEAD0000;
    }
    return *(s32 *)((u8 *)p + off);
}

/* The warp (instrument.py points gFrontEndStateHandlers[3] here). The mailbox: 'DYNW' at 0x80400010,
 * the level (s16) at 0x80400014, the spawn point (s16) at 0x80400016; 0x80400018 is set once it ran. */
extern s8 gCheckpointLevel;
extern u8 gCheckpointSpawn;
extern s8 gCurrentSaveSlot;
extern u8 gFrontEndState;
extern u8 gFrontEndFadeStep;
extern void (*gPendingTransition)(void);
void save_startSavedGame(void);
void save_updateMenuPages(void);

void dyn_menuPagesHook(void) {
    if (DYN_WORD(0x80400010) == 0x44594E57 && DYN_WORD(0x80400018) == 0 && level == 29 /* LEVEL_FRONTEND */) {
        DYN_WORD(0x80400018) = 1;
        gCheckpointLevel = *(volatile s16 *)0x80400014;
        gCheckpointSpawn = *(volatile s16 *)0x80400016;
        gCurrentSaveSlot = -1;
        gFrontEndState = 7;
        gPendingTransition = save_startSavedGame;
        gFrontEndFadeStep = 3;
        return;
    }
    save_updateMenuPages();
}
