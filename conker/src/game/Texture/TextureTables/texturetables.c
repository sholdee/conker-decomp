#include <ultra64.h>
#include "version.h"
#include "assetids.h"
#include "conker/texture.h"

/*
 * A data-only unit: the shared texture tables. Its .data lies at 0x80090150..0x80091970, after the
 * padded .data of game/Hud/HudOverlay/hudoverlay and before game/Math/Random/random's; nothing in it is padded but its end.
 * The values are asset ids of textures (and of the frames of animated ones). A TextureDesc whose
 * frame count is above 1, or whose frames are listed, points at a list of such ids in this file.
 * Most of these words are their own objects: the code reads them by their own names (game/Hud/PlayerOverlay/playeroverlay.c
 * loads several of the single ids with separate lui), so only gEffectTextures is a table.
 */

s32 gLevelAssetList4[7] = { ASSET_1134, ASSET_1132, ASSET_1136, ASSET_05C1, ASSET_0721, ASSET_071F, 0x0 };
s32 gLevelAssetList1[6] = { ASSET_0923, ASSET_0924, ASSET_0925, ASSET_0926, ASSET_0BA6, 0x0 };
s32 gLevelAssetList2[16] = { ASSET_0923, ASSET_0924, ASSET_0925, ASSET_0926, ASSET_0BA6, ASSET_125E, ASSET_1260, ASSET_1262, ASSET_1264, ASSET_1266, ASSET_1259, ASSET_125A, ASSET_125B, ASSET_125C, ASSET_125D, 0x0 };
s32 gLevelAssetList3[11] = { ASSET_125E, ASSET_1260, ASSET_1262, ASSET_1264, ASSET_1266, ASSET_1259, ASSET_125A, ASSET_125B, ASSET_125C, ASSET_125D, 0x0 };
static s32 D_800901F0[5] = { ASSET_0909, ASSET_090B, ASSET_090C, ASSET_090D, ASSET_090E };
s32 gTumblingPropTexIds[2][2] = { { ASSET_0692, ASSET_0693 }, { ASSET_0694, ASSET_0695 } };
s32 gCutsceneAttachTexIds[5] = { ASSET_1063, ASSET_1065, ASSET_1064, ASSET_1066, ASSET_1C0C };
s32 gAttachCashLowTexId = ASSET_1C0D;
s32 gAttachCashHighTexId = ASSET_1C0E;
s32 gTexFrameTable0[5] = { ASSET_125E, ASSET_1260, ASSET_1262, ASSET_1264, ASSET_1266 };
s32 gTexFrameTable1[5] = { ASSET_1259, ASSET_125A, ASSET_125B, ASSET_125C, ASSET_125D };
s32 gHudWaterTexIdLow = ASSET_0791;
static s32 D_8009025C[1] = { ASSET_0793 };
s32 gHudWaterTexIdHigh = ASSET_079A;
s32 gHudWaterTexIdMid = ASSET_0796;
static s32 D_80090268[1] = { ASSET_0797 };
s32 gHudWaterSecondTexIdLow = ASSET_0E41;
s32 gHudWaterSecondTexIdHigh = ASSET_0E49;
s32 gBeamFrameTexIds[9] = { ASSET_0CB2, ASSET_0CB3, ASSET_0CB4, ASSET_0CB5, ASSET_0CB6, ASSET_0CB7, ASSET_0CB8, ASSET_0CB9, ASSET_0CBA };
s32 D_80090298[8] = { ASSET_0F59, ASSET_07B0, ASSET_1141, ASSET_113E, ASSET_113F, ASSET_1140, ASSET_0548, ASSET_0547 };
s32 D_800902B8 = ASSET_102D;
s32 gAttachCycleTexIds[3] = { ASSET_0A54, ASSET_0A55, ASSET_0A56 };
s32 gBarTopEdgeTexId = ASSET_07A4;
s32 gBarBottomEdgeTexId = ASSET_07A5;
s32 D_800902D0 = ASSET_0ECF;
s32 D_800902D4 = ASSET_0ED0;
s32 D_800902D8 = ASSET_0730;
s32 D_800902DC = ASSET_014B;
static s32 D_800902E0[1] = { ASSET_014C };
s32 D_800902E4 = ASSET_0154;
s32 D_800902E8 = ASSET_01FA;
s32 D_800902EC = ASSET_0FDD;
static s32 D_800902F0[3] = { ASSET_101C, ASSET_10A1, ASSET_10A0 };
s32 gAttachToggleTexIds[5] = { ASSET_0609, ASSET_060A, ASSET_1C23, ASSET_0CB1, ASSET_0D07 };
s32 D_80090310 = ASSET_03FC;
s32 D_80090314 = ASSET_01A8;
s32 D_80090318 = ASSET_0182;
s32 D_8009031C = ASSET_0127;
s32 D_80090320 = ASSET_0B09;
s32 D_80090324[5] = { ASSET_060B, ASSET_060C, ASSET_060D, ASSET_016C, ASSET_0C7D };
s32 D_80090338[8] = { ASSET_0102, ASSET_0103, ASSET_0104, ASSET_0766, ASSET_0767, ASSET_0768, ASSET_0769, ASSET_076A };
static s32 D_80090358[12] = { ASSET_0CFD, ASSET_0CFE, ASSET_0CFF, ASSET_0D00, ASSET_0D01, ASSET_0D02, ASSET_0CF7, ASSET_0CF8, ASSET_0CF9, ASSET_0CFA, ASSET_0CFB, ASSET_0CFC };
TextureDesc D_80090388 = { (u32)D_80090358, 12, 0, 44, 44, 0, 2 };
static TextureDesc D_80090394 = { ASSET_04B2, 1, 0, 32, 32, 5, 2 };
static TextureDesc D_800903A0 = { ASSET_0619, 1, 0, 32, 32, 0, 2 };
Texture gFlareTexture = { ASSET_0BB5, 64, 64, 4, 1, 0 };
static s32 D_800903B8[1] = { ASSET_050D };
TextureDesc D_800903BC = { (u32)D_800903B8, 1, 0, 32, 16, 0, 2 };
TextureDesc D_800903C8 = { ASSET_0714, 1, 0, 16, 16, 3, 1 };
TextureDesc D_800903D4 = { ASSET_04B2, 1, 0, 32, 32, 5, 2 };
static s32 D_800903E0[5] = { ASSET_0910, ASSET_0911, ASSET_0912, ASSET_0913, ASSET_0914 };
TextureDesc D_800903F4 = { (u32)D_800903E0, 5, 0, 32, 32, 0, 3 };
static s32 D_80090400[5] = { ASSET_0FD3, ASSET_0FD4, ASSET_0FD5, ASSET_0FD6, ASSET_0FD7 };
TextureDesc D_80090414 = { (u32)D_80090400, 5, 0, 32, 32, 0, 3 };
TextureDesc D_80090420 = { ASSET_052F, 1, 0, 16, 16, 3, 1 };
TextureDesc D_8009042C = { ASSET_0B05, 1, 0, 32, 32, 0, 3 };
TextureDesc D_80090438 = { ASSET_0B06, 1, 0, 32, 32, 0, 3 };
TextureDesc D_80090444 = { ASSET_0B07, 1, 0, 32, 32, 0, 3 };
TextureDesc D_80090450 = { ASSET_11FC, 1, 0, 64, 16, 0, 3 };
TextureDesc D_8009045C = { ASSET_11FE, 1, 0, 64, 16, 0, 3 };
TextureDesc D_80090468 = { ASSET_11FD, 1, 0, 64, 16, 0, 3 };
TextureDesc D_80090474 = { ASSET_105D, 1, 0, 16, 64, 0, 3 };
static s32 D_80090480[5] = { ASSET_0B0B, ASSET_0B0C, ASSET_0B0D, ASSET_0B0E, ASSET_0B0F };
TextureDesc D_80090494 = { (u32)D_80090480, 5, 0, 32, 32, 0, 3 };
static s32 D_800904A0[5] = { ASSET_0E4C, ASSET_0E4D, ASSET_0E4E, ASSET_0E4F, ASSET_0E50 };
TextureDesc D_800904B4 = { (u32)D_800904A0, 5, 0, 32, 32, 0, 3 };
TextureDesc D_800904C0 = { ASSET_0B0A, 1, 0, 16, 64, 0, 3 };
TextureDesc D_800904CC = { ASSET_0ABE, 1, 0, 32, 16, 0, 3 };
TextureDesc D_800904D8 = { ASSET_0681, 1, 0, 16, 16, 0, 3 };
TextureDesc D_800904E4 = { ASSET_0A9E, 1, 0, 32, 32, 0, 3 };
TextureDesc D_800904F0 = { ASSET_04AC, 1, 0, 32, 32, 0, 3 };
TextureDesc D_800904FC = { ASSET_1043, 1, 0, 32, 32, 3, 1 };
TextureDesc D_80090508 = { ASSET_1E30, 1, 0, 32, 32, 0, 3 };
TextureDesc D_80090514 = { ASSET_0BA6, 1, 0, 16, 16, 0, 3 };
TextureDesc D_80090520 = { ASSET_1C2B, 1, 0, 16, 16, 0, 3 };
TextureDesc D_8009052C = { ASSET_04BD, 1, 0, 16, 16, 5, 2 };
static s32 D_80090538[1] = { ASSET_0721 };
TextureDesc D_8009053C = { (u32)D_80090538, 1, 0, 32, 32, 3, 1 };
static s32 D_80090548[1] = { ASSET_10B3 };
TextureDesc gPuffQuadTexture = { (u32)D_80090548, 1, 0, 64, 32, 4, 1 };
static s32 gTextBoxTextureIds[1] = { ASSET_1047 };
TextureDesc gTextBoxTexture = { (u32)gTextBoxTextureIds, 1, 0, 64, 64, 3, 1 };
static s32 gTextBubbleTextureIds[1] = { ASSET_1048 };
TextureDesc gTextBubbleTexture = { (u32)gTextBubbleTextureIds, 1, 0, 64, 64, 3, 1 };
static s32 gTextBoxTailTextureIds[1] = { ASSET_1049 };
TextureDesc gTextBoxTailTexture = { (u32)gTextBoxTailTextureIds, 1, 0, 16, 16, 3, 1 };
static s32 gTextBubbleCircleTextureIds[1] = { ASSET_104A };
TextureDesc gTextBubbleCircleTexture = { (u32)gTextBubbleCircleTextureIds, 1, 0, 16, 16, 3, 1 };
static s32 gTextBoxAltTailTextureIds[1] = { ASSET_04B4 };
TextureDesc gTextBoxAltTailTexture = { (u32)gTextBoxAltTailTextureIds, 1, 0, 16, 32, 3, 1 };
TextureDesc D_800905A8 = { ASSET_0F85, 1, 0, 16, 16, 0, 3 };
TextureDesc D_800905B4 = { ASSET_103E, 1, 0, 16, 16, 0, 3 };
TextureDesc D_800905C0 = { ASSET_1C62, 1, 0, 16, 16, 0, 3 };
TextureDesc D_800905CC = { ASSET_0D0C, 1, 0, 16, 16, 0, 3 };
TextureDesc D_800905D8 = { ASSET_0FDE, 1, 0, 16, 16, 0, 3 };
TextureDesc D_800905E4 = { ASSET_0F81, 1, 0, 16, 16, 0, 3 };
TextureDesc D_800905F0 = { ASSET_03F4, 1, 0, 64, 64, 3, 1 };
static s32 D_800905FC[1] = { ASSET_0619 };
TextureDesc D_80090600 = { (u32)D_800905FC, 1, 0, 32, 32, 0, 2 };
static s32 D_8009060C[2] = { ASSET_0BAE, ASSET_0BAC };
TextureDesc gDebrisTexture = { (u32)D_8009060C, 2, 0, 32, 44, 2, 1 };
static s32 D_80090620[5] = { ASSET_1090, ASSET_1091, ASSET_1092, ASSET_1093, ASSET_1094 };
TextureDesc D_80090634 = { (u32)D_80090620, 5, 0, 16, 16, 0, 2 };
static s32 D_80090640[2] = { ASSET_03B4, ASSET_03B3 };
static s32 D_80090648[2] = { ASSET_03AC, ASSET_03AB };
static s32 D_80090650[2] = { ASSET_03B2, ASSET_03B1 };
static s32 D_80090658[2] = { ASSET_03AE, ASSET_03AD };
TextureDesc D_80090660 = { (u32)D_80090648, 2, 0, 32, 32, 2, 0 };
TextureDesc D_8009066C = { (u32)D_80090640, 2, 0, 32, 32, 2, 0 };
TextureDesc D_80090678 = { (u32)D_80090650, 2, 0, 32, 32, 2, 0 };
TextureDesc D_80090684 = { (u32)D_80090658, 2, 0, 32, 32, 2, 0 };
TextureDesc D_80090690 = { ASSET_1C28, 1, 0, 16, 64, 0, 3 };
static s32 D_8009069C[10] = { ASSET_0E5E, ASSET_0E64, ASSET_0E65, ASSET_0E66, ASSET_0E67, ASSET_0E5F, ASSET_0E60, ASSET_0E61, ASSET_0E62, ASSET_0E63 };
TextureDesc D_800906C4 = { (u32)D_8009069C, 10, 0, 16, 16, 4, 1 };
static s32 D_800906D0[10] = { ASSET_0ED9, ASSET_0EDF, ASSET_0EE0, ASSET_0EE1, ASSET_0EE2, ASSET_0EDA, ASSET_0EDB, ASSET_0EDC, ASSET_0EDD, ASSET_0EDE };
TextureDesc D_800906F8 = { (u32)D_800906D0, 10, 0, 64, 64, 4, 1 };
TextureDesc D_80090704 = { ASSET_1C03, 1, 0, 32, 32, 0, 3 };
TextureDesc D_80090710 = { ASSET_1C02, 1, 0, 16, 64, 0, 3 };
static s32 D_8009071C[5] = { ASSET_079E, ASSET_079F, ASSET_07A0, ASSET_07A1, ASSET_07A2 };
TextureDesc D_80090730 = { (u32)D_8009071C, 5, 0, 32, 32, 0, 3 };
static s32 D_8009073C[1] = { ASSET_079B };
static s32 D_80090740[1] = { ASSET_079C };
static s32 D_80090744[1] = { ASSET_03FE };
static s32 D_80090748[1] = { ASSET_03FF };
static s32 D_8009074C[1] = { ASSET_0400 };
static s32 D_80090750[1] = { ASSET_0E51 };
static s32 D_80090754[1] = { ASSET_0E52 };
static s32 D_80090758[1] = { ASSET_0E53 };
TextureDesc D_8009075C = { ASSET_0401, 1, 0, 16, 64, 0, 3 };
static s32 D_80090768[5] = { ASSET_0E4C, ASSET_0E4D, ASSET_0E4E, ASSET_0E4F, ASSET_0E50 };
TextureDesc D_8009077C = { (u32)D_80090768, 5, 0, 32, 32, 0, 3 };
static s32 D_80090788[1] = { ASSET_1C27 };
TextureDesc D_8009078C = { (u32)D_80090788, 1, 0, 32, 32, 0, 3 };
TextureDesc D_80090798 = { (u32)D_80090788, 1, 0, 32, 32, 0, 3 };
static s32 D_800907A4[1] = { ASSET_0544 };
static s32 D_800907A8[1] = { ASSET_0545 };
static s32 D_800907AC[5] = { ASSET_102F, ASSET_1030, ASSET_1031, ASSET_1032, ASSET_1033 };
static s32 D_800907C0[11] = { ASSET_1034, ASSET_1035, ASSET_1036, ASSET_1037, ASSET_1038, (u32)D_800907AC, 0x5000020, 0x200003, (u32)D_800907C0, 0x5000020, 0x200003 };
TextureDesc D_800907EC = { ASSET_102E, 1, 0, 16, 64, 0, 3 };
static s32 D_800907F8[1] = { ASSET_103C };
TextureDesc D_800907FC = { (u32)D_800907F8, 1, 0, 32, 32, 4, 1 };
static s32 D_80090808[1] = { ASSET_103D };
TextureDesc D_8009080C = { (u32)D_80090808, 1, 0, 16, 16, 5, 2 };
static s32 D_80090818[1] = { ASSET_0721 };
static s32 D_8009081C[1] = { ASSET_0D93 };
static s32 D_80090820[1] = { ASSET_1C26 };
static s32 D_80090824[1] = { ASSET_1C27 };
static s32 D_80090828[1] = { ASSET_0F80 };
static s32 D_8009082C[1] = { ASSET_0D0C };
static s32 D_80090830[1] = { ASSET_0FDE };
static s32 D_80090834[1] = { ASSET_04A9 };
static s32 D_80090838[1] = { ASSET_0FDB };
static s32 D_8009083C[1] = { ASSET_0E36 };
static s32 D_80090840[1] = { ASSET_04B8 };
static s32 D_80090844[1] = { ASSET_04B9 };
static s32 D_80090848[1] = { ASSET_04BA };
static s32 D_8009084C[1] = { ASSET_04BB };
static s32 D_80090850[1] = { ASSET_04BC };
static s32 D_80090854[1] = { ASSET_04C0 };
static s32 D_80090858[1] = { ASSET_1C03 };
static s32 D_8009085C[1] = { ASSET_0BA6 };
static s32 D_80090860[1] = { ASSET_0721 };
static s32 D_80090864[1] = { ASSET_071F };
static s32 D_80090868[3] = { ASSET_0931, ASSET_0932, ASSET_0933 };
static s32 D_80090874[1] = { ASSET_1042 };
static s32 D_80090878[1] = { ASSET_0753 };
static s32 D_8009087C[1] = { ASSET_0B39 };
static s32 D_80090880[1] = { ASSET_078A };
static s32 D_80090884[1] = { ASSET_1C2B };
static s32 D_80090888[1] = { ASSET_1C2D };
static s32 D_8009088C[1] = { ASSET_04B3 };
static s32 D_80090890[1] = { ASSET_0185 };
static s32 D_80090894[1] = { ASSET_0187 };
static s32 D_80090898[1] = { ASSET_0188 };
static s32 D_8009089C[1] = { ASSET_0189 };
static s32 D_800908A0[1] = { ASSET_018A };
static s32 D_800908A4[1] = { ASSET_0183 };
static s32 D_800908A8[1] = { ASSET_0184 };
static s32 D_800908AC[20] = { ASSET_0ED9, ASSET_0ED9, ASSET_0EDF, ASSET_0EDF, ASSET_0EE0, ASSET_0EE0, ASSET_0EE1, ASSET_0EE1, ASSET_0EE2, ASSET_0EE2, ASSET_0EDA, ASSET_0EDA, ASSET_0EDB, ASSET_0EDB, ASSET_0EDC, ASSET_0EDC, ASSET_0EDD, ASSET_0EDD, ASSET_0EDE, ASSET_0EDE };
static s32 D_800908FC[1] = { ASSET_1C2C };
static s32 D_80090900[1] = { ASSET_0FAE };
static s32 D_80090904[1] = { ASSET_0FAF };
static s32 D_80090908[1] = { ASSET_0FB0 };
static s32 D_8009090C[1] = { ASSET_0FB1 };
static s32 D_80090910[1] = { ASSET_040A };
static s32 D_80090914[1] = { ASSET_0403 };
static s32 D_80090918[1] = { ASSET_0408 };
static s32 D_8009091C[1] = { ASSET_11FE };
static s32 D_80090920[1] = { ASSET_1041 };
static s32 D_80090924[1] = { ASSET_0DC5 };
static s32 D_80090928[1] = { ASSET_0A68 };
static s32 D_8009092C[1] = { ASSET_0A66 };
static s32 D_80090930[1] = { ASSET_0A67 };
static s32 D_80090934[1] = { ASSET_0A63 };
static s32 D_80090938[1] = { ASSET_0A64 };
static s32 D_8009093C[1] = { ASSET_0A65 };
static s32 D_80090940[1] = { ASSET_1272 };
static s32 D_80090944[1] = { ASSET_1271 };
static s32 D_80090948[1] = { ASSET_126F };
static s32 D_8009094C[1] = { ASSET_1270 };
static s32 D_80090950[1] = { ASSET_04E5 };
static s32 D_80090954[1] = { ASSET_06B9 };
static s32 D_80090958[1] = { ASSET_126A };
static s32 D_8009095C[1] = { ASSET_126B };
static s32 D_80090960[1] = { ASSET_126C };
static s32 D_80090964[1] = { ASSET_126D };
static s32 D_80090968[1] = { ASSET_0B30 };
static s32 D_8009096C[1] = { ASSET_0AD0 };
static s32 D_80090970[1] = { ASSET_0E27 };
static s32 D_80090974[1] = { ASSET_0617 };
static s32 D_80090978[1] = { ASSET_0407 };
static s32 D_8009097C[1] = { ASSET_0B97 };
static s32 D_80090980[1] = { ASSET_0542 };
static s32 D_80090984[1] = { ASSET_0543 };
static s32 D_80090988[1] = { ASSET_0A5A };
static s32 D_8009098C[1] = { ASSET_0FEE };
static s32 D_80090990[1] = { ASSET_0FF0 };
static s32 D_80090994[1] = { ASSET_0FF2 };
static s32 D_80090998[1] = { ASSET_0FF3 };
static s32 D_8009099C[1] = { ASSET_0FF4 };
static s32 D_800909A0[1] = { ASSET_03CF };
static s32 D_800909A4[1] = { ASSET_03D0 };
static s32 D_800909A8[1] = { ASSET_0923 };
static s32 D_800909AC[1] = { ASSET_0924 };
static s32 D_800909B0[1] = { ASSET_0925 };
static s32 D_800909B4[1] = { ASSET_0926 };
static s32 D_800909B8[1] = { ASSET_1013 };
static s32 D_800909BC[1] = { ASSET_0D1A };
static s32 D_800909C0[1] = { ASSET_0D1B };
static s32 D_800909C4[5] = { ASSET_102F, ASSET_1030, ASSET_1031, ASSET_1032, ASSET_1033 };
static s32 D_800909D8[5] = { ASSET_1034, ASSET_1035, ASSET_1036, ASSET_1037, ASSET_1038 };
static s32 D_800909EC[1] = { ASSET_011F };
static s32 D_800909F0[1] = { ASSET_0173 };
static s32 D_800909F4[1] = { ASSET_0FD8 };
static s32 D_800909F8[1] = { ASSET_0916 };
static s32 D_800909FC[1] = { ASSET_04C2 };
static s32 D_80090A00[1] = { ASSET_04BF };
static s32 D_80090A04[1] = { ASSET_04C1 };
static s32 D_80090A08[1] = { ASSET_04BE };
static s32 D_80090A0C[3] = { ASSET_01DF, ASSET_01DD, ASSET_01DE };
static s32 D_80090A18[1] = { ASSET_0E4A };
static s32 D_80090A1C[1] = { ASSET_0E4B };
static s32 D_80090A20[1] = { ASSET_0406 };
static s32 D_80090A24[1] = { ASSET_0DD0 };
static s32 D_80090A28[1] = { ASSET_0C80 };
static s32 D_80090A2C[1] = { ASSET_03D1 };
static s32 D_80090A30[1] = { ASSET_03D2 };
static s32 D_80090A34[1] = { ASSET_11D6 };
static s32 D_80090A38[1] = { ASSET_0235 };
static s32 D_80090A3C[1] = { ASSET_1C47 };
static s32 D_80090A40[1] = { ASSET_1C48 };
static s32 D_80090A44[1] = { ASSET_1C49 };
static s32 D_80090A48[1] = { ASSET_1C4A };
static s32 D_80090A4C[1] = { ASSET_0C82 };
static s32 D_80090A50[1] = { ASSET_0DD4 };
static s32 D_80090A54[1] = { ASSET_0B98 };
static s32 D_80090A58[1] = { ASSET_0B99 };
static s32 D_80090A5C[1] = { ASSET_0B9A };
static s32 D_80090A60[1] = { ASSET_0B9B };
static s32 D_80090A64[1] = { ASSET_0BA1 };
static s32 D_80090A68[1] = { ASSET_0BA2 };
static s32 D_80090A6C[1] = { ASSET_0BA3 };
static s32 D_80090A70[1] = { ASSET_0BA4 };
static s32 D_80090A74[1] = { ASSET_1C3D };
static s32 D_80090A78[1] = { ASSET_1C60 };
static s32 D_80090A7C[1] = { ASSET_1BF7 };
static s32 D_80090A80[1] = { ASSET_03B5 };
static s32 D_80090A84[1] = { ASSET_1039 };
static s32 D_80090A88[1] = { ASSET_103A };
static s32 D_80090A8C[1] = { ASSET_103B };
static s32 D_80090A90[1] = { ASSET_1197 };
static s32 D_80090A94[1] = { ASSET_1198 };
static s32 D_80090A98[1] = { ASSET_1127 };
static s32 D_80090A9C[1] = { ASSET_0538 };
static s32 D_80090AA0[1] = { ASSET_0539 };
static s32 D_80090AA4[1] = { ASSET_053A };
static s32 D_80090AA8[1] = { ASSET_053B };
static s32 D_80090AAC[1] = { ASSET_053C };
static s32 D_80090AB0[1] = { ASSET_1C02 };
static s32 D_80090AB4[1] = { ASSET_07A3 };
static s32 D_80090AB8[1] = { ASSET_0401 };
static s32 D_80090ABC[1] = { ASSET_105D };
static s32 D_80090AC0[1] = { ASSET_0E40 };
static s32 D_80090AC4[1] = { ASSET_1C5F };
static s32 D_80090AC8[1] = { ASSET_0D3B };
static s32 D_80090ACC[1] = { ASSET_0B0A };
static s32 D_80090AD0[1] = { ASSET_0FD8 };
static s32 D_80090AD4[1] = { ASSET_0BA7 };
static s32 D_80090AD8[1] = { ASSET_102E };
static s32 D_80090ADC[1] = { ASSET_04AA };
static s32 D_80090AE0[1] = { ASSET_0403 };
static s32 D_80090AE4[1] = { ASSET_053C };
static s32 D_80090AE8[1] = { ASSET_0E34 };
static s32 D_80090AEC[1] = { ASSET_0E35 };
static s32 D_80090AF0[1] = { ASSET_0D0E };
static s32 D_80090AF4[1] = { ASSET_0AFA };
static s32 D_80090AF8[1] = { ASSET_0AFB };
static s32 D_80090AFC[1] = { ASSET_0AFC };
static s32 D_80090B00[1] = { ASSET_0AFD };
static s32 D_80090B04[1] = { ASSET_0549 };
static s32 D_80090B08[1] = { ASSET_0B05 };
static s32 D_80090B0C[1] = { ASSET_0B06 };
static s32 D_80090B10[1] = { ASSET_0B07 };
static s32 D_80090B14[1] = { ASSET_06C5 };
static s32 D_80090B18[1] = { ASSET_10DF };
static s32 D_80090B1C[1] = { ASSET_04FC };
static s32 D_80090B20[1] = { ASSET_04FD };
static s32 D_80090B24[1] = { ASSET_0405 };
static s32 D_80090B28[1] = { ASSET_0E28 };
static s32 D_80090B2C[1] = { ASSET_0506 };
static s32 D_80090B30[1] = { ASSET_0508 };
static s32 D_80090B34[1] = { ASSET_08B2 };
static s32 D_80090B38[1] = { ASSET_0890 };
static s32 D_80090B3C[1] = { ASSET_08AB };
static s32 D_80090B40[1] = { ASSET_08A8 };
static s32 D_80090B44[1] = { ASSET_0882 };
static s32 D_80090B48[1] = { ASSET_0881 };
static s32 D_80090B4C[1] = { ASSET_08A2 };
static s32 D_80090B50[1] = { ASSET_08A1 };
static s32 D_80090B54[1] = { ASSET_0880 };
static s32 D_80090B58[1] = { ASSET_088F };
static s32 D_80090B5C[1] = { ASSET_07F6 };
/* The effect texture table: the `texture` index of the effect descriptors */
TextureDesc gEffectTextures[207] = {
    { (u32)D_80090744, 1, 0, 32, 32, 0, 3 }, /* 0 */
    { (u32)D_80090748, 1, 0, 32, 32, 0, 3 }, /* 1 */
    { (u32)D_8009074C, 1, 0, 32, 32, 0, 3 }, /* 2 */
    { (u32)D_800917E4, 1, 0, 64, 64, 4, 1 }, /* 3 */
    { (u32)D_8009073C, 1, 0, 32, 32, 0, 3 }, /* 4 */
    { (u32)D_80090740, 1, 0, 32, 32, 0, 3 }, /* 5 */
    { (u32)D_800915D0, 1, 0, 32, 32, 0, 3 }, /* 6 */
    { (u32)D_800915D4, 1, 0, 32, 32, 0, 3 }, /* 7 */
    { (u32)D_800907A4, 1, 0, 32, 32, 0, 3 }, /* 8 */
    { (u32)D_800907A8, 1, 0, 32, 32, 0, 3 }, /* 9 */
    { (u32)D_80090828, 1, 0, 16, 16, 0, 3 }, /* 10 */
    { (u32)D_8009082C, 1, 0, 16, 16, 0, 3 }, /* 11 */
    { (u32)D_80090830, 1, 0, 16, 16, 0, 3 }, /* 12 */
    { (u32)D_80090820, 1, 0, 32, 32, 0, 3 }, /* 13 */
    { (u32)D_80090824, 1, 0, 32, 32, 0, 3 }, /* 14 */
    { (u32)D_80091530, 1, 0, 32, 32, 0, 3 }, /* 15 */
    { (u32)D_80091534, 1, 0, 32, 32, 0, 3 }, /* 16 */
    { (u32)D_80091538, 1, 0, 32, 32, 0, 3 }, /* 17 */
    { (u32)D_80090858, 1, 0, 32, 32, 0, 3 }, /* 18 */
    { (u32)D_8009153C, 5, 0, 16, 32, 0, 3 }, /* 19 */
    { (u32)D_80091550, 5, 0, 16, 32, 0, 3 }, /* 20 */
    { (u32)D_800917E8, 1, 0, 64, 64, 4, 1 }, /* 21 */
    { (u32)D_80090818, 1, 0, 32, 32, 3, 1 }, /* 22 */
    { (u32)D_800915BC, 5, 0, 64, 64, 4, 1 }, /* 23 */
    { (u32)D_80090834, 1, 0, 32, 32, 0, 3 }, /* 24 */
    { (u32)D_80090838, 1, 0, 32, 64, 0, 2 }, /* 25 */
    { (u32)D_8009083C, 1, 0, 32, 64, 0, 2 }, /* 26 */
    { (u32)D_80091520, 1, 0, 32, 32, 0, 3 }, /* 27 */
    { (u32)D_80091524, 1, 0, 32, 32, 0, 3 }, /* 28 */
    { (u32)D_80091528, 1, 0, 32, 32, 0, 3 }, /* 29 */
    { (u32)D_8009152C, 1, 0, 32, 32, 0, 3 }, /* 30 */
    { (u32)D_80090B04, 1, 0, 32, 32, 3, 1 }, /* 31 */
    { (u32)D_80090840, 1, 0, 64, 64, 3, 1 }, /* 32 */
    { (u32)D_80090844, 1, 0, 64, 64, 3, 1 }, /* 33 */
    { (u32)D_80090848, 1, 0, 64, 64, 3, 1 }, /* 34 */
    { (u32)D_8009084C, 1, 0, 64, 64, 3, 1 }, /* 35 */
    { (u32)D_80090850, 1, 0, 64, 64, 3, 1 }, /* 36 */
    { (u32)D_8009081C, 1, 0, 16, 16, 0, 3 }, /* 37 */
    { (u32)D_80090854, 1, 0, 16, 16, 5, 2 }, /* 38 */
    { (u32)D_80090880, 1, 0, 32, 32, 0, 3 }, /* 39 */
    { (u32)D_8009085C, 1, 0, 16, 16, 0, 3 }, /* 40 */
    { (u32)D_80090860, 1, 0, 32, 32, 3, 1 }, /* 41 */
    { (u32)D_80090868, 3, 0, 64, 64, 4, 0 }, /* 42 */
    { (u32)D_80090874, 1, 0, 16, 16, 3, 2 }, /* 43 */
    { (u32)D_80090878, 1, 0, 16, 16, 3, 2 }, /* 44 */
    { (u32)D_80090884, 1, 0, 16, 16, 0, 3 }, /* 45 */
    { (u32)D_80090888, 1, 0, 16, 16, 0, 3 }, /* 46 */
    { (u32)D_8009088C, 1, 0, 32, 32, 0, 3 }, /* 47 */
    { (u32)D_80090890, 1, 0, 16, 16, 0, 3 }, /* 48 */
    { (u32)D_80090894, 1, 0, 32, 32, 0, 3 }, /* 49 */
    { (u32)D_80090898, 1, 0, 32, 32, 0, 3 }, /* 50 */
    { (u32)D_8009089C, 1, 0, 32, 32, 0, 3 }, /* 51 */
    { (u32)D_800908A0, 1, 0, 16, 16, 0, 3 }, /* 52 */
    { (u32)D_800908A4, 1, 0, 64, 16, 0, 3 }, /* 53 */
    { (u32)D_800908A8, 1, 0, 16, 16, 0, 3 }, /* 54 */
    { ASSET_0734, 1, 0, 32, 64, 2, 1 }, /* 55 */
    { (u32)D_800908AC, 20, 0, 64, 64, 4, 1 }, /* 56 */
    { (u32)D_800908FC, 1, 0, 32, 16, 3, 2 }, /* 57 */
    { (u32)D_80090900, 1, 0, 32, 32, 0, 3 }, /* 58 */
    { (u32)D_80090904, 1, 0, 32, 32, 0, 3 }, /* 59 */
    { (u32)D_80090908, 1, 0, 16, 16, 0, 3 }, /* 60 */
    { (u32)D_8009090C, 1, 0, 16, 16, 0, 3 }, /* 61 */
    { (u32)D_80090910, 1, 0, 16, 16, 0, 3 }, /* 62 */
    { (u32)D_80090914, 1, 0, 16, 64, 0, 3 }, /* 63 */
    { (u32)D_80090918, 1, 0, 16, 16, 0, 3 }, /* 64 */
    { (u32)D_8009091C, 1, 0, 64, 16, 0, 3 }, /* 65 */
    { (u32)D_80090920, 1, 0, 32, 16, 4, 1 }, /* 66 */
    { (u32)D_80090924, 1, 0, 32, 64, 2, 1 }, /* 67 */
    { (u32)D_80090928, 1, 0, 64, 64, 3, 1 }, /* 68 */
    { (u32)D_8009092C, 1, 0, 64, 64, 3, 1 }, /* 69 */
    { (u32)D_80090930, 1, 0, 64, 64, 3, 1 }, /* 70 */
    { (u32)D_80090930, 1, 0, 64, 64, 3, 1 }, /* 71 */
    { (u32)D_80090934, 1, 0, 64, 64, 3, 1 }, /* 72 */
    { (u32)D_80090938, 1, 0, 64, 64, 3, 1 }, /* 73 */
    { (u32)D_8009093C, 1, 0, 64, 64, 3, 1 }, /* 74 */
    { (u32)D_80090940, 1, 0, 32, 32, 0, 3 }, /* 75 */
    { (u32)D_80090944, 1, 0, 32, 32, 0, 3 }, /* 76 */
    { (u32)D_80090948, 1, 0, 32, 32, 0, 3 }, /* 77 */
    { (u32)D_8009094C, 1, 0, 32, 32, 0, 3 }, /* 78 */
    { (u32)D_80090950, 1, 0, 32, 32, 4, 0 }, /* 79 */
    { (u32)D_80090954, 1, 0, 32, 32, 0, 3 }, /* 80 */
    { (u32)D_80090958, 1, 0, 32, 32, 0, 3 }, /* 81 */
    { (u32)D_8009095C, 1, 0, 32, 32, 0, 3 }, /* 82 */
    { (u32)D_80090960, 1, 0, 32, 32, 0, 3 }, /* 83 */
    { (u32)D_80090964, 1, 0, 32, 32, 0, 3 }, /* 84 */
    { (u32)D_80090968, 1, 0, 32, 32, 0, 3 }, /* 85 */
    { (u32)D_8009096C, 1, 0, 32, 32, 0, 3 }, /* 86 */
    { (u32)D_80090974, 1, 0, 16, 16, 3, 1 }, /* 87 */
    { (u32)D_80090978, 1, 0, 32, 32, 0, 3 }, /* 88 */
    { (u32)D_8009097C, 1, 0, 128, 32, 4, 1 }, /* 89 */
    { (u32)D_80090980, 1, 0, 32, 32, 0, 3 }, /* 90 */
    { (u32)D_80090984, 1, 0, 32, 32, 0, 3 }, /* 91 */
    { (u32)D_80090988, 1, 0, 32, 32, 0, 3 }, /* 92 */
    { (u32)D_8009098C, 1, 0, 64, 64, 4, 1 }, /* 93 */
    { 0x0, 22, 0, 32, 32, 0, 3 }, /* 94 */
    { (u32)D_800909A0, 3, 0, 32, 32, 0, 3 }, /* 95 */
    { (u32)D_800909A8, 3, 0, 32, 32, 0, 3 }, /* 96 */
    { (u32)D_800909AC, 3, 0, 32, 32, 0, 3 }, /* 97 */
    { (u32)D_800909B0, 3, 0, 32, 32, 0, 3 }, /* 98 */
    { (u32)D_800909B4, 3, 0, 32, 32, 0, 3 }, /* 99 */
    { (u32)D_800909B8, 1, 0, 32, 32, 4, 1 }, /* 100 */
    { (u32)D_80090990, 1, 0, 64, 64, 4, 1 }, /* 101 */
    { (u32)D_800909C4, 5, 0, 32, 32, 0, 3 }, /* 102 */
    { (u32)D_800909D8, 5, 0, 32, 32, 0, 3 }, /* 103 */
    { (u32)D_800909EC, 1, 0, 32, 32, 0, 3 }, /* 104 */
    { (u32)D_800909F0, 1, 0, 64, 64, 4, 1 }, /* 105 */
    { (u32)D_800909F4, 1, 0, 16, 64, 0, 3 }, /* 106 */
    { (u32)D_800909F8, 1, 0, 32, 32, 0, 3 }, /* 107 */
    { (u32)D_80090864, 1, 0, 32, 32, 4, 1 }, /* 108 */
    { (u32)D_800909FC, 1, 0, 16, 32, 5, 2 }, /* 109 */
    { (u32)D_80090A00, 1, 0, 16, 32, 5, 2 }, /* 110 */
    { (u32)D_80090A04, 1, 0, 16, 16, 5, 2 }, /* 111 */
    { (u32)D_80090A08, 1, 0, 16, 16, 5, 2 }, /* 112 */
    { (u32)D_800901F0, 5, 0, 16, 32, 0, 3 }, /* 113 */
    { (u32)D_800909BC, 1, 0, 32, 32, 4, 1 }, /* 114 */
    { (u32)D_800909C0, 1, 0, 32, 32, 4, 1 }, /* 115 */
    { (u32)D_80090A0C, 3, 0, 64, 32, 0, 2 }, /* 116 */
    { (u32)D_80090A18, 1, 0, 32, 32, 0, 3 }, /* 117 */
    { (u32)D_80090A1C, 1, 0, 32, 32, 0, 3 }, /* 118 */
    { (u32)D_80090A20, 1, 0, 32, 32, 0, 3 }, /* 119 */
    { (u32)D_8009087C, 1, 0, 256, 1, 4, 1 }, /* 120 */
    { (u32)D_80090A24, 1, 0, 64, 64, 4, 1 }, /* 121 */
    { (u32)D_80090A28, 1, 0, 32, 32, 4, 1 }, /* 122 */
    { (u32)D_80090A2C, 1, 0, 64, 32, 3, 2 }, /* 123 */
    { (u32)D_80090A30, 1, 0, 64, 32, 3, 2 }, /* 124 */
    { (u32)D_80090A34, 1, 0, 16, 16, 0, 3 }, /* 125 */
    { (u32)D_80090A38, 1, 0, 64, 64, 4, 1 }, /* 126 */
    { (u32)D_80090970, 1, 0, 32, 32, 0, 3 }, /* 127 */
    { (u32)D_800909A4, 1, 0, 32, 32, 0, 3 }, /* 128 */
    { (u32)D_80090A3C, 1, 0, 32, 32, 2, 1 }, /* 129 */
    { (u32)D_80090A40, 1, 0, 32, 32, 2, 1 }, /* 130 */
    { (u32)D_80090A44, 1, 0, 32, 32, 2, 1 }, /* 131 */
    { (u32)D_80090A48, 1, 0, 32, 32, 2, 1 }, /* 132 */
    { (u32)D_80090A4C, 1, 0, 32, 32, 0, 3 }, /* 133 */
    { (u32)D_80090A50, 1, 0, 32, 32, 0, 3 }, /* 134 */
    { (u32)D_80090A54, 1, 0, 32, 64, 2, 1 }, /* 135 */
    { (u32)D_80090A58, 1, 0, 32, 64, 2, 1 }, /* 136 */
    { (u32)D_80090A5C, 1, 0, 32, 64, 2, 1 }, /* 137 */
    { (u32)D_80090A60, 1, 0, 32, 64, 2, 1 }, /* 138 */
    { (u32)D_80090A64, 1, 0, 32, 64, 2, 1 }, /* 139 */
    { (u32)D_80090A68, 1, 0, 32, 64, 2, 1 }, /* 140 */
    { (u32)D_80090A6C, 1, 0, 32, 64, 2, 1 }, /* 141 */
    { (u32)D_80090A70, 1, 0, 32, 64, 2, 1 }, /* 142 */
    { (u32)D_80090750, 1, 0, 32, 32, 0, 3 }, /* 143 */
    { (u32)D_80090754, 1, 0, 32, 32, 0, 3 }, /* 144 */
    { (u32)D_80090758, 1, 0, 32, 32, 0, 3 }, /* 145 */
    { (u32)D_80090A74, 1, 0, 64, 16, 0, 3 }, /* 146 */
    { (u32)D_80090A78, 1, 0, 16, 16, 0, 3 }, /* 147 */
    { (u32)D_80090A7C, 1, 0, 32, 4, 0, 3 }, /* 148 */
    { (u32)D_80090A80, 1, 0, 16, 16, 0, 3 }, /* 149 */
    { (u32)D_80090A84, 1, 0, 32, 32, 0, 3 }, /* 150 */
    { (u32)D_80090A88, 1, 0, 32, 32, 0, 3 }, /* 151 */
    { (u32)D_80090A8C, 1, 0, 32, 32, 0, 3 }, /* 152 */
    { (u32)D_80090994, 1, 0, 8, 8, 4, 1 }, /* 153 */
    { (u32)D_80090998, 1, 0, 16, 8, 4, 1 }, /* 154 */
    { (u32)D_8009099C, 1, 0, 8, 16, 4, 1 }, /* 155 */
    { (u32)D_80090A90, 1, 0, 16, 16, 4, 0 }, /* 156 */
    { (u32)D_80090A94, 1, 0, 16, 16, 4, 0 }, /* 157 */
    { (u32)D_80090A98, 1, 0, 16, 16, 4, 1 }, /* 158 */
    { (u32)D_80090A9C, 1, 0, 16, 16, 0, 3 }, /* 159 */
    { (u32)D_80090AA0, 1, 0, 32, 32, 0, 3 }, /* 160 */
    { (u32)D_80090AA4, 1, 0, 32, 32, 0, 3 }, /* 161 */
    { (u32)D_80090AA8, 1, 0, 32, 32, 0, 3 }, /* 162 */
    { (u32)D_80090AAC, 1, 0, 16, 64, 0, 3 }, /* 163 */
    { (u32)D_80090AB0, 1, 0, 16, 64, 0, 3 }, /* 164 */
    { (u32)D_80090AB4, 1, 0, 16, 64, 0, 3 }, /* 165 */
    { (u32)D_80090AB8, 1, 0, 16, 64, 0, 3 }, /* 166 */
    { (u32)D_80090ABC, 1, 0, 16, 64, 0, 3 }, /* 167 */
    { (u32)D_80090AC0, 1, 0, 16, 64, 0, 3 }, /* 168 */
    { (u32)D_80090AC4, 1, 0, 16, 64, 0, 3 }, /* 169 */
    { (u32)D_80090AC8, 1, 0, 16, 64, 0, 3 }, /* 170 */
    { (u32)D_80090ACC, 1, 0, 16, 64, 0, 3 }, /* 171 */
    { (u32)D_80090AD0, 1, 0, 16, 64, 0, 3 }, /* 172 */
    { (u32)D_80090AD4, 1, 0, 16, 64, 0, 3 }, /* 173 */
    { (u32)D_80090AD8, 1, 0, 16, 64, 0, 3 }, /* 174 */
    { (u32)D_80090ADC, 1, 0, 16, 64, 0, 3 }, /* 175 */
    { (u32)D_80090AE0, 1, 0, 16, 64, 0, 3 }, /* 176 */
    { (u32)D_80090AE4, 1, 0, 16, 64, 0, 3 }, /* 177 */
    { (u32)D_80090AE8, 1, 0, 16, 64, 0, 3 }, /* 178 */
    { (u32)D_80090AEC, 1, 0, 16, 16, 0, 3 }, /* 179 */
    { (u32)D_80090AF0, 1, 0, 64, 64, 4, 1 }, /* 180 */
    { (u32)D_80090AF4, 1, 0, 32, 32, 0, 3 }, /* 181 */
    { (u32)D_80090AF8, 1, 0, 32, 32, 0, 3 }, /* 182 */
    { (u32)D_80090AFC, 1, 0, 32, 32, 0, 3 }, /* 183 */
    { (u32)D_80090B00, 1, 0, 32, 32, 0, 3 }, /* 184 */
    { (u32)D_80090B08, 1, 0, 32, 32, 0, 3 }, /* 185 */
    { (u32)D_80090B0C, 1, 0, 32, 32, 0, 3 }, /* 186 */
    { (u32)D_80090B10, 1, 0, 32, 32, 0, 3 }, /* 187 */
    { (u32)D_80090B14, 1, 0, 32, 32, 0, 3 }, /* 188 */
    { (u32)D_80090B18, 1, 0, 16, 16, 0, 3 }, /* 189 */
    { (u32)D_80090B1C, 1, 0, 32, 32, 0, 3 }, /* 190 */
    { (u32)D_80090B20, 1, 0, 32, 32, 0, 3 }, /* 191 */
    { (u32)D_80090B24, 1, 0, 32, 64, 0, 2 }, /* 192 */
    { (u32)D_80090B28, 1, 0, 16, 16, 0, 3 }, /* 193 */
    { (u32)D_80090B2C, 1, 0, 16, 16, 0, 2 }, /* 194 */
    { (u32)D_80090B30, 1, 0, 16, 16, 0, 2 }, /* 195 */
    { (u32)D_80090B34, 1, 0, 32, 32, 0, 3 }, /* 196 */
    { (u32)D_80090B38, 1, 0, 32, 32, 0, 3 }, /* 197 */
    { (u32)D_80090B3C, 1, 0, 32, 32, 0, 3 }, /* 198 */
    { (u32)D_80090B40, 1, 0, 32, 32, 0, 3 }, /* 199 */
    { (u32)D_80090B44, 1, 0, 32, 32, 0, 3 }, /* 200 */
    { (u32)D_80090B48, 1, 0, 32, 32, 0, 3 }, /* 201 */
    { (u32)D_80090B4C, 1, 0, 32, 32, 0, 3 }, /* 202 */
    { (u32)D_80090B50, 1, 0, 32, 32, 0, 3 }, /* 203 */
    { (u32)D_80090B54, 1, 0, 32, 32, 0, 3 }, /* 204 */
    { (u32)D_80090B58, 1, 0, 32, 32, 0, 3 }, /* 205 */
    { (u32)D_80090B5C, 1, 0, 32, 32, 0, 3 }, /* 206 */
};
Texture D_80091514 = { ASSET_1C3D, 64, 16, 0, 3, 1 };
s32 D_80091520[1] = { ASSET_03B6 };
s32 D_80091524[1] = { ASSET_03B7 };
s32 D_80091528[1] = { ASSET_0FD9 };
s32 D_8009152C[1] = { ASSET_0FDA };
s32 D_80091530[1] = { ASSET_1C5C };
s32 D_80091534[1] = { ASSET_1C5D };
s32 D_80091538[1] = { ASSET_1C5E };
s32 D_8009153C[5] = { ASSET_08FF, ASSET_0900, ASSET_0901, ASSET_0902, ASSET_0903 };
s32 D_80091550[5] = { ASSET_0904, ASSET_0905, ASSET_0906, ASSET_0907, ASSET_0908 };
s32 gTrailTexIds[16] = { ASSET_1C02, ASSET_07A3, ASSET_0401, ASSET_105D, ASSET_0E40, ASSET_0186, ASSET_1C5F, ASSET_0D3B, ASSET_0B0A, ASSET_0FD8, ASSET_0BA7, ASSET_102E, ASSET_04AA, ASSET_0403, ASSET_053C, ASSET_0E34 };
Texture gTrailTexture = { 0x0, 16, 64, 0, 3, 1 };
Texture gFlameJetTexture = { ASSET_0916, 32, 32, 0, 3, 1 };
s32 D_800915BC[5] = { ASSET_101E, ASSET_101F, ASSET_1020, ASSET_1021, ASSET_1022 };
s32 D_800915D0[1] = { ASSET_0364 };
s32 D_800915D4[1] = { ASSET_0E11 };
static s32 gTextIconA8TextureIds[1] = { ASSET_0874 };
TextureDesc gTextIconA8Texture = { (u32)gTextIconA8TextureIds, 0, 0, 32, 32, 0, 3 };
static s32 gTextIconA9TextureIds[1] = { ASSET_0878 };
TextureDesc gTextIconA9Texture = { (u32)gTextIconA9TextureIds, 0, 0, 32, 32, 0, 3 };
static s32 gTextIconAETextureIds[1] = { ASSET_1E33 };
TextureDesc gTextIconAETexture = { (u32)gTextIconAETextureIds, 0, 0, 16, 32, 0, 2 };
static s32 gTextIconAFTextureIds[1] = { ASSET_0B7D };
TextureDesc gTextIconAFTexture = { (u32)gTextIconAFTextureIds, 0, 0, 32, 16, 0, 2 };
static s32 gTextIconB0TextureIds[1] = { ASSET_0E54 };
TextureDesc gTextIconB0Texture = { (u32)gTextIconB0TextureIds, 0, 0, 32, 16, 0, 2 };
static s32 gTextIconAATextureIds[1] = { ASSET_0BA9 };
TextureDesc gTextIconAATexture = { (u32)gTextIconAATextureIds, 0, 0, 32, 32, 0, 2 };
static s32 gTextIconABTextureIds[1] = { ASSET_0EA0 };
TextureDesc gTextIconABTexture = { (u32)gTextIconABTextureIds, 0, 0, 32, 32, 0, 2 };
static s32 gTextIconACTextureIds[1] = { ASSET_1257 };
TextureDesc gTextIconACTexture = { (u32)gTextIconACTextureIds, 0, 0, 32, 32, 0, 2 };
static s32 gTextIconADTextureIds[1] = { ASSET_0699 };
TextureDesc gTextIconADTexture = { (u32)gTextIconADTextureIds, 0, 0, 32, 32, 0, 2 };
static s32 gTextIconB1TextureIds[10] = { ASSET_07E7, ASSET_07E8, ASSET_07E9, ASSET_07EA, ASSET_07EB, ASSET_07EC, ASSET_07EB, ASSET_07EA, ASSET_07E9, ASSET_07E8 };
TextureDesc gTextIconB1Texture = { (u32)gTextIconB1TextureIds, 10, 0, 32, 32, 0, 3 };
static s32 gTextIconB2TextureIds[4] = { ASSET_1000, ASSET_1001, ASSET_1002, ASSET_1003 };
TextureDesc gTextIconB2Texture = { (u32)gTextIconB2TextureIds, 3, 0, 16, 16, 0, 2 };
static s32 gTextIconB4TextureIds[4] = { ASSET_108B, ASSET_108C, ASSET_108D, ASSET_108E };
TextureDesc gTextIconB4Texture = { (u32)gTextIconB4TextureIds, 3, 0, 16, 16, 0, 2 };
static s32 gTextIconB3TextureIds[4] = { ASSET_10E0, ASSET_10E1, ASSET_10E2, ASSET_10E3 };
TextureDesc gTextIconB3Texture = { (u32)gTextIconB3TextureIds, 3, 0, 16, 16, 0, 2 };
static s32 gTextIconB5TextureIds[4] = { ASSET_0BFD, ASSET_0BFE, ASSET_0BFF, ASSET_0C00 };
TextureDesc gTextIconB5Texture = { (u32)gTextIconB5TextureIds, 3, 0, 16, 16, 0, 2 };
static s32 gTextIconB6TextureIds[1] = { ASSET_1081 };
TextureDesc gTextIconB6Texture = { (u32)gTextIconB6TextureIds, 1, 0, 16, 16, 0, 2 };
static s32 gTextIconB7TextureIds[1] = { ASSET_0D21 };
TextureDesc gTextIconB7Texture = { (u32)gTextIconB7TextureIds, 1, 0, 16, 16, 0, 2 };
static s32 gTextIconB8TextureIds[1] = { ASSET_0EA2 };
TextureDesc gTextIconB8Texture = { (u32)gTextIconB8TextureIds, 1, 0, 16, 16, 0, 2 };
static s32 gTextIconB9TextureIds[1] = { ASSET_11B7 };
TextureDesc gTextIconB9Texture = { (u32)gTextIconB9TextureIds, 1, 0, 16, 16, 0, 2 };
static s32 gTextIconBATextureIds[1] = { ASSET_0CED };
TextureDesc gTextIconBATexture = { (u32)gTextIconBATextureIds, 1, 0, 32, 16, 0, 2 };
static s32 gTextIconBBTextureIds[2] = { ASSET_067B, ASSET_067C };
TextureDesc gTextIconBBTexture = { (u32)gTextIconBBTextureIds, 2, 0, 16, 16, 0, 2 };
s32 gBlobShadowTextures[3] = { ASSET_11A9, ASSET_1062, ASSET_0443 };
s32 D_8009177C[15] = { ASSET_1C14, ASSET_1C1B, ASSET_1C1C, ASSET_1C1D, ASSET_1C1E, ASSET_1C1F, ASSET_1C20, ASSET_1C21, ASSET_1C22, ASSET_1C15, ASSET_1C16, ASSET_1C17, ASSET_1C18, ASSET_1C19, ASSET_1C1A };
s32 gUvWobbleTexId = ASSET_014C;
static s32 D_800917BC[7] = { ASSET_014D, ASSET_014E, ASSET_014F, ASSET_0150, ASSET_0151, ASSET_0152, ASSET_0153 };
s32 D_800917D8[3] = { ASSET_00FF, ASSET_0100, ASSET_0101 };
s32 D_800917E4[1] = { ASSET_0E20 };
s32 D_800917E8[1] = { ASSET_0E21 };
HudSprite D_800917EC = { (void *)ASSET_06DB, 0x100, 32, 32, 0, 3 };
HudSprite D_800917F8 = { (void *)ASSET_096C, 0x100, 32, 32, 0, 3 };
HudSprite gDemoScreenSprite = { (void *)ASSET_09FE, 0x100, 32, 32, 0, 3 };
HudSprite gDemoScreenPulseSprite = { (void *)ASSET_09F4, 0x100, 32, 32, 4, 1 };
HudSprite D_8009181C = { (void *)ASSET_09CA, 0x100, 32, 32, 0, 3 };
HudSprite D_80091828 = { (void *)ASSET_09B2, 0x100, 32, 32, 4, 1 };
TextureDesc D_80091834 = { ASSET_1101, 1, 0, 32, 32, 0, 3 };
TextureDesc gHudBubbleTexture = { ASSET_04B5, 1, 0, 32, 32, 5, 2 };
TextureDesc D_8009184C = { ASSET_0443, 1, 0, 64, 64, 4, 1 };
TextureDesc D_80091858 = { ASSET_0EBF, 1, 0, 64, 64, 4, 0 };
TextureDesc D_80091864 = { ASSET_04C2, 1, 0, 16, 32, 5, 2 };
TextureDesc D_80091870 = { ASSET_04C1, 1, 0, 16, 16, 5, 2 };
TextureDesc D_8009187C = { ASSET_04C0, 1, 0, 16, 16, 5, 2 };
TextureDesc D_80091888 = { ASSET_04BF, 1, 0, 16, 32, 5, 2 };
TextureDesc D_80091894 = { ASSET_04BE, 1, 0, 16, 16, 5, 2 };
TextureDesc D_800918A0 = { ASSET_04BD, 1, 0, 16, 16, 5, 2 };
TextureDesc D_800918AC = { ASSET_04C4, 1, 0, 16, 16, 5, 2 };
TextureDesc D_800918B8 = { ASSET_04C3, 1, 0, 16, 32, 5, 2 };
TextureDesc D_800918C4 = { ASSET_04C5, 1, 0, 32, 32, 5, 2 };
TextureDesc D_800918D0 = { ASSET_11A9, 1, 0, 64, 64, 4, 1 };
TextureDesc D_800918DC = { ASSET_1154, 1, 0, 64, 64, 3, 1 };
TextureDesc D_800918E8 = { ASSET_1190, 1, 0, 64, 64, 3, 1 };
TextureDesc D_800918F4 = { ASSET_1195, 1, 0, 64, 64, 4, 0 };
TextureDesc D_80091900 = { ASSET_1196, 1, 0, 64, 1, 4, 0 };
TextureDesc D_8009190C = { ASSET_1192, 1, 0, 64, 16, 4, 0 };
TextureDesc D_80091918 = { ASSET_1153, 1, 0, 128, 16, 4, 0 };
TextureDesc D_80091924 = { ASSET_1197, 1, 0, 16, 16, 4, 0 };
TextureDesc D_80091930 = { ASSET_09E2, 1, 0, 32, 64, 0, 2 };
TextureDesc D_8009193C = { ASSET_0A08, 1, 0, 32, 64, 0, 2 };
TextureDesc D_80091948 = { ASSET_0A1A, 1, 0, 32, 64, 0, 2 };
#if VERSION == VERSION_DEBUG
static s32 D_80091954[3] = { 0x0, 0x0, 0x0 }; /* debug's .data ends here, at 0x8006A950: game/Os/ContInit/continit's follows */
#else
static s32 D_80091954[7] = { 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0 };
#endif
