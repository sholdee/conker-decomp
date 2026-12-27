/*
 * The bloodKind reads of blood.c. gBloodProfiles is declared with 2 entries and read for the kinds
 * 0 to 19. port/include/port/bloodlayout.h and port/src/data/bloodlayout.ld put the next tables after it, as on the N64, but
 * Clang Release folds a read to the two entries' own value, 0. The port edits read through port_gBloodProfileBlock.
 *
 * The test runs the game's blood.c, built with the game's flags and linked with bloodlayout.ld, for every character
 * with a blood profile. It looks at one result of each read:
 * - blood_spawnHitEffects: the decal spray (none for bloodKind 2);
 * - blood_spawnDeathEffects: the splash (none for bloodKind 2);
 * - blood_startBleeding: the strip (none for bloodKind 2);
 * - blood_throwChunks: the kind that the chunk keeps in scale.y, for the mark that it leaves on the ground.
 */
#include <ultra64.h>
#include "structs.h"
#include "conker/blood.h"
#include "conker/particle.h"
#include <stdio.h>
#include <string.h>

static int sSprays, sSplashes, sStrips, sChunks;
static f32 sChunkKind;

void particle_spawnDecalSpray(DecalSpray *config, u8 owner, s32 list) {
    (void)config, (void)owner, (void)list;
    sSprays++;
}

void particle_spawnDebrisBurst(DebrisBurst *config, const s32 *variantIds, const f32 *variantScales, u32 variantCount,
                               f32 radius, u8 arg5, u8 owner, s32 list) {
    (void)config, (void)variantIds, (void)variantScales, (void)variantCount, (void)radius, (void)arg5, (void)owner;
    (void)list;
    sSplashes++;
}

/* The strip of blood_startBleeding. The game's version is in objectlist.c (K&R, so the u8 arguments arrive as ints). */
void *effect_newObject(s32 type, s32 list, s32 size, s32 align, s32 owner, s32 mode) {
    (void)type, (void)list, (void)size, (void)align, (void)owner, (void)mode;
    sStrips++;
    return NULL;
}

void *particle_newModelParticleWithFloor(ParticleSpawn *spawn, s32 maxLights, s32 lightMask, CollisionHit *floor,
                                         s32 extraSize, u8 owner, s32 list) {
    (void)maxLights, (void)lightMask, (void)floor, (void)extraSize, (void)owner, (void)list;
    sChunks++;
    sChunkKind = spawn->scale.y;
    return NULL;
}

int main(void) {
    /* One character for each profile of blood_getProfile, and the profile's bloodKind in the ROM's table */
    static const struct {
        u8 character, kind, bloodKind;
    } cases[] = {
        { MODEL_CONKER, 0, 0 }, { MODEL_WEASEL_PATTERNED_SHIRT, 1, 0 }, { MODEL_TEDIZ, 2, 1 },
        { MODEL_SHC_SOLDIER, 3, 0 }, { MODEL_UGA_BUGA_RED_TUNIC, 4, 0 }, { MODEL_VILLAGER_BROWN_HAT, 5, 0 },
        { MODEL_VILLAGER_STRIPED_BONNET, 6, 0 }, { MODEL_CONKER_MATRIX_OUTFIT, 7, 0 },
        { MODEL_ZOMBIE_PURPLE_DRESS, 8, 0 }, { MODEL_ZOMBIE_DARK_SUIT, 9, 0 }, { MODEL_ROBO_SPIDER, 10, 1 },
        { MODEL_TNT_IMP, 11, 0 }, { MODEL_WEASEL_BLACK_HELMET_AND_UNIFORM, 12, 0 }, { MODEL_ROCKMAN, 13, 0 },
        { MODEL_SHC_SERGEANT, 14, 0 }, { MODEL_TEDIZ_BROAD_SHOULDERED_VARIANT, 15, 1 },
        { MODEL_GREGG_THE_GRIM_REAPER_WITHOUT_ROBE, 16, 2 }, { MODEL_GREGG_THE_GRIM_REAPER_HOODED, 17, 2 },
        { MODEL_RAPTOR_EGG, 18, 1 }, { MODEL_CONKER_BAT, 19, 0 },
    };
    static Actor actor;
    static MtxF bones[32];
    static CollisionHit hit;
    static Vec3f position;
    unsigned i;
    int failed = 0;

    actor.ob_matrix_ptr = bones;
    actor.scale_xz = actor.scale_y = 1.0f;
    for (i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        int bleeds = cases[i].bloodKind != 2;

        actor.character_type = cases[i].character;
        if (blood_getProfile(&actor) != cases[i].kind) {
            fprintf(stderr, "test_blood_kind: character 0x%X has profile %d, not %d\n", cases[i].character,
                    (int)blood_getProfile(&actor), cases[i].kind);
            return 1;
        }
        sSprays = sSplashes = sStrips = sChunks = 0;
        blood_spawnHitEffects(&actor, 1, 0, 0, 0, 0, 0xFF, 1);
        if (sSprays != bleeds) {
            fprintf(stderr, "test_blood_kind: hit effects, profile %d: %d decal sprays, not %d\n", cases[i].kind, sSprays, bleeds);
            failed = 1;
        }
        sSplashes = 0;
        blood_spawnDeathEffects(&actor, 0xFF, 1);
        if (sSplashes != bleeds) {
            fprintf(stderr, "test_blood_kind: death effects, profile %d: %d splashes, not %d\n", cases[i].kind, sSplashes, bleeds);
            failed = 1;
        }
        sStrips = 0;
        blood_startBleeding(&actor, cases[i].kind, 1);
        if (sStrips != bleeds) {
            fprintf(stderr, "test_blood_kind: bleeding, profile %d: %d strips, not %d\n", cases[i].kind, sStrips, bleeds);
            failed = 1;
        }
        blood_throwChunks(&actor, &position, cases[i].kind, &hit, 0xFF, 1);
        if (sChunks != 1 || sChunkKind != cases[i].bloodKind) {
            fprintf(stderr, "test_blood_kind: chunk, profile %d: %d chunks of kind %g, not 1 of kind %d\n", cases[i].kind,
                    sChunks, sChunkKind, cases[i].bloodKind);
            failed = 1;
        }
    }
    if (!failed) {
        puts("test_blood_kind: the hit, death, bleeding and chunk effects follow the bloodKind of all 20 profiles");
    }
    return failed;
}
