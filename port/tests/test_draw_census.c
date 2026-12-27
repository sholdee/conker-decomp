/* Capture the in-process handoff in the GBI pipe format on stdout. */
#include <ultra64.h>
#include "../rt64/inproc.h"
#include "../src/picture/live_rdp.h"
#include "port/host.h"
#include "port/memory.h"
#include "conker/boot.h"
#include "conker/camera.h"
#include "conker/cutscene.h"
#include "conker/game.h"
#include "conker/heap.h"
#include "conker/sched.h"
#include "conker/view.h"
#include <string.h>

extern OSScTask gGfxTasks[2];
extern u64 gAltUcodeText[], *gAltUcodeData;
extern Vp gShadowViewports[4];

static u32 word(const void *p) {
    return (u32)(uintptr_t)p;
}

static void output(const void *data, unsigned bytes) {
    const u8 *p = data;
    while (bytes) {
        int n = host_fileWrite(1, p, bytes);
        if (n <= 0) port_fatal("cannot write the test packet");
        p += n;
        bytes -= n;
    }
}

void conker_gpu_vi(const uint32_t regs[14], const uint16_t *pixels, const uint32_t *comparison) {
    (void)regs;
    (void)pixels;
    (void)comparison;
    port_fatal("unexpected VI");
}

/* A CPU write of a framebuffer before a task (live_rdp.c): nothing to check here. */
void conker_gpu_write(uint32_t address, const uint16_t *pixels, uint32_t count) {
    (void)address;
    (void)pixels;
    (void)count;
}

void conker_gpu_task(const uint32_t header[6], const uint32_t *commands, const uint8_t *payload,
                     const uint16_t *colors[2], uint32_t pixels, const ConkerSideList *side) {
    if (!side || side->submission.layout != 1 || pixels != 32) port_fatal("missing submission");
    if (header[2] == 4) {
        if (side->matrixCount || side->drawCount) port_fatal("dropped task kept tags");
    } else if (header[1] <= 2) {
        unsigned b = header[1] - 1;
        if (!colors[b] || memcmp(colors[b], gFramebuffers[b], pixels * 2)) port_fatal("wrong picture");
        if (side->drawCount != 15 || side->matrixCount != 4) port_fatal("wrong tag count");
        if (side->draws[13].command.view != 2 || side->draws[14].command.view != 0)
            port_fatal("wrong overlay or shadow view");
    } else if (side->drawCount != 1 || side->matrixCount) port_fatal("stale tags");
    output(header, 24);
    output(commands, header[2] * 4);
    output(payload, header[3]);
}

static void submit(int slot, int buffer, Gfx *end) {
    OSTask *task = &gGfxTasks[slot].list;
    task->t.type = M_GFXTASK;
    task->t.ucode = gUcodeText;
    task->t.ucode_data = gUcodeData;
    task->t.ucode_data_size = 0x800;
    task->t.data_ptr = (u64 *)gDisplayListBuffers[buffer];
    task->t.data_size = (u32)(end - gDisplayListBuffers[buffer]) * sizeof(Gfx);
    OSMesg msg;
    if (osSendMesg(&gSchedTaskQueue, &gGfxTasks[slot], OS_MESG_BLOCK) ||
        osRecvMesg(&gSchedTaskQueue, &msg, OS_MESG_NOBLOCK)) port_fatal("task queue");
    /* Only the send-time snapshot can identify this list and its views. */
    RenderView *views = gViews;
    Mtx *matrices = gViewMtxBuffers[buffer];
    Gfx *base = gDisplayListBuffers[buffer];
    gViews = NULL;
    gViewMtxBuffers[buffer] = NULL;
    gDisplayListBuffers[buffer] = NULL;
    gScreenLayout = 0;
    osSpTaskStartGo(&((OSScTask *)msg)->list);
    gScreenLayout = 1;
    gDisplayListBuffers[buffer] = base;
    gViewMtxBuffers[buffer] = matrices;
    gViews = views;
}

int main(int argc, char **argv) {
    host_mapFixed(PORT_RAM_BASE, PORT_RAM_SIZE, 3, "draw census");
    OSMesg queue[2];
    osCreateMesgQueue(&gSchedTaskQueue, queue, 2);
    gHeapEnd = PORT_RAM_BASE + 0x400000;
    heap_init();
    gScreenLayout = 1;
    gScreenWidth = 8;
    gScreenHeight = 4;
    gDisplayListBuffers[0] = port_hostPtr(0x80001000);
    gDisplayListBuffers[1] = port_hostPtr(0x80002000);
    Gfx *outer = port_hostPtr(0x80003000), *inner = port_hostPtr(0x80004000);
    gViews = allocate_memory(3 * sizeof(RenderView), 1, 2, 0);
    gViewPlayers[1] = 1;
    gLoadedUcode = 0;
    gLoadedAltUcodeOffset = 5;
    gUcodeData = gUcodeText + 1;
    gAltUcodeData = gAltUcodeText + 1;
    gFramebuffers[0] = port_hostPtr(0x80008000);
    gFramebuffers[1] = port_hostPtr(0x80009000);
    gZBuffer = port_hostPtr(0x8000a000);

    Gfx *p = outer;
    gSPDisplayList(p++, word(inner));
    gSPEndDisplayList(p++);
    p = inner;
    gDPSetScissor(p++, 0, 0, 0, 8, 4);
    gDPFillRectangle(p++, 0, 0, 3, 1);
    /* No texture setup. Software stops here, but play continues. */
    gSPTextureRectangle(p++, 0, 0, 4, 4, 0, 32, 64, 1024, 1024);
    gSPEndDisplayList(p++);

    for (int b = 0; b < 2; b++) {
        gViewMtxBuffers[b] = allocate_memory(2 * sizeof(Mtx), 1, 2, 0);
        p = gDisplayListBuffers[b];
        /* Clear depth before the software stop. Use a different value for each task. */
        gDPSetColorImage(p++, G_IM_FMT_RGBA, G_IM_SIZ_16b, 8, word(gZBuffer));
        gDPSetOtherMode(p++, G_CYC_FILL, 0);
        gDPSetFillColor(p++, b ? 0xfffcfffc : 0x12341234);
        gDPSetScissor(p++, 0, 0, 0, 8, 4);
        gDPFillRectangle(p++, 0, 0, 3, 1);
        gDPSetColorImage(p++, G_IM_FMT_RGBA, G_IM_SIZ_16b, 8, word(gFramebuffers[b]));
        gDPSetFillColor(p++, 0x13572468);
        gSPViewport(p++, word(&gViews[1].viewports[b]));
        for (int v = 0; v < 2; v++) {
            if (v) gSPLoadUcodeEx(p++, word(gAltUcodeText), word(gAltUcodeData), 0x800);
            /* game_drawMainPass calls view_emitRspSetup before gSPViewport. */
            gSPSegment(p++, 3, word(&gViews[v].projectionMtx[b]));
            gSPMatrix(p++, 0x03000000, G_MTX_PROJECTION | G_MTX_LOAD);
            gSPMatrix(p++, word(&gViewMtxBuffers[b][v]), G_MTX_PROJECTION | G_MTX_MUL);
            gSPViewport(p++, word(&gViews[v].viewports[v ? 0 : b]));
            gSPDisplayList(p++, word(outer));
        }
        /* screen_drawOverlay uses the same mode and combiner as HUD art. */
        gDPSetCombineLERP(p++, TEXEL0, 0, ENVIRONMENT, 0, ENVIRONMENT, 0, TEXEL0, 0,
                          TEXEL0, 0, ENVIRONMENT, 0, ENVIRONMENT, 0, TEXEL0, 0);
        gDPSetOtherMode(p++, 0x002c3f, G_RM_XLU_SURF | G_RM_XLU_SURF2 | G_ZS_PRIM);
        gDPLoadTextureBlockS(p++, 0x8000b000, G_IM_FMT_IA, G_IM_SIZ_8b, 64, 64, 0,
                             G_TX_WRAP, G_TX_WRAP, 6, 6, G_TX_NOLOD, G_TX_NOLOD);
        gDPSetEnvColor(p++, 0, 255, 0, 255);
        gSPTextureRectangle(p++, 0, 0, 320 << 2, 240 << 2, G_TX_RENDERTILE, 8, 32 << 5, 1024, 1024);
        gSPViewport(p++, word(&gViews[2].viewports[b]));
        gDPSetScissor(p++, 0, 0, 0, 8, 4);
        gSPViewport(p++, word(&gShadowViewports[0]));
        gDPSetScissor(p++, 0, 0, 0, 4, 4);
        gSPEndDisplayList(p++);
        u8 saved[0x7000];
        memcpy(saved, gDisplayListBuffers[0], sizeof(saved));
        submit(b, b, p);
        if (memcmp(saved, gDisplayListBuffers[0], sizeof(saved))) return 1;
        for (int i = 0; i < 32; i++) {
            int filled = i < 16 && i % 8 < 4;
            u16 color = filled ? (i & 1 ? 0x2468 : 0x1357) : 0;
            u16 depth = filled ? (b ? 0xfffc : 0x1234) : 0;
            if (gFramebuffers[b][i] != color) return 1;
            if (gZBuffer[i] != depth) {
                port_log("buffer %d depth[%d] expected %04x, got %04x", b, i, depth, gZBuffer[i]);
                return 1;
            }
        }
    }

    p = gDisplayListBuffers[0];
    if (argc > 1) {
        if (!strcmp(argv[1], "drop")) {
            gSPMatrix(p++, word(&gViews[0].projectionMtx[0]), G_MTX_PROJECTION | G_MTX_LOAD);
            gDPSetScissor(p++, 0, 0, 0, 4, 2);
            gSPEndDisplayList(p++);
            port_liveDrop("draw census test");
            submit(0, 0, p);
            return 0;
        }
        if (!strcmp(argv[1], "switch")) {
            gSPLoadUcodeEx(p++, word(gAltUcodeText), word(gAltUcodeData), 0x800);
            submit(0, 0, p - 1);
            return 1;
        }
        gSPTextureRectangle(p++, 0, 0, 4, 4, 0, 0, 0, 1024, 1024);
        if (!strcmp(argv[1], "short")) p--;
        else p[-1].words.w0 = 0;
        submit(0, 0, p);
        return 1;
    }
    /* Reuse slot zero. Rewind over a call and leave stale words past ENDDL. */
    Gfx *mark = p;
    gSPDisplayList(p++, word(outer));
    gDPFillRectangle(p++, 2, 0, 3, 1);
    gSPDisplayList(p++, word(inner));
    p = mark;
    gDPSetScissor(p++, 0, 0, 0, 4, 2);
    gSPEndDisplayList(p++);
    submit(0, 0, p);
    /* A conflicting slot must not turn into a guessed role. */
    submit(1, 0, p);
    return 0;
}
