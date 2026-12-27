/*
 * The N64 layout of the bank loader's five variables (conker/src/init/Audio/AudioMgr/audiomgr.c).
 * port/gamebuild.tsv makes the compiler read this file before audiomgr.c.
 *
 * audiomgr.c defines gBankListsReady, gLoadedBanks, gFreeBanks, gDmaBanks and gReleaseBanks as five static
 * variables. Its macro BANK_STATE reads and writes them as one BankState from gBankListsReady on: the byte, then
 * four pointers at 4, 8, 0xC and 0x10, as IDO placed them. Four stores name a variable (gLoadedBanks, gFreeBanks,
 * gReleaseBanks), and no code reads those variables by name.
 *
 * A host compiler does not keep that layout. GCC 13 at -O2 removes the four variables that the code only writes,
 * and with them the stores. Clang 18 keeps two of them, in another order. The address sanitizer puts a redzone
 * after each variable.
 *
 * These declarations come first, so the file's own definitions only repeat them, and the attributes apply:
 * - `used`: the compiler keeps each variable and each store to it;
 * - `section`: each variable is alone in a section, and port/src/data/banklayout.ld puts the five sections next to
 *   each other in the N64 order. The natural alignment of each one gives the offsets 0, 4, 8, 0xC and 0x10. A
 *   section whose name is a C identifier gets no redzone from either compiler's address sanitizer.
 *
 * This is a layout header (port/CONTRIBUTING.md): each declaration repeats the file's own, token for token,
 * and adds only the attributes. port/tools/porteditcheck.py checks this. The build forces PR/ultratypes.h first, so
 * u8 is defined, and the file completes struct BankRecord.
 */
static u8 gBankListsReady __attribute__((used, section("port_bank0")));
static struct BankRecord *gLoadedBanks __attribute__((used, section("port_bank1")));
static struct BankRecord *gFreeBanks __attribute__((used, section("port_bank2")));
static struct BankRecord *gDmaBanks __attribute__((used, section("port_bank3")));
static struct BankRecord *gReleaseBanks __attribute__((used, section("port_bank4")));
