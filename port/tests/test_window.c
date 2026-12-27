/* The 4 GB window of port/memory.h. The build compiles this file with the default PORT_H (0, A-wide), and in the
   64-bit build also with PORT_H = 0x100100000000 (the macOS layout, ADR 0021), as test_window_h. */
#define _GNU_SOURCE
#include "port/memory.h"
#include <stdint.h>
#include <stdio.h>
#ifndef _WIN32
#include <sys/mman.h>
#endif

static int failures;

static void check(int ok, const char *what, uint64_t value) {
    if (!ok) {
        printf("FAIL %s (0x%llx)\n", what, (unsigned long long)value);
        failures++;
    }
}

#ifndef _WIN32
/* One zeroed page at the address, or NULL if the address is taken. */
static volatile uint32_t *mapPage(uint64_t address) {
    void *want = (void *)(uintptr_t)address;
    void *got = mmap(want, 0x1000, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
    return got == want ? (volatile uint32_t *)got : NULL;
}

/* PORT_IO_WRITE stores at PORT_H + the KSEG1 address. With PORT_H, the A-wide address of the register is mapped too,
   so that a write without PORT_H lands there and the check fails by name. */
static void checkWrite(void) {
    volatile uint32_t *reg = mapPage((uint64_t)PORT_H + 0xA4500000u);
#if PORT_H
    volatile uint32_t *awide = mapPage(0xA4500000u);
#endif
    check(reg != NULL, "the page at PORT_H + 0xA4500000 maps", (uint64_t)PORT_H + 0xA4500000u);
    if (reg == NULL) {
        return;
    }
#if PORT_H
    check(awide != NULL, "the page at 0xA4500000 maps", 0xA4500000u);
    if (awide == NULL) {
        return;
    }
#endif
    PORT_IO_WRITE(0x04500004u, 0x12345678u);
    check(reg[1] == 0x12345678u, "IO_WRITE stores at PORT_H + the KSEG1 address", reg[1]);
#if PORT_H
    check(awide[1] == 0, "IO_WRITE stores nothing at the A-wide address", awide[1]);
#endif
}
#endif

int main(void) {
    static const uint32_t words[] = {1, 0x40000000u, 0x70000000u, 0x80000000u, 0x80000300u, 0x803FFFFCu,
                                     0xA4500004u, 0xB0000000u, 0xFFFFFFFFu};
    unsigned i;
    check(port_hostPtr(0) == NULL, "the word 0 gives NULL", 0);
    for (i = 0; i < sizeof(words) / sizeof(words[0]); i++) {
        uint32_t w = words[i];
        void *p = port_hostPtr(w);
        check((uint64_t)(uintptr_t)p == (uint64_t)PORT_H + w, "the pointer is PORT_H + the word", w);
        check((uint32_t)(uintptr_t)p == w, "a 32-bit cast gives the word back", w);
        check(port_inWindow(p), "the pointer is in the window", w);
    }
    /* The window's ends. */
    check(port_inWindow64((uint64_t)PORT_H), "the window's first byte", (uint64_t)PORT_H);
    check(port_inWindow64((uint64_t)PORT_H + 0xFFFFFFFFu), "the window's last byte", (uint64_t)PORT_H + 0xFFFFFFFFu);
    check(!port_inWindow64((uint64_t)PORT_H + 0x100000000ull), "the byte after the window",
          (uint64_t)PORT_H + 0x100000000ull);
#if PORT_H
    check(!port_inWindow64((uint64_t)PORT_H - 1), "the byte before the window", (uint64_t)PORT_H - 1);
    check(!port_inWindow64(0x80000000u), "an A-wide address is outside the window", 0x80000000u);
    check(!port_inWindow(NULL), "NULL is outside the window", 0);
#else
    check(port_inWindow(NULL), "NULL is in the A-wide window", 0);
#endif
    /* The register forms add PORT_H to the KSEG1 address. & of the lvalue reads nothing. */
    check((uint64_t)(uintptr_t)&PORT_IO_READ(0x04500004u) == (uint64_t)PORT_H + 0xA4500004u, "IO_READ address",
          (uint64_t)(uintptr_t)&PORT_IO_READ(0x04500004u));
    check((uint64_t)(uintptr_t)&PORT_IO_READ(0xA4600010u) == (uint64_t)PORT_H + 0xA4600010u, "IO_READ of a KSEG1 address",
          (uint64_t)(uintptr_t)&PORT_IO_READ(0xA4600010u));
#ifndef _WIN32
    checkWrite();
#endif
    if (failures == 0) {
        printf("window: PORT_H 0x%llx, all checks pass\n", (unsigned long long)PORT_H);
    }
    return failures != 0;
}
