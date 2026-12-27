/* The long picture check: fixed heap bytes.

   The original game reads a few heap bytes that it never writes. Its heap holds other old bytes at 32 and at 64
   bits, so the two widths draw other pictures there. That is not a fault of the port: the N64 also reads them
   uncleared. While the picture check is on (PORT_PICTURE_HASH, picturehash.h), the port sets each listed byte to
   one fixed value at both widths, so that the check can compare every other picture. Without the option the game
   runs as before: the wrapper only passes the call on.

   Listed bytes:
   - Group 2: the player marker's bobPhase, value 0. effect_newPlayerMarker (playermarker.c) creates the marker
     with effect_newObject and never sets the byte. Its after-effect changes the renderer's noise for a long time.

   The link wraps effect_newObject (CMakeLists.txt), not effect_newPlayerMarker: effect_newPlayerMarker has a
   caller in its own file (effect_showPlayerMarker), and such a call never reaches a wrapper. The marker's only
   creation, the call in playermarker.c, is in another file than effect_newObject, so it always reaches this one.
   The 4 calls of effect_newObject inside objectlist.c skip the wrapper in every build: --wrap changes only undefined
   references, and a reference in the same file is defined in that object. They make types 03, 05 or 42, 0E and 10,
   never a marker. Nine callers in other files pass the type in a variable (dynmodel.c, effectobj.c, modeleffect.c,
   timedeffect.c, quadparticle.c, spindebris.c, spriteparticle.c, streakparticle.c, swarmactor.c). None of them can
   make type 0x50. Also, every object of type OBJ_TYPE_PLAYER_MARKER is a PlayerMarker to the game
   itself: the object type table gives that type the marker's update and draw, and effect_findPlayerMarker walks the
   list as markers. */
#include <ultra64.h>
#include <stddef.h>
#include "conker/effect.h"
#include "picturehash.h"

/* The marker's layout: the header, then playerId, state and bobPhase (0x12 at 32 bits, 0x22 at 64 bits). This file
   is compiled without the game's NATIVE_PORT and _FINALROM, so the assert sees only this file's view of the type.
   The proof that the write hits the game's byte is the disassembly: the wrapper's store is movb $0 at 0x12 (32 bits)
   and 0x22 (64 bits), the same offsets as the game's own bobPhase reads and adds in effect_updatePlayerMarker and
   effect_drawPlayerMarker. The assert stays, to stop the build if the type changes under it. */
_Static_assert(offsetof(PlayerMarker, bobPhase) == sizeof(EffectHeader) + 2 &&
                   sizeof(((PlayerMarker *)0)->bobPhase) == 1,
               "PlayerMarker.bobPhase");

void port_pictureFixObject(int on, s32 type, void *object) {
    if (on && object != NULL && type == OBJ_TYPE_PLAYER_MARKER) {
        ((PlayerMarker *)object)->bobPhase = 0;
    }
}

/* effect_newObject is an old-style definition (objectlist.c): its callers pass every argument promoted to int, and
   its u8 owner and mode are read from those ints. So s32 here is the same call. */
void *__real_effect_newObject(s32 type, s32 list, s32 size, s32 align, s32 owner, s32 mode);

void *__wrap_effect_newObject(s32 type, s32 list, s32 size, s32 align, s32 owner, s32 mode) {
    void *object = __real_effect_newObject(type, list, size, align, owner, mode);
    port_pictureFixObject(port_pictureHashOn(), type, object);
    return object;
}
