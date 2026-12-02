#include <ultra64.h>
#include "attachmodel.h"
#include "conker/beam.h"
#include "conker/collision.h"
#include "conker/effect.h"
#include "conker/weapon.h"
#include "version.h"

/*
 * A data-only unit after game/Collision/Spawn/spawn in the link: its .rodata (0x241890) holds front-end data after the
 * float literals and jump tables of game/Collision/Spawn/spawn (0x2416F0-0x24188C, then its padding), so it is not part
 * of that unit; its .data (0x22B750) starts on a 16-byte unit boundary after game/Collision/HitSphere/hitsphere's. It holds the
 * model tables of the actor code: the object filters, the sub-model lists, the part sets, and the
 * expression actions of model 0 (game/Face/Expression/expression).
 */

/* Sub-model lists (gSubModelLists): model ids, ModelDef.subModelCount LODs then the extra models. */
const u8 D_8009CDD0[7] = {
    MODEL_CONKER, MODEL_CONKER_LOD1, MODEL_CONKER_LOD2, MODEL_CONKER_LOD3, MODEL_CONKER_LOD4, MODEL_CONKER_MECH_SUIT,
    MODEL_CONKER_MATRIX_OUTFIT,
};
const u8 D_8009CDD8[6] = {
    MODEL_CONKER_MATRIX_OUTFIT, MODEL_CONKER_MATRIX_OUTFIT, MODEL_CONKER_MATRIX_OUTFIT, MODEL_CONKER_MATRIX_OUTFIT,
    MODEL_CONKER_MATRIX_OUTFIT, MODEL_CONKER_MECH_SUIT,
};
const u8 D_8009CDE0[6] = { MODEL_FIRE_IMP, MODEL_FIRE_IMP, MODEL_FIRE_IMP, MODEL_FIRE_IMP, MODEL_FIRE_IMP, MODEL_EXTINGUISHED_FIRE_IMP };
const u8 D_8009CDE8[2] = { MODEL_BUGA_THE_KNUT, 0x68 };
const u8 D_8009CDEC[3] = { MODEL_TEDIZ, MODEL_TEDIZ, MODEL_TEDIZ };

/* The parts of each part set (gPartSets). */
static const PartDef D_8009CDF0[1] = {
    { ATTACH_MODEL_00C, 15, 0, 1, 0, 0, 0, 0, { 0x0000, 0x0000, 0x0000 }, 0, 0 },
};
static const PartDef D_8009CE00[1] = {
    { ATTACH_MODEL_00C, 10, 0, 1, 0, 0, 0, 0, { 0x0000, 0x0000, 0x0000 }, 0, 0 },
};
static const PartDef D_8009CE10[1] = {
    { ATTACH_MODEL_00C, 15, 0, 1, 0, 0, 0, 0, { 0x000F, 0x0000, 0x0000 }, 0, 0 },
};
static const PartDef D_8009CE20[1] = {
    { 0x30, 11, 18, 0, 1, 0, 0, 0, { 0x0000, 0x0000, 0x0000 }, 0, 0 },
};
static const PartDef D_8009CE30[1] = {
    { ATTACH_MODEL_00E, 6, 0, 1, 0, 0, 0, 0, { 0x0000, 0x0000, 0x0000 }, 0, 0 },
};
static const PartDef D_8009CE40[1] = {
    { ATTACH_MODEL_00D, 16, 0, 1, 0, 0, 0, 1, { 0x0000, 0x0000, 0x0000 }, 0, 0 },
};
static const PartDef D_8009CE50[1] = {
    { ATTACH_MODEL_084, 12, 6, 2, 0, 0, 1, 0, { 0x0000, 0x0000, 0x0000 }, 0, 0 },
};
static const PartDef D_8009CE60[1] = {
    { ATTACH_MODEL_00F, 12, 0, 1, 0, 0, 0, 0, { 0x0000, 0x0000, 0x0000 }, 0, 0 },
};
static const PartDef D_8009CE70[1] = {
    { ATTACH_MODEL_010, 12, 0, 1, 0, 0, 0, 0, { 0x0000, 0x0000, 0x0000 }, 0, 0 },
};
static const PartDef D_8009CE80[1] = {
    { ATTACH_MODEL_011, 4, 14, 1, 0, 0, 0, 0, { 0x0000, 0x0000, 0x0000 }, 0, 0 },
};
static const PartDef D_8009CE90[1] = {
    { ATTACH_MODEL_013, 21, 1, 1, 0, 0, 0, 0, { 0x0000, 0x0000, 0x0000 }, 0, 0 },
};
static const PartDef D_8009CEA0[1] = {
    { ATTACH_MODEL_014, 18, 0, 1, 0, 0, 0, 1, { 0x0000, 0x0000, 0x0000 }, 0, 0 },
};
static const PartDef D_8009CEB0[1] = {
    { ATTACH_MODEL_012, 12, 0, 1, 0, 0, 0, 0, { 0x0000, 0x0000, 0x0000 }, 0, 0 },
};
static const PartDef D_8009CEC0[1] = {
    { ATTACH_MODEL_015, 9, 0, 1, 0, 0, 0, 0, { 0x0044, 0x0000, 0x0000 }, 0, 0 },
};
static const PartDef D_8009CED0[2] = {
    { ATTACH_MODEL_084, 12, 6, 2, 0, 0, 1, 0, { 0x0000, 0x0000, 0x0000 }, 0, 0 },
    { ATTACH_MODEL_012, 12, 0, 1, 0, 0, 0, 0, { 0x0000, 0x0000, 0x0000 }, 0, 0 },
};
static const PartDef D_8009CEF0[2] = {
    { ATTACH_MODEL_017, 4, 0, 1, 0, 0, 0, 0, { 0x0045, 0x0000, 0x0000 }, 0, 0 },
    { ATTACH_MODEL_016, 9, 0, 1, 0, 0, 0, 0, { 0x0045, 0x0000, 0x0000 }, 0, 0 },
};
static const PartDef D_8009CF10[1] = {
    { 0x40, 9, 5, 0, 0, 0, 0, 0, { 0x0000, 0x0000, 0x0000 }, 0, 0 },
};
static const PartDef D_8009CF20[1] = {
    { ATTACH_MODEL_018, 9, 0, 1, 0, 0, 0, 0, { 0x0046, 0x01DC, 0x0000 }, 0, 0 },
};
static const PartDef D_8009CF30[1] = {
    { ATTACH_MODEL_019, 9, 2, 1, 0, 0, 0, 0, { 0x000D, 0x019F, 0x000E }, 0, 0 },
};
static const PartDef D_8009CF40[1] = {
#if VERSION >= VERSION_US
    { ATTACH_MODEL_01A, 4, 23, 1, 0, 0, 0, 0, { 0x0000, 0x0000, 0x0000 }, 0, 0 },
#else
    { ATTACH_MODEL_01A, 4, 0, 1, 0, 0, 0, 0, { 0x0000, 0x0000, 0x0000 }, 0, 0 },
#endif
};
static const PartDef D_8009CF50[1] = {
#if VERSION >= VERSION_US
    { ATTACH_MODEL_01B, 9, 23, 1, 0, 0, 0, 0, { 0x0000, 0x0000, 0x0000 }, 0, 0 },
#else
    { ATTACH_MODEL_01B, 9, 0, 1, 0, 0, 0, 0, { 0x0000, 0x0000, 0x0000 }, 0, 0 },
#endif
};
static const PartDef D_8009CF60[1] = {
    { ATTACH_MODEL_01A, 4, 0, 1, 0, 0, 0, 0, { 0x0000, 0x0000, 0x0000 }, 64, 1 },
};
static const PartDef D_8009CF70[1] = {
    { ATTACH_MODEL_01B, 9, 0, 1, 0, 0, 0, 0, { 0x0000, 0x0000, 0x0000 }, 65, 1 },
};
static const PartDef D_8009CF80[1] = {
    { ATTACH_MODEL_06C, 23, 0, 1, 0, 0, 0, 0, { 0x0000, 0x0000, 0x0000 }, 0, 0 },
};
static const PartDef D_8009CF90[1] = {
    { ATTACH_MODEL_023, 12, 0, 1, 0, 0, 0, 0, { 0x0000, 0x0000, 0x0000 }, 0, 0 },
};
static const PartDef D_8009CFA0[1] = {
    { ATTACH_MODEL_06B, 23, 0, 1, 0, 0, 0, 0, { 0x0000, 0x0000, 0x0000 }, 0, 0 },
};
static const PartDef D_8009CFB0[1] = {
    { ATTACH_MODEL_041, 9, 16, 1, 0, 0, 0, 0, { 0x0000, 0x0000, 0x0000 }, 0, 0 },
};
static const PartDef D_8009CFC0[1] = {
#if VERSION >= VERSION_US
    { ATTACH_MODEL_020, 9, 24, 1, 0, 0, 0, 0, { 0x0000, 0x0000, 0x0000 }, 0, 0 },
#else
    { ATTACH_MODEL_020, 9, 0, 1, 0, 0, 0, 0, { 0x0000, 0x0000, 0x0000 }, 0, 0 },
#endif
};
static const PartDef D_8009CFD0[1] = {
    { ATTACH_MODEL_020, 9, 0, 1, 0, 0, 0, 0, { 0x0000, 0x0000, 0x0000 }, 65, 1 },
};
static const PartDef D_8009CFE0[1] = {
    { ATTACH_MODEL_020, 14, 0, 1, 0, 0, 0, 0, { 0x0000, 0x0000, 0x0000 }, 0, 0 },
};
static const PartDef D_8009CFF0[1] = {
    { ATTACH_MODEL_04C, 4, 18, 1, 0, 0, 0, 0, { 0x0000, 0x0000, 0x0000 }, 0, 0 },
};
static const PartDef D_8009D000[1] = {
    { ATTACH_MODEL_089, 0, 5, 2, 0, 0, 9, 0, { 0x0000, 0x0000, 0x0000 }, 0, 0 },
};
static const PartDef D_8009D010[1] = {
    { ATTACH_MODEL_01C, 9, 3, 1, 0, 0, 0, 0, { 0x0055, 0x0057, 0x0056 }, 0, 0 },
};
static const PartDef D_8009D020[1] = {
    { ATTACH_MODEL_024, 0, 0, 1, 0, 0, 0, 0, { 0x0000, 0x0000, 0x0000 }, 0, 0 },
};
static const PartDef D_8009D030[1] = {
    { ATTACH_MODEL_08C, 0, 9, 2, 0, 0, 12, 0, { 0x0000, 0x0000, 0x0000 }, 0, 0 },
};
static const PartDef D_8009D040[1] = {
    { ATTACH_MODEL_08E, 10, 5, 2, 0, 0, 6, 1, { 0x0000, 0x0000, 0x0000 }, 0, 0 },
};
static const PartDef D_8009D050[1] = {
    { ATTACH_MODEL_08D, 9, 5, 2, 0, 0, 7, 1, { 0x009B, 0x0000, 0x0000 }, 0, 0 },
};
static const PartDef D_8009D060[1] = {
    { ATTACH_MODEL_08D, 9, 5, 2, 0, 0, 7, 1, { 0x0000, 0x0000, 0x0000 }, 65, 1 },
};
static const PartDef D_8009D070[1] = {
    { ATTACH_MODEL_08F, 9, 5, 2, 0, 0, 13, 0, { 0x0000, 0x0000, 0x0000 }, 0, 0 },
};
static const PartDef D_8009D080[1] = {
    { ATTACH_MODEL_090, 4, 5, 2, 0, 0, 14, 0, { 0x0000, 0x0000, 0x0000 }, 0, 0 },
};
static const PartDef D_8009D090[1] = {
    { ATTACH_MODEL_091, 0, 5, 2, 0, 0, 15, 0, { 0x0000, 0x0000, 0x0000 }, 0, 0 },
};
static const PartDef D_8009D0A0[1] = {
    { ATTACH_MODEL_032, 0, 10, 1, 0, 4, 0, 24, { 0x0000, 0x0000, 0x0000 }, 0, 0 },
};
static const PartDef D_8009D0B0[1] = {
    { ATTACH_MODEL_032, 0, 0, 1, 0, 4, 0, 8, { 0x0000, 0x0000, 0x0000 }, 0, 0 },
};
static const PartDef D_8009D0C0[1] = {
    { ATTACH_MODEL_032, 0, 0, 1, 0, 4, 0, 16, { 0x0000, 0x0000, 0x0000 }, 0, 0 },
};
static const PartDef D_8009D0D0[1] = {
    { ATTACH_MODEL_033, 0, 0, 1, 0, 0, 0, 0, { 0x0000, 0x0000, 0x0000 }, 0, 0 },
};
static const PartDef D_8009D0E0[1] = {
    { ATTACH_MODEL_034, 9, 0, 1, 0, 0, 0, 0, { 0x0000, 0x0000, 0x0000 }, 0, 0 },
};
static const PartDef D_8009D0F0[1] = {
    { ATTACH_MODEL_030, 9, 0, 1, 0, 0, 0, 0, { 0x0000, 0x0000, 0x0000 }, 0, 0 },
};
static const PartDef D_8009D100[1] = {
    { ATTACH_MODEL_036, 51, 0, 1, 0, 0, 0, 0, { 0x0000, 0x0000, 0x0000 }, 0, 0 },
};
static const PartDef D_8009D110[1] = {
    { ATTACH_MODEL_097, 21, 12, 2, 0, 0, 20, 0, { 0x0000, 0x0000, 0x0000 }, 0, 0 },
};
static const PartDef D_8009D120[1] = {
    { ATTACH_MODEL_031, 9, 4, 1, 0, 0, 0, 0, { 0x0000, 0x0000, 0x0000 }, 65, 1 },
};
static const PartDef D_8009D130[1] = {
    { ATTACH_MODEL_092, 18, 5, 2, 0, 0, 16, 0, { 0x0000, 0x0000, 0x0000 }, 0, 0 },
};
static const PartDef D_8009D140[1] = {
    { ATTACH_MODEL_093, 14, 5, 2, 0, 0, 16, 0, { 0x0000, 0x0000, 0x0000 }, 0, 0 },
};
static const PartDef D_8009D150[1] = {
    { ATTACH_MODEL_094, 14, 5, 2, 0, 0, 16, 0, { 0x0000, 0x0000, 0x0000 }, 0, 0 },
};
static const PartDef D_8009D160[1] = {
    { ATTACH_MODEL_095, 2, 0, 2, 0, 0, 17, 0, { 0x0000, 0x0000, 0x0000 }, 0, 0 },
};
static const PartDef D_8009D170[1] = {
    { ATTACH_MODEL_08B, 9, 0, 2, 0, 0, 11, 0, { 0x0000, 0x0000, 0x0000 }, 0, 0 },
};
static const PartDef D_8009D180[1] = {
    { ATTACH_MODEL_01F, 9, 0, 1, 0, 0, 0, 0, { 0x0068, 0x0091, 0x0094 }, 0, 0 },
};
static const PartDef D_8009D190[1] = {
    { ATTACH_MODEL_021, 9, 0, 1, 0, 0, 0, 0, { 0x0000, 0x0000, 0x0000 }, 0, 0 },
};
static const PartDef D_8009D1A0[1] = {
    { ATTACH_MODEL_07B, 9, 0, 1, 0, 0, 0, 0, { 0x0000, 0x0000, 0x0000 }, 0, 0 },
};
static const PartDef D_8009D1B0[1] = {
    { ATTACH_MODEL_022, 4, 0, 1, 0, 0, 0, 0, { 0x0000, 0x0000, 0x0000 }, 0, 0 },
};
static const PartDef D_8009D1C0[1] = {
    { ATTACH_MODEL_023, 0, 0, 1, 0, 0, 0, 0, { 0x0000, 0x0000, 0x0000 }, 0, 0 },
};
static const PartDef D_8009D1D0[1] = {
    { ATTACH_MODEL_07C, 0, 0, 1, 0, 0, 0, 0, { 0x0000, 0x0000, 0x0000 }, 0, 0 },
};
static const PartDef D_8009D1E0[1] = {
    { ATTACH_MODEL_085, 12, 5, 2, 0, 0, 2, 0, { 0x0000, 0x0000, 0x0000 }, 0, 0 },
};
static const PartDef D_8009D1F0[1] = {
    { ATTACH_MODEL_01D, 12, 0, 1, 0, 0, 0, 0, { 0x0000, 0x0000, 0x0000 }, 0, 0 },
};
static const PartDef D_8009D200[1] = {
    { ATTACH_MODEL_01E, 9, 0, 1, 0, 0, 0, 0, { 0x0000, 0x0000, 0x0000 }, 0, 0 },
};
static const PartDef D_8009D210[1] = {
    { ATTACH_MODEL_050, 9, 19, 1, 0, 0, 0, 2, { 0x0000, 0x0000, 0x0000 }, 65, 1 },
};
static const PartDef D_8009D220[1] = {
    { ATTACH_MODEL_02D, 23, 0, 1, 0, 0, 0, 0, { 0x0000, 0x0000, 0x0000 }, 0, 0 },
};
static const PartDef D_8009D230[1] = {
    { ATTACH_MODEL_02E, 16, 0, 1, 0, 0, 0, 4, { 0x0000, 0x0000, 0x0000 }, 0, 0 },
};
static const PartDef D_8009D240[1] = {
    { ATTACH_MODEL_096, 18, 0, 1, 0, 0, 0, 0, { 0x0000, 0x0000, 0x0000 }, 0, 0 },
};
static const PartDef D_8009D250[1] = {
    { ATTACH_MODEL_02F, 23, 0, 1, 0, 0, 0, 0, { 0x0000, 0x0000, 0x0000 }, 0, 0 },
};
static const PartDef D_8009D260[1] = {
    { MODEL_ANVIL, 0, 28, 0, 2, 4, 0, 0, { 0x0000, 0x0000, 0x0000 }, 0, 0 },
};
static const PartDef D_8009D270[1] = {
    { ATTACH_MODEL_087, 9, 5, 2, 0, 0, 4, 0, { 0x0000, 0x0000, 0x0000 }, 0, 0 },
};
static const PartDef D_8009D280[1] = {
    { ATTACH_MODEL_083, 19, 5, 2, 0, 0, 0, 0, { 0x0000, 0x0000, 0x0000 }, 0, 0 },
};
static const PartDef D_8009D290[1] = {
    { ATTACH_MODEL_088, 9, 5, 2, 0, 0, 5, 0, { 0x0011, 0x0026, 0x0029 }, 0, 0 },
};
static const PartDef D_8009D2A0[1] = {
    { ATTACH_MODEL_098, 9, 5, 2, 0, 0, 5, 0, { 0x0000, 0x0000, 0x0000 }, 0, 0 },
};
static const PartDef D_8009D2B0[1] = {
    { ATTACH_MODEL_098, 9, 5, 2, 0, 0, 5, 0, { 0x0000, 0x0000, 0x0000 }, 65, 1 },
};
static const PartDef D_8009D2C0[1] = {
    { ATTACH_MODEL_09F, 0, 5, 2, 0, 0, 28, 1, { 0x0000, 0x0000, 0x0000 }, 65, 1 },
};
static const PartDef D_8009D2D0[1] = {
    { ATTACH_MODEL_09F, 0, 5, 2, 0, 0, 28, 1, { 0x0000, 0x0000, 0x0000 }, 0, 0 },
};
static const PartDef D_8009D2E0[1] = {
    { ATTACH_MODEL_081, 0, 0, 1, 0, 0, 0, 1, { 0x0000, 0x0000, 0x0000 }, 0, 0 },
};
static const PartDef D_8009D2F0[1] = {
    { ATTACH_MODEL_099, 18, 15, 2, 0, 0, 22, 0, { 0x0000, 0x0000, 0x0000 }, 0, 0 },
};
static const PartDef D_8009D300[1] = {
    { ATTACH_MODEL_09A, 18, 5, 2, 0, 0, 24, 0, { 0x0000, 0x0000, 0x0000 }, 0, 0 },
};
static const PartDef D_8009D310[1] = {
    { ATTACH_MODEL_09B, 9, 5, 2, 0, 0, 25, 0, { 0x0000, 0x0000, 0x0000 }, 0, 0 },
};
static const PartDef D_8009D320[1] = {
    { ATTACH_MODEL_09C, 12, 5, 2, 0, 0, 25, 0, { 0x0000, 0x0000, 0x0000 }, 0, 0 },
};
static const PartDef D_8009D330[1] = {
    { ATTACH_MODEL_09B, 9, 5, 2, 0, 0, 25, 0, { 0x0000, 0x0000, 0x0000 }, 65, 1 },
};
static const PartDef D_8009D340[1] = {
    { ATTACH_MODEL_09D, 9, 5, 2, 0, 0, 26, 0, { 0x0000, 0x0000, 0x0000 }, 0, 0 },
};
static const PartDef D_8009D350[1] = {
    { ATTACH_MODEL_09D, 9, 5, 2, 0, 0, 26, 0, { 0x0000, 0x0000, 0x0000 }, 65, 1 },
};
static const PartDef D_8009D360[1] = {
    { ATTACH_MODEL_051, 19, 0, 1, 0, 0, 0, 0, { 0x0000, 0x0000, 0x0000 }, 0, 0 },
};
static const PartDef D_8009D370[1] = {
    { ATTACH_MODEL_04F, 0, 0, 1, 0, 0, 0, 0, { 0x0000, 0x0000, 0x0000 }, 0, 0 },
};
static const PartDef D_8009D380[1] = {
    { ATTACH_MODEL_04E, 0, 0, 1, 0, 0, 0, 0, { 0x0000, 0x0000, 0x0000 }, 0, 0 },
};
static const PartDef D_8009D390[1] = {
    { MODEL_CROSSBOW, 9, 28, 0, 0, 0, 0, 0, { 0x0000, 0x0000, 0x0000 }, 0, 0 },
};
static const PartDef D_8009D3A0[1] = {
    { 0x6E, 9, 28, 0, 0, 0, 0, 0, { 0x0000, 0x0000, 0x0000 }, 0, 0 },
};
static const PartDef D_8009D3B0[1] = {
    { MODEL_BONE_CROSSBOW, 9, 28, 0, 0, 0, 0, 0, { 0x0000, 0x0000, 0x0000 }, 0, 0 },
};
static const PartDef D_8009D3C0[1] = {
    { ATTACH_MODEL_027, 2, 11, 1, 0, 0, 0, 12, { 0x0000, 0x0000, 0x0000 }, 0, 0 },
};
static const PartDef D_8009D3D0[1] = {
    { ATTACH_MODEL_035, 2, 11, 1, 0, 0, 0, 12, { 0x0000, 0x0000, 0x0000 }, 0, 0 },
};
static const PartDef D_8009D3E0[1] = {
    { ATTACH_MODEL_028, 12, 8, 1, 0, 0, 0, 2, { 0x0000, 0x0000, 0x0000 }, 0, 0 },
};
static const PartDef D_8009D3F0[1] = {
    { ATTACH_MODEL_078, 9, 0, 1, 0, 0, 0, 2, { 0x0000, 0x0000, 0x0000 }, 65, 1 },
};
static const PartDef D_8009D400[1] = {
    { ATTACH_MODEL_02B, 12, 0, 1, 0, 0, 0, 1, { 0x0000, 0x0000, 0x0000 }, 0, 0 },
};
static const PartDef D_8009D410[1] = {
    { ATTACH_MODEL_02C, 4, 0, 1, 0, 0, 0, 0, { 0x0000, 0x0000, 0x0000 }, 0, 0 },
};
static const PartDef D_8009D420[1] = {
    { ATTACH_MODEL_029, 9, 11, 1, 0, 0, 0, 0, { 0x0000, 0x0000, 0x0000 }, 0, 0 },
};
static const PartDef D_8009D430[1] = {
    { ATTACH_MODEL_02A, 0, 11, 1, 0, 0, 0, 0, { 0x0000, 0x0000, 0x0000 }, 0, 0 },
};
static const PartDef D_8009D440[1] = {
    { ATTACH_MODEL_065, 9, 0, 1, 0, 0, 0, 0, { 0x0000, 0x0000, 0x0000 }, 0, 0 },
};
static const PartDef D_8009D450[2] = {
    { ATTACH_MODEL_026, 2, 7, 1, 0, 0, 0, 0, { 0x0000, 0x0000, 0x0000 }, 0, 0 },
    { ATTACH_MODEL_025, 7, 7, 1, 0, 0, 0, 0, { 0x0000, 0x0000, 0x0000 }, 0, 0 },
};
static const PartDef D_8009D470[1] = {
    { MODEL_TURRET_SEARCHLIGHT, 0, 2, 0, 0, 52, 0, 0, { 0x0000, 0x0000, 0x0000 }, 0, 0 },
};
static const PartDef D_8009D480[1] = {
    { MODEL_BOMB, 9, ACTOR_TYPE_BOMB, 0, 0, 4, 0, 0, { 0x0000, 0x0000, 0x0000 }, 0, 0 },
};
static const PartDef D_8009D490[1] = {
    { MODEL_BOMB_SILVER, 9, ACTOR_TYPE_BOMB, 0, 0, 4, 0, 0, { 0x0000, 0x0000, 0x0000 }, 0, 0 },
};
static const PartDef D_8009D4A0[1] = {
    { ATTACH_MODEL_037, 9, 17, 1, 0, 0, 0, 5, { 0x0000, 0x0000, 0x0000 }, 0, 0 },
};
static const PartDef D_8009D4B0[1] = {
    { ATTACH_MODEL_038, 9, 0, 1, 0, 0, 0, 0, { 0x0000, 0x0000, 0x0000 }, 0, 0 },
};
static const PartDef D_8009D4C0[1] = {
    { ATTACH_MODEL_039, 14, 0, 1, 0, 0, 0, 0, { 0x0000, 0x0000, 0x0000 }, 0, 0 },
};
static const PartDef D_8009D4D0[1] = {
    { ATTACH_MODEL_07A, 9, 0, 1, 0, 0, 0, 0, { 0x0000, 0x0000, 0x0000 }, 0, 0 },
};
static const PartDef D_8009D4E0[1] = {
#if VERSION >= VERSION_US
    { ATTACH_MODEL_03A, 9, 0, 1, 0, 0, 0, 2, { 0x0000, 0x0000, 0x0000 }, 0, 0 },
#else
    { ATTACH_MODEL_03A, 9, 0, 1, 0, 0, 0, 0, { 0x0000, 0x0000, 0x0000 }, 0, 0 },
#endif
};
static const PartDef D_8009D4F0[1] = {
#if VERSION >= VERSION_US
    { ATTACH_MODEL_03A, 9, 0, 1, 0, 0, 0, 2, { 0x0000, 0x0000, 0x0000 }, 65, 1 },
#else
    { ATTACH_MODEL_03A, 9, 0, 1, 0, 0, 0, 0, { 0x0000, 0x0000, 0x0000 }, 65, 1 },
#endif
};
static const PartDef D_8009D500[1] = {
    { ATTACH_MODEL_040, 4, 0, 1, 0, 0, 0, 0, { 0x0000, 0x0000, 0x0000 }, 0, 0 },
};
static const PartDef D_8009D510[1] = {
    { ATTACH_MODEL_03C, 3, 0, 1, 0, 0, 0, 0, { 0x0000, 0x0000, 0x0000 }, 0, 0 },
};
static const PartDef D_8009D520[1] = {
    { ATTACH_MODEL_03D, 1, 0, 1, 0, 0, 0, 0, { 0x0000, 0x0000, 0x0000 }, 0, 0 },
};
static const PartDef D_8009D530[1] = {
    { ATTACH_MODEL_03F, 2, 0, 1, 0, 0, 0, 0, { 0x0000, 0x0000, 0x0000 }, 0, 0 },
};
static const PartDef D_8009D540[1] = {
    { ATTACH_MODEL_03E, 2, 0, 1, 0, 0, 0, 0, { 0x0000, 0x0000, 0x0000 }, 0, 0 },
};
static const PartDef D_8009D550[1] = {
    { ATTACH_MODEL_03B, 40, 0, 1, 0, 0, 0, 0, { 0x0000, 0x0000, 0x0000 }, 0, 0 },
};
static const PartDef D_8009D560[1] = {
    { ATTACH_MODEL_03B, 0, 0, 1, 0, 0, 0, 0, { 0x0000, 0x0000, 0x0000 }, 0, 0 },
};
static const PartDef D_8009D570[1] = {
    { ATTACH_MODEL_042, 12, 22, 1, 0, 0, 0, 0, { 0x0000, 0x0000, 0x0000 }, 0, 0 },
};
static const PartDef D_8009D580[1] = {
    { ATTACH_MODEL_043, 9, 22, 1, 0, 0, 0, 0, { 0x0000, 0x0000, 0x0000 }, 65, 1 },
};
static const PartDef D_8009D590[1] = {
    { ATTACH_MODEL_043, 9, 22, 1, 0, 0, 0, 0, { 0x0000, 0x0000, 0x0000 }, 0, 0 },
};
static const PartDef D_8009D5A0[1] = {
    { ATTACH_MODEL_046, 12, 0, 1, 0, 0, 0, 0, { 0x0000, 0x0000, 0x0000 }, 0, 0 },
};
static const PartDef D_8009D5B0[1] = {
    { ATTACH_MODEL_047, 12, 0, 1, 0, 0, 0, 0, { 0x0000, 0x0000, 0x0000 }, 0, 0 },
};
static const PartDef D_8009D5C0[1] = {
    { ATTACH_MODEL_044, 2, 0, 1, 0, 0, 0, 2, { 0x0000, 0x0000, 0x0000 }, 0, 0 },
};
static const PartDef D_8009D5D0[1] = {
    { ATTACH_MODEL_045, 2, 0, 1, 0, 0, 0, 0, { 0x0000, 0x0000, 0x0000 }, 0, 0 },
};
static const PartDef D_8009D5E0[1] = {
    { ATTACH_MODEL_048, 17, 21, 1, 0, 0, 0, 0, { 0x0000, 0x0000, 0x0000 }, 0, 0 },
};
static const PartDef D_8009D5F0[1] = {
    { ATTACH_MODEL_049, 9, 0, 1, 0, 0, 0, 0, { 0x0000, 0x0000, 0x0000 }, 0, 0 },
};
static const PartDef D_8009D600[1] = {
    { ATTACH_MODEL_04A, 19, 0, 1, 0, 0, 0, 0, { 0x0000, 0x0000, 0x0000 }, 0, 0 },
};
static const PartDef D_8009D610[1] = {
    { ATTACH_MODEL_052, 14, 0, 1, 0, 0, 0, 0, { 0x0000, 0x0000, 0x0000 }, 0, 0 },
};
static const PartDef D_8009D620[1] = {
    { ATTACH_MODEL_053, 0, 0, 1, 0, 0, 0, 8, { 0x0000, 0x0000, 0x0000 }, 0, 0 },
};
static const PartDef D_8009D630[1] = {
    { ATTACH_MODEL_054, 14, 0, 1, 0, 0, 0, 8, { 0x0000, 0x0000, 0x0000 }, 0, 0 },
};
static const PartDef D_8009D640[1] = {
    { ATTACH_MODEL_055, 0, 0, 1, 0, 0, 0, 0, { 0x0000, 0x0000, 0x0000 }, 0, 0 },
};
static const PartDef D_8009D650[1] = {
    { ATTACH_MODEL_056, 4, 0, 1, 0, 0, 0, 0, { 0x0000, 0x0000, 0x0000 }, 0, 0 },
};
static const PartDef D_8009D660[1] = {
    { ATTACH_MODEL_05A, 12, 0, 1, 0, 0, 0, 0, { 0x0000, 0x0000, 0x0000 }, 0, 0 },
};
static const PartDef D_8009D670[1] = {
    { ATTACH_MODEL_05B, 12, 0, 1, 0, 0, 0, 0, { 0x0000, 0x0000, 0x0000 }, 0, 0 },
};
static const PartDef D_8009D680[1] = {
    { ATTACH_MODEL_05C, 12, 0, 1, 0, 0, 0, 0, { 0x0000, 0x0000, 0x0000 }, 0, 0 },
};
static const PartDef D_8009D690[1] = {
    { ATTACH_MODEL_05D, 23, 20, 1, 0, 0, 0, 0, { 0x0000, 0x0000, 0x0000 }, 0, 0 },
};
static const PartDef D_8009D6A0[1] = {
    { ATTACH_MODEL_05F, 9, 0, 1, 0, 0, 0, 0, { 0x0000, 0x0000, 0x0000 }, 0, 0 },
};
static const PartDef D_8009D6B0[1] = {
    { ATTACH_MODEL_07F, 14, 0, 1, 0, 0, 0, 0, { 0x0000, 0x0000, 0x0000 }, 0, 0 },
};
static const PartDef D_8009D6C0[1] = {
    { ATTACH_MODEL_05E, 12, 0, 1, 0, 0, 0, 0, { 0x0000, 0x0000, 0x0000 }, 0, 0 },
};
static const PartDef D_8009D6D0[1] = {
    { ATTACH_MODEL_05D, 0, 0, 1, 0, 0, 0, 0, { 0x0000, 0x0000, 0x0000 }, 0, 0 },
};
static const PartDef D_8009D6E0[1] = {
    { ATTACH_MODEL_057, 14, 0, 1, 0, 0, 0, 0, { 0x0000, 0x0000, 0x0000 }, 0, 0 },
};
static const PartDef D_8009D6F0[1] = {
    { ATTACH_MODEL_058, 1, 0, 1, 0, 0, 0, 4, { 0x0000, 0x0000, 0x0000 }, 0, 0 },
};
static const PartDef D_8009D700[1] = {
    { ATTACH_MODEL_059, 0, 0, 1, 0, 0, 0, 4, { 0x0000, 0x0000, 0x0000 }, 0, 0 },
};
static const PartDef D_8009D710[1] = {
    { ATTACH_MODEL_04B, 4, 18, 1, 0, 0, 0, 0, { 0x0000, 0x0000, 0x0000 }, 0, 0 },
};
static const PartDef D_8009D720[1] = {
    { ATTACH_MODEL_04D, 9, 16, 1, 0, 0, 0, 0, { 0x0000, 0x0000, 0x0000 }, 0, 0 },
};
static const PartDef D_8009D730[1] = {
    { ATTACH_MODEL_060, 23, 0, 1, 0, 0, 0, 0, { 0x0000, 0x0000, 0x0000 }, 0, 0 },
};
static const PartDef D_8009D740[1] = {
    { ATTACH_MODEL_061, 9, 0, 1, 0, 0, 0, 0, { 0x0000, 0x0000, 0x0000 }, 65, 1 },
};
static const PartDef D_8009D750[1] = {
    { ATTACH_MODEL_063, 4, 0, 1, 0, 0, 0, 0, { 0x0000, 0x0000, 0x0000 }, 0, 0 },
};
static const PartDef D_8009D760[1] = {
    { ATTACH_MODEL_062, 44, 0, 1, 0, 0, 0, 0, { 0x0000, 0x0000, 0x0000 }, 0, 0 },
};
static const PartDef D_8009D770[1] = {
    { ATTACH_MODEL_064, 23, 0, 1, 0, 0, 0, 0, { 0x0000, 0x0000, 0x0000 }, 0, 0 },
};
static const PartDef D_8009D780[1] = {
    { ATTACH_MODEL_066, 9, 0, 1, 0, 0, 0, 0, { 0x0000, 0x0000, 0x0000 }, 0, 0 },
};
static const PartDef D_8009D790[1] = {
    { ATTACH_MODEL_067, 9, 16, 1, 0, 0, 0, 0, { 0x0000, 0x0000, 0x0000 }, 0, 0 },
};
static const PartDef D_8009D7A0[1] = {
    { ATTACH_MODEL_069, 9, 0, 1, 0, 0, 0, 0, { 0x0000, 0x0000, 0x0000 }, 65, 1 },
};
static const PartDef D_8009D7B0[1] = {
    { ATTACH_MODEL_06A, 9, 0, 1, 0, 0, 0, 0, { 0x0000, 0x0000, 0x0000 }, 0, 0 },
};
static const PartDef D_8009D7C0[1] = {
    { ATTACH_MODEL_06A, 9, 0, 1, 0, 0, 0, 0, { 0x0000, 0x0000, 0x0000 }, 65, 1 },
};
static const PartDef D_8009D7D0[1] = {
    { ATTACH_MODEL_06D, 4, 0, 1, 0, 0, 0, 0, { 0x0000, 0x0000, 0x0000 }, 0, 0 },
};
static const PartDef D_8009D7E0[1] = {
    { ATTACH_MODEL_06E, 9, 0, 1, 0, 0, 0, 0, { 0x0000, 0x0000, 0x0000 }, 65, 1 },
};
static const PartDef D_8009D7F0[1] = {
    { ATTACH_MODEL_06F, 4, 0, 1, 0, 0, 0, 0, { 0x0000, 0x0000, 0x0000 }, 64, 1 },
};
static const PartDef D_8009D800[1] = {
    { ATTACH_MODEL_06F, 0, 0, 1, 0, 0, 0, 0, { 0x0000, 0x0000, 0x0000 }, 0, 0 },
};
static const PartDef D_8009D810[1] = {
    { ATTACH_MODEL_070, 9, 0, 1, 0, 0, 0, 0, { 0x0000, 0x0000, 0x0000 }, 65, 1 },
};
static const PartDef D_8009D820[1] = {
    { ATTACH_MODEL_070, 0, 0, 1, 0, 0, 0, 0, { 0x0000, 0x0000, 0x0000 }, 0, 0 },
};
static const PartDef D_8009D830[1] = {
    { ATTACH_MODEL_071, 9, 0, 1, 0, 0, 0, 0, { 0x0000, 0x0000, 0x0000 }, 0, 0 },
};
static const PartDef D_8009D840[1] = {
    { ATTACH_MODEL_075, 0, 0, 1, 0, 0, 0, 0, { 0x0000, 0x0000, 0x0000 }, 0, 0 },
};
static const PartDef D_8009D850[1] = {
    { ATTACH_MODEL_077, 4, 0, 1, 0, 0, 0, 0, { 0x0000, 0x0000, 0x0000 }, 0, 0 },
};
static const PartDef D_8009D860[1] = {
    { ATTACH_MODEL_076, 14, 0, 1, 0, 0, 0, 0, { 0x0000, 0x0000, 0x0000 }, 0, 0 },
};
static const PartDef D_8009D870[1] = {
    { ATTACH_MODEL_072, 4, 0, 1, 0, 0, 0, 0, { 0x0000, 0x0000, 0x0000 }, 0, 0 },
};
static const PartDef D_8009D880[1] = {
    { ATTACH_MODEL_073, 9, 0, 1, 0, 0, 0, 0, { 0x0000, 0x0000, 0x0000 }, 0, 0 },
};
static const PartDef D_8009D890[1] = {
    { ATTACH_MODEL_074, 12, 0, 1, 0, 0, 0, 0, { 0x0000, 0x0000, 0x0000 }, 0, 0 },
};
static const PartDef D_8009D8A0[1] = {
    { ATTACH_MODEL_09E, 9, 5, 2, 0, 0, 27, 0, { 0x0000, 0x0000, 0x0000 }, 0, 0 },
};
static const PartDef D_8009D8B0[1] = {
    { ATTACH_MODEL_068, 9, 0, 1, 0, 0, 0, 0, { 0x0000, 0x0000, 0x0000 }, 0, 0 },
};
static const PartDef D_8009D8C0[1] = {
    { ATTACH_MODEL_079, 12, 0, 1, 0, 0, 0, 0, { 0x0000, 0x0000, 0x0000 }, 0, 0 },
};
static const PartDef D_8009D8D0[1] = {
    { ATTACH_MODEL_07D, 15, 0, 1, 0, 0, 0, 0, { 0x0000, 0x0000, 0x0000 }, 0, 0 },
};
static const PartDef D_8009D8E0[1] = {
    { ATTACH_MODEL_07E, 11, 0, 1, 0, 0, 0, 0, { 0x0000, 0x0000, 0x0000 }, 0, 0 },
};
static const PartDef D_8009D8F0[1] = {
    { ATTACH_MODEL_080, 2, 0, 1, 0, 0, 0, 0, { 0x0000, 0x0000, 0x0000 }, 0, 0 },
};
#if VERSION >= VERSION_US
static const PartDef D_8009D900[1] = {
    { ATTACH_MODEL_082, 14, 0, 1, 0, 0, 0, 0, { 0x0000, 0x0000, 0x0000 }, 0, 0 },
};
#endif

/* The expression actions of model 0 (face_getActionTable). */
const u8 gModel0ExpressionActions[5] = { 5, 6, 7, 10, 11 };

/*
 * This file's .data. The object filters of the ray and range searches (game/Collision/RayCast/raycast.c, game/Particle/HitImpact/hitimpact.c):
 * declared without a prototype, as the filters differ in their second and third parameters.
 */
s32 (*gObjectFilters[7])() = {
    effect_filterExcludedTargets, weapon_filterNotBlackHelmetWeasel, func_151C6290, weapon_filterBulletTarget, beam_filterTankOnly, NULL, NULL,
};

/* Per ModelDef.subModelList: the model's sub-model list. */
const u8 *gSubModelLists[6] = {
    NULL, D_8009CDD0, D_8009CDE0, D_8009CDD8, D_8009CDE8, D_8009CDEC,
};

/* The part sets of ModelDef.partSet (1-based). */
PartSet gPartSets[175] = {
    { D_8009CDF0, 1 },
    { D_8009CE20, 1 },
    { D_8009CE30, 1 },
    { D_8009CE40, 1 },
    { D_8009CE50, 1 },
    { D_8009CE60, 1 },
    { D_8009CE70, 1 },
    { D_8009CE80, 1 },
    { D_8009CE90, 1 },
    { D_8009CEB0, 1 },
    { D_8009CED0, 2 },
    { D_8009CEA0, 1 },
    { D_8009CEC0, 1 },
    { D_8009CEF0, 2 },
    { D_8009CF10, 1 },
    { D_8009CF20, 1 },
    { D_8009D260, 1 },
    { D_8009CE10, 1 },
    { D_8009D270, 1 },
    { D_8009D540, 1 },
    { D_8009CF30, 1 },
    { D_8009CFB0, 1 },
    { D_8009D570, 1 },
    { D_8009D530, 1 },
    { D_8009D500, 1 },
    { D_8009D2F0, 1 },
    { D_8009D5C0, 1 },
    { D_8009D290, 1 },
    { D_8009CF40, 1 },
    { D_8009CF50, 1 },
    { D_8009D000, 1 },
    { D_8009D010, 1 },
    { D_8009D4D0, 1 },
    { D_8009D1D0, 1 },
    { D_8009D1E0, 1 },
    { D_8009CFC0, 1 },
    { D_8009D5A0, 1 },
    { D_8009D5B0, 1 },
    { D_8009D180, 1 },
    { D_8009D190, 1 },
    { D_8009D1B0, 1 },
    { D_8009D1C0, 1 },
    { D_8009D280, 1 },
    { D_8009CFF0, 1 },
    { D_8009D590, 1 },
    { D_8009D3B0, 1 },
    { D_8009D1A0, 1 },
    { D_8009D8C0, 1 },
    { D_8009D370, 1 },
    { D_8009D380, 1 },
    { D_8009D170, 1 },
    { D_8009D5D0, 1 },
    { D_8009D020, 1 },
    { D_8009D470, 1 },
    { D_8009D030, 1 },
    { D_8009D450, 2 },
    { D_8009D3C0, 1 },
    { D_8009D040, 1 },
    { D_8009D050, 1 },
    { D_8009D3E0, 1 },
    { D_8009D420, 1 },
    { D_8009D400, 1 },
    { D_8009D410, 1 },
    { D_8009D080, 1 },
    { D_8009D070, 1 },
    { D_8009D090, 1 },
    { D_8009D130, 1 },
    { D_8009D1F0, 1 },
    { D_8009D220, 1 },
    { D_8009D140, 1 },
    { D_8009D160, 1 },
    { D_8009D230, 1 },
    { D_8009D240, 1 },
    { D_8009D250, 1 },
    { D_8009D0F0, 1 },
    { D_8009D120, 1 },
    { D_8009D0A0, 1 },
    { D_8009D0C0, 1 },
    { D_8009D390, 1 },
    { D_8009D0D0, 1 },
    { D_8009D3D0, 1 },
    { D_8009D0E0, 1 },
    { D_8009D100, 1 },
    { D_8009D110, 1 },
    { D_8009D3A0, 1 },
    { D_8009D4A0, 1 },
    { D_8009D4B0, 1 },
    { D_8009D4E0, 1 },
    { D_8009D510, 1 },
    { D_8009D550, 1 },
    { D_8009D2A0, 1 },
    { D_8009D520, 1 },
    { D_8009D560, 1 },
    { D_8009D150, 1 },
    { D_8009D5E0, 1 },
    { D_8009D5F0, 1 },
    { D_8009D580, 1 },
    { D_8009D600, 1 },
    { D_8009D720, 1 },
    { D_8009D710, 1 },
    { D_8009D200, 1 },
    { D_8009D210, 1 },
    { D_8009D320, 1 },
    { D_8009D300, 1 },
    { D_8009D360, 1 },
    { D_8009D610, 1 },
    { D_8009D620, 1 },
    { D_8009D630, 1 },
    { D_8009D640, 1 },
    { D_8009D8D0, 1 },
    { D_8009D8E0, 1 },
    { D_8009D650, 1 },
    { D_8009D6E0, 1 },
    { D_8009D6F0, 1 },
    { D_8009D700, 1 },
    { D_8009D310, 1 },
    { D_8009D340, 1 },
    { D_8009D660, 1 },
    { D_8009D670, 1 },
    { D_8009D680, 1 },
    { D_8009D690, 1 },
    { D_8009D6D0, 1 },
    { D_8009D6A0, 1 },
    { D_8009D6C0, 1 },
    { D_8009D730, 1 },
    { D_8009D740, 1 },
    { D_8009D750, 1 },
    { D_8009D760, 1 },
    { D_8009D770, 1 },
    { D_8009D440, 1 },
    { D_8009CE00, 1 },
    { D_8009D8A0, 1 },
    { D_8009D780, 1 },
    { D_8009D480, 1 },
    { D_8009D8B0, 1 },
    { D_8009D0B0, 1 },
    { D_8009D790, 1 },
    { D_8009D7A0, 1 },
    { D_8009D7B0, 1 },
    { D_8009CFA0, 1 },
    { D_8009CF80, 1 },
    { D_8009D7D0, 1 },
    { D_8009D330, 1 },
    { D_8009D350, 1 },
    { D_8009CF90, 1 },
    { D_8009CFE0, 1 },
    { D_8009D430, 1 },
    { D_8009D7E0, 1 },
    { D_8009D7F0, 1 },
    { D_8009D810, 1 },
    { D_8009D830, 1 },
    { D_8009D840, 1 },
    { D_8009D860, 1 },
    { D_8009D870, 1 },
    { D_8009D880, 1 },
    { D_8009D890, 1 },
    { D_8009D850, 1 },
    { D_8009D3F0, 1 },
    { D_8009D490, 1 },
    { D_8009D4C0, 1 },
    { D_8009D6B0, 1 },
    { D_8009D800, 1 },
    { D_8009D820, 1 },
    { D_8009CF60, 1 },
    { D_8009CF70, 1 },
    { D_8009D4F0, 1 },
    { D_8009D8F0, 1 },
    { D_8009D2B0, 1 },
    { D_8009D2D0, 1 },
    { D_8009D2E0, 1 },
    { D_8009D2C0, 1 },
    { D_8009D060, 1 },
    { D_8009D7C0, 1 },
    { D_8009CFD0, 1 },
#if VERSION >= VERSION_US
    { D_8009D900, 1 },
#else
    { NULL, 0 },
#endif
};

