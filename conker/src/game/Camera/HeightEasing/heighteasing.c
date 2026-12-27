#include <ultra64.h>
#include "version.h"
#include "conker/camera.h"
#include "conker/cutscene.h"
#include "conker/math.h"




/*
 * Eases the camera's height above baseY (eyeY - baseY) towards its target height: the preset
 * height, kept 40 units below the player's ceilingY and inside [minHeight, maxHeight].
 */
void camera_easeHeight(Camera *camera) {
    f32 targetHeight;
    f32 height;
#if VERSION >= VERSION_US
    s32 cappedByCeiling; // left unset when AvailableModes bit 4 is set or CharPtr->floorY >= CharPtr->ceilingY (as in the original)
    f32 ceiling;

    if (gSpawnCutsceneActive != 0) {
        return;
    }
#endif
    if (!(camera->Mode & 0x100) && camera->DoingRail != 0 && !(camera->RailFlags & 8)) {
        return;
    }
    height = camera->eye.y - camera->baseY;
#if VERSION >= VERSION_US
    if ((camera->SpecialFlags & 0x10) && (camera->PadPtr->button & R_TRIG)) {
        targetHeight = 95.0f;
    } else {
        targetHeight = camera->height;
    }
#else
    targetHeight = camera->height;
#endif
    if (camera->SpecialFlags & 0x400) {
        targetHeight *= 1.5f;
    }
#if VERSION >= VERSION_US
    if (!(camera->AvailableModes & 0x10)) {
        if (camera->CharPtr->floorY < camera->CharPtr->ceilingY) {
            ceiling = camera->CharPtr->ceilingY - 40.0f;
            // matching: the second test recomputes ceilingY - 40.0f instead of reusing ceiling
            if (ceiling < camera->baseY + targetHeight && camera->baseY < camera->CharPtr->ceilingY - 40.0f) {
                targetHeight = ceiling - camera->baseY;
                cappedByCeiling = TRUE;
            } else {
                cappedByCeiling = FALSE;
            }
        }
    }
#endif
    if (camera->cmdState.minHeight != 0.0f && camera->cmdState.maxHeight != 0.0f) {
        targetHeight = (targetHeight < camera->cmdState.minHeight) ? camera->cmdState.minHeight
                     : (camera->cmdState.maxHeight < targetHeight) ? camera->cmdState.maxHeight
                     : targetHeight;
    }
    if (camera->transition.state != 0) {
        targetHeight = gCameraTransitionHeight;
    }
    if (camera->Snap) {
        camera->YVel = 0; // matching: int 0, not 0.0f: IDO then rematerializes zero instead of reusing $f12
        height = targetHeight;
    } else {
        if (((camera->SpecialFlags & 0x40) && camera->Mode != 0x100) || (camera->Mode & 0x01000000)) {
            targetHeight = 0; // matching: int 0 again (see above)
        } else if (camera->CharPtr->ypos - camera->CharPtr->floorY > 600.0f && !(camera->SpecialFlags & 0x400) &&
                   camera->CharPtr->inwater == 0 && camera->CharPtr->unk102 == 0 &&
                   camera->mv->ropePtr == NULL && camera->mv->ladder == 0 &&
                   camera->CharPtr->ledgeState == 0 && camera->CharPtr->animseq.uh != 0x194 && !(camera->SpecialFlags & 0x80)) {
            return;
        }
#if VERSION >= VERSION_US
        /* port: cappedByCeiling is unset when AvailableModes has bit 0x10 or floorY is not below ceilingY; the N64
           then reads a stale stack word that varies. Strict replay takes the word from the recording; free play
           gets TRUE (question 69) */
#ifdef NATIVE_PORT
        if (!(camera->Mode & 0x100) &&
            ((camera->AvailableModes & 0x10) || !(camera->CharPtr->floorY < camera->CharPtr->ceilingY))) {
            extern void port_staleBytes(unsigned site, unsigned char *bytes, unsigned size);
            unsigned char stale[4]; /* the N64 word at 68($sp) */

            port_staleBytes(3, stale, sizeof(stale));
            cappedByCeiling = (s32)((u32)stale[0] << 24 | (u32)stale[1] << 16 | (u32)stale[2] << 8 | stale[3]);
        }
#endif
        if ((camera->Mode & 0x100) || cappedByCeiling) {
#else
        if (camera->Mode & 0x100) {
#endif
            math_springTo(&height, targetHeight, &camera->YVel, 5.0f, 9.0f, camera->SpringTime);
        } else {
            math_springTo(&height, targetHeight, &camera->YVel, camera->AccelA,
                          camera->AccelB, camera->SpringTime);
        }
    }
    camera->eye.y = camera->baseY + height;
    camera->eyeHeight = camera->eye.y - camera->baseY;
#if VERSION >= VERSION_US
    if (camera->CharPtr->inwater == 1 && camera->DoingAim != 0 && camera->waterY != -10000.0f) {
#else
    if (camera->DoingAim != 0 && camera->waterY != -10000.0f) {
#endif
        if (camera->eye.y < camera->waterY + 5.0f) {
            camera->eye.y = camera->waterY + 5.0f;
            camera->eyeHeight = 5.0f;
        }
    }
}
