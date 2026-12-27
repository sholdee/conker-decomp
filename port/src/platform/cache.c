/*
 * The SDK's cache, TLB and address calls, for the host. The host's caches are coherent, so the cache calls do
 * nothing. The game maps only its own code pages with the TLB (the page-fault handler), and the host links the
 * game code directly, so the TLB calls do nothing either.
 */
#include <ultra64.h>
#include <stdint.h>

void osInvalDCache(void *vaddr, s32 nbytes) {
    (void)vaddr;
    (void)nbytes;
}

void osInvalICache(void *vaddr, s32 nbytes) {
    (void)vaddr;
    (void)nbytes;
}

void osWritebackDCache(void *vaddr, s32 nbytes) {
    (void)vaddr;
    (void)nbytes;
}

void osWritebackDCacheAll(void) {
}

void osMapTLB(s32 index, OSPageMask pm, void *vaddr, u32 evenpaddr, u32 oddpaddr, s32 asid) {
    (void)index;
    (void)pm;
    (void)vaddr;
    (void)evenpaddr;
    (void)oddpaddr;
    (void)asid;
}

void osUnmapTLB(s32 index) {
    (void)index;
}

/* KSEG0 and KSEG1 addresses lose their segment bits, as on the N64. A host address (a host global or a
   host stack) has no physical address: it stays as it is. A renderer that reads such an address must
   accept both forms. The result is 32 bits wide. At 64 bits it keeps a host address whole only below 4 GB:
   the game memory and the linked data are there, but the host stacks are there only with the low host
   stacks (host.c). Without them, a stack address loses its high bits. */
u32 osVirtualToPhysical(void *addr) {
    u32 a = (u32)(uintptr_t)addr;
    if (a >= 0x80000000u && a < 0xC0000000u) {
        return a & 0x1FFFFFFFu;
    }
    return a;
}
