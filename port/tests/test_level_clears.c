/* The two level-load clears of pointer arrays: swarm_resetModelSlots and effect_clearHomingEffects. A level load first
   frees every level heap block, then clears the two arrays, and the first frame runs swarm_updateModelSlots. Each slot
   is -2 (unused) after the reset, so the update frees every slot that still has a resource. With the 32-bit sizes as
   literals, the clears stop in the middle of the arrays at 64 bits. The update then frees blocks of the old level a
   second time. The 32-bit builds pass either way. */
#include <stdio.h>
#include <string.h>
#include "conker/effect.h"
#include "conker/swarm.h"

#define SLOTS 11
#define HANDLES 8

/* Statics: the test program is linked without PIE (port/CMakeLists.txt), so each address fits in an s32. */
static u8 models[SLOTS][16];
static s16 textures[SLOTS][2];
static u8 effects[HANDLES][16];
static unsigned freed, released;
HomingEffect *gHomingEffects[HANDLES];
s32 gFrameTicks = 2;

void bzero(void *data, int size) { memset(data, 0, (size_t)size); }
void texture_releaseList(s16 *list) {
    (void)list;
    released++;
}
void heap_free(void *block) {
    (void)block;
    freed++;
}
void effect_swingVertices(f32 *angle, Vtx *verts, f32 radius, f32 *velocity, f32 maxAngle, f32 minAngle,
                          const u8 *vtxIndices, u8 count) {
    (void)angle, (void)verts, (void)radius, (void)velocity, (void)maxAngle, (void)minAngle, (void)vtxIndices, (void)count;
}
void swarm_flapWings(u8 index) { (void)index; }
void swarm_bobWaveVertices(u8 slot) { (void)slot; }

static void fillSlots(void) {
    for (s32 i = 0; i < SLOTS; i++) {
        gEffectModelSlots[i].resource = models[i];
        gEffectModelSlots[i].unk4 = (Vtx *)models[i];
        gEffectModelSlots[i].unk8 = (Vtx *)models[i];
        gEffectModelSlots[i].displayList = (Gfx *)models[i];
        gEffectModelSlots[i].usedTextures = textures[i];
        gEffectModelSecondDls[i] = (Gfx *)models[i];
        gEffectModelSlotStates[i] = 1;
    }
}

static unsigned staleBytes(const void *data, size_t size) {
    const u8 *bytes = data;
    unsigned count = 0;

    for (size_t i = 0; i < size; i++) {
        count += bytes[i] != 0;
    }
    return count;
}

int main(void) {
    int failed = 0;
    unsigned stale;

    /* The frees are possible: an unused slot that has a resource is freed by one update. */
    fillSlots();
    memset(gEffectModelSlotStates, -2, sizeof(gEffectModelSlotStates));
    swarm_updateModelSlots();
    if (freed != SLOTS || released != SLOTS) {
        fprintf(stderr, "live slots: %u models and %u texture lists freed, expected %d of each\n", freed, released, SLOTS);
        failed = 1;
    }

    /* The level load: the old level's blocks are already free, so nothing may free them again. */
    fillSlots();
    freed = released = 0;
    swarm_resetModelSlots();
    stale = staleBytes(gEffectModelSlots, sizeof(gEffectModelSlots));
    if (stale != 0) {
        fprintf(stderr, "swarm_resetModelSlots: %u bytes of old pointers are left in the model slots\n", stale);
        failed = 1;
    }
    swarm_updateModelSlots();
    if (freed != 0 || released != 0) {
        fprintf(stderr, "first update of the new level: %u models and %u texture lists of the old level freed again\n",
                freed, released);
        failed = 1;
    }

    for (s32 i = 0; i < HANDLES; i++) {
        gHomingEffects[i] = (HomingEffect *)effects[i];
    }
    effect_clearHomingEffects();
    for (s32 i = 0; i < HANDLES; i++) {
        if (gHomingEffects[i] != NULL) {
            fprintf(stderr, "effect_clearHomingEffects: handle %d keeps its old effect\n", i + 1);
            failed = 1;
        }
    }
    return failed;
}
