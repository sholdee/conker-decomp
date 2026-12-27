/* Drive synthetic picture tasks through the same walker and task handoff as RT64 play, with the comparison and the
   interpolation groups off, as free play with interpolation off.
   RT64 keeps its own picture in each framebuffer. At a level change the game writes both framebuffers on the CPU,
   and the next tasks draw only inside the scissor (2 to 290). The columns outside it must reach RT64 as the CPU wrote
   them, or RT64 keeps its old pixels there (ADR 0020). The handoff sends a framebuffer that the CPU changed since the
   last task that drew into it, as it was before the task that draws into it next (conker_gpu_write). */
#include <ultra64.h>
#include <stdint.h>
#include <string.h>
#include "conker/boot.h"
#include "conker/cutscene.h"
#include "conker/game.h"
#include "conker/gfx.h"
#include "conker/heap.h"
#include "conker/view.h"
#include "port/host.h"
#include "port/memory.h"
#include "../rt64/inproc.h"

#define EXPECT(expr) do { if (!(expr)) port_fatal("play_cpuwrite line %d: %s", __LINE__, #expr); } while (0)

enum { W = 292, H = 216, PIXELS = W * H, SLOT = 0x100000 };

static unsigned received;
/* The writes since the last task: their addresses and bytes. */
static unsigned writeCount;
static u32 writeAddress[2];
static u16 writeBytes[2][PIXELS];
/* The writes that the last task took, and the slots of its software results. */
static unsigned taken;
static u32 takenAddress[2];
static int results[2];

void conker_gpu_vi(const uint32_t regs[14], const uint16_t *pixels, const uint32_t *comparison) {
    (void)regs;
    (void)pixels;
    (void)comparison;
    port_fatal("unexpected VI");
}

void conker_gpu_write(uint32_t address, const uint16_t *pixels, uint32_t count) {
    EXPECT(writeCount < 2 && count == PIXELS);
    writeAddress[writeCount] = address;
    memcpy(writeBytes[writeCount], pixels, sizeof(writeBytes[0]));
    writeCount++;
}

void conker_gpu_task(const uint32_t header[6], const uint32_t *commands, const uint8_t *payload,
                     const uint16_t *colors[2], uint32_t pixels, const ConkerSideList *side) {
    (void)commands;
    (void)payload;
    (void)side;
    EXPECT(header[1] == ++received && pixels == PIXELS);
    taken = writeCount;
    memcpy(takenAddress, writeAddress, sizeof(takenAddress));
    writeCount = 0;
    for (unsigned i = 0; i < 2; i++) results[i] = colors[i] != NULL;
}

static u32 word(const void *p) {
    return (u32)(uintptr_t)p;
}

static Gfx *list;

/* A task that fills framebuffer b with one colour inside the game's scissor, as a frame of play draws. */
static void fill(unsigned b, u16 color) {
    static OSTask task;
    Gfx *p = list;
    gSPSegment(p++, 0, 0);
    gDPPipeSync(p++);
    gDPSetCycleType(p++, G_CYC_FILL);
    gDPSetRenderMode(p++, G_RM_NOOP, G_RM_NOOP2);
    gDPSetScissor(p++, G_SC_NON_INTERLACE, 2, 0, W - 2, H);
    gDPSetColorImage(p++, G_IM_FMT_RGBA, G_IM_SIZ_16b, W, word(gFramebuffers[b]));
    gDPSetFillColor(p++, (u32)color << 16 | color);
    gDPFillRectangle(p++, 0, 0, W - 1, H - 1);
    gDPFullSync(p++);
    gSPEndDisplayList(p++);
    task.t.type = M_GFXTASK;
    task.t.data_ptr = (u64 *)list;
    task.t.data_size = (p - list) * sizeof(Gfx);
    task.t.ucode = gUcodeText;
    task.t.ucode_data = gUcodeData;
    task.t.ucode_data_size = 0x800;
    unsigned before = received;
    osSpTaskStartGo(&task);
    EXPECT(received == before + 1 && results[b] && !results[!b]);
}

/* The CPU writes white into the columns outside the scissor of framebuffer b. */
static void border(unsigned b) {
    for (unsigned y = 0; y < H; y++)
        for (unsigned x = 0; x < W; x++)
            if (x < 2 || x >= W - 2) gFramebuffers[b][y * W + x] = 0xFFFF;
}

int main(void) {
    host_mapFixed(PORT_RAM_BASE, PORT_RAM_SIZE, 3, "play cpuwrite RAM");
    gHeapEnd = PORT_RAM_BASE + 0x400000;
    heap_init();
    gLoadedUcode = 4;
    gUcodeData = gUcodeText + 1;
    gScreenWidth = W;
    gScreenHeight = H;
    for (int b = 0; b < 2; b++) gFramebuffers[b] = allocate_memory(PIXELS * 2, 1, 2, 0);
    list = allocate_memory(64 * sizeof(Gfx), 1, 2, 0);

    /* Play: each task draws one framebuffer. Nothing else writes them, so no task takes a write. */
    for (unsigned n = 0; n < 4; n++) {
        fill(n & 1, (u16)(0x0843 * (n + 1)) | 1);
        EXPECT(taken == 0);
    }
    EXPECT(gFramebuffers[0][2] == ((0x0843 * 3) | 1) && gFramebuffers[0][1] != gFramebuffers[0][2]);

    /* The level change: the CPU writes both framebuffers. The next task draws framebuffer 0 and takes its bytes from
       before the task, with the white columns. Framebuffer 1 waits for the task that draws it. */
    static u16 written[2][PIXELS];
    border(0);
    border(1);
    memcpy(written[0], gFramebuffers[0], sizeof(written[0]));
    memcpy(written[1], gFramebuffers[1], sizeof(written[1]));
    fill(0, 0x7BDF);
    EXPECT(taken == 1 && takenAddress[0] == SLOT && !memcmp(writeBytes[0], written[0], sizeof(written[0])));
    EXPECT(gFramebuffers[0][0] == 0xFFFF && gFramebuffers[0][W - 1] == 0xFFFF && gFramebuffers[0][2] == 0x7BDF);
    fill(1, 0x7BDF);
    EXPECT(taken == 1 && takenAddress[0] == 2 * SLOT && !memcmp(writeBytes[0], written[1], sizeof(written[1])));

    /* After the level change, play goes on without writes. */
    fill(0, 0x4211);
    EXPECT(taken == 0);
    fill(1, 0x4211);
    EXPECT(taken == 0);

    /* A CPU write of the framebuffer that the task does not draw waits, however many tasks come first. */
    border(1);
    gFramebuffers[1][W * 100 + 100] = 0x1235;
    memcpy(written[1], gFramebuffers[1], sizeof(written[1]));
    fill(0, 0x2109);
    EXPECT(taken == 0);
    fill(0, 0x2109);
    EXPECT(taken == 0);
    fill(1, 0x2109);
    EXPECT(taken == 1 && takenAddress[0] == 2 * SLOT && !memcmp(writeBytes[0], written[1], sizeof(written[1])));
    fill(1, 0x2109);
    EXPECT(taken == 0);
    return 0;
}
