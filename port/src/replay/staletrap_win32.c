/*
 * The trap of stale picture memory on Windows: the Win32 form of port/src/replay/staletrap.c, which
 * is the Linux form. See stale.h. It uses Win32 and no game header, as host_win32.c does.
 *
 * x86-64: VirtualProtect makes each host page that holds stale memory inaccessible. A vectored exception handler sees
 * the access violation before the filter of host_win32.c. The exception record gives the address and, in
 * ExceptionInformation[0], whether the access was a write; stale_fault64 decodes the instruction's memory operand,
 * finds its start from the CONTEXT's registers, and decides (stale.c), as on Linux. Then the handler opens the page
 * and sets the trap flag in the CONTEXT's EFlags, and the EXCEPTION_SINGLE_STEP after the instruction closes the page
 * again. The host threads run one at a time (host_win32.c), so no other thread sees the open page. The AVX-512 mask
 * registers come from the CONTEXT's XSTATE (LocateXStateFeature). Where the CONTEXT does not hold them, an access
 * under a mask counts as one that the trap cannot place, as on Linux when the signal frame does not hold them.
 *
 * Only x86-64 is done: on another Windows CPU every arm path stops by name.
 */
#include "stale.h"
#include "port/host.h"
#include "port/memory.h"

#include <windows.h>

#include <inttypes.h>
#include <stdio.h>
#include <string.h>

unsigned port_oracleFrameCount(void) __attribute__((weak));

static Stale gMap;
static int gArmed, gTried;
static unsigned gSuspend;
static uint32_t gPageSize;
static uint8_t *gClosed;   /* one entry for each host page: 1 while the page is protected */
static uint32_t gOpen[4];  /* the pages that the current step opened */
static unsigned gOpenCount;

static uint32_t pages(void) {
    return gMap.size / gPageSize;
}

static void protect(uint32_t page, int closed) {
    DWORD before;
    if (gClosed[page] == closed) return;
    void *at = port_hostPtr(gMap.base + page * gPageSize);
    if (!VirtualProtect(at, gPageSize, closed ? PAGE_NOACCESS : PAGE_READWRITE, &before)) {
        port_fatal("stale picture memory: VirtualProtect of 0x%08X failed: Windows error %lu",
                   (unsigned)(gMap.base + page * gPageSize), (unsigned long)GetLastError());
    }
    gClosed[page] = (uint8_t)closed;
}

/* Closes each page that holds stale memory, and opens the others. */
static void syncPages(void) {
    for (uint32_t page = 0; page < pages(); page++) {
        protect(page, stale_pages(&gMap, gMap.base + page * gPageSize, gPageSize));
    }
}

/* The single step after an access that the trap let through (port_staleFault): the Linux SIGTRAP handler. The caller
   checks that a step is pending. */
static void onStep(CONTEXT *c) {
    c->EFlags &= ~0x100u;
    for (unsigned i = 0; i < gOpenCount; i++) {
        uint32_t page = gOpen[i];
        protect(page, gArmed && !gSuspend && stale_pages(&gMap, gMap.base + page * gPageSize, gPageSize));
    }
    gOpenCount = 0;
}

/* The vectored handler: the trap's faults and steps continue, every other exception goes on to the filter of
   host_win32.c. A single step with no page open is not the trap's (a debugger's, or one after port_staleRelease). */
static LONG CALLBACK onException(EXCEPTION_POINTERS *e) {
    const EXCEPTION_RECORD *r = e->ExceptionRecord;
    if (r->ExceptionCode == EXCEPTION_SINGLE_STEP && gOpenCount != 0) {
        onStep(e->ContextRecord);
        return EXCEPTION_CONTINUE_EXECUTION;
    }
    if (r->ExceptionCode == EXCEPTION_ACCESS_VIOLATION && r->NumberParameters >= 2 &&
        port_staleFault((void *)(uintptr_t)r->ExceptionInformation[1], e)) {
        return EXCEPTION_CONTINUE_EXECUTION; /* stale picture memory: the trap handled it */
    }
    return EXCEPTION_CONTINUE_SEARCH;
}

Stale *port_staleArm(void) {
    if (gArmed || gTried) return gArmed ? &gMap : NULL;
    gTried = 1;
    const char *picture = host_getenv("PORT_PICTURE");
    if (host_getenv("PORT_ORACLE_REPLAY") == NULL || picture == NULL || strcmp(picture, "1") != 0) return NULL;
#if !defined(__x86_64__)
    /* port_staleFault decodes x86-64 instructions only here (stale.c). Every arm path stops here: a stopped picture
       task, a lost noise or carry word, and a draw that reads the carried memory colour (picture.c). */
    port_fatal("stale picture memory: the trap must arm (a picture task stopped, a draw lost "
               "the noise or carry word, or a draw reads the carried memory colour), and the trap runs on Windows "
               "x86-64 only");
#endif
    SYSTEM_INFO info;
    GetSystemInfo(&info);
    if (info.dwPageSize == 0 || info.dwPageSize % STALE_PAGE != 0 || PORT_RAM_SIZE % info.dwPageSize != 0) {
        port_fatal("stale picture memory: host page size %lu", (unsigned long)info.dwPageSize);
    }
    gPageSize = (uint32_t)info.dwPageSize;
    enum { RECORDS = 65535 };
    stale_init(&gMap, PORT_RAM_BASE, PORT_RAM_SIZE, host_bufAlloc(PORT_RAM_SIZE * 2),
               host_bufAlloc(PORT_RAM_SIZE / STALE_PAGE * 4), host_bufAlloc(RECORDS * sizeof(StaleStop)), RECORDS);
    gClosed = host_bufAlloc(PORT_RAM_SIZE / gPageSize);
    if (AddVectoredExceptionHandler(1, onException) == NULL) {
        port_fatal("stale picture memory: AddVectoredExceptionHandler failed: Windows error %lu",
                   (unsigned long)GetLastError());
    }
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

/* 1 if a host pointer can be in the N64 RAM. A host buffer above 4 GB would alias the RAM in 32 bits. */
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

#if defined(__x86_64__)
/* The reading function first, then its callers: the return addresses from the unwind data of the program (.pdata),
   as the Linux backtrace. llvm-nm of the program names them (the image is not moved: host_win32.c). */
static void backtraceFrom(const CONTEXT *at) {
    CONTEXT c = *at;
    for (unsigned i = 0; i < 24 && c.Rip != 0; i++) {
        DWORD64 base = 0, frame = 0;
        void *data = NULL;
        port_log("stale picture memory: frame %u at 0x%016" PRIX64, i, (uint64_t)c.Rip);
        RUNTIME_FUNCTION *f = RtlLookupFunctionEntry(c.Rip, &base, NULL);
        if (f == NULL) {
            /* a leaf function: the return address is at the stack pointer */
            c.Rip = *(const DWORD64 *)(uintptr_t)c.Rsp;
            c.Rsp += 8;
        } else {
            RtlVirtualUnwind(UNW_FLAG_NHANDLER, base, c.Rip, f, &c, &data, &frame, NULL);
        }
    }
}

static void stop(const StaleStop *s, uint32_t address, uint32_t at, const StaleAccess *a, const uint8_t *code,
                 const CONTEXT *c) {
    char bytes[64];
    unsigned state = stateCount();
    for (unsigned i = 0; i < 8; i++) snprintf(bytes + 3 * i, 4, " %02x", code[i]);
    port_log("stale picture memory: %s of %u bytes at 0x%08X (stale from 0x%08X), by the "
             "instruction at 0x%08" PRIXPTR " (%s), in STATE %u",
             a->kind == 0 ? "an access that the trap cannot place" :
             a->kind == STALE_MODIFY ? "a read-modify-write" : "a read",
             a->size, (unsigned)address, (unsigned)at, (uintptr_t)code, bytes + 1, state);
    record(s);
    backtraceFrom(c);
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
/* The mask registers k0 to k7 at the fault, from the XSTATE of the CONTEXT; NULL if the CONTEXT does not hold them. A
   component that the XSTATE header marks as in its first state is all zeros. */
static const uint64_t *opmasks(CONTEXT *c, uint64_t k[8]) {
    DWORD64 present = 0;
    DWORD length = 0;
    void *at;
    if (!GetXStateFeaturesMask(c, &present)) return NULL;
    at = LocateXStateFeature(c, XSTATE_AVX512_KMASK, &length);
    if (at == NULL || length < 64) return NULL;
    if (present >> XSTATE_AVX512_KMASK & 1) memcpy(k, at, 64);
    else memset(k, 0, 64);
    return k;
}

/* context is the EXCEPTION_POINTERS of the vectored handler. */
int port_staleFault(void *address, void *context) {
    EXCEPTION_POINTERS *e = context;
    CONTEXT *c = e->ContextRecord;
    uint32_t addr = (uint32_t)(uintptr_t)address, at;
    if (!gArmed || !port_inWindow(address) || addr - gMap.base >= gMap.size) return 0;
    uint32_t page = (addr - gMap.base) / gPageSize;
    if (!gClosed[page] || gOpenCount == sizeof(gOpen) / sizeof(gOpen[0])) return 0;
    const uint8_t *code = (const uint8_t *)(uintptr_t)c->Rip;
    const uint64_t regs[16] = {c->Rax, c->Rcx, c->Rdx, c->Rbx, c->Rsp, c->Rbp, c->Rsi, c->Rdi,
                               c->R8,  c->R9,  c->R10, c->R11, c->R12, c->R13, c->R14, c->R15};
    uint64_t k[8];
    StaleAccess a;
    const StaleStop *s = stale_fault64(&gMap, code, regs, opmasks(c, k), addr,
                                       e->ExceptionRecord->ExceptionInformation[0] == 1, &a, &at);
    if (s != NULL) stop(s, addr, at, &a, code, c);
    protect(page, 0);
    gOpen[gOpenCount++] = page;
    c->EFlags |= 0x100u;
    return 1;
}
#else
/* The trap is never armed here (port_staleArm), so no fault is the trap's. */
int port_staleFault(void *address, void *context) {
    (void)address;
    (void)context;
    return 0;
}
#endif
