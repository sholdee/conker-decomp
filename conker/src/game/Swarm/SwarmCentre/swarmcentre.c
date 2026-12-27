#include <ultra64.h>
#include <math.h>
#include "conker/actor.h"
#include "conker/camera.h"
#include "conker/collision.h"
#include "conker/effect.h"
#include "conker/game.h"
#include "conker/math.h"
#include "conker/sound.h"
#include "conker/swarm.h"
#include "conker/view.h"
#include "version.h"

/* Not referenced in this build. In the ECTS build (August 2000) swarm_updateSwarm sets this flag and returns when it
 * is already set, and the per-frame hook that is swarm_doNothing here clears it. */
static u8 D_800DD420;


/* Object type 0x3A: a swarm centre that steers towards a target and owns a group of members. */
struct Swarm {
    /* 0x00 */ EffectHeader header;
    /* port: keep the packed coordinates' word values and place the halfwords in host order. */
#ifdef NATIVE_PORT
    /* 0x10 */ union {
        f32 *pos;
        struct { s16 y; s16 x; } fixed;
        s32 packed;
    } target;
    /* 0x14 */ union {
        struct { u16 unused; s16 z; };
        s32 packed;
    } targetZ;
#else
    /* 0x10 */ union {
        f32 *pos;                       /* when targetZ.z == -0x8000 */
        struct { s16 x; s16 y; } fixed; /* otherwise, with targetZ.z */
        s32 packed;
    } target;
    /* 0x14 */ union {
        s16 z;
        s32 packed;
    } targetZ;
#endif
    /* 0x18 */ s32 x;
    /* 0x1C */ s32 y;
    /* 0x20 */ s32 z;
    /* 0x24 */ void *floorTri; /* collision_findFloorInRange's floor triangle (only debug calls it) */
    /* 0x28 */ s16 prevX;
    /* 0x2A */ s16 prevY;
    /* 0x2C */ s16 prevZ;
    /* 0x2E */ u16 sfxHandle;
    /* 0x30 */ s16 yOffset;
    /* 0x32 */ s16 speed;
    /* 0x34 */ u8 tag;
    /* 0x35 */ u8 memberCount;
    /* 0x36 */ u8 viewMask; /* bit i set when visible in view i */
    /* 0x37 */ u8 playSfx;
};

/* Per-member state; a template copy of it initialises each new member. */
typedef struct SwarmMemberState {
    /* 0x00 */ TextureDesc *anim; /* an entry of gEffectAnimTextures */
#ifdef NATIVE_PORT /* port: phase 6, runtime-view slot (question 51): the swarm pointer shares the four bytes of BillboardTemplate.unk4 */
    /* 0x04 */ u32 swarm;
#else
    /* 0x04 */ Swarm *swarm;
#endif
    /* 0x08 */ s32 steer; /* (heading << 4) | timer */
    /* 0x0C */ s16 frame;
    /* 0x0E */ s16 frameStep;
    /* 0x10 */ s16 x;
    /* 0x12 */ s16 y;
    /* 0x14 */ s16 z;
    /* 0x16 */ s16 velX;
    /* 0x18 */ s16 velZ;
    /* 0x1A */ s16 angle;
    /* 0x1C */ u8 subX; /* fractional (1/256) parts of x, z, y */
    /* 0x1D */ u8 subZ;
    /* 0x1E */ u8 subY;
    /* 0x1F */ s8 callback; /* index into gParticleCallbacks: 6, swarm_updateMember */
    /* 0x20 */ s16 velY;
    /* 0x22 */ s16 accelY;
    /* 0x24 */ s16 width;
    /* 0x26 */ s16 height;
    /* 0x28 */ s16 life;
    /* 0x2A */ s8 fadeStep;
    /* 0x2B */ u8 turnRate;
    /* 0x2C */ u8 primR;
    /* 0x2D */ u8 primG;
    /* 0x2E */ u8 primB;
    /* 0x2F */ u8 primA;
    /* 0x30 */ u8 pad30[0x4];
    /* 0x34 */ u16 flags; /* BILLBOARD_* */
    /* 0x36 */ u8 pad36[0x2];
} SwarmMemberState; /* size 0x38 */

/* Object type 0x3B: one member of a Swarm. */
struct SwarmMember {
    /* 0x00 */ EffectHeader header;
    /* 0x10 */ SwarmMemberState s;
    /* 0x48 */ s8 onDeath; /* index into gObjectCallbacks, -1 = none */
};

/* Spawns a swarm at (x, y, z) following targetPos (or the fixed point x, y, z), plus memberCount members. */
void swarm_createSwarm(u8 memberCount, f32 *targetPos, u8 tag, s32 x, s32 y, s32 z, s32 unused, s32 life, u8 owner,
                   s32 playSfx, s32 size) {
    SwarmMemberState template;
    Swarm *swarm;
    SwarmMember *member;
    s32 i;
    s32 angle;
    f32 c;
    f32 s;
    f32 r;
    s32 px;
    s32 pz;
    s32 py;
    s32 pad; // matching: unused stack slot keeps the frame size

#if VERSION >= VERSION_US
    swarm = effect_newObject(OBJ_TYPE_3A, 0, sizeof(Swarm), 0, owner, 1);
#else
    swarm = effect_newObject(OBJ_TYPE_3A, 0, sizeof(Swarm), 0, owner);
#endif
    if (swarm == NULL) {
        return;
    }
    if (size == 0) {
        size = 280;
    } else {
        size = 140;
    }
    if (targetPos != NULL) {
        swarm->target.pos = targetPos;
        swarm->targetZ.packed = 0x80000000;
    } else {
        swarm->target.packed = (x << 16) | (y & 0xFFFF);
        swarm->targetZ.packed = z << 16;
    }
    swarm->x = x;
    swarm->y = y;
    swarm->z = z;
    swarm->yOffset = 0;
    /* EU's speeds are 6/5 of US (960 and 1920, US 800 and 1600): presumably the same speed per second at PAL's 50 Hz */
#if VERSION == VERSION_EU
    swarm->speed = 960;
#else
    swarm->speed = 800;
#endif
    swarm->memberCount = memberCount;
    swarm->tag = tag;
    swarm->playSfx = playSfx;
    swarm->sfxHandle = 0;
    if (0) {} // matching: the extra basic block steers IDO's register allocation
    template.anim = gEffectAnimTextures[6];
#ifdef NATIVE_PORT /* port: phase 6, runtime-view cast (question 51): store the swarm pointer in the billboard's four-byte slot */
    template.swarm = (u32)(size_t)swarm;
#else
    template.swarm = swarm;
#endif
    /* port: the code never writes steer, subX, subZ and subY, so the N64 reads stale stack bytes that vary from
       call to call. Strict replay takes them from the recording; free play gets 0 (question 69) */
#ifdef NATIVE_PORT
    {
        extern void port_staleBytes(unsigned site, unsigned char *bytes, unsigned size);
        unsigned char stale[7]; /* the N64 bytes at template + 0x08 (steer) and + 0x1C (subX, subZ, subY) */

        port_staleBytes(1, stale, sizeof(stale));
        template.steer = (s32)((u32)stale[0] << 24 | (u32)stale[1] << 16 | (u32)stale[2] << 8 | stale[3]);
        template.subX = stale[4];
        template.subZ = stale[5];
        template.subY = stale[6];
    }
#endif
    template.velX = 0;
    template.velZ = 0;
    template.angle = 0;
    template.callback = 6;
    template.velY = 0;
    template.accelY = 0;
    template.width = size;
    template.height = size;
    template.life = life;
    template.fadeStep = 0;
    template.primR = 0xFF;
    template.primG = 0xFF;
    template.primB = 0xFF;
    template.primA = 0xFF;
    template.flags = 0;
    for (i = 0; i < memberCount; i++) {
        angle = math_random() & 0xFF;
        c = math_sinBinAngle(angle);
        s = math_cosBinAngle(angle);
        r = (math_random() & 0xFFFF) * 50.0f * (1.0f / 65536.0f);
        px = x + r * c;
        pz = z + r * s;
#if VERSION >= VERSION_US
        py = (math_random() & 0xFF) + y - 78;
#else
        py = (math_random() & 0xFF) + y - 128;
#endif
        template.turnRate = (math_random() & 7) + 7;
        template.frame = 0;
        template.frameStep = 0;
        template.x = px;
        template.y = py;
        template.z = pz;
#if VERSION >= VERSION_US
        member = effect_newObject(OBJ_TYPE_3B, 0, sizeof(SwarmMember), 0, owner, 1);
#else
        member = effect_newObject(OBJ_TYPE_3B, 0, sizeof(SwarmMember), 0, owner);
#endif
        if (member == NULL) {
            break;
        }
        bcopy(&template, &member->s, sizeof(template));
        member->onDeath = -1;
    }
}


/* Member update: steer towards the swarm, bob up and down, and pick a sprite from its velocity relative to camera_global_Cameras->TrueCameraAngle. */
void swarm_updateMember(SwarmMember *member) {
    s32 timer;
    s32 turn;
    s32 delta;
    s32 velX;
    s32 diff;
    s32 angle;
    s32 heading;
    s32 v;
    s32 absDiff;
    f32 dist;
    f32 x;
    f32 y;
    f32 z;
    s32 rnd;
    Vec3f vec; /* direction to the target; only x and z are set */
    f32 dx;
    f32 dz;
    f32 s;
    f32 c;
    f32 radius;
    u8 yaw;
    Camera *gp;
    Swarm *swarm;
#if VERSION >= VERSION_US
    s32 fast;
#endif

    { // matching: -g3 scope (with a local) is a scheduling barrier for as1
        s32 pad;

#ifdef NATIVE_PORT /* port: phase 6, runtime-view cast (question 51): read the swarm pointer from the billboard's four-byte slot */
        swarm = (Swarm *)(size_t)member->s.swarm;
#else
        swarm = member->s.swarm;
#endif
        angle = member->s.angle;
        x = swarm->x;
        y = swarm->y;
        z = swarm->z;
#if VERSION >= VERSION_US
#if VERSION == VERSION_EU
        if (swarm->speed > 960) {
#else
        if (swarm->speed > 800) {
#endif
            fast = TRUE;
        } else {
            fast = FALSE;
        }
#endif
        y += swarm->yOffset;
    }
    dx = x - swarm->x;
    dz = z - swarm->z;
    dist = sqrtf(dx * dx + dz * dz);
    if (dist > 100.0f) {
        dist = 100.0f / dist;
        x = dx * dist + swarm->x;
        z = dz * dist + swarm->z;
    }
    vec.x = x - member->s.x;
    vec.z = z - member->s.z;
    timer = member->s.steer & 0xF;
    if (timer == 0) {
        heading = math_vec3HeadingBin(&vec);
        heading += (s32)(math_random() & 0x1F) - 15;
#if VERSION >= VERSION_US
        if (!fast) {
            timer = 10;
        } else {
            timer = 2;
        }
#else
        timer = 10;
#endif
    } else {
        timer--;
        heading = (member->s.steer >> 4) & 0xFF;
    }
    member->s.steer = ((heading & 0xFF) << 4) | timer;
    turn = member->s.turnRate;
#if VERSION >= VERSION_US
    if (fast) {
        turn *= 2;
    }
#endif
    if (angle < heading) {
        delta = turn;
    } else {
        delta = -turn;
    }
    diff = heading - angle;
    if (diff < 0) {
        absDiff = -diff;
    } else {
        absDiff = diff;
    }
    if (absDiff >= 0x80) {
        delta = -delta;
    }
    angle += delta;
    if (angle < 0) {
        angle += 0x100;
    } else if (angle >= 0x100) {
        angle -= 0x100;
    }
    radius = swarm->speed;
    velX = math_sinBinAngle(angle) * radius;
    c = -math_cosBinAngle(angle);
    member->s.velX = velX;
    member->s.velZ = c * radius;
    member->s.angle = angle;
    rnd = (math_random() & 0x7F) + 100;
    if ((math_random() & 0x3F) + (y + 50.0f) < member->s.y) {
        member->s.accelY = -rnd;
    } else {
        member->s.accelY = rnd;
    }
    if (member->s.velY > 0x400) {
        member->s.velY = 0x400;
    } else if (member->s.velY < -0x400) {
        member->s.velY = -0x400;
    }
    gp = camera_global_Cameras;
    yaw = gp->TrueCameraAngle * (256.0f / 360.0f);
    s = math_sinBinAngle(yaw);
    c = math_cosBinAngle(yaw);
    v = member->s.velX * c - member->s.velZ * s;
    if (v >= 0) {
        member->s.flags = 0;
    } else {
        member->s.flags = BILLBOARD_FLIP_S;
        v = -v;
    }
    if (v > 0x200) {
        v = 6;
    } else if (v > 0x100) {
        v = 7;
    } else {
        v = member->s.velX * s + member->s.velZ * c;
        if (v >= 0) {
            v = 8;
        } else {
            v = 9;
        }
    }
    member->s.anim = gEffectAnimTextures[v];
    member->s.frame ^= 0x100;
}

/* Member hook: defers to effect_drawBillboard only when the swarm's viewMask has bit `view` set. */
Gfx *swarm_drawMember(Gfx *gfx, SwarmMember *member, s16 view) {
    Swarm *swarm;

#ifdef NATIVE_PORT /* port: phase 6, runtime-view cast (question 51): read the swarm pointer from the billboard's four-byte slot */
    swarm = (Swarm *)(size_t)member->s.swarm;
#else
    swarm = member->s.swarm;
#endif
    if (swarm->viewMask & (1 << view)) {
        return effect_drawBillboard(gfx, (BillboardParticle *)member, view);
    }
    return gfx;
}

/* The empty function at 0x151787A4. */
/* An empty callback: the function table gObjectFrameHooks points here. */
void swarm_doNothing(void) {
}

/*
 * Swarm update: move up to 16 units towards the target, recompute viewMask, update the looping sound,
 * and speed members up while far from the target.
 */
// matching: x, y, z are scratch parameters; as locals IDO allocates them differently
#if VERSION >= VERSION_US
void swarm_updateSwarm(Swarm *swarm, s32 x, s32 y, s32 z) {
    f32 tx;
    f32 ty;
    f32 tz;
    f32 dx;
    f32 dy;
    f32 dz;
    f32 dist;
    s32 i;
    s32 mask;
    s32 px;
    s32 py;
    s32 pz;
    s32 ix;
    s32 iy;
    s32 iz;
    s32 distSq;
    s16 targetZ;
    f32 fx;
    f32 fy;
    f32 fz;

    targetZ = swarm->targetZ.z;
    x = swarm->x;
    y = swarm->y;
    z = swarm->z;
    swarm->prevX = x;
    swarm->prevY = y;
    swarm->prevZ = z;
    if (targetZ == -0x8000) {
        f32 *pos = swarm->target.pos;

        tx = pos[0];
        ty = pos[1];
        tz = pos[2];
    } else {
        tx = swarm->target.fixed.x;
        ty = swarm->target.fixed.y;
        tz = targetZ;
    }
    fx = x;
    fy = y;
    fz = z;
    dx = tx - fx;
    dy = ty - fy;
    dz = tz - fz;
    dist = sqrtf(dx * dx + dy * dy + dz * dz);
    if (dist > 1.0f) {
        dist = 16.0f / dist;
        swarm->x = x + dx * dist;
        swarm->y = y + dy * dist;
        swarm->z = z + dz * dist;
    }
    { // matching: -g3 scope (with a local) is a scheduling barrier for as1
        s32 pad;
        mask = 0;
        for (i = 0; i <= gScreenLayout; i++) {
            if (view_testCylinderInView(&gViews[i], gViewMatrices[i], swarm->x, swarm->y, swarm->z,
                              100.0f, 100.0f, 2500.0f)) {
                mask |= 1 << i;
            }
    }
    }
    swarm->viewMask = mask;
    if (swarm->playSfx) {
        if (swarm->sfxHandle == 0) {
            swarm->sfxHandle = sound_playAt(0x4A2, 10000, 0, 0, 0, swarm->x, swarm->y, swarm->z, 100, 800);
        } else {
            sound_setVoiceSpatial(swarm->sfxHandle, 10000, 0, 0, 0, swarm->x, swarm->y, swarm->z, 100, 800);
        }
    }
    if (swarm->targetZ.z == -0x8000) {
        f32 *pos = swarm->target.pos;

        px = pos[0];
        py = pos[1];
        pz = pos[2];
    } else {
        px = swarm->target.fixed.x;
        py = swarm->target.fixed.y;
        pz = swarm->targetZ.z;
    }
    py += swarm->yOffset;
    ix = px - swarm->x;
    iy = py - swarm->y;
    iz = pz - swarm->z;
    distSq = ix * ix + iy * iy + iz * iz;
    if (distSq < 0 || distSq == 0) {} // matching: the empty test shifts IDO's temp register numbering
#if VERSION == VERSION_EU
    if (distSq > 10000) {
        if (swarm->speed != 1920) {
            swarm->speed += gFrameTicks + 40;
            if (swarm->speed > 1920) {
                swarm->speed = 1920;
            }
        }
    } else {
        if (swarm->speed != 960) {
            swarm->speed -= gFrameTicks + 40;
            if (swarm->speed < 960) {
                swarm->speed = 960;
            }
        }
    }
#else
    if (distSq > 10000) {
        if (swarm->speed != 1600) {
            swarm->speed += gFrameTicks + 40;
            if (swarm->speed > 1600) {
                swarm->speed = 1600;
            }
        }
    } else {
        if (swarm->speed != 800) {
            swarm->speed -= gFrameTicks + 40;
            if (swarm->speed < 800) {
                swarm->speed = 800;
            }
        }
    }
#endif
}
#else
void swarm_updateSwarm(Swarm *swarm) {
    s32 pad[2]; // matching: unused stack slots
    s32 z;
    s32 i;
    Actor probe;
    f32 tx;
    f32 ty;
    f32 tz;
    f32 dx;
    f32 dy;
    f32 dz;
    f32 dist = 0.0f; // matching: dead initializer; it raises dist's register priority (6 / dist then takes f12)
    s32 mask;
    s32 pad2[2]; // matching: unused stack slots

    swarm->prevX = swarm->x;
    swarm->prevY = swarm->y;
    swarm->prevZ = swarm->z;
    if (swarm->targetZ.z == -0x8000) {
        f32 *pos = swarm->target.pos;

        tx = pos[0];
        ty = pos[1];
        tz = pos[2];
    } else {
        tx = swarm->target.fixed.x;
        ty = swarm->target.fixed.y;
        z = swarm->targetZ.z; // matching: the target z goes through a local (the ROM keeps it in a3)
        tz = z;
    }
    dx = tx - swarm->x;
    dy = ty - swarm->y;
    dz = tz - swarm->z;
    dist = sqrtf(dx * dx + dy * dy + dz * dz);
    if (dist > 1.0f) {
        dist = 6.0f / dist;
        swarm->x += dx * dist;
        swarm->y += dy * dist;
        swarm->z += dz * dist;
    }
    {
        f32 floorY;

        collision_findFloorInRange(&swarm->floorTri, NULL, &floorY, NULL, NULL, NULL, swarm->x, swarm->y, swarm->z,
                                   swarm->prevY, 0, NULL, -10000.0f, swarm->y);
        if (swarm->y < floorY + 70.0f) {
            swarm->y = floorY + 70.0f;
        }
        probe.xpos = swarm->x;
        probe.ypos = swarm->y;
        probe.zpos = swarm->z;
        probe.type = 44;
        probe.inwater = 0;
        probe.character_type = 0;
        probe.yspd = 0.0f;
        probe.shad = 0.0f;
        collision_resolveActorWalls(swarm->prevX, swarm->prevY, swarm->prevZ, &probe, 0, 0);
        swarm->x = probe.xpos;
        swarm->y = probe.ypos;
        swarm->z = probe.zpos;
        mask = 0;
        for (i = 0; i <= gScreenLayout; i++) {
            if (view_testCylinderInView(&gViews[i], gViewMatrices[i], swarm->x, swarm->y, swarm->z, 100.0f, 100.0f,
                                        2500.0f)) {
                mask |= 1 << i;
            }
        }
    }
    swarm->viewMask = mask;
    if (swarm->playSfx) {
        if (swarm->sfxHandle == 0) {
            swarm->sfxHandle = sound_playAt(0x4A2, 10000, 0, 0, 0, swarm->x, swarm->y, swarm->z, 100, 800);
        } else {
            sound_setVoiceSpatial(swarm->sfxHandle, 10000, 0, 0, 0, swarm->x, swarm->y, swarm->z, 100, 800);
        }
    }
}
#endif

/* Returns the live swarm with the given tag, or NULL. */
Swarm *swarm_findByTag(u8 tag) {
    Swarm *swarm;

    for (swarm = (Swarm *)gObjectLists[0][OBJ_TYPE_3A]; swarm != NULL; swarm = (Swarm *)swarm->header.next) {
        if (swarm->tag == tag) {
            return swarm;
        }
    }
    return NULL;
}

/* Makes the swarm with the given tag follow targetPos. */
void swarm_setTarget(u8 tag, f32 *targetPos, s16 yOffset) {
    Swarm *swarm;

    swarm = swarm_findByTag(tag);
    if (swarm != NULL) {
        swarm->target.pos = targetPos;
        swarm->targetZ.packed = 0x80000000;
        swarm->yOffset = yOffset;
    }
}

/* Makes the swarm with the given tag head for the fixed point (x, y, z). */
void swarm_setTargetPoint(u8 tag, s32 x, s32 y, s32 z, s16 yOffset) {
    Swarm *swarm;

    swarm = swarm_findByTag(tag);
    if (swarm != NULL) {
        swarm->target.packed = (x << 16) | (y & 0xFFFF);
        swarm->targetZ.packed = z << 16;
        swarm->yOffset = yOffset;
    }
}

/* Returns the distance from the swarm with the given tag to movement_obj[index], or 1 if there is none. */
s32 swarm_getDistanceToActor(u8 tag, s32 index) {
    Swarm *swarm;
    s32 dx;
    s32 dy;
    s32 dz;
    s32 sum;

    swarm = swarm_findByTag(tag);
    if (swarm != NULL) {
        dx = movement_obj[index].xpos - swarm->x;
        dy = movement_obj[index].ypos - swarm->y;
        dz = movement_obj[index].zpos - swarm->z;
        dx = dx * dx;
        dy = dy * dy;
        dz = dz * dz;
        sum = dx + dy + dz;
        return sqrtf(sum);
    }
    return 1;
}

/* Stops the swarm's sound, frees all of its members, then frees the swarm. */
void swarm_freeSwarm(Swarm *swarm) {
    SwarmMember *next;
    SwarmMember *member;

    member = (SwarmMember *)gObjectLists[0][OBJ_TYPE_3B];
    sound_stop(swarm->sfxHandle);
    while (member != NULL) {
        next = (SwarmMember *)member->header.next;
#ifdef NATIVE_PORT /* port: phase 6, runtime-view cast (question 51): compare the swarm pointer with the address in the billboard's four-byte slot */
        if ((u32)(size_t)swarm == member->s.swarm) {
#else
        if (swarm == member->s.swarm) {
#endif
            effect_destroyObject(&member->header);
        }
        member = next;
    }
    effect_defaultFree(&swarm->header);
}

/* Destroys the swarm with the given tag. */
void swarm_destroyByTag(u8 tag) {
    swarm_freeSwarm(swarm_findByTag(tag));
}
