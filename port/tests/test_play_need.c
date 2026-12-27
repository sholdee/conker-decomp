/* Drive synthetic picture tasks through the same walker and task handoff as RT64 play, and look which of them draw the
   color of the software picture (port/src/picture/need_only.h).

   test_play_need skip   a task without a reader of its color skips it, and each reader of the color makes it full
   test_play_need full   the same tasks, with a switch of the environment that keeps every picture full
   test_play_need random SEED STEPS [FAULT]   random tasks (need_random_cases.c)
   test_play_need boxes SEED STEPS   random tasks, each drawn again with random boxes
   test_play_need room   without the addresses for the three copies
   test_play_need fault-pause|fault-effect|fault-task ERRORS KIND   redraws with another end (faults) */
#include <ultra64.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "conker/actor.h"
#include "conker/boot.h"
#include "conker/colourfb.h"
#include "conker/cutscene.h"
#include "conker/effect.h"
#include "conker/game.h"
#include "conker/gfx.h"
#include "conker/heap.h"
#include "conker/particle.h"
#include "conker/view.h"
#include "port/host.h"
#include "port/memory.h"
#include "../rt64/inproc.h"
#include "../src/picture/live_rdp.h"
#include "../src/play/play_window.h"
#include "../src/replay/picturehash.h"

#define EXPECT(expr) do { if (!(expr)) port_fatal("play_need line %d: %s", __LINE__, #expr); } while (0)

extern u16 *gScreenCopy;

enum { W = 292, H = 216, PIXELS = W * H, SLOT = 0x100000};

static unsigned received, writes;
static int skips; /* what this run expects of a task without a reader */

int port_needUnseen(void);
extern int port_needBoxes; /* need_only.h */
extern unsigned port_needWhole[16];
void needRandom(unsigned seed, unsigned steps, unsigned fault); /* need_random_cases.c */

/* RT64 as port/rt64/inproc.cpp has it (takeWrites, scanout and draw): its copy of the last software result, and its own
   picture. A CPU write, before a task or in a shown picture, uploads the pixels that differ from the copy. A shown
   picture that is the grey of the copy makes RT64's own picture grey (greysFrame, port/rt64/screen_effects.h). */
static u16 copies[2][PIXELS], pictures[2][PIXELS], pending[2][PIXELS];
static u16 taken[2][PIXELS]; /* what the last task gave as its copy: the pattern after a picture without color */
static int written[2];
static int randomTasks;
static u16 taskColor;
static unsigned into, greys;

static int inside(unsigned i) {
    return i % W >= 2 && i % W != W - 1;
}

/* What colourfb_toGreyscale makes of each pixel value. */
static u16 greyTable[0x10000];

static void upload(unsigned slot, const u16 *pixels, int shown) {
    int grey = shown && memcmp(copies[slot], pixels, sizeof(copies[0]));
    for (unsigned i = 0; grey && i < PIXELS; i++) grey = pixels[i] == greyTable[copies[slot][i]];
    greys += grey;
    for (unsigned i = 0; i < PIXELS; i++) {
        if (grey) pictures[slot][i] = greyTable[pictures[slot][i]];
        else if (pixels[i] != copies[slot][i]) pictures[slot][i] = pixels[i];
        copies[slot][i] = pixels[i];
    }
}

void conker_gpu_vi(const uint32_t regs[14], const uint16_t *pixels, const uint32_t *comparison) {
    (void)comparison;
    if (pixels) upload(regs[1] / SLOT - 1, pixels, 1);
}

void conker_gpu_write(uint32_t address, const uint16_t *pixels, uint32_t count) {
    unsigned slot = address / SLOT - 1;
    if (randomTasks) {
        written[0] = 1;
        return;
    }
    EXPECT(slot < 2 && count == PIXELS);
    memcpy(pending[slot], pixels, sizeof(pending[0]));
    written[slot] = 1;
    writes++;
}

void conker_gpu_task(const uint32_t header[6], const uint32_t *commands, const uint8_t *payload,
                     const uint16_t *colors[2], uint32_t pixels, const ConkerSideList *side) {
    (void)commands;
    (void)payload;
    (void)side;
    if (randomTasks) return;
    EXPECT(header[1] == ++received && pixels == PIXELS && colors[into] && !colors[!into] && !written[!into]);
    if (written[into]) upload(into, pending[into], 0);
    written[into] = 0;
    for (unsigned i = 0; i < PIXELS; i++)
        if (inside(i)) pictures[into][i] = taskColor;
    memcpy(copies[into], colors[into], sizeof(copies[0]));
    memcpy(taken[into], colors[into], sizeof(taken[0]));
}

static u32 word(const void *p) {
    return (u32)(uintptr_t)p;
}

static Gfx *list;
static u16 held[2]; /* the color of the framebuffer inside the scissor before the last task into it */
static u16 oddColor;  /* not 0: the color of the odd pixels of the next fill */

static Gfx *begin(Gfx *p) {
    gSPSegment(p++, 0, 0);
    gDPPipeSync(p++);
    gDPSetCycleType(p++, G_CYC_FILL);
    gDPSetRenderMode(p++, G_RM_NOOP, G_RM_NOOP2);
    gDPSetScissor(p++, G_SC_NON_INTERLACE, 2, 0, W - 2, H);
    return p;
}

static Gfx *fill(Gfx *p, u16 color) {
    gDPSetColorImage(p++, G_IM_FMT_RGBA, G_IM_SIZ_16b, W, word(gFramebuffers[into]));
    gDPSetFillColor(p++, (u32)color << 16 | (oddColor ? oddColor : color));
    gDPFillRectangle(p++, 0, 0, W - 1, H - 1);
    gDPFullSync(p++);
    gSPEndDisplayList(p++);
    return p;
}

/* Sends the list up to end as a task that paints the framebuffer (into) with color inside the scissor. */
static void send(const Gfx *end, u16 color) {
    static OSTask task;
    taskColor = color;
    held[into] = gFramebuffers[into][W + W / 2];
    task.t.type = M_GFXTASK;
    task.t.data_ptr = (u64 *)list;
    task.t.data_size = (end - list) * sizeof(Gfx);
    task.t.ucode = gUcodeText;
    task.t.ucode_data = gUcodeData;
    task.t.ucode_data_size = 0x800;
    unsigned before = received;
    osSpTaskStartGo(&task);
    EXPECT(received == before + 1);
}

int sendRandomTask(Gfx *start, unsigned bytes);
int sendRandomTask(Gfx *start, unsigned bytes) {
    static OSTask task;
    written[0] = 0;
    task.t.type = M_GFXTASK;
    task.t.data_ptr = (u64 *)start;
    task.t.data_size = bytes;
    task.t.ucode = gUcodeText;
    task.t.ucode_data = gUcodeData;
    task.t.ucode_data_size = 0x800;
    osSpTaskStartGo(&task);
    return written[0];
}

/* A task that fills the framebuffer (into) with one color inside the game's scissor. image: it also names this image,
   as a texture (load) or as the target before the framebuffer. */
static void draw(u16 color, const void *image, int load) {
    Gfx *p = begin(list);
    if (image && load) gDPSetTextureImage(p++, G_IM_FMT_RGBA, G_IM_SIZ_16b, W, word(image));
    if (image && !load) gDPSetColorImage(p++, G_IM_FMT_RGBA, G_IM_SIZ_16b, W, word(image));
    send(fill(p, color), color);
}

/* The display shows framebuffer b. */
static void show(unsigned b) {
    static OSViMode mode;
    static u32 field;
    mode.comRegs.ctrl = VI_CTRL_TYPE_16;
    mode.comRegs.width = W;
    mode.fldRegs[0].origin = mode.fldRegs[1].origin = W * 2;
    port_liveMode(&mode);
    port_liveVI(++field, word(gFramebuffers[b]), 0);
}

/* RT64's own picture of a pixel. Bit 0 is another one only where the CPU wrote exactly the value of the pattern, or of
   the grey that RT64 made of it. The clear and the grey screen of the game cannot do that (need_only.h). */
static int shows(unsigned b, unsigned i, u16 color) {
    int pattern = skips && (taken[b][i] == color || greyTable[taken[b][i]] == color);
    return pictures[b][i] == color || (pattern && pictures[b][i] == (color ^ 1));
}

/* RT64's own picture of framebuffer b: one color inside the scissor and one outside. */
static void expectPicture(unsigned b, u16 color, u16 outside) {
    for (unsigned i = 0; i < PIXELS; i++) EXPECT(shows(b, i, inside(i) ? color : outside));
}

/* The CPU clears both framebuffers with the game's routine. It always sets bit 0. So this test writes an even color
   itself after it, also the ones of the pattern, which the routine cannot write. */
static void clear(u16 color) {
    boot_clearFramebuffers(color >> 11 << 3, (color >> 6 & 31) << 3, (color >> 1 & 31) << 3);
    EXPECT(gFramebuffers[1][PIXELS - 1] == (color | 1));
    if (!(color & 1))
        for (unsigned i = 0; i < PIXELS; i++) gFramebuffers[0][i] = gFramebuffers[1][i] = color;
}

/* Two fills with a picture between them. RT64 must get each pixel of the second fill, whatever the pattern holds there.
   shows: bit 0, the display shows the picture before the second fill; bit 1, it shows the fill before the next task. */
static void clearTwice(u16 first, u16 second, int shows) {
    clear(first);
    for (into = 0; into < 2; into++) {
        draw(0x2109, NULL, 0);
        if (shows & 1) show(into);
        expectPicture(into, 0x2109, first);
    }
    clear(second);
    if (shows & 2)
        for (int i = 0; i < 4; i++) {
            show(i & 1);
            expectPicture(i & 1, second, second);
        }
    /* The second framebuffer waits for more than one task. */
    into = 0;
    for (int i = 0; i < 2; i++) {
        draw(0x35ad, NULL, 0);
        expectPicture(0, 0x35ad, second);
    }
    into = 1;
    draw(0x35ad, NULL, 0);
    expectPicture(1, 0x35ad, second);
    into = 0;
}

/* Whether the last task drew color into the framebuffer (into). If not, the old color stays in the game's memory. Bit 0
   is right in both cases. The pixels outside the scissor stay as they were: the first two columns and the last one (a
   fill draws the column of the scissor's right edge). */
static int painted(u16 color, u16 outside) {
    const u16 *p = gFramebuffers[into];
    int full = (p[W + W / 2] | 1) == (color | 1);
    if ((held[into] | 1) == (color | 1)) port_fatal("play_need: task %u has the color of the picture before", received);
    for (unsigned i = 0; i < PIXELS; i++) {
        if (inside(i)) EXPECT(p[i] == (full ? color : ((held[into] & 0xfffe) | (color & 1))));
        else EXPECT(p[i] == outside);
    }
    return full;
}

/* A task whose list names image: the full picture, after a task without a reader. */
#define FULL(color, image, load) do { \
        draw((color) ^ 0x1110, NULL, 0); \
        EXPECT(painted((color) ^ 0x1110, outside) == !skips); \
        draw(color, image, load); \
        EXPECT(painted(color, outside)); \
    } while (0)

/* Play stops by name (exit code 2) in a list that needScan cannot follow. What the task drew before the stop shows that
   its picture is full. It leaves the first HOLE columns open, where the picture before must have its color. */
enum { HOLE = 20 };
static u16 stopColor, stopBefore;

void __real_host_exit(int code) __attribute__((noreturn));
void __wrap_host_exit(int code) __attribute__((noreturn));
void __wrap_host_exit(int code) {
    for (unsigned i = 0; code == 2 && stopColor && i < PIXELS; i++)
        if (inside(i) && gFramebuffers[0][i] != (i % W < HOLE ? stopBefore : stopColor)) code = 3;
    __real_host_exit(code);
}

extern int port_needFault, port_needFaultAfter; /* need_only.h */
void port_needEffects(void *framebuffer);

/* A task that paints nothing, or, with blend, a translucent color over the picture. */
static void look(int blend) {
    Gfx *p = begin(list);
    gDPSetColorImage(p++, G_IM_FMT_RGBA, G_IM_SIZ_16b, W, word(gFramebuffers[into]));
    if (blend) {
        gDPSetPrimColor(p++, 0, 0, 200, 100, 50, 128);
        gDPSetOtherMode(p++, 0x002cff, 0x00504344);
        gDPSetCombine(p++, 0xffffff, 0xfffdf6fb);
        gDPFillRectangle(p++, 0, 0, W / 2, H);
    }
    gDPFullSync(p++);
    gSPEndDisplayList(p++);
    send(p, 0);
}

/* The next redraws, as many as errors, have another end: kind is port_needFaultAfter, for example 0 for a stop before
   the fill. After one, the second redraw gives the right color. After two, the pixels keep the color of the last full
   picture. In both cases, the other framebuffer gets its lost color, and each later picture is full.
   reader: what asks for the color. pause, a full picture that paints nothing. effect, a screen effect of the CPU. task,
   a task without color that blends over a part of the picture, and then its own redraw. */
static void faults(const char *reader, int errors, int kind) {
    enum { OLD = 0x1235, NEW = 0x7c01, OTHER = 0x35ad };
    static u16 want[PIXELS];
    static ScreenEffect effect;
    int task = !strcmp(reader, "task");
    gPaused = 1;
    draw(errors == 1 ? NEW : OLD, NULL, 0);
    if (task) look(1);
    memcpy(want, gFramebuffers[0], sizeof(want));
    draw(OLD, NULL, 0);
    gPaused = 0;
    into = 1;
    draw(OTHER, NULL, 0);
    into = 0;
    draw(NEW, NULL, 0);
    EXPECT(gFramebuffers[0][W * 9 + 9] == OLD && gFramebuffers[1][W * 9 + 9] != OTHER);
    port_needFault = errors;
    port_needFaultAfter = kind;
    if (!strcmp(reader, "effect")) {
        gObjectLists[0][OBJ_TYPE_SCREEN_EFFECT] = (EffectHeader *)&effect;
        port_needEffects(gFramebuffers[0]);
        gObjectLists[0][OBJ_TYPE_SCREEN_EFFECT] = NULL;
    } else {
        gPaused = !task;
        look(task);
        gPaused = 0;
    }
    EXPECT(!port_needFault);
    for (unsigned i = 0; i < PIXELS; i++)
        if (inside(i)) EXPECT(gFramebuffers[0][i] == want[i] && gFramebuffers[1][i] == OTHER);
    for (int i = 0; i < 6; i++) {
        into = i & 1;
        draw((u16)(0x2109 + 0x42 * i), NULL, 0);
        for (unsigned k = 0; k < PIXELS; k++)
            if (inside(k)) EXPECT(gFramebuffers[into][k] == 0x2109 + 0x42 * i);
    }
}

/* How many windows the program can still take, up to 4. */
static int windows(void) {
    void *taken[4];
    int n = 0;
    while (n < 4 && (taken[n] = play_reserveWindow())) n++;
    for (int i = 0; i < n; i++) play_releaseWindow(taken[i]);
    return n;
}

int main(int argc, char **argv) {
    EXPECT(argc >= 2 && argc <= 5);
    skips = !strcmp(argv[1], "skip");
    host_mapFixed(PORT_RAM_BASE, PORT_RAM_SIZE, 3, "play need RAM");
    port_pictureHashGame(gFramebuffers, &gScreenWidth, &gScreenHeight);
    gHeapEnd = PORT_RAM_BASE + 0x400000;
    heap_init();
    gLoadedUcode = 4;
    gUcodeData = gUcodeText + 1;
    gScreenWidth = W;
    gScreenHeight = H;
    for (int b = 0; b < 2; b++) gFramebuffers[b] = allocate_memory(PIXELS * 2, 1, 2, 0);
    gScreenCopy = allocate_memory(PIXELS * 2, 1, 2, 0);
    if (!strcmp(argv[1], "boxes")) {
        EXPECT(argc == 4);
        randomTasks = 1;
        port_needBoxes = 3;
        needRandom((unsigned)atoi(argv[2]), (unsigned)atoi(argv[3]), 0);
        unsigned whole = 0;
        for (int i = 1; i < 16; i++) {
            whole += port_needWhole[i];
            if (port_needWhole[i]) port_log("whole redraw %x: %u tasks", (unsigned)i, port_needWhole[i]);
        }
        port_log("redraw with a box: %u tasks", port_needWhole[0]);
        EXPECT(port_needWhole[0] > whole);
        return 0;
    }
    if (!strcmp(argv[1], "random")) {
        EXPECT(argc >= 4);
        randomTasks = 1;
        needRandom((unsigned)atoi(argv[2]), (unsigned)atoi(argv[3]), argc > 4 ? (unsigned)atoi(argv[4]) : 0);
        return 0;
    }
    list = allocate_memory(64 * sizeof(Gfx), 1, 2, 0);
    Gfx *part = allocate_memory(64 * sizeof(Gfx), 1, 2, 0);
    u16 *every = allocate_memory(sizeof(greyTable), 1, 2, 0);
    for (unsigned i = 0; i < 0x10000; i++) every[i] = (u16)i;
    colourfb_toGreyscale(every, every + 0x10000);
    memcpy(greyTable, every, sizeof(greyTable));
    if (!strcmp(argv[1], "room")) {
        int before = windows();
        draw(0x0843, NULL, 0);
        EXPECT(before < 3 && painted(0x0843, 0) && windows() == before);
        return 0;
    }
    if (!strncmp(argv[1], "fault-", 6)) {
        EXPECT(argc == 4);
        faults(argv[1] + 6, atoi(argv[2]), atoi(argv[3]));
        return 0;
    }
    if (!strcmp(argv[1], "root")) {
        /* A list outside the RAM, that nobody can read: play stops by name (exit code 2) before the scan reads it. */
        host_mapFixed(0x90000000, 0x10000, 0, "a list that nobody can read");
        list = port_hostPtr(0x90000000);
        send(list + 8, 0);
    }
    u16 outside = 0x7BDF;
    for (unsigned i = 0; i < PIXELS; i++) gFramebuffers[0][i] = outside;

    /* A list without its end, one that calls an odd address, and one that calls itself without an end. */
    int noEnd = !strcmp(argv[1], "end"), odd = !strcmp(argv[1], "call");
    if (noEnd || odd || !strcmp(argv[1], "deep")) {
        draw(0x0843, NULL, 0);
        EXPECT(painted(0x0843, outside) == !play_reserveWindow()); /* without it, each picture is full */
        stopBefore = 0x0843;
        stopColor = 0x1085;
        gSPDisplayList(part, word(part));
        Gfx *p = begin(list);
        gDPSetScissor(p++, G_SC_NON_INTERLACE, HOLE, 0, W - 2, H);
        p = fill(p, stopColor) - 1; /* without the end */
        if (!noEnd) gSPDisplayList(p++, word(part) + (odd ? 4 : 0));
        send(p, stopColor);
    }

    /* No reader. The CPU's write from before the first task stays outside the scissor. */
    draw(0x0843, NULL, 0);
    EXPECT(painted(0x0843, outside) == !skips);

    /* The pause, and the request before it. */
    for (int i = 0; i < 2; i++) {
        draw(0x1085 + 0x42 * i, NULL, 0);
        EXPECT(painted(0x1085 + 0x42 * i, outside) == !skips);
        *(i ? &gPauseRequested : &gPaused) = 1;
        draw(0x18c7 + 0x42 * i, NULL, 0);
        EXPECT(painted(0x18c7 + 0x42 * i, outside));
        gPauseRequested = gPaused = 0;
    }

    /* A screen effect in each of the two object lists. */
    static ScreenEffect effect;
    for (int i = 0; i < 2; i++) {
        draw(0x2108 + 0x42 * i, NULL, 0);
        EXPECT(painted(0x2108 + 0x42 * i, outside) == !skips);
        gObjectLists[i][OBJ_TYPE_SCREEN_EFFECT] = (EffectHeader *)&effect;
        draw(0x2949 + 0x42 * i, NULL, 0);
        EXPECT(painted(0x2949 + 0x42 * i, outside));
        gObjectLists[i][OBJ_TYPE_SCREEN_EFFECT] = NULL;
    }

    /* A playing cutscene whose script can start the mosaic or the grey screen, and one that cannot. The event is the
       first or a later one of the first, the second or the last track. */
    static SeqEvent events[30][6];
    static u16 counts[30];
    static const struct { u8 type, value, unk4, unk5, full; } scripts[] = {
        {5, 0x60, 0, 0, 1}, {5, 0x65, 0, 10, 0}, {5, 0x65, 0, 11, 1},
        {5, 0x65, 1, 11, 0}, {5, 0x61, 0, 0, 0}, {4, 0x60, 0, 0, 0},
    };
    static const u8 tracks[] = {0, 1, 29};
    for (int track = 0; track < 30; track++) counts[track] = 6;
    for (unsigned i = 0; i < 2 * 3 * 2 * sizeof(scripts) / sizeof(scripts[0]); i++) {
        int scene = i & 1, script = (i >> 1) % 6, track = tracks[i / 24];
        SeqEvent *event = &events[track][4 + (i / 12 & 1)];
        event->type = scripts[script].type;
        event->value = scripts[script].value;
        event->u.cmd.unk4 = scripts[script].unk4;
        event->u.cmd.unk5 = scripts[script].unk5;
        for (int k = 0; k < 30; k++) gSeqEventTracks[scene][k] = events[k];
        gSeqTrackEventCounts[scene] = counts;
        gSeqTrackCounts[scene] = 30;
        /* Another scene, or the same number in another level. In both cases, the answer changes. */
        if (i & 2) gCutsceneIds[scene]++;
        else level++;
        gCutsceneStates[scene] = 0;
        u16 color = (u16)(0x318d + 0x84 * i); /* a new one each time (painted) */
        draw(color, NULL, 0);
        EXPECT(painted(color, outside) == !skips);
        gCutsceneStates[scene] = 1;
        draw(color + 0x42, NULL, 0);
        EXPECT(painted(color + 0x42, outside) == (scripts[script].full || !skips));
        gCutsceneStates[scene] = 0;
        memset(event, 0, sizeof(*event));
    }

    /* A list that reads a framebuffer, or reads or draws the frame copy. */
    FULL(0x4211, gFramebuffers[1], 1);
    FULL(0x4a53, gFramebuffers[0] + PIXELS / 2, 1);
    FULL(0x4e73, gFramebuffers[1] + PIXELS - W, 1);
    FULL(0x5295, gScreenCopy, 1);
    FULL(0x5ad7, gScreenCopy, 0);
    draw(0x6318, list, 1);
    EXPECT(painted(0x6318, outside) == !skips);

    /* The load comes after a nested list, or through a segment that the list itself sets. */
    for (int i = 0; i < 2; i++) {
        draw(0x2109, NULL, 0);
        Gfx *p = part;
        gDPPipeSync(p++);
        gSPEndDisplayList(p++);
        p = begin(list);
        gSPDisplayList(p++, word(part));
        if (i) gSPSegment(p++, 2, word(gFramebuffers[1]));
        gDPSetTextureImage(p++, G_IM_FMT_RGBA, G_IM_SIZ_16b, W, i ? 0x02000000 : word(gFramebuffers[1]));
        send(fill(p, 0x6739 + 0x42 * i), 0x6739 + 0x42 * i);
        EXPECT(painted(0x6739 + 0x42 * i, outside));
    }

    /* A branch does not come back, so nothing runs the load behind it. */
    {
        fill(part, 0x35ad);
        Gfx *p = begin(list);
        gSPBranchList(p++, word(part));
        gDPSetTextureImage(p++, G_IM_FMT_RGBA, G_IM_SIZ_16b, W, word(gFramebuffers[1]));
        gSPEndDisplayList(p++);
        send(p, 0x35ad);
        EXPECT(painted(0x35ad, outside) == !skips);
    }

    /* Bit 0 of a fill with two colors, and of a translucent rectangle over it, which keeps the bit. */
    for (int i = 0; i < 2; i++) {
        oddColor = 0x2108 | !i;
        u16 color = 0x1084 | i;
        Gfx *p = fill(begin(list), color) - 2; /* without the end */
        gDPPipeSync(p++);
        gDPSetFillColor(p++, i ? 0 : 0x00010001);
        gDPSetPrimColor(p++, 0, 0, 200, 100, 50, 128);
        p->words.w0 = (u32)G_RDPSETOTHERMODE << 24 | 0x002cff;
        p++->words.w1 = 0x00504344;
        p->words.w0 = (u32)G_SETCOMBINE << 24 | 0xffffff;
        p++->words.w1 = 0xfffdf6fb;
        gDPFillRectangle(p++, 0, 0, W, H);
        gDPFullSync(p++);
        gSPEndDisplayList(p++);
        send(p, color);
        for (unsigned j = 0; j < PIXELS; j++)
            if (inside(j) && j % W < W - 2) EXPECT((gFramebuffers[0][j] & 1) == ((j & 1 ? oddColor : color) & 1));
        oddColor = 0;
        gPaused = 1;
        draw(0x4a53, NULL, 0);
        gPaused = 0;
    }

    /* The CPU fills the picture. RT64 gets the write, and a full picture that comes next starts from the fill. */
    for (int i = 0; i < 2; i++) {
        draw(0x6b5b, NULL, 0);
        clear(1);
        outside = 0x0001;
        unsigned before = writes;
        gPaused = i;
        draw(0x739d, NULL, 0);
        gPaused = 0;
        EXPECT(writes == before + 1);
        EXPECT(painted(0x739d, outside) == (i || !skips));
    }

    /* The CPU writes one pixel outside the scissor. The next full picture has it, also after a skipped picture. */
    for (int i = 0; i < 2; i++) {
        draw(0x2109, NULL, 0);
        gFramebuffers[0][W - 1] = 0xffff;
        if (i) draw(0x2109, NULL, 0);
        gPaused = 1;
        draw(0x7bdf, NULL, 0);
        gPaused = 0;
        EXPECT(gFramebuffers[0][W - 1] == 0xffff && gFramebuffers[0][W] == outside);
        gFramebuffers[0][W - 1] = outside;
    }

    /* The game's two fills, and fills with the color of the pattern at one pixel outside the scissor and one inside. No
       picture goes into the file of PORT_LIVE_VIDEO_FD. */
    if (host_getenv("PORT_LIVE_VIDEO_FD")) return 0;
    into = 1;
    draw(0x2109, NULL, 0); /* RT64 gets a CPU write only after the first task that drew into the framebuffer */
    into = 0;
    draw(0x2109, NULL, 0);
    const u16 *p = copies[0]; /* the pattern */
    for (unsigned i = 0; skips && i < PIXELS; i++) EXPECT(!(p[i] & 1) && p[i] != greyTable[p[i]]);
    const u16 fills[] = {0xffff, 1, p[0], p[W * 9 - 1] ^ 1, p[W * 99 + 99], 0, 0x8421};
    unsigned colors = sizeof(fills) / sizeof(fills[0]);
    clearTwice(0x4211, 0x18c7, 0);
    for (unsigned i = 0; i < colors * colors * 4; i++) clearTwice(fills[i / 4 % colors], fills[i / 4 / colors], i % 4);

    /* The grey screen at the swap, after a full and a skipped picture over: a color, black after a clear, and grey. If
       the display shows the picture, RT64 makes its own picture grey. The next full picture (the pause) has the grey
       of the game's memory outside the scissor, also if the display did not show it. */
    const u16 borders[] = {0x18c7, 1, greyTable[0x18c7], 0x18c7};
    for (int i = 0; i < 32; i++) {
        u16 border = borders[i / 4 % 4];
        into = i / 16;
        clear(border);
        if (i / 4 % 4 == 3) {
            gPaused = 1;
            draw(0x5a21, NULL, 0);
            gPaused = 0;
        }
        draw(0x2d6b, NULL, 0);
        if (i & 1) show(into);
        int before = (int)greys;
        particle_drawGreyscaleScreen(NULL, (u8 *)gFramebuffers[into]);
        if (i & 2)
            for (int k = 0; k < 2; k++) {
                show(into);
                expectPicture(into, greyTable[0x2d6b], greyTable[border]);
                EXPECT((int)greys == before + 1);
            }
        gPaused = 1;
        draw(0x4a53, NULL, 0);
        gPaused = 0;
        EXPECT(painted(0x4a53, greyTable[border]));
        expectPicture(into, 0x4a53, greyTable[border]);
    }
    into = 0;

    /* The display shows the grey picture, and then the CPU clears it. RT64 holds the grey of its copy, so the clear
       must differ from that. The same for a clear and a second grey screen that the display does not show. */
    for (int i = 0; i < 4 * (int)colors; i++) {
        into = i & 1;
        clear(0x18c7);
        draw(0x2d6b, NULL, 0);
        particle_drawGreyscaleScreen(NULL, (u8 *)gFramebuffers[into]);
        show(into);
        expectPicture(into, greyTable[0x2d6b], greyTable[0x18c7]);
        u16 color = fills[i / 4];
        clear(color);
        if (i & 2) {
            show(into);
            expectPicture(into, color, color);
        }
        draw(0x4a53, NULL, 0);
        expectPicture(into, 0x4a53, color);

        clear(color);
        draw(0x2d6b, NULL, 0);
        for (int k = 0; k < 2; k++) {
            if (k) clear(color = fills[(i / 4 + 1) % colors]);
            port_needUnseen();
            particle_drawGreyscaleScreen(NULL, (u8 *)gFramebuffers[into]);
            EXPECT(port_needUnseen() == skips); /* the in-between pictures */
            if (!k) show(into);
        }
        gPaused = 1;
        draw(0x4a53, NULL, 0);
        gPaused = 0;
        expectPicture(into, 0x4a53, greyTable[color]);
    }
    into = 0;

    /* The CPU changes parts of a skipped picture. RT64 takes these pixels, also with the value that its copy has. With
       the grey screen in the same picture, RT64 takes all pixels of the game's memory. */
    for (int i = 0; i < 4; i++) {
        clear(0x18c7);
        draw(0x2d6b, NULL, 0);
        if (i & 1) particle_drawGreyscaleScreen(NULL, (u8 *)gFramebuffers[0]);
        const unsigned at[] = {W - 1, W * 50 + 60, W * 50 + 61};
        for (int k = 0; k < 3; k++) gFramebuffers[0][at[k]] = i & 2 ? copies[0][at[k]] : 0x7c01;
        show(0);
        for (unsigned j = 0; j < PIXELS; j++) {
            int part = j == at[0] || j == at[1] || j == at[2];
            u16 want = i & 1 || part || !inside(j) ? gFramebuffers[0][j] : 0x2d6b;
            EXPECT(shows(0, j, want));
        }
    }

    /* A clear, and then a write of one pixel. Both are in the next full picture. */
    clear(0x18c7);
    draw(0x2d6b, NULL, 0);
    clear(1);
    /* The in-between pictures ask once whether such an event came. */
    EXPECT(port_needUnseen() == skips);
    EXPECT(!port_needUnseen());
    gFramebuffers[0][W - 1] = 0xffff;
    gPaused = 1;
    draw(0x4a53, NULL, 0);
    gPaused = 0;
    for (unsigned j = 0; j < PIXELS; j++) {
        u16 want = inside(j) ? 0x4a53 : j == W - 1 ? 0xffff : 1;
        EXPECT(shows(0, j, want) && gFramebuffers[0][j] == want);
    }
    return 0;
}
