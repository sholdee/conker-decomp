/*
 * The aim check of event_fireVolley. aim_isPointInCone writes three floats to its out pointer, and
 * the game passes the address of the one float dist. On the N64 the other two floats land in pad, which no code uses.
 * Without the port edit they land on the registers that event_fireVolley saved, so its caller gets two floats in place
 * of its own values.
 *
 * The test runs the game's timedevent.c, built with the game's flags. A small assembly caller puts known values in the
 * registers that a callee must keep, calls event_fireVolley, and reports each register that changed. The test also
 * checks the aimed shot, the shot that is not aimed, and the call with no hit.
 *
 * The 64-bit Debug build has no sanitizer and passes without the port edit. The 32-bit sanitizer builds are the guard.
 */
#include <ultra64.h>
#include "structs.h"
#include "conker/actor.h"
#include "conker/aim.h"
#include "conker/particle.h"
#include "conker/effect.h"
#include "conker/event.h"
#include <stdio.h>
#include <string.h>

#ifdef __x86_64__
__asm__(".text\n.globl call_volley\n.type call_volley,@function\ncall_volley:\n"
        "push %rbp\npush %rbx\npush %r12\npush %r13\npush %r14\npush %r15\nsub $8,%rsp\n"
        "mov $0x11111111,%ebp\nmov $0x22222222,%ebx\nmov $0x33333333,%r12d\nmov $0x44444444,%r13d\n"
        "mov $0x55555555,%r14d\nmov $0x66666666,%r15d\ncall event_fireVolley\nxor %eax,%eax\n"
        "cmp $0x11111111,%rbp\nje 1f\nor $1,%eax\n1: cmp $0x22222222,%rbx\nje 1f\nor $2,%eax\n"
        "1: cmp $0x33333333,%r12\nje 1f\nor $4,%eax\n1: cmp $0x44444444,%r13\nje 1f\nor $8,%eax\n"
        "1: cmp $0x55555555,%r14\nje 1f\nor $16,%eax\n1: cmp $0x66666666,%r15\nje 1f\nor $32,%eax\n"
        "1: add $8,%rsp\npop %r15\npop %r14\npop %r13\npop %r12\npop %rbx\npop %rbp\nret\n"
        ".section .note.GNU-stack,\"\",@progbits\n.text\n");
#else
__asm__(".text\n.globl call_volley\n.type call_volley,@function\ncall_volley:\n"
        "push %ebp\npush %ebx\npush %esi\npush %edi\nsub $12,%esp\n"
        "mov $0x11111111,%ebp\nmov $0x22222222,%ebx\nmov $0x33333333,%esi\nmov $0x44444444,%edi\n"
        "call event_fireVolley\nxor %eax,%eax\n"
        "cmp $0x11111111,%ebp\nje 1f\nor $1,%eax\n1: cmp $0x22222222,%ebx\nje 1f\nor $2,%eax\n"
        "1: cmp $0x33333333,%esi\nje 1f\nor $4,%eax\n1: cmp $0x44444444,%edi\nje 1f\nor $8,%eax\n"
        "1: add $12,%esp\npop %edi\npop %esi\npop %ebx\npop %ebp\nret\n"
        ".section .note.GNU-stack,\"\",@progbits\n.text\n");
#endif
u32 call_volley(void);

Actor movement_obj[26];
Actor *gCurrentActor;
u8 gBoneMatricesFlushed;
s32 gScreenLayout;
static int sHit;
static u32 sRandom;
static Actor *sShot;

s32 aim_isPointInCone(s32 objIndex, s32 refBone, s32 bone, f32 x, f32 y, f32 z, f32 *out, f32 range, s32 noCheck,
                      s32 axisMode) {
    (void)objIndex, (void)refBone, (void)bone, (void)range, (void)noCheck, (void)axisMode;
    if (sHit) {
        out[0] = x;
        out[1] = y;
        out[2] = z;
    }
    return sHit;
}

u32 math_random(void) { return sRandom; }
f32 math_atan2(f32 x, f32 z) { (void)x, (void)z; return 1.0f; }
Actor *actor_alloc(void) { return sShot = &movement_obj[1]; }
void guMtxL2F(float mf[4][4], Mtx *m) { (void)mf, (void)m; }
void math_transformPoint(MtxF m, f32 x, f32 y, f32 z, f32 *ox, f32 *oy, f32 *oz) { (void)m; *ox = x; *oy = y; *oz = z; }
void *collision_createPartSet(Actor *a, s32 b, f32 c, s32 d) { (void)a, (void)b, (void)c, (void)d; return NULL; }
void *light_allocGfxLights(s32 count) { (void)count; return NULL; }
void *light_allocAmbients(void) { return NULL; }
CharacterWatcher *effect_newCharacterWatcher(Actor *a, u8 b, s32 c) { (void)a, (void)b, (void)c; return NULL; }
Attachment *effect_attach(void *h, Actor *a, s16 t) { (void)h, (void)a, (void)t; return NULL; }

static int volley(const char *name, int hit, u32 random, s32 aimed) {
    static Camera camera;
    u32 changed;

    memset(movement_obj, 0, sizeof(movement_obj));
    camera.eye.x = 100.0f, camera.eye.y = -2415.0f, camera.eye.z = 1161.0f;
    gCurrentActor = &movement_obj[0];
    gCurrentActor->CameraPtr = &camera;
    gEventParam = 0;
    sHit = hit, sRandom = random, sShot = NULL;
    changed = call_volley();
    if (changed != 0) {
        printf("%s: event_fireVolley did not keep the registers of its caller (mask 0x%x)\n", name, changed);
        return 1;
    }
    if (sShot == NULL || sShot->taskint[0] != aimed) {
        printf("%s: the shot is wrong (aimed %d, not %d)\n", name, sShot ? (int)sShot->taskint[0] : -1, (int)aimed);
        return 1;
    }
    return 0;
}

int main(void) {
    int failed = volley("no hit", 0, 0, 0) + volley("hit, aimed", 1, 0, 1) + volley("hit, not aimed", 1, 200, 0);

    if (failed == 0) printf("fire_volley: ok (%d-bit)\n", (int)sizeof(void *) * 8);
    return failed != 0;
}
