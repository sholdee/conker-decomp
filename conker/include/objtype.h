#ifndef OBJ_TYPE_H
#define OBJ_TYPE_H

#include "version.h"

/*
 * The object types: the index of gObjectTypes and of the gObjectLists rows (game/Effects/ObjectList/objectlist.c),
 * the type of effect_newObject and of EffectHeader.type. The values follow from the order. What the debug ROM's
 * gObjectTypes shows (its rows have the same handlers as the US rows):
 * - 0x00..0x26 have the same value in both builds.
 * - Debug has the player marker type (US 0x50) at 0x27, so US 0x27..0x4D are debug 0x28..0x4E.
 * - US 0x4E (the rope type: rope_update, rope_draw, rope_message) is not in debug.
 * - US 0x4F is 0x4F in both; US 0x51 on are debug 0x50 on. Debug has 0x67 types, US 0x68.
 * A name is OBJ_TYPE_<US type> until the type has a descriptive name.
 */
enum ObjTypeId {
    OBJ_TYPE_00,
    OBJ_TYPE_01,
    OBJ_TYPE_02,
    OBJ_TYPE_03,
    OBJ_TYPE_04,
    OBJ_TYPE_05,
    OBJ_TYPE_06,
    OBJ_TYPE_07,
    OBJ_TYPE_08,
    OBJ_TYPE_09,
    OBJ_TYPE_0A,
    OBJ_TYPE_0B,
    OBJ_TYPE_0C,
    OBJ_TYPE_0D,
    OBJ_TYPE_0E,
    OBJ_TYPE_0F,
    OBJ_TYPE_10,
    OBJ_TYPE_11,
    OBJ_TYPE_12,
    OBJ_TYPE_13,
    OBJ_TYPE_14,
    OBJ_TYPE_15,
    OBJ_TYPE_16,
    OBJ_TYPE_17,
    OBJ_TYPE_18,
    OBJ_TYPE_19,
    OBJ_TYPE_1A,
    OBJ_TYPE_1B,
    OBJ_TYPE_1C,
    OBJ_TYPE_1D,
    OBJ_TYPE_1E,
    OBJ_TYPE_TRAIL_EMITTER, /* 0x1F */
    OBJ_TYPE_20,
    OBJ_TYPE_21,
    OBJ_TYPE_22,
    OBJ_TYPE_23,
    OBJ_TYPE_24,
    OBJ_TYPE_25,
    OBJ_TYPE_26,
#if VERSION < VERSION_US
    OBJ_TYPE_PLAYER_MARKER, /* debug type 0x27; US moved it to 0x50 */
#endif
    OBJ_TYPE_27,
    OBJ_TYPE_28,
    OBJ_TYPE_29,
    OBJ_TYPE_2A,
    OBJ_TYPE_2B,
    OBJ_TYPE_2C,
    OBJ_TYPE_2D,
    OBJ_TYPE_2E,
    OBJ_TYPE_2F,
    OBJ_TYPE_30,
    OBJ_TYPE_31,
    OBJ_TYPE_32,
    OBJ_TYPE_33,
    OBJ_TYPE_SCREEN_EFFECT, /* 0x34: the screen effects (game/Effects/ColourFrameBuffer/colourframebuffer.c) */
    OBJ_TYPE_35,
    OBJ_TYPE_36,
    OBJ_TYPE_37,
    OBJ_TYPE_38,
    OBJ_TYPE_39,
    OBJ_TYPE_3A,
    OBJ_TYPE_3B,
    OBJ_TYPE_3C,
    OBJ_TYPE_3D,
    OBJ_TYPE_3E,
    OBJ_TYPE_3F,
    OBJ_TYPE_40,
    OBJ_TYPE_41,
    OBJ_TYPE_42,
    OBJ_TYPE_43,
    OBJ_TYPE_44,
    OBJ_TYPE_45,
    OBJ_TYPE_46,
    OBJ_TYPE_47,
    OBJ_TYPE_48,
    OBJ_TYPE_49,
    OBJ_TYPE_4A,
    OBJ_TYPE_4B,
    OBJ_TYPE_4C,
    OBJ_TYPE_4D,
#if VERSION >= VERSION_US
    OBJ_TYPE_4E, /* a second rope row (as 0x2F): not in debug */
#endif
    OBJ_TYPE_4F,
#if VERSION >= VERSION_US
    OBJ_TYPE_PLAYER_MARKER, /* 0x50 */
#endif
    OBJ_TYPE_TEXTBOX, /* 0x51: the text boxes (game/Text/TextBox/textbox.c) */
    OBJ_TYPE_52,
    OBJ_TYPE_53,
    OBJ_TYPE_54,
    OBJ_TYPE_55,
    OBJ_TYPE_56,
    OBJ_TYPE_57,
    OBJ_TYPE_58,
    OBJ_TYPE_59,
    OBJ_TYPE_5A,
    OBJ_TYPE_5B,
    OBJ_TYPE_5C,
    OBJ_TYPE_5D,
    OBJ_TYPE_5E,
    OBJ_TYPE_5F,
    OBJ_TYPE_60,
    OBJ_TYPE_61,
    OBJ_TYPE_62,
    OBJ_TYPE_63,
    OBJ_TYPE_64,
    OBJ_TYPE_65,
    OBJ_TYPE_66,
    OBJ_TYPE_67,
    OBJ_TYPE_COUNT /* gObjectTypes entries, lists per gObjectLists row */
};

#endif
