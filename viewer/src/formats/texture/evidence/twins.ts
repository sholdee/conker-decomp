// Twins: US textures that no US use fits, read the way the game reads a byte-identical copy of them.
//
// The texture pool holds some files twice. When the US game loads one copy with a known tile (a display list, a
// .data table, a segment the code binds) the other copy is the same image: the reading of the loaded copy
// ('same-bytes'). Most of these files are byte-identical to a texture that a prototype ROM loads: the ECTS or
// the debug build still has the level or model file that binds that copy, the US build no longer does
// ('prototype'). The twin's reading comes from that ROM's own texture index (texinfo.ts on that ROM).
//
// The rows are numbers only: the US id, the ROM that decides the twin, the twin's id in that ROM, the kind and
// citation of the twin's deciding evidence (an asset path in that ROM's own bank numbering and an offset, or a
// .data offset), and the reading. No hashes. test/texture-evidence-twins.test.ts recomputes every pair from
// the ROMs when they are present (the same pattern as CODE_TEXTURE_IDS in codetex.ts):
//  - the US file and the twin are byte-identical (the 'us' rows are also checked here, at run time);
//  - every byte-identical texture that any ROM decides gives the same reading (an id whose twins disagree, or
//    whose twin's own uses disagree, is left out: TWINS_DROPPED);
//  - the table is complete for the guessed US textures (0x09A6 and 0x09A9, in the HUD id range, are left to
//    the HUD and front-end evidence).
//
// Both kinds rank below all of the game's own evidence (texinfo.ts EVIDENCE_RANKS), and a texture they decide is
// counted as covered only when a load status proves the US game never draws it (texinfo.ts WEAK_KINDS): a copy
// that the US game loaded through a path that is not found yet could be read with another tile.
//
// US and EU: the EU pool holds every US file, at the US id or 2 past it (census.ts EU_POOL_INSERT), so each row
// reads the EU file with the US id moved the same way, and a US twin is an EU twin moved the same way (the EU game
// decides it with the same reading: test/texture-evidence-twins.test.ts). The prototypes decide their own copies.

import type { EvidenceKind } from '../texinfo.ts';
import { censusId, isCensusVersion } from './census.ts';
import { hexId4 as hexId, type Doubt, type EvidenceModule, type Reading } from './types.ts';

/** The decoded format names the rows use, as [G_IM_FMT, G_IM_SIZ]. */
const FORMATS: Record<string, [number, number]> = {
  RGBA16: [0, 2],
  RGBA32: [0, 3],
  CI4: [2, 0],
  CI8: [2, 1],
  IA4: [3, 0],
  IA8: [3, 1],
  IA16: [3, 2],
  I4: [4, 0],
  I8: [4, 1],
};

/**
 * [US id, ROM of the twin, the twin's id there, the kind of the twin's deciding evidence, format, width, height,
 * mip levels (the full-size one included), the twin's deciding evidence]. Every reading is one frame, plain,
 * rows TMEM-interleaved (dxt = 0 G_LOADBLOCK), CI with an RGBA16 palette, as the twin's own reading.
 */
export type TwinRow = [number, 'us' | 'debug' | 'ects', number, EvidenceKind, string, number, number, number, string];

const ROM_NAMES = { us: 'US', debug: 'debug', ects: 'ECTS' } as const;

/** Made by a script outside the repo from the four ROMs; test/texture-evidence-twins.test.ts recomputes it. */
export const TWINS: TwinRow[] = [
  [0x0119, 'ects', 0x00ED, 'dl', 'CI4', 64, 64, 1, 't/5/67 @0x8E98'],
  [0x013C, 'ects', 0x010D, 'dl', 'CI4', 64, 64, 1, 't/5/67 @0x9678'],
  [0x0166, 'us', 0x0728, 'dl', 'CI8', 32, 64, 1, 't/4/6 @0x1A2E8'], // also debug 0x0743, ects 0x06F5
  [0x0167, 'us', 0x0729, 'dl', 'CI8', 32, 64, 1, 't/4/6 @0x1AEC0'], // also debug 0x0744, ects 0x06F6
  [0x0175, 'ects', 0x0143, 'dl', 'CI4', 64, 32, 7, 't/5/6 @0x180E8'],
  [0x0196, 'ects', 0x0163, 'dl', 'CI4', 64, 64, 1, 't/5/67 @0x9DD8'],
  [0x01D7, 'ects', 0x01A2, 'dl', 'CI4', 64, 64, 1, 't/5/67 @0x9448'],
  [0x01EB, 'ects', 0x01B5, 'dl', 'CI4', 64, 64, 1, 't/5/67 @0x9F10'],
  [0x0231, 'ects', 0x01F6, 'dl', 'CI4', 64, 64, 1, 't/5/45 @0xC600'],
  [0x0248, 'ects', 0x020B, 'dl', 'CI4', 64, 64, 1, 't/5/67 @0x96C0'],
  [0x0250, 'ects', 0x0213, 'dl', 'CI4', 64, 64, 1, 't/5/67 @0x9B38'],
  [0x0259, 'ects', 0x021B, 'dl', 'CI8', 32, 64, 1, 't/5/52 @0x158C8'],
  [0x025A, 'ects', 0x021C, 'dl', 'CI4', 64, 64, 1, 't/5/43 @0x7880'],
  [0x0263, 'ects', 0x0224, 'dl', 'CI4', 64, 32, 7, 't/5/6 @0x17BD8'],
  [0x026A, 'ects', 0x022B, 'dl', 'CI8', 32, 64, 1, 't/5/6 @0x1A430'],
  [0x02A4, 'ects', 0x0265, 'dl', 'CI4', 64, 64, 1, 't/5/51 @0x9520'],
  [0x02A6, 'ects', 0x0267, 'dl', 'CI4', 64, 64, 1, 't/5/51 @0x9180'],
  [0x02C2, 'us', 0x016C, 'dl-runtime', 'RGBA16', 32, 64, 1, 't/4/26 segment 4 (D_80090324[3])'], // also debug 0x016B, ects 0x013A
  [0x02C3, 'us', 0x016C, 'dl-runtime', 'RGBA16', 32, 64, 1, 't/4/26 segment 4 (D_80090324[3])'], // also debug 0x016B, ects 0x013A
  [0x02C4, 'us', 0x016C, 'dl-runtime', 'RGBA16', 32, 64, 1, 't/4/26 segment 4 (D_80090324[3])'], // also debug 0x016B, ects 0x013A
  [0x02C5, 'us', 0x016C, 'dl-runtime', 'RGBA16', 32, 64, 1, 't/4/26 segment 4 (D_80090324[3])'], // also debug 0x016B, ects 0x013A
  [0x02DC, 'us', 0x037F, 'dl', 'CI8', 32, 64, 1, 't/1/183 @0x2980'], // also debug 0x0382
  [0x02DD, 'us', 0x0C20, 'dl', 'CI8', 32, 64, 1, 't/1/118 @0x6C40'], // also debug 0x0C43, ects 0x029D
  [0x02DF, 'ects', 0x029F, 'table', 'RGBA16', 32, 32, 1, 'TextureDesc frame list @.data+0xFBC8 (0x80078B58)'],
  [0x0314, 'ects', 0x02D4, 'dl', 'CI8', 64, 32, 1, 't/5/21 @0x3810'],
  [0x0315, 'ects', 0x02D5, 'dl', 'CI8', 64, 32, 1, 't/5/21 @0x37D8'],
  [0x0316, 'ects', 0x02D6, 'dl', 'CI8', 64, 32, 1, 't/5/21 @0x37A0'],
  [0x0317, 'ects', 0x02D7, 'dl', 'CI8', 64, 32, 1, 't/5/21 @0x36E0'],
  [0x0318, 'ects', 0x02D8, 'dl', 'CI8', 64, 32, 1, 't/5/21 @0x3718'],
  [0x0319, 'ects', 0x02D9, 'dl', 'CI8', 64, 32, 1, 't/5/21 @0x3758'],
  [0x032C, 'ects', 0x02EC, 'table', 'RGBA16', 32, 32, 1, 'TextureDesc frame list @.data+0xFBD8 (0x80078B68)'],
  [0x035D, 'us', 0x035E, 'dl', 'IA8', 32, 32, 7, 't/4/4 @0x13648'], // also debug 0x0361, ects 0x031E
  [0x0402, 'us', 0x0403, 'table', 'RGBA32', 16, 64, 1, 'TextureDesc frame list @.data+0xE334 (0x80090E54)'], // also debug 0x040C, ects 0x03D7
  [0x0413, 'us', 0x0F7B, 'dl-runtime', 'CI8', 32, 32, 1, 't/1/113 segment 6 (cutscene t/6/24/3 track 5: eye 0 = texture table 1 (seqevents.c event 9, Actor.eyeCode = value + 10; actor_bindSwapTextures))'], // also debug 0x0FA1, ects 0x0F33
  [0x042B, 'ects', 0x03FD, 'dl', 'CI8', 64, 32, 1, 't/2/98 @0xB30'],
  [0x042D, 'ects', 0x03FF, 'dl', 'CI8', 32, 32, 1, 't/2/98 @0x938'],
  [0x0430, 'ects', 0x0402, 'dl', 'CI8', 64, 32, 1, 't/2/98 @0xBF0'],
  [0x0477, 'us', 0x0476, 'dl', 'CI8', 32, 64, 1, 't/4/11 @0xB648'], // also debug 0x047F, ects 0x043F
  [0x047E, 'us', 0x0482, 'dl', 'CI8', 32, 64, 1, 't/4/10 @0xC060'], // also debug 0x048B, ects 0x044B
  [0x04E9, 'ects', 0x04BC, 'dl', 'CI8', 32, 32, 1, 't/2/85 @0x1190'],
  [0x04EA, 'ects', 0x04BD, 'dl', 'CI4', 32, 32, 4, 't/2/85 @0xDA8'],
  [0x04F1, 'ects', 0x04C5, 'dl', 'CI4', 32, 64, 5, 't/10/257 @0x1610'],
  [0x0580, 'ects', 0x055D, 'dl', 'CI8', 32, 32, 1, 't/2/42 @0x2960'],
  [0x058B, 'ects', 0x0566, 'dl', 'CI4', 64, 64, 1, 't/2/85 @0xFF0'],
  [0x059A, 'ects', 0x0573, 'dl', 'CI4', 64, 64, 1, 't/5/2 @0xACD8'],
  [0x0640, 'ects', 0x061C, 'dl', 'CI8', 64, 32, 1, 't/5/3 @0x1560'],
  [0x0641, 'ects', 0x061D, 'dl', 'CI8', 64, 32, 1, 't/5/3 @0x15A0'],
  [0x0642, 'ects', 0x061E, 'dl', 'CI8', 64, 32, 1, 't/5/3 @0x1758'],
  [0x065E, 'ects', 0x0636, 'dl', 'CI4', 32, 64, 4, 't/2/85 @0xE68'],
  [0x0663, 'us', 0x0664, 'dl', 'CI8', 32, 32, 1, 't/1/21 @0x9B8'], // also debug 0x067F, ects 0x063C
  [0x0688, 'ects', 0x065C, 'dl', 'CI8', 32, 64, 1, 't/5/21 @0x30A8'],
  [0x0689, 'ects', 0x065D, 'dl', 'CI4', 64, 64, 1, 't/5/21 @0x2BA8'],
  [0x068A, 'ects', 0x065E, 'dl', 'CI8', 32, 64, 1, 't/5/21 @0x33F8'],
  [0x068B, 'ects', 0x065F, 'dl', 'CI8', 32, 64, 1, 't/5/21 @0x3448'],
  [0x068C, 'ects', 0x0660, 'dl', 'CI8', 32, 64, 1, 't/5/21 @0x3480'],
  [0x068D, 'ects', 0x0661, 'dl', 'CI4', 64, 64, 1, 't/5/21 @0x2B40'],
  [0x068E, 'ects', 0x0662, 'dl', 'CI8', 64, 32, 1, 't/5/21 @0x3330'],
  [0x068F, 'ects', 0x0663, 'dl', 'CI8', 64, 32, 1, 't/5/21 @0x3368'],
  [0x0690, 'ects', 0x0664, 'dl', 'CI8', 64, 32, 1, 't/5/21 @0x33A0'],
  [0x06C9, 'ects', 0x0698, 'dl', 'CI8', 32, 32, 1, 't/2/67 @0x2DC0'],
  [0x06CA, 'ects', 0x0699, 'dl', 'CI8', 32, 32, 1, 't/2/67 @0x2910'],
  [0x06CB, 'ects', 0x069A, 'dl', 'CI8', 32, 32, 1, 't/2/67 @0x28A0'],
  [0x06CC, 'ects', 0x069B, 'dl', 'CI8', 32, 32, 1, 't/2/67 @0x2E70'],
  [0x06D0, 'ects', 0x069F, 'dl', 'CI4', 64, 64, 1, 't/2/67 @0x2B38'],
  [0x06E0, 'ects', 0x06AF, 'dl', 'CI4', 64, 64, 1, 't/5/21 @0x2DB8'],
  [0x06E1, 'ects', 0x06B0, 'dl', 'CI4', 64, 64, 1, 't/5/21 @0x2F10'],
  [0x0737, 'ects', 0x0704, 'dl', 'CI8', 32, 64, 1, 't/10/257 @0x16D0'],
  [0x0778, 'ects', 0x0746, 'dl', 'CI8', 32, 64, 1, 't/5/21 @0x3580'],
  [0x0779, 'ects', 0x0747, 'dl', 'CI8', 64, 32, 1, 't/5/21 @0x3538'],
  [0x093A, 'ects', 0x08F1, 'dl', 'CI4', 64, 64, 1, 't/5/21 @0x35D8'],
  [0x0958, 'ects', 0x090F, 'dl', 'CI4', 32, 64, 5, 't/5/7 @0x56C8'],
  [0x0AA2, 'ects', 0x0A61, 'dl', 'CI8', 32, 64, 1, 't/5/21 @0x30E0'],
  [0x0AA3, 'ects', 0x0A62, 'dl', 'CI8', 32, 64, 1, 't/5/21 @0x3128'],
  [0x0AA4, 'ects', 0x0A63, 'dl', 'CI4', 64, 64, 1, 't/5/21 @0x2DF0'],
  [0x0B1A, 'ects', 0x0ADB, 'dl', 'CI4', 64, 64, 1, 't/5/21 @0x2EA8'],
  [0x0B1B, 'ects', 0x0ADC, 'dl', 'CI4', 64, 64, 1, 't/5/21 @0x2AF8'],
  [0x0B1C, 'ects', 0x0ADD, 'dl', 'CI4', 64, 64, 1, 't/5/21 @0x2C50'],
  [0x0B1D, 'ects', 0x0ADE, 'dl', 'CI4', 64, 64, 1, 't/5/21 @0x2CA0'],
  [0x0B1E, 'ects', 0x0ADF, 'dl', 'CI4', 64, 64, 1, 't/5/21 @0x2CD8'],
  [0x0B3C, 'ects', 0x0AFD, 'dl', 'CI8', 16, 16, 1, 't/10/392 @0x218'],
  [0x0B3D, 'ects', 0x0AFE, 'dl', 'CI8', 16, 16, 1, 't/10/393 @0x218'],
  [0x0B3E, 'ects', 0x0AFF, 'dl', 'CI8', 16, 16, 1, 't/10/394 @0x218'],
  [0x0B3F, 'ects', 0x0B00, 'dl', 'CI8', 16, 16, 1, 't/10/395 @0x218'],
  [0x0B40, 'ects', 0x0B01, 'dl', 'CI8', 16, 16, 1, 't/10/416 @0x218'],
  [0x0B41, 'ects', 0x0B02, 'dl', 'CI8', 16, 16, 1, 't/10/396 @0x218'],
  [0x0B42, 'ects', 0x0B03, 'dl', 'CI8', 16, 16, 1, 't/10/397 @0x218'],
  [0x0B44, 'ects', 0x0B05, 'dl', 'CI8', 16, 16, 1, 't/10/417 @0x218'],
  [0x0B45, 'ects', 0x0B06, 'dl', 'CI8', 16, 16, 1, 't/10/398 @0x218'],
  [0x0B46, 'ects', 0x0B07, 'dl', 'CI8', 16, 16, 1, 't/10/399 @0x218'],
  [0x0B48, 'ects', 0x0B09, 'dl', 'CI8', 16, 16, 1, 't/10/400 @0x218'],
  [0x0B49, 'ects', 0x0B0A, 'dl', 'CI8', 16, 16, 1, 't/10/401 @0x218'],
  [0x0B4A, 'ects', 0x0B0B, 'dl', 'CI8', 16, 16, 1, 't/10/402 @0x218'],
  [0x0B4B, 'ects', 0x0B0C, 'dl', 'CI8', 16, 16, 1, 't/10/403 @0x218'],
  [0x0B4C, 'ects', 0x0B0D, 'dl', 'CI8', 16, 16, 1, 't/10/404 @0x218'],
  [0x0B4D, 'ects', 0x0B0E, 'dl', 'CI8', 16, 16, 1, 't/10/405 @0x218'],
  [0x0B4E, 'ects', 0x0B0F, 'dl', 'CI8', 16, 16, 1, 't/10/406 @0x218'],
  [0x0B4F, 'ects', 0x0B10, 'dl', 'CI8', 16, 16, 1, 't/10/407 @0x218'],
  [0x0B50, 'ects', 0x0B11, 'dl', 'CI8', 16, 16, 1, 't/10/408 @0x218'],
  [0x0B51, 'ects', 0x0B12, 'dl', 'CI8', 16, 16, 1, 't/10/409 @0x218'],
  [0x0B52, 'ects', 0x0B13, 'dl', 'CI8', 16, 16, 1, 't/10/420 @0x218'],
  [0x0B53, 'ects', 0x0B14, 'dl', 'CI8', 16, 16, 1, 't/10/410 @0x218'],
  [0x0B54, 'ects', 0x0B15, 'dl', 'CI8', 16, 16, 1, 't/10/411 @0x218'],
  [0x0B55, 'ects', 0x0B16, 'dl', 'CI8', 16, 16, 1, 't/10/412 @0x218'],
  [0x0B56, 'ects', 0x0B17, 'dl', 'CI8', 16, 16, 1, 't/10/413 @0x218'],
  [0x0B57, 'ects', 0x0B18, 'dl', 'CI8', 16, 16, 1, 't/10/414 @0x218'],
  [0x0B58, 'ects', 0x0B19, 'dl', 'CI8', 16, 16, 1, 't/10/415 @0x218'],
  [0x0B59, 'ects', 0x0B1A, 'dl', 'CI8', 16, 16, 1, 't/10/418 @0x218'],
  [0x0B5A, 'ects', 0x0B1B, 'dl', 'CI8', 16, 16, 1, 't/10/419 @0x218'],
  [0x0B9D, 'ects', 0x0B5A, 'dl', 'CI8', 32, 64, 1, 't/10/260 @0x1C0'],
  [0x0B9E, 'ects', 0x0B5B, 'dl', 'CI8', 32, 64, 1, 't/10/260 @0x210'],
  [0x0B9F, 'ects', 0x0B5C, 'dl', 'CI8', 32, 64, 1, 't/10/259 @0x1C0'],
  [0x0BA0, 'ects', 0x0B5D, 'dl', 'CI8', 32, 64, 1, 't/10/259 @0x210'],
  [0x0C72, 'ects', 0x0C20, 'dl', 'CI8', 32, 64, 1, 't/2/9 @0x1280'],
  [0x0C83, 'us', 0x0C82, 'table', 'RGBA32', 32, 32, 1, 'TextureDesc frame list @.data+0xE67C (0x8009119C)'], // also debug 0x0CA5, ects 0x0C2E
  [0x0D6F, 'debug', 0x0D92, 'dl', 'CI8', 32, 32, 7, 't/4/19 @0x20478'], // also ects 0x0D17
  [0x0DF5, 'ects', 0x0D9D, 'dl', 'CI8', 32, 64, 1, 't/5/21 @0x38D8'],
  [0x0E17, 'us', 0x0457, 'dl', 'CI8', 32, 64, 1, 't/4/35 @0x10F50'], // also debug 0x0460, ects 0x0425
  [0x0E84, 'ects', 0x0E2F, 'dl', 'CI8', 32, 32, 1, 't/2/11 @0x17C0'],
  [0x0E85, 'ects', 0x0E30, 'dl', 'CI8', 32, 32, 1, 't/2/11 @0x1860'],
  [0x0E92, 'ects', 0x0E3D, 'dl', 'CI8', 32, 32, 1, 't/2/11 @0x1CF8'],
  [0x0E93, 'ects', 0x0E3E, 'dl-runtime', 'CI8', 32, 32, 1, 't/2/11 segment 7 (texture table 11)'],
  [0x0E94, 'ects', 0x0E3F, 'dl-runtime', 'CI8', 32, 32, 1, 't/2/11 segment 7 (texture table 8)'],
  [0x0E95, 'ects', 0x0E40, 'dl-runtime', 'CI8', 32, 32, 1, 't/2/11 segment 7 (texture table 2)'],
  [0x0E96, 'ects', 0x0E41, 'dl', 'CI8', 32, 32, 1, 't/2/11 @0x1710'],
  [0x0E97, 'ects', 0x0E42, 'dl', 'CI8', 64, 32, 1, 't/2/11 @0x1A70'],
  [0x0E9A, 'ects', 0x0E45, 'dl', 'CI8', 16, 16, 1, 't/2/11 @0x18F8'],
  [0x0E9B, 'ects', 0x0E46, 'dl', 'CI8', 32, 16, 1, 't/2/11 @0x19B0'],
  [0x0F1B, 'ects', 0x0ED1, 'dl', 'CI4', 64, 64, 1, 't/5/21 @0x31C8'],
  [0x0F4F, 'ects', 0x0F07, 'dl', 'CI8', 64, 32, 1, 't/5/21 @0x2E50'],
  [0x0F50, 'ects', 0x0F08, 'dl', 'CI8', 32, 64, 1, 't/5/21 @0x3858'],
  [0x0F56, 'ects', 0x0F0E, 'dl', 'CI8', 32, 64, 1, 't/10/257 @0x1538'],
  [0x0F69, 'ects', 0x0F21, 'dl', 'CI8', 64, 32, 1, 't/5/21 @0x3180'],
  [0x0F6A, 'ects', 0x0F22, 'dl', 'CI8', 64, 32, 1, 't/5/21 @0x34C8'],
  [0x0F6B, 'ects', 0x0F23, 'dl', 'CI8', 64, 32, 1, 't/5/21 @0x3500'],
  [0x0FB3, 'us', 0x04B9, 'table', 'IA8', 64, 64, 1, 'TextureDesc frame list @.data+0xE1CC (0x80090CEC)'], // also debug 0x04CA, ects 0x048B
  [0x0FB4, 'us', 0x04BA, 'table', 'IA8', 64, 64, 1, 'TextureDesc frame list @.data+0xE1D8 (0x80090CF8)'], // also debug 0x04CB, ects 0x048C
  [0x0FC2, 'us', 0x0FC0, 'dl', 'RGBA32', 32, 32, 1, 't/9/68 @0x1D0'], // also debug 0x0FE6, ects 0x0F78
  [0x105F, 'ects', 0x1019, 'dl', 'CI8', 16, 16, 1, 't/10/25 @0x4C0'],
  [0x109A, 'ects', 0x1055, 'dl', 'CI8', 32, 64, 1, 't/5/21 @0x2F80'],
  [0x109B, 'ects', 0x1056, 'dl', 'CI8', 32, 64, 1, 't/5/21 @0x2FE0'],
  [0x10A6, 'ects', 0x1061, 'dl', 'RGBA16', 64, 32, 1, 't/5/9 @0x660'],
  [0x1114, 'us', 0x1115, 'dl-runtime', 'RGBA32', 32, 32, 1, 't/1/119 segment 6 (texture table 12)'], // also debug 0x113E, ects 0x10D0
  [0x1199, 'ects', 0x1156, 'dl', 'CI8', 32, 64, 1, 't/5/21 @0x3058'],
  [0x11A1, 'us', 0x11DC, 'dl', 'CI8', 32, 64, 1, 't/4/19 @0x136C0'], // also debug 0x1204, ects 0x1199
  [0x11EC, 'ects', 0x11A9, 'dl', 'CI4', 64, 64, 1, 't/5/21 @0x2A78'],
  [0x11ED, 'ects', 0x11AA, 'dl', 'CI4', 64, 64, 1, 't/5/21 @0x2AB0'],
  [0x11EE, 'ects', 0x11AB, 'dl', 'CI4', 64, 64, 1, 't/5/21 @0x2D10'],
  [0x11EF, 'ects', 0x11AC, 'dl', 'CI8', 32, 64, 1, 't/5/21 @0x2D58'],
  [0x1222, 'ects', 0x0CB0, 'table', 'RGBA32', 32, 32, 1, 'TextureDesc frame list @.data+0xF2B0 (0x80078240)'],
  [0x12C6, 'ects', 0x128B, 'dl', 'CI4', 32, 64, 5, 't/2/9 @0x13A8'],
  [0x1BE6, 'ects', 0x1BA6, 'dl', 'CI8', 64, 32, 1, 't/5/6 @0x17AD0'],
  [0x1C0B, 'ects', 0x1BCB, 'dl', 'CI4', 64, 64, 1, 't/10/134 @0x9E0'],
  [0x1C69, 'ects', 0x1C35, 'dl', 'CI4', 64, 64, 1, 't/5/21 @0x3248'],
  [0x1DEB, 'debug', 0x1E1B, 'dl', 'CI8', 32, 64, 1, 't/4/52 @0x1ABC8'], // also ects 0x2086
  [0x1DEE, 'ects', 0x2089, 'dl', 'CI8', 64, 32, 1, 't/10/257 @0x13E0'],
  [0x1DF1, 'ects', 0x208C, 'dl', 'CI8', 64, 32, 1, 't/10/257 @0x14D8'],
];

/** Guessed US textures with byte-identical twins that are left out, and why. */
export const TWINS_DROPPED: [number, string][] = [
  [0x06CD, "the twin's own uses disagree (ects 0x069C: CI8 16x16 (1 use, dl) vs CI8 32x8 (1 use, dl))"],
  [0x06CE, "the twin's own uses disagree (ects 0x069D: CI8 16x16 (1 use, dl) vs CI8 32x8 (1 use, dl))"],
  [0x06D3, "the twin's own uses disagree (ects 0x06A2: CI8 64x32 (1 use, dl) vs CI8 32x64 (1 use, dl))"],
  [0x0755, "the twin's own uses disagree (ects 0x0723: CI8 16x32 (1 use, dl) vs CI8 64x8 (1 use, dl))"],
  [0x0A7F, "the twin's own uses disagree (ects 0x0A3E: CI8 32x80 (height from the size, dl) vs RGBA16 32x32 (does not fit, dl))"],
  [0x0DDA, "the twin's own uses disagree (debug 0x0DFC: CI8 32x64 (2 uses, dl) vs CI8 64x32 (1 use, dl))"],
  [0x0DDB, "the twin's own uses disagree (debug 0x0DFD: CI8 32x64 (2 uses, dl) vs CI8 64x32 (1 use, dl))"],
  [0x0DDC, "the twin's own uses disagree (debug 0x0DFE: CI8 32x64 (2 uses, dl) vs CI8 64x32 (1 use, dl))"],
  [0x0DDD, "the twin's own uses disagree (debug 0x0DFF: CI8 32x64 (2 uses, dl) vs CI8 64x32 (1 use, dl))"],
  [0x0DDE, "the twin's own uses disagree (debug 0x0E00: CI8 32x64 (2 uses, dl) vs CI8 64x32 (1 use, dl))"],
];

/**
 * Near twins: a file whose palette and size equal those of a texture the US game loads, and whose texels differ in
 * only `differ` bytes. Read like that texture only after the interleave test agrees on its width (dxt = 0 block
 * loads store odd rows word-swapped: at the right row length undoing the swap makes the image smoother, at a
 * wrong one it often does not). `failsAt` is the transposed width, where the test fails.
 * test/texture-evidence-twins.test.ts runs the test on the file and on its controls. Kind 'structure'.
 */
export const NEAR_TWINS: { id: number; twin: number; kind: EvidenceKind; format: string; w: number; h: number; differ: number; failsAt: number; src: string }[] = [
  { id: 0x047d, twin: 0x0481, kind: 'dl', format: 'CI8', w: 32, h: 64, differ: 2, failsAt: 64, src: 't/4/10 @0xC010' },
];

export const twins: EvidenceModule = {
  key: 'twins',
  readings(ctx) {
    const v = ctx.ex.version.id;
    if (!isCensusVersion(v)) return [];
    const here = (id: number) => censusId(v, id);
    const out: Reading[] = [];
    const bytes = (id: number) => {
      try {
        return ctx.ex.unpacked(`tex/${id}`);
      } catch {
        return undefined;
      }
    };
    for (const [usId, rom, usTwin, kind, format, w, h, mips, src] of TWINS) {
      const id = here(usId);
      const twin = rom === 'us' ? here(usTwin) : usTwin;
      const size = ctx.sizes.get(id);
      const [fmt, siz] = FORMATS[format];
      if (size === undefined) continue;
      if (rom === 'us') {
        // The same ROM: check the copy is still byte-identical (both files are at hand).
        const a = bytes(id), b = bytes(twin);
        if (!a || !b || a.length !== b.length || !a.every((x, k) => x === b[k])) continue;
      }
      out.push({
        id,
        kind: rom === 'us' ? 'same-bytes' : 'prototype',
        src:
          rom === 'us' && v === 'eu'
            ? `EU tex ${hexId(twin)} (byte-identical; US tex ${hexId(usTwin)}), decided by ${kind}: ${src} (US numbering)`
            : `${ROM_NAMES[rom]} tex ${hexId(twin)} (byte-identical), decided by ${kind}: ${src}${rom === 'us' ? '' : ` (${ROM_NAMES[rom]} numbering)`}`,
        info: { ...ctx.plain(fmt, siz, w, h), mips },
      });
    }
    for (const n of NEAR_TWINS) {
      const id = here(n.id), twin = here(n.twin);
      const a = bytes(id), b = bytes(twin);
      const [fmt, siz] = FORMATS[n.format];
      const pal = siz === 1 ? 0x200 : 0x20;
      if (!a || !b || a.length !== b.length || a.length <= pal) continue;
      let differ = 0;
      for (let k = 0; k < a.length; k++) if (a[k] !== b[k]) differ += k < a.length - pal ? 1 : Infinity;
      if (differ > n.differ) continue;
      out.push({
        id,
        kind: 'structure',
        src: `the palette and all but ${n.differ} texel bytes of ${v === 'us' ? 'US' : 'EU'} tex ${hexId(twin)} (decided by ${n.kind}: ${n.src}${v === 'us' ? '' : ', US numbering'}); the interleave test passes at width ${n.w} and fails at ${n.failsAt}`,
        info: ctx.plain(fmt, siz, n.w, n.h),
      });
    }
    return out;
  },
  // A dropped id has byte-identical copies that a ROM reads in two ways. Whatever another module reads from the
  // file's structure, the game's own uses of these bytes disagree: such a reading is not counted (types.ts).
  doubts(ctx): Doubt[] {
    const v = ctx.ex.version.id;
    if (!isCensusVersion(v)) return [];
    return TWINS_DROPPED.map(([id, why]) => ({ id: censusId(v, id), why: `a byte-identical twin is read in two ways: ${why}` }));
  },
};
