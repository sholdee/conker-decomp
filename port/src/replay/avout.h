#ifndef CONKER_PORT_AVOUT_H
#define CONKER_PORT_AVOUT_H

#include <ultra64.h>

/* The US capture selects a 16-bit surface one scanline before either VI origin. */
static inline int port_avPackedScanout(const OSViMode *mode, s32 width) {
    return width > 0 && width <= 1024 && mode->comRegs.width == (u32)width &&
           (mode->comRegs.ctrl & 3) == VI_CTRL_TYPE_16 &&
           mode->fldRegs[0].origin == (u32)width * sizeof(u16) &&
           mode->fldRegs[1].origin == (u32)width * sizeof(u16);
}

/* The game-side oracle opens the output stream only when a replay starts. */
void port_avOpen(void);
void port_avState(void);
void port_avClose(void);
/* os.c and sp.c call these. Weak, so that the tests that link the platform without the AV journal (avout.c and
   the game symbols that it wraps) still link: there they are NULL. */
unsigned port_avGraphicsDone(void) __attribute__((weak));
void port_avAudioOutput(const void *output, unsigned bytes) __attribute__((weak));
void port_avAudioTaskDone(void) __attribute__((weak));
unsigned port_oracleFrameCount(void);

#endif
