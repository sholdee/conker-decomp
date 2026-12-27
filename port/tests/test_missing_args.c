/*
 * Calls that pass fewer arguments than the callee reads. On the N64 the missing argument keeps
 * the caller's value in its register, and a probe of the reference confirmed that value at every call. The port
 * edits pass it explicitly.
 *
 * On the host a missing argument is whatever word the stack holds, often a register that the caller of the game
 * function saved. So the test calls each game function from assembly that first loads a decoy into every
 * callee-saved register, after it filled the stack below with the decoy. Without the edits the handlers get the decoy,
 * a zeroed object, and the result is wrong. The test runs the game's motiontrail.c, light.c and zonespawn.c, built with
 * the game's flags. It defines the callees that the cases reach (tests/missing_args_stubs.c has the others).
 */
#include <ultra64.h>
#include "structs.h"
#include "effects.h"
#include "conker/level.h"
#include "conker/light.h"
#include "conker/trail.h"
#include <stdint.h>
#include <stdio.h>
#include <string.h>

/* The decoy: zeroed, with its user data pointing at zeroed parameters. Its low address byte is 0x10, which is no
 * event id that a handler acts on. */
static union {
    u8 bytes[0x400];
    MotionTrail trail;
} sDecoy __attribute__((aligned(256)));
static TrailParams sDecoyParams;

/* cdecl call of fn(a0, a1, a2) with the decoy in ebx, esi, edi and ebp; returns eax. */
static uint32_t call_decoyed(uint32_t fn, uint32_t a0, uint32_t a1, uint32_t a2, uint32_t decoy) {
    uint32_t block[5];
    uintptr_t reg = (uintptr_t)block;

    block[0] = fn;
    block[1] = a0;
    block[2] = a1;
    block[3] = a2;
    block[4] = decoy;
    __asm__ volatile("push %%ebp\n\t"
                     "push %%ebx\n\t"
                     "push %%esi\n\t"
                     "push %%edi\n\t"
                     "mov %%esp, %%edx\n\t"
                     "and $-16, %%esp\n\t"
                     "push %%edx\n\t"
                     "push 12(%%eax)\n\t"
                     "push 8(%%eax)\n\t"
                     "push 4(%%eax)\n\t"
                     "mov 16(%%eax), %%ebx\n\t"
                     "mov %%ebx, %%esi\n\t"
                     "mov %%ebx, %%edi\n\t"
                     "mov %%ebx, %%ebp\n\t"
                     "call *(%%eax)\n\t"
                     "add $12, %%esp\n\t"
                     "pop %%esp\n\t"
                     "pop %%edi\n\t"
                     "pop %%esi\n\t"
                     "pop %%ebx\n\t"
                     "pop %%ebp"
                     : "+a"(reg)
                     :
                     : "ecx", "edx", "memory", "cc");
    return (uint32_t)reg;
}

/* Fills the stack below the caller with the decoy, then calls fn. */
__attribute__((noinline)) static void fill_stack(uint32_t decoy) {
    volatile uint32_t words[0x800];
    size_t i;

    for (i = 0; i < sizeof(words) / sizeof(words[0]); i++) {
        words[i] = decoy;
    }
}

__attribute__((noinline)) static uint32_t call(uint32_t fn, uint32_t a0, uint32_t a1, uint32_t a2) {
    uint32_t decoy = (uint32_t)(uintptr_t)&sDecoy.bytes[0x10];

    memset(&sDecoy, 0, sizeof(sDecoy));
    memset(&sDecoyParams, 0, sizeof(sDecoyParams));
    ((MotionTrail *)(uintptr_t)decoy)->head.userData = &sDecoyParams;
    fill_stack(decoy);
    return call_decoyed(fn, a0, a1, a2, decoy);
}

/* motiontrail.c:92 and :97. State 4 (trail_dropNewestPoint) drops the newest of 5 points; update 6 (trail_fadeIn) sets
 * the alpha from the life. */
static int check_trail(void) {
    static MotionTrailPoint points[8];
    static MotionTrail trail;
    static TrailParams params;
    uint32_t alive;

    memset(&trail, 0, sizeof(trail));
    memset(&params, 0, sizeof(params));
    trail.head.userData = &params;
    trail.head.items = points;
    trail.head.count = 5;
    trail.head.start = 0;
    trail.head.end = 5;
    trail.head.tmpl.itemCount = 8;
    trail.head.tmpl.life = 10;
    params.state = 4;
    params.updateFn = 6;
    alive = call((uint32_t)(uintptr_t)trail_updateMotionTrail, (uint32_t)(uintptr_t)&trail, 0, 0);
    if ((s8)alive != 1 || trail.head.count != 4 || trail.head.end != 4 || params.motion.alpha != 80) {
        fprintf(stderr, "test_missing_args: trail: alive %d, count %d, end %d, alpha %d\n", (s8)alive,
                trail.head.count, trail.head.end, params.motion.alpha);
        return 0;
    }
    return 1;
}

static void *volatile sDestroyed; /* written behind the assembly call */

void effect_destroyObject(void *obj) {
    sDestroyed = obj;
}

/* light.c:204. Event 0 for a light of type 16 goes to light_handleAttachEvent, which removes the effect when the event
 * names its actor. */
static int check_light_event(void) {
    static LightEffect effect;
    static PointLight light;
    static Actor actor;
    static ActorEvent event;

    memset(&effect, 0, sizeof(effect));
    memset(&event, 0, sizeof(event));
    effect.lightType = 16;
    effect.light = &light;
    effect.data.attach.actor = &actor;
    effect.data.attach.eventHandler = 0;
    event.actor = &actor;
    sDestroyed = NULL;
    call((uint32_t)(uintptr_t)light_handleEffectEvent, (uint32_t)(uintptr_t)&effect, (uint32_t)(uintptr_t)&event, MSG_00);
    if (sDestroyed != &effect) {
        fprintf(stderr, "test_missing_args: light.c:204: the attach handler did not get the event\n");
        return 0;
    }
    return 1;
}

/* light.c:1614. Event 0x40 for a beam light with event handler 1 goes to light_handleBeamToggleEvent, which turns on
 * casting from the bone. */
static int check_beam_event(void) {
    static LightEffect effect;
    static ActorEvent event;

    memset(&effect, 0, sizeof(effect));
    effect.data.beam.eventHandler = 1;
    call((uint32_t)(uintptr_t)light_handleBeamEvent, (uint32_t)(uintptr_t)&effect, (uint32_t)(uintptr_t)&event, MSG_40);
    if (effect.data.beam.flags != 1) {
        fprintf(stderr, "test_missing_args: light.c:1614: the beam toggle handler did not get the event id\n");
        return 0;
    }
    return 1;
}

/* The callees of level_addDustRegionZone. The game defines them in ambientzone.c, which the test does not build. */
RegionNode *gDustRegions;
f32 gDustRegionsArea;
static TriggerZone *volatile sRegionZone; /* written behind the assembly call */
static RegionNode sRegionNode;

RegionNode *light_newRegionNode(TriggerZone *region) {
    sRegionZone = region;
    sRegionNode.region = region;
    sRegionNode.area = 2.0f;
    sRegionNode.next = NULL;
    return &sRegionNode;
}

void light_pushRegionNode(RegionNode **list, RegionNode *node) {
    node->next = *list;
    *list = node;
}

/* zonespawn.c:915. level_spawnNeutralZone calls level_addDustRegionZone with the zone, and level_addDustRegionZone
 * passes it on to light_newRegionNode. */
static int check_dust_region(void) {
    static TriggerZone zone;

    memset(&zone, 0, sizeof(zone));
    gDustRegions = NULL;
    gDustRegionsArea = 1.0f;
    sRegionZone = NULL;
    call((uint32_t)(uintptr_t)level_addDustRegionZone, (uint32_t)(uintptr_t)&zone, 0, 0);
    if (sRegionZone != &zone || gDustRegions != &sRegionNode || gDustRegionsArea != 3.0f) {
        fprintf(stderr, "test_missing_args: zonespawn.c:915: light_newRegionNode got %p, not the zone %p\n",
                (void *)sRegionZone, (void *)&zone);
        return 0;
    }
    return 1;
}

int main(void) {
    if (!check_trail() || !check_light_event() || !check_beam_event() || !check_dust_region()) {
        return 1;
    }
    puts("test_missing_args: the trail handlers got the trail, the light event handlers the message and the event, "
         "light_newRegionNode the zone");
    return 0;
}
