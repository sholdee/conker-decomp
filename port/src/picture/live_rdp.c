/* The in-process renderer and the pipe use little-endian host words.
   The renderer owns its render targets. The task inputs are private copies.
   See docs/rt64.md for the GBI1 layout. */
#include "port/memory.h"
#include "live_rdp.h"
#include "../../rt64/side_list.h"
#include "picture_assets.h"
#include "picture_texture.h"
#include "port/host.h"
#ifdef PORT_WIDE_VIEWS
#include "widescreen_views.h"
#endif
#include <string.h>
#include <stdint.h>
#ifdef PORT_RT64_INPROC
#include "../../rt64/inproc.h"
#ifdef PORT_RT64_FEATURES
#include "play_side.h"
#include "play_slides.h"
#include "play_groups.h"
static int cpuSurface;
#endif
#include "avout.h"

static int inProcess;
static OSViMode vi;
static u16 *baseline[2];
static int target[2];
/* RT64 keeps its own copy of each screen surface, and a load from one reads that copy (liveLoadTile). The CPU can
   change gZBuffer and gScreenCopy between two tasks, so that the copy is old: the pause blur (screen_blurImage)
   changes gZBuffer after the GPU copied the last picture into it. From such a change until a task draws into the
   surface again, a load from it reads the software's bytes, copied into the payload once in each task. They are
   1x pictures (ADR 0020). The framebuffers take a CPU change at the swap (scanout in inproc.cpp), and at the
   start of a task that draws into them (port_liveTaskStart, below). */
static int cpuChanged[2];
static u32 cpuCopy[2];
/* Whether the last texture load read such a software copy, and whether the current color image is a framebuffer. */
static int cpuLoad, screenTarget;
/* RT64 keeps its own picture in each framebuffer. Its copy of the bytes is the software result of the last task that
   drew there (baseline). The CPU can write a framebuffer before a task draws into it, for example a fill at a level
   change. The task then leaves the pixels that it does not draw, such as the columns outside the scissor, and RT64
   would keep its old pixels there. So each task starts with a comparison: a framebuffer that differs from its
   baseline goes to RT64 as it was before the task, if the task draws into it (conker_gpu_write). */
static u16 *before[2];
static int written[2];

/* need_only.h */
void port_needTaken(unsigned slot, u16 *copy, unsigned pixels);
int port_needPicture(unsigned slot, const u16 *copy, u16 *now, unsigned pixels, int shown);
int port_needUnseen(void);

int port_liveInProcess(void) {
    return port_liveRDP() && inProcess;
}

void port_liveMode(const OSViMode *mode) {
    vi = *mode;
}
#else
enum { inProcess = 0 };
#endif
#ifdef PORT_RT64_COMPARE
#include "stale.h"
#endif

extern u16 *gFramebuffers[2], *gZBuffer, *gScreenCopy;
extern s32 gScreenWidth, gScreenHeight;
extern u8 gFrontEndState;
extern s32 level;
#ifdef PORT_RT64_COMPARE
unsigned port_oracleFrameCount(void) __attribute__((weak));
#endif

enum { SLOT = 0x100000, SCRATCH = 0x500000, RAM = 0x800000, MAX_WORDS = 0x80000 };
static int fd = -2;
static u32 *commands, count, uploaded;
#ifdef PORT_WIDE_CAPACITY_TEST
unsigned wide_uploaded(void) { return uploaded; }
#endif
#ifdef PORT_RT64_FEATURES
u32 port_liveIndex(void) {
    return count / 2;
}
#endif
static u8 *textures;
#ifdef PORT_RT64_LIVE
enum { LIST = 0x450000, GBI1 = 0x31494247 };
static int gbi;
static u32 initialData;

int port_liveGBI(void) {
    return port_liveRDP() && gbi;
}
#endif
/* The images that are not screen-sized. Slot 0 is the shadow image (gShadowTex, one static buffer). Slot 1 + i is
   the z row of camera i. camera_initViews allocates a new row for each camera at each level load, so a replay uses
   many row addresses in all, but never more than four at once (gScreenLayout < 4). A slot belongs to its camera,
   not to an address. A camera's new row takes the camera's slot, and RT64 draws over the old row there. From then
   on the old row is freed memory: it maps to no slot, and a texture loaded from that memory goes up from the CPU. */
enum { EXTRA = 5 };
static struct { u32 host, bytes; } extra[EXTRA];
#ifdef PORT_RT64_COMPARE
/* Frame flags of a compare packet (rt64compare.py, FLAGS). */
enum {
    CPU_SHOWN = 1,   /* The CPU changed the shown frame after the last task that drew it: lens, greyscale, mosaic. */
    CPU_SURFACE = 2, /* The CPU changed a framebuffer, the z-buffer or the screen copy between two tasks. */
    STOPPED = 4,     /* A software task stopped: the software frame can be incomplete. */
    DROPPED = 8      /* The load tile of a task had no GPU surface: RT64 did not draw that task. */
};
static int compare, comparePlay;
static const char *dropped;
static u32 flags, lastTask;
static u64 surfaceHash[4];
static int hashed;
#endif

#ifdef PORT_RT64_COMPARE
int port_liveCompare(void) {
    return port_liveRDP() && compare;
}

int port_liveComparePlay(void) {
    return comparePlay;
}
#endif

int port_liveRDP(void) {
    if (fd == -2) {
        const char *env = host_getenv("PORT_LIVE_RDP_FD");
#ifdef PORT_RT64_PLAY
        /* Only conker-rt64 can send play packets during a replay. All PORT_LIVE_ options stay hidden. */
        if (host_getenv("PORT_ORACLE_REPLAY") && !host_getenv("PORT_ORACLE_AV_OUT"))
            env = host_getenv("PORT_RT64_REPLAY_FD");
#endif
#ifdef PORT_RT64_COMPARE
        /* host_getenv hides the PORT_LIVE_ names in replays, so the comparison has its own name. */
        if (host_getenv("PORT_RT64_COMPARE_FD")) {
            env = host_getenv("PORT_RT64_COMPARE_FD");
            compare = 1;
            comparePlay = host_getenv("PORT_RT64_COMPARE_PLAY") != NULL;
        }
#endif
#ifdef PORT_RT64_LIVE
        /* The launcher can request the old wire format with FD:rdp. */
        const char *suffix = env ? strchr(env, ':') : NULL;
        if (suffix && strcmp(suffix, ":rdp")) port_fatal("unknown RT64 feed %s", suffix);
        gbi = !suffix;
#endif
        fd = env ? (int)port_parseUnsigned(env) : -1;
#ifdef PORT_RT64_INPROC
        inProcess = !host_getenv("PORT_RT64_COMPARE_FD");
        if (inProcess) {
            gbi = 1;
            compare = host_getenv("PORT_ORACLE_REPLAY") != NULL;
            comparePlay = compare;
        }
#endif
        if (inProcess || fd >= 0) {
            commands = host_bufAlloc(MAX_WORDS * sizeof(*commands));
            textures = host_bufAlloc(RAM - SCRATCH);
        }
    }
    return inProcess || fd >= 0;
}

static void sendAll(int output, const void *src, unsigned bytes) {
    const u8 *p = src;
    while (bytes) {
        int n = host_fileWrite(output, p, bytes);
        if (n <= 0) port_fatal("live video pipe closed");
        p += n;
        bytes -= (unsigned)n;
    }
}

void port_liveWords(const u32 *words, unsigned n) {
#ifdef PORT_RT64_LIVE
    if (gbi && n > (SCRATCH - LIST) / 4 - count) liveError("live RT64 display list limit");
#endif
    if (n > MAX_WORDS - count) liveError("live RT64 command limit");
    memcpy(commands + count, words, n * 4);
    count += n;
}

void port_livePair(u32 w0, u32 w1) {
    u32 words[] = {w0, w1};
    port_liveWords(words, 2);
}

#ifdef PORT_RT64_LIVE
/* Like the texture uploads, these bytes cross in console order. The receiver reverses each word. */
static u32 appendBytes(const u8 *src, u32 bytes, unsigned byteXor) {
    if (bytes > RAM - SCRATCH - uploaded) liveError("live RT64 task payload limit");
    u32 address = SCRATCH + uploaded;
    for (u32 i = 0; i < bytes; i++) textures[uploaded + i] = src[i ^ byteXor];
    uploaded += bytes;
    return address;
}

void port_liveUcode(const u64 *text, const u64 *data, u32 size, u32 load) {
    /* cutscene_loadMicrocodes stores text followed by data in one 0x496-word buffer. */
    u32 length = (u32)((uintptr_t)data - (uintptr_t)text);
    if (!length || (length & 7) || length > 0x496 * 8 - 0x800 || size != 0x800)
        liveError("live RT64 microcode extent %x + %x", length, size);
    u32 address = appendBytes((const u8 *)text, length + size, 0);
    if (load) {
        port_livePair((u32)G_RDPHALF_1 << 24, address + length);
        port_livePair(load, address);
    } else {
        initialData = address + length;
    }
}

void port_liveGeometry(u32 w0, u32 address, unsigned bytes, unsigned readable) {
    const u8 *src = (const u8 *)port_hostPtr(address);
    u8 padded[256];
    if (readable < bytes) {
        if (bytes > sizeof(padded)) liveError("live RT64 light move part of %u bytes", bytes);
        memset(padded, 0, sizeof(padded));
        memcpy(padded, src, readable);
        src = padded;
    }
    u32 dest = SCRATCH + uploaded;
    if (w0 >> 24 == G_MTX) {
        appendBytes(src, bytes, 3);
    } else if (w0 >> 24 == G_VTX) {
        for (unsigned i = 0; i < bytes; i += 16) {
            appendBytes(src + i, 12, 1);
            appendBytes(src + i + 12, 4, 0);
        }
    } else {
        /* MOVEMEM: viewport halves, light positions after byte 31, otherwise bytes (including normals). */
        unsigned index = w0 & 255, offset = ((w0 >> 8) & 255) * 8;
        for (unsigned i = 0; i < bytes; i += 8)
            appendBytes(src + i, 8, index == 8 || (index == 10 && (offset + i) % 48 >= 32));
    }
    port_livePair(w0, dest);
}
#endif

static u32 screenBytes(void) {
    if (gScreenWidth <= 0 || gScreenWidth > 1024 || gScreenHeight <= 0 || gScreenHeight > 512)
        return 0;
    return (u32)gScreenWidth * (u32)gScreenHeight * 2;
}

#ifdef PORT_RT64_INPROC
static const u16 *changeable(unsigned i) {
    return i ? gScreenCopy : gZBuffer;
}

/* The address of a texture load from a screen surface: RT64's surface, or the software's bytes after a CPU change. */
u32 port_liveLoadAddress(u32 host, u32 address) {
    u32 bytes = screenBytes();
    cpuLoad = 0;
    for (unsigned i = 0; i < 2 && address; i++) {
        u32 base = (u32)(uintptr_t)changeable(i), offset = host - base;
        if (!cpuChanged[i] || !base || offset >= bytes) continue;
        if (!cpuCopy[i]) {
            /* A load can end PORT_TEXTURE_PAST_BYTES past the surface (liveLoadTile). */
            u32 rounded = (bytes + PORT_TEXTURE_PAST_BYTES + 7) & ~7u;
            if (rounded > RAM - SCRATCH - uploaded) liveError("live RT64 texture upload limit");
            const u8 *src = (const u8 *)port_hostPtr(base);
            for (u32 j = 0; j < bytes; j++) textures[uploaded + j] = src[j ^ PORT_TEXTURE_NATIVE16];
            memset(textures + uploaded + bytes, 0, rounded - bytes);
            cpuCopy[i] = SCRATCH + uploaded;
            uploaded += rounded;
        }
        cpuLoad = 1;
        return cpuCopy[i] + offset;
    }
    return address;
}

#ifdef PORT_WIDE_VIEWS
/* Wide play. The software draws the wide camera into the original 292 columns (ADR 0024), so its copy of a
   screen surface holds the whole wide picture, narrowed by the wide factor. RT64 stretches a rectangle to
   the whole width only for its own copy of a surface (a tile copy), and would put the software's copy into
   the 4:3 middle. So each texture rectangle onto the screen that reads the software's copy goes to RT64
   stretched (wide_hudResolve). The rectangle keeps the game's words. Its black edge columns land on the
   black edges of the wide picture, and the four blur passes darken the next four columns as at 4:3. */
static u32 *stretched;
static unsigned stretchCount, stretchCapacity;

void port_liveRect(void) {
    if (!cpuLoad || !screenTarget || !wide_enabled()) return;
    if (stretchCount == stretchCapacity) {
        stretchCapacity = stretchCapacity ? stretchCapacity * 2 : 64;
        stretched = host_bufResize(stretched, stretchCapacity * sizeof(*stretched));
    }
    stretched[stretchCount++] = count / 2;
}

const u32 *port_liveStretched(unsigned *n) {
    *n = stretchCount;
    return stretched;
}
#endif
#endif

u32 port_liveSurface(u32 host, u32 bytes) {
    u32 screens[] = {(u32)(uintptr_t)gFramebuffers[0], (u32)(uintptr_t)gFramebuffers[1], (u32)(uintptr_t)gZBuffer};
    u32 size = screenBytes();
    u32 offsetCopy = host - (u32)(uintptr_t)gScreenCopy;
    if (gScreenCopy && size <= SLOT - 0x1000 && offsetCopy < size && bytes <= size - offsetCopy)
        return 0x1000 + offsetCopy;
    for (unsigned i = 0; i < 3; i++) {
        u32 offset = host - screens[i];
        if (screens[i] && offset < size && bytes <= size - offset)
            return (i + 1) * SLOT + offset;
    }
    for (unsigned i = 0; i < EXTRA; i++) {
        u32 offset = host - extra[i].host;
        if (extra[i].host && offset < extra[i].bytes && bytes <= extra[i].bytes - offset) {
#ifdef PORT_RT64_LIVE
            if (i && extra[i].host != (u32)(uintptr_t)port_pictureRowBuffer((int)i - 1)) continue;
#endif
            return LIVE_SHADOW + i * 0x10000 + offset;
        }
    }
    return 0;
}

#ifdef PORT_RT64_INPROC
void port_liveTaskStart(void) {
    u32 bytes = screenBytes();
    if (!inProcess || !bytes || !port_liveRDP()) return;
    for (unsigned i = 0; i < 2; i++) {
        written[i] = 0;
        if (!baseline[i] || !gFramebuffers[i]) continue;
        if (!before[i]) before[i] = host_bufAlloc(SLOT);
        memcpy(before[i], gFramebuffers[i], bytes);
        written[i] = port_needPicture(i, baseline[i], before[i], bytes / 2, 0);
    }
}
#endif

void port_liveTarget(u32 host, u32 bytes, int shadow) {
#ifdef PORT_RT64_INPROC
    for (unsigned i = 0; i < 2; i++) {
        if (host && host == (u32)(uintptr_t)gFramebuffers[i]) target[i] = 1;
        /* RT64 draws into its copy from here on. Only a color image clears the change. A depth image of gZBuffer
           does not: no task of the game loads a changed gZBuffer, draws depth into it and loads it again. */
        if (host && host == (u32)(uintptr_t)changeable(i)) cpuChanged[i] = 0, cpuCopy[i] = 0;
    }
    screenTarget = host && (host == (u32)(uintptr_t)gFramebuffers[0] || host == (u32)(uintptr_t)gFramebuffers[1]);
#endif
    if (port_liveSurface(host, bytes)) return;
    if (!host || !bytes || bytes > 0x10000) liveError("live RT64 image %08x extent %u", host, bytes);
    unsigned i = shadow ? 0 : 1;
    if (!shadow) {
#ifdef PORT_RT64_LIVE
        unsigned cameras = 0;
        for (; i < EXTRA; i++) {
            u16 *row = port_pictureRowBuffer((int)i - 1);
            if (host == (u32)(uintptr_t)row) break;
            cameras += row != NULL;
        }
        if (i == EXTRA)
            liveError("live RT64 extra image %08x (%u bytes) is not the shadow image or the z row of one of the "
                       "%u cameras", host, bytes, cameras);
#else
        while (i < EXTRA && extra[i].host && extra[i].host != host) i++;
        if (i == EXTRA) liveError("live RT64 extra image %08x", host);
#endif
    }
    extra[i].host = host;
    extra[i].bytes = bytes;
}

void port_liveTexture(u32 image, u32 host, u32 bytes, unsigned byteXor) {
    u32 address = port_liveSurface(host, bytes);
#ifdef PORT_RT64_INPROC
    address = port_liveLoadAddress(host, address);
#endif
    if (!address) {
        u32 rounded = (bytes + 7) & ~7u;
        if (rounded > RAM - SCRATCH - uploaded) liveError("live RT64 texture upload limit");
        address = SCRATCH + uploaded;
        for (u32 i = 0; i < bytes; i++) textures[uploaded + i] = ((const u8 *)port_hostPtr(host))[i ^ byteXor];
        memset(textures + uploaded + bytes, 0, rounded - bytes);
        uploaded += rounded;
#ifdef PORT_RT64_FEATURES
        port_slideImage(port_liveIndex(), host);
#endif
    }
    port_livePair(image, address);
}

void port_liveTask(u32 number) {
#ifdef PORT_RT64_COMPARE
    /* A dropped task goes to RT64 as a full sync alone, so that the task numbers stay in step. */
    if (compare && dropped) {
        port_log("rt64 compare: task %u (STATE %u): RDP words dropped (%s)", number,
                 port_oracleFrameCount ? port_oracleFrameCount() : 0, dropped);
        count = uploaded = 0;
        flags |= DROPPED;
        dropped = NULL;
    }
    lastTask = number;
#endif
    if (count < 2 || commands[count-2] >> 24 != G_RDPFULLSYNC) port_livePair(0xe9000000, 0);
    u32 header[] = {0x31504452, number, count, uploaded, (u32)level, gFrontEndState};
#ifdef PORT_RT64_LIVE
    if (gbi) {
        port_livePair((u32)G_ENDDL << 24, 0);
        header[0] = GBI1;
        header[2] = count;
        header[4] = LIST;
        header[5] = initialData;
        initialData = 0;
    }
#endif
#ifdef PORT_RT64_INPROC
    if (inProcess) {
        /* Take the software result before the scheduler can run a CPU effect. Leave the
           other slot alone even when another task starts before the next retrace. */
        const u16 *colors[2] = {NULL, NULL};
        u32 bytes = screenBytes();
        for (unsigned i = 0; i < 2; i++) {
            if (!target[i]) continue;
            if (written[i]) conker_gpu_write((i + 1) * SLOT, before[i], bytes / 2);
            if (!baseline[i]) baseline[i] = host_bufAlloc(SLOT);
            memcpy(baseline[i], gFramebuffers[i], bytes);
            port_needTaken(i, baseline[i], bytes / 2);
            colors[i] = baseline[i];
            target[i] = 0;
        }
        written[0] = written[1] = 0;
        const ConkerSideList *side = NULL;
#ifdef PORT_RT64_FEATURES
        ConkerSideList *frozen = port_sideFreeze(number, commands, count / 2);
        if (frozen) port_groupsTask(frozen, commands, count / 2, textures, uploaded,
                                   port_liveSurface(frozen->submission.target, bytes), cpuSurface);
        side = frozen;
#endif
        conker_gpu_task(header, commands, textures, colors, bytes / 2, side);
    } else
#endif
    {
        sendAll(fd, header, sizeof(header));
        sendAll(fd, commands, count * 4);
        sendAll(fd, textures, uploaded);
    }
    count = uploaded = 0;
#ifdef PORT_RT64_INPROC
    cpuCopy[0] = cpuCopy[1] = 0;
    cpuLoad = screenTarget = 0;
#ifdef PORT_WIDE_VIEWS
    stretchCount = 0;
#endif
#endif
}

#ifdef PORT_RT64_COMPARE
void port_liveDrop(const char *reason) {
    if (!dropped) dropped = reason;
}

static u64 hashSurface(const u16 *image, u32 bytes) {
    u64 hash = 14695981039346656037ull;
    const u32 *words = (const u32 *)image;
    for (u32 i = 0; image && i < bytes / 4; i++) hash = (hash ^ words[i]) * 1099511628211ull;
    return hash;
}

/* At the start and the end of each picture task. A change of a surface between the end of one task and the start
   of the next is a CPU write. */
void port_liveCompareTask(int end, int stopped) {
    const u16 *surfaces[] = {gFramebuffers[0], gFramebuffers[1], gZBuffer, gScreenCopy};
    u32 bytes = screenBytes();
    if (stopped && compare) flags |= STOPPED;
#ifdef PORT_RT64_FEATURES
    if (!end) cpuSurface = 0;
#ifdef PORT_RT64_INPROC
    if (!end) cpuSurface = port_needUnseen();
#endif
#endif
    unsigned first = 0;
#if defined(PORT_RT64_INPROC) && defined(PORT_RT64_FEATURES)
    /* Without the comparison and the groups, only gZBuffer and gScreenCopy matter (port_liveLoadAddress). */
    if (!compare && !port_groupsActive()) first = 2;
#endif
    for (unsigned i = first; i < 4; i++) {
        u64 hash = hashSurface(surfaces[i], bytes);
        if (!end && hashed && hash != surfaceHash[i]) {
            if (compare) flags |= CPU_SURFACE;
#ifdef PORT_RT64_FEATURES
            cpuSurface = 1;
#endif
#ifdef PORT_RT64_INPROC
            if (i >= 2) cpuChanged[i - 2] = 1;
#endif
        }
        surfaceHash[i] = hash;
    }
    hashed = 1;
}

/* Deliver every latched field in process. Record comparisons only on swaps and black transitions. */
static void presentFrame(u32 field, u32 host, int black) {
    static u32 shown, lastField;
    static int wasBlack = -1;
    static u16 *pixels;
    u32 bytes = screenBytes(), address = bytes ? port_liveSurface(host, bytes) : 0;
    if (address != SLOT && address != 2 * SLOT) return;
    int changed = host != shown || !!black != wasBlack;
    if (!changed && !inProcess) return;
    shown = host;
    wasBlack = !!black;
    if (!black) {
        if (!pixels) pixels = host_bufAlloc(1024 * 512 * 2);
        port_staleSuspend();
        memcpy(pixels, (const void *)port_hostPtr(host), bytes);
        port_staleResume();
        if (compare && changed) {
            unsigned slot = address == SLOT ? 0 : 1;
            u64 hash = hashSurface(pixels, bytes);
            if (hashed && hash != surfaceHash[slot]) flags |= CPU_SHOWN;
            surfaceHash[slot] = hash;
        }
    }
    u32 header[] = {0x31504d43, field, address, (u32)gScreenWidth, (u32)gScreenHeight, !!black,
                    port_oracleFrameCount ? port_oracleFrameCount() : 0, lastTask, flags, (u32)level,
                    gFrontEndState, field - lastField};
#ifdef PORT_RT64_INPROC
    if (inProcess) {
        const OSViCommonRegs *c = &vi.comRegs;
        const OSViFieldRegs *f = &vi.fldRegs[0];
        if (!port_avPackedScanout(&vi, gScreenWidth)) liveError("unsupported RT64 scanout");
        u32 regs[] = {c->ctrl, address + f->origin, c->width, f->vIntr, c->vCurrent,
                      c->burst, c->vSync, c->hSync, c->leap, black ? 0 : c->hStart,
                      f->vStart, f->vBurst, c->xScale, f->yScale};
        unsigned slot = address == SLOT ? 0 : 1;
        int cpu = !black && baseline[slot] && port_needPicture(slot, baseline[slot], pixels, bytes / 2, 1);
#ifdef PORT_RT64_FEATURES
        port_groupsShown(address, black, changed, port_groupsActive() && changed && cpu);
#else
        (void)cpu;
#endif
        conker_gpu_vi(regs, black ? NULL : pixels, changed ? header : NULL);
        if (!changed) return;
    } else
#endif
    {
        sendAll(fd, header, sizeof(header));
        if (!black) sendAll(fd, pixels, bytes);
    }
    flags = 0;
    lastField = field;
}
#endif

void port_liveVI(u32 field, u32 host, int black) {
    static int video = -2;
    if (video == -2) {
        const char *env = host_getenv("PORT_LIVE_VIDEO_FD");
        video = env ? (int)port_parseUnsigned(env) : -1;
    }
    if (video >= 0 && host && screenBytes() &&
        (host == (u32)(uintptr_t)gFramebuffers[0] || host == (u32)(uintptr_t)gFramebuffers[1])) {
        u32 header[] = {0x31574653, field, (u32)gScreenWidth, (u32)gScreenHeight, !!black};
        sendAll(video, header, sizeof(header));
        if (!black) sendAll(video, (const void *)port_hostPtr(host), screenBytes());
    }
    if (!port_liveRDP() || !screenBytes()) return;
#ifdef PORT_RT64_COMPARE
    if (compare || inProcess) {
        presentFrame(field, host, black);
        return;
    }
#endif
    u32 address = port_liveSurface(host, screenBytes());
    if (address != SLOT && address != 2 * SLOT) return;
    u32 header[] = {0x31304956, field, address, (u32)gScreenWidth, (u32)gScreenHeight, !!black};
    sendAll(fd, header, sizeof(header));
}
