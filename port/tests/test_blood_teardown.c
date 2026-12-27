#include <stdio.h>
#include "conker/blood.h"
#include "conker/effect.h"
#include "conker/particle.h"

static EffectHeader *received;
static unsigned calls;
static unsigned handler;

static void record(EffectHeader *effect, unsigned id) {
    received = effect;
    handler = id;
    calls++;
}

void effect_defaultDestroy(void *obj) { record(obj, 0); }
void effect_destroyLoopSound(EffectHeader *effect) { record(effect, 1); }
void particle_destroyWatcherLink(EffectHeader *effect) { record(effect, 2); }
void effect_destroyWatcherEmitter(EffectHeader *effect) { record(effect, 3); }

void effect_defaultFree(void *obj) { record(obj, 4); }
void effect_freeLoopSound(EffectHeader *effect) { record(effect, 5); }
void particle_freeWatcherLink(EffectHeader *effect) { record(effect, 6); }
void effect_freeWatcherEmitter(EffectHeader *effect) { record(effect, 7); }

static int check(BloodDrip *drip, unsigned wanted) {
    if (received != &drip->header || calls != 1 || handler != wanted) {
        fprintf(stderr, "handler set %u: got object %p handler %u calls %u, expected %p handler %u once\n",
                drip->desc.handlerSet, (void *)received, handler, calls, (void *)&drip->header, wanted);
        return 0;
    }
    return 1;
}

int main(void) {
    static const u8 sets[] = { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 255 };
    BloodDrip drip = { 0 };

    for (unsigned i = 0; i < sizeof(sets); i++) {
        drip.desc.handlerSet = sets[i];
        unsigned slot = sets[i] <= 3 ? sets[i] : 0;

        calls = 0;
        blood_destroyDrip(&drip);
        if (!check(&drip, slot)) {
            return 1;
        }

        calls = 0;
        blood_freeDrip(&drip);
        if (!check(&drip, slot + 4)) {
            return 1;
        }
    }
    return 0;
}
