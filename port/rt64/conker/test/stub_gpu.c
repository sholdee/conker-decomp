/* A conker-gpu.dll without RT64, for play_start.py. It proves what main.c did before it loaded the DLL, and reads
   the arguments as the real DLL does. */
#include "../../inproc.h"
#include "port/memory.h"
#include <windows.h>
#include <stdio.h>

static int taken(unsigned address, unsigned size) {
    MEMORY_BASIC_INFORMATION region;
    return VirtualQuery((void *)(uintptr_t)address, &region, sizeof(region)) && region.State != MEM_FREE &&
           region.AllocationBase == (void *)(uintptr_t)address &&
           (uintptr_t)region.BaseAddress + region.RegionSize >= (uintptr_t)address + size;
}

BOOL WINAPI DllMain(HINSTANCE self, DWORD reason, void *reserved) {
    (void)self;
    (void)reserved;
    if (reason == DLL_PROCESS_ATTACH)
        fprintf(stderr, "stub: ranges %d%d%d%d%d%d\n", taken(PORT_RAM_BASE, PORT_RAM_SIZE), taken(PORT_PI_REGS, 0x1000),
                taken(PORT_AI_REGS, 0x1000), taken(PORT_TRAP_BASE, PORT_TRAP_SLOT), taken(PORT_ROM_BASE, PORT_ROM_MAX),
                taken(PORT_HOST_LOW_BASE, PORT_HOST_LOW_SIZE));
    if (reason == DLL_PROCESS_DETACH) fprintf(stderr, "stub: unloaded\n");
    return TRUE;
}

int conker_gpu_start(int compare, ConkerGraphics graphics, int aspect[2]) {
    fprintf(stderr, "stub: start %d %d %d %d:%d %d %d %d %d\n", compare, graphics.interpolation, graphics.widescreen,
            graphics.aspect[0], graphics.aspect[1], graphics.rate, graphics.msaa, graphics.supersample,
            graphics.resolution);
    /* As SDL loads vulkan-1.dll. play_start.py puts this file into the current folder. */
    fprintf(stderr, "stub: a DLL of the current folder is %s\n", LoadLibraryA("plain.dll") ? "found" : "refused");
    aspect[0] = 16;
    aspect[1] = 9;
    return 1;
}

const char *conker_gpu_interface(void) { return CONKER_GPU_INTERFACE; }

int conker_gpu_group_log(void) { return 0; }

void conker_gpu_write(uint32_t address, const uint16_t *pixels, uint32_t count) {
    (void)address, (void)pixels, (void)count;
}

void conker_gpu_task(const uint32_t header[6], const uint32_t *commands, const uint8_t *payload,
                     const uint16_t *colors[2], uint32_t pixels, const ConkerSideList *side) {
    (void)header, (void)commands, (void)payload, (void)colors, (void)pixels, (void)side;
}

void conker_gpu_vi(const uint32_t regs[14], const uint16_t *pixels, const uint32_t *comparison) {
    (void)regs, (void)pixels, (void)comparison;
}

void conker_gpu_mouse(int movement[2], int playing) { (void)playing, movement[0] = movement[1] = 0; }

void conker_gpu_stick(const double turned[2], int ticks, unsigned long long read) { (void)turned, (void)ticks, (void)read; }

#ifndef STUB_WITHOUT_END
void conker_gpu_end(void) {}
#endif
