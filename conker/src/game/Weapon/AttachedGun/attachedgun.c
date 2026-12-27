#include <ultra64.h>
#include "version.h"
#include <math.h>
#include "conker/attach.h"
#include "conker/collision.h"
#include "conker/effect.h"
#include "conker/game.h"
#include "conker/particle.h"
#include "conker/script.h"
#include "conker/weapon.h"

/* Local point of the gun's muzzle in its attachment's space. */
const Vec3f gAttachedGunMuzzle = { 9.574001f, -124.071396f, 91.0238f };

/* Muzzle-relative points in the gun's attachment space. */
#if VERSION >= VERSION_US
const Vec3f gAttachedGunShotStart = { 9.679999f, -7.0199966f, 24.842f };
#endif
const Vec3f gAttachedGunDirParticleFrom = { 1.4242005f, -6.4357996f, 24.477999f };
const Vec3f gAttachedGunDirParticleTo = { -14.875598f, -6.4357996f, 24.477999f };
const Vec3f gAttachedGunFlashPoints[2][6] = { /* two random sets of flash points */
    {
        { 18.3144f, -117.26579f, 118.493004f },
        { 37.2402f, -128.4044f, 100.6656f },
        { 28.5f, -142.65921f, 77.855f },
        { 0.83379984f, -145.7742f, 72.8662f },
        { -18.092197f, -134.63681f, 90.691605f },
        { -9.351802f, -120.382f, 113.504f },
    },
    {
        { 26.1992f, -119.3948f, 115.084f },
        { 37.7034f, -133.0874f, 93.1714f },
        { 21.0788f, -145.2132f, 73.766f },
        { -7.0510006f, -143.6464f, 76.2732f },
        { -18.555199f, -129.954f, 98.186005f },
        { -1.9301987f, -117.827995f, 117.5914f },
    },
};

/* Fires a shot from the gun attachment (set 0x82) of `obj`, with muzzle effects when it has bones. */
void weapon_fireAttachedGun(Actor *obj, u8 fxOwner, s32 fxList) {
    Vec3f position;
#if VERSION >= VERSION_US
    Vec3f endpoint;
#endif
    Vec3f direction;
    Vec3f axis0;
    Vec3f axis1;
    Vec3f hit;
    Vec3f normal;
    Vec3f output0;
    Vec3f output1;
    Vec3f points[6];
    Vec3f *value0;
    Vec3f *value1;
    ModelAttachment *gun;
    u8 valid;
    s32 randomWord;
    s32 kind;
    s32 filter;
    f32 random1;
    f32 random0;

    gun = weapon_getGunAttachment(obj);
    if (gun != NULL) {
        particle_countShot(obj);
        weapon_getShotAxes(obj, &direction, &axis0, &axis1);

#if VERSION >= VERSION_US
        if ((obj->ob_matrix_ptr != NULL) && ((obj->cullMask & 0xF) != 0xF)) {
#else
        if (obj->ob_matrix_ptr != NULL) {
#endif
            valid = TRUE;
        } else {
            valid = FALSE;
        }

#if VERSION >= VERSION_US
        weapon_findShotStart(&valid, points, &position, &hit, &normal, &direction, &axis0, &axis1, &output0, &output1,
                      &value0, &value1, &endpoint, obj, gun);
#else
        weapon_findShotStart(&valid, points, &position, &hit, &normal, &direction, &axis0, &axis1, &output0, &output1,
                      &value0, &value1, obj, gun);
#endif

        random0 = math_randomFloat();
        random1 = math_randomFloat();
        randomWord = math_random();

        if (gIsMultiplayer != 0) {
            kind = HIT_35;
        } else {
            kind = HIT_1A;
        }

        if (obj->character_type == MODEL_WEASEL_BLACK_HELMET_AND_UNIFORM) {
            filter = 1;
        } else {
            filter = -1;
        }

#if VERSION >= VERSION_US
        weapon_spawnProjectile(&endpoint, &direction, value0, value1, 1, 0, 300.0f, 0.003333333414f,
                      (random0 * 10.0f) + 25.0f, (random1 * 200.0f) + 600.0f,
                      50.0f, (randomWord % 156U) + 100, obj, 99, 1, 1, 1,
                      0, 1, 0, kind, 0.0f, 0xFF, filter, 0,
                      fxOwner, fxList);
#else
        weapon_spawnProjectile(&position, &direction, value0, value1, 0, 300.0f, 0.003333333414f,
                      (random0 * 10.0f) + 25.0f, (random1 * 200.0f) + 600.0f,
                      50.0f, (randomWord % 156U) + 100, obj, 99, 1, 0, 1,
                      0, 1, 0, kind, 0.0f, 0xFF, filter, 0,
                      fxOwner, fxList);
#endif

        if (valid) {
            particle_spawnShortLightFlash(&position, fxOwner, fxList);
            /* byte 2 of an attachment is the owner bone it follows */
            particle_spawnBoneDirParticle(&hit, &normal, obj->ob_matrix_ptr[gun->bone], obj, 1.0f,
                          fxOwner, fxList);
            weapon_spawnMuzzleFlashes(&position, points, fxOwner, fxList);
        }
    }
}

/* Writes the world position of attachment set `setId` of `obj` to `out` (`obj`'s own position for -1). Debug is passed
 * the attachment itself. */
#if VERSION >= VERSION_US
void weapon_getAttachmentPos(Actor *obj, s16 setId, Vec3f *out) {
    const Vec3f *src;
    Vec3f *dst;
    ModelAttachment *attachment;

    if (setId == -1) {
        out->x = obj->xpos;
        out->y = obj->ypos;
        out->z = obj->zpos;
    } else {
        attachment = attach_find(obj, setId, 0);
        if (attachment == NULL) {
            out->x = obj->xpos;
            out->y = obj->ypos;
            out->z = obj->zpos;
        } else {
            src = &gAttachedGunMuzzle;
            dst = out;
            math_transformAttachmentOffsets(obj, attachment, 0, &src, &dst, 1);
        }
    }
}
#else
void weapon_getAttachmentPos(Actor *obj, ModelAttachment *attachment, Vec3f *out) {
    const Vec3f *src;
    Vec3f *dst;

    src = &gAttachedGunMuzzle;
    dst = out;
    math_transformAttachmentOffsets(obj, attachment, 0, &src, &dst, 1);
}
#endif

/* Like weapon_fireAttachedGun, but spawns its shot through effect_spawnProjectile. */
void weapon_fireAttachedGunProjectile(Actor *obj, u8 fxOwner, s32 fxList) {
    Vec3f position;
#if VERSION >= VERSION_US
    Vec3f endpoint;
#endif
    Vec3f direction;
    Vec3f axis0;
    Vec3f axis1;
    Vec3f hit;
    Vec3f normal;
    Vec3f output0;
    Vec3f output1;
    Vec3f points[6];
    Vec3f *value0;
    Vec3f *value1;
    ModelAttachment *gun;
    u8 valid;
#if VERSION >= VERSION_US
    s32 randomWord;
    s32 hasValue1;
#endif

    gun = weapon_getGunAttachment(obj);
    if (gun != NULL) {
        particle_countShot(obj);
        weapon_getShotAxes(obj, &direction, &axis0, &axis1);

        if (obj->ob_matrix_ptr != NULL) {
            valid = TRUE;
        } else {
            valid = FALSE;
        }

#if VERSION >= VERSION_US
        weapon_findShotStart(&valid, points, &position, &hit, &normal, &direction, &axis0, &axis1, &output0, &output1,
                      &value0, &value1, &endpoint, obj, gun);
#else
        weapon_findShotStart(&valid, points, &position, &hit, &normal, &direction, &axis0, &axis1, &output0, &output1,
                      &value0, &value1, obj, gun);
#endif

#if VERSION >= VERSION_US
        if (value1 == NULL) {
            hasValue1 = FALSE;
        } else {
            hasValue1 = TRUE;
        }

        randomWord = math_random();
        effect_spawnProjectile(&position, &direction, value0, value1, hasValue1, NULL, 54.00000381f, 0.01851851679f, 300.0f,
                      obj, 1, 1, 1, 0, 0x1A, 1, (randomWord % 5U) + 807, 0, fxOwner, fxList);
#else
        effect_spawnProjectile(&position, &direction, value0, value1, NULL, 54.00000381f, 0.01851851679f, 300.0f,
                      obj, 1, 1, 1, 0, 0x1A, 1, fxOwner, fxList);
#endif

        if (valid) {
            particle_spawnShortLightFlash(&position, fxOwner, fxList);
            particle_spawnBoneDirParticle(&hit, &normal, obj->ob_matrix_ptr[gun->bone], obj, 1.0f,
                          fxOwner, fxList);
            weapon_spawnMuzzleFlashes(&position, points, fxOwner, fxList);
        }
    }
}

/* Returns `obj`'s gun attachment (set 0x82), or NULL. */
ModelAttachment *weapon_getGunAttachment(Actor *obj) {
    return attach_find(obj, 0x82, 0);
}

/* Fills `direction`, `axis0` and `axis1` for `obj` through math_getActorAim. */
void weapon_getShotAxes(Actor *obj, Vec3f *direction, Vec3f *axis0, Vec3f *axis1) {
    math_getActorAim(obj, direction, axis0, axis1, 0.8110000491f);
}

/*
 * Finds where a shot starts. With `*valid` set, the points come from the gun's bone (weapon_getGunMuzzlePoints),
 * which can fail and clear `*valid`; otherwise the start is beside `obj`, to the right of `direction`.
 */
#if VERSION >= VERSION_US
void weapon_findShotStart(u8 *valid, Vec3f *points, Vec3f *position, Vec3f *hit, Vec3f *normal,
                   Vec3f *direction, Vec3f *axis0, Vec3f *axis1, Vec3f *output0, Vec3f *output1,
                   Vec3f **value0, Vec3f **value1, Vec3f *endpoint, Actor *obj, ModelAttachment *gun) {
    if (*valid) {
        *valid = weapon_getGunMuzzlePoints(points, position, hit, normal, endpoint, obj, gun);
    }
    if (!*valid) {
        f32 sideZ;
        f32 sideX;
        f32 dirX;

        dirX = direction->x;
        if ((0.0000999999974738f < fabsf(dirX)) || (0.0000999999974738f < fabsf(direction->z))) {
            f32 dirZ;
            f32 invLength;

            dirZ = direction->z;
            invLength = 1.0f / sqrtf((dirX * dirX) + (dirZ * dirZ));
            sideZ = dirZ * invLength;
            sideX = -dirX * invLength;
        } else {
            sideZ = 1.0f;
            sideX = 0.0f;
        }
        position->x = obj->xpos + (34.0f * sideX);
        position->y = obj->ypos + 49.0f;
        position->z = obj->zpos + (34.0f * sideZ);
        *endpoint = *position;
    }
    particle_intersectAimPlane(obj, position, direction, axis0, axis1, output0, output1, value0, value1, endpoint);
}
#else
/* Debug has no endpoint and no weapon_getGunMuzzlePoints: it transforms the gun's points here. */
void weapon_findShotStart(u8 *valid, Vec3f *points, Vec3f *position, Vec3f *hit, Vec3f *normal,
                   Vec3f *direction, Vec3f *axis0, Vec3f *axis1, Vec3f *output0, Vec3f *output1,
                   Vec3f **value0, Vec3f **value1, Actor *obj, ModelAttachment *gun) {
    if (*valid) {
        u8 i;
        const Vec3f *src[9];
        Vec3f *dst[9];
        u8 set;

        set = math_random() & 1;
        src[0] = &gAttachedGunMuzzle;
        src[1] = &gAttachedGunDirParticleFrom;
        src[2] = &gAttachedGunDirParticleTo;
        for (i = 0; i < 6; i++) {
            src[i + 3] = &gAttachedGunFlashPoints[set][i];
            dst[i + 3] = &points[i];
        }
        dst[0] = position;
        dst[1] = hit;
        dst[2] = normal;
        if (math_transformAttachmentOffsets(obj, gun, 0, src, dst, 9)) {
            normal->x -= hit->x;
            normal->y -= hit->y;
            normal->z -= hit->z;
        } else {
            *valid = FALSE;
        }
    }
    if (!*valid) {
        f32 sideZ;
        f32 sideX;

        if (direction->x != 0 || direction->z != 0) {
            f32 invLength;

            invLength = 1.0f / sqrtf((direction->x * direction->x) + (direction->z * direction->z));
            sideZ = direction->z * invLength;
            sideX = -direction->x * invLength;
        } else {
            sideZ = 1.0f;
            sideX = 0.0f;
        }
        position->x = obj->xpos + (34.0f * sideX);
        position->y = obj->ypos + 49.0f;
        position->z = obj->zpos + (34.0f * sideZ);
    }
    particle_intersectAimPlane(obj, position, direction, axis0, axis1, output0, output1, value0, value1, NULL);
}
#endif

/* Spawns six muzzle-flash particles at `position`, one per entry of `points`. */
void weapon_spawnMuzzleFlashes(Vec3f *position, Vec3f *points, u8 fxOwner, s32 fxList) {
    u8 i;
    s32 variant;
    s32 pad; // matching: unused stack slot
    ParticleDef50 spawn;

    spawn.texture = 0x5F;
    spawn.type = 5;
    spawn.renderModes = 0x2203;
    spawn.frame = 0;
    spawn.frameSpeed = 0;
    spawn.rgba[0] = 0xFF;
    spawn.rgba[1] = 0xFF;
    spawn.rgba[2] = 0xFF;
    spawn.rgba[3] = 0xFF;
    spawn.pos = *position;
    spawn.scale.x = 0.0f;
    spawn.scale.y = 0.0f;
    spawn.scale.z = 0.0f;
    spawn.flags = 0x40CC0009;
    spawn.colorLevel = 0xFF;
    spawn.primMode = 0;
    spawn.envMode = 7;
    spawn.viewportMask = 0xFF;
    spawn.zone = NULL;
    spawn.lifetime = (math_random() & 3) + 3;
    for (i = 0; i < 6; i++) {
        spawn.size.width = (math_randomFloat() * 11.10000038f) + 5.0f;
        spawn.size.height = (math_randomFloat() * 0.9990000725f) + 2.48300004f;
        spawn.rot = points[i];
        spawn.alpha = (math_random() % 156U) + 100;
        variant = (math_random() & 1) ? 2 : 0;
        /* port: spawn is 0x50 bytes, and the particle copies a whole ParticleDef (0x58), 8 past spawn. The N64
           copies stale stack bytes into material, fadeStart and fadeRate (measured:
           1,770 hits in one recording; material and fadeRate vary between hits). The particle code reads material only
           with flag 0x4000000, and fadeStart and fadeRate only with 0x8000000 or 0x10000000; the flags are
           0x40CC0009 at every hit. Give 0, as for the other stale bytes of
           question 77. The fields are set by name after the copy: at 64 bits
           sizeof(spawn) is 0x58 and its tail padding lands on material */
#ifdef NATIVE_PORT
        {
            ParticleDef full;

            bcopy(&spawn, &full, sizeof(spawn));
            full.material = 0;
            full.fadeStart = 0;
            full.fadeRate = 0;
            particle_newQuadParticle(&full, &gWhiteVtxColors, 0, 0, 0, 0x1B, variant + 1, 0, 0, 0, fxOwner, fxList);
        }
#else
        particle_newQuadParticle(&spawn, &gWhiteVtxColors, 0, 0, 0, 0x1B, variant + 1, 0, 0, 0, fxOwner, fxList);
#endif
    }
}

/* gObjectFilters object filter 1: rejects MODEL_WEASEL_BLACK_HELMET_AND_UNIFORM objects. weapon_fireAttachedGun
 * uses it for the shots of that model, so that they do not hit others of its kind. */
/* gObjectFilters[1]; 0x98 is MODEL_WEASEL_BLACK_HELMET_AND_UNIFORM (census: tools/dyntrace/dyntrace.sh --focus 0x98 --focus-borrow --frames 1830 L4). */
s32 weapon_filterNotBlackHelmetWeasel(Actor *obj, s32 self, s32 filterArg) {
    if (obj->character_type == MODEL_WEASEL_BLACK_HELMET_AND_UNIFORM) {
        return FALSE;
    }
    return TRUE;
}

#if VERSION >= VERSION_US
/*
 * Transforms the gun's muzzle points by its bone into world space. `normal` ends up relative to `hit`.
 * Returns FALSE if the transform fails.
 */
u8 weapon_getGunMuzzlePoints(Vec3f *points, Vec3f *position, Vec3f *hit, Vec3f *normal, Vec3f *endpoint,
                 Actor *obj, ModelAttachment *gun) {
    u8 i;
    const Vec3f *src[10];
    Vec3f *dst[10];
    u8 set;

    set = math_random() & 1;
    src[0] = &gAttachedGunMuzzle;
    src[1] = &gAttachedGunDirParticleFrom;
    src[2] = &gAttachedGunDirParticleTo;
    src[3] = &gAttachedGunShotStart;
    for (i = 0; i < 6; i++) {
        src[i + 4] = &gAttachedGunFlashPoints[set][i];
        dst[i + 4] = &points[i];
    }
    dst[0] = position;
    dst[1] = hit;
    dst[2] = normal;
    dst[3] = endpoint;
    if (math_transformAttachmentOffsets(obj, gun, 0, src, dst, 10)) {
        normal->x -= hit->x;
        normal->y -= hit->y;
        normal->z -= hit->z;
    } else {
        return FALSE;
    }
    return TRUE;
}
#endif
