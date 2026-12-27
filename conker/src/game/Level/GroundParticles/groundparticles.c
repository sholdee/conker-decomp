#include <ultra64.h>
#include "version.h"
#include "conker/camera.h"
#include "conker/collision.h"
#include "conker/level.h"
#include "conker/particle.h"

static const Vec3f D_80096550 = { -21.0f, 1631.0f, -1535.0f };

#if VERSION >= VERSION_US
void level_spawnLightAlphaModel(LightEffect *effect) {
#else
ModelParticle *level_spawnLightAlphaModel(LightEffect *effect) {
#endif
    ModelParticle *ret;
    s32 i;
    struct {
        LightEffect *saved; // matching: kept below the spawn template on the stack
        ParticleSpawn78 payload;
    } stack;

    stack.payload.radius = 1.0f;
    stack.payload.elasticity = 1.0f;
    stack.payload.sizeXZ = 1.0f;
    stack.payload.sizeY = 1.0f;
    stack.payload.rot.x = 0.0f;
    stack.payload.rot.y = 0.0f;
    stack.payload.rot.z = 0.0f;
    stack.payload.scale.x = 1.0f;
    stack.payload.scale.y = 1.0f;
    stack.payload.scale.z = 1.0f;
    stack.payload.pos.x = 0.0f;
    stack.payload.pos.y = 0.0f;
    stack.payload.pos.z = 0.0f;
    stack.payload.vel.x = 0.0f;
    stack.payload.vel.y = 0.0f;
    stack.payload.vel.z = 0.0f;
    stack.payload.rotVel.x = 0.0f;
    stack.payload.rotVel.y = 0.0f;
    stack.payload.rotVel.z = 0.0f;
    stack.payload.gravity = 0.0f;
#if VERSION >= VERSION_US
    stack.payload.flags = 0xC0500;
#else
    stack.payload.flags = 0x700;
#endif
    stack.payload.lifetime = 0x12C;
    stack.payload.model = 0x21;
    stack.saved = effect;
    stack.payload.variant = 0;

    collision_selectMap(0);
    stack.payload.zone = collision_findZoneLeaf(D_80096550.x, D_80096550.z);
    stack.payload.alpha = 0xFF;
    stack.payload.updateFn = 0;
    stack.payload.update2Fn = 6;
    stack.payload.floorHitFn = 0;
    stack.payload.floorType3Fn = 0;
    stack.payload.wallHitFn = 0;
    stack.payload.destroyFn = 0;
    stack.payload.squashFn = 0;
    stack.payload.matrixFn = 3;
    stack.payload.lightMode = 0;
    stack.payload.owner = NULL;
    stack.payload.ownerId = 0;
    stack.payload.fadeStart = 1;
    stack.payload.fadeRate = 0xFF;

    /* port: the particle copies a whole ParticleSpawn (0x7C bytes), 4 past payload. The N64 copies stale stack bytes
       into sound, which only update 5 and 22, update2 7 and destroy 2 read, and this model uses update2 6; give 0
       (question 77) */
#ifdef NATIVE_PORT
    {
        ParticleSpawn full;

        bcopy(&stack.payload, &full, sizeof(stack.payload));
        full.sound = 0;
#ifdef NATIVE_PORT /* port: phase 6, literal size (question 49): the light pointer follows the model particle */
        ret = particle_newModelParticle(&full, 0, 0, sizeof(stack.saved), 0xFF, 1);
#else
        ret = particle_newModelParticle(&full, 0, 0, 4, 0xFF, 1);
#endif
    }
#else
    ret = particle_newModelParticle(&stack.payload, 0, 0, 4, 0xFF, 1);
#endif
    if (ret != NULL) {
        memcpy(ret + 1, &stack.saved, sizeof(stack.saved));
#if VERSION >= VERSION_US
        for (i = 0; i < 2; i = (i + 1) & 0xFF) {
            memcpy(&ret->mtx[i], &gIdentityMtx, sizeof(Mtx));
        }
#endif
    }
#if VERSION == VERSION_DEBUG
    return ret;
#endif
}
