/*
 * The main of a program built with PORT_ROM_TABLES (ADR 0025). It is in its own file, so that a test program that
 * links port_host and calls port_romTablesFail (through host_win32.c) does not get a second main.
 */
#include "port/romtables.h"
#include "port/host.h"
#include "port/memory.h"

#include <stdlib.h>
#include <string.h>

/* With PORT_ROM_TABLES, CMakeLists.txt compiles the main of main.c as port_romTablesMain, so that main.c stays as it
   is and no gated program changes. This main loads the runs first, before anything else of the program runs, from the
   ROM that main.c will load (its first argument, or CONKER_ROM). Without a ROM, main.c prints its usage.

   On Windows it first maps the fixed address ranges, with the arguments of main.c, rom.c and host_win32.c. A block
   that the loader allocates and frees can keep address space inside such a range on Windows. The later calls of
   main.c find each range mapped and return (host_mapFixed). A failure stops through port_romTablesFail. */
int port_romTablesMain(int argc, char **argv);

int main(int argc, char **argv) {
    const char *rom = argc > 1 ? argv[1] : getenv("CONKER_ROM"); /* as host_getenv for this name */
    if (rom != NULL && !(argc > 1 && strcmp(argv[1], "--help") == 0)) {
#ifdef _WIN32
        host_mapFixed(PORT_RAM_BASE, PORT_RAM_SIZE, 3, "the N64 RAM");
        host_mapFixed(PORT_PI_REGS, 0x1000, 1, "the PI registers");
        host_mapFixed(PORT_AI_REGS, 0x1000, 3, "the AI registers");
        host_mapFixed(PORT_TRAP_BASE, 0x10000000u, 0, "the data stubs");
        host_mapFixed(PORT_ROM_BASE, PORT_ROM_MAX, 3, "the ROM");
        host_mapFixed(PORT_HOST_LOW_BASE, PORT_HOST_LOW_SIZE, 3, "the host memory below 4 GB");
#endif
        port_loadRomTables(rom);
    }
    return port_romTablesMain(argc, argv);
}
