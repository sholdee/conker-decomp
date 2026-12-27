/* effect_updateSwingObject reaches a WorldObject through a view with the 32-bit offsets of u, spinY and touch. At 64 bits
   the pointers of WorldObject move spinY and touch, so the old view writes the speed and the target speed over
   other fields, such as object_status, attach and the shadow fields. The 32-bit builds pass either way. */
#include <stdio.h>
#include <string.h>
#include "conker/effect.h"
#include "conker/game.h"
#include "structs.h"

s32 gFrameTicks = 2;

static int check(const char *step, const WorldObject *got, const WorldObject *wanted) {
    if (memcmp(got, wanted, sizeof(*got)) == 0) {
        return 0;
    }
    fprintf(stderr, "%s: u %g spinY %g target %g (expected %g %g %g), shadow %d size %d, attach %d, status 0x%02X (expected %d %d %d 0x%02X)\n",
            step, (double)got->u, (double)got->spinY, (double)got->touch.f.a, (double)wanted->u, (double)wanted->spinY,
            (double)wanted->touch.f.a, got->hasShadow, got->shadowSize, got->attach, got->object_status, wanted->hasShadow,
            wanted->shadowSize, wanted->attach, wanted->object_status);
    return 1;
}

int main(void) {
    WorldObject object, wanted;
    int failed = 0;

    memset(&object, 0, sizeof(object));
    object.u = 5.0f;
    object.hasShadow = 1;
    object.shadowSize = 10;
    object.attach = 3;
    object.object_status = 2;
    memcpy(&wanted, &object, sizeof(wanted));

    /* Below 11 the target speed becomes 0.55, and the speed takes one step of 0.05. */
    effect_updateSwingObject((SwingObject *)&object);
    wanted.touch.f.a = 0.55f;
    wanted.spinY = 0.05f;
    failed |= check("at the low end", &object, &wanted);

    /* Between the ends the object turns by spinY * gFrameTicks and the speed goes on to the target. */
    memcpy(&object, &wanted, sizeof(object));
    object.u = wanted.u = 30.0f;
    object.spinY = wanted.spinY = 0.5f;
    effect_updateSwingObject((SwingObject *)&object);
    wanted.u = 31.0f;
    wanted.spinY = 0.55f;
    failed |= check("between the ends", &object, &wanted);
    return failed;
}
