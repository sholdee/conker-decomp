#include <ultra64.h>
#include "version.h"
#include "conker/collision.h"
#include "conker/effect.h"
#include "conker/game.h"
#include "conker/particle.h"
#include "conker/trail.h"
#include "libc/string.h"

typedef struct {
    /* 0x00 */ f32 radius;   /* particle_emitOnRandomCircle's radius */
    /* 0x04 */ s16 base;
    /* 0x06 */ u16 range;
} FxSpawnRange; // size 0x8

typedef struct {
    /* 0x00 */ f32 size;     /* particle_startKindEffect's size and lifetime */
    /* 0x04 */ s16 lifetime;
    /* 0x08 */ f32 unk8;
} FxImpactEntry; // size 0xC

/* Random ranges for one spray particle: each value is base + rand() % (range + 1) or
 * base + randf() * range. */
typedef struct {
    /* 0x00 */ u8 alphaBase;       /* TrailMotion.alpha */
    /* 0x01 */ u8 alphaRange;
    /* 0x02 */ s16 pitchBase;
    /* 0x04 */ u16 pitchRange;
    /* 0x08 */ f32 speedBase;
    /* 0x0C */ f32 speedRange;
    /* 0x10 */ s32 itemCountBase;  /* EffectTemplate.itemCount */
    /* 0x14 */ s32 itemCountRange;
    /* 0x18 */ s16 lifeBase;       /* EffectTemplate.life */
    /* 0x1A */ u16 lifeRange;
    /* 0x1C */ f32 halfWidthBase;  /* TrailMotion.halfWidth */
    /* 0x20 */ f32 halfWidthRange;
    /* 0x24 */ f32 gravityBase;    /* TrailMotion.gravity */
    /* 0x28 */ f32 gravityRange;
    /* 0x2C */ f32 chance;
} FxSprayParams; // size 0x30


/* The impact types' effect selections (effect_spawnImpact, effect_spawnImpactSprayParticle, particle_spawnYawSteam). */
const FxImpactSet gImpactSets[] = {
    { 0, 0, 0, 0, 0 },
    { 1, 1, 1, 1, 0 },
    { 2, 2, 2, 2, 0 },
    { 3, 3, 3, 3, 0 },
    { -1, -1, -1, -1, 0 },
    { 4, 4, 4, 4, 0 },
};

/* The first effect of an impact (FxImpactSet.first). */
static const FxSpawnRange gImpactFirstEffects[] = {
    { 10.0f, 10, 0 },
    { 6.0f, 8, 4 },
    { 8.0f, 10, 5 },
    { 6.0f, 7, 2 },
    { 3.0f, 3, 2 },
};

/* The spray particles of an impact (FxImpactSet.firstStyle). */
static const FxSprayParams gImpactSprays[] = {
    { 120, 0, -45, 30, 10.0f, 0.0f, 6, 0, 300, 0, 5.0f, 0.0f, 1.0f, 0.0f, 1.0f },
    { 100, 40, -50, 13, 13.99f, 3.04f, 3, 2, 45, 25, 5.0499997f, 1.1999999f, 0.9f, 0.2f, 0.5f },
    { 100, 40, -63, 8, 17.23f, 7.3599997f, 4, 2, 80, 50, 6.0f, 1.0f, 0.765f, 0.15f, 0.4f },
    { 100, 40, -46, 11, 9.48f, 1.55f, 3, 2, 60, 30, 3.82f, 2.3799999f, 0.583f, 0.12f, 0.5f },
    { 120, 120, -63, 20, 9.0f, 3.0f, 4, 1, 60, 30, 4.49f, 1.4499999f, 0.583f, 0.12f, 0.5f },
};

/* The second effect of an impact (FxImpactSet.second). */
static const FxSpawnRange gImpactSecondEffects[] = {
    { 10.0f, 10, 0 },
    { 10.0f, 15, 10 },
    { 10.0f, 15, 5 },
    { 10.0f, 15, 5 },
    { 5.0f, 15, 10 },
};

/* The particle parameters of the impact emitters (FxImpactSet.emitter, particle_spawnYawSteam below). */
const EmitterConfig gImpactEmitterConfigs[] = {
    { 10, 25, -63, 50, 5.19f, 9.849999f, 40, 30, 100, 155, 49.0f, 105.5f, -1.0780001f, 0.49400002f, 1.0f },
    { 10, 25, -48, 4, 7.0699997f, 3.9099998f, 50, 20, 100, 100, 39.5f, 65.0f, -0.57000005f, 0.07f, 0.4f },
    { 10, 25, -61, 8, 6.99f, 3.76f, 50, 20, 100, 100, 40.0f, 70.0f, -0.61f, 0.07f, 0.4f },
    { 10, 25, -53, 6, 7.0699997f, 3.9099998f, 50, 20, 100, 100, 40.0f, 60.0f, -0.57000005f, 0.07f, 0.4f },
    { 10, 25, -63, 20, 7.0699997f, 3.9099998f, 50, 20, 100, 155, 45.0f, 70.0f, -0.57000005f, 0.07f, 0.4f },
};

/* The ground impact of an impact (FxImpactSet.impact). */
static const FxImpactEntry gImpactGroundEffects[] = {
    { 60.0f, 75, 0.1f },
};


/* Spawns the effects listed for impact type `type` at `pos` on surface `hit`. */
void effect_spawnImpact(Vec3f *pos, CollisionHit *hit, s32 type, u8 owner, s32 list) {
    const FxImpactSet *set;
    u8 kind;

    kind = particle_getContextEffectKind();
    if (hit == NULL) {
        return;
    }
    set = &gImpactSets[type];
    if (set->first != -1) {
        FxSpawnPayload payload;

        payload.hit = hit;
        payload.list = list;
        payload.kind = kind;
        {
            const FxSpawnRange *spawn = &gImpactFirstEffects[set->first];

            particle_emitOnRandomCircle(pos->x, pos->y, pos->z, spawn->radius, 0, 255,
                          math_random() % (spawn->range + 1) + spawn->base, 11, type, 0.0f,
                          &payload, owner);
        }
    }
    if (set->second != -1) {
        FxSpawnPayload payload;

        payload.hit = hit;
        payload.list = list;
        payload.kind = kind;
        {
            const FxSpawnRange *spawn = &gImpactSecondEffects[set->second];

            particle_emitOnRandomCircle(pos->x, pos->y, pos->z, spawn->radius, 0, 255,
                          math_random() % (spawn->range + 1) + spawn->base, 12, type, 0.0f,
                          &payload, owner);
        }
    }
    if (set->impact != -1 && (hit->flags & 1)) {
        const FxImpactEntry *impact = &gImpactGroundEffects[set->impact];

        particle_startKindEffect(kind, impact->size, impact->unk8, impact->lifetime, pos, &hit->tri, 150, 0, owner, list);
    }
}


/* Spawn callback: launches one spray particle at (x, y, z) heading along `yaw`, with random
 * pitch and speed from the impact type's spray parameters. */
#ifdef NATIVE_PORT /* port: phase 6, callback parameter class (question 49): a callback called through EmitterCallback. x86-64 passes f32 and integer arguments in separate registers, so each f32 position of EmitterCallback is f32 here (unused parameters) */
s32 effect_spawnImpactSprayParticle(s32 shape, s32 index, f32 x, f32 y, f32 z, f32 originX, f32 originY, f32 originZ, s32 yaw, s32 baseAngle,
                  f32 radius, s32 type, f32 argC, FxSpawnPayload *payload, u8 owner) {
#else
s32 effect_spawnImpactSprayParticle(s32 shape, s32 index, f32 x, f32 y, f32 z, f32 originX, f32 originY, f32 originZ, s32 yaw, s32 baseAngle,
                  f32 radius, s32 type, s32 argC, FxSpawnPayload *payload, u8 owner) {
#endif
    const FxSprayParams *params;
    EffectTemplate18 spawn;
    TrailMotion part;
    f32 roll;
    TrailRender style;
    f32 sinYaw;
    f32 cosYaw;
    f32 speed;
    f32 horizontal;
    f32 vertical;
    s16 pitch;
    f32 sinPitch;
    f32 cosPitch;
    u32 random;
    s32 firstFlag;
    s32 secondFlag;

    {
        s32 colorFlag;

        params = &gImpactSprays[gImpactSets[type].firstStyle];
        sinYaw = math_cosBinAngleMasked(yaw);
        cosYaw = math_cosBinAngleMasked(yaw - 0x40);
        style.otherModeH = 0;
        style.setGeometryMode = 1;
        style.clearGeometryMode = 0x160600;
        style.renderMode = 1;
        style.combiner = 16;
        style.colorDither = 128;
        style.alphaDither = 32;
        style.primMode = 0;
        style.envMode = 9;
        spawn.kind = 1;
        spawn.flags = 1;
        spawn.pos.y = y;
        part.unk14 = y;
        spawn.pos.x = x;
        spawn.pos.z = z;
        part.texture = gKindSplashTextures[payload->kind];
        part.shade = 255;
        colorFlag = D_800AB404[payload->kind] ? 0x20 : 0;
        part.flags = colorFlag | 8;
    }
    roll = math_randomFloat();
    if (roll < params->chance) {
        part.flags |= 3;
        firstFlag = 6;
        secondFlag = 2;
    } else {
        firstFlag = 0;
        secondFlag = 0;
        part.flags &= ~3;
    }
    random = math_random();
    part.alpha = random % (params->alphaRange + 1) + params->alphaBase;
    random = math_random();
    pitch = random % (params->pitchRange + 1) + params->pitchBase;
    sinPitch = math_cosBinAngleMasked(pitch);
    cosPitch = math_cosBinAngleMasked(pitch - 0x40);
    speed = math_randomFloat() * params->speedRange + params->speedBase;
    horizontal = speed * sinPitch;
    part.velocity.x = horizontal * cosYaw;
    vertical = -speed * cosPitch;
    part.velocity.y = vertical;
    part.velocity.z = horizontal * sinYaw;
    random = math_random();
    spawn.itemCount = random % (params->itemCountRange + 1) + params->itemCountBase;
    random = math_random();
    spawn.life = random % (params->lifeRange + 1) + params->lifeBase;
    part.halfWidth = math_randomFloat() * params->halfWidthRange + params->halfWidthBase;
    part.gravity = math_randomFloat() * params->gravityRange + params->gravityBase;
#if VERSION >= VERSION_US
    /* port: the trail copies a whole EffectTemplate (0x1C bytes), 4 past spawn. The N64 copies stale stack bytes
       into its material, which the draw reads only with flag 0x20, and spray trails never have it; give 0
       (question 77) */
#ifdef NATIVE_PORT
    {
        EffectTemplate full;

        bcopy(&spawn, &full, sizeof(spawn));
        full.material = 0;
        trail_createMotionTrail(&full, &part, 0, 1, 8, 0, firstFlag, secondFlag, 0, 0, 0, &style, payload->hit, owner,
                                payload->list);
    }
#else
    trail_createMotionTrail(&spawn, &part, 0, 1, 8, 0, firstFlag, secondFlag, 0, 0, 0, &style, payload->hit, owner, payload->list);
#endif
#else
    trail_createMotionTrail(&spawn, &part, 1, 8, 0, firstFlag, secondFlag, 0, 0, 0, &style, payload->hit, 0, owner, payload->list);
#endif
    return 1;
}

typedef struct {
    /* 0x00 */ f32 x;
    /* 0x04 */ f32 y;
    /* 0x08 */ f32 z;
    /* 0x0C */ f32 velocityY;
    /* 0x10 */ f32 unk10;
} FxEmitterPoint; // size 0x14

typedef struct {
    /* 0x00 */ f32 scale;
    /* 0x04 */ u8 pad4[0x17];
    /* 0x1B */ u8 alpha;
    /* 0x1C */ u8 pad1C[4];
    /* 0x20 */ u8 state;     /* TrailParams.state */
} FxEmitterData;

/* Effect state passed to the callbacks in the gMotionTrailUpdateProcs / gMotionTrailHitFns handler tables. */
struct FxEmitter {
    /* 0x00 */ EffectObjHead head; /* items: FxEmitterPoint, userData: FxEmitterData */
};

/* Lowers the effect's alpha to head.tmpl.life * 8 (capped at 255) once that is below it. */
s32 effect_fadeImpactTrailByLife(FxEmitter *emitter) {
    FxEmitterData *data = emitter->head.userData;
    s32 alpha = emitter->head.tmpl.life * 8;

    if (alpha >= 256) {
        alpha = 255;
    }
    if (alpha < data->alpha) {
        data->alpha = alpha;
    }
    return 1;
}

/* Spawns a burst at the emitter's current point (at the given height): randomly one of two
 * effects, scaled from the emitter's data. */
s32 effect_spawnImpactTrailBurst(FxEmitter *emitter, f32 x, f32 y, f32 z, f32 height, CollisionTri *surface) {
    FxEmitterData *data = emitter->head.userData;
    FxEmitterPoint *points = emitter->head.items;
    Vec3f pos;
    u8 kind;
    s32 life;

    pos.x = points[emitter->head.start].x;
    pos.y = height;
    pos.z = points[emitter->head.start].z;
    kind = particle_getContextEffectKind();
    if (math_random() & 1) {
        life = math_random() % 41 + 80;
        particle_spawnKindEmitter(kind, data->scale * 6.0f, data->alpha, surface, &pos, life, 1, 1, 0, emitter->head.header.owner,
                      emitter->head.header.kind);
    } else {
        particle_spawnSquash(kind, data->scale * 1.5f, data->alpha, &pos, 1, emitter->head.header.owner, emitter->head.header.kind);
    }
    data->state = 4;
    return 1;
}

/* matching: no header declares particle_spawnSteamParticle (steam.c): modelbeam.c and blood.c were compiled with other views */
SteamParticle *particle_spawnSteamParticle(Vec3f *pos, const Vec3f *vel, u8 kind, f32 gravity, s16 lifetime, u8 alpha, f32 size, s32 hitsFloor,
                             f32 burstScale, f32 altBurstScale, u8 lit, CollisionHit *ground, s32 wobbles, s32 bounces,
                             u8 owner, s32 list);

/* Calls particle_spawnKindMark at the trail's oldest point's (x, z) at the given height, then sets the trail's
 * params.state to 4. */
s32 particle_spawnSampleKindMark(MotionTrail *state, f32 x, f32 y, f32 z, f32 height, CollisionTri *surface) {
    TrailParams *payload = state->head.userData;
    MotionTrailPoint *samples = state->head.items;
    Vec3f position;

    position.x = samples[state->head.start].pos.x;
    position.y = height;
    position.z = samples[state->head.start].pos.z;
    particle_spawnKindMark(particle_getContextEffectKind(), payload->motion.halfWidth * 7.0f, payload->motion.alpha, surface, &position,
                  state->head.header.owner, state->head.header.kind);
    payload->state = 4;
    return 1;
}

/*
 * Emitter callback (see gParticleKindCallbacks): spawns one particle_spawnSteamParticle particle at (x, y, z) moving
 * along `yaw` with a random pitch and speed, using the randomized parameters of `kind`.
 */
s32 particle_spawnYawSteam(s32 shape, s16 index, f32 x, f32 y, f32 z, f32 originX, f32 originY,
                  f32 originZ, s32 yaw, s32 baseYaw, f32 radius, s32 kind, f32 arg12,
                  FxSpawnPayload *payload, u8 fxOwner) {
    FxSpawnPayload *emitter; // matching: the owner copy, scale and entry each reserve the frame slots IDO used
    f32 scale;
    const s8 *entry;
    Vec3f position;
    Vec3f velocity;
    const EmitterConfig *config;

    emitter = payload;
    scale = 1.0f;
    entry = &gImpactSets[kind].emitter;
    config = &gImpactEmitterConfigs[*entry];
    position.x = x;
    position.y = y;
    position.z = z;
    math_dirFromBinAngles(yaw, (math_random() % (config->pitchRange + 1)) + config->pitch,
                  math_randomFloat() * config->speedRange + config->speed, &velocity);
    particle_spawnSteamParticle(&position, &velocity, emitter->kind,
                  math_randomFloat() * config->gravityRange + config->gravity,
                  (math_random() % (config->lifetimeRange + 1)) + config->lifetime,
                  (math_random() % (config->alphaRange + 1)) + config->alpha,
                  math_randomFloat() * config->sizeRange + config->size,
                  math_randomFloat() < config->floorHitChance, scale, scale, 1, emitter->hit, 1, 0, fxOwner,
                  emitter->list);
    return 1;
}

/*
 * Returns this view's 4 vertices for the quad (initializing both buffers from the template
 * when freshly allocated), placed at the particle's position and rotated by the view's
 * gCameraAngleSines/gCameraAngleCosines factors; NULL if no buffer is available.
 */
Vtx *particle_buildQuadParticleBillboard(DefParticleHead *particle, s16 view) {
    Vtx *vtx;
    Vtx *result;
    f32 width;
    f32 height;
    f32 offsetZ;
    f32 offsetX;
    u8 fresh;

    particle_getViewBuffer(particle->vtxBuffers, view, 0x40, &vtx, &fresh);
    result = vtx;
    if (vtx != NULL) {
        if (fresh) {
            memcpy(particle->vtxBuffers[view], particle->vtxTemplate, 0x40);
            memcpy(particle->vtxBuffers[view] + 4, particle->vtxTemplate, 0x40);
        }
    } else {
        return NULL;
    }

    width = particle->def.size.width * particle->def.scale.x;
    height = particle->def.size.height * particle->def.scale.y;
    offsetZ = gCameraAngleSines[view] * width;
    offsetX = gCameraAngleCosines[view] * width;

    vtx[0].v.flag = 0;
    vtx[1].v.flag = 0;
    vtx[2].v.flag = 0;
    vtx[3].v.flag = 0;
    vtx[0].v.ob[0] = vtx[3].v.ob[0] = particle->def.pos.x + offsetX;
    vtx[0].v.ob[1] = vtx[1].v.ob[1] = particle->def.pos.y;
    vtx[0].v.ob[2] = vtx[3].v.ob[2] = particle->def.pos.z - offsetZ;
    vtx[1].v.ob[0] = vtx[2].v.ob[0] = particle->def.pos.x - offsetX;
    vtx[2].v.ob[1] = vtx[3].v.ob[1] = particle->def.pos.y + height;
    vtx[1].v.ob[2] = vtx[2].v.ob[2] = particle->def.pos.z + offsetZ;

    return result;
}

/* Grows the quad's width and height by def.scale.x per second (gFrameDelta = frame time). */
s32 particle_growQuadParticle(DefParticleHead *particle) {
    f32 growth = particle->def.scale.x * gFrameDelta;

    particle->def.size.width += growth;
    particle->def.size.height += growth;
    return 1;
}

/* Caps def.alpha at def.lifetime * 16 once the lifetime drops below 16. */
s32 particle_fadeQuadParticleByLife(DefParticleHead *particle) {
    s16 limit = 255;

    if (particle->def.lifetime < 16) {
        limit = particle->def.lifetime * 16;
    }
    if (limit < particle->def.alpha) {
        particle->def.alpha = limit;
    }
    return 1;
}
