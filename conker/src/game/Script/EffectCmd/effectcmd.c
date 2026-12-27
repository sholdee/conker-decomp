#include <ultra64.h>
#include "version.h"
#include "structs.h"
#include "conker/actor.h"
#include "conker/beam.h"
#include "conker/blood.h"
#include "conker/collision.h"
#include "conker/effect.h"
#include "conker/flamethrower.h"
#include "conker/level.h"
#include "conker/light.h"
#include "conker/music.h"
#include "conker/particle.h"
#include "conker/prop.h"
#include "conker/screen.h"
#include "conker/script.h"
#include "conker/trail.h"
#include "conker/weapon.h"


static const u8 D_8009F0D0[1] = { 0 };

/* Starts script command `cmdId` with arguments `cmd`; returns a handle for commands 4-6. */
s32 script_startEffect(s32 cmdId, ScriptCmd *cmd) {
    s32 ret;
    Actor *obj;

    ret = 0;
    switch (cmdId) {
        case 51:
            func_150BD070(0xFF, 1);
            break;
        case 49:
            effect_turnLightsOn();
            break;
        case 48:
            effect_startLineEmitter(0xFF, 1);
            break;
        case 47:
            obj = actor_findOnPath(CMD_OBJECT_ID(cmd->arg));
            if (obj != NULL) {
                effect_spawnBodyPartsBurst(obj, 0xFF, 1);
            }
            break;
        case 46:
            obj = actor_findOnPath(CMD_OBJECT_ID(cmd->arg));
            if (obj != NULL) {
                particle_spawnFloorImpactGreenFlash(obj, 0xFF, 1);
            }
            break;
        case 44:
            effect_turnLightsOff();
            break;
        case 42:
            obj = actor_findOnPath(CMD_OBJECT_ID(cmd->arg));
            if (obj != NULL) {
                effect_spawnActorBeam(obj, 0xFF, 1);
            }
            break;
        case 43:
            effect_setupWarpModelOnce();
            break;
        case 37:
            effect_showPlayerMarker(CMD_OBJECT_ID(cmd->arg), 120, cmd->a[0].w);
            break;
        case 36:
            {
                Actor *target;

                target = actor_findOnPath(CMD_OBJECT_ID(cmd->arg));
                if (target != NULL) {
                    effect_attach(beam_spawnCastBeam(target), target, 27);
                }
            }
            break;
        case 34:
            {
                s32 pad[2]; // matching: unused, keeps the frame size and floor's stack offset
                CollisionHit floor;
                Vec3f pos;

                floor.height = -10000.0f;
                floor.material = 0;
                floor.flags = 0;
                floor.source = 0;
                floor.surface = NULL;
                pos.x = cmd->arg.w;
                pos.y = 20000.0f;
                pos.z = cmd->a[0].w;
                if (collision_probeFloorSurfABSet0Cached(&pos, 0, floor.height, &floor) != 0) {
                    { // matching: -g3 block keeps the float stores out of the branch delay slot
                        Vec3f dir;

                        pos.y = floor.height;
                        dir.x = 0.0f;
                        dir.z = 0.0f;
                        dir.y = -1.0f;
                        weapon_spawnSurfaceHit(&floor.tri, &pos, &dir, 1, 0xFF, 1);
                    }
                }
            }
            break;
        case 35:
            obj = actor_findOnPath(CMD_OBJECT_ID(cmd->arg));
            blood_spawnHitEffects(obj, 1, 1, 1, 1, 0, 0xFF, 1);
            break;
        case 33:
            {
                s32 pad[2]; // matching: frame size
                Vec3f pos;

                obj = actor_findOnPath(CMD_OBJECT_ID(cmd->arg));
                if (obj != NULL) {
                    pos.x = obj->xpos;
                    pos.y = obj->ypos + 50.0f;
                    pos.z = obj->zpos;
                    weapon_spawnObjectHit(&pos, obj, 1, 0xFF, 1);
                }
            }
            break;
        case 27:
            effect_eruptSprayAreas();
            break;
        case 24:
            {
                u8 values[8];

                values[0] = D_8009F0D0[0];
                obj = collision_findObjectById(cmd->arg.b.lo);
                // matching: the no-op ternary orders the argument moves (plain obj moves `move a0,v0`
                // after the stack args). Tried: obj, the call inline, a cast, the call split over lines.
                particle_startAnchorEmitter(obj ? obj : obj, values[cmd->a[0].w], cmd->a[1].h.lo, -1, -1, -1, 0, 0, 0xFF, 1);
            }
            break;
        case 20:
            effect_spawnPropEmitter(cmd->arg.b.lo, 0xFF, 1);
            break;
        case 18:
            trail_startStream(cmd->arg.w);
            break;
        case 16:
            music_postEvent(16, 0);
            light_sendEvent(22, MSG_1F, 0);
            break;
        case 0:
            obj = actor_findOnPath(CMD_OBJECT_ID(cmd->arg));
            effect_spawnOwnerSpark(obj, cmd->a[0].h.lo, 0xFF, 1);
            break;
        case 1:
            prop_startMirroredEmitters(cmd->arg.w);
            return 1;
        case 2:
            D_800D9920 = 1;
            break;
        case 3:
            effect_requestRainState(cmd->arg.w);
            break;
        case 4:
            ret = effect_startHomingToPoint(cmd->arg.w, cmd->a[0].w, cmd->a[1].w, cmd->a[2].w, cmd->a[3].w,
                                cmd->a[4].w, cmd->a[5].w, cmd->a[6].w);
            if (ret != 0) {
                ret = (ret << 6) | 0xE000 | 4;
            }
            break;
        case 5:
            obj = actor_findOnPath(CMD_OBJECT_ID(cmd->a[2]));
            if (obj != NULL) {
                ret = effect_startHomingOnActor(cmd->arg.w, cmd->a[0].w, cmd->a[1].w, obj, cmd->a[3].w, cmd->a[5].w);
                if (ret != 0) {
                    s32 pad; // matching: -g3 block keeps the handle store in the branch delay slot
                    ret = (ret << 6) | 0xE000 | 4;
                }
            }
            break;
        case 6:
            ret = effect_startHomingWithSound(cmd->arg.w, cmd->a[0].w, cmd->a[1].w, cmd->a[2].w, cmd->a[3].w,
                                cmd->a[4].w, movement_obj, cmd->a[5].w, cmd->a[6].w);
            if (ret != 0) {
                ret = (ret << 6) | 0xE000 | 4;
            }
            break;
        case 7:
            {
                s32 pad[2]; // matching: frame size
                Vec3f pos;

                if (cmd->arg.w == 999) {
                    pos.x = cmd->a[0].w;
                    pos.y = cmd->a[1].w;
                    pos.z = cmd->a[2].w;
                    effect_spawnExplosion(&pos, 0xFF, 1);
                } else {
                    particle_spawnFlashAndJetSprayAtPoint(cmd->arg.w & 0xFF, 0xFF, 1);
                }
            }
            break;
        case 15:
            particle_fireShake();
            break;
        case 19:
            screen_spawnOverlay(cmd->arg.h.lo);
            break;
        case 22:
            light_sendEvent(35, MSG_27, 0);
            light_sendEvent(36, MSG_27, 0);
            break;
        case 23:
            light_createObjectPulse(cmd->arg.b.lo, 0xFF, 1);
            break;
        case 32:
            obj = actor_findOnPath(CMD_OBJECT_ID(cmd->arg));
            particle_spawnBreakup(obj, 0xFF, 1);
            break;
    }
    return ret;
}



/* Ends script command `cmdId` started by script_startEffect. */
s32 script_endEffect(s32 cmdId, ScriptCmd *cmd) {
    Actor *obj;

    switch (cmdId) {
        case 41:
            prop_spawnFixedExplosion();
            break;
        case 39:
            effect_jumpStagesToEnd(cmd->arg.b.lo);
            break;
        case 38:
            light_sendEvent(41, STREAM_EVENT_STOP, 0);
            break;
        case 36:
            obj = actor_findOnPath(CMD_OBJECT_ID(cmd->arg));
            if (obj != NULL) {
                beam_sendOwnerGone(obj);
            }
            break;
        case 26:
            light_sendEvent(38, STREAM_EVENT_STOP, 0);
            break;
        case 18:
            trail_stopStream(cmd->arg.w);
            break;
        case 2:
            D_800D9920 = 0;
            break;
        case 4:
        case 5:
        case 6:
            effect_stopHomingEffect(cmdId >> 6);
            break;
        case 8:
            trail_stopScatterTrailsAndEmitters();
            break;
        case 9:
            obj = actor_findOnPath(CMD_OBJECT_ID(cmd->arg));
            if (obj == NULL) {
                return 0;
            }
            beam_sendStripMessage2(obj);
            break;
        case 10:
            prop_destroyLevelSprays();
            break;
        case 19:
            screen_fadeOutOverlays(cmd->arg.h.lo);
            break;
        case 21:
            light_sendEvent(32, STREAM_EVENT_STOP, 0);
            break;
        case 22:
            light_sendEvent(35, MSG_28, 0);
            light_sendEvent(36, MSG_28, 0);
            break;
    }
}

/* Advances script command `cmdId` to `phase`. */
s32 script_effectCommand(s32 cmdId, s32 phase, ScriptCmd *cmd) {
    switch (cmdId) {
        case 52:
            if (phase == 3) {
                flamethrower_stopJets(actor_findOnPath(CMD_OBJECT_ID(cmd->arg)));
            }
            break;

        case 50:
            if (phase == 2) {
                particle_broadcastToQuadParticles(0, MSG_53);
            } else if (phase == 3) {
                particle_broadcastToQuadParticles(0, MSG_54);
            }
            break;
        case 45:
            light_setDaylight(phase == 6);
            break;
        case 40:
            if (phase == 2) {
                light_setGroupDisabled(4, 1);
                light_setGroupDisabled(5, 0);
            } else if (phase == 3) {
                light_setGroupDisabled(4, 0);
                light_setGroupDisabled(5, 1);
            }
            break;
        case 31:
            if (phase == 5) {
                u8 buf[8];
                buf[0] = cmd->a[0].w;
                particle_broadcastToQuadParticles((s32)buf, MSG_SET_TINT);
            }
            // fallthrough
        case 30:
            if (phase == 2) {
                u8 buf2[4];
                buf2[0] = cmd->a[0].w;
                effect_sendEventToTimedEffects((s32)buf2, MSG_34);
            }
            break;
        case 29:
            if (phase == 5) {
                LightFlashEvent msg;
                msg.level = cmd->a[1].w;
                msg.id = cmd->a[0].w;
                msg.r = cmd->a[2].w;
                msg.g = cmd->a[3].w;
                msg.b = cmd->a[4].w;
                effect_sendEventToType(OBJ_TYPE_35, (s32)&msg, MSG_33);
            }
            break;
        case 28:
            if (phase == 5) {
                s32 idx = cmd->a[0].w;
                if (idx < 0 || idx >= 3) {
                    return 1;
                }
                effect_sendEventToTimedEffects((s32)&gRaySpinnerSpinPresets[idx], MSG_32);
            }
            break;
        case 11:
        case 12:
        case 13:
        case 14: {
            s32 type;
            u8 index;
            u8 param;

            type = cmdId & 0x3F;
            if (type == 11) {
                index = 1;
            } else if (type == 12) {
                index = 2;
            } else if (type == 13) {
                index = 3;
            } else if (type == 14) {
                index = 4;
            } else {
                index = 0;
            }
            if (phase == 2) {
                param = STREAM_EVENT_START;
            } else if (phase == 3) {
                param = STREAM_EVENT_STOP;
            } else {
                param = STREAM_EVENT_START;
            }
            light_sendEvent(index, param, 0);
            break;
        }
        case 17:
            effect_sendLightAndGlowEvent(cmd->a[0].w, phase == 3);
            break;
    }
}

/* Polls script command `cmdId` in `phase`; returns its status or query value. */
s32 script_effectQuery(s32 cmdId, s32 phase, s32 cmd) {
    s32 x;
    s32 result;
    s32 z;
    s32 handle;

    x = 0;
    result = 0;
    z = 0;
    switch (cmdId) {
        case 25:
            if (phase == 4) {
                u8 i;
                s8 j;
                ModelEffect *node;

                /* Done once no model effect with params.unk38 == 2 is left in the watched lists. */
                for (i = 0; i < 2; i++) {
#if VERSION >= VERSION_US
                    for (j = 0; j < 3; j++) {
                        node = (ModelEffect *)gObjectLists[i][gModelEffectTypes[j]];
                        while (node != NULL) {
                            ModelEffect *next;

                            next = (ModelEffect *)node->header.next;
                            if (node->params.unk38 == 2) {
                                return 0;
                            }
                            node = next;
                        }
                    }
#else
                    node = (ModelEffect *)gObjectLists[i][OBJ_TYPE_36];
                    while (node != NULL) {
                        ModelEffect *next;

                        next = (ModelEffect *)node->header.next;
                        if (node->params.unk38 == 2) {
                            return 0;
                        }
                        node = next;
                    }
#endif
                }
                return 1;
            }
            break;
        case 4:
        case 5:
        case 6:
            if (phase == 0 || phase == 1) {
                handle = cmdId >> 6;
                if (handle != 0) {
                    effect_getHomingEffectPos(handle, &x, &result, &z);
                    if (phase == 0) {
                        result = (x << 16) | (z & 0xFFFF);
                    }
                    return result;
                }
            }
            break;
    }
    /* port: every path that ends here leaves 4 in v0 (li v0,4 at 0x1509DBD4, for the compare with case 4), and the
       script interpreter keeps it as the query's result. Return it (question 81) */
#ifdef NATIVE_PORT
    return 4;
#endif
}
