/*
 * The game program: maps the game's memory (port/docs/adr/0012-game-ram-at-its-n64-address.md), loads the
 * user's ROM, then starts the game at boot_entry, as the N64's boot code does, and runs the platform's event
 * loop.
 *
 *     conker ROM          (or set CONKER_ROM)
 *
 * PORT_REALTIME=1 paces retraces with the host clock (60 Hz). Without it, time runs as fast as the host can.
 */
#include "port/host.h"
#include "port/fillstatics.h"
#include "port/memory.h"
#include "port/rom.h"
#include "port/romdata.h"
#include "port/convert.h"
#ifdef PORT_RT64_INPROC
#include "../../rt64/inproc.h"
#ifdef _WIN32
#include "gpu_win32.h"
#endif
#ifdef PORT_RT64_FEATURES
#include "play_graphics.h"
#include "play_groups.h"
#include "widescreen_views.h"
#endif

/* The game exits from its scheduler thread. host_exit uses _exit, so drain RT64 here. */
static int rendering;
void __real_host_exit(int code) __attribute__((noreturn));
void __wrap_host_exit(int code) {
    if (rendering) conker_gpu_end();
    __real_host_exit(code);
}
#endif

#include <stdio.h>
#include <string.h>

void boot_entry(void);
void port_oracleInit(void);
/* The picture check (port/src/replay/picturehash.h): the game's framebuffer table and screen size. */
void port_pictureHashGame(uint16_t *const *framebuffers, const int32_t *width, const int32_t *height);
extern uint16_t *gFramebuffers[2];
extern int32_t gScreenWidth, gScreenHeight;
void port_runEventLoop(void);

/* US CIC-6105 IPL3 copies its last boot routine from SP DMEM to physical
   address 4, records the installed RDRAM size, and fills the cold boot words. */
static void setBootParameters(void) {
    unsigned *ram = (unsigned *)port_hostPtr(PORT_RAM_BASE);
    for (unsigned off = 0x554; off < 0x888; off += 4) {
        ram[(off - 0x550) / 4] = port_romWord(off);
    }
    ram[0x3f0 / 4] = PORT_RAM_SIZE;
    unsigned *low = ram + 0x300 / 4;
    low[0] = 1;              /* osTvType: NTSC */
    low[1] = 0;              /* osRomType: cartridge */
    low[2] = PORT_ROM_BASE;
    low[3] = 0;              /* osResetType: cold */
    low[4] = 6105;
    low[5] = 0;              /* osVersion */
    low[6] = ram[0x3f0 / 4]; /* osMemSize */
}

#ifdef PORT_64BIT
/* The game's start, on a stack below 4 GB (host_runOnLowStack): it becomes host thread 0. */
static void runGame(void) {
    host_threadsInit();
    port_oracleInit();
    boot_entry();
    port_runEventLoop();
}
#endif

int main(int argc, char **argv) {
    const char *rom = argc > 1 ? argv[1] : host_getenv("CONKER_ROM");
    unsigned tables, entries, rzips;
    if (rom == NULL || (argc > 1 && strcmp(argv[1], "--help") == 0)) {
        fprintf(stderr, "usage: conker ROM (or set CONKER_ROM): the US ROM, big-endian (.z64)\n");
        return 2;
    }
    port_stallStart();
#if defined(PORT_RT64_INPROC) && defined(_WIN32)
    /* The graphics driver allocates inside this process. Take every fixed address before it loads. The same calls
       after the renderer's start find the ranges taken, and the fault handler logs the memory again (PORT_MEMMAP). */
    host_installFaultHandler();
    host_mapFixed(PORT_RAM_BASE, PORT_RAM_SIZE, 3, "the N64 RAM");
    host_mapFixed(PORT_PI_REGS, 0x1000, 1, "the PI registers");
    host_mapFixed(PORT_AI_REGS, 0x1000, 3, "the AI registers");
    host_mapFixed(PORT_TRAP_BASE, 0x10000000u, 0, "the data stubs");
    host_mapFixed(PORT_ROM_BASE, PORT_ROM_MAX, 3, "the ROM");
    host_mapFixed(PORT_HOST_LOW_BASE, PORT_HOST_LOW_SIZE, 3, "the host memory below 4 GB");
    if (!port_gpuLoad()) return 2;
#endif
#ifdef PORT_RT64_INPROC
    /* A comparison can select the pipe with its original descriptor. */
    if (!host_getenv("PORT_RT64_COMPARE_FD")) {
        int replay = host_getenv("PORT_ORACLE_REPLAY") != NULL;
        ConkerGraphics graphics = {0};
#ifdef PORT_RT64_FEATURES
        graphics = port_playGraphics(argc, argv);
        port_groupsStart(graphics.interpolation, conker_gpu_group_log());
#endif
        int aspect[2] = {0};
        if (!conker_gpu_start(replay, graphics, aspect)) return 2;
#ifdef PORT_RT64_FEATURES
        wide_start(graphics.widescreen, aspect[0], aspect[1]);
#endif
        rendering = 1;
    }
#endif
    host_installFaultHandler();
    host_mapFixed(PORT_RAM_BASE, PORT_RAM_SIZE, 3, "the N64 RAM");
    host_mapFixed(PORT_PI_REGS, 0x1000, 1, "the PI registers");
    host_mapFixed(PORT_AI_REGS, 0x1000, 3, "the AI registers");
    host_mapFixed(PORT_TRAP_BASE, 0x10000000u, 0, "the data stubs");
    port_romLoad(rom);
    port_convertCounts(&tables, &entries, &rzips);
    port_log("ROM: 0x%X bytes; converted %u tables (%u entries) and %u rzip size words", port_romSize(), tables,
             entries, rzips);
    rzips = port_loadRomData();
    port_log("ROM data: loaded %u objects of init_data at their N64 addresses", rzips);
    port_fillStatics();
    setBootParameters();
    port_pictureHashGame(gFramebuffers, &gScreenWidth, &gScreenHeight);
#ifdef PORT_64BIT
    host_runOnLowStack(runGame);
#ifdef PORT_RT64_INPROC
    if (rendering) conker_gpu_end();
#endif
    return 0;
#endif
    host_threadsInit();
    port_oracleInit();
    boot_entry();
    port_runEventLoop();
    return 0;
}
