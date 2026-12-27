/* CPU and VI timing inputs for the US recording. Included by the old x86-64
 * recompiler through the existing Phase 3 observer insertion. */
static FILE *clock_file;
static int clock_configured;
static unsigned dispatches, reads, swaps;
uint32_t conker_clock_reads(void) { return reads; }
uint32_t conker_clock_dispatches(void) { return dispatches; }

static FILE *clock_open(void)
{
    if (!clock_configured) {
        const char *path = getenv("CONKER_AV_CLOCK");
        clock_configured = 1;
        if (path != NULL) {
            clock_file = fopen(path, "w");
            if (clock_file == NULL) { perror(path); exit(97); }
            fprintf(clock_file, "# kind logic cursor ready reserved reads swaps arg0 arg1 pc dispatches thread\n");
            fprintf(clock_file, "# calls sequencer\n");
            fprintf(clock_file, "# calls sound_stop\n");
            fprintf(clock_file, "# calls release_banks\n");
            fprintf(clock_file, "# calls sound_queue\n");
            fprintf(clock_file, "# calls is_playing\n");
        }
    }
    return clock_file;
}

static void clock_row(const char *kind, unsigned pc, unsigned a, unsigned b)
{
    const uint32_t *ram = g_dev.rdram.dram;
    uint32_t thread = ram[0x2be00/4] & 0x1fffffff; /* __osRunningThread */
    if (thread && ((thread & 3) || thread > g_dev.rdram.dram_size - 0x18))
        exit(97);
    fprintf(clock_file, "%s %u %u %u 0 %u %u %08x %08x %08x %u %u\n", kind,
            ram[0x400210/4], ram[0x400204/4], !!ram[0x400244/4], reads, swaps,
            a, b, pc, dispatches, thread ? ram[(thread+0x14)/4] : 0);
}

/* A visible retrace can interrupt boot_clearFramebuffers partway through
 * its stores. At either loop back edge t2 is the completed halfword count. */
void conker_clock_vi(void)
{
    struct r4300_core *cpu = &g_dev.r4300;
    if (clock_open()) {
        uint32_t pc = *r4300_pc(cpu);
        if (pc >= 0x10003acc && pc < 0x10003bd0)
            fprintf(clock_file, "# clear %08x %u\n", pc, (unsigned)r4300_regs(cpu)[10]);
        clock_row("VI", pc, 0, 0);
    }
}

void conker_clock_gfx_done(void)
{
    if (clock_open())
        clock_row("endgfx", *r4300_pc(&g_dev.r4300), 0, 0);
}

/* The music calls of seqplayer.c (game/Audio, init/Audio/SeqPlayer) that change the state of a sequence
 * player. Their order with respect to the audio dispatches matters, as for audio_playSound. The row number
 * is the call's number in port/src/audiocalls.c. Each site is the second instruction of its function, where
 * a0 and ra still hold the caller's values. The observer misses the first run of a site at the first
 * instruction of a compiled block, so no site is at a function's entry. Calls from seqplayer.c itself are
 * skipped: the native link wrap sees only calls from other files. */
static const uint32_t clock_sequencer_sites[] = {
    0x100084dc, /* 1 audio_playSeqIfStopped */
    0x100085bc, /* 2 audio_setChannelNoteMesg */
    0x100085fc, /* 3 audio_muteChannel */
    0x10008630, /* 4 audio_unmuteChannel */
    0x10008664, /* 5 audio_fadeChannelVolume */
    0x10008700, /* 6 func_100086FC */
    0x10008748, /* 7 audio_setChannelPan */
    0x10008794, /* 8 audio_fadeChannelsVolume */
    0x10008828, /* 9 audio_setChannelFade */
    0x10008870, /* 10 audio_setChannelsFade */
    0x100088f4, /* 11 audio_setChannelsEnabled */
    0x1000898c, /* 12 audio_setChannelMask (no prologue) */
    0x10008a98, /* 13 audio_setChannelsFxBus */
    0x10008b64, /* 14 audio_setSeqFxParam */
    0x10008bc4, /* 15 audio_setSeqFxMix */
    0x10008c08, /* 16 audio_findSeqLoopMarkers */
    0x10008c70, /* 17 audio_jumpToSeqMarker */
    0x10008cec, /* 18 audio_playSequence */
    0x10008ee4, /* 19 audio_setSeqVolume */
    0x10008f28, /* 20 audio_stopSeq */
    0x10008f5c, /* 21 audio_pauseSeq */
};
enum { SEQPLAYER_TEXT = 0x10008180, SEQPLAYER_END = 0x10008f90 };

static unsigned clock_sequencer(uint32_t pc)
{
    unsigned i;
    for (i = 0; i < sizeof(clock_sequencer_sites) / sizeof(clock_sequencer_sites[0]); i++)
        if (clock_sequencer_sites[i] == pc)
            return i + 1;
    return 0;
}

static const char *clock_site(uint32_t pc)
{
    if (clock_sequencer(pc))
        return "entered_sequencer";
    switch (pc) {
        /* After the function prologue. Incoming arguments are still live. */
        case 0x150000b4: return "entered_music";
        case 0x10017874: return "entered_output_mode";
        case 0x1001743c: return "entered_play_sound";
        /* sound_stop: the second instruction, before the voice-pointer test at 0x100111f8.
         * a0 is the caller's handle, not yet masked to 16 bits. */
        case 0x100111cc: return "entered_sound_stop";
        /* game_loadLevel: the store `sw t4,-0x1c7c(at)` of gReleaseRawBanksPending, in the middle of
         * a compiled block (the block starts at 0x15007c50, after the jal at 0x15007c48). The game overlay is at
         * 0x15000000, as for entered_music. */
        case 0x15007c60: return "entered_release_banks";
        /* The masked sections of the sound player (n_sndplayer.c). Each site is in the middle of a
         * compiled block, after the osSetIntMask(1) of its function returns (the block starts at the return
         * point), so no dispatch can run between the mask and the site.
         * n_alEvtqPostEvent: `lw t9,0(t8)` of the free-list read; t8 is the queue (the block starts at
         * 0x1001c25c, where the unmasked path for flags without 2 joins, so the row gives the flags).
         * audio_allocSoundState: `sw t6,36(sp)`; t6 is gSndStateFree, the record that the call takes. */
        case 0x1001c260: return "entered_sound_post";
        case 0x10017124: return "entered_sound_alloc";
        /* audio_stopSoundsWithFlags and audio_setSoundGroupVolume mask their whole loop of posts: `lui t6,0x8003`, the
         * second instruction of the block at the return point of their osSetIntMask(1). */
        case 0x1001761c: return "entered_sound_loop";
        case 0x1001779c: return "entered_sound_loop";
        /* The return of sound_isPlaying to the game, after its VALUE 2
         * record commits. The site is in the trace code of the reference build (build/trace.map: orc_isPlaying at
         * 0x1041102c): `jr ra` at 0x1041108c, after `addiu sp,sp,24` at 0x10411088, where the
         * ORC_READY path (the branch after `jal dyn_orValue`) and the early path join. v0 holds the returned value.
         * A dispatch that the retrace starts while the record is open runs when orc_close restores the mask, before
         * this site. Another trace build can move it: audiocalls.py pairs each row with a VALUE 2 record. */
        case 0x1041108c: return "returned_is_playing";
        case 0x10024834: return "entered_swap";
        case 0x100247c4: return "entered_mode";
        case 0x10026254: return "entered_black";
        case 0x10003ad0: return "entered_bootclear";
        case 0x10003bc4: return "returned_bootclear";
        case 0x100095d4: return "ai_len_read";
        case 0x100096bc: return "audio_done";
        default: return NULL;
    }
}

static void clock_cpu(uint32_t pc)
{
    const int64_t *regs = r4300_regs(&g_dev.r4300);
    if (pc == 0x100096bc) ++dispatches;
    if (pc == 0x100095d4) ++reads;
    if (pc == 0x10024834) ++swaps;
    if (clock_sequencer(pc)) {
        uint32_t caller = (uint32_t)regs[31];
        if (caller >= SEQPLAYER_TEXT && caller < SEQPLAYER_END)
            return;
        /* arg0: the player (a u8 argument), arg1: the call's number. */
        clock_row("entered_sequencer", pc, (unsigned)regs[4] & 0xff, clock_sequencer(pc));
        return;
    }
    if (pc == 0x100111cc) {
        clock_row("entered_sound_stop", pc, (unsigned)regs[4] & 0xffff, 0);
        return;
    }
    if (pc == 0x15007c60) {
        /* arg0: t4, the value stored, arg1: at, the base of the address. The packer checks both. */
        clock_row("entered_release_banks", pc, (unsigned)regs[12], (unsigned)regs[1]);
        return;
    }
    if (pc == 0x1001c260) {
        /* Only the sound player's queue (gSndPlayer->evtq: gSndPlayer at 0x8002ba2c, the queue at +0x14). arg0: the
         * event type (the first halfword of the event, saved a1 at sp+68), arg1: the flags (saved a3 at sp+76). */
        const uint32_t *ram = g_dev.rdram.dram;
        const uint32_t sp = (uint32_t)regs[29] & 0x1fffffff;
        if ((uint32_t)regs[24] != ram[0x2ba2c/4] + 0x14)
            return;
        clock_row("entered_sound_post", pc, ram[(ram[(sp+68)/4] & 0x1fffffff)/4] >> 16, ram[(sp+76)/4]);
        return;
    }
    if (pc == 0x1001761c || pc == 0x1001779c) {
        /* arg0: 1 for audio_stopSoundsWithFlags, 2 for audio_setSoundGroupVolume. arg1: the flags (the saved a0 at
         * sp+48, a u8), or the group << 16 | the volume (the saved a0 and a1 at sp+56 and sp+60, a u8 and a u16). */
        const uint32_t *ram = g_dev.rdram.dram;
        const uint32_t sp = (uint32_t)regs[29] & 0x1fffffff;
        if (pc == 0x1001761c)
            clock_row("entered_sound_loop", pc, 1, ram[(sp+48)/4] & 0xff);
        else
            clock_row("entered_sound_loop", pc, 2, (ram[(sp+56)/4] & 0xff) << 16 | (ram[(sp+60)/4] & 0xffff));
        return;
    }
    if (pc == 0x1041108c) {
        /* arg0: v0, the value returned, arg1: the handle (orc_isPlaying saved a0 at sp+24 of its frame, which is
         * sp+0 after the frame is popped). */
        const uint32_t *ram = g_dev.rdram.dram;
        clock_row("returned_is_playing", pc, (unsigned)regs[2], ram[((uint32_t)regs[29] & 0x1fffffff)/4] & 0xffff);
        return;
    }
    if (pc == 0x10017124) {
        /* arg0: t6, the record taken (0: none free), arg1: the sound index (the saved a1 at sp+44, an s16). */
        const uint32_t *ram = g_dev.rdram.dram;
        clock_row("entered_sound_alloc", pc, (unsigned)regs[14], ram[(((uint32_t)regs[29] & 0x1fffffff)+44)/4]);
        return;
    }
    clock_row(clock_site(pc), pc, (unsigned)regs[4], (unsigned)regs[5]);
}

int q54_gen_observer(struct r4300_core *cpu)
{
    const uint32_t pc = cpu->recomp.dst->addr;
    int offset;
    if (clock_site(pc) == NULL || !clock_open())
        return -1;
    free_registers_move_start(cpu);
    offset = cpu->recomp.code_length;
    mov_reg32_imm32(EDI, pc);
    mov_reg64_imm64(RAX, (uintptr_t)clock_cpu);
    call_reg64(RAX);
    return offset;
}

__attribute__((destructor)) static void clock_finish(void)
{
    if (clock_file && fclose(clock_file) != 0) _Exit(97);
}
