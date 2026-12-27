/* Capture native display operations and accepted audio DMA before host conversion. */
#include <ultra64.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "port/host.h"
#include "port/os.h"
#include "port/memory.h"
#include "avout.h"
#include "devreplay.h"
#include "stale.h"
/* The SDK's IO_READ and IO_WRITE, with PORT_H (port/memory.h). */
#undef IO_READ
#undef IO_WRITE
#define IO_READ PORT_IO_READ
#define IO_WRITE PORT_IO_WRITE

extern s32 gScreenWidth, gScreenHeight;
extern u16 *gFramebuffers[];
void __real_port_postEvent(OSEvent event);
void __real_osViSwapBuffer(void *address);
void __real_osViBlack(u8 black);
void __real_osViSetMode(OSViMode *mode);
s32 __real_osAiSetNextBuffer(void *buffer, u32 bytes);
void __real_boot_clearFramebuffers(s32 r, s32 g, s32 b);
void __real_game_clearBss(void);

static int fd = -1;
static unsigned count;
static unsigned graphicsDone; /* GFX_DONE records of this journal */
static int modeConfigured;
/* DRAIN, AUDIO_TASK and AUDIO_WRITE: only the campaign AV check writes them (port_avClose's drain, and
   PORT_ORACLE_AV_PLAYED), so an attract journal is unchanged. */
enum { READY = 1, MODE, BLACK, SWAP, CLEAR_BEGIN, CLEAR_END, AI, STATE, GFX_DONE, DRAIN, AUDIO_TASK, AUDIO_WRITE,
       END = 255 };

/* The played audio (ADR 0015): the audio interface plays an accepted buffer later, from memory that an audio task
   can write after the buffer was accepted. With PORT_ORACLE_AV_PLAYED the journal keeps the memory of every AI
   buffer and audio output range: after each RSP audio task, AUDIO_TASK (the task's ordinal), then for each watched
   range that changed since the previous task, AUDIO_WRITE with its bytes before and after. The check
   (native_played.py) rolls each accepted buffer forward or back to the audio task count of each span that the
   original played. A write by the CPU between two tasks counts as a write of the next task. */
enum { WATCHED_RANGES = 8 };
static int played;
static unsigned audioTasks;
static struct {
    unsigned lo, hi; /* physical addresses */
    u8 *known;       /* the bytes after the last audio task, or when the range was added */
} watched[WATCHED_RANGES];
static unsigned watchedCount;

static void writeAll(const void *bytes, unsigned length) {
    const u8 *p = bytes;
    while (length) {
        int n = host_fileWrite(fd, p, length);
        if (n <= 0)
            port_fatal("AV output write failed");
        p += n;
        length -= (unsigned)n;
    }
}

void port_avOpen(void) {
    const char *path = host_getenv("PORT_ORACLE_AV_OUT");
    if (path != NULL) {
        fd = host_fileOpen(path, 1);
        if (fd < 0)
            port_fatal("cannot open AV output %s", path);
        /* A development replay writes another magic, so that
           the strict comparison refuses its journal. */
        writeAll(port_devReplay() ? "NVD1" : "NVO1", 4);
        const char *flag = host_getenv("PORT_ORACLE_AV_PLAYED");
        played = flag != NULL && flag[0] == '1';
    }
}

/* The VI clocks the slot; the comparator also verifies its physical address. */
static void record(unsigned kind, unsigned arg, unsigned addr, unsigned a, unsigned b, unsigned size) {
    unsigned words[] = {kind, count++, port_oracleFrameCount(), arg, addr, a, b, size};
    unsigned i;
    for (i = 0; i < sizeof(words) / sizeof(words[0]); i++)
        words[i] = __builtin_bswap32(words[i]);
    writeAll(words, sizeof(words));
}

static void halfwords(const u16 *p, unsigned countWords) {
    port_staleSuspend(); /* the output reads the framebuffers: not a game read */
    u16 out[1024];
    while (countWords) {
        unsigned i, n = countWords > 1024 ? 1024 : countWords;
        for (i = 0; i < n; i++)
            out[i] = __builtin_bswap16(p[i]);
        writeAll(out, n * 2);
        countWords -= n;
        p += n;
    }
    port_staleResume();
}

static unsigned surfaceSize(void) {
    if (gScreenWidth <= 0 || gScreenWidth > 1024 || gScreenHeight <= 0 || gScreenHeight > 1024)
        port_fatal("AV output invalid surface size %dx%d", gScreenWidth, gScreenHeight);
    return (unsigned)gScreenWidth * gScreenHeight;
}

void __wrap_game_clearBss(void) {
    __real_game_clearBss();
    if (fd >= 0)
        record(READY, 0, 0, 0, 0, 0);
}

void __wrap_osViSetMode(OSViMode *mode) {
    __real_osViSetMode(mode);
    if (fd >= 0) {
        if (!port_avPackedScanout(mode, gScreenWidth))
            port_fatal("AV output unsupported VI mode: control %08x, width %u, field origins %u/%u",
                       mode->comRegs.ctrl, mode->comRegs.width, mode->fldRegs[0].origin, mode->fldRegs[1].origin);
        record(MODE, mode->comRegs.hStart, 0, mode->comRegs.width, 0, 0);
        modeConfigured = 1;
    }
}

void __wrap_osViBlack(u8 value) {
    __real_osViBlack(value);
    if (fd >= 0)
        record(BLACK, value != 0, 0, 0, 0, 0);
}

void __wrap_osViSwapBuffer(void *address) {
    if (fd >= 0) {
        unsigned slot = address == gFramebuffers[0] ? 0 : 1;
        unsigned size = surfaceSize();
        if (address == NULL || address != gFramebuffers[slot])
            port_fatal("AV output invalid swap address");
        record(SWAP, slot, (unsigned)(uintptr_t)address, gScreenWidth, gScreenHeight, size * 4);
        halfwords(gFramebuffers[0], size);
        halfwords(gFramebuffers[1], size);
    }
    __real_osViSwapBuffer(address);
}

static void recordSurfacePair(unsigned kind, unsigned arg) {
    unsigned size = surfaceSize();
    record(kind, arg, 0, gScreenWidth, gScreenHeight, size * 4);
    halfwords(gFramebuffers[0], size);
    halfwords(gFramebuffers[1], size);
}

void __wrap_port_postEvent(OSEvent event) {
#ifdef PORT_READ_PROBES
    void probeCompletion(void);
    if (event == OS_EVENT_DP) probeCompletion();
#endif
    if (event == OS_EVENT_DP && fd >= 0) {
        /* In a development replay, the argument holds the framebuffer marks. */
        DevReplay *dev = port_devReplay();
        recordSurfacePair(GFX_DONE, dev ? dev->slotMarks : 0);
        graphicsDone++;
    }
    __real_port_postEvent(event);
}

void __wrap_boot_clearFramebuffers(s32 r, s32 g, s32 b) {
    /* The CPU fills both framebuffers: no marked draw is left in them. */
    if (port_devReplay())
        port_devClear(port_devReplay(), 3);
    /* And no stale picture memory: the fill writes every pixel of both. */
    port_staleSuspend();
    port_staleWritten(gFramebuffers[0], (unsigned)gScreenWidth * (unsigned)gScreenHeight * 2);
    port_staleWritten(gFramebuffers[1], (unsigned)gScreenWidth * (unsigned)gScreenHeight * 2);
    port_staleResume();
    if (fd >= 0 && modeConfigured)
        recordSurfacePair(CLEAR_BEGIN, 0);
    __real_boot_clearFramebuffers(r, g, b);
    if (fd >= 0 && modeConfigured)
        recordSurfacePair(CLEAR_END, 0);
}

/* Watch [address, address + bytes) of the N64's RAM (a physical address, or its KSEG0 or KSEG1 alias): merge it with
   the ranges that it touches. A new part starts with the memory now, the parts already watched keep their last
   bytes. */
static void watch(unsigned address, unsigned bytes) {
    unsigned lo = address & 0x1fffffff, hi = lo + bytes, i, n = 0;
    u8 *known;
    if (hi > PORT_RAM_SIZE || hi < lo)
        port_fatal("AV played audio: range %08x of %u bytes is not in RAM", address, bytes);
    for (i = 0; i < watchedCount; i++) {
        if (watched[i].lo <= hi && lo <= watched[i].hi) {
            lo = watched[i].lo < lo ? watched[i].lo : lo;
            hi = watched[i].hi > hi ? watched[i].hi : hi;
        }
    }
    known = malloc(hi - lo);
    if (known == NULL)
        port_fatal("AV played audio: out of memory");
    port_staleSuspend(); /* the journal reads the buffers: not a game read */
    memcpy(known, (const void *)port_hostPtr(PORT_RAM_BASE + lo), hi - lo);
    port_staleResume();
    for (i = 0; i < watchedCount; i++) {
        if (watched[i].lo <= hi && lo <= watched[i].hi) {
            memcpy(known + (watched[i].lo - lo), watched[i].known, watched[i].hi - watched[i].lo);
            free(watched[i].known);
        } else {
            watched[n++] = watched[i];
        }
    }
    if (n == WATCHED_RANGES)
        port_fatal("AV played audio: more than %u AI buffer ranges", WATCHED_RANGES);
    watched[n].lo = lo;
    watched[n].hi = hi;
    watched[n].known = known;
    watchedCount = n + 1;
}

/* os.c: the output range of an audio dispatch, before its task runs. */
void port_avAudioOutput(const void *output, unsigned bytes) {
    if (fd >= 0 && played && bytes)
        watch((unsigned)(uintptr_t)output, bytes);
}

/* sp.c: an RSP audio task has run. */
void port_avAudioTaskDone(void) {
    unsigned i;
    if (fd < 0 || !played)
        return;
    record(AUDIO_TASK, ++audioTasks, 0, 0, 0, 0);
    port_staleSuspend();
    for (i = 0; i < watchedCount; i++) {
        const u8 *now = (const u8 *)port_hostPtr(PORT_RAM_BASE + watched[i].lo);
        u8 *known = watched[i].known;
        unsigned size = watched[i].hi - watched[i].lo, first = 0, end = size;
        while (first < size && now[first] == known[first])
            first++;
        if (first == size)
            continue;
        while (now[end - 1] == known[end - 1])
            end--;
        first &= ~3u; /* whole stereo pairs: the ranges are word aligned */
        end = (end + 3) & ~3u;
        if (end > size)
            end = size;
        record(AUDIO_WRITE, audioTasks, watched[i].lo + first, 0, 0, 2 * (end - first));
        writeAll(known + first, end - first);
        writeAll(now + first, end - first);
        memcpy(known + first, now + first, end - first);
    }
    port_staleResume();
}

s32 __wrap_osAiSetNextBuffer(void *buffer, u32 bytes) {
    s32 rc = __real_osAiSetNextBuffer(buffer, bytes);
#ifdef PORT_READ_PROBES
    void probeAudio(const void *, unsigned);
    if (rc == 0) probeAudio(buffer, bytes);
#endif
    if (fd >= 0 && rc == 0) {
        unsigned rate = VI_NTSC_CLOCK / (1u + IO_READ(AI_DACRATE_REG));
        if (!bytes || bytes > 0x40000 || (bytes & 7))
            port_fatal("AV output invalid AI buffer of %u bytes", (unsigned)bytes);
        if (played)
            watch((unsigned)(uintptr_t)buffer, bytes);
        record(AI, port_audioDispatchOrdinal(), (unsigned)(uintptr_t)buffer, rate, 2, bytes);
        /* The audio task saves guest-order bytes directly to its DMA buffer. */
        port_staleSuspend();
        writeAll(buffer, bytes);
        port_staleResume();
    }
    return rc;
}

void port_avState(void) {
    if (fd >= 0)
        record(STATE, 0, 0, 0, 0, 0);
}

unsigned port_avGraphicsDone(void) {
    return graphicsDone;
}

void port_avClose(void) {
    if (fd >= 0) {
        /* The final STATE can arrive while its submitted graphics work is
           pending. Complete it and let the scheduler send its swap request. */
        while (port_rspPending())
            port_rspFinish();
        const char *tail = host_getenv("PORT_ORACLE_FINAL_VI");
        unsigned fields = tail != NULL ? port_parseUnsigned(tail) : 0;
        while (fields-- > 0)
            port_replayFinalVi();
        /* A comparison that ends inside a capture: the native drains at the cut until it has
           completed the graphics tasks that the reference clock completes before its last field (os.c,
           port_drainGraphics). The drain runs retraces, so it comes after the final fields. The journal holds no
           VI, so a completion keeps its place among the display operations. DRAIN marks where the drain starts:
           the check compares no audio buffer after it. Without a drain the journal has no DRAIN. */
        const char *drain = host_getenv("PORT_ORACLE_FINAL_GFX");
        unsigned target = drain != NULL ? port_parseUnsigned(drain) : 0;
        if (graphicsDone < target) {
            record(DRAIN, target, 0, graphicsDone, 0, 0);
            port_drainGraphics(target);
        }
        record(END, 0, 0, 0, 0, 0);
        host_fileClose(fd);
        fd = -1;
    }
}
