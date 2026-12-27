/* anim_isIdleWatched walks the lists of SwarmActors (types 0x15 to 0x17) through a view with next, x, y and z. With the
   32-bit offsets, the view takes the middle of other fields for the next pointer and the position at 64 bits. The
   32-bit builds pass either way. */
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include "conker/actor.h"
#include "conker/aim.h"
#include "conker/anim.h"
#include "conker/effect.h"
#include "conker/swarm.h"
#include "conker/zone.h"

Actor movement_obj[26];
EffectHeader *gObjectLists[2][OBJ_TYPE_COUNT];
static TriggerZone zone;
static f32 seen[3];
static unsigned aims;

TriggerZone *zone_findAt(s32 type, s32 subtype, s32 x, s32 y, s32 z) {
    (void)type, (void)subtype, (void)x, (void)y, (void)z;
    return &zone;
}
s32 aim_isPointInCone(s32 objIndex, s32 refBone, s32 bone, f32 x, f32 y, f32 z, f32 *out, f32 range, s32 noCheck, s32 last) {
    (void)objIndex, (void)refBone, (void)bone, (void)out, (void)range, (void)noCheck, (void)last;
    aims++;
    seen[0] = x, seen[1] = y, seen[2] = z;
    return 1;
}

static void onFault(int sig) {
    static const char text[] = "anim_isIdleWatched faulted on the list of swarm actors\n";
    ssize_t written = write(2, text, sizeof(text) - 1);

    (void)sig;
    (void)written;
    _exit(1);
}

int main(void) {
    static SwarmActor far, near;
    int failed = 0;
    s32 result;

    signal(SIGSEGV, onFault);
    signal(SIGBUS, onFault);
    memset(movement_obj, 0, sizeof(movement_obj));
    far.x = 5000.0f, far.y = 1.0f, far.z = 2.0f;
    near.x = 30.0f, near.y = 40.0f, near.z = 50.0f;

    /* The second actor of the second type is the only one near enough. */
    far.header.next = &near.header;
    gObjectLists[0][OBJ_TYPE_16] = &far.header;
    result = anim_isIdleWatched(&movement_obj[0]);
    if (result != 1 || aims != 1 || seen[0] != 30.0f || seen[1] != 40.0f || seen[2] != 50.0f) {
        fprintf(stderr, "near actor: result %d, %u aim checks at %g %g %g, expected 1 and one check at 30 40 50\n", result,
                aims, (double)seen[0], (double)seen[1], (double)seen[2]);
        failed = 1;
    }

    far.header.next = NULL;
    aims = 0;
    result = anim_isIdleWatched(&movement_obj[0]);
    if (result != 0 || aims != 0) {
        fprintf(stderr, "far actor only: result %d with %u aim checks, expected 0 and none\n", result, aims);
        failed = 1;
    }
    return failed;
}
