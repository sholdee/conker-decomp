#include <ultra64.h>
#include <PR/sched.h>
#include "structs.h"
#include "version.h"

/* This file's .bss, in address order (0x800BEAD0..0x800C3510). It is defined before the headers
   declare it: an earlier extern changes the order (see init/Sched/SchedInit/schedinit.c). */
u64 *gAltUcodeData;
OSScTask *gCurGfxTask;
OSScTask gGfxTasks[2];
s32 gUcodeNearClip;
u64 *gUcodeData; // RSP ucode data, right after its text in gUcodeText
u8 gStartWithMainUcode;
s32 gDisplayListLimit;
s32 D_800BEBA8[2]; /* not referenced */
u64 gAltUcodeText[0x496];
u64 gUcodeText[0x496]; // RSP ucode text buffer

#include "conker/boot.h"
#include "conker/collision.h"
#include "conker/cutscene.h"
#include "conker/game.h"
#include "conker/heap.h"
#include "conker/level.h"
#include "conker/rom.h"
#include "conker/sched.h"
#include "conker/view.h"

/* Append a parameterless GBI command (gDPNoParam) at the display-list write head gDisplayListHead. */
#define GFX_APPEND_NOPARAM(cmd)                 \
{                                               \
    Gfx *gfx = gDisplayListHead++;                    \
    gfx->words.w0 = _SHIFTL(cmd, 24, 8);        \
    gfx->words.w1 = 0;                          \
}

/* Finish this frame's display list and send it to the scheduler as an RSP graphics task. */
void cutscene_sendGfxTask(s32 unused, s32 swapBuffers) {
    s32 capacity;
    Gfx **dlBase;
    s32 used;

    dlBase = gDisplayListBuffers;
    capacity = dlBase[1] - dlBase[0];
    gCurGfxTask = &gGfxTasks[gDrawBufferIndex];
    gCurGfxTask->next = 0;
    used = gDisplayListHead - dlBase[gDrawBufferIndex];
    if ((used < 0) || (used > capacity)) {
#if VERSION == VERSION_DEBUG
        gDebugStatusCode = 0xC000048;
        debug_fatalTrap();
#endif
        view_initFrameDisplayLists();
        gDisplayListHead = gDisplayListPrologueEnds[gDrawBufferIndex];
        GFX_APPEND_NOPARAM(G_RDPFULLSYNC);
        GFX_APPEND_NOPARAM(G_ENDDL);
        used = gDisplayListHead - dlBase[gDrawBufferIndex];
    }

    if ((used < 0) || (used > (capacity - 400))) {
        gDisplayListHead = dlBase[gDrawBufferIndex] + (capacity - 400);
        GFX_APPEND_NOPARAM(G_RDPFULLSYNC);
        GFX_APPEND_NOPARAM(G_ENDDL);
    }

    gCurGfxTask->list.t.data_ptr = (u64 *)dlBase[gDrawBufferIndex];
    gCurGfxTask->list.t.data_size = (gDisplayListHead - dlBase[gDrawBufferIndex]) * sizeof(Gfx);
    cutscene_loadMicrocodes();

    gCurGfxTask->list.t.type = M_GFXTASK;
    gCurGfxTask->list.t.flags = OS_TASK_LOADABLE;
    gCurGfxTask->list.t.ucode_boot = (u64 *)rspbootTextStart;
    gCurGfxTask->list.t.ucode_boot_size = (s32)rspbootTextEnd - (s32)rspbootTextStart;
    if (gStartWithMainUcode != 0) {
        gCurGfxTask->list.t.ucode = gUcodeText;
        gCurGfxTask->list.t.ucode_data = gUcodeData;
    } else {
        gCurGfxTask->list.t.ucode = gAltUcodeText;
        gCurGfxTask->list.t.ucode_data = gAltUcodeData;
    }
    gCurGfxTask->list.t.ucode_data_size = 0x800;
    gCurGfxTask->list.t.dram_stack = gRspDramStack;
    gCurGfxTask->list.t.dram_stack_size = SP_DRAM_STACK_SIZE8;
    gCurGfxTask->list.t.output_buff = (u64 *)gRdpOutputBuffer;
    gCurGfxTask->list.t.output_buff_size = (u64 *)gRdpOutputBufferEnd;
    gCurGfxTask->list.t.yield_data_ptr = gGfxYieldBuffer;
    gCurGfxTask->list.t.yield_data_size = 0xC00;
    gCurGfxTask->flags = 0x23;
    if (swapBuffers != 0) {
        gCurGfxTask->flags |= 0x40;
    }
    if (gViewLayoutChanged != 0) {
        gCurGfxTask->flags |= (gScreenLayout + 1) << 16;
        gViewLayoutChanged = 0;
    }
    gCurGfxTask->msgQ = &gGameMesgQueue;
    gCurGfxTask->msg = &gTaskDoneMsgs[gDrawBufferIndex];
    gCurGfxTask->framebuffer = gFramebuffers[gDrawBufferIndex];
    osWritebackDCacheAll();
    osSendMesg(&gSchedTaskQueue, gCurGfxTask, 1);
    if (swapBuffers != 0) {
        gDrawBufferIndex ^= 1;
    }
    gPendingGfxTasks++;
}

/* DMA the two RSP microcodes (gUcodeText and gAltUcodeText, each text then data) for the current
   graphics mode, unless they are already loaded. */
void cutscene_loadMicrocodes(void) {
    s32 ucode;
    s32 altOffset;
    UcodeRomEntry *alt;

    ucode = gLevelHeader->ucode;
    if (ucode >= 2) {
        ucode -= 2;
        altOffset = 0;
    } else {
        altOffset = 4;
    }
    if (gUcodeNearClip == 1) {
        ucode += 2;
    }
    if ((ucode != gLoadedUcode) || (altOffset != gLoadedAltUcodeOffset)) {
        rom_read(gUcodeRomTable[ucode].textStart + (s32)ucode_ROM_START, gUcodeText, gUcodeRomTable[ucode].textEnd - gUcodeRomTable[ucode].textStart, 1);
        gUcodeData = (u64 *)((gUcodeRomTable[ucode].textEnd - gUcodeRomTable[ucode].textStart) + (u8 *)gUcodeText);
        rom_read(gUcodeRomTable[ucode].dataStart + (s32)ucode_ROM_START, gUcodeData, gUcodeRomTable[ucode].dataEnd - gUcodeRomTable[ucode].dataStart, 1);
        gLoadedUcode = ucode;
        gLoadedAltUcodeOffset = altOffset;
        alt = gUcodeRomTable + (ucode + altOffset);
        rom_read(alt->textStart + (s32)ucode_ROM_START, gAltUcodeText, alt->textEnd - alt->textStart, 1);
        gAltUcodeData = (u64 *)((alt->textEnd - alt->textStart) + (u8 *)gAltUcodeText);
        rom_read(alt->dataStart + (s32)ucode_ROM_START, gAltUcodeData, alt->dataEnd - alt->dataStart, 1);
    }
}
