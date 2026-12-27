/*
 * The bone-beam handler and the muzzle flash. weapon_spawnMuzzleFlashes makes type 5 particles
 * with flag 0x400000, so their events go to effect_boneBeamMessage, but a flash is a DefParticleHead only: its object
 * ends where BoneBeamParticle.beam starts. On the N64 the handler reads heap header bytes there (a heap link as the
 * target, 0x80 as the id). The port edit gives a flash those values without a read past the object.
 *
 * The test runs the game's bonebeamparticle.c, built with the game's flags (and the address sanitizer in Debug). A
 * flash is a heap block of exactly sizeof(DefParticleHead), so a read of beam stops the Debug build. The handler must
 * pass a target that equals no actor and the id 0x80, outside the flash, and a real bone beam its own beam fields.
 */
#include <ultra64.h>
#include "structs.h"
#include "effects.h"
#include "conker/effect.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int sCalls;
static Actor **sOwner;
static u8 *sOwnerId;
static Actor *sOwnerValue;
static u8 sOwnerIdValue;
static void *sObj;

/* Records the arguments; the game's version is in objectlist.c. */
void effect_handleOwnerActorEvent(s32 event, u8 eventType, Actor **owner, u8 *ownerId, void *obj) {
    (void)event, (void)eventType;
    sCalls++;
    sOwner = owner;
    sOwnerId = ownerId;
    sOwnerValue = *owner;
    sOwnerIdValue = *ownerId;
    sObj = obj;
}

static int inside(const void *p, const void *block, size_t size) {
    return (const u8 *)p >= (const u8 *)block && (const u8 *)p < (const u8 *)block + size;
}

int main(void) {
    ActorRef event;
    DefParticleHead *flash = calloc(1, sizeof(DefParticleHead));
    u8 *beam;
    size_t beamSize = 0x200;

    if (flash == NULL) {
        return 1;
    }
    memset(&event, 0, sizeof(event));
    event.uniqueId = 0x80;
    flash->updateFn1 = 0;
    effect_boneBeamMessage((BoneBeamParticle *)flash, (s32)(size_t)&event, MSG_00);
    if (sCalls != 1 || sObj != flash || sOwnerValue != NULL || sOwnerIdValue != 0x80 ||
        inside(sOwner, flash, sizeof(DefParticleHead) + 0x40) || inside(sOwnerId, flash, sizeof(DefParticleHead) + 0x40)) {
        fprintf(stderr, "test_bonebeam_flash: flash: calls %d, target %p, id 0x%02X: not the N64's values\n", sCalls,
                (void *)sOwnerValue, (unsigned)sOwnerIdValue);
        return 1;
    }
    free(flash);

    /* A real bone beam (update 0x29) keeps its own target and id, right after the head. */
    beam = calloc(1, beamSize);
    if (beam == NULL) {
        return 1;
    }
    ((DefParticleHead *)beam)->updateFn1 = 0x29;
    sCalls = 0;
    effect_boneBeamMessage((BoneBeamParticle *)beam, (s32)(size_t)&event, MSG_00);
    if (sCalls != 1 || sObj != beam || (u8 *)sOwner != beam + sizeof(DefParticleHead) ||
        (u8 *)sOwnerId != beam + sizeof(DefParticleHead) + sizeof(Actor *)) {
        fprintf(stderr, "test_bonebeam_flash: bone beam: the handler did not pass its beam fields\n");
        return 1;
    }
    free(beam);
    printf("test_bonebeam_flash: a flash gets target NULL and id 0x80, a bone beam its own fields\n");
    return 0;
}
