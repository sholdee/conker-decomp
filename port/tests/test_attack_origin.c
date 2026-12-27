/* actor_testAttack takes the start of its line of sight test from the first 12 bytes of the attacker's attachment. On the N64
   these are the type, the kind, two uncleared bytes and the two list links. At 64 bits the links are elsewhere. The
   stand-in for the ray records the start. The test wants the words that the N64 reads, so the 32-bit builds fail without the edit, too. */
#include <stdio.h>
#include <string.h>
#include "conker/actor.h"
#include "conker/anim.h"
#include "conker/collision.h"
#include "conker/event.h"
#include "conker/game.h"
#include "conker/math.h"
#include "structs.h"

#define DUMMY 25 /* the slot of actor_runAttackAt's dummy attacker */

static f32 gStart[3];
static int gRays;

/* The data and the callees that actor_testAttack reaches. */
Actor movement_obj[26];
f32 gActorTimeStep = 1.0f;
u8 gCutsceneStates[2];
ActorAnim *gModelAnimTables[187];
u8 dc_glbl_CharNum;
const HitReaction gDefaultHitReactions[] = { { .flags = 0x2000, .unkE = 50 } }; /* the sight flag and a range */
f32 gHitPointX;
f32 gHitPointY;
f32 gHitPointZ;

s32 collision_castRayWorld(f32 x, f32 y, f32 z, f32 dx, f32 dy, f32 dz, void *a6, CollisionTri *a7, f32 *hitX, f32 *hitY, f32 *hitZ,
                           f32 *distance, s32 *a12, s32 *a13, f32 a14) {
    (void)dx, (void)dy, (void)dz, (void)a6, (void)a7, (void)hitX, (void)hitY, (void)hitZ, (void)a12, (void)a13, (void)a14;
    gStart[0] = x;
    gStart[1] = y;
    gStart[2] = z;
    gRays++;
    *distance = 0.0f;
    return 1;
}

f32 math_cos(f32 angle) {
    return __builtin_cosf(angle);
}

f32 math_sin(f32 angle) {
    return __builtin_sinf(angle);
}

f32 math_vec3Length(const Vec3f *vector) {
    (void)vector;
    return 1.0f;
}

static u32 bits(f32 value) {
    u32 word;

    memcpy(&word, &value, sizeof(word));
    return word;
}

static int check(const char *name, int slot, void *attachment, const u32 *expected) {
    Actor *attacker = &movement_obj[slot];
    Actor *victim = &movement_obj[1];

    memset(movement_obj, 0, sizeof(movement_obj));
    attacker->type = 1;
    attacker->character_type = 0xFF;
    attacker->doing_hit = 1;
    attacker->doingHitTimer = 100.0f;
    attacker->scale_xz = attacker->scale_y = 0.5f;
    attacker->noshove = 0x100;
    attacker->attachments = attachment;
    victim->type = 1;
    victim->energy = 1;
    victim->hitRadius = 50;
    victim->hitHeight = 50;
    victim->xpos = 10.0f;
    gRays = 0;
    actor_testAttack(attacker, slot);
    if (gRays != 1 || bits(gStart[0]) != expected[0] || bits(gStart[1]) != expected[1] || bits(gStart[2]) != expected[2]) {
        fprintf(stderr, "%s: %d rays from %08X %08X %08X, expected 1 from %08X %08X %08X\n", name, gRays, (unsigned)bits(gStart[0]),
                (unsigned)bits(gStart[1]), (unsigned)bits(gStart[2]), (unsigned)expected[0], (unsigned)expected[1],
                (unsigned)expected[2]);
        return 1;
    }
    return 0;
}

int main(void) {
    static const u8 old[3][2] = { { 0, 0 }, { 0x12, 0x44 }, { 0xC6, 0x35 } }; /* what the two uncleared bytes can hold */
    static Attachment attachment;
    static Vec3f point = { 1.0f, 2.0f, 3.0f };
    u32 words[3];
    int failed = 0;

    for (int i = 0; i < 3; i++) {
        memset(&attachment, 0x5A, sizeof(attachment));
        attachment.header.type = 0x24;
        attachment.header.kind = 1;
        attachment.header.pad2[0] = old[i][0];
        attachment.header.pad2[1] = old[i][1];
        attachment.header.prev = (EffectHeader *)(size_t)0x80123450u;
        attachment.header.next = (EffectHeader *)(size_t)0x80234560u;
        words[0] = 0x24010000u | (u32)old[i][0] << 8 | old[i][1];
        words[1] = 0x80123450u;
        words[2] = 0x80234560u;
        failed |= check("attachment", 0, &attachment, words);
    }
    memcpy(words, &point, sizeof(words));
    failed |= check("dummy attacker", DUMMY, &point, words);
    return failed;
}
