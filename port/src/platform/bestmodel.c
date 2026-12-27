/*
 * The option "best model": Conker keeps the most detailed of his five models at
 * every distance, in single player only. The one caller is actor_selectLod (conker/src/game/Actor/ObjectUpdate), with
 * the level that the game itself chose.
 *
 * The five levels are not equal in two things that the game reads during play. The port gives model 0 in memory those of
 * the game's own level:
 * - Five values of the definition: the aim point (four values) and the distance at which Conker outside the view still
 *   counts as in view.
 * - The table of resting bones. Drops of water, for example, fall from the bones, so other bones give other random
 *   numbers. Level 4 keeps the bones of level 0: its hands are much farther out, which would show.
 * Both come from the player's ROM, read once and only with the option on, into buffers outside the game's heap.
 *
 * All Conker actors share the definition and the bones, so only the player's Conker writes them. After model 0 was loaded
 * again it has the values of level 0, and the next call writes it. actor_selectLod does not get here while the game forces
 * a model (forced_lod, the suits). So if the camera was far when a suit went on, Conker has the far values and bones for
 * one frame after it comes off, or for as long as the game forces model 0 itself.
 *
 * The model is still game state (Actor.current_lod, character_type), and other things read it, so a recording made with
 * the option does not replay without it. The movie formats do not carry the option yet. The launcher therefore gives
 * the game --best-model only in play without a recording, and never in a replay or a recovery.
 */
#include <ultra64.h>
#include "bestmodel.h"
#include "structs.h"
#include "conker/collision.h"
#include "conker/model.h"
#include "port/convert.h"
#include "port/host.h"

#include <math.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    s16 aimHeight;
    u8 aimBone;
    s8 aimReach;
    u8 aimHalfWidth;
    u16 cullDistance;
} LevelValues;

typedef struct {
    u8 link[4]; /* parent, slot, channel, flags: equal in all levels */
    f32 offset[3];
} Bone;

enum { LEVELS = 5, BONE_LEVELS = 4, MAX_BONES = 64 };
static LevelValues levelValues[LEVELS];
static Bone levelBones[BONE_LEVELS][MAX_BONES];
static int haveValues;
static unsigned boneCount; /* 0: not usable */

static int on;

void port_bestModelStart(void) {
    on = 1;
    port_log("best model: on. Conker keeps the most detailed model in single player");
}

static unsigned be32(const unsigned char *p) {
    return (unsigned)p[0] << 24 | (unsigned)p[1] << 16 | (unsigned)p[2] << 8 | p[3];
}

/* A section of an unpacked file: the file starts with a table of (offset, size) pairs. NULL if it is not inside. */
static const unsigned char *section(const unsigned char *file, unsigned size, unsigned index, unsigned *bytes) {
    unsigned start;

    if (file == NULL || size < (index + 1) * 8) {
        return NULL;
    }
    start = be32(file + index * 8);
    *bytes = be32(file + index * 8 + 4) & 0x0FFFFFFFu;
    return start <= size && *bytes <= size - start ? file + start : NULL;
}

/* The five values of a model definition in the ROM (bank 17, section 0: a ModelDef). Returns 0 if there is none. */
static int readValues(unsigned model, LevelValues *v) {
    unsigned size, bytes, off = port_romFile(17, model, &size);
    unsigned char *file = port_romUnpack(off, &size);
    const unsigned char *def = section(file, size, 0, &bytes);
    int good = def != NULL && bytes >= sizeof(ModelDef);

    if (good) {
        const unsigned char *height = def + offsetof(ModelDef, aimHeight), *cull = def + offsetof(ModelDef, cullDistance);

        v->aimHeight = (s16)(height[0] << 8 | height[1]);
        v->aimBone = def[offsetof(ModelDef, aimBone)];
        v->aimReach = (s8)def[offsetof(ModelDef, aimReach)];
        v->aimHalfWidth = def[offsetof(ModelDef, aimHalfWidth)];
        v->cullDistance = (u16)(cull[0] << 8 | cull[1]);
    }
    free(file);
    return good;
}

/* The resting bones of a model file in the ROM (bank 1, section 2; docs/formats/models.md). Returns their number, or 0. */
static unsigned readBones(unsigned model, Bone *bones) {
    unsigned size, bytes, count = 0, i, k, off = port_romFile(1, model, &size);
    unsigned char *file = port_romUnpack(off, &size);
    const unsigned char *from = section(file, size, 2, &bytes);

    if (from != NULL && bytes % sizeof(Bone) == 0 && bytes <= MAX_BONES * sizeof(Bone)) {
        count = bytes / sizeof(Bone);
    }
    for (i = 0; i < count; i++, from += sizeof(Bone)) {
        memcpy(bones[i].link, from, 4);
        for (k = 0; k < 3; k++) {
            unsigned word = be32(from + 4 + k * 4);
            memcpy(&bones[i].offset[k], &word, 4);
        }
    }
    free(file);
    return count;
}

/* Reads the ROM once. The bones are usable if all levels have the same bones, less than 1 unit apart. */
static void readLevels(void) {
    unsigned level, i, k, count = readBones(MODEL_CONKER, levelBones[0]);
    int good = count != 0;

    for (level = 1; good && level < BONE_LEVELS; level++) {
        good = readBones(MODEL_CONKER + level, levelBones[level]) == count;
        for (i = 0; good && i < count; i++) {
            good = memcmp(levelBones[level][i].link, levelBones[0][i].link, 4) == 0;
            for (k = 0; good && k < 3; k++) {
                good = fabsf(levelBones[level][i].offset[k] - levelBones[0][i].offset[k]) < 1.0f; /* also false for NaN */
            }
        }
    }
    boneCount = good ? count : 0;
    haveValues = 1;
    for (level = 0; haveValues && level < LEVELS; level++) {
        haveValues = readValues(MODEL_CONKER + level, &levelValues[level]);
    }
    if (!good || !haveValues) {
        port_log("best model: the ROM does not have the expected %s. Conker keeps those of the best model",
                 !good ? "resting bones" : "model definitions");
    }
}

static int holds(const ModelDef *def, const LevelValues *v) {
    return def->aimHeight == v->aimHeight && def->aimBone == v->aimBone && def->aimReach == v->aimReach &&
           def->aimHalfWidth == v->aimHalfWidth && def->cullDistance == v->cullDistance;
}

/* Model 0 in memory has the values or the bones of no level (a changed game): it stays as it is. */
static void unknown(const char *what) {
    static int said;

    if (!said) {
        said = 1;
        port_log("best model: Conker's %s in memory are not those of the ROM. They do not change", what);
    }
}

static void setValues(s32 lod) {
    ModelDef *def = gModelDefs[MODEL_CONKER];
    const LevelValues *v = &levelValues[lod];
    int level;

    if (!haveValues || def == NULL) {
        return;
    }
    for (level = 0; level < LEVELS && !holds(def, &levelValues[level]); level++) {
    }
    if (level == LEVELS) {
        unknown("aim values");
        return;
    }
    def->aimHeight = v->aimHeight;
    def->aimBone = v->aimBone;
    def->aimReach = v->aimReach;
    def->aimHalfWidth = v->aimHalfWidth;
    def->cullDistance = v->cullDistance;
}

static void setBones(s32 lod) {
    void *bones = gModelBones[MODEL_CONKER];
    size_t bytes = boneCount * sizeof(Bone);
    int level;

    if (boneCount == 0 || gModelData[MODEL_CONKER] == NULL || bones == NULL) {
        return;
    }
    for (level = 0; level < BONE_LEVELS; level++) {
        if (gModelBoneCounts[MODEL_CONKER] == boneCount && memcmp(bones, levelBones[level], bytes) == 0) {
            memcpy(bones, levelBones[lod < BONE_LEVELS ? lod : 0], bytes);
            return;
        }
    }
    unknown("resting bones");
}

s32 port_bestModel(Actor *actor, s32 lod) {
    static int read;

    if (!on) {
        return lod;
    }
    if (actor->playernumber != 0xFF && lod >= 0 && lod < LEVELS) {
        if (!read) {
            read = 1;
            readLevels();
        }
        setValues(lod);
        setBones(lod);
    }
    return 0;
}
