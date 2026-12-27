/* The port's address map (port/docs/adr/0012-game-ram-at-its-n64-address.md). No game file includes it. */
#ifndef PORT_MEMORY_H
#define PORT_MEMORY_H

#include <stdint.h>

/* H, the base of the 4 GB window (port/docs/adr/0021-phase6-64bit-plan.md, "macOS layout"). Each fixed range of
   this file sits at PORT_H + its 32-bit address, so the low 32 bits of a game pointer stay its N64 address. PORT_H is
   0 in every build today (A-wide): the forms below then compile to the plain casts that they replace. The CMake
   option PORT_WINDOW_H sets it to 0x100100000000. */
#ifndef PORT_H
#define PORT_H 0
#endif

/* The host pointer of a 32-bit address word: PORT_H + the word, and 0 stays NULL. A cast of the pointer to a 32-bit
   integer gives the word back. */
static inline void *port_hostPtr(uint32_t word) {
#if PORT_H
    return word != 0 ? (void *)(uintptr_t)(PORT_H + word) : (void *)0;
#else
    return (void *)(uintptr_t)word;
#endif
}

/* 1 if the address is in the 4 GB window at PORT_H. With PORT_H 0 the test is "the top 32 bits are 0". */
static inline int port_inWindow64(uint64_t address) {
    return (address - PORT_H) >> 32 == 0;
}
static inline int port_inWindow(const volatile void *p) {
    return port_inWindow64((uint64_t)(uintptr_t)p);
}

/* The SDK's IO_READ and IO_WRITE (PR/rcp.h) form the KSEG1 address of a register as an integer. A port file that
   uses them redefines them as these, which add PORT_H. */
#define PORT_IO_READ(addr) (*(volatile uint32_t *)port_hostPtr((uint32_t)(addr) | 0xA0000000u))
#define PORT_IO_WRITE(addr, data) (*(volatile uint32_t *)port_hostPtr((uint32_t)(addr) | 0xA0000000u) = (uint32_t)(data))

/* The N64's RAM, mapped at its KSEG0 address. The US game uses 4 MB; the map has 8 MB, as with the
   Expansion Pak, so the fixed addresses above 4 MB (the oracle's words at 0x80400240) are memory too. The 64-bit
   build moves the heap's end, the RDP output buffer and the decompress area PORT_HEAP_SHIFT bytes up, past 4 MB
   (PR/ultratypes.h, memorylayout.c). */
#define PORT_RAM_BASE 0x80000000u
#define PORT_RAM_SIZE 0x00800000u
/* The cartridge's PI domain, uncached (KSEG1 0xB0000000 + ROM offset). The game reads small ROM ranges with
   IO_READ through this address (rom_copyUncached, the anti-tamper reads). The platform maps the ROM there. */
#define PORT_ROM_BASE 0xB0000000u
#define PORT_ROM_MAX 0x04000000u
/* The PI registers (KSEG1 0xA4600000). IO_READ(PI_STATUS_REG) reads 0 there: the PI is never busy, because
   the platform does each DMA when the game asks for it. */
#define PORT_PI_REGS 0xA4600000u
/* The audio interface's registers (KSEG1 0xA4500000). Live audio clocks AI_LEN at each US
   retrace. Measured audio replays supply their recorded lengths; otherwise the register starts at zero. */
#define PORT_AI_REGS 0xA4500000u
/* The trap range of the data stubs (port/tools/genstubs.py): one 4 KiB slot each, with no access. */
#define PORT_TRAP_BASE 0x70000000u
#define PORT_TRAP_SLOT 0x1000u
#ifdef PORT_64BIT
/* The 64-bit build: host memory below 4 GB, for the host thread stacks and host_alloc. Game code keeps
   addresses in 32-bit words, among them the addresses of locals and of host buffers that it is given. */
#define PORT_HOST_LOW_BASE 0x40000000u
#define PORT_HOST_LOW_SIZE 0x20000000u
/* The 64-bit build: the lowest end of the brk heap. A section of the program starts here (host.c), so the
   kernel starts the brk heap above it, and so above every fixed range of this file. */
#define PORT_BRK_FLOOR 0xC0000000u
#endif

#endif
