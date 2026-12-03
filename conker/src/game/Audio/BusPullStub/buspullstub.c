#include <ultra64.h>
#include "version.h"
#include "conker/mp3.h"

#if VERSION == VERSION_DEBUG
/*
 * Only the debug build has this file: it lies between init/Audio/Mp3Stream/mp3stream and
 * game/Prop/FrustumTest/frustumtest. It returns 0: n_alMainBusPull (libultra/audio/n_mainbus) calls it after
 * mp3_pullFrame, with the same sample count and command list and a DMEM address, and adds its own clear and mix
 * commands when it returns nonzero.
 */
s32 func_debug_151116F0(s32 nSamples, Acmd **cmdList, s32 dmem) {
    return 0;
}
#endif
