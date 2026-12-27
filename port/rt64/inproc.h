#pragma once
#include <stdint.h>
#include "side_list.h"

#ifdef __cplusplus
#pragma GCC visibility push(default)
extern "C" {
#endif

typedef struct {
    int interpolation, widescreen;
    int aspect[2]; // The stored view of a native movie. Zero takes the window's aspect.
    int rate; // The frame rate of interpolation, 31 to 1000 fps. Zero shows every refresh of the display.
    int msaa; // Samples of multisample anti-aliasing: 2, 4 or 8. Zero or 1 is off.
    int supersample; // RT64 draws at this many times the scale and shrinks the picture back: 2 to 4. Zero or 1 is off.
    int resolution; // RT64 draws at this multiple of the N64 picture, 1 to 7, in any window. Zero follows the window.
} ConkerGraphics;

// All pointers refer to copies. The caller can reuse them as soon as the call returns.
/* Wide play receives its view aspect before the game starts. */
int conker_gpu_start(int compare, ConkerGraphics graphics, int aspect[2]);
// The receiver can request diagnostics without enabling a graphics option.
int conker_gpu_group_log(void);
/* The bytes of a framebuffer (address 0x100000 or 0x200000) as the CPU left them before the next task, which draws
   into it. The renderer takes them into its own framebuffer before it draws that task. */
void conker_gpu_write(uint32_t address, const uint16_t *pixels, uint32_t count);
void conker_gpu_task(const uint32_t header[6], const uint32_t *commands, const uint8_t *payload,
                     const uint16_t *colors[2], uint32_t pixels, const ConkerSideList *side);
void conker_gpu_vi(const uint32_t regs[14], const uint16_t *pixels, const uint32_t *comparison);
/* The mouse movement of the window in counts (right and down positive) since the last call. The game's thread calls it
   at a controller read of live play with the look record (port/src/play/play_look.h). playing: a level runs, without a
   cutscene, the pause of the game or the demo. The window holds the mouse only then, and the movement is 0 else. */
void conker_gpu_mouse(int movement[2], int playing);
/* The late look: all degrees right and up that the stick turned the view, as soon as the game knows them, the
   length of its frame, and the time of the controller read in nanoseconds. */
void conker_gpu_stick(const double turned[2], int ticks, unsigned long long read);
void conker_gpu_end(void);
#ifdef _WIN32
// CONKER_GPU_INTERFACE of the DLL (interface.cmake).
const char *conker_gpu_interface(void);
#endif

#ifdef __cplusplus
}
#pragma GCC visibility pop
#endif
