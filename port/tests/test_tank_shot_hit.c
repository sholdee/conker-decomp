/*
 * The hit point of collision_applyRayHit. In the tank factory, a shot of kind 5 that hits the level
 * mesh makes a short segment through the hit and calls prop_segmentHitsCylinders, which writes a whole Vec3f to its
 * hit pointer. The game passes the address of one float, vc. On the N64 the other two floats land in frame words that
 * no code uses. Without the port edit they land on an end of the segment.
 *
 * The test runs the game's raycast.c, built with the game's flags (and the address sanitizer in Debug). Its
 * prop_segmentHitsCylinders checks the two ends, writes the hit point, and checks that the ends did not change. A hit
 * in another level must not make the call.
 *
 * The 64-bit Debug build has no sanitizer and passes without the port edit. The 32-bit sanitizer builds are the guard.
 */
#include <ultra64.h>
#include "structs.h"
#include "conker/actor.h"
#include "conker/attach.h"
#include "conker/blood.h"
#include "conker/collision.h"
#include "conker/effect.h"
#include "conker/event.h"
#include "conker/game.h"
#include "conker/particle.h"
#include "conker/prop.h"
#include <stdio.h>
#include <string.h>

Actor movement_obj[26];
u8 gIsMultiplayer;
s32 level;
const u8 gProjectileHitValues[20];
static int sCalls, sBadEnds, sChangedEnds, sImpacts;

s32 prop_segmentHitsCylinders(Vec3f *start, Vec3f *end, Vec3f *hit) {
    static const Vec3f front = { 105.0f, 190.0f, 315.0f }, back = { 95.0f, 210.0f, 285.0f };

    sCalls++;
    if (memcmp(start, &front, sizeof(front)) != 0 || memcmp(end, &back, sizeof(back)) != 0) {
        sBadEnds++;
    }
    hit->x = -1.0f, hit->y = -2.0f, hit->z = -3.0f;
    if (memcmp(start, &front, sizeof(front)) != 0 || memcmp(end, &back, sizeof(back)) != 0) {
        sChangedEnds++;
    }
    return 1;
}

void particle_spawnHitImpact(Vec3f *pos, Vec3f *dir, CollisionTri *surface, u8 kind, u8 owner, s32 list) {
    (void)pos, (void)dir, (void)surface, (void)kind, (void)owner, (void)list;
    sImpacts++;
}

/* The other calls of the function: a hit on the level mesh reaches only the first two. */
void func_15104608(f32 x, f32 y, f32 z, s32 owner) { (void)x, (void)y, (void)z, (void)owner; }
void actor_runHitHandler(Actor *obj, s32 type, void *arg) { (void)obj, (void)type, (void)arg; }
void actor_applyHeadShot(Actor *actor) { (void)actor; }
void actor_applyPartHit(Actor *actor, s32 part) { (void)actor, (void)part; }
s32 actor_hitScripted(Actor *v, s32 flags, u16 angle, s32 slot) { (void)v, (void)flags, (void)angle, (void)slot; return 0; }
void actor_playSound(s32 sound, Actor *actor) { (void)sound, (void)actor; }
void actor_playUntrackedSound(s32 sound, Actor *actor) { (void)sound, (void)actor; }
ModelAttachment *attach_attachInPlace(Actor *obj, Actor *target, s32 setId, s32 bone, s32 arg4, s32 noTranslation) {
    (void)obj, (void)target, (void)setId, (void)bone, (void)arg4, (void)noTranslation;
    return NULL;
}
void blood_spawnActorImpact(Actor *a, Vec3f *from, Vec3f *to, Vec3f *dir, u8 owner, s32 list) {
    (void)a, (void)from, (void)to, (void)dir, (void)owner, (void)list;
}
void blood_spawnFatalHit(Actor *actor, u8 owner, s32 list) { (void)actor, (void)owner, (void)list; }
void effect_flashViewLightBlue(u8 owner, s32 kind) { (void)owner, (void)kind; }
void effect_spawnLargeObjBurstAt(Vec3f *pos, u8 owner, s32 kind) { (void)pos, (void)owner, (void)kind; }
void effect_spawnRayHitDebris(Vec3f *pos, u8 owner, s32 list) { (void)pos, (void)owner, (void)list; }
void effect_spawnRaySurfaceImpact(CollisionTri *t, Vec3f *pos, Vec3f *dir, u8 owner, s32 list) {
    (void)t, (void)pos, (void)dir, (void)owner, (void)list;
}
void math_getHeadingElevation(Vec3f *v, f32 *heading, f32 *elevation) { (void)v; *heading = 0.0f, *elevation = 0.0f; }
u32 math_random(void) { return 0; }

static s32 shoot(s32 inLevel) {
    RayHit hit;

    memset(&hit, 0, sizeof(hit));
    hit.hitType = 1;
    hit.pos.x = 100.0f, hit.pos.y = 200.0f, hit.pos.z = 300.0f;
    hit.dir.x = 1.0f, hit.dir.y = -2.0f, hit.dir.z = 3.0f;
    level = inLevel;
    sCalls = sBadEnds = sChangedEnds = sImpacts = 0;
    return collision_applyRayHit(&movement_obj[0], &hit, 5);
}

int main(void) {
    int failed = 0;

    if (shoot(LEVEL_W2_TANK_FACTORY) != 1 || sCalls != 1 || sBadEnds != 0 || sImpacts != 0) {
        printf("tank factory: calls %d, wrong ends %d, impacts %d\n", sCalls, sBadEnds, sImpacts);
        failed = 1;
    }
    if (sChangedEnds != 0) {
        printf("the hit point has no room: its write changed an end of the segment\n");
        failed = 1;
    }
    if (shoot(0) != 1 || sCalls != 0) {
        printf("another level: calls %d\n", sCalls);
        failed = 1;
    }
    if (!failed) printf("tank_shot_hit: ok (%d-bit)\n", (int)sizeof(void *) * 8);
    return failed;
}
