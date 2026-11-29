/*
 * The graphics-microcode harness: an RDRAM, the RSP interpreter (../rsp/rsp.c) and a buffer that
 * collects the RDP commands a graphics task produces. No game C is compiled in: the caller
 * (viewer/src/gfxrsp/) puts the microcode from the ROM, the display list and its data into RDRAM, and
 * builds the OSTask the way cutscene_sendGfxTask does.
 * src: src/game/Cutscene/Sequence/sequence.c:cutscene_sendGfxTask
 * See docs/formats/gfx-ucode.md.
 */
#include <stdint.h>

#include "../rsp/rsp.h"

#define EXPORT(name) __attribute__((export_name(name)))

/* The console has 4 MB, 8 MB with the Expansion Pak. The harness never needs more than its own data. */
#define RDRAM_SIZE (8u * 1024 * 1024)
/* A textured, shaded, z-buffered triangle is 176 bytes; 16 MB hold about 95,000 of them. */
#define RDP_OUT_SIZE (16u * 1024 * 1024)

static uint8_t sRdram[RDRAM_SIZE] __attribute__((aligned(16)));
static uint8_t sRdpOut[RDP_OUT_SIZE] __attribute__((aligned(16)));
static uint32_t sRdpLen;
static uint32_t sRdpDropped;

static void rdpSink(const uint8_t *bytes, uint32_t length) {
    uint32_t i;
    if (length > RDP_OUT_SIZE - sRdpLen) {
        sRdpDropped += length;
        return;
    }
    for (i = 0; i < length; i++) sRdpOut[sRdpLen + i] = bytes[i];
    sRdpLen += length;
}

EXPORT("gx_rdram") uint8_t *gx_rdram(void) {
    return sRdram;
}

EXPORT("gx_rdramSize") uint32_t gx_rdramSize(void) {
    return RDRAM_SIZE;
}

EXPORT("gx_rdpOut") uint8_t *gx_rdpOut(void) {
    return sRdpOut;
}

EXPORT("gx_rdpLen") uint32_t gx_rdpLen(void) {
    return sRdpLen;
}

/* Bytes that did not fit into the output buffer. Not 0: the capture is incomplete. */
EXPORT("gx_rdpDropped") uint32_t gx_rdpDropped(void) {
    return sRdpDropped;
}

/* DMEM is at gx_spMem(), IMEM 0x1000 bytes after it. */
EXPORT("gx_spMem") uint8_t *gx_spMem(void) {
    return rsp.mem;
}

EXPORT("gx_gpr") uint32_t *gx_gpr(void) {
    return rsp.r;
}

EXPORT("gx_pc") uint32_t gx_pc(void) {
    return rsp.pc;
}

EXPORT("gx_status") uint32_t gx_status(void) {
    return rsp_status();
}

/*
 * Starts the task whose OSTask image (64 bytes, big-endian words, physical addresses) is at RDRAM
 * `task`. This is what osSpTaskLoad and osSpTaskStartGo do: the OSTask goes to the end of DMEM, the
 * boot microcode to IMEM, SP_PC is 0 and the halt bit is cleared.
 * src: src/libultra/io/sptask.c:osSpTaskLoad, src/libultra/io/sptaskstartgo.c
 * The RSP does not run yet: call gx_run or gx_runUntil.
 */
EXPORT("gx_startTask") void gx_startTask(uint32_t task) {
    const uint8_t *t = sRdram + (task & (RDRAM_SIZE - 1));
    uint32_t boot = (uint32_t)t[0x08] << 24 | (uint32_t)t[0x09] << 16 | (uint32_t)t[0x0a] << 8 | t[0x0b];
    uint32_t bootSize = (uint32_t)t[0x0c] << 24 | (uint32_t)t[0x0d] << 16 | (uint32_t)t[0x0e] << 8 | t[0x0f];
    sRdpLen = 0;
    sRdpDropped = 0;
    rsp_reset();
    rsp_bindRdram(sRdram, RDRAM_SIZE);
    rsp_setRdpSink(rdpSink);
    /* SP_CLR_YIELD | SP_CLR_YIELDED | SP_CLR_TASKDONE | SP_SET_INTR_BREAK */
    rsp_ioWrite(4, 0x0200 | 0x0800 | 0x2000 | 0x0100);
    rsp_setPc(0);
    rsp_ioWrite(0, 0x0fc0); /* DMEM 0xFC0: the OSTask */
    rsp_ioWrite(1, task);
    rsp_ioWrite(2, 0x40 - 1);
    rsp_ioWrite(0, 0x1000); /* IMEM 0: rspboot */
    rsp_ioWrite(1, boot);
    rsp_ioWrite(2, bootSize - 1);
}

/* Runs until the RSP halts or `maxInstructions` ran. Returns how many ran. */
EXPORT("gx_run") uint32_t gx_run(uint32_t maxInstructions) {
    return rsp_run(maxInstructions);
}

/* Runs until the RSP halts, `maxInstructions` ran, or the next instruction is the one at IMEM `pc`. */
EXPORT("gx_runUntil") uint32_t gx_runUntil(uint32_t pc, uint32_t maxInstructions) {
    return rsp_runUntil(pc, maxInstructions);
}
