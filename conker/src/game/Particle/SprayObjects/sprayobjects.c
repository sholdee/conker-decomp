#include <ultra64.h>

#include <math.h>
#include "conker/actor.h"
#include "conker/anim.h"
#include "conker/collision.h"
#include "conker/cutscene.h"
#include "conker/effect.h"
#include "conker/event.h"
#include "conker/game.h"
#include "conker/heap.h"
#include "conker/light.h"
#include "conker/mp.h"
#include "conker/os.h"
#include "conker/particle.h"
#include "conker/sound.h"
#include "conker/trail.h"
#include "attachmodel.h"
#include "version.h"

// matching: one struct pins the stack layout of these locals (romWord at sp+0xFC)
typedef struct {
    Vec3i pos;
    LightEffectHeader header;
    u8 pad12[0xA];
    s32 romWord; // the ROM address for the anti-tamper check, then the word read from it
} Struct150C3D5CLocals;

/* actor_setTextureScroll for character types 0x89 and 0xBA: sets tile 4's uls to 500 x (1 - r) + 2, where
 * r = taskint[0] / taskint[1] (1 when taskint[1] is 0), and its ult to 2 - (the previous uls / 3, kept in taskint[2]),
 * raised by 64 until it is not negative. */
Gfx *particle_setProgressTextureScroll(Gfx *gdl, Actor *obj) {
    s32 total;
    s32 uls;
    s32 ult;
    f32 progress;

    total = obj->taskint[1];
    progress = (total != 0) ? ((f32)obj->taskint[0] / total) : 1.0f;
    progress = 1.0f - progress;
    uls = (500.0f * progress) + 2.0f;
    ult = 2 - obj->taskint[2];
    obj->taskint[2] = uls / 3;
    while (ult < 0) {
        ult += 64;
    }
    gDPSetTileSize(gdl++, 4, uls, ult, 0x1FE, 0x03E);
    return gdl;
}

/* gActorUpdateHandlers[38], ACTOR_TYPE_BOMB. The part sets D_8009D480 and D_8009D490 (game/Collision/PartSets/partsets.c) create
 * the bombs 0x89 and 0xBA as type-38 child objects (census of 0x89: tools/dyntrace/dyntrace.sh --focus 0x89 --frames 1830 L67). */
void particle_updateBomb(Actor *obj) {
#if VERSION >= VERSION_US
    s32 index;
#endif
    s32 type;

#if VERSION >= VERSION_US
    obj->noshove |= 0x4000000;
    if ((obj->targetIndex != 0) && (obj->attach_char == 0)) {
        obj->old_xpos = movement_obj[obj->owner - 1].xpos;
        obj->old_ypos = movement_obj[obj->owner - 1].ypos;
        obj->old_zpos = movement_obj[obj->owner - 1].zpos;
        obj->targetIndex = 0;
    }
#endif

    actor_moveHorizontal(obj);
    actor_applyGravity(obj);
    actor_updateFloorAndWalls(obj, obj->old_ypos);
    actor_landNonPlayer(obj, obj->floorY);

    if (obj->shad == 0.0f) {
        obj->speed *= 0.5f;
    }

#if VERSION >= VERSION_US
    index = obj->attach_char;
    if (index != 0) {
        s32 anim;

        obj->targetIndex = index;
        anim = movement_obj[index - 1].animseq.uh;
#else
    if (obj->attach_char != 0) {
        s32 anim;

        anim = movement_obj[obj->attach_char - 1].animseq.uh;
#endif
        if (anim == 0x1F9) {
            type = 2;
        } else if (anim == 0x1FB) {
            type = 3;
        } else {
            type = 1;
        }
    } else {
        type = 0;
    }

    actor_playAnim(obj, type, 0.0f, 0.0f, 0.0f, 0.0f, 0);

    if (obj->attach_char != 0) {
        anim_copyTime(obj, &movement_obj[obj->attach_char - 1]);
    }

    if (obj->taskint[0] != 0) {
#if VERSION >= VERSION_US
        Actor *target;

        if (obj->attach_char != 0) {
            target = &movement_obj[obj->attach_char - 1];
            if (target->type == ACTOR_TYPE_INERT) {
                obj->attach_char = 0;
                obj->taskint[0] = 0;
            }
        } else {
            target = NULL;
        }
#endif

        if ((gIsMultiplayer == 0) && (gCutsceneStates[0] == 0) && (obj->attach_char == 0)) {
            obj->taskint[0] = 0;
        }

        if (gFrameTicks < obj->taskint[0]) {
            obj->taskint[0] -= gFrameTicks;
            if (gIsMultiplayer != 0) {
                mp_addZone(obj->xpos, obj->ypos, obj->zpos, 900.0f);
            }
        } else {
            ImpactBlastArgs eventData;

            eventData.pos.x = obj->xpos;
            eventData.pos.y = obj->ypos;
            eventData.pos.z = obj->zpos;
            /* port: with owner 0 the source is the 0x32C bytes before movement_obj. effect_spawnImpactBlast reads only
               type (actor_computeSize: 0, a fixed size), noshove, floorY, floorMaterial, floorTri and propNum
               (collision_initHitFromObject) of it, and writes none of it. On the N64 the fields that it reads lie in
               gRspDramStack, which the RSP never reaches there,
               and a measurement with the recordings finds them 0
               at each event; give a zeroed actor (question 63) */
#ifdef NATIVE_PORT
            if (obj->owner == 0) {
                static Actor noOwner;

                eventData.source = &noOwner;
            } else {
                eventData.source = &movement_obj[obj->owner - 1];
            }
#else
            eventData.source = &movement_obj[obj->owner - 1];
#endif
#if VERSION >= VERSION_US
            eventData.unk10 = obj->attach_char;
            if (target != NULL) {
                target->imune = target->stunned = 0;
                if (target->energy != 0) {
                    target->energy = 1;
                }
            }
            actor_runHitHandler(obj, (gIsMultiplayer != 0) ? 0xB : 0xE, &eventData);
#else
            if (obj->attach_char != 0) {
                Actor *target = &movement_obj[obj->attach_char - 1];

                target->imune = target->stunned = 0;
                if (target->energy != 0) {
                    target->energy = 1;
                }
            }
            actor_runHitHandler(obj, 0xC, &eventData); /* func_1506AB7C, slot 0xB in US */
#endif
            actor_remove(obj, 1);
        }
    }
}

/* gActorUpdateHandlers[24], ACTOR_TYPE_ROLLING (census: tools/dyntrace/dyntrace.sh --focus 0x10,0x72,0x90,0x91 --frames 2520 L49). */
void particle_updateRolling(Actor *obj) {
    f32 accel;
    f32 dist;
    s32 vol;
    f32 scale;
    u16 angle;

    accel = 0.25f;
    scale = 0.5f;
    obj->count2 = 10;
    if (obj->character_type == MODEL_POO_BALL) {
        actor_stepVector2D(0.0f, 0.0f, 0.15f, &obj->ob_slopex, &obj->ob_slopey);
        accel = 0.1f;
        if (obj->unk87 & 1) {
            obj->unk224 = obj->ypos;
        }
        obj->shadow_size = 0;
    }
    actor_accelerate(0.0f, obj, 2.0f, accel, 0);
    obj->ygrav = 3.0f;
    if (obj->character_type == MODEL_ROCKMAN) {
        scale = 0.375f;
    }
    if (obj->character_type == MODEL_BRASS_BALL) {
        scale = 1.5f;
    }
    scale *= 0.75f;
    actor_updateChaseAi(obj);
    if (obj->carried != 0) {
        actor_moveToHost(obj);
    }
    actor_updatePhysics(obj);
    obj->unkBC = (obj->xpos - obj->old_xpos) * gFrameDeltaInv;
    obj->unk148 = (obj->zpos - obj->old_zpos) * gFrameDeltaInv;
    dist = sqrtf(obj->unkBC * obj->unkBC + obj->unk148 * obj->unk148);
    if ((dist + 4.0f) + (dist + 4.0f) < obj->speed) {
        obj->speed = dist + dist;
    }
    if (obj->unk87 == 4) {
        gEventParam = 0xFF020133;
        gCurrentActor = movement_obj;
        event_playSound1Range1800();
        gCurrentActor = obj;
        obj->ob_slopex = obj->unkBC;
        obj->ob_slopey = obj->unk148;
        obj->speed = 0.0f;
    }
    obj->unk87 *= 2;
    if ((dist > 0.5f) && (obj->carried == 0)) {
        obj->fangle = actor_getDirectionAngle(obj->xpos - obj->old_xpos, obj->old_zpos - obj->zpos, 0);
    }
    if (((obj->langle - obj->fangle) - 0x4000) & 0x8000) {
        angle = obj->fangle;
    } else {
        angle = obj->fangle ^ 0x8000;
    }
    actor_turnFacing(obj, 2, angle);
    if (obj->shad > 30.0f) {
        obj->stickspeed *= 0.9f;
    } else {
        obj->stickspeed = dist + dist;
    }
    if (obj->carried != 0) {
        obj->stickspeed = 0.0f;
    }
    func_15052490(obj, obj->fangle, obj->stickspeed, (2.0f - obj->scale_xz) * scale);
    if (obj->stickspeed < 0.2f) {
        sound_stopActorSound2(obj);
    } else if (sound_isActorSound2Playing(obj) == 0) {
        if (obj->character_type == MODEL_BRASS_BALL) {
            gEventParam = 0x630;
        } else if (obj->character_type == MODEL_POO_BALL) {
            gEventParam = 0x67A;
        } else {
            gEventParam = 0x62A;
        }
        event_playSound2Range1800();
    } else {
        vol = obj->stickspeed * 2500.0f;
        if (vol > 0x6D60) {
            vol = 0x6D60;
        }
        if (obj->character_type == MODEL_POO_BALL) {
            vol >>= 1;
        }
        sound_setActorSound2Volume(obj, vol);
    }
    if (obj->stickspeed < 0.2f) {
        sound_stopActorSound2(obj);
    }
}

void func_150C3994(Actor *obj) {
    if (obj->type == 0x14) {
        if (obj->taskint[0] == 0) {
            particle_newFallingEmitter(0x2F, 1, obj->xpos, obj->ypos + 30.0f, obj->zpos, 0x7D0, 0x3E8, 0x190, 0xC8, 0xC00, 0xC00, 1, 1, 0, 0xFF, 0);
        } else {
            trail_startActorAfterimage(obj, 0x64, 0);
        }
    }
    if (obj->yspd < 0.0f) {
        if ((obj->shad > 20.0f) && (obj->spriteTexture == 0) && (obj->shad < (-20.0f * obj->yspd))) {
            sound_playActorUntracked(0x92, obj, 0x7D00, 0xC8, 0x9C4);
            obj->spriteTexture = 1;
        }
    }
    if (obj->count5 == 0) {
        obj->unk148 = 70.0f;
        if (obj->taskint[0] == 0) {
            particle_newFallingEmitter(0x2F, 1, obj->xpos, obj->ypos + 30.0f, obj->zpos, 0x898, 0x500, 0x320, 0x2BC, 0xC00, 0xC00, 0x14, 1, 0, 0xFF, 0);
            trail_spawnKind2Ring(obj->xpos, obj->ypos + 30.0f, obj->zpos, 0xFF);
            actor_runHitHandler(obj, 6, NULL);
        } else {
            trail_startActorAfterimage(obj, 0x64, 0);
        }
        sound_playActorSound1(0x1A9, obj, 0x7FFF, 0x3E8, 0x7D0);
        obj->doing_hit = 1;
        obj->doingHitTimer = 500.0f;
#if VERSION >= VERSION_US
        obj->noshove |= 0x01008000;
#else
        obj->noshove |= 0x8000;
#endif
    }
#if VERSION >= VERSION_US
    obj->imune = 0xFF;
#endif
    obj->count5++;
    if (obj->count5 >= 0xB) {
        obj->noshove &= ~0x8000;
    }
    obj->theta = (obj->langle + 0x4000) * 0.005493164f; // 360 / 65536: binary angle to degrees
    actor_updatePhysics(obj);
    obj->vtilt += obj->unk148;
    obj->unk148 *= 0.96f;
    if (((obj->shad == 0.0f) && (obj->count5 >= 0x15) && (obj->heightOffset == 0)) || (obj->ivehitit != 0) || (obj->energy == 0)) {
        particle_spawnLavaBallBurst(obj);
        sound_playActorUntracked(0x93, obj, 0x7D00, 0xC8, 0x9C4);
        actor_remove(obj, 1);
    }
}

#if VERSION >= VERSION_US
s32 particle_decodeTamperAddress(s32 value) {
    return value + 0xEDCBA988;
}
#else
/* Debug has no anti-tamper check yet: the function is empty and nothing calls it. */
s32 particle_decodeTamperAddress(void) {
}
#endif

/* Spawns a falling emitter, scattered models, a style burst, a sprite emitter and a light at obj. Called by
 * func_150C3994 and effect_removeActorWithLavaBallBurst. It also runs an anti-tamper check (below). */
void particle_spawnLavaBallBurst(Actor *obj) {
#if VERSION >= VERSION_US
    Struct150C3D5CLocals locals;
#endif

    particle_newFallingEmitter(0x2F, 1, obj->xpos, obj->ypos,
                  obj->zpos, 0x578, 0x500, 0x320, 0x4B0, 0x200, 0x200,
                  0x1E, 1, 0, 0xFF, 0);

    /* Anti-tamper check: reads the ROM word at 0xB0000340 (ROM offset 0x340, in the boot code;
       particle_decodeTamperAddress(0xC23459B8) gives the address), expects 0x0330C820; on a mismatch it
       turns heap_free into an empty function ("jr $ra; nop"), so memory is never freed. It reads the ROM,
       not code, so moved code does not fail it; tools/dyntrace switches it off too. */
#if VERSION >= VERSION_US /* debug has no anti-tamper check here */
    locals.romWord = 0xC23459B8;
    // matching: calling through a function-pointer cast makes IDO emit jalr
    ((void (*)(s32, s32 *))osPiReadIo)(particle_decodeTamperAddress(locals.romWord), &locals.romWord);
    if (locals.romWord != 0x0330C820) {
        ((s32 *)&heap_free)[0] = 0x03E00008;
        ((s32 *)&heap_free)[1] = 0;
    }
#endif

    effect_scatterModels(3, ATTACH_MODEL_0CB, obj->xpos, obj->ypos, obj->zpos, 10.0f, 1.0f,
                  2.0f, 60.0f, 3, 0x3C, -0.7f, 0xFF, 0);
    particle_spawnStyleBurst(obj->xpos, obj->ypos + 20.0f,
                  obj->zpos, 0xA, 2000.0f, 0xFF, 0);
    particle_newSpriteEmitter(obj->xpos, obj->ypos,
                  obj->zpos, 0xD, 0, 0, 0, 0, 0, 0, 0, 0, 4, 0, 0,
                  0, 0xFF, 0, 0, 0, 0x14, 0x14, 2, 0, 0, 0, 0, 0x51, 0x51,
                  0x51, 0x51, 0xA, 1, 0, 0xFF, 0xA, 0x578, 0x190, 1, 1, 0, 1,
                  0, 0, 0, 0, 0, 0xFF, 0);

#if VERSION >= VERSION_US
    locals.header.flags = 3;
    locals.header.update = -1;
    locals.header.lifetime = (math_random() % 11U) + 0xA;
    locals.header.lightType = 0;
    locals.pos.x = obj->xpos;
    locals.pos.y = obj->ypos;
    locals.pos.z = obj->zpos;
    light_createWithEffect(&locals.header, &locals.pos, (math_random() % 52U) + 0x28,
                  0xFF, 0xFF, 0x5A, 0xFF, 0, 0, 0xFF, 1);
#else
    actor_runHitHandler(obj, 7, NULL);
#endif
}
