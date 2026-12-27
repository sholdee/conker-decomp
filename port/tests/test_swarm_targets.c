#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "conker/collision.h"
#include "effects.h"
#include "conker/effect.h"
#include "conker/math.h"
#include "conker/sound.h"
#include "conker/swarm.h"
#include "conker/view.h"

EffectHeader *gObjectLists[2][OBJ_TYPE_COUNT];
TextureDesc *gEffectAnimTextures[7];
s32 gFrameTicks = 2;
s32 gScreenLayout;
MtxF gViewMatrices[4];
static RenderView view;
RenderView *gViews = &view;
static Vec3f center;
static unsigned randomCalls;

/* The port hook of the swarm template (port/src/replay/oracle.c). It gives the stale bytes of the cutscene spawn at logic
   frame 2,585 of the Barn to Cog Land reference: steer 0xBE11929C (timer 12), subX 0xBE, subZ 0x7E, subY 0x75. */
static const unsigned char staleSwarm[7] = { 0xBE, 0x11, 0x92, 0x9C, 0xBE, 0x7E, 0x75 };
static unsigned staleCalls;
void port_staleBytes(unsigned site, unsigned char *bytes, unsigned size);
void port_staleBytes(unsigned site, unsigned char *bytes, unsigned size) {
    if (site != 1 || size != sizeof(staleSwarm)) {
        fprintf(stderr, "stale read of site %u, %u bytes; expected site 1, 7 bytes\n", site, size);
        abort();
    }
    memcpy(bytes, staleSwarm, size);
    staleCalls++;
}

void *effect_newObject(s32 type, s32 list, s32 size, s32 align, s32 owner, s32 mode) {
    (void)align;
    (void)owner;
    (void)mode;
    EffectHeader *effect = calloc(1, (size_t)size);
    if (!effect) {
        abort();
    }
    effect->next = gObjectLists[list][type];
    gObjectLists[list][type] = effect;
    return effect;
}

u32 math_random(void) {
    randomCalls++;
    return 0;
}

f32 math_sinBinAngle(u8 angle) {
    if (angle != 0) abort();
    return 0.0f;
}

f32 math_cosBinAngle(u8 angle) {
    if (angle != 0) abort();
    return 1.0f;
}

s32 view_testCylinderInView(RenderView *renderView, MtxF matrix, f32 x, f32 y, f32 z,
                           f32 radius, f32 height, f32 farDist) {
    (void)renderView;
    (void)matrix;
    (void)radius;
    (void)height;
    (void)farDist;
    center = (Vec3f){ x, y, z };
    return 1;
}

u16 sound_playAt(s32 sound, u16 volume, s16 cents, u8 mix, s32 arg4,
                 s16 x, s16 y, s16 z, s16 nearDistance, s16 farDistance) {
    (void)sound; (void)volume; (void)cents; (void)mix; (void)arg4;
    (void)x; (void)y; (void)z; (void)nearDistance; (void)farDistance;
    abort();
}

void sound_setVoiceSpatial(u16 handle, u16 volume, s16 cents, u8 mix, s32 arg4,
                           s16 x, s16 y, s16 z, s16 nearDistance, s16 farDistance) {
    (void)handle; (void)volume; (void)cents; (void)mix; (void)arg4;
    (void)x; (void)y; (void)z; (void)nearDistance; (void)farDistance;
    abort();
}

static int expectCenter(u8 tag, const char *scenario, f32 x, f32 y, f32 z) {
    swarm_updateSwarm(swarm_findByTag(tag), 0, 0, 0);
    if (center.x == x && center.y == y && center.z == z) {
        return 1;
    }
    fprintf(stderr, "%s, tag %u: got (%g, %g, %g), expected (%g, %g, %g)\n",
            scenario, tag, center.x, center.y, center.z, x, y, z);
    return 0;
}

int main(void) {
    static const s32 barn[][3] = {
        { -1759, 321, -785 }, { 3493, 902, 3649 }, { -682, 1336, -724 },
        { 1299, 47, -4838 }, { 536, 3540, -1660 },
    };
    for (u8 tag = 1; tag <= sizeof(barn) / sizeof(barn[0]); tag++) {
        const s32 *xyz = barn[tag - 1];
        swarm_createSwarm(0, NULL, tag, xyz[0], xyz[1], xyz[2], 0, 32767, 255, 0, 0);
        if (!expectCenter(tag, "fixed spawn target", xyz[0], xyz[1], xyz[2])) {
            return 1;
        }
    }

    f32 sceneTarget[] = { -1711, 119, -753 };
    swarm_createSwarm(0, sceneTarget, 255, -1711, 119, -753, 0, 1647, 14, 0, 2);
    if (!expectCenter(255, "moving spawn target", -1711, 119, -753)) {
        return 1;
    }
    sceneTarget[2] = -721;
    if (!expectCenter(255, "moving target advances", -1711, 119, -737)) {
        return 1;
    }

    f32 playerTarget[] = { -1759, 289, -785 };
    swarm_setTarget(1, playerTarget, -23);
    if (!expectCenter(1, "follow an actor", -1759, 305, -785)) {
        return 1;
    }
    swarm_setTargetPoint(1, -1759, 305, -817, 19);
    if (!expectCenter(1, "return to a fixed target", -1759, 305, -801)) {
        return 1;
    }
    /* SwarmMemberState stores the swarm address in the four bytes of BillboardTemplate.unk4 on both builds.
       The stale-read hook supplies the unwritten fields once per swarm in N64 byte order. */
    staleCalls = 0;
    swarm_createSwarm(2, NULL, 23, -400, 200, 800, 0, 32767, 255, 0, 0);
    if (staleCalls != 1) {
        fprintf(stderr, "swarm_createSwarm made %u stale reads, expected 1\n", staleCalls);
        return 1;
    }
    EffectHeader *member = gObjectLists[0][OBJ_TYPE_3B];
    unsigned memberCount = 0;
    while (member) {
        struct {
            TextureDesc *anim;
            u32 swarm;
            s32 steer;
            s16 frame, frameStep, x, y, z, velX, velZ, angle;
            u8 subX, subZ, subY;
            s8 callback;
        } state;
        memcpy(&state, member + 1, sizeof(state));
        if ((unsigned)state.steer != 0xBE11929Cu || state.subX != 0xBE || state.subZ != 0x7E || state.subY != 0x75 ||
            state.callback != 6) {
            fprintf(stderr, "swarm member starts with steer 0x%x, fractions (x %u, z %u, y %u), callback %d\n",
                    (unsigned)state.steer, state.subX, state.subZ, state.subY, state.callback);
            return 1;
        }
        memberCount++;
        member = member->next;
    }
    if (memberCount != 2 || randomCalls != 8) {
        fprintf(stderr, "spawned %u swarm members with %u RNG calls\n", memberCount, randomCalls);
        return 1;
    }

    for (unsigned type = 0; type < OBJ_TYPE_COUNT; type++) {
        EffectHeader *effect = gObjectLists[0][type];
        while (effect) {
            EffectHeader *next = effect->next;
            free(effect);
            effect = next;
        }
    }
    return 0;
}
