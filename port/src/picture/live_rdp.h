#ifndef PORT_LIVE_RDP_H
#define PORT_LIVE_RDP_H
#include <ultra64.h>
#ifdef PORT_RT64_PLAY
#define liveError(...) do { port_log(__VA_ARGS__); host_exit(2); } while (0)
#else
#define liveError port_fatal
#endif
int port_liveRDP(void);
#ifdef PORT_RT64_FEATURES
u32 port_liveIndex(void);
#endif
#ifdef PORT_RT64_INPROC
void port_liveMode(const OSViMode *mode);
/* In-process play. It watches the screen surfaces at each task for CPU changes (port_liveLoadAddress). */
int port_liveInProcess(void);
u32 port_liveLoadAddress(u32 host, u32 address);
#ifdef PORT_WIDE_VIEWS
/* Wide play: call before a texture rectangle goes to RT64. A rectangle onto the screen that reads the software's copy
   of a surface is noted, and port_liveStretched gives the flat indices of this task's noted rectangles, in order. */
void port_liveRect(void);
const u32 *port_liveStretched(unsigned *count);
#endif
/* At the start of each picture task, before the software draws it: notes the framebuffers that the CPU changed. */
void port_liveTaskStart(void);
#endif
void port_liveWords(const u32 *words, unsigned count);
void port_livePair(u32 w0, u32 w1);
u32 port_liveSurface(u32 host, u32 bytes);
void port_liveTarget(u32 host, u32 bytes, int shadow);
void port_liveTexture(u32 image, u32 host, u32 bytes, unsigned byteXor);
void port_liveTask(u32 number);
void port_liveVI(u32 field, u32 host, int black);
#if defined(PORT_RT64_PLAY) || defined(PORT_RT64_COMPARE)
#define PORT_RT64_LIVE
int port_liveGBI(void);
void port_liveUcode(const u64 *text, const u64 *data, u32 size, u32 load);
/* Only the first `readable` bytes at address are read. The rest go to RT64 as zeros (a light move from a short
   source, picture.c). */
void port_liveGeometry(u32 w0, u32 address, unsigned bytes, unsigned readable);
#else
#define port_liveGBI() 0
#endif
/* The RT64 frame comparison (port/tools/rt64compare.py, ADR 0020 oracle plan step 1), only in a build with the CMake
   option PORT_RT64_COMPARE. A strict replay draws with the software core as always. The graphics tasks and
   each shown software frame, also go to the RT64 companion on PORT_RT64_COMPARE_FD. Without the option, the
   comparison is compiled out. */
#ifdef PORT_RT64_COMPARE
int port_liveCompare(void);
int port_liveComparePlay(void);
void port_liveDrop(const char *reason);
void port_liveCompareTask(int end, int stopped);
#else
#define port_liveCompare() 0
#define port_liveComparePlay() 0
#define port_liveDrop(reason) ((void)(reason))
#endif
#endif
