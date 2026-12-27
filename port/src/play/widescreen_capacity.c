/* Wide play only. All the overflow checks (mainloop, objects, HUD and
   text) run AFTER commands are written. Put the first byte past the
   limit on a guard page so even a pass rewound before send fails. */
#define _DEFAULT_SOURCE /* MAP_ANONYMOUS */
#include <ultra64.h>
#ifndef _WIN32
#include <sys/mman.h>
#endif
#include "conker/cutscene.h"
#include "conker/game.h"
#include "port/host.h"
#include "widescreen_views.h"
#include "widescreen_hud.h"

/* Match the flat GBI packet budget in live_rdp.c. Its independent checks
   still apply after sublist expansion and texture relocation. */
enum { listBytes = 0x500000 - 0x450000, page = 0x4000 };
static Gfx *lists[2], *originals[2];

/* Keep the guards in process-lifetime mappings. At 64 bits host_alloc
   already uses a mapping whose addresses fit in game words. At 32 bits
   it uses calloc, so LeakSanitizer would scan the guards at exit. */
void *wide_guarded(unsigned bytes, unsigned count, unsigned *stride) {
    *stride = ((bytes + page - 1) / page + 1) * page;
    unsigned size = count * *stride + page;
#ifdef PORT_64BIT
    void *allocation = host_alloc(size);
#else
    /* Suggest adjacent space for the lists and sky. The kernel can ignore the hint. */
    static uintptr_t mapped;
    void *hint = (void *)(0x50000000u + mapped);
    void *allocation = mmap(hint, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (allocation == MAP_FAILED)
        port_fatal("cannot map wide display storage");
    if (wide_overlapsKseg1((uintptr_t)allocation, size))
        port_fatal("wide display storage at %p (%u bytes) overlaps KSEG1 (0xA0000000-0xBFFFFFFF)", allocation, size);
    mapped += size;
#endif
    /* Align the guards for both 4 KiB and 16 KiB hosts. */
    uintptr_t first = ((uintptr_t)allocation + page - 1) & ~(uintptr_t)(page - 1);
    for (unsigned i = 1; i <= count; ++i) {
        void *guard = (void *)(first + i * *stride - page);
#ifdef _WIN32
        if (!host_noAccess(guard, page))
#else
        if (mprotect(guard, page, PROT_NONE))
#endif
            port_fatal("cannot protect wide display storage");
    }
    return (void *)(first + *stride - page - bytes);
}

void __real_gfx_allocDisplayLists(void);
void __wrap_gfx_allocDisplayLists(void) {
    __real_gfx_allocDisplayLists();
    if (!wide_enabled()) return;
    if (!lists[0]) {
        unsigned stride;
        lists[0] = wide_guarded(listBytes, 2, &stride);
        lists[1] = lists[0] + stride / sizeof(Gfx);
    }
    /* Keep both reservations in the original heap until level teardown.
       cutscene_sendGfxTask derives capacity from the distance between
       buffers and subtracts 400 commands. The guard spans more than 400. */
    for (int i = 0; i < 2; ++i) {
        originals[i] = gDisplayListBuffers[i];
        gDisplayListBuffers[i] = lists[i];
    }
    gDisplayListLimit = listBytes / sizeof(Gfx);
}

void __real_heap_free(void *);
void __wrap_heap_free(void *ptr) {
    if (ptr && wide_enabled()) {
        wide_hudFree(ptr);
        for (int i = 0; i < 2; ++i) {
            if (ptr == lists[i]) {
                ptr = originals[i];
                originals[i] = NULL;
                break;
            }
        }
    }
    __real_heap_free(ptr);
}

int wide_listSpan(const void *base, unsigned bytes) {
    return wide_enabled() && base && bytes <= listBytes && (base == lists[0] || base == lists[1]);
}

void __real_cutscene_sendGfxTask(s32, s32);
void __wrap_cutscene_sendGfxTask(s32 unused, s32 swap) {
    /* Count the side bars before they are written. */
    unsigned bars = wide_enabled() && wide_towerShot() ? wideBarCommands * sizeof(Gfx) : 0;
    if (wide_enabled() && (gDrawBufferIndex >= 2 ||
        gDisplayListBuffers[gDrawBufferIndex] != lists[gDrawBufferIndex] ||
        gDisplayListLimit != listBytes / sizeof(Gfx) ||
        (uintptr_t)gDisplayListHead - (uintptr_t)lists[gDrawBufferIndex] + bars > listBytes))
        port_fatal("wide display list outside its guarded buffer");
    gDisplayListHead = wide_drawSideBars(gDisplayListHead);
#ifdef PORT_WIDE_CAPACITY_TEST
    wide_measureSend(gDrawBufferIndex, gDisplayListHead);
#endif
    __real_cutscene_sendGfxTask(unused, swap);
}
