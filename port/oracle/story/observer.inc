/* US original, read-only taps in the old x86-64 recompiler. Build through
 * av-observer/Containerfile with CLOCK_OBSERVER=story/observer.inc.
 * The normal recorder gives every process a fresh /out. */
#include <stdio.h>
#include <stdlib.h>
#include "device/device.h"

static unsigned story_fields;
static FILE *story_events;

void conker_clock_vi(void)
{
    ++story_fields;
}

void conker_clock_gfx_done(void) {}

static unsigned story_byte(const uint32_t *ram, unsigned addr)
{
    return (ram[addr / 4] >> (24 - 8 * (addr % 4))) & 255;
}

static void story_site(uint32_t pc)
{
    const uint32_t *ram = g_dev.rdram.dram;
    const int64_t *reg = r4300_regs(&g_dev.r4300);
    unsigned level = ram[0xbe9f0 / 4], slot, seq, map, reason;
    const char *event;
    if (!story_events) {
        story_events = fopen("/out/story.tsv", "wx");
        if (!story_events) { perror("/out/story.tsv"); exit(97); }
        fputs("event\tnext_field\tstate\tcallback\tlevel\tfile_map\tsequence\tslot\treason\n", story_events);
    }
    if (pc == 0x1501d224) {
        /* Successful rom_loadPathTable in cutscene_loadFile + 0x50.
         * The three incoming arguments are in the US o32 caller's stack. */
        unsigned sp = (unsigned)reg[29] & 0x1fffffff;
        if (sp > g_dev.rdram.dram_size - 68 || (sp & 3)) exit(97);
        map = ram[(sp + 56) / 4];
        seq = ram[(sp + 60) / 4];
        slot = ram[(sp + 64) / 4];
        reason = 0;
        event = "load";
    } else {
        /* cutscene_finish + 0x5c, after choosing MSG_0F or MSG_10 and
         * before effect_broadcastEvent. A call against an idle slot emits neither. */
        slot = (unsigned)reg[16];
        if (slot > 1) exit(97);
        seq = story_byte(ram, 0xc35e8 + slot);
        map = 0; /* The file map belongs to the preceding successful load. */
        reason = (unsigned)reg[5];
        event = "finish";
    }
    if (slot > 1 || !story_fields) exit(97);
    fprintf(story_events, "%s\t%u\t%u\t%u\t%u\t%u\t%u\t%u\t%u\n", event,
            story_fields, ram[0x400210 / 4], ram[0x40003c / 4], level, map, seq, slot, reason);
}

int q54_gen_observer(struct r4300_core *cpu)
{
    uint32_t pc = cpu->recomp.dst->addr;
    int offset;
    if (pc != 0x1501d224 && pc != 0x1501e878) return -1;
    free_registers_move_start(cpu);
    offset = cpu->recomp.code_length;
    mov_reg32_imm32(EDI, pc);
    mov_reg64_imm64(RAX, (uintptr_t)story_site);
    call_reg64(RAX);
    return offset;
}

__attribute__((destructor)) static void story_close(void)
{
    if (story_events) {
        fprintf(story_events, "end\t%u\n", story_fields);
        if (fclose(story_events) != 0) _Exit(97);
    }
}
