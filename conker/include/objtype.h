#ifndef OBJTYPE_H
#define OBJTYPE_H

#include "version.h"

/*
 * The object types: the index of gObjectTypes and of the gObjectLists rows (game/Effects/ObjectList/objectlist.c),
 * the type of effect_newObject and of EffectHeader.type. The values follow from the order. What the debug ROM's
 * gObjectTypes shows (its rows have the same handlers as the US rows):
 * - 0x00..0x26 have the same value in both builds.
 * - Debug has the player marker type (US 0x50) at 0x27, so US 0x27..0x4D are debug 0x28..0x4E.
 * - US 0x4E (the rope type: rope_update, rope_draw, rope_message) is not in debug.
 * - US 0x4F is 0x4F in both; US 0x51 on are debug 0x50 on. Debug has 0x67 types, US 0x68.
 * A name is OBJTYPE_<US type> until the type has a descriptive name.
 */
enum ObjTypeId {
    OBJTYPE_00,
    OBJTYPE_01,
    OBJTYPE_02,
    OBJTYPE_03,
    OBJTYPE_04,
    OBJTYPE_05,
    OBJTYPE_06,
    OBJTYPE_07,
    OBJTYPE_08,
    OBJTYPE_09,
    OBJTYPE_0A,
    OBJTYPE_0B,
    OBJTYPE_0C,
    OBJTYPE_0D,
    OBJTYPE_0E,
    OBJTYPE_0F,
    OBJTYPE_10,
    OBJTYPE_11,
    OBJTYPE_12,
    OBJTYPE_13,
    OBJTYPE_14,
    OBJTYPE_15,
    OBJTYPE_16,
    OBJTYPE_17,
    OBJTYPE_18,
    OBJTYPE_19,
    OBJTYPE_1A,
    OBJTYPE_1B,
    OBJTYPE_1C,
    OBJTYPE_1D,
    OBJTYPE_1E,
    OBJTYPE_1F,
    OBJTYPE_20,
    OBJTYPE_21,
    OBJTYPE_22,
    OBJTYPE_23,
    OBJTYPE_24,
    OBJTYPE_25,
    OBJTYPE_26,
#if VERSION < VERSION_US
    OBJTYPE_50, /* the player marker: debug type 0x27 */
#endif
    OBJTYPE_27,
    OBJTYPE_28,
    OBJTYPE_29,
    OBJTYPE_2A,
    OBJTYPE_2B,
    OBJTYPE_2C,
    OBJTYPE_2D,
    OBJTYPE_2E,
    OBJTYPE_2F,
    OBJTYPE_30,
    OBJTYPE_31,
    OBJTYPE_32,
    OBJTYPE_33,
    OBJTYPE_34,
    OBJTYPE_35,
    OBJTYPE_36,
    OBJTYPE_37,
    OBJTYPE_38,
    OBJTYPE_39,
    OBJTYPE_3A,
    OBJTYPE_3B,
    OBJTYPE_3C,
    OBJTYPE_3D,
    OBJTYPE_3E,
    OBJTYPE_3F,
    OBJTYPE_40,
    OBJTYPE_41,
    OBJTYPE_42,
    OBJTYPE_43,
    OBJTYPE_44,
    OBJTYPE_45,
    OBJTYPE_46,
    OBJTYPE_47,
    OBJTYPE_48,
    OBJTYPE_49,
    OBJTYPE_4A,
    OBJTYPE_4B,
    OBJTYPE_4C,
    OBJTYPE_4D,
#if VERSION >= VERSION_US
    OBJTYPE_4E, /* the rope type: not in debug */
#endif
    OBJTYPE_4F,
#if VERSION >= VERSION_US
    OBJTYPE_50, /* the player marker */
#endif
    OBJTYPE_TEXTBOX, /* 0x51: the text boxes (game/Text/TextBox/textbox.c) */
    OBJTYPE_52,
    OBJTYPE_53,
    OBJTYPE_54,
    OBJTYPE_55,
    OBJTYPE_56,
    OBJTYPE_57,
    OBJTYPE_58,
    OBJTYPE_59,
    OBJTYPE_5A,
    OBJTYPE_5B,
    OBJTYPE_5C,
    OBJTYPE_5D,
    OBJTYPE_5E,
    OBJTYPE_5F,
    OBJTYPE_60,
    OBJTYPE_61,
    OBJTYPE_62,
    OBJTYPE_63,
    OBJTYPE_64,
    OBJTYPE_65,
    OBJTYPE_66,
    OBJTYPE_67,
    OBJ_TYPE_COUNT /* gObjectTypes entries, lists per gObjectLists row */
};

#endif
