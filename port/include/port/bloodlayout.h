/*
 * The N64 layout of the nine blood profile tables (conker/src/game/Effects/Blood/blood.c, Debug Bronto 9,833).
 * port/gamebuild.tsv makes the compiler read this file before blood.c.
 *
 * blood.c defines gBloodProfiles and the eight tables after it as nine const arrays, in order, with no gap. The
 * code reads gBloodProfiles[kind] for kind 0 to 19, so an index past 1 reads the next tables, as IDO placed
 * them. Clang Debug and GCC Debug put an address sanitizer redzone after each table, so gBloodProfiles[4] reads
 * gTedizBloodProfiles. GCC Release puts the tables in the reverse order.
 *
 * These declarations come first, so the file's own definitions only repeat them, and the attributes apply:
 * - `used`: the compiler keeps each table;
 * - `section`: each table is alone in a section, and port/src/data/bloodlayout.ld puts the nine sections next to
 *   each other in the N64 order. A section whose name is a C identifier gets no redzone from either compiler's
 *   address sanitizer;
 * - `aligned(4)`: the alignment of BloodProfile on the N64. Without it, GCC can align a large array to 32 bytes,
 *   which would put a gap before gZombieSuitBloodProfiles.
 *
 * This is a layout header (port/CONTRIBUTING.md): each declaration repeats the file's own definition
 * without its initializer, token for token, and adds only the attributes. port/tools/porteditcheck.py checks this.
 * An array of BloodProfile needs the complete type, so the header includes structs.h. It uses the <...> form, which
 * finds the same file through the game's include path: the check reads only that form of #include.
 */
#include <ultra64.h>
#include <structs.h>

const BloodProfile gBloodProfiles[2] __attribute__((used, section("port_blood0"), aligned(4)));
const BloodProfile gTedizBloodProfiles[2] __attribute__((used, section("port_blood1"), aligned(4)));
const BloodProfile gUgaBugaBloodProfiles[1] __attribute__((used, section("port_blood2"), aligned(4)));
const BloodProfile gVillagerHatBloodProfiles[1] __attribute__((used, section("port_blood3"), aligned(4)));
const BloodProfile gVillagerBonnetBloodProfiles[2] __attribute__((used, section("port_blood4"), aligned(4)));
const BloodProfile gZombieDressBloodProfiles[1] __attribute__((used, section("port_blood5"), aligned(4)));
const BloodProfile gZombieSuitBloodProfiles[6] __attribute__((used, section("port_blood6"), aligned(4)));
const BloodProfile gBroadTedizBloodProfiles[3] __attribute__((used, section("port_blood7"), aligned(4)));
const BloodProfile D_800A40F8[2] __attribute__((used, section("port_blood8"), aligned(4)));
