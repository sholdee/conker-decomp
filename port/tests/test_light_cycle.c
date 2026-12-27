/*
 * The light cycle copy. light_createCycle builds a 0x2C-byte LightCycle on the stack and copies
 * 0x30 bytes of it into the effect. On the N64 the 4 bytes past cycle are the first 4 bytes of header (flags,
 * update, lifetime), which land in objectCycle.pad2C; no code reads them. The port edit copies cycle and then
 * those 4 bytes of header by name.
 *
 * The test runs the game's light.c, built with the game's flags (and the address sanitizer in Debug), with the
 * arguments of light_cbObjectCycle (levellights.c). The effect is a heap block of exactly the size that
 * light_createEffect asks for, filled with a pattern. pad2C must hold the header's bytes, the cycle its callback
 * bytes, and objectId (the caller's byte) the pattern. Before the edit the 32-bit Debug build stops in the copy (the
 * 64-bit Debug build has no address sanitizer).
 */
#include <ultra64.h>
#include "structs.h"
#include "conker/light.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void *sObject;
static s32 sSize;

/* Allocates the effect; the game's version is in objectlist.c (K&R, so the u8 arguments arrive as ints). */
void *effect_newObject(s32 type, s32 list, s32 size, s32 align, s32 owner, s32 mode) {
    (void)type, (void)list, (void)align, (void)owner, (void)mode;
    sSize = size;
    sObject = malloc(size);
    if (sObject != NULL) {
        memset(sObject, 0xA5, size);
    }
    return sObject;
}

int main(void) {
    LightEffect *effect;
    LightEffectHeader header;
    LightCycle *cycle;

    memset(&header, 0, sizeof(header));
    header.flags = 2;
    header.update = 12;
    header.lifetime = 300;
    header.lightType = 23;
    effect = light_createCycle(NULL, 1, 23, 2, 300, 12, -1, 0, -1, 1, 1, 255, 1);
    if (effect == NULL || (void *)effect != sObject) {
        fprintf(stderr, "test_light_cycle: no effect\n");
        return 1;
    }
    cycle = &effect->data.cycle;
    if (effect->flags != 2 || effect->update != 12 || effect->lifetime != 300 || effect->lightType != 23 ||
        cycle->high != 50.0f || cycle->onLow != -1 || cycle->onRise != 0 || cycle->onHigh != -1 ||
        cycle->onFall != 1) {
        fprintf(stderr, "test_light_cycle: the effect's header or cycle is not the routine's\n");
        return 1;
    }
    if (memcmp(effect->data.objectCycle.pad2C, &header, sizeof(effect->data.objectCycle.pad2C)) != 0) {
        fprintf(stderr, "test_light_cycle: pad2C is %02X %02X %02X %02X, not the first 4 bytes of header\n",
                effect->data.objectCycle.pad2C[0], effect->data.objectCycle.pad2C[1],
                effect->data.objectCycle.pad2C[2], effect->data.objectCycle.pad2C[3]);
        return 1;
    }
    if (effect->data.objectCycle.objectId != 0xA5) {
        fprintf(stderr, "test_light_cycle: the copy wrote objectId\n");
        return 1;
    }
    free(sObject);
    printf("test_light_cycle: cycle and the 4 header bytes in pad2C, objectId untouched (effect of %d bytes)\n", (int)sSize);
    return 0;
}
