/*
 * The option "best model" in actor_selectLod, with the port's own bestmodel.c. The test runs the
 * game's objectupdate.c, built with the game's flags, as test_platform_tri.c does.
 *
 * off: each distance gives the game's own level, and the definition of level 0 does not change.
 * on:  Conker stays at level 0 in single player. The definition of level 0 holds the aim point and the cull rule of the
 *      game's own level: the near values at level 0 and in a cutscene, the far values from level 1 on, also after the
 *      definition was loaded again. Multiplayer, the suits (forced_lod), other characters and a definition with other
 *      values stay as they are, and a Conker that is not the player's does not write the definition.
 * Both come from the ROM, and model 0 also gets the resting bones of the game's own level, at levels 1 to 3 only. The ROM
 * here is invented, with its values and bones. With the option off, nothing reads it. A ROM or a memory with other data
 * changes nothing and gives one log line.
 */
#include <ultra64.h>
#include "structs.h"
#include "conker/actor.h"
#include "conker/camera.h"
#include "conker/collision.h"
#include "conker/cutscene.h"
#include "conker/model.h"
#include "port/convert.h"
#include "port/host.h"
#include "../src/platform/bestmodel.h"
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

Actor movement_obj[26];
static Camera cameras[4];
Camera *camera_global_Cameras = cameras;
ModelDef *gModelDefs[187];
u8 *gModelData[187];
void *gModelBones[187];
u16 gModelBoneCounts[187];
s32 gIsMultiplayer;
u8 gCutsceneStates[2];
static int optionOn, failed;
static ModelDef definition;
static u8 ids[5] = { 0, 1, 2, 3, 4 };

static int logs, boneReads, valueReads;
void port_log(const char *format, ...) {
    (void)format;
    logs++;
}

/* The model files of the test ROM: 7 sections, and section 2 holds the bones. Bone 1 of level n is n / 8 longer.
   The definition files: 2 sections, and section 0 holds the definition. */
enum { BONES = 3, MANY = 65, START = 0x40, ROOM = 0x1000 };
typedef struct {
    u8 link[4];
    f32 offset[3];
} Bone;
enum { GOOD, NO_FILE, OTHER_COUNT, OTHER_LINK, TOO_FAR, NOT_A_NUMBER, BONES_OUTSIDE, START_OUTSIDE, TOO_MANY,
       NO_DEFINITION, SHORT_DEFINITION };
static int rom;
static const ModelDef nearDef = { .aimHeight = -300, .aimBone = 2, .aimReach = -5, .aimHalfWidth = 7, .cullDistance = 0x102 };
static const ModelDef farDef = { .aimHeight = 400, .aimBone = 1, .aimReach = 90, .aimHalfWidth = 0, .cullDistance = 3 };

static Bone bone(int level, int i) {
    Bone b = { { (u8)i, (u8)(i + 1), 0, 0 }, { (f32)i, 2.0f, i == 1 ? level / 8.0f : 0.5f } };
    return b;
}
static void put(unsigned char *p, unsigned v) {
    p[0] = v >> 24, p[1] = v >> 16, p[2] = v >> 8, p[3] = v;
}
unsigned port_romFile(unsigned bank, unsigned index, unsigned *size) {
    if ((bank != 1 || index > 3) && (bank != 17 || index > 4)) printf("a read of file %u/%u\n", bank, index), failed = 1;
    if (bank == 1) boneReads++; else valueReads++;
    *size = 0;
    return bank << 8 | index;
}
/* The buffer is always larger than the file and has good data after its end, so only a check can refuse a bad file. */
unsigned char *port_romUnpack(unsigned off, unsigned *size) {
    unsigned char *file = calloc(1, ROOM);
    unsigned level = off & 0xFF, start = START;
    int i, k, bad = level == 2 || rom == TOO_MANY ? rom : GOOD; /* the fault is in the file of level 2 */
    int count = bad == TOO_MANY ? MANY : BONES;
    if (off >> 8 == 17) {
        const ModelDef *def = level == 0 ? &nearDef : &farDef;
        unsigned char *to = file + START;
        if (bad == NO_DEFINITION) {
            free(file);
            return NULL;
        }
        *size = START + sizeof(ModelDef) - (bad == SHORT_DEFINITION);
        put(file, START);
        put(file + 4, *size - START);
        to[offsetof(ModelDef, aimHeight)] = (unsigned)def->aimHeight >> 8;
        to[offsetof(ModelDef, aimHeight) + 1] = def->aimHeight;
        to[offsetof(ModelDef, aimBone)] = def->aimBone;
        to[offsetof(ModelDef, aimReach)] = def->aimReach;
        to[offsetof(ModelDef, aimHalfWidth)] = def->aimHalfWidth;
        to[offsetof(ModelDef, cullDistance)] = def->cullDistance >> 8;
        to[offsetof(ModelDef, cullDistance) + 1] = def->cullDistance;
        return file;
    }
    if (bad == NO_FILE) {
        free(file);
        return NULL;
    }
    *size = START + count * 16 - (bad == BONES_OUTSIDE) * 16;
    if (bad == START_OUTSIDE) start = *size + 16;
    put(file + 16, start);
    put(file + 20, (count - (bad == OTHER_COUNT)) * 16);
    for (i = 0; i < count; i++) {
        Bone b = bone((int)level, i);
        unsigned char *to = file + start + i * 16;
        if (bad == OTHER_LINK) b.link[0]++;
        if (bad == TOO_FAR) b.offset[1] += 1.5f;
        if (bad == NOT_A_NUMBER) b.offset[1] = __builtin_nanf("");
        memcpy(to, b.link, 4);
        for (k = 0; k < 3; k++) {
            unsigned word;
            memcpy(&word, &b.offset[k], 4);
            put(to + 4 + k * 4, word);
        }
    }
    return file;
}
static Bone inMemory[BONES];
/* The level whose bones model 0 has in memory, or -1. */
static int bonesOf(void) {
    int level, i, equal;
    for (level = 0; level < 5; level++) {
        for (i = 0, equal = 1; i < BONES; i++) {
            Bone b = bone(level, i);
            equal &= memcmp(&inMemory[i], &b, sizeof(b)) == 0;
        }
        if (equal) return level;
    }
    return -1;
}
s32 collision_getModelId(Actor *actor) {
    return actor->baseCharacterType;
}
void collision_setObjectModel(s32 index, s32 model, s32 mode) {
    (void)mode;
    movement_obj[index].character_type = model;
}

static void loadBones(int level) {
    int i;
    for (i = 0; i < BONES; i++) inMemory[i] = bone(level, i);
}
static void load(void) { /* as in the file for level 0, and one value that nobody may change */
    definition = nearDef;
    definition.bodyRadius = 77;
}

static int equals(const ModelDef *def) {
    const ModelDef *d = &definition;
    return d->aimHeight == def->aimHeight && d->aimBone == def->aimBone && d->aimReach == def->aimReach &&
           d->aimHalfWidth == def->aimHalfWidth && d->cullDistance == def->cullDistance;
}
static char values(void) {
    return definition.bodyRadius != 77 ? '?' : equals(&nearDef) ? 'n' : equals(&farDef) ? 'f' : '?';
}

static void count(const char *name, int have, int expected) {
    if (have != expected) printf("%s: %d, expected %d\n", name, have, expected), failed = 1;
}

/* One call at a distance. The expected level, definition (n near, f far) and level of the bones. */
static void at(const char *name, f32 distance, int level, char expected, int bones) {
    Actor *actor = &movement_obj[3];
    actor->xpos = distance;
    actor_selectLod(3, 0, 0);
    if (actor->current_lod != level || actor->character_type != actor->modelIds[level] || values() != expected ||
        bonesOf() != bones) {
        printf("%s: level %d, model %d, values %c, bones %d, expected level %d, values %c, bones %d\n", name,
               actor->current_lod, actor->character_type, values(), bonesOf(), level, expected, bones);
        failed = 1;
    }
}

static void reset(void) {
    Actor *actor = &movement_obj[3];
    memset(actor, 0, sizeof(*actor));
    actor->modelIds = ids;
    actor->lodCount = 5;
    actor->speed = 10.0f;
    gCutsceneStates[0] = 0;
    gIsMultiplayer = 0;
    load();
    loadBones(0);
}

int main(int argc, char **argv) {
    optionOn = argc >= 2 && strcmp(argv[1], "on") == 0;
    rom = argc == 3 ? atoi(argv[2]) : GOOD;
    gModelDefs[0] = &definition;
    gModelData[0] = (u8 *)inMemory;
    gModelBones[0] = inMemory;
    gModelBoneCounts[0] = BONES;
    reset();
    if (optionOn) port_bestModelStart(); /* as --best-model of the RT64 play program (play_graphics.c) */
    if (!optionOn) {
        at("off near", 100, 0, 'n', 0);
        at("off 600", 600, 1, 'n', 0);
        at("off 1000", 1000, 2, 'n', 0);
        at("off 1700", 1700, 3, 'n', 0);
        at("off 2500", 2500, 4, 'n', 0);
        count("off, files read", boneReads + valueReads, 0);
        count("off, log lines", logs, 0);
    } else if (rom != GOOD) {
        int bones = rom < NO_DEFINITION; /* only the part with the fault stays as it is */
        at("bad ROM, 600", 600, 0, bones ? 'f' : 'n', bones ? 0 : 1);
        at("bad ROM, 1700", 1700, 0, bones ? 'f' : 'n', bones ? 0 : 3);
        count("bad ROM, log lines", logs, 2);
        if (rom == TOO_MANY) count("too many bones, model files read", boneReads, 1);
    } else {
        at("on near", 100, 0, 'n', 0);
        at("on 600", 600, 0, 'f', 1);
        at("on near again", 100, 0, 'n', 0);
        at("on 1000", 1000, 0, 'f', 2);
        at("on 1700", 1700, 0, 'f', 3);
        at("on 2500", 2500, 0, 'f', 0);
        load();
        loadBones(0);
        at("on 1700 after a reload", 1700, 0, 'f', 3);
        gCutsceneStates[0] = 1;
        at("on in a cutscene", 2500, 0, 'n', 0);
        reset();
        movement_obj[3].playernumber = 0xFF;
        at("on, not the player's Conker", 1000, 0, 'n', 0);
        reset();
        gIsMultiplayer = 1;
        at("on in multiplayer", 1000, 1, 'n', 0);
        reset();
        movement_obj[3].forced_lod = 2;
        at("on with a suit", 1000, 0, 'n', 0);
        reset();
        movement_obj[3].baseCharacterType = 9;
        at("on, another character", 1000, 2, 'n', 0);
        reset();
        gModelData[0] = NULL; /* the old pointer to the bones stays: the game does the same */
        at("on, model 0 is not loaded", 1000, 0, 'f', 0);
        gModelData[0] = (u8 *)inMemory;
        gModelDefs[0] = NULL;
        reset();
        at("on, the definition is not loaded", 1000, 0, 'n', 2);
        gModelDefs[0] = &definition;
        count("on, model files read", boneReads, 4);
        count("on, definition files read", valueReads, 5);
        count("on, log lines", logs, 1);
        reset();
        gModelBoneCounts[0] = BONES - 1;
        at("on, another bone count in memory", 1000, 0, 'f', 0);
        gModelBoneCounts[0] = BONES;
        count("on, log lines with another bone count", logs, 2);
        inMemory[2].offset[0] = 7;
        at("on, other bones in memory", 1000, 0, 'f', -1);
        reset();
        definition.aimHeight = 99;
        at("on, another definition", 1000, 0, '?', 2);
        count("on, another definition: the height", definition.aimHeight, 99);
        count("on, another definition: the bone", definition.aimBone, nearDef.aimBone);
        count("on, log lines at the end", logs, 2);
    }
    if (failed == 0) printf("best_model: ok (%s %d, %d-bit)\n", optionOn ? "on" : "off", rom, (int)sizeof(void *) * 8);
    return failed;
}
