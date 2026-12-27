#include <ultra64.h>
#include <math.h>
#include "conker/collision.h"
#include "conker/effect.h"
#include "conker/game.h"
#include "conker/heap.h"
#include "conker/particle.h"
#include "conker/trail.h"
#include "conker/weapon.h"
#include "version.h"

/* matching: no header declares particle_spawnSteamParticle (steam.c): modelbeam.c and blood.c were compiled with other views */
SteamParticle *particle_spawnSteamParticle(Vec3f *pos, const Vec3f *vel, u8 kind, f32 gravity, s16 lifetime, u8 alpha, f32 size, s32 hitsFloor,
                             f32 burstScale, f32 altBurstScale, u8 lit, CollisionHit *ground, s32 wobbles, s32 bounces,
                             u8 owner, s32 list);

/*
 * Most configs below store random ranges as base/range pairs: an integer field is
 * (math_random() % (range + 1)) + base and a float field is math_randomFloat() * range + base
 * (a random float). Angles are 256-step binary angles; math_cosBinAngleMasked is their cosine.
 */

/* Builds a cone basis from a triangle: the axes are two triangle edges, the direction is its normal,
 * flipped to face the same side as source->normal. */
void particle_initConeFromTri(TriangleSource *source, ConeBasis *cone) {
    cone->flags = 2;
    cone->spread = source->spread;
    if (math_getTriEdges(&source->triangle, &cone->axis0, &cone->axis1, &cone->direction) != 0) {
        if (math_vec3Dot(&cone->direction, &source->normal) < 0.0f) {
            cone->direction.x = -cone->direction.x;
            cone->direction.y = -cone->direction.y;
            cone->direction.z = -cone->direction.z;
        }
    }
}

/* Finishes whatever parts of the cone basis are still missing; returns 0 if a vector is degenerate. */
s32 particle_completeConeBasis(ConeBasis *cone) {
    if (!(cone->flags & 1)) {
        if (math_vec3Normalize(&cone->direction, &cone->direction, NULL, NULL) == 0) {
            return 0;
        }
        cone->direction.x *= 1000.0f;
        cone->direction.y *= 1000.0f;
        cone->direction.z *= 1000.0f;
        cone->flags |= 1;
    }
    if (!(cone->flags & 2)) {
        if (math_buildPerpendicularBasis(&cone->direction, &cone->axis0, &cone->axis1) == 0) {
            return 0;
        }
        cone->flags |= 2 | 4;
    }
    if (!(cone->flags & 4)) {
        if (math_vec3Normalize(&cone->axis0, &cone->axis0, NULL, NULL) == 0) {
            return 0;
        }
        if (math_vec3Normalize(&cone->axis1, &cone->axis1, NULL, NULL) == 0) {
            return 0;
        }
        cone->flags |= 4;
    }
    return 1;
}

/* Picks a random direction inside the cone and scales it by `speed`. */
void particle_getRandomConeDir(ConeBasis *cone, f32 speed, Vec3f *out) {
    f32 second;
    f32 first;

    math_dirFromBinAngleXZ(math_random() & 0xFF, math_randomFloat() * cone->spread, &first, &second);
    out->x = (((cone->axis0.x * first) + (cone->axis1.x * second)) + cone->direction.x) * speed;
    out->y = (((cone->axis0.y * first) + (cone->axis1.y * second)) + cone->direction.y) * speed;
    out->z = (((cone->axis0.z * first) + (cone->axis1.z * second)) + cone->direction.z) * speed;
}

/* Spawns a random number of particles from config->position, each moving in a random direction inside
 * the cone around `direction` (scaled by 1000 here) spanned by axis0/axis1. */
void particle_spawnJetSpray(JetSpray *config, Vec3f *direction, Vec3f *axis0, Vec3f *axis1, f32 spread, u8 owner, s32 list) {
    s32 count;
    f32 velocity[3];
    f32 second;
    f32 first;
    f32 speed;

    direction->x *= 1000.0f;
    direction->y *= 1000.0f;
    direction->z *= 1000.0f;

    count = (math_random() % (config->countRange + 1)) + config->countBase;
    while (count != 0) {
        speed = (math_randomFloat() * config->speedRange) + config->speedBase;
        math_dirFromBinAngleXZ(math_random() & 0xFF, math_randomFloat() * spread, &first, &second);
        velocity[0] = ((axis0->x * first) + (axis1->x * second) + direction->x) * speed;
        velocity[1] = ((axis0->y * first) + (axis1->y * second) + direction->y) * speed;
        velocity[2] = ((axis0->z * first) + (axis1->z * second) + direction->z) * speed;
        particle_burstAlongDir(&config->pos, velocity,
                      (math_randomFloat() * config->sizeRange) + config->sizeBase,
                      (math_randomFloat() * config->sizeSlopeRange) + config->sizeSlopeBase,
                      (math_random() % (config->particleCountRange + 1)) + config->particleCountBase,
                      config->spread, config->drag, config->gravityBase, config->gravityRange,
                      config->delayBase, config->delayRange, config->alphaBase, config->alphaRange,
                      config->fadeStart, config->fadeOutStart, config->eventFunc, owner, list);
        count--;
    }
}

void particle_spawnDirectedJetSpray(DirectedJetSpray *emitter, u8 owner, s32 list) {
    Vec3f axis0;
    Vec3f axis1;

    if (math_buildPerpendicularBasis(&emitter->direction, &axis0, &axis1) != 0) {
        particle_spawnJetSpray(&emitter->spray, &emitter->direction, &axis0, &axis1, emitter->spread, owner, list);
    }
}

void particle_spawnSurfaceJetSpray(SurfaceJetSpray *emitter, u8 owner, s32 list) {
    Vec3f axis0;
    f32 length0;
    f32 inverse0;
    Vec3f axis1;
    f32 length1;
    f32 inverse1;
    Vec3f normal;
    f32 normalLength;
    f32 normalInverse;

    if (math_getTriEdges(&emitter->source.triangle, &axis0, &axis1, &normal) != 0) {
        math_vec3Normalize(&axis0, &axis0, &length0, &inverse0);
        math_vec3Normalize(&axis1, &axis1, &length1, &inverse1);
        math_vec3Normalize(&normal, &normal, &normalLength, &normalInverse);
        if (math_vec3Dot(&normal, &emitter->source.normal) < 0.0f) {
            normal.x = -normal.x;
            normal.y = -normal.y;
            normal.z = -normal.z;
        }
        particle_spawnJetSpray(&emitter->spray, &normal, &axis0, &axis1, emitter->source.spread, owner, list);
    }
}

void particle_spawnJetSprayBursts(JetSpraySpec *config, u8 owner, s32 list) {
    s32 count;

    count = (math_random() % (config->spray.countRange + 1)) + config->spray.countBase;
    while (count != 0) {
        particle_burstAtYawPitch(&config->spray.pos,
                      (math_random() % (config->angles.yawRange + 1)) + config->angles.yawBase,
                      (math_random() % (config->angles.pitchRange + 1)) + config->angles.pitchBase,
                      (math_randomFloat() * config->spray.speedRange) + config->spray.speedBase,
                      (math_randomFloat() * config->spray.sizeRange) + config->spray.sizeBase,
                      (math_randomFloat() * config->spray.sizeSlopeRange) + config->spray.sizeSlopeBase,
                      (math_random() % (config->spray.particleCountRange + 1)) + config->spray.particleCountBase,
                      config->spray.spread, config->spray.drag, config->spray.gravityBase, config->spray.gravityRange,
                      config->spray.delayBase, config->spray.delayRange, config->spray.alphaBase,
                      config->spray.alphaRange, config->spray.fadeStart, config->spray.fadeOutStart,
                      config->spray.eventFunc, owner, list);
        count--;
    }
}

void particle_spawnDropSprayOnTri(TriangleSource *source, DropSpray *config, CollisionHit *ground, u8 owner, s32 list) {
    ConeBasis cone;

    particle_initConeFromTri(source, &cone);
    particle_spawnDropSpray(&cone, config, ground, owner, list);
}

/* Spawns a random number of particles, each moving in a random direction inside the cone. */
void particle_spawnDropSpray(ConeBasis *cone, DropSpray *config, CollisionHit *ground, u8 owner, s32 list) {
    s32 count;
    Vec3f velocity;

    if (particle_completeConeBasis(cone) != 0) {
        count = (math_random() % (config->countRange + 1)) + config->countBase;
        while (count != 0) {
            particle_getRandomConeDir(cone, (math_randomFloat() * config->speedRange) + config->speedBase, &velocity);
            particle_spawnSteamParticle(&config->pos, &velocity, config->kind,
                          (math_randomFloat() * config->gravityRange) + config->gravityBase,
                          (math_random() % (config->lifeRange + 1)) + config->lifeBase,
                          (math_random() % (config->alphaRange + 1)) + config->alphaBase,
                          (math_randomFloat() * config->sizeRange) + config->sizeBase,
                          math_randomFloat() < config->floorHitChance, 1.4f, 1.4f, 1, ground, config->wobbles,
                          math_randomFloat() < config->bounceChance, owner, list);
            count--;
        }
    }
}

/* Like particle_spawnDropSpray, but each direction is a random yaw/pitch from `angles`. */
void particle_spawnDropSprayAtAngles(AngleRange *angles, DropSpray *config, CollisionHit *ground, u8 owner, s32 list) {
    s32 count;
    Vec3f velocity;

    count = (math_random() % (config->countRange + 1)) + config->countBase;
    while (count != 0) {
        math_dirFromBinAngles((math_random() % (angles->yawRange + 1)) + angles->yawBase,
                      (math_random() % (angles->pitchRange + 1)) + angles->pitchBase,
                      (math_randomFloat() * config->speedRange) + config->speedBase,
                      &velocity);
        particle_spawnSteamParticle(&config->pos, &velocity, config->kind,
                      (math_randomFloat() * config->gravityRange) + config->gravityBase,
                      (math_random() % (config->lifeRange + 1)) + config->lifeBase,
                      (math_random() % (config->alphaRange + 1)) + config->alphaBase,
                      (math_randomFloat() * config->sizeRange) + config->sizeBase,
                      math_randomFloat() < config->floorHitChance, 1.4f, 1.4f, 1, ground, config->wobbles,
                      math_randomFloat() < config->bounceChance, owner, list);
        count--;
    }
}

/* Spawns a random number of pieces in random directions around config->origin; each picks a random
 * entry of the variant tables and gets a copy of config->extraData. */
void particle_spawnDebrisScatter(DebrisScatter *config, AngleRange *angles, u8 owner, s32 list) {
    s32 count;
    ParticleSpawn spawn;
    s16 yaw;
    s16 pitch;

    spawn.scale.x = 1.0f;
    spawn.scale.y = 1.0f;
    spawn.scale.z = 1.0f;
    spawn.rotVel.y = 0.0f;
#if VERSION >= VERSION_US
    spawn.flags = 0x1 | 0x8 | 0x20 | 0x40 | 0x80 | 0x100 | ((config->flags & 1) ? 0x800 : 0) | 0x2000 | 0x10000;
#else
    spawn.flags = 0x1 | 0x8 | 0x20 | 0x40 | 0x80 | 0x100 | 0x200 | 0x800 | 0x2000 | 0x10000;
#endif
    spawn.variant = 0;
    spawn.zone = 0;
    spawn.alpha = 0xFF;
    spawn.update2Fn = 0;
    spawn.floorType3Fn = 0;
    spawn.wallHitFn = 0;
    spawn.destroyFn = 0;
    spawn.squashFn = 0;
    spawn.matrixFn = 2;
    spawn.drawFn = -1;
    spawn.lightMode = 0;
    spawn.owner = 0;
    spawn.ownerId = 0;
    spawn.fadeStart = 12;
    spawn.fadeRate = 21;
#if VERSION < VERSION_US
    spawn.unk71 = 0;
#endif
    spawn.sound = 0;
    count = (math_random() % (config->countRange + 1)) + config->countBase;
    while (count != 0) {
        yaw = (math_random() % (angles->yawRange + 1)) + angles->yawBase;
        pitch = (math_random() % (angles->pitchRange + 1)) + angles->pitchBase;
        if (math_randomFloat() < config->floorHitChance) {
            spawn.updateFn = 13;
            spawn.floorHitFn = config->floorHitFn;
        } else {
            spawn.updateFn = 8;
            spawn.floorHitFn = 0;
        }
        spawn.elasticity = (math_randomFloat() * config->elasticityRange) + config->elasticityBase;
        spawn.rot.x = math_randomFloat() * 360.0f;
        spawn.rot.y = math_randomFloat() * 360.0f;
        spawn.rot.z = math_randomFloat() * 360.0f;
        math_dirFromBinAngles(yaw, pitch, (math_randomFloat() * config->speedRange) + config->speedBase, &spawn.vel);
        spawn.rotVel.x = (math_randomFloat() * (config->spin + config->spin)) - config->spin;
        spawn.rotVel.z = (math_randomFloat() * (config->spin + config->spin)) - config->spin;
        spawn.gravity = (math_randomFloat() * config->gravityRange) + config->gravityBase;
        spawn.lifetime = (math_random() % (config->lifetimeRange + 1)) + config->lifetimeBase;
        math_dirFromBinAngles(yaw, pitch, config->radius, &spawn.pos);
        spawn.pos.x += config->origin.x;
        spawn.pos.y += config->origin.y;
        spawn.pos.z += config->origin.z;
        {
        u32 variant;
        variant = math_random() % config->variantCount;
        spawn.model = config->variantIds[variant];
        spawn.sizeY = (config->scaleBase + (math_randomFloat() * config->scaleRange)) * config->variantScales[variant];
        spawn.sizeXZ = spawn.sizeY;
        spawn.radius = config->radiusScale * spawn.sizeXZ;
        {
            ModelParticle *piece;

#if VERSION >= VERSION_US
            piece = particle_newModelParticleWithFloor(&spawn, (config->flags & 1) ? 3 : 0, 0xFF, config->floor, config->extraSize,
                          owner, list);
#else
            piece = particle_newModelParticleWithFloor(&spawn, 3, 0xFF, config->floor, config->extraSize, owner, list);
#endif
            if (config->extraSize > 0 && piece != NULL) {
                memcpy(piece + 1, config->extraData, config->extraSize);
            }
        }
        }
        count--;
    }
}

/* Like particle_spawnDebrisScatter, but the variant tables are passed in and each variant is used at most once. */
#if VERSION >= VERSION_US
void particle_spawnDebrisSpray(DebrisSpray *config, const s32 *variantIds, const f32 *variantScales, s32 variantCount, void *extraData, s32 extraSize, u8 variant, u8 hasLifetime, s8 drawFn, CollisionHit *floor, f32 radius, u8 argB, u8 argC, u8 owner, s32 list) {
#else
void particle_spawnDebrisSpray(DebrisSpray *config, const s32 *variantIds, const f32 *variantScales, s32 variantCount, void *extraData, s32 extraSize, u8 variant, u8 hasLifetime, s8 drawFn, CollisionHit *floor, f32 radius, u8 argB, u8 owner, s32 list) {
#endif
    u8 *used;
    ParticleSpawn spawn;
    s32 remaining;
    s32 count;
    s32 slot;
    s32 done;
    s16 yaw;
    s16 pitch;

    used = allocate_memory(variantCount, 2, 2, 1);
    if (used != NULL) {
        {
        s32 i;
        for (i = 0; i < variantCount; i++) {
            used[i] = FALSE;
        }
        }
        remaining = variantCount;
        spawn.radius = 1.0f;
        spawn.scale.x = 1.0f;
        spawn.scale.y = 1.0f;
        spawn.scale.z = 1.0f;
        spawn.elasticity = 0.5610000491f;
        spawn.rotVel.y = 0.0f;
#if VERSION >= VERSION_US
        spawn.flags = 0x8 | 0x20 | 0x40 | (hasLifetime ? 0x80 : 0) | 0x100 | 0x800 | 0x1000 | 0x2000 | 0x10000 | (argB ? 0x4000 : 0) | (argC ? 0x100000 : 0);
#else
        spawn.flags = 0x8 | 0x20 | 0x40 | (hasLifetime ? 0x80 : 0) | 0x100 | 0x200 | 0x800 | 0x1000 | 0x2000 | 0x10000 | (argB ? 0x4000 : 0);
#endif
        count = (math_random() % (config->countRange + 1)) + config->countBase;
        if (variantCount < count) {
            count = variantCount;
        }
        spawn.variant = variant;
        spawn.zone = 0;
        spawn.alpha = 0xFF;
        spawn.update2Fn = 0;
        spawn.floorType3Fn = 0;
        spawn.wallHitFn = 0;
        spawn.destroyFn = 0;
        spawn.squashFn = 0;
        spawn.matrixFn = 2;
        spawn.lightMode = 0;
        spawn.owner = 0;
        spawn.ownerId = 0;
        spawn.fadeStart = 12;
        spawn.fadeRate = 21;
        spawn.drawFn = drawFn;
        while (count != 0) {
            yaw = (math_random() % (config->angles.yawRange + 1)) + config->angles.yawBase;
            pitch = (math_random() % (config->angles.pitchRange + 1)) + config->angles.pitchBase;
            math_dirFromBinAngles(yaw, pitch, (math_randomFloat() * config->speedRange) + config->speedBase, &spawn.vel);
            math_dirFromBinAngles(yaw, pitch, radius, &spawn.pos);
            spawn.pos.x += config->pos.x;
            spawn.pos.y += config->pos.y;
            spawn.pos.z += config->pos.z;
            spawn.rot.x = math_randomFloat() * 360.0f;
            spawn.rot.y = math_randomFloat() * 360.0f;
            spawn.rot.z = math_randomFloat() * 360.0f;
            spawn.rotVel.x = (math_randomFloat() * (config->spin + config->spin)) - config->spin;
            spawn.rotVel.z = (math_randomFloat() * (config->spin + config->spin)) - config->spin;
            spawn.gravity = (math_randomFloat() * config->gravityRange) + config->gravityBase;
            spawn.lifetime = (math_random() % (config->lifeRange + 1)) + config->lifeBase;
            {
            /* pick the skip-th unused variant, wrapping around */
            u32 skip;
            skip = math_random() % remaining;
            slot = 0;
            done = FALSE;
            do {
                while (used[slot]) {
                    slot++;
                }
                if (skip != 0) {
                    skip--;
                    slot++;
                    if (slot >= variantCount) {
                        slot = 0;
                    }
                } else {
                    done = TRUE;
                }
            } while (!done);
            }
            spawn.model = variantIds[slot];
            spawn.sizeY = (config->scaleBase + (math_randomFloat() * config->scaleRange)) * variantScales[slot];
            remaining--;
            spawn.sizeXZ = spawn.sizeY;
            used[slot] = TRUE;
            {
            ModelParticle *piece;
            if (math_randomFloat() < config->floorHitChance) {
                spawn.flags |= 1;
                spawn.floorHitFn = config->floorHitFn;
                spawn.updateFn = 13;
            } else {
                spawn.flags &= ~1;
                spawn.floorHitFn = 0;
                spawn.updateFn = 8;
            }
            piece = particle_newModelParticleWithFloor(&spawn, 3, 0xFF, floor, extraSize, owner, list);
            if (extraData != NULL && piece != NULL) {
                memcpy(piece + 1, extraData, extraSize);
            }
            }

            count--;
        }
    }
}

/* Casts a random number of rays from config->origin and spawns a decal (particle_spawnKindEmitter) on each
 * suitable surface hit closer than config->maxDistance. */
void particle_spawnDecalSpray(DecalSpray *config, u8 owner, s32 list) {
    CollisionTri *hitTriangle;
    Vec3f direction;
    CollisionTri triangle;
    Vec3f hit;
    f32 distance;
    s32 surface;
    s32 count;

    count = (math_random() % (config->countRange + 1)) + config->countBase;
    hitTriangle = &triangle; // matching: IDO keeps the buffer address in a saved register only via a variable
    while (count != 0) {
        math_dirFromBinAngles((math_random() % (config->angles.yawRange + 1)) + config->angles.yawBase,
                      (math_random() % (config->angles.pitchRange + 1)) + config->angles.pitchBase,
                      100.0f, &direction);
        if (collision_castRayWorld(config->pos.x, config->pos.y, config->pos.z,
                          direction.x, direction.y, direction.z, NULL, hitTriangle,
                          &hit.x, &hit.y, &hit.z, &distance, &surface, 0, 0.0f) != 0
            && math_isObjectHidden(surface) != 0 && distance < config->maxDistance) {
            particle_spawnKindEmitter(config->kind, (math_randomFloat() * config->sizeRange) + config->sizeBase,
                          (math_random() % 156U) + 100, hitTriangle, &hit,
                          (math_random() % (config->alphaRange + 1)) + config->alphaBase,
                          1, 1, 1, owner, list);
        }
        count--;
    }
}

/* Spawns a random number of randomly rotated pieces (effect_spawnTumblingPiece) flying out of config->pos. */
void particle_spawnPieceSpray(PieceSpray *config, u8 altDisplayList, u8 owner, s32 list) {
    Vec3f jitter;
    f32 width;
    s32 count;
    Vec3f rotation;
    Vec3f direction;

    width = config->jitter + config->jitter;
    jitter.y = 0.0f;
    count = (math_random() % (config->countRange + 1)) + config->countBase;
    while (count != 0) {
        rotation.x = math_randomFloat() * 360.0f;
        rotation.y = math_randomFloat() * 360.0f;
        rotation.z = math_randomFloat() * 360.0f;
        math_dirFromBinAngles((math_random() % (config->angles.yawRange + 1)) + config->angles.yawBase,
                      (math_random() % (config->angles.pitchRange + 1)) + config->angles.pitchBase,
                      math_randomFloat() * config->directionRange + config->directionBase,
                      &direction);
        jitter.x = math_randomFloat() * width - config->jitter;
        jitter.z = math_randomFloat() * width - config->jitter;
        effect_spawnTumblingPiece(&config->pos, &rotation,
                      math_randomFloat() * config->speedRange + config->speedBase,
                      &direction, &jitter,
                      math_randomFloat() * config->sizeRange + config->sizeBase,
                      config->scale, config->kind,
                      (math_random() % (config->lifeRange + 1)) + config->lifeBase,
                      altDisplayList, 0, owner, list);
        count--;
    }
}

/* Spawns a random number of objects off a surface triangle, each moving in a random direction inside
 * the cone around the triangle's normal. */
void particle_spawnSurfaceBurst(SurfaceBurst *config, u8 owner, s32 list) {
    s32 count;
    Vec3f axis0;
    f32 length0;
    f32 inverse0;
    Vec3f axis1;
    f32 length1;
    f32 inverse1;
    Vec3f normal;
    f32 normalLength;
    f32 normalInverse;
    ParticleDef desc;
    BallisticMotion extra; /* copied into the particle at +0x110 (update func 25) */
    f32 speed;
    f32 second;
    f32 first;
    DefParticleHead *object;

    desc.fadeStart = config->fadeStart;
    desc.fadeRate = config->fadeRate;
    desc.texture = config->texture;
    desc.type = config->type;
    desc.renderModes = config->renderModes;
    desc.frame = 0;
    desc.frameSpeed = 0;
    desc.rgba[0] = 0xFF;
    desc.rgba[1] = 0xFF;
    desc.rgba[2] = 0xFF;
    desc.rgba[3] = 0xFF;
    desc.pos = config->position;
    desc.scale.x = 1.0f;
    desc.scale.y = 1.0f;
    desc.scale.z = 1.0f;
    desc.flags = config->flags | 0x08000000;
    desc.colorLevel = 0xFF;
    desc.primMode = config->primMode;
    desc.envMode = config->envMode;
    extra.drag = config->drag;
    if (math_getTriEdges(&config->triangle, &axis0, &axis1, &normal) != 0) {
        math_vec3Normalize(&axis0, &axis0, &length0, &inverse0);
        math_vec3Normalize(&axis1, &axis1, &length1, &inverse1);
        math_vec3Normalize(&normal, &normal, &normalLength, &normalInverse);
        if (math_vec3Dot(&normal, &config->normal) < 0.0f) {
            normal.x = -normal.x;
            normal.y = -normal.y;
            normal.z = -normal.z;
        }
        extra.rotVel.y = 0.0f;
        normal.x *= 1000.0f;
        normal.y *= 1000.0f;
        normal.z *= 1000.0f;
        count = (math_random() % (config->countRange + 1)) + config->countBase;
        while (count != 0) {
            math_dirFromBinAngleXZ(math_random() & 0xFF, math_randomFloat() * config->spread, &first, &second);
            speed = (math_randomFloat() * config->speedRange) + config->speedBase;
            desc.lifetime = (math_randomFloat() * config->lifetimeRange) + config->lifetimeBase;
            desc.size.width = desc.size.height = (math_randomFloat() * config->scaleRange) + config->scaleBase;
            desc.rot.x = math_randomFloat() * 360.0f;
            desc.rot.y = math_randomFloat() * 360.0f;
            desc.rot.z = math_randomFloat() * 360.0f;
            desc.alpha = (math_random() % (config->alphaRange + 1)) + config->alphaBase;
            extra.vel.x = ((axis0.x * first) + (axis1.x * second) + normal.x) * speed;
            extra.vel.y = ((axis0.y * first) + (axis1.y * second) + normal.y) * speed;
            extra.vel.z = ((axis0.z * first) + (axis1.z * second) + normal.z) * speed;
            extra.gravity = (math_randomFloat() * config->gravityRange) + config->gravityBase;
            extra.rotVel.x = (math_randomFloat() * (config->spin + config->spin)) - config->spin;
            extra.rotVel.z = (math_randomFloat() * (config->spin + config->spin)) - config->spin;
            // matching: the comma expression makes IDO load &gWhiteVtxColors inside the loop's register plan
            object = particle_newQuadParticle(&desc, (0, &gWhiteVtxColors), 25, 0, 0, 23, ((math_random() & 1) * 2) + (math_random() & 1),
                                   config->maxLights, config->lightMask, 32, owner, list);
            if (object != NULL) {
                memcpy(object + 1, &extra, sizeof(extra));
            }
            count--;
        }
    }
}

/* Spawns a random number of particles off a surface triangle, each moving in a random direction
 * inside the cone around the triangle's normal. */
void particle_spawnSurfacePuffSpray(SurfacePuffSpray *config, u8 owner, s32 list) {
    EffectTemplate spawn;
    TrailMotion motion;
    u8 ownerCopy;
    Vec3f axis0;
    f32 length0, inverse0;
    Vec3f axis1;
    f32 length1, inverse1;
    Vec3f normal;
    f32 normalLength, normalInverse;
    f32 speed;
    f32 second;
    f32 first;
    s32 count;
    u32 rand;

    ownerCopy = owner; // matching: IDO keeps owner in a saved register only through a copy
    if (math_getTriEdges(&config->source.triangle, &axis0, &axis1, &normal) != 0) {
        math_vec3Normalize(&axis0, &axis0, &length0, &inverse0);
        math_vec3Normalize(&axis1, &axis1, &length1, &inverse1);
        math_vec3Normalize(&normal, &normal, &normalLength, &normalInverse);
        if (math_vec3Dot(&normal, &config->source.normal) < 0.0f) {
            normal.x = -normal.x;
            normal.y = -normal.y;
            normal.z = -normal.z;
        }
        normal.x *= 1000.0f;
        normal.y *= 1000.0f;
        normal.z *= 1000.0f;
        spawn.kind = 1;
        spawn.flags = config->headerFlags;
        motion.texture = config->green;
        motion.shade = config->blue;
        motion.flags = config->red;
        motion.fadeStart = config->fadeStart;
        motion.fadeRate = config->fadeRate;
        spawn.pos = config->pos;
        spawn.material = config->material;
        count = math_random() % (config->countRange + 1) + config->countBase;
        while (count != 0) {
            rand = math_random();
            math_dirFromBinAngleXZ(rand & 0xFF, math_randomFloat() * config->source.spread, &first, &second);
            speed = math_randomFloat() * config->speedRange + config->speedBase;
            motion.alpha = math_random() % (config->alphaRange + 1) + config->alphaBase;
            spawn.itemCount = math_random() % (config->itemCountRange + 1) + config->itemCountBase;
            spawn.life = math_random() % (config->lifeRange + 1) + config->lifeBase;
            motion.halfWidth = math_randomFloat() * config->sizeRange + config->sizeBase;
            motion.gravity = math_randomFloat() * config->growthRange + config->growthBase;
            motion.velocity.x = (axis0.x * first + axis1.x * second + normal.x) * speed;
            motion.velocity.y = (axis0.y * first + axis1.y * second + normal.y) * speed;
            motion.velocity.z = (axis0.z * first + axis1.z * second + normal.z) * speed;
#if VERSION >= VERSION_US
            trail_createMotionTrail(&spawn, &motion, 0, config->handlers[0], config->handlers[1],
                          config->handlers[2], config->handlers[3], config->handlers[4],
                          config->handlers[5], config->maxLights, config->lightMask,
                          &config->render, 0, ownerCopy, list);
#else
            trail_createMotionTrail(&spawn, &motion, config->handlers[0], config->handlers[1], config->handlers[2], config->handlers[3], config->handlers[4], config->handlers[5], config->maxLights, config->lightMask, &config->render, 0, 0, ownerCopy, list);
#endif
            count--;
        }
    }
}

/* Spawns a random number of particles at config->position, each moving at a random yaw (around y)
 * and pitch; math_cosBinAngleMasked is the cosine of a 256-step angle. */
void particle_spawnPuffSpray(PuffSpray *config, u8 owner, s32 list) {
    EffectTemplate spawn;
    TrailMotion motion;
    s32 count;
    s16 yaw;
    s16 pitch;
    f32 speed;
    f32 sinPitch;
    f32 cosYaw;
    f32 sinYaw;
    f32 cosPitch;
    f32 horizontal;

    spawn.kind = 1;
    spawn.flags = config->headerFlags;
    motion.texture = config->green;
    motion.shade = config->blue;
    motion.flags = config->red;
    spawn.pos = config->pos;
    motion.fadeStart = config->fadeStart;
    motion.fadeRate = config->fadeRate;
    spawn.material = config->material;
    count = (math_random() % (config->countRange + 1)) + config->countBase;
    while (count != 0) {
        yaw = (math_random() % (config->angles.yawRange + 1)) + config->angles.yawBase;
        pitch = (math_random() % (config->angles.pitchRange + 1)) + config->angles.pitchBase;
        cosPitch = math_cosBinAngleMasked(pitch);
        sinPitch = math_cosBinAngleMasked(pitch - 0x40);
        cosYaw = math_cosBinAngleMasked(yaw);
        sinYaw = math_cosBinAngleMasked(yaw - 0x40);
        speed = (math_randomFloat() * config->speedRange) + config->speedBase;
        motion.alpha = (math_random() % (config->alphaRange + 1)) + config->alphaBase;
        spawn.itemCount = (math_random() % (config->itemCountRange + 1)) + config->itemCountBase;
        spawn.life = (math_random() % (config->lifeRange + 1)) + config->lifeBase;
        motion.halfWidth = (math_randomFloat() * config->sizeRange) + config->sizeBase;
        motion.gravity = (math_randomFloat() * config->growthRange) + config->growthBase;
        horizontal = speed * cosPitch;
        motion.velocity.x = horizontal * sinYaw;
        motion.velocity.y = -speed * sinPitch;
        motion.velocity.z = horizontal * cosYaw;
#if VERSION >= VERSION_US
        trail_createMotionTrail(&spawn, &motion, 0, config->handlers[0], config->handlers[1], config->handlers[2], config->handlers[3],
                      config->handlers[4], config->handlers[5], config->maxLights, config->lightMask, &config->render, 0, owner, list);
#else
        trail_createMotionTrail(&spawn, &motion, config->handlers[0], config->handlers[1], config->handlers[2], config->handlers[3], config->handlers[4], config->handlers[5], config->maxLights, config->lightMask, &config->render, 0, 0, owner, list);
#endif
        count--;
    }
}

/* Spawns a random number of pieces off a surface triangle, each moving in a random direction inside
 * the cone around the triangle's normal and using a random entry of the variant tables. */
void particle_spawnSurfaceDebrisBurst(SurfaceDebrisBurst *config, const s32 *variantIds, const f32 *variantScales, u32 variantCount, u8 owner, s32 list) {
    s32 count;
    s32 variant;
    ParticleSpawn78 spawn;
    Vec3f axis0;
    f32 length0;
    f32 inverse0;
    Vec3f axis1;
    f32 length1;
    f32 inverse1;
    Vec3f normal;
    f32 normalLength;
    f32 normalInverse;

    if (math_getTriEdges(&config->source.triangle, &axis0, &axis1, &normal) != 0) {
        math_vec3Normalize(&axis0, &axis0, &length0, &inverse0);
        math_vec3Normalize(&axis1, &axis1, &length1, &inverse1);
        math_vec3Normalize(&normal, &normal, &normalLength, &normalInverse);
        if (math_vec3Dot(&normal, &config->source.normal) < 0.0f) {
            normal.x = -normal.x;
            normal.y = -normal.y;
            normal.z = -normal.z;
        }
        normal.x *= 1000.0f;
        normal.y *= 1000.0f;
        normal.z *= 1000.0f;
        spawn.radius = 1.0f;
        spawn.elasticity = 1.0f;
        spawn.scale.x = 1.0f;
        spawn.scale.y = 1.0f;
        spawn.scale.z = 1.0f;
        spawn.pos = config->pos;
        spawn.rotVel.y = 0.0f;
#if VERSION >= VERSION_US
        spawn.flags = 0x29E8;
#else
        spawn.flags = 0x2BE8;
#endif
        count = (math_random() % (config->countRange + 1)) + config->countBase;
        spawn.variant = 0;
        spawn.zone = 0;
        spawn.alpha = 0xFF;
        spawn.updateFn = 8;
        spawn.update2Fn = 0;
        spawn.floorHitFn = 0;
        spawn.floorType3Fn = 0;
        spawn.wallHitFn = 0;
        spawn.destroyFn = 0;
        spawn.squashFn = 0;
        spawn.matrixFn = 2;
        spawn.lightMode = 0;
        spawn.owner = 0;
        spawn.ownerId = 0;
        spawn.fadeStart = 12;
        spawn.fadeRate = 21;
        while (count != 0) {
            {
                f32 second;
                f32 first;
                f32 speed;
                f32 pad[2]; // matching: unused stack slots in the original frame

                speed = (math_randomFloat() * config->speedRange) + config->speedBase;
                math_dirFromBinAngleXZ(math_random() & 0xFF, math_randomFloat() * config->source.spread, &first, &second);
                spawn.vel.x = ((axis0.x * first) + (axis1.x * second) + normal.x) * speed;
                spawn.vel.y = ((axis0.y * first) + (axis1.y * second) + normal.y) * speed;
                spawn.vel.z = ((axis0.z * first) + (axis1.z * second) + normal.z) * speed;
                spawn.rot.x = math_randomFloat() * 360.0f;
                spawn.rot.y = math_randomFloat() * 360.0f;
                spawn.rot.z = math_randomFloat() * 360.0f;
            }
            variant = math_random() % variantCount;
            spawn.model = variantIds[variant];
            spawn.sizeY = (config->scaleBase + (math_randomFloat() * config->scaleRange)) * variantScales[variant];
            spawn.sizeXZ = spawn.sizeY;
        // matching: the label ends a basic block, which keeps as1 from filling a call's delay slot
        randomizeSpin:
            spawn.rotVel.x = (math_randomFloat() * (config->spin + config->spin)) - config->spin;
            spawn.rotVel.z = (math_randomFloat() * (config->spin + config->spin)) - config->spin;
            spawn.gravity = (math_randomFloat() * config->gravityRange) + config->gravityBase;
            spawn.lifetime = (math_random() % (config->lifeRange + 1)) + config->lifeBase;
            /* port: the particle copies a whole ParticleSpawn (0x7C bytes), 4 past spawn. The N64 copies stale stack
               bytes into the piece's sound, which no handler of these pieces reads (the handlers of
               particle_spawnDebrisBurst below: update 8, update2 0, destroy 0, matrix 2, and variant 0 with the
               flags 0x29E8); give 0 (question 77) */
#ifdef NATIVE_PORT
            {
                ParticleSpawn full;

                bcopy(&spawn, &full, sizeof(spawn));
                full.sound = 0;
                particle_newModelParticle(&full, 3, 0xFF, 0, owner, list);
            }
#else
            particle_newModelParticle(&spawn, 3, 0xFF, 0, owner, list);
#endif
            count--;
        }
    }
}

/* Spawns a random number of pieces in random directions around config->origin, each using a random
 * entry of the variant tables. */
#if VERSION >= VERSION_US
void particle_spawnDebrisBurst(DebrisBurst *config, const s32 *variantIds, const f32 *variantScales, u32 variantCount, f32 radius, u8 arg5, u8 owner, s32 list) {
#else
void particle_spawnDebrisBurst(DebrisBurst *config, const s32 *variantIds, const f32 *variantScales, u32 variantCount, f32 radius, u8 owner, s32 list) {
#endif
    s32 count;
    s32 variant;
    ParticleSpawn78 spawn;

    spawn.radius = 1.0f;
    spawn.elasticity = 1.0f;
    spawn.scale.x = 1.0f;
    spawn.scale.y = 1.0f;
    spawn.scale.z = 1.0f;
    spawn.rotVel.y = 0.0f;
#if VERSION >= VERSION_US
    spawn.flags = (arg5 ? 0x100000 : 0) | 0x29E8;
#else
    spawn.flags = 0x2BE8;
#endif
    spawn.variant = 0;
    spawn.zone = 0;
    spawn.alpha = 0xFF;
    spawn.updateFn = 8;
    spawn.update2Fn = 0;
    spawn.floorHitFn = 0;
    spawn.floorType3Fn = 0;
    spawn.wallHitFn = 0;
    spawn.destroyFn = 0;
    spawn.squashFn = 0;
    spawn.matrixFn = 2;
    spawn.lightMode = 0;
    spawn.owner = 0;
    spawn.ownerId = 0;
    spawn.fadeStart = 12;
    spawn.fadeRate = 21;
    count = (math_random() % (config->countRange + 1)) + config->countBase;
    while (count != 0) {
        {
            s16 yaw;
            s16 pitch;

            yaw = (math_random() % (config->angles.yawRange + 1)) + config->angles.yawBase;
            pitch = (math_random() % (config->angles.pitchRange + 1)) + config->angles.pitchBase;
            spawn.rot.x = math_randomFloat() * 360.0f;
            spawn.rot.y = math_randomFloat() * 360.0f;
            spawn.rot.z = math_randomFloat() * 360.0f;
            math_dirFromBinAngles(yaw, pitch, (math_randomFloat() * config->speedRange) + config->speedBase, &spawn.vel);
            spawn.rotVel.x = (math_randomFloat() * (config->spin + config->spin)) - config->spin;
            spawn.rotVel.z = (math_randomFloat() * (config->spin + config->spin)) - config->spin;
            spawn.gravity = (math_randomFloat() * config->gravityRange) + config->gravityBase;
            spawn.lifetime = (math_random() % (config->lifeRange + 1)) + config->lifeBase;
            math_dirFromBinAngles(yaw, pitch, radius, &spawn.pos);
            spawn.pos.x += config->pos.x;
            spawn.pos.y += config->pos.y;
            spawn.pos.z += config->pos.z;
        }
        variant = math_random() % variantCount;
        spawn.model = variantIds[variant];
        spawn.sizeY = (config->scaleBase + (math_randomFloat() * config->scaleRange)) * variantScales[variant];
        spawn.sizeXZ = spawn.sizeY;
        {
            void *piece; // matching: storing the unused result changes as1's ordering of the argument stores
            /* port: the particle copies a whole ParticleSpawn (0x7C bytes), 4 past spawn. The N64 copies stale stack
               bytes into the piece's sound, which no handler of these pieces reads; give 0 (question 77) */
#ifdef NATIVE_PORT
            ParticleSpawn full;

            bcopy(&spawn, &full, sizeof(spawn));
            full.sound = 0;
            piece = particle_newModelParticle(&full, 3, 0xFF, 0, owner, list);
#else
            piece = particle_newModelParticle(&spawn, 3, 0xFF, 0, owner, list);
#endif

        }
        count--;
    }
}

void particle_spawnModelBurst(ModelBurst *config, u8 owner, s32 list) {
    s32 pad; // matching: unused stack slot
    EffectParams params;
    EffectMotion motion;
    s32 count;

    params.unk38 = 0;
    params.flags = config->flags | 2;
    params.updateFunc = 0;
    params.updateFunc2 = 1;
    params.preDrawFunc = -1;
    params.postDrawFunc = -1;
    params.model = config->model;
    params.bank = config->bank;
    params.render.colorDither = 0x80;
    params.render.alphaDither = 0x20;
    params.render.otherModeH = 0;
    params.render.setGeometryMode = 0x220405;
    params.render.clearGeometryMode = 0x40200;
    params.render.primMode = 0;
    params.render.envMode = 8;
    params.render.renderMode = 1;
    params.render.combiner = 0x38;
    params.owner = 0;
    params.ownerId = 0;
    params.lightMode = 2;
    params.pos = config->position;
    motion.drag = config->drag;
    params.color0 = config->color0;
    params.color1 = config->color1;
    params.fadeStart = config->fadeStart;
    params.fadeRate = config->fadeRate;
    motion.flags = config->motionFlags;
    count = (math_random() % (config->countRange + 1)) + config->countBase;
    while (count != 0) {
        params.lifetime = (math_random() % (config->lifetimeRange + 1)) + config->lifetimeBase;
        motion.rot.x = math_randomFloat() * 360.0f;
        motion.rot.y = math_randomFloat() * 360.0f;
        motion.rot.z = math_randomFloat() * 360.0f;
        motion.scale = (math_randomFloat() * config->scaleRange) + config->scaleBase;
        math_dirFromBinAngles((math_random() % (config->angles.yawRange + 1)) + config->angles.yawBase,
                      (math_random() % (config->angles.pitchRange + 1)) + config->angles.pitchBase,
                      (math_randomFloat() * config->speedRange) + config->speedBase,
                      &motion.vel);
        motion.rotVel.x = (math_randomFloat() * config->rotVelRange.x) + config->rotVelBase.x;
        motion.rotVel.y = (math_randomFloat() * config->rotVelRange.y) + config->rotVelBase.y;
        motion.rotVel.z = (math_randomFloat() * config->rotVelRange.z) + config->rotVelBase.z;
        motion.gravity = (math_randomFloat() * config->gravityRange) + config->gravityBase;
        effect_newMovingModelEffect(&params, &motion, config->anim, (math_randomFloat() * config->animSpeedRange) + config->animSpeedBase, 0, 0, 0, owner, list);
        count--;
    }
}

/* The color functions of DriftBurst.colorFunc. */
static void (*gBurstColorFuncs[])(Color8 *) = { particle_getRandomPaletteColor };

void particle_spawnDriftBurst(DriftBurst *config, u8 owner, s32 list) {
    DriftSpawn spawn;
    s32 count;

    count = (math_random() % (config->countRange + 1)) + config->countBase;
    spawn.pos = config->pos;
    spawn.drag = config->drag;
    spawn.minVy = config->minVy;
    while (count != 0) {
        math_dirFromBinAngles((math_random() % (config->angles.yawRange + 1)) + config->angles.yawBase,
                      (math_random() % (config->angles.pitchRange + 1)) + config->angles.pitchBase,
                      (math_randomFloat() * config->speedRange) + config->speedBase,
                      &spawn.vel);
        spawn.gravity = (math_randomFloat() * config->gravityRange) + config->gravityBase;
        spawn.life = (math_random() % (config->lifeRange + 1)) + config->lifeBase;
        spawn.size.width = (math_randomFloat() * config->widthRange) + config->widthBase;
        spawn.size.height = (math_randomFloat() * config->heightRange) + config->heightBase;
        if (config->colorFunc != -1) {
            gBurstColorFuncs[config->colorFunc](&spawn.color);
        } else {
            spawn.color.red = 0xFF;
            spawn.color.green = 0xFF;
            spawn.color.blue = 0xFF;
            spawn.color.alpha = 0xFF;
        }
        particle_spawnDriftQuad(&spawn, owner, list);
        count--;
    }
}

/* Five RGB colors. */
static const u8 gBurstPalette[][3] = {
    { 0xDE, 0xA2, 0x2A }, { 0x38, 0x88, 0xCC }, { 0x97, 0xC1, 0x2A }, { 0xBD, 0x24, 0x09 }, { 0xB0, 0xAA, 0x8E },
};

/* A gBurstColorFuncs color function: a random color of gBurstPalette with a random alpha in [155, 255]. */
void particle_getRandomPaletteColor(Color8 *out) {
    u8 *pad; // matching: unused stack slot above rgb
    const u8 *rgb;

    rgb = gBurstPalette[(u8)(math_random() % 5U)];
    out->alpha = (math_random() % 101U) + 155;
    out->red = rgb[0];
    out->green = rgb[1];
    out->blue = rgb[2];
}

void particle_spawnTrailBurst(config, owner, list)
    TrailBurst *config;
    u8 owner;
    s32 list;
{
    EffectTemplate param;
    TrailBurstParams spawn;
    s32 count;
    u32 yawRoll;
    u32 pitchRoll;

    count = (math_random() % (config->countRange + 1)) + config->countBase;
    param.pos = config->pos;
    param.flags = config->headerFlags;
    param.kind = 10;
    spawn.flags = config->flags;
    spawn.primMode = config->primMode;
    spawn.envMode = config->envMode;
    spawn.renderMode = config->renderMode;
    spawn.combiner = config->combiner;
    spawn.setGeometryMode = config->setGeometryMode;
    spawn.clearGeometryMode = config->clearGeometryMode;
    spawn.fadeStart = config->fadeStart;
    spawn.fadeRate = config->fadeRate;
    spawn.moveFn = config->moveFn;
    spawn.shapeFn = config->shapeFn;
    spawn.shrinkStart = config->shrinkStart;
    spawn.shrinkPaused = config->shrinkPaused;
    spawn.shrinkFactor = config->shrinkFactor;
    while (count != 0) {
        param.itemCount = (math_random() % (config->capacityRange + 1)) + config->capacityBase;
        param.life = (math_random() % (config->lifeRange + 1)) + config->lifeBase;
        spawn.width = (math_randomFloat() * config->sizeRange) + config->sizeBase;
        spawn.gravity = (math_randomFloat() * config->gravityRange) + config->gravityBase;
        yawRoll = math_random();
        pitchRoll = math_random();
        math_dirFromBinAngles((yawRoll % (config->angles.yawRange + 1)) + config->angles.yawBase,
                      (pitchRoll % (config->angles.pitchRange + 1)) + config->angles.pitchBase,
                      (math_randomFloat() * config->speedRange) + config->speedBase,
                      &spawn.vel);
        spawn.color.red = (math_random() % (config->colorRange.red + 1)) + config->colorBase.red;
        spawn.color.green = (math_random() % (config->colorRange.green + 1)) + config->colorBase.green;
        spawn.color.blue = (math_random() % (config->colorRange.blue + 1)) + config->colorBase.blue;
        spawn.color.alpha = (math_random() % (config->colorRange.alpha + 1)) + config->colorBase.alpha;
        spawn.color2.red = (math_random() % (config->color2Range.red + 1)) + config->color2Base.red;
        spawn.color2.green = (math_random() % (config->color2Range.green + 1)) + config->color2Base.green;
        spawn.color2.blue = (math_random() % (config->color2Range.blue + 1)) + config->color2Base.blue;
        spawn.color2.alpha = (math_random() % (config->color2Range.alpha + 1)) + config->color2Base.alpha;
        spawn.colorLevel = (math_random() % (config->colorLevelRange + 1)) + config->colorLevelBase;
#if VERSION >= VERSION_US
        trail_spawnFallingTrail(&param, 0, &spawn, 0, owner, list);
#else
        trail_spawnFallingTrail(&param, &spawn, 0, 0, owner, list);
#endif
        count--;
    }
}

/* Like particle_spawnPuffSpray, with a fixed color and fixed trail_createMotionTrail parameters. */
void particle_spawnSimplePuffSpray(SimplePuffSpray *config, u8 owner) {
    EffectTemplate spawn;
    s32 count;
    TrailMotion1C motion;
    s16 yaw;
    TrailRender params;
    s16 pitch;
    f32 speed;
    f32 cosPitch;
    f32 sinPitch;
    f32 cosYaw;
    f32 sinYaw;

    spawn.kind = 1;
    spawn.flags = 1;
    motion.texture = config->green;
    motion.shade = config->blue;
    motion.flags = config->red;
    motion.alpha = config->alpha;
    spawn.pos = config->pos;
    params.otherModeH = 0;
    params.setGeometryMode = 1;
    params.clearGeometryMode = 0x160600;
    params.renderMode = 3;
    params.combiner = 0x10;
    params.colorDither = 0x80;
    params.alphaDither = 0x20;
    params.primMode = 0;
    params.envMode = 9;
    count = (math_random() % (config->countRange + 1)) + config->countBase;
    while (count != 0) {
        yaw = (math_random() % (config->angles.yawRange + 1)) + config->angles.yawBase;
        pitch = (math_random() % (config->angles.pitchRange + 1)) + config->angles.pitchBase;
        cosPitch = math_cosBinAngleMasked(pitch);
        sinPitch = math_cosBinAngleMasked(pitch - 0x40);
        cosYaw = math_cosBinAngleMasked(yaw);
        sinYaw = math_cosBinAngleMasked(yaw - 0x40);
        speed = (math_randomFloat() * config->speedRange) + config->speedBase;
        spawn.itemCount = (math_random() % (config->itemCountRange + 1)) + config->itemCountBase;
        spawn.life = (math_random() % (config->lifeRange + 1)) + config->lifeBase;
        motion.halfWidth = (math_randomFloat() * config->sizeRange) + config->sizeBase;
        motion.gravity = (math_randomFloat() * config->growthRange) + config->growthBase;
        motion.velocity.x = (speed * cosPitch) * sinYaw;
        motion.velocity.y = -speed * sinPitch;
        motion.velocity.z = (speed * cosPitch) * cosYaw;
#if VERSION >= VERSION_US
        /* port: the trail copies a whole TrailMotion (0x20 bytes), 4 past motion. The N64 copies stale stack bytes into
           fadeStart and fadeRate, which the trail reads only with motion flag 0x40, and the callers give 8, 9, 33
           and 40; give 0 (question 77) */
#ifdef NATIVE_PORT
        {
            TrailMotion full;

            bcopy(&motion, &full, sizeof(motion));
            full.fadeStart = 0;
            full.fadeRate = 0;
            trail_createMotionTrail(&spawn, &full, 0, config->handlers[0], config->handlers[1], config->handlers[2],
                          config->handlers[3], config->handlers[4], config->handlers[5], 0, 0, &params, 0, owner, 1);
        }
#else
        trail_createMotionTrail(&spawn, &motion, 0, config->handlers[0], config->handlers[1], config->handlers[2], config->handlers[3],
                      config->handlers[4], config->handlers[5], 0, 0, &params, 0, owner, 1);
#endif
#else
        trail_createMotionTrail(&spawn, &motion, config->handlers[0], config->handlers[1], config->handlers[2], config->handlers[3], config->handlers[4], config->handlers[5], 0, 0, &params, 0, 0, owner, 1);
#endif
        count--;
    }
}


/* Spawns a random number of particles (effect_spawnBillboard) at config->position, each moving at a random
 * yaw and pitch. Positions are integer units plus a 1/256 fraction. */
void particle_spawnBillboardBurst(BillboardBurst *config, u8 owner, s32 list) {
    BillboardTemplate packet;
    f32 speed;
    f32 sinPitch;
    f32 cosYaw;
    f32 sinYaw;
    f32 cosPitch;
    f32 horizontal;
    s16 yaw;
    s16 pitch;
    s32 count;

    packet.x = config->position.x;
    packet.y = config->position.y;
    packet.z = config->position.z;
    packet.subX = (u16)(s32)(config->position.x * 256.0f);
    packet.subZ = (u16)(s32)(config->position.y * 256.0f);
    packet.subY = (u16)(s32)(config->position.z * 256.0f);
    packet.primR = config->color;
    packet.primG = config->color;
    packet.primB = config->color;
    packet.envR = 0;
    packet.envG = 0;
    packet.envB = 0;
    packet.primA = config->alpha;
    packet.callback = config->callback;
    packet.flags = config->flags;
    packet.frame = 0;
    packet.frameStep = config->frameStep;
    packet.anim = config->anim;
    count = math_random() % (config->countRange + 1) + config->countBase;
    while (count != 0) {
        yaw = math_random() % (config->angles.yawRange + 1) + config->angles.yawBase;
        pitch = math_random() % (config->angles.pitchRange + 1) + config->angles.pitchBase;
        cosPitch = math_cosBinAngleMasked(pitch);
        sinPitch = math_cosBinAngleMasked(pitch - 64);
        cosYaw = math_cosBinAngleMasked(yaw);
        sinYaw = math_cosBinAngleMasked(yaw - 64);
        speed = math_randomFloat() * config->speedRange + config->speedBase;
        packet.life = math_random() % (config->lifeRange + 1) + config->lifeBase;
        horizontal = speed * cosPitch;
        packet.velX = horizontal * sinYaw;
        packet.velY = -speed * sinPitch;
        packet.velZ = horizontal * cosYaw;
        packet.accelY = math_random() % (config->accelYRange + 1) + config->accelYBase;
        packet.fadeStep = math_random() % (config->fadeRange + 1) + config->fadeBase;
        packet.width = math_random() % (config->widthRange + 1) + config->widthBase;
        packet.height = math_random() % (config->heightRange + 1) + config->heightBase;
        effect_spawnBillboard(&packet, 0, 0, -1, owner, list);
        count--;
    }
}

/* Spawns a random number of particles (particle_newSpriteParticleWithFloor) at config->position, each moving at a random
 * yaw and pitch, and copies config->extra into each. */
void particle_spawnSpriteBurst(SpriteBurst *config, u8 views, u8 owner, s32 list) {
    ParticleDesc spawn;
    f32 extra;
    s32 count;
    s16 yaw;
    s16 pitch;
    f32 speed;
    f32 sinYaw;
    f32 cosPitch;
    f32 sinPitch;
    f32 cosYaw;
    f32 horizontal;
    SpriteParticle *object;

    count = (math_random() % (config->countRange + 1)) + config->countBase;
    extra = config->extra;
    spawn.texture = config->texture;
    spawn.renderMode = config->renderMode;
    spawn.clearGeometryMode = config->clearGeometryMode;
    spawn.setGeometryMode = config->setGeometryMode;
    spawn.frame = 0;
    spawn.r = config->r;
    spawn.g = config->g;
    spawn.b = config->b;
    spawn.a = config->a;
    spawn.r2 = config->r2;
    spawn.g2 = config->g2;
    spawn.b2 = config->b2;
    spawn.pos = config->pos;
    spawn.flags = config->flags;
    spawn.brightness = config->brightness;
    spawn.updateFunc = config->updateFunc;
    spawn.deathFunc = config->deathFunc;
    spawn.fadeStart = config->fadeStart;
    spawn.fadeRate = config->fadeRate;
    spawn.primColorMode = config->primColorMode;
    spawn.envColorMode = config->envColorMode;
    spawn.scaleStart = config->scaleStart;
    spawn.scaleRate = config->scaleRate;
    spawn.views = views;
    while (count != 0) {
        yaw = (math_random() % (config->yawRange + 1)) + config->yawBase;
        pitch = (math_random() % (config->pitchRange + 1)) + config->pitchBase;
        cosPitch = math_cosBinAngleMasked(pitch);
        sinPitch = math_cosBinAngleMasked(pitch - 0x40);
        cosYaw = math_cosBinAngleMasked(yaw);
        sinYaw = math_cosBinAngleMasked(yaw - 0x40);
        speed = (math_randomFloat() * config->speedRange) + config->speedBase;
        spawn.timer = (math_random() % (config->timerRange + 1)) + config->timerBase;
        spawn.frameRate = (math_random() % (config->frameRateRange + 1)) + config->frameRateBase;
        horizontal = speed * cosPitch;
        spawn.size.width = spawn.size.height = (math_randomFloat() * config->sizeRange) + config->sizeBase;
        spawn.vel.x = horizontal * sinYaw;
        spawn.vel.y = -speed * sinPitch;
        spawn.vel.z = horizontal * cosYaw;
        spawn.gravity = (math_randomFloat() * config->gravityRange) + config->gravityBase;
        spawn.alpha = (math_random() % (config->alphaRange + 1)) + config->alphaBase;
        object = particle_newSpriteParticleWithFloor(&spawn, config->kind, 0, 4, owner, list);
        if (object != NULL) {
            memcpy(&object->data.drag, &extra, sizeof(extra));
        }
        count--;
    }
}

/* Spawns a random number of particles (particle_newOwnedStreakParticle) at config->position, each pointing at a random
 * yaw and pitch (a direction of length 10). */
void particle_spawnStreakBurst(StreakBurst *config, u8 owner) {
    StreakParticleDesc spawn;
    s32 count;
    s16 yaw;
    s16 pitch;
    f32 cosPitch;
    f32 sinPitch;
    f32 cosYaw;
    f32 horizontal;
    f32 sinYaw;

    count = (math_random() % (config->countRange + 1)) + config->countBase;
    spawn.pos = config->pos;
    spawn.headColor.red = config->headColor.red;
    spawn.headColor.green = config->headColor.green;
    spawn.headColor.blue = config->headColor.blue;
    spawn.headColor.alpha = config->headColor.alpha;
    spawn.tailColor.red = config->tailColor.red;
    spawn.tailColor.green = config->tailColor.green;
    spawn.tailColor.blue = config->tailColor.blue;
    spawn.tailColor.alpha = config->tailColor.alpha;
    spawn.flags = config->flags;
    spawn.renderMode = config->renderMode;
    spawn.fadeStart = config->fadeStart;
    spawn.fadeRate = config->fadeRate;
    while (count != 0) {
        yaw = (math_random() % (config->yawRange + 1)) + config->yawBase;
        pitch = (math_random() % (config->pitchRange + 1)) + config->pitchBase;
        cosPitch = math_cosBinAngleMasked(pitch);
        sinPitch = math_cosBinAngleMasked(pitch - 0x40);
        cosYaw = math_cosBinAngleMasked(yaw);
        horizontal = 10.0f * cosPitch;
        sinYaw = math_cosBinAngleMasked(yaw - 0x40);
        spawn.dir.x = horizontal * sinYaw;
        spawn.dir.y = -10.0f * sinPitch;
        spawn.dir.z = horizontal * cosYaw;
        spawn.headSpeed = (math_randomFloat() * config->headSpeedRange) + config->headSpeedBase;
        spawn.tailSpeed = (math_randomFloat() * config->tailSpeedRange) + config->tailSpeedBase;
        spawn.lifetime = (math_random() % (config->lifetimeRange + 1)) + config->lifetimeBase;
        spawn.width = (math_randomFloat() * config->widthRange) + config->widthBase;
        spawn.alpha = (math_random() % (config->alphaRange + 1)) + config->alphaBase;
        particle_newOwnedStreakParticle(&spawn, config->kind, 0, owner, 0);
        count--;
    }
}

void particle_spawnSplashSprayOnTri(TriangleSource *source, SplashSpray *config, CollisionHit *ground, u8 owner, s32 list) {
    ConeBasis cone;

    particle_initConeFromTri(source, &cone);
    particle_spawnSplashSpray(&cone, config, ground, owner, list);
}

/* Spawns a random number of particles (particle_spawnSplash), each moving in a random direction inside the
 * cone. */
void particle_spawnSplashSpray(ConeBasis *cone, SplashSpray *config, CollisionHit *ground, u8 owner, s32 list) {
    s32 count;
    Vec3f velocity;

    if (particle_completeConeBasis(cone) != 0) {
        count = (math_random() % (config->countRange + 1)) + config->countBase;
        while (count != 0) {
            particle_getRandomConeDir(cone, (math_randomFloat() * config->speedRange) + config->speedBase, &velocity);
            particle_spawnSplash(&config->pos, &velocity,
                          (math_randomFloat() * config->sizeRange) + config->sizeBase,
                          (math_random() % (config->lifeRange + 1)) + config->lifeBase,
                          (math_random() % (config->alphaRange + 1)) + config->alphaBase,
                          (math_randomFloat() * config->scaleRange) + config->scaleBase,
                          (math_random() % (config->itemCountRange + 1)) + config->itemCountBase,
                          math_randomFloat() < config->burstChance, 1.7f, 1.7f, 1, config->kind, ground,
                          config->fadeStart, config->fadeRate, config->material, owner, list);
            count--;
        }
    }
}

/* Like particle_spawnSplashSpray, but each direction is a random yaw/pitch from `angles`. */
void particle_spawnSplashSprayAtAngles(AngleRange *angles, SplashSpray *config, CollisionHit *ground, u8 owner, s32 list) {
    s32 count;
    Vec3f velocity;

    count = (math_random() % (config->countRange + 1)) + config->countBase;
    while (count != 0) {
        math_dirFromBinAngles((math_random() % (angles->yawRange + 1)) + angles->yawBase,
                      (math_random() % (angles->pitchRange + 1)) + angles->pitchBase,
                      (math_randomFloat() * config->speedRange) + config->speedBase,
                      &velocity);
        particle_spawnSplash(&config->pos, &velocity,
                      (math_randomFloat() * config->sizeRange) + config->sizeBase,
                      (math_random() % (config->lifeRange + 1)) + config->lifeBase,
                      (math_random() % (config->alphaRange + 1)) + config->alphaBase,
                      (math_randomFloat() * config->scaleRange) + config->scaleBase,
                      (math_random() % (config->itemCountRange + 1)) + config->itemCountBase,
                      math_randomFloat() < config->burstChance, 1.7f, 1.7f, 1, config->kind, ground,
                      config->fadeStart, config->fadeRate, config->material, owner, list);
        count--;
    }
}

/* Spawns a single object at `position` that grows and fades out over `duration`. With a nonzero sizeY
 * it gets no random x/z rotation, spins only around y and grows along one axis. */
void *particle_spawnGrowFade(const Vec3f *position, f32 duration, f32 growth, f32 alpha, f32 sizeY, u8 owner, s32 list) {
    GrowFadeParticle *object;
    s32 oneAxis;
    ParticleSpawn78 spawn;
    GrowFadeData extra;
    s32 pad[2]; // matching: unused stack slots

    if (duration <= 0.0f) {
        return NULL;
    }

    extra.elapsed = 0.0f;
    extra.duration = duration;
    extra.growth = growth;
    extra.alpha = alpha;
    extra.fade = alpha / (duration * duration);
    if (sizeY != 0) {
        oneAxis = TRUE;
    } else {
        oneAxis = FALSE;
    }
    extra.growOneAxis = oneAxis;

    spawn.sizeXZ = 0.0f;
    spawn.sizeY = sizeY;
    spawn.radius = 1.0f;
    spawn.elasticity = 1.0f;
    if (sizeY != 0) {
        spawn.rot.x = 0.0f;
    } else {
        spawn.rot.x = math_randomFloat() * 360.0f;
    }
    spawn.rot.y = math_randomFloat() * 360.0f;
    if (sizeY != 0) {
        spawn.rot.z = 0.0f;
    } else {
        spawn.rot.z = math_randomFloat() * 360.0f;
    }
    spawn.scale.x = 1.0f;
    spawn.scale.y = 1.0f;
    spawn.scale.z = 1.0f;
    spawn.pos = *position;
    spawn.vel.x = 0.0f;
    spawn.vel.y = 0.0f;
    spawn.vel.z = 0.0f;
    if (sizeY != 0) {
        spawn.rotVel.x = 0.0f;
    } else {
        spawn.rotVel.x = (math_randomFloat() * 8.512000084f) + -4.256000042f;
    }
    if (sizeY != 0) {
        spawn.rotVel.y = (math_randomFloat() * 8.512000084f) + -4.256000042f;
    } else {
        spawn.rotVel.y = 0.0f;
    }
    if (sizeY != 0) {
        spawn.rotVel.z = 0.0f;
    } else {
        spawn.rotVel.z = (math_randomFloat() * 8.512000084f) + -4.256000042f;
    }
    spawn.gravity = 0.0f;
#if VERSION >= VERSION_US
    spawn.flags = 0x100140;
#else
    spawn.flags = 0x340;
#endif
    spawn.model = 84;
    spawn.variant = 0;
    spawn.zone = 0;
    spawn.alpha = alpha;
    spawn.updateFn = 15;
    spawn.update2Fn = 0;
    spawn.floorHitFn = 0;
    spawn.floorType3Fn = 0;
    spawn.wallHitFn = 0;
    spawn.destroyFn = 0;
    spawn.squashFn = 0;
    spawn.matrixFn = 2;
    spawn.lightMode = 0;
    spawn.owner = 0;
    spawn.ownerId = 0;
    spawn.fadeStart = 1;
    spawn.fadeRate = 0xFF;
    spawn.lifetime = 300;

    /* port: the particle copies a whole ParticleSpawn (0x7C bytes), 4 past spawn. The N64 copies stale stack bytes
       into sound, which only update 5 and 22, update2 7 and destroy 2 read, and these use update 15; give 0
       (question 77) */
#ifdef NATIVE_PORT
    {
        ParticleSpawn full;

        bcopy(&spawn, &full, sizeof(spawn));
        full.sound = 0;
        object = particle_newModelParticle(&full, 0, 0, sizeof(extra), owner, list);
    }
#else
    object = particle_newModelParticle(&spawn, 0, 0, sizeof(extra), owner, list);
#endif
    if (object != NULL) {
        memcpy(&object->grow, &extra, sizeof(extra));
    }
    return object;
}

/* Per-frame update for particle_spawnGrowFade's objects: grow, fade, spin; returns 0 once expired. */
s32 particle_updateGrowFade(GrowFadeParticle *object) {
    f32 size;
    GrowFadeData *extra;

    extra = &object->grow;
    size = extra->growth * sqrtf(extra->elapsed);
    object->head.sizeXZ = size;
    if (!(extra->growOneAxis & 1)) {
        object->head.sizeY = size;
    }
    {
        f32 elapsed = extra->elapsed;
        object->head.alpha = (s8)(u32)(extra->alpha - (extra->fade * elapsed * elapsed));
        extra->elapsed += gFrameDelta;
        if (extra->duration < extra->elapsed) {
            return 0;
        }
        object->head.rot.x += object->head.rotVel.x * gFrameDelta;
        object->head.rot.y += object->head.rotVel.y * gFrameDelta;
        object->head.rot.z += object->head.rotVel.z * gFrameDelta;
        return 1;
    }
}

/* Spawns a random number of particles (weapon_spawnDragSprite), each moving at a random yaw and a pitch from
 * config's range. */
void particle_spawnParticleBurst(ParticleBurst *config, u8 owner, s32 list) {
    f32 pad; // matching: unused stack slot above velocity
    Vec3f velocity;
    s32 count;

    count = (math_random() % (config->countRange + 1)) + config->countBase;
    while (count > 0) {
        math_dirFromBinAngles(math_random() & 0xFF,
                      (math_random() % (config->pitchRange + 1)) + config->pitchBase,
                      (math_randomFloat() * config->speedRange) + config->speedBase,
                      &velocity);
        weapon_spawnDragSprite(config->pos, &velocity,
                      (math_randomFloat() * config->gravityRange) + config->gravityBase,
                      config->drag,
                      (math_random() % (config->alphaRange + 1)) + config->alphaBase,
                      (math_random() % (config->timerRange + 1)) + config->timerBase,
                      (math_randomFloat() * config->sizeRange) + config->sizeBase,
                      math_randomFloat() < config->altChance,
                      config->ground, owner, list);
        count--;
    }
}

/* Spawns a single object at `position` whose size and alpha swell and shrink along half a sine wave
 * over `duration`. */
void *particle_spawnSwell(Vec3f *position, f32 duration, f32 size, f32 alpha, u8 owner, s32 list) {
    SwellParticle *object;
    ParticleSpawn spawn;
    SwellData extra;

    if (duration <= 0.0f) {
        return NULL;
    }

    extra.remaining = duration;
    extra.size = size;
    extra.phase = 0.0f;
    spawn.sizeXZ = 0.0f;
    spawn.sizeY = 0.0f;
    spawn.radius = 1.0f;
    spawn.elasticity = 1.0f;
    extra.alpha = alpha;
    extra.phaseRate = 3.141592741f / duration;
    spawn.rot.x = math_randomFloat() * 360.0f;
    spawn.rot.y = math_randomFloat() * 360.0f;
    spawn.rot.z = math_randomFloat() * 360.0f;
    spawn.scale.x = 1.0f;
    spawn.scale.y = 1.0f;
    spawn.scale.z = 1.0f;
    spawn.pos = *position;
    spawn.vel.x = 0.0f;
    spawn.vel.y = 0.0f;
    spawn.vel.z = 0.0f;
    spawn.rotVel.x = (math_randomFloat() * 26.29600143f) + -13.14800072f;
    spawn.rotVel.y = 0.0f;
    spawn.rotVel.z = (math_randomFloat() * 26.29600143f) + -13.14800072f;
    spawn.gravity = 0.0f;
#if VERSION >= VERSION_US
    spawn.flags = 0x140;
#else
    spawn.flags = 0x340;
#endif
    spawn.model = 85;
    spawn.variant = 0;
    spawn.zone = 0;
    spawn.alpha = 0xFF;
    spawn.updateFn = 18;
    spawn.update2Fn = 0;
    spawn.floorHitFn = 0;
    spawn.floorType3Fn = 0;
    spawn.wallHitFn = 0;
    spawn.destroyFn = 0;
    spawn.squashFn = 0;
    spawn.matrixFn = 2;
    spawn.lightMode = 0;
    spawn.owner = 0;
    spawn.ownerId = 0;
    spawn.fadeStart = 1;
    spawn.fadeRate = 0xFF;
    spawn.lifetime = 300;

    object = particle_newModelParticle(&spawn, 0, 0, sizeof(extra), owner, list);
    if (object != NULL) {
        memcpy(&object->swell, &extra, sizeof(extra));
    }
    return object;
}

/* Per-frame update for particle_spawnSwell's objects: pulse size and alpha, spin; returns 0 once expired. */
s32 particle_updateSwell(SwellParticle *object) {
    SwellData *extra;
    f32 wave;
    f32 size;

    extra = &object->swell;
    wave = sinf(extra->phase);
    size = extra->size * wave;
    object->head.sizeY = size;
    object->head.sizeXZ = size;
    object->head.alpha = (f32)(u8)(u32)extra->alpha * wave;
    extra->remaining -= gFrameDelta;
    if (extra->remaining <= 0.0f) {
        return 0;
    }

    extra->phase += extra->phaseRate * gFrameDelta;
    object->head.rot.x += object->head.rotVel.x * gFrameDelta;
    object->head.rot.y += object->head.rotVel.y * gFrameDelta;
    object->head.rot.z += object->head.rotVel.z * gFrameDelta;
    return 1;
}
