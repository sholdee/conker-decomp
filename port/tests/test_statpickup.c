/*
 * The copy of effect_spawnStatPickup. It copies 0x18 bytes from `extra`, a 0x14-byte StatPickupData.
 * On the N64 the 4 bytes after `extra` are the start of `params` in the same frame (sp+0x68): flags, updateFunc,
 * updateFunc2 and preDrawFunc. The port edit copies them from `params`.
 *
 * The test runs the game's statcounter.c, built with the game's flags (and the address sanitizer in Debug). It defines
 * the callees of effect_spawnStatPickup and checks the 0x18 bytes of the new effect's extension.
 */
#include <ultra64.h>
#include "structs.h"
#include "conker/collision.h"
#include "conker/effect.h"
#include "conker/game.h"
#include "conker/particle.h"
#include "conker/script.h"
#include <stddef.h>
#include <stdio.h>
#include <string.h>

static u8 sTaskBits[0x1B];
u8 *gTaskDoneBits = sTaskBits;
s32 level;

static union {
    ModelEffect fx;
    u8 bytes[sizeof(ModelEffect) + 0x18];
} sEffect;
static u8 sParamsStart[4];
static int sCalls;

/* The header declares it without a prototype; the game passes the map number. */
void collision_selectMap(s32 map) {
    (void)map;
}

ZoneNode *collision_findZoneLeaf(s32 x, s32 z) {
    (void)x, (void)z;
    return NULL;
}

void math_dirFromAngles(f32 yaw, f32 pitch, f32 length, Vec3f *out) {
    (void)yaw, (void)pitch;
    out->x = length;
    out->y = 0.0f;
    out->z = 0.0f;
}

/* Named by another function of the file that the link keeps. Not called. */
void *particle_newModelParticle(ParticleSpawn *spawn, s32 maxLights, s32 lightMask, s32 extraSize, u8 owner, s32 list) {
    (void)spawn, (void)maxLights, (void)lightMask, (void)extraSize, (void)owner, (void)list;
    return NULL;
}

s32 particle_buildUniformMatrix(Mtx *mtx, ModelParticle *particle) {
    (void)mtx, (void)particle;
    return 0;
}

ModelEffect *effect_newModelEffect(EffectParams *params, s32 anim, f32 speed, s32 attachArg, s32 arg4, s32 extraSize,
                                   u8 owner, s32 list) {
    (void)anim, (void)speed, (void)attachArg, (void)arg4, (void)owner, (void)list;
    if (extraSize != 0x18) {
        return NULL;
    }
    memcpy(sParamsStart, params, sizeof(sParamsStart));
    memset(&sEffect, 0xAA, sizeof(sEffect));
    sCalls++;
    return &sEffect.fx;
}

static int check(const char *name, u8 altObjectType, u8 flags, u8 updateFunc2) {
    Vec3f pos = { 10.0f, 20.0f, 30.0f };
    const u8 *ext = sEffect.bytes + offsetof(ModelEffect, extra);
    const u8 tail[4] = { flags, 1, updateFunc2, 0 };

    sCalls = 0;
    if (effect_spawnStatPickup(&pos, 45.0f, 7, altObjectType, 2, 0xFF, 1) != &sEffect.fx || sCalls != 1) {
        fprintf(stderr, "test_statpickup: %s: no model effect\n", name);
        return 0;
    }
    if (ext[0x10] != 7 || memcmp(ext + 0x14, sParamsStart, 4) != 0 || memcmp(ext + 0x14, tail, 4) != 0) {
        fprintf(stderr, "test_statpickup: %s: bytes 0x14-0x17 are %02X %02X %02X %02X\n", name, ext[0x14], ext[0x15],
                ext[0x16], ext[0x17]);
        return 0;
    }
    return 1;
}

int main(void) {
    /* Variant 2 takes the model effect path. Dog Fish (level 7) selects updateFunc2 6. */
    level = 0;
    if (!check("plain", 0, 0x0E, 2) || !check("alternative object", 1, 0x1E, 2)) {
        return 1;
    }
    level = 7;
    if (!check("Dog Fish", 0, 0x0E, 6)) {
        return 1;
    }
    puts("test_statpickup: 3 spawns, bytes 0x14-0x17 are the start of params");
    return 0;
}
