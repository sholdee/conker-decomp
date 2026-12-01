#include <ultra64.h>
#include "version.h"

#if VERSION == VERSION_DEBUG
/*
 * Only the debug build has this file: it lies between init/Audio/Mp3Stream/mp3stream and
 * game/Prop/FrustumTest/frustumtest. It returns 0; no code of the ROM calls it.
 */
s32 func_debug_151116F0(s32 arg0, s32 arg1, s32 arg2) {
    return 0;
}
#endif
