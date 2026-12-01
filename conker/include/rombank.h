#ifndef ROMBANK_H
#define ROMBANK_H

#include "version.h"

/*
 * The banks of the root ROM table: the first index of a rom_findPath / rom_loadPath path (game/Rom/RomTable/romtable.c).
 * The values follow from the order. The prototypes have banks that the retail ROMs do not have (Conker Explorer,
 * viewer/src/core/versions.ts): debug has 6 files at bank 0x18, between the retail banks 0x17 (audio) and 0x18, so
 * every retail bank from 0x18 on is one higher in debug. ECTS has the same bank at 0x19 and one more first, so
 * every retail bank is one higher there and from 0x18 on two higher.
 * A name is ROM_BANK_<US bank>; a bank that US does not have is named after the newest version that has it,
 * with that version's own number. The code writes the banks that differ between the builds (0x18 on) with these names.
 */
enum RomBank {
#if VERSION == VERSION_ECTS
    ROM_BANK_ECTS_00, /* 71 files of 0x80 bytes */
#endif
    ROM_BANK_00,
    ROM_BANK_01,
    ROM_BANK_02,
    ROM_BANK_03,
    ROM_BANK_04,
    ROM_BANK_05,
    ROM_BANK_06,
    ROM_BANK_07,
    ROM_BANK_08,
    ROM_BANK_09,
    ROM_BANK_0A,
    ROM_BANK_0B,
    ROM_BANK_0C,
    ROM_BANK_0D,
    ROM_BANK_0E,
    ROM_BANK_0F,
    ROM_BANK_10,
    ROM_BANK_11,
    ROM_BANK_12,
    ROM_BANK_13,
    ROM_BANK_14,
    ROM_BANK_15,
    ROM_BANK_16,
    ROM_BANK_17,
#if VERSION < VERSION_US
    ROM_BANK_DEBUG_18, /* 6 files */
#endif
    ROM_BANK_18,
    ROM_BANK_19,
    ROM_BANK_1A,
    ROM_BANK_1B,
    ROM_BANK_1C,
    ROM_BANK_1D
};

#endif
