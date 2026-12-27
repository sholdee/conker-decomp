/*
 * The trap of stale picture memory. See stale.h. It uses POSIX and no game header, as
 * host.c does.
 *
 * Linux, i386 and x86-64: mprotect makes each host page that holds stale memory inaccessible. host.c's SIGSEGV handler
 * calls port_staleFault first. The fault gives the address and, in the page-fault error code (REG_ERR), whether
 * the access was a write; stale_fault decodes the instruction's memory operand, finds its start from the saved
 * registers, and decides (stale.c). Then the
 * handler opens the page and sets the trap flag, and the SIGTRAP after the instruction closes the page again.
 * The host threads run one at a time (host.c), so no other thread sees the open page. The 64-bit build decodes
 * x86-64 (stale_fault64): 16 registers, RIP-relative operands, and the VEX and EVEX forms of the C library's
 * string functions, whose AVX-512 mask registers it reads from the signal frame's XSAVE area.
 *
 * Windows has its own form, staletrap_win32.c: VirtualProtect and a vectored exception handler (the record gives
 * the address and the write flag, and the context's EFlags the trap flag). macOS gives SIGBUS for a protected page,
 * and its pages are 16 KiB on Apple silicon (an x86 process under Rosetta still has 4 KiB); the address comes from
 * si_addr and the write flag from the thread state's exception state. macOS is not done.
 */
#define _GNU_SOURCE
#include "stale.h"
#include "port/host.h"
#include "port/memory.h"

#if defined(__x86_64__)
#include <cpuid.h>
#endif
#include <execinfo.h>
#include <inttypes.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <ucontext.h>
#include <unistd.h>

unsigned port_oracleFrameCount(void) __attribute__((weak));

static Stale gMap;
static int gArmed, gTried;
static unsigned gSuspend;
static uint32_t gPageSize;
static uint8_t *gClosed;   /* one entry for each host page: 1 while the page is protected */
static uint32_t gOpen[4];  /* the pages that the current step opened */
static unsigned gOpenCount;
#if defined(__x86_64__)
static uint32_t gOpmaskAt; /* the offset of k0 in the XSAVE area of a signal frame, or 0 */
#endif

static uint32_t pages(void) {
    return gMap.size / gPageSize;
}

static void protect(uint32_t page, int closed) {
    if (gClosed[page] == closed) return;
    void *at = port_hostPtr(gMap.base + page * gPageSize);
    if (mprotect(at, gPageSize, closed ? PROT_NONE : PROT_READ | PROT_WRITE) != 0) {
        port_fatal("stale picture memory: mprotect of 0x%08X failed", (unsigned)(gMap.base + page * gPageSize));
    }
    gClosed[page] = (uint8_t)closed;
}

/* Closes each page that holds stale memory, and opens the others. */
static void syncPages(void) {
    for (uint32_t page = 0; page < pages(); page++) {
        protect(page, stale_pages(&gMap, gMap.base + page * gPageSize, gPageSize));
    }
}

static void onStep(int sig, siginfo_t *info, void *context) {
    ucontext_t *uc = context;
    (void)sig;
    (void)info;
    if (gOpenCount == 0) {
        port_fatal("stale picture memory: a trace trap outside the trap's step");
    }
    uc->uc_mcontext.gregs[REG_EFL] &= ~0x100;
    for (unsigned i = 0; i < gOpenCount; i++) {
        uint32_t page = gOpen[i];
        protect(page, gArmed && !gSuspend && stale_pages(&gMap, gMap.base + page * gPageSize, gPageSize));
    }
    gOpenCount = 0;
}

Stale *port_staleArm(void) {
    if (gArmed || gTried) return gArmed ? &gMap : NULL;
    gTried = 1;
    const char *picture = host_getenv("PORT_PICTURE");
    if (host_getenv("PORT_ORACLE_REPLAY") == NULL || picture == NULL || strcmp(picture, "1") != 0) return NULL;
#if !defined(__i386__) && !defined(__x86_64__)
    /* port_staleFault decodes i386 and x86-64 instructions only (stale.c). Every arm path stops here: a stopped
       picture task, a lost noise or carry word, and a draw that reads the carried memory colour (picture.c). */
    port_fatal("stale picture memory: the trap must arm (a picture task stopped, a draw lost "
               "the noise or carry word, or a draw reads the carried memory colour), and the trap runs on Linux "
               "i386 and x86-64 only");
#endif
#if defined(__x86_64__)
    {
        /* CPUID leaf 0xD, sub-leaf 5: the size and offset of the AVX-512 mask registers in a standard XSAVE area,
           the form of a signal frame */
        unsigned eax = 0, ebx = 0, ecx = 0, edx = 0;
        if (__get_cpuid_count(0xd, 5, &eax, &ebx, &ecx, &edx) && eax == 64 && ebx >= 576) gOpmaskAt = ebx;
    }
#endif
    long page = sysconf(_SC_PAGESIZE);
    if (page <= 0 || page % STALE_PAGE != 0 || PORT_RAM_SIZE % page != 0) {
        port_fatal("stale picture memory: host page size %ld", page);
    }
    gPageSize = (uint32_t)page;
    enum { RECORDS = 65535 };
    stale_init(&gMap, PORT_RAM_BASE, PORT_RAM_SIZE, host_bufAlloc(PORT_RAM_SIZE * 2),
               host_bufAlloc(PORT_RAM_SIZE / STALE_PAGE * 4), host_bufAlloc(RECORDS * sizeof(StaleStop)), RECORDS);
    gClosed = host_bufAlloc(PORT_RAM_SIZE / gPageSize);
    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_sigaction = onStep;
    sa.sa_flags = SA_SIGINFO;
    sigaction(SIGTRAP, &sa, NULL);
    gArmed = 1;
    port_log("stale picture memory: a picture task stopped; a read of the memory that it "
             "should have written stops the run");
    return &gMap;
}

Stale *port_staleMap(void) {
    return gArmed ? &gMap : NULL;
}

void port_staleSuspend(void) {
    if (!gArmed) return;
    if (gSuspend++ == 0) {
        for (uint32_t page = 0; page < pages(); page++) protect(page, 0);
    }
}

void port_staleResume(void) {
    if (!gArmed) return;
    /* The first stop arms the trap inside a picture task: then the count is 0 here. */
    if (gSuspend > 0 && --gSuspend > 0) return;
    syncPages();
}

/* 1 if a host pointer can be in the N64 RAM. At 64 bits a host buffer above 4 GB would alias the RAM in 32 bits. */
static int low(const void *p) {
    return port_inWindow(p);
}

void port_staleWritten(const void *addr, unsigned bytes) {
    if (gArmed && low(addr)) stale_clear(&gMap, (uint32_t)(uintptr_t)addr, bytes);
}

void port_staleCarried(const void *addr, unsigned bytes, const void *color, const void *depth) {
    uint32_t from[2], fromBytes[2] = {2, 2};
    unsigned count = 0;
    if (!gArmed || !low(addr)) return;
    if (color != NULL && low(color)) from[count++] = (uint32_t)(uintptr_t)color;
    if (depth != NULL && low(depth)) from[count++] = (uint32_t)(uintptr_t)depth;
    stale_carry(&gMap, (uint32_t)(uintptr_t)addr, bytes, from, fromBytes, count);
}

void port_staleRelease(void) {
    if (!gArmed) return;
    gArmed = 0;
    for (uint32_t page = 0; page < pages(); page++) protect(page, 0);
}

static void record(const StaleStop *s) {
    if (s->carry != NULL) {
        port_log("stale picture memory: picture task %u (in STATE %u) %s %s at 0x%08X (%08x %08x), mode %06x %08x, "
                 "combine %06x %08x; after it the carried memory colour is unknown, and a later two-cycle draw stored "
                 "this %s pixel at 0x%08X with it%s%s", (unsigned)s->task, (unsigned)s->state, s->carry, s->reason,
                 (unsigned)s->pc, (unsigned)s->w0, (unsigned)s->w1, (unsigned)s->modes[0], (unsigned)s->modes[1],
                 (unsigned)s->modes[2], (unsigned)s->modes[3], s->what, (unsigned)s->image, s->how ? ": " : "",
                 s->how ? s->how : "");
        return;
    }
    if (s->noise != NULL) {
        port_log("stale picture memory: picture task %u (in STATE %u) %s %s at 0x%08X (%08x %08x), mode %06x %08x, "
                 "combine %06x %08x; after it the noise generator word is unknown, and a later draw with noise dither "
                 "stored this %s pixel at 0x%08X with it%s%s", (unsigned)s->task, (unsigned)s->state, s->noise,
                 s->reason, (unsigned)s->pc, (unsigned)s->w0, (unsigned)s->w1, (unsigned)s->modes[0],
                 (unsigned)s->modes[1], (unsigned)s->modes[2], (unsigned)s->modes[3], s->what, (unsigned)s->image,
                 s->how ? ": " : "", s->how ? s->how : "");
        return;
    }
    port_log("stale picture memory: picture task %u (in STATE %u) stopped at %s at 0x%08X (%08x %08x), mode %06x "
             "%08x, combine %06x %08x; the rest of its display list should have written this %s at 0x%08X%s%s",
             (unsigned)s->task, (unsigned)s->state, s->reason, (unsigned)s->pc, (unsigned)s->w0, (unsigned)s->w1,
             (unsigned)s->modes[0], (unsigned)s->modes[1], (unsigned)s->modes[2], (unsigned)s->modes[3], s->what,
             (unsigned)s->image, s->how ? ": " : "", s->how ? s->how : "");
}

static unsigned stateCount(void) {
    return port_oracleFrameCount != NULL ? port_oracleFrameCount() : 0;
}

#if defined(__i386__) || defined(__x86_64__)
static void stop(const StaleStop *s, uint32_t address, uint32_t at, const StaleAccess *a, const uint8_t *code) {
    char bytes[64];
    unsigned state = stateCount();
    for (unsigned i = 0; i < 8; i++) snprintf(bytes + 3 * i, 4, " %02x", code[i]);
    port_log("stale picture memory: %s of %u bytes at 0x%08X (stale from 0x%08X), by the "
             "instruction at 0x%08" PRIXPTR " (%s), in STATE %u",
             a->kind == 0 ? "an access that the trap cannot place" :
             a->kind == STALE_MODIFY ? "a read-modify-write" : "a read",
             a->size, (unsigned)address, (unsigned)at, (uintptr_t)code, bytes + 1, state);
    record(s);
    {
        void *frames[24];
        int n = backtrace(frames, 24);
        frames[0] = (void *)code; /* the reading function first, then its callers */
        backtrace_symbols_fd(frames, n, 2);
    }
    if (s->carry != NULL) {
        port_fatal("stale picture memory: a read at 0x%08X in STATE %u of a pixel drawn with the unknown carried "
                   "memory colour after picture task %u (%s)", (unsigned)at, state, (unsigned)s->task, s->reason);
    }
    if (s->noise != NULL) {
        port_fatal("stale picture memory: a read at 0x%08X in STATE %u of a pixel drawn with the unknown noise "
                   "generator word after picture task %u (%s)", (unsigned)at, state, (unsigned)s->task, s->reason);
    }
    port_fatal("stale picture memory: a read at 0x%08X in STATE %u that picture task %u (%s) should have written",
               (unsigned)at, state, (unsigned)s->task, s->reason);
}
#endif

void port_staleLoad(uint32_t addr, uint32_t bytes, unsigned task, uint32_t pc, uint32_t w0, uint32_t w1) {
    uint32_t at;
    const StaleStop *s;
    if (!gArmed || (s = stale_find(&gMap, addr, bytes, &at)) == NULL) return;
    unsigned state = stateCount();
    port_log("stale picture memory: a texture load of %u bytes at 0x%08X (stale from "
             "0x%08X), by picture task %u at 0x%08X (%08x %08x), in STATE %u", (unsigned)bytes, (unsigned)addr,
             (unsigned)at, task, (unsigned)pc, (unsigned)w0, (unsigned)w1, state);
    record(s);
    if (s->carry != NULL) {
        port_fatal("stale picture memory: a texture load at 0x%08X in STATE %u of a pixel drawn with the unknown "
                   "carried memory colour after picture task %u (%s)", (unsigned)at, state, (unsigned)s->task,
                   s->reason);
    }
    if (s->noise != NULL) {
        port_fatal("stale picture memory: a texture load at 0x%08X in STATE %u of a pixel drawn with the unknown "
                   "noise generator word after picture task %u (%s)", (unsigned)at, state, (unsigned)s->task,
                   s->reason);
    }
    port_fatal("stale picture memory: a texture load at 0x%08X in STATE %u that picture task %u (%s) should have "
               "written", (unsigned)at, state, (unsigned)s->task, s->reason);
}

#if defined(__x86_64__)
/* The mask registers k0 to k7 at the fault, from the XSAVE area after the FXSAVE image of the signal frame; NULL if
   the frame does not hold them. A component that the header marks as in its first state is all zeros. */
static const uint64_t *opmasks(const ucontext_t *uc, uint64_t k[8]) {
    const uint8_t *fp = (const uint8_t *)uc->uc_mcontext.fpregs;
    uint32_t magic, size;
    uint64_t features, present;
    if (fp == NULL || gOpmaskAt == 0) return NULL;
    memcpy(&magic, fp + 464, 4); /* struct _fpx_sw_bytes, in the FXSAVE image's software bytes */
    memcpy(&features, fp + 472, 8);
    memcpy(&size, fp + 480, 4);
    if (magic != 0x46505853u || !(features >> 5 & 1) || size < gOpmaskAt + 64) return NULL;
    memcpy(&present, fp + 512, 8); /* the XSAVE header's XSTATE_BV */
    if (present >> 5 & 1) memcpy(k, fp + gOpmaskAt, 64);
    else memset(k, 0, 64);
    return k;
}

int port_staleFault(void *address, void *context) {
    ucontext_t *uc = context;
    uint32_t addr = (uint32_t)(uintptr_t)address, at;
    if (!gArmed || !port_inWindow(address) || addr - gMap.base >= gMap.size) return 0;
    uint32_t page = (addr - gMap.base) / gPageSize;
    if (!gClosed[page] || gOpenCount == sizeof(gOpen) / sizeof(gOpen[0])) return 0;
    greg_t *g = uc->uc_mcontext.gregs;
    const uint8_t *code = (const uint8_t *)(uintptr_t)g[REG_RIP];
    const uint64_t regs[16] = {
        (uint64_t)g[REG_RAX], (uint64_t)g[REG_RCX], (uint64_t)g[REG_RDX], (uint64_t)g[REG_RBX],
        (uint64_t)g[REG_RSP], (uint64_t)g[REG_RBP], (uint64_t)g[REG_RSI], (uint64_t)g[REG_RDI],
        (uint64_t)g[REG_R8],  (uint64_t)g[REG_R9],  (uint64_t)g[REG_R10], (uint64_t)g[REG_R11],
        (uint64_t)g[REG_R12], (uint64_t)g[REG_R13], (uint64_t)g[REG_R14], (uint64_t)g[REG_R15]};
    uint64_t k[8];
    StaleAccess a;
    const StaleStop *s = stale_fault64(&gMap, code, regs, opmasks(uc, k), addr, (g[REG_ERR] & 2) != 0, &a, &at);
    if (s != NULL) stop(s, addr, at, &a, code);
    protect(page, 0);
    gOpen[gOpenCount++] = page;
    g[REG_EFL] |= 0x100;
    return 1;
}
#elif !defined(__i386__)
/* The trap is never armed here (port_staleArm), so no fault is the trap's. */
int port_staleFault(void *address, void *context) {
    (void)address;
    (void)context;
    return 0;
}
#else
int port_staleFault(void *address, void *context) {
    ucontext_t *uc = context;
    uint32_t addr = (uint32_t)(uintptr_t)address, at;
    if (!gArmed || addr - gMap.base >= gMap.size) return 0;
    uint32_t page = (addr - gMap.base) / gPageSize;
    if (!gClosed[page] || gOpenCount == sizeof(gOpen) / sizeof(gOpen[0])) return 0;
    greg_t *g = uc->uc_mcontext.gregs;
    const uint8_t *code = (const uint8_t *)(uintptr_t)g[REG_EIP];
    const uint32_t regs[8] = {(uint32_t)g[REG_EAX], (uint32_t)g[REG_ECX], (uint32_t)g[REG_EDX], (uint32_t)g[REG_EBX],
                              (uint32_t)g[REG_ESP], (uint32_t)g[REG_EBP], (uint32_t)g[REG_ESI], (uint32_t)g[REG_EDI]};
    StaleAccess a;
    const StaleStop *s = stale_fault(&gMap, code, regs, addr, (g[REG_ERR] & 2) != 0, &a, &at);
    if (s != NULL) stop(s, addr, at, &a, code);
    protect(page, 0);
    gOpen[gOpenCount++] = page;
    g[REG_EFL] |= 0x100;
    return 1;
}
#endif
