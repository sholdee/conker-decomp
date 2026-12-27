/* actor_hitSpawnFlamethrower stores an ActorRef and the two animations behind a TimedEffect, and
   flamethrower_spawnControllerFlame copies the animations from there into the flame. The ActorRef has 7 bytes of
   padding at its end at 64 bits and 3 at 32 bits. With 3 as a literal, the copy starts 4 bytes early at 64 bits, so
   flamethrower_checkOwnerAlive drops the flame in the second animation. The 32-bit builds pass either way. */
#include <stdio.h>
#include <string.h>
#include "conker/actor.h"
#include "conker/effect.h"
#include "conker/flamethrower.h"
#include "conker/light.h"
#include "conker/sound.h"
#include "effects.h"

#define FIRST 100
#define SECOND 200

static union {
    f64 align;
    u8 bytes[0x100];
} controller;
static union {
    f64 align;
    EffectObjHead head;
    u8 bytes[0x200];
} flame;
static union {
    f64 align;
    u8 bytes[0x400];
} flameData;

void *effect_newTimedEffect(s16 timer, s8 expire, s8 tick, s8 draw, u8 flags, u8 set, s32 size, u8 owner, s32 list) {
    (void)timer, (void)expire, (void)tick, (void)draw, (void)flags, (void)set, (void)size, (void)owner, (void)list;
    return controller.bytes;
}
void *effect_newEffectObj(EffectTemplate *header, s32 dataSize, s32 itemSize, s32 update, s32 update2, s32 draw,
                          s32 maxLights, s32 lightMask, CollisionHit *hit, u8 owner, s32 list) {
    (void)header, (void)dataSize, (void)itemSize, (void)update, (void)update2, (void)draw, (void)maxLights;
    (void)lightMask, (void)hit, (void)owner, (void)list;
    flame.head.userData = flameData.bytes;
    return &flame;
}

void math_transformOffsets(const Vec3f **offsets, Vec3f **results, void *mtx, s32 count) {
    (void)mtx;
    for (s32 i = 0; i < count; i++) {
        *results[i] = *offsets[i];
    }
}
LightEffect *light_createWithEffect(LightEffectHeader *header, Vec3i *position, s32 radius, s32 r, s32 g, s32 b,
                                    u8 lightMask, u8 disabled, s32 size, u8 owner, s32 list) {
    (void)header, (void)position, (void)radius, (void)r, (void)g, (void)b, (void)lightMask, (void)disabled, (void)size;
    (void)owner, (void)list;
    return NULL;
}
u16 sound_play(s32 sound, u16 volume, u8 pan, s16 cents, u8 mix) {
    (void)sound, (void)volume, (void)pan, (void)cents, (void)mix;
    return 0;
}

int main(void) {
    static Actor actor;
    static MtxF bones[32];
    static const struct { u16 animation; s32 alive; } steps[] = { { FIRST, 1 }, { SECOND, 1 }, { 300, 0 }, { 0, 0 } };
    FlameAliveAnims animations = { { FIRST, SECOND } };
    int failed = 0;

    actor.ob_matrix_ptr = bones;
    actor.unique_id = 9;
    actor_hitSpawnFlamethrower(&actor, &animations);
    flamethrower_spawnControllerFlame((FlamethrowerController *)controller.bytes);
    for (unsigned i = 0; i < sizeof(steps) / sizeof(steps[0]); i++) {
        s32 alive;

        actor.animseq.uh = steps[i].animation;
        alive = flamethrower_checkOwnerAlive((CharacterFlamethrowerActor *)&flame);
        if (alive != steps[i].alive) {
            fprintf(stderr, "owner animation %d: alive %d, expected %d\n", steps[i].animation, alive, steps[i].alive);
            failed = 1;
        }
    }
    return failed;
}
