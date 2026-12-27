/* ---- port/oracle: the wrappers of the hooks (hooks.tsv, README.md "The hooks"). oracle.py gen adds this file to
 * the trace code after oracle.c. The test ROM is the US build with a few words changed at the same size: a `jal` of
 * a call site points at a wrapper here, or the first two words of a function become `j wrapper; nop`. Each wrapper
 * makes the original call (an entry wrapper calls orc_tr_name, the two moved words and a jump back) and gives
 * the result to the trace code. The trace code runs at 0x10410000, the alias of 0x80410000 that the boot code maps
 * (init/Boot/Paging/pagesetup.s), so a jal reaches it from the init, game and debugger code, and it can jal back.
 * A wrapper of init code can run before dyn_orInit: it then counts the call at 0x80400240 (ORC_EARLY). ---- */

/* the trace code is ready: dyn_orInit wrote the entry words (ORC_ENTRIES) */
#define ORC_READY (ORC(0x44) != 0)
#define ORC_EARLY() (ORC(0x40) = ORC(0x40) + 1)

extern s8 D_8002AC60;
extern s16 D_8002AC64;
extern OSMesgQueue *gSchedRetraceQueue;
void game_clearBss(void);
s32 game_processMessage(void);
s32 text_ringPop(void *ring, u8 *dst, s32 dstSize);

/* boot_runGame: game_clearBss, then the first call of the trace code (dyn_orInit). */
void orc_clearBss(void) {
    game_clearBss();
    dyn_orInit();
}

/* game_processMessage: MSG, after it receives the message. The two stores after the receive come first, as in the
 * source (the old hook stood before the switch). Replay picks the message. */
s32 orc_gameRecv(OSMesgQueue *q, OSMesg *m, s32 flag) {
    s32 r;

    r = osRecvMesg(q, m, flag);
    D_8002AC60 = 0;
    D_8002AC64 = 800;
    *m = (OSMesg)dyn_orMsg((s16 *)*m);
    return r;
}

/* cont_readPads: PADS, the pads that the SI returned. */
void orc_readPads(OSContPad *pads) {
    osContGetReadData(pads);
    dyn_orPads(pads);
}

/* game_updateFrameTiming, at its entry: TICKS. */
void orc_frameTiming(void) {
    dyn_orTicks();
    ((void (*)(void))orc_tr_game_updateFrameTiming)();
}

/* game_mainLoop, the condition of `while (game_processMessage() != 0)`: the sync point at the start of each pass
 * (both jal sites of the condition). */
s32 orc_processMessage(void) {
    s32 r;

    r = game_processMessage();
    if (r != 0) {
        dyn_orSync();
    }
    return r;
}

/* sched_startGfxTask (scheduler thread): TICKW around its store of gFrameTicks. Phase 0 after osSpTaskStartGo and
 * phase 1 before osSendMesg: the store is between them in the same block, and nothing else there touches
 * gFrameTicks. */
void orc_schedStart(OSTask *t) {
    osSpTaskStartGo(t);
    if (ORC_READY) {
        dyn_orSched(0);
    }
}

s32 orc_schedSend(OSMesgQueue *q, OSMesg m, s32 flag) {
    if (ORC_READY) {
        dyn_orSched(1);
    }
    return osSendMesg(q, m, flag);
}

/* Values that the audio thread writes (README.md, "Values that other threads write"). 1: the MP3 play state. */
s32 orc_mp3PlayState(void) {
    return dyn_orValue(1, ((s32 (*)(void))orc_tr_mp3_getPlayState)());
}

/* 2-5: the voice state, at the functions of dynamicsound.c that read it. */
s32 orc_isPlaying(u16 handle) {
    s32 r;

    r = ((s32 (*)(u16))orc_tr_sound_isPlaying)(handle);
    if (ORC_READY) {
        return dyn_orValue(2, r);
    }
    ORC_EARLY();
    return r;
}

s32 orc_isLooping(u16 handle) {
    s32 r;

    r = ((s32 (*)(u16))orc_tr_sound_isLooping)(handle);
    if (ORC_READY) {
        return dyn_orValue(3, r);
    }
    ORC_EARLY();
    return r;
}

s32 orc_isSoundPlaying(u16 sound) {
    s32 r;

    r = ((s32 (*)(u16))orc_tr_sound_isSoundPlaying)(sound);
    if (ORC_READY) {
        return dyn_orValue(4, r);
    }
    ORC_EARLY();
    return r;
}

u16 orc_startVoice(u16 handle, s32 sound, u16 volume, u8 pan, s16 cents, u8 mix, u8 bus) {
    u16 r;

    r = ((u16 (*)(u16, s32, u16, u8, s16, u8, u8))orc_tr_sound_startVoice)(handle, sound, volume, pan, cents, mix,
                                                                             bus);
    if (ORC_READY) {
        return (u16)dyn_orValue(5, r);
    }
    ORC_EARLY();
    return r;
}

/* 8: the lip-sync tags of the MP3 stream (mp3_popMessage is `return text_ringPop(...)`). */
s32 orc_ringPop(void *ring, u8 *dst, s32 dstSize) {
    s32 n;

    n = text_ringPop(ring, dst, dstSize);
    if (ORC(0x48) != 0) {
        return dyn_orData(8, dst, n < dstSize ? n : dstSize, n);
    }
    ORC_EARLY();
    return n;
}

/* 9: the music markers (music_readMarkers: both jal sites of its loop condition). */
s32 orc_recvMarker(OSMesgQueue *q, OSMesg *m, s32 flag) {
    if (ORC(0x50) != 0) {
        return dyn_orRecv(9, q, m, flag);
    }
    ORC_EARLY();
    return osRecvMesg(q, m, flag);
}

/* 10-12: the state of the sequence players: the player's state, a channel's fade volume, the tempo. */
s32 orc_seqState(u8 player) {
    s32 r;

    r = ((s32 (*)(u8))orc_tr_audio_getSeqState)(player);
    if (ORC_READY) {
        return dyn_orValue(10, r);
    }
    ORC_EARLY();
    return r;
}

u8 orc_channelFade(u8 player, u8 chan) {
    s32 r;

    r = ((u8 (*)(u8, u8))orc_tr_audio_getChannelFade)(player, chan);
    if (ORC_READY) {
        return (u8)dyn_orValue(11, r);
    }
    ORC_EARLY();
    return r;
}

s32 orc_seqTempo(u8 player) {
    s32 r;

    r = ((s32 (*)(u8))orc_tr_func_10008B2C)(player);
    if (ORC_READY) {
        return dyn_orValue(12, r);
    }
    ORC_EARLY();
    return r;
}

/* The EEPROM (README.md, "The EEPROM"). 6: the probe result. 7: the poll of the write timer. 0x10 | block << 8:
 * each block that the game reads (DATA, 8 bytes). */
s32 orc_eepromProbe(OSMesgQueue *mq) {
    return dyn_orValue(6, osEepromProbe(mq));
}

s32 orc_eepromTimer(OSMesgQueue *q, OSMesg *m, s32 flag) {
    return dyn_orValue(7, osRecvMesg(q, m, flag));
}

s32 orc_eepromRead(OSMesgQueue *mq, u8 address, u8 *buffer) {
    return dyn_orData(0x10 | address << 8, buffer, 8, osEepromRead(mq, address, buffer));
}

/* Failed allocations (README.md, "The recording file", header words 36 and 37), on any thread, also before
 * dyn_orInit. heap_alloc returns NULL only in its two failure paths; audio_allocSoundState returns NULL when its
 * free list is empty. */
void *orc_heapAlloc(s32 size, s32 tag, s32 align, s32 fromEnd, s32 mode) {
    void *p;

    p = ((void *(*)(s32, s32, s32, s32, s32))orc_tr_heap_alloc)(size, tag, align, fromEnd, mode);
    if (p == NULL) {
        ORC(0x74) = ORC(0x74) + 1;
    }
    return p;
}

void *orc_soundState(void *bank, s16 arg1) {
    void *p;

    p = ((void *(*)(void *, s16))orc_tr_audio_allocSoundState)(bank, arg1);
    if (p == NULL) {
        ORC(0x78) = ORC(0x78) + 1;
    }
    return p;
}

/* osGetCount and osGetTime at a call site of game code: oracle.py gen writes one function per site (orc_cNNN and
 * orc_tNNN), which calls these with the site's code (the file index << 16 | its line). */
u32 orc_count(s32 site) {
    return dyn_orCountAt(site, osGetCount());
}

OSTime orc_time(s32 site) {
    OSTime t;
    u32 hi;

    t = osGetTime();
    hi = dyn_orTimeAt(site, (u32)(t >> 32), (u32)t);
    return (OSTime)hi << 32 | ORC(0x70);
}
