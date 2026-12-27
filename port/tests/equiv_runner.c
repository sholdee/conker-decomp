/*
 * The C side of the equivalence harness (port/tools/equiv/harness.py; ADR 0008). It runs the port's C version of
 * a hand-written routine on the cases that the harness gives, one per line:
 *
 *     NAME FCR31 NWORDS WORD... NREGIONS [TARGET LAYOUT OUT INP HEX]...
 *
 * WORD is an argument word in hex (a float's bits, an N64 address, or one word of a struct by value). TARGET is
 * @ADDRESS (in the N64 RAM window, mapped at 0x80000000 as the port maps it, ADR 0012) or the name of a game
 * global. LAYOUT gives the element sizes (b, h, w, d; "w1,b*" is a word and then bytes): HEX is in N64 byte order,
 * and each element is turned around into host order before the call and back after it. For each case it prints
 * the return value (or -), the MXCSR flags after the call, and the bytes of each OUT region:
 *
 *     RET MXCSR HEX...
 *
 * Before each call it sets the MXCSR as the port does (host_setFloatModes: FTZ and DAZ clear, all exceptions
 * masked), with the rounding mode of FCR31, and clears the flags. With the argument "flush" it sets FTZ and DAZ, as
 * the build option PORT_FLUSH_DENORMALS does (harness.py --flush).
 */
#include <stdio.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include "port/inflate.h"
#include "port/libc.h"
#include "port/mathasm.h"
#include "port/memory.h"
#include "port/rand64.h"
#include "structs.h"
#include "conker/collision.h"
#include "conker/mp3.h"
#include "conker/zone.h"
#include "conker/shadow.h"
#include "conker/actor.h"
#include "conker/effect.h"
#include "conker/sprite.h"
#include "conker/texture.h"
#include "port/host.h"
#include <stdint.h>

/* The game globals that the C versions read and write (the game's own files define them). */
void *gMapTriTables[4], *gMapTriXZBounds[4], *gMapTriYBounds[4];
struct QuadNode *gMapQuadTrees[4];
s32 gMapTriCounts[4], gCurMapTriCount, gCurMap;
MeshTri *gCurMapTris;
struct XZRange *gCurMapTriXZBounds;
struct YRange *gCurMapTriYBounds;
ZoneNode *gCurMapQuadTree;
s32 D_800BE5D0;
s16 gViewCameraZones[4];
f32 gDefaultNear;
extern u8 *D_800BE5D4, *gBitmapCodeTree; /* port/src/asm/propboxquery.c */
u8 gMeshBuilt;
WorldObject *db_Object_array;
s32 gWorldObjectCount;
u8 gDrawBufferIndex;
s16 gParticleModelUseCounts[233];
EffectHeader *gObjectLists[2][OBJ_TYPE_COUNT];
s32 gSpriteTypeFrames[15 * 26];
/* Zero prefix padding here, versus 56 bytes before the texture in the US buffer. */
_Alignas(64) u8 gShadowTexBuffer[0x1040];
s32 gCachedTexture, gCachedTextureFrame, gSpriteTlutMode;
s16 gCachedCombineKey, gCachedPrimA, gCachedRenderModeKey;
f32 gMainCameraAngleSinCos[2];
TextureDesc *gEffectAnimTextures[70];
/* port/src/asm/starfield.c */
RenderView *gViews;
s32 gCurrentView;
void *gSkyData;
TextureDesc D_80090388, D_80090494, D_800904B4, D_8009053C, D_80090600, D_80090634;
TextureDesc D_8009066C, D_80090660, D_80090678, D_80090684, D_800906C4, D_800906F8;
TextureDesc D_80090730, D_8009077C, D_8009078C, D_80090798, D_800907FC, D_8009080C;
void **gObjectBlocks;
u8 *gObjectBlockDelays;
MtxF gObjectIdentityMtxs[2];
Actor movement_obj[26];
u8 gCurrentActorSlot;
u16 gModelTriCounts[187], gModelVertexCounts[187], gModelVtxRunCounts[187];
VtxRun *gModelVtxRuns[187];
VtxTri *gModelTris[187];
extern s32 D_800D3584[]; /* port/src/asm/groundquery.c; gPortSurfSets is in propboxquery.c */
extern u16 gPortSurfSets[];
s32 collision_findPropsInBox(s16 x, s16 z, s32 *groups, u16 group, s32 ix, s32 iz, s32 minY, s32 maxY);
void collision_setCurMap(s32 map);
void collision_transformPropTris(s32 count, u16 *props, s32 temporary);
u32 *gMeshTriMaterials;
f32 gTriPlaneNormalX, gTriPlaneNormalY, gTriPlaneNormalZ, gTriPlaneDist;
f32 gLedgeX, gLedgeZ, gLedgeHeight1, gLedgeHeight2, gLedgeAngle1, gLedgeAngle2;
u16 gActorTouchedObject[25];
f32 gTestBoxHalfWidth, gTestBoxHalfHeight, gTestBoxHalfDepth, gTestBoxHeightRatio, gTestBoxDepthRatio;
f32 gTestBoxWidth, gTestBoxHeight, gTestBoxDepth;
f32 gProbeHeight, gProbeMidHeight;
u8 gWallProbeIsCamera, D_800CBDD3, D_800CBDD4;
s32 *gWorldObjectContacts;
s32 math_triBoxOverlap(Tri3f tri);
/* port/src/asm/bonematrices.c */
extern u8 **gAnimMtxCursorPtr, *gAnimBoneTable;
extern s16 *gAnimChannelTranslations, *gAnimTranslationCursor, *gAnimChannelScales, *gAnimBoneAngles, *gAnimBoneScales,
    *gAnimBoneTranslations;
extern s32 gAnimChannelOffset, gAnimRootMotionCur, gAnimRootMotionAtEnd, gAnimQuatLerpNext, gAnimQuatLerpFrac;

/* The cases compare with the original routines, as a strict replay does (src/asm/propboxquery.c). */
int port_replayActive(void) {
    return 1;
}

/* A C version stops the port here; the case has gone past the routine's contract. */
void port_fatal(const char *fmt, ...) {
    fprintf(stderr, "equiv_runner: port_fatal: %s\n", fmt);
    exit(3);
}

/*
 * The fakes of the C functions that hand-written routines call (port/tools/equiv/callees.py, which has the models
 * that the interpreter runs). A fake takes its result from the case's script at CALLEE_SCRIPT and appends a record
 * of the call to the log at CALLEE_LOG: id, a0 to a3, result. The harness compares the log.
 */
#define CALLEE_SCRIPT ((u32 *)port_hostPtr(0x807E0000u))
#define CALLEE_LOG ((u32 *)port_hostPtr(0x807E1000u))
static u32 calleeCall(u32 id, u32 a0, u32 a1, u32 a2, u32 a3, int consumes) {
    u32 *rec = CALLEE_LOG + 2 + 6 * CALLEE_LOG[0];
    u32 result = 0;
    if (consumes) {
        if (CALLEE_LOG[1] >= CALLEE_SCRIPT[0]) {
            fprintf(stderr, "equiv_runner: the case's script has no result left\n");
            exit(3);
        }
        result = CALLEE_SCRIPT[1 + CALLEE_LOG[1]++];
    }
    rec[0] = id, rec[1] = a0, rec[2] = a1, rec[3] = a2, rec[4] = a3, rec[5] = result;
    CALLEE_LOG[0]++;
    return result;
}
void *allocate_memory(s32 size, s32 tag, s32 align, s32 mode) {
    return port_hostPtr(calleeCall(1, (u32)size, (u32)tag, (u32)align, (u32)mode, 1));
}
void heap_free(void *ptr) {
    calleeCall(2, (u32)(uintptr_t)ptr, 0, 0, 0, 0);
}
/* The game's collision_selectMap (floor.c) calls collision_setCurMap; here it also logs the call. */
void collision_selectMap(s32 map) {
    calleeCall(3, (u32)map, 0, 0, 0, 0);
    collision_setCurMap(map);
}

/* actor_computeSize (game/Actor): the sizes come from the script, two results: the height, then the width in the
   high half and the depth in the low half. Two records. */
void actor_computeSize(Actor *obj, s16 *outHeight, s16 *outWidth, s16 *outDepth) {
    (void)obj;
    u32 h = calleeCall(5, 0, 0, 0, 0, 1); /* no arguments in the record: they are addresses of the caller's frame */
    u32 wd = calleeCall(6, 0, 0, 0, 0, 1);
    *outHeight = (s16)h;
    *outWidth = (s16)(wd >> 16);
    *outDepth = (s16)wd;
}
/* math_setTestBox (game/Math/TriBox/tribox.c), as the game's C does it, and a record with the three bits. */
void math_setTestBox(f32 width, f32 height, f32 depth) {
    u32 bits[3];
    memcpy(&bits[0], &width, 4), memcpy(&bits[1], &height, 4), memcpy(&bits[2], &depth, 4);
    calleeCall(4, bits[0], bits[1], bits[2], 0, 0);
    gTestBoxWidth = width;
    gTestBoxHeight = height;
    gTestBoxDepth = depth;
    gTestBoxHalfWidth = width / 2;
    gTestBoxHalfHeight = height / 2;
    gTestBoxHalfDepth = depth / 2;
    if (width == 0.0f) {
        width = 0.001000000047f;
    }
    gTestBoxHeightRatio = height / width;
    gTestBoxDepthRatio = depth / width;
}
/* The handlers of anim_buildBoneMatrices (aimupdate.c): two results, a slot and a float's bits, which go into row 3,
   column 0 of that slot's matrix unless the slot is 0xFF. Two records: id 10 + k, then id 9 (callees.py). */
extern u8 *gAnimMtxCursor;
static void animHandler(u32 k) {
    u32 slot = calleeCall(10 + k, 0, 0, 0, 0, 1) & 0xFF;
    u32 value = calleeCall(9, 0, 0, 0, 0, 1);
    if (slot != 0xFF) {
        memcpy(gAnimMtxCursor + 64 * slot + 0x30, &value, 4);
    }
}
void func_15036CE8(void) { animHandler(1); }
void aim_updateByType(void) { animHandler(2); }
void func_1503A60C(void) { animHandler(3); }
void aim_widenMouse(void) { animHandler(4); }
void func_1503A7F0(void) { animHandler(5); }

/* scriptinterp.c: the .bss of scriptinterp.s at its N64 addresses, inside the RAM window, so that the addresses that
   the script stack holds (frame pointers, the result register's address) are the same numbers on both sides. */
#if PORT_H == 0x100100000000
#define RAM_SYMBOL "0x1001"
#elif PORT_H == 0
#define RAM_SYMBOL "0x"
#else
#error "RAM_SYMBOL: the hexadecimal digits of this PORT_H above its low 32 bits"
#endif
__asm__(".globl gScriptCmdWordCount\n.set gScriptCmdWordCount, " RAM_SYMBOL "800D3840\n"
        ".globl gScriptPushCount\n.set gScriptPushCount, " RAM_SYMBOL "800D3844\n"
        ".globl gScriptResult\n.set gScriptResult, " RAM_SYMBOL "800D3848\n"
        ".globl D_800D384C\n.set D_800D384C, " RAM_SYMBOL "800D384C\n"
        ".globl gScriptSavedSp\n.set gScriptSavedSp, " RAM_SYMBOL "800D3858\n"
        ".globl gScriptStack\n.set gScriptStack, " RAM_SYMBOL "800D3860\n");
u8 gScriptOperandSlots[40];
u8 gFrameSteps;

/* The command handlers of the four tables (cmdtables.c) and the builtins that always return 1 (swarmcmd.c). Each
   fake logs one record, id 0x100 + 16 * table + class (callees.py, script_handler). A scripted result of
   SCRIPT_EXIT makes the handler call script_exitTask, as script_taskCommand can. */
#define SCRIPT_EXIT 0xE817E817u
void script_exitTask(void);
static s32 scriptHandler(u32 id, u32 nargs, u32 a0, u32 a1, u32 a2) {
    u32 r = calleeCall(id, a0, a1, nargs > 2 ? a2 : 0, 0, 1);
    if (r == SCRIPT_EXIT) {
        script_exitTask();
    }
    return (s32)r;
}
#define START(c) static s32 start##c(u32 a0, u32 a1) { return scriptHandler(0x100 + c, 2, a0, a1, 0); }
#define END(c) static s32 end##c(u32 a0, u32 a1) { return scriptHandler(0x110 + c, 2, a0, a1, 0); }
#define QUERY(c) static s32 query##c(u32 a0, s32 a1, u32 a2) { return scriptHandler(0x120 + c, 3, a0, (u32)a1, a2); }
#define COMMAND(c) static s32 command##c(u32 a0, s32 a1, u32 a2) { return scriptHandler(0x130 + c, 3, a0, (u32)a1, a2); }
START(2) START(7) START(8) START(11) START(14) START(15)
END(2) END(7) END(8) END(14) END(15)
QUERY(1) QUERY(2) QUERY(3) QUERY(4) QUERY(5) QUERY(6) QUERY(7) QUERY(8) QUERY(9) QUERY(10) QUERY(11) QUERY(12)
QUERY(14) QUERY(15)
COMMAND(1) COMMAND(2) COMMAND(3) COMMAND(4) COMMAND(5) COMMAND(6) COMMAND(7) COMMAND(8) COMMAND(9) COMMAND(10)
COMMAND(11) COMMAND(12) COMMAND(14) COMMAND(15)
s32 (*gScriptStartHandlers[15])(u32, u32) = { 0, start2, 0, 0, 0, 0, start7, start8, 0, 0, start11, 0, 0, start14, start15 };
s32 (*gScriptEndHandlers[15])(u32, u32) = { 0, end2, 0, 0, 0, 0, end7, end8, 0, 0, 0, 0, 0, end14, end15 };
s32 (*gScriptQueryHandlers[15])(u32, s32, u32) = { query1, query2, query3, query4, query5, query6, query7, query8, query9,
                                      query10, query11, query12, 0, query14, query15 };
s32 (*gScriptCommandHandlers[15])(u32, s32, u32) = { command1, command2, command3, command4, command5, command6, command7,
                                        command8, command9, command10, command11, command12, 0, command14,
                                        command15 };
s32 script_alwaysTrue0(s32 a0) { calleeCall(0x200, (u32)a0, 0, 0, 0, 0); return 1; }
s32 script_alwaysTrue1(s32 a0) { calleeCall(0x201, (u32)a0, 0, 0, 0, 0); return 1; }
s32 script_alwaysTrue2(s32 a0) { calleeCall(0x202, (u32)a0, 0, 0, 0, 0); return 1; }
s32 script_alwaysTrue13(s32 a0) { calleeCall(0x20D, (u32)a0, 0, 0, 0, 0); return 1; }
/* The fakes that inflate.c calls. */
unsigned port_romSourceOf(const void *p) {
    (void)p;
    return 0xFFFFFFFFu;
}
int port_convertUnpacked(unsigned src, void *data, unsigned size) {
    (void)src, (void)data, (void)size;
    return 0;
}

/* The .bss of culldl.s that gfx_copyLevelDlCulled reads. The program has them in one block with the N64 layout
   (port/tools/genstubs.py); the C reads gFrustumSlopeY as the word after gFrustumSlopeX, as the original does. */
f32 gFrustumSlopeX[2], gCullFarZ;
u8 *gShadowFaceFlags, *gShadowFaceFlagsEnd;
/* The .bss of shadowfaces.s (genstubs.py places it in the game) and the shadow's area (realtimeshadow.c). */
f32 gShadowProjScaleX, gShadowProjScaleY, D_800D3688, D_800D368C;
MeshTri *gShadowFaceTris;
u32 *gShadowFaceBitsEnd;
s32 gShadowAreaMinX, gShadowAreaMaxX, gShadowAreaMinZ, gShadowAreaMaxZ;
s32 D_800DF0E4;

/* The Huffman tables that mp3huffman.s reads (mp3player.c in the game). */
s32 *gMp3HuffTreeRoots;
void *gMp3HuffLookup;

static const struct {
    const char *name;
    void *addr;
    unsigned size;
    int pointer; /* one pointer: its case has the 4-byte N64 word */
} gGlobals[] = {
#define G(x) { #x, &x, sizeof(x), 0 }
#define PG(x) { #x, &x, sizeof(x), 1 } /* a pointer */
    G(gParticleModelUseCounts), G(gObjectLists), G(gSpriteTypeFrames),
    { "D_800DE080", gShadowTexBuffer, 64 * 64, 0 }, /* aligned US shadow texture origin */
    G(gCachedTexture), G(gCachedTextureFrame), G(gSpriteTlutMode), G(gCachedCombineKey), G(gCachedPrimA),
    G(gCachedRenderModeKey), G(gMainCameraAngleSinCos), G(gEffectAnimTextures), G(D_8009053C),
    PG(gViews), G(gCurrentView), PG(gSkyData),
    PG(gMp3HuffTreeRoots), PG(gMp3HuffLookup),
    G(gMapTriTables), G(gMapTriXZBounds), G(gMapTriYBounds), G(gMapQuadTrees), G(gMapTriCounts),
    G(gCurMapTriCount), G(gCurMap), PG(gCurMapTris), PG(gCurMapTriXZBounds), PG(gCurMapTriYBounds),
    PG(gCurMapQuadTree), G(gTriPlaneNormalX), G(gTriPlaneNormalY), G(gTriPlaneNormalZ), G(gTriPlaneDist),
    G(gLedgeX), G(gLedgeZ), G(gLedgeHeight1), G(gLedgeHeight2), G(gLedgeAngle1), G(gLedgeAngle2), G(gActorTouchedObject),
    G(gTestBoxHalfWidth), G(gTestBoxHalfHeight), G(gTestBoxHalfDepth), G(gTestBoxHeightRatio),
    G(gTestBoxDepthRatio), G(gRandomState), G(gMeshBuilt), { "gGroundCandidates", gGroundCandidates, 40 * sizeof(GroundCandidate), 0 },
    { "D_800D3584", D_800D3584, 0x58, 0 }, PG(db_Object_array), G(gWorldObjectCount),
    { "gSurfSetA", gPortSurfSets, 0x50, 0 }, { "gSurfSetB", gPortSurfSets + 40, 0x10, 0 }, G(gDrawBufferIndex),
    PG(gObjectBlocks), PG(gObjectBlockDelays), G(gObjectIdentityMtxs), G(movement_obj), G(gCurrentActorSlot),
    G(gModelVertexCounts), G(gModelVtxRunCounts), G(gModelVtxRuns), G(gModelTriCounts), G(gModelTris), PG(gMeshTriMaterials),
    G(gTestBoxWidth), G(gTestBoxHeight), G(gTestBoxDepth), G(gProbeHeight), G(gProbeMidHeight),
    G(D_800BE5D0), G(gDefaultNear), PG(D_800BE5D4), PG(gBitmapCodeTree), G(gViewCameraZones), G(gWallProbeIsCamera), G(D_800CBDD3), G(D_800CBDD4), PG(gWorldObjectContacts),
    PG(gAnimMtxCursor), PG(gAnimMtxCursorPtr), PG(gAnimBoneTable), G(gAnimChannelOffset), G(gAnimRootMotion),
    G(gAnimRootMotionEnd), G(gAnimRootMotionCur), G(gAnimRootMotionAtEnd), G(gAnimQuatLerpNext), G(gAnimModAngle),
    G(gAnimQuatLerpFrac),
    G(gFrustumSlopeX), G(gCullFarZ), PG(gShadowFaceFlags), PG(gShadowFaceFlagsEnd),
    G(gScriptOperandSlots), G(gFrameSteps),
    G(gShadowProjScaleX), G(gShadowProjScaleY), G(D_800D3688), G(D_800D368C), PG(gShadowFaceTris),
    PG(gShadowFaceBitsEnd), G(D_800DF0E4), G(gShadowAreaMinX), G(gShadowAreaMaxX), G(gShadowAreaMinZ), G(gShadowAreaMaxZ),
#undef PG
#undef G
};

#define RAM_BASE 0x80000000u
#define RAM_SIZE 0x00800000u
#define MAX_WORDS 16
#define MAX_REGIONS 128

/* A float argument from its bits. Not a function that returns f32: on i386 that return goes through the x87
   stack, which quiets a signaling NaN (an x86 signaling NaN is a MIPS quiet one). A union read stays in SSE. */
typedef union {
    u32 w;
    f32 f;
} Bits;
#define F(x) (((Bits){ .w = (x) }).f)
static u32 W(f32 f) {
    u32 w;
    memcpy(&w, &f, 4);
    return w;
}
static void *P(u32 w) {
    return port_hostPtr(w);
}

/* The adapters: the arguments in a[], the result as its bits. */
typedef int (*Adapter)(const u32 *a, u32 *ret); /* returns 1 if there is a result */

/* volatile: the compiler must do each operation at run time, in the MXCSR's mode */
static int fopAdd(const u32 *a, u32 *r) { volatile f32 x = F(a[0]), y = F(a[1]); *r = W(x + y); return 1; }
static int fopSub(const u32 *a, u32 *r) { volatile f32 x = F(a[0]), y = F(a[1]); *r = W(x - y); return 1; }
static int fopMul(const u32 *a, u32 *r) { volatile f32 x = F(a[0]), y = F(a[1]); *r = W(x * y); return 1; }
static int fopDiv(const u32 *a, u32 *r) { volatile f32 x = F(a[0]), y = F(a[1]); *r = W(x / y); return 1; }
static int fopSqrt(const u32 *a, u32 *r) { volatile f32 x = F(a[0]); *r = W(__builtin_sqrtf(x)); return 1; }
static int fopCvtSW(const u32 *a, u32 *r) { volatile s32 x = (s32)a[0]; *r = W((f32)x); return 1; }
static int fopCvtWS(const u32 *a, u32 *r) {
    volatile f32 x = F(a[0]);
    s32 v;
    __asm__ volatile("cvtss2si %1, %0" : "=r"(v) : "x"(x));
    *r = (u32)v;
    return 1;
}
static int fopTruncWS(const u32 *a, u32 *r) {
    volatile f32 x = F(a[0]);
    s32 v;
    __asm__ volatile("cvttss2si %1, %0" : "=r"(v) : "x"(x)); /* a C cast of an out-of-range value is undefined */
    *r = (u32)v;
    return 1;
}

static int aTriBox(const u32 *a, u32 *r) {
    Tri3f t;
    int k;
    for (k = 0; k < 3; k++) {
        t.pts[k].x = F(a[3 * k]);
        t.pts[k].y = F(a[3 * k + 1]);
        t.pts[k].z = F(a[3 * k + 2]);
    }
    *r = (u32)math_triBoxOverlap(t);
    return 1;
}
static int aBzero(const u32 *a, u32 *r) { (void)r; bzero(P(a[0]), (int)a[1]); return 0; }
static int aBcopy(const u32 *a, u32 *r) { (void)r; bcopy(P(a[0]), P(a[1]), (int)a[2]); return 0; }
static int aSetCurMap(const u32 *a, u32 *r) { (void)r; collision_setCurMap((s32)a[0]); return 0; }
static int aFindPropsAt(const u32 *a, u32 *r) {
    *r = (u32)collision_findPropsAt((s16)a[0], (s16)a[1], P(a[2]), (u16)a[3]);
    return 1;
}
static int aFindPropsBelow(const u32 *a, u32 *r) {
    (void)r;
    collision_findPropsBelow((s16)a[0], (s16)a[1], P(a[2]), (s32)a[3]);
    return 0;
}
static int aFindPropsInBox(const u32 *a, u32 *r) {
    *r = (u32)collision_findPropsInBox((s16)a[0], (s16)a[1], P(a[2]), (u16)a[3], (s32)a[4], (s32)a[5], (s32)a[6],
                                       (s32)a[7]);
    return 1;
}
static int aTransformPropTris(const u32 *a, u32 *r) {
    (void)r;
    collision_transformPropTris((s32)a[0], P(a[1]), (s32)a[2]);
    return 0;
}
static int aBuildCodeTree(const u32 *a, u32 *r) {
    (void)r;
    func_150183D0((s32)a[0], (s32)a[1], P(a[2]), P(a[3]));
    return 0;
}
static int aGatherPropGround(const u32 *a, u32 *r) {
    *r = (u32)collision_gatherPropGroundTris((s32)a[0], (s32)a[1], (s32)a[2], P(a[3]));
    return 1;
}
static int aGatherActorGround(const u32 *a, u32 *r) {
    *r = (u32)collision_gatherActorGroundTris((s32)a[0], (s32)a[1]);
    return 1;
}
static int aCameraZoneVisibility(const u32 *a, u32 *r) {
    (void)r;
    collision_applyCameraZoneVisibility((s32)a[0]);
    return 0;
}
static int aCopyLevelDlCulled(const u32 *a, u32 *r) {
    *r = (u32)(uintptr_t)gfx_copyLevelDlCulled(P(a[0]), P(a[1]), P(a[2]), (s32)a[3], (s32)a[4], (s32)a[5]);
    return 1;
}
static int aQuadViewDepth(const u32 *a, u32 *r) {
    *r = (u32)view_getQuadViewDepth(P(a[0]), F(a[1]), F(a[2]), F(a[3]), F(a[4]), F(a[5]), F(a[6]));
    return 1;
}
static int aCylinderInView(const u32 *a, u32 *r) {
    *r = (u32)view_testCylinderInView(P(a[0]), P(a[1]), F(a[2]), F(a[3]), F(a[4]), F(a[5]), F(a[6]), F(a[7]));
    return 1;
}
static int aGatherGround(const u32 *a, u32 *r) {
    *r = (u32)collision_gatherGroundTris((s32)a[0], (s32)a[1]);
    return 1;
}
static int aTriHeightAt(const u32 *a, u32 *r) {
    *r = (u32)collision_getTriHeightAt(F(a[0]), F(a[1]), P(a[2]), P(a[3]), P(a[4]));
    return 1;
}
static int aProjectLevelFaces(const u32 *a, u32 *r) {
    *r = (u32)(uintptr_t)shadow_projectLevelFaces(P(a[0]), P(a[1]), P(a[2]), P(a[3]));
    return 1;
}
static int aProjectPropFaces(const u32 *a, u32 *r) {
    *r = (u32)(uintptr_t)shadow_projectPropFaces(P(a[0]), P(a[1]), P(a[2]), P(a[3]));
    return 1;
}
static int aMp3GetBits(const u32 *a, u32 *r) {
    *r = (u32)mp3_getBits(P(a[0]), P(a[1]), (s32)a[2]);
    return 1;
}
static int aMp3BigValues(const u32 *a, u32 *r) {
    /* The case keeps the two output cursors in consecutive N64 words. */
    u32 *v = P(a[6]), *s = P(a[7]);
    s16 *values = P(*v);
    u8 *signs = P(*s);
    *r = (u32)mp3_decodeBigValues(P(a[0]), P(a[1]), (s32)a[2], (s32)a[3], (s32)a[4], (s32)a[5], &values, &signs);
    *v = (u32)(uintptr_t)values;
    *s = (u32)(uintptr_t)signs;
    return 1;
}
static int aMp3Count1(const u32 *a, u32 *r) {
    u32 *v = P(a[5]), *s = P(a[6]);
    s16 *values = P(*v);
    u8 *signs = P(*s);
    *r = (u32)mp3_decodeCount1(P(a[0]), P(a[1]), (s32)a[2], (s32)a[3], (s32)a[4], &values, &signs);
    *v = (u32)(uintptr_t)values;
    *s = (u32)(uintptr_t)signs;
    return 1;
}
static int aMp3ImdctShort(const u32 *a, u32 *r) {
    (void)r;
    mp3_imdctShort(P(a[0]), (s32)a[1], P(a[2]), P(a[3]));
    return 0;
}
static int aMp3ImdctLong(const u32 *a, u32 *r) {
    (void)r;
    mp3_imdctLong(P(a[0]), (s32)a[1], P(a[2]), P(a[3]), P(a[4]));
    return 0;
}
static u32 triangleAddress(const void *tri);
static int aCastRayWorld(const u32 *a, u32 *r) {
    /* The case places the next output four bytes after this pointer. */
    u32 *slot = P(a[6]);
    MeshTri *tri = slot ? P(*slot) : NULL;
    *r = (u32)collision_castRayWorld(F(a[0]), F(a[1]), F(a[2]), F(a[3]), F(a[4]), F(a[5]), slot ? &tri : NULL, P(a[7]), P(a[8]),
                                     P(a[9]), P(a[10]), P(a[11]), P(a[12]), P(a[13]), F(a[14]));
    if (slot) *slot = triangleAddress(tri);
    return 1;
}
static int aRandom(const u32 *a, u32 *r) { (void)a; *r = math_random(); return 1; }
static int aRandomU8(const u32 *a, u32 *r) { (void)a; *r = math_randomU8(); return 1; }
static int aRandomFloat(const u32 *a, u32 *r) { (void)a; *r = W(math_randomFloat()); return 1; }
static int aSeedRandom(const u32 *a, u32 *r) { (void)r; math_seedRandom((s32)a[0]); return 0; }
static int aDistance3D(const u32 *a, u32 *r) {
    *r = (u32)math_distance3D((s32)a[0], (s32)a[1], (s32)a[2]);
    return 1;
}
static int aDistance2D(const u32 *a, u32 *r) {
    *r = (u32)math_distance2D((s32)a[0], (s32)a[1], (s32)a[2], (s32)a[3]);
    return 1;
}
static int aIdentF(const u32 *a, u32 *r) { (void)r; guMtxIdentF(P(a[0])); return 0; }
static int aF2L(const u32 *a, u32 *r) { (void)r; guMtxF2L(P(a[0]), P(a[1])); return 0; }
static int aFToLInPlace(const u32 *a, u32 *r) { (void)r; math_mtxFToLInPlace(P(a[0]), (s32)a[1]); return 0; }
static int aMtxIdentity(const u32 *a, u32 *r) { (void)r; math_mtxIdentity(P(a[0])); return 0; }
static int aTranslateF(const u32 *a, u32 *r) {
    (void)r;
    math_mtxTranslateF(P(a[0]), F(a[1]), F(a[2]), F(a[3]));
    return 0;
}
static int aTranslate(const u32 *a, u32 *r) {
    (void)r;
    math_mtxTranslate(P(a[0]), F(a[1]), F(a[2]), F(a[3]));
    return 0;
}
static int aBuildBoneMatrices(const u32 *a, u32 *r) {
    (void)r;
    anim_buildBoneMatrices(P(a[0]), P(a[1]), P(a[2]), P(a[3]), (s32)a[4], P(a[5]), P(a[6]), (s32)a[7]);
    return 0;
}
static int aRotScaleF(const u32 *a, u32 *r) {
    (void)r;
    math_mtxRotScaleF(P(a[0]), F(a[1]), F(a[2]), F(a[3]), F(a[4]), F(a[5]), F(a[6]));
    return 0;
}
static int aScaleF(const u32 *a, u32 *r) { (void)r; math_mtxScaleF(P(a[0]), F(a[1]), F(a[2]), F(a[3])); return 0; }
static int aMulF(const u32 *a, u32 *r) { (void)r; math_mtxMulF(P(a[0]), P(a[1]), P(a[2])); return 0; }
static int aTransformPoint(const u32 *a, u32 *r) {
    (void)r;
    math_transformPoint(P(a[0]), F(a[1]), F(a[2]), F(a[3]), P(a[4]), P(a[5]), P(a[6]));
    return 0;
}
static int aTransformPointW(const u32 *a, u32 *r) {
    (void)r;
    math_transformPointW(P(a[0]), F(a[1]), F(a[2]), F(a[3]), P(a[4]), P(a[5]), P(a[6]), P(a[7]));
    return 0;
}
static int aDot3(const u32 *a, u32 *r) { *r = W(math_dot3(P(a[0]), P(a[1]))); return 1; }
static int aLength3(const u32 *a, u32 *r) { *r = W(math_length3(P(a[0]))); return 1; }
static int aCross3(const u32 *a, u32 *r) { (void)r; math_cross3(P(a[0]), P(a[1]), P(a[2])); return 0; }
static int aSin(const u32 *a, u32 *r) { *r = W(math_sin(F(a[0]))); return 1; }
static int aCos(const u32 *a, u32 *r) { *r = W(math_cos(F(a[0]))); return 1; }
/* The actor may be an entry of movement_obj. The case gives its N64 address (movement_obj is at 0x800CC2D0 in the US
   build); here that is the host global, as for every game global in the port (ADR 0012). */
/* libultra's cosf and sinf, as math_mtxRotateRPY calls them: the script gives the result; one record each (ids 7
   and 8) with the bits of the argument. */
float cosf(float x) {
    u32 b, r;
    memcpy(&b, &x, 4);
    r = calleeCall(7, b, 0, 0, 0, 1);
    return F(r);
}

float sinf(float x) {
    u32 b, r;
    memcpy(&b, &x, 4);
    r = calleeCall(8, b, 0, 0, 0, 1);
    return F(r);
}

f32 math_atan2(f32 x, f32 z) { return F(calleeCall(0x315, W(x), W(z), 0, 0, 1)); }

/* Model a load that advances the DL and changes the TLUT. Log all nine arguments, plus the
   cache values at the call, as the original-side model in callees.py does. */
Gfx *sprite_loadDescFrame(Gfx *dl, TextureDesc *desc, s32 frame, SpriteParams *sprite, s32 tmem, s32 tile,
                          s32 sfrac, s32 cm, s32 assetArg) {
    u32 addr = desc == &D_8009053C ? 0x8009053c : (u32)(uintptr_t)desc;
    u32 next = calleeCall(0x310, (u32)(uintptr_t)dl, addr, (u32)frame, (u32)(uintptr_t)sprite, 1);
    calleeCall(0x311, (u32)tmem, (u32)tile, (u32)sfrac, (u32)cm, 0);
    gSpriteTlutMode = (s32)calleeCall(0x312, (u32)assetArg + (offsetof(QuadFx, data) - 0x10),
                                     (u32)gCachedTexture, (u32)gCachedTextureFrame, 0, 1);
    return P(next);
}

f32 math_sinBinAngle(u8 angle) { return F(calleeCall(0x313, angle, 0, 0, 0, 1)); }
f32 math_cosBinAngle(u8 angle) { return F(calleeCall(0x314, angle, 0, 0, 0, 1)); }

static int aWaveVerticesMode1(const u32 *a, u32 *r) {
    (void)r;
    prop_waveVerticesMode1(P(a[0]), (u16)a[1], P(a[2]), P(a[3]), P(a[4]), P(a[5]));
    return 0;
}

static int aWaveVertices(const u32 *a, u32 *r) {
    (void)r;
    prop_waveVertices(P(a[0]), (u16)a[1], P(a[2]), P(a[3]), P(a[4]));
    return 0;
}

static int aWaveVerticesWeighted(const u32 *a, u32 *r) {
    (void)r;
    prop_waveVerticesWeighted(P(a[0]), (u16)a[1], P(a[2]), P(a[3]), P(a[4]), P(a[5]));
    return 0;
}

static int aWaveVerticesMode1Weighted(const u32 *a, u32 *r) {
    (void)r;
    prop_waveVerticesMode1Weighted(P(a[0]), (u16)a[1], P(a[2]), P(a[3]), P(a[4]), P(a[5]), P(a[6]));
    return 0;
}

static int aWaveVerticesMode2Weighted(const u32 *a, u32 *r) {
    (void)r;
    prop_waveVerticesMode2Weighted(P(a[0]), (u16)a[1], P(a[2]), P(a[3]), P(a[4]), P(a[5]), P(a[6]));
    return 0;
}

static int aDrawQuadFx(const u32 *a, u32 *r) {
    /* Keep the vertex data at its N64 address. The display list stores that address, and the
       sprite_loadDescFrame fake above translates the enclosing object's address back for the log. */
    QuadFx *fx = P(a[1] + 0x10 - offsetof(QuadFx, data));
    /* All three aliases of the real frame table use the same relocated descriptor. */
    for (unsigned i = 0; i < sizeof(gEffectAnimTextures) / sizeof(gEffectAnimTextures[0]); i++) {
        if ((u32)(uintptr_t)gEffectAnimTextures[i] == 0x8009053c) {
            gEffectAnimTextures[i] = &D_8009053C;
            D_8009053C.addr = 0x808e6c40; /* D_80090538 in the baseline GNU Release game */
        }
    }
    *r = (u32)(uintptr_t)effect_drawQuadFx(P(a[0]), fx, (s16)a[2]);
    return 1;
}

static int aDrawStarField(const u32 *a, u32 *r) {
    *r = (u32)(uintptr_t)effect_drawStarField(P(a[0]), P(a[1]));
    return 1;
}

static int aToGreyscale(const u32 *a, u32 *r) {
    (void)r;
    colourfb_toGreyscale(P(a[0]), P(a[1]));
    return 0;
}

static int aRotateRPY(const u32 *a, u32 *r) {
    (void)r;
    math_mtxRotateRPY(P(a[0]), F(a[1]), F(a[2]), F(a[3]));
    return 0;
}

static int aRotateRPYF(const u32 *a, u32 *r) {
    (void)r;
    math_mtxRotateRPYF(P(a[0]), F(a[1]), F(a[2]), F(a[3]));
    return 0;
}

static Actor *actorAt(u32 address) {
    u32 offset = address - 0x800CC2D0u;
    return offset < 26 * 0x32C ? &movement_obj[offset / 0x32C] : P(address);
}

static int aResolveMapWalls(const u32 *a, u32 *r) {
    Actor *actor = actorAt(a[3]);
    *r = (u32)collision_resolveMapWalls(F(a[0]), F(a[1]), F(a[2]), actor, (s32)a[4]);
    return 1;
}
static int aUpdateActorHitMesh(const u32 *a, u32 *r) {
    (void)r;
    Actor *actor = actorAt(a[0]);
    collision_updateActorHitMesh(actor);
    return 0;
}
static int aFindLedge(const u32 *a, u32 *r) {
    (void)r;
    Actor *actor = actorAt(a[3]);
    collision_findLedge(F(a[0]), F(a[1]), F(a[2]), actor, (s32)a[4]);
    return 0;
}
static int aSqrtf(const u32 *a, u32 *r) { volatile f32 x = F(a[0]); *r = W(__builtin_sqrtf(x)); return 1; }
static int aRunTask(const u32 *a, u32 *r) { (void)r; script_runTask(P(a[0]), (s32)a[1]); return 0; }
s32 script_callStartHandler(u32 args);
s32 script_builtinRandom(u32 args);
s32 script_builtinFrameSteps(u32 args);
s32 script_builtinCountUp(u32 args);
s32 script_builtinCountDown(u32 args);
s32 script_builtinFixMul(u32 args);
s32 script_builtinFixDiv(u32 args);
static int aCallStart(const u32 *a, u32 *r) { *r = (u32)script_callStartHandler(a[0]); return 1; }
static int aBuiltinRandom(const u32 *a, u32 *r) { *r = (u32)script_builtinRandom(a[0]); return 1; }
static int aBuiltinFrameSteps(const u32 *a, u32 *r) { *r = (u32)script_builtinFrameSteps(a[0]); return 1; }
static int aBuiltinCountUp(const u32 *a, u32 *r) { *r = (u32)script_builtinCountUp(a[0]); return 1; }
static int aBuiltinCountDown(const u32 *a, u32 *r) { *r = (u32)script_builtinCountDown(a[0]); return 1; }
static int aBuiltinFixMul(const u32 *a, u32 *r) { *r = (u32)script_builtinFixMul(a[0]); return 1; }
static int aBuiltinFixDiv(const u32 *a, u32 *r) { *r = (u32)script_builtinFixDiv(a[0]); return 1; }
static int aDecompress(const u32 *a, u32 *r) { *r = (u32)boot_decompress(P(a[0]), P(a[1]), P(a[2])); return 1; }

static const struct {
    const char *name;
    Adapter fn;
} gAdapters[] = {
    { "fop.add", fopAdd }, { "fop.sub", fopSub }, { "fop.mul", fopMul }, { "fop.div", fopDiv },
    { "fop.sqrt", fopSqrt }, { "fop.cvt_s_w", fopCvtSW }, { "fop.cvt_w_s", fopCvtWS }, { "fop.trunc_w_s", fopTruncWS },
    { "math_triBoxOverlap", aTriBox }, { "bzero", aBzero }, { "bcopy", aBcopy },
    { "collision_setCurMap", aSetCurMap }, { "collision_gatherGroundTris", aGatherGround },
    { "collision_getTriHeightAt", aTriHeightAt }, { "view_getQuadViewDepth", aQuadViewDepth },
    { "prop_waveVerticesMode1", aWaveVerticesMode1 },
    { "prop_waveVertices", aWaveVertices }, { "prop_waveVerticesWeighted", aWaveVerticesWeighted },
    { "prop_waveVerticesMode1Weighted", aWaveVerticesMode1Weighted },
    { "prop_waveVerticesMode2Weighted", aWaveVerticesMode2Weighted },
    { "collision_findPropsAt", aFindPropsAt }, { "effect_drawQuadFx", aDrawQuadFx }, { "effect_drawStarField", aDrawStarField },
    { "colourfb_toGreyscale", aToGreyscale },
    { "mp3_getBits", aMp3GetBits }, { "mp3_decodeBigValues", aMp3BigValues }, { "mp3_decodeCount1", aMp3Count1 }, { "mp3_imdctShort", aMp3ImdctShort }, { "mp3_imdctLong", aMp3ImdctLong }, { "shadow_projectLevelFaces", aProjectLevelFaces },
    { "shadow_projectPropFaces", aProjectPropFaces },
    { "collision_findPropsInBox", aFindPropsInBox }, { "collision_applyCameraZoneVisibility", aCameraZoneVisibility }, { "view_testCylinderInView", aCylinderInView }, { "collision_findPropsBelow", aFindPropsBelow }, { "gfx_copyLevelDlCulled", aCopyLevelDlCulled }, { "collision_transformPropTris", aTransformPropTris },
    { "func_150183D0", aBuildCodeTree },
    { "collision_gatherPropGroundTris", aGatherPropGround },
    { "collision_gatherActorGroundTris", aGatherActorGround }, { "collision_castRayWorld", aCastRayWorld }, { "collision_resolveMapWalls", aResolveMapWalls },
    { "collision_findLedge", aFindLedge }, { "collision_updateActorHitMesh", aUpdateActorHitMesh },
    { "math_random", aRandom }, { "math_randomU8", aRandomU8 },
    { "math_randomFloat", aRandomFloat }, { "math_seedRandom", aSeedRandom }, { "math_distance3D", aDistance3D },
    { "math_distance2D", aDistance2D }, { "guMtxIdentF", aIdentF }, { "guMtxF2L", aF2L }, { "math_mtxFToLInPlace", aFToLInPlace }, { "math_mtxRotateRPY", aRotateRPY }, { "math_mtxRotateRPYF", aRotateRPYF },
    { "math_mtxIdentity", aMtxIdentity }, { "math_mtxTranslateF", aTranslateF }, { "math_mtxTranslate", aTranslate }, { "math_mtxRotScaleF", aRotScaleF }, { "anim_buildBoneMatrices", aBuildBoneMatrices }, { "math_mtxScaleF", aScaleF },
    { "math_mtxMulF", aMulF }, { "math_transformPoint", aTransformPoint },
    { "math_transformPointW", aTransformPointW }, { "math_dot3", aDot3 }, { "math_length3", aLength3 },
    { "math_cross3", aCross3 }, { "math_sin", aSin }, { "math_cos", aCos }, { "sqrtf", aSqrtf },
    { "boot_decompress", aDecompress },
    { "script_runTask", aRunTask }, { "script_callStartHandler", aCallStart },
    { "script_builtinRandom", aBuiltinRandom }, { "script_builtinFrameSteps", aBuiltinFrameSteps },
    { "script_builtinCountUp", aBuiltinCountUp }, { "script_builtinCountDown", aBuiltinCountDown },
    { "script_builtinFixMul", aBuiltinFixMul }, { "script_builtinFixDiv", aBuiltinFixDiv },
};

typedef struct {
    unsigned char *host;
    unsigned len;
    char layout[1024]; /* movement_obj: 26 actors of 5 runs each */
    int out;
} Region;

#ifdef PORT_64BIT
#include "equiv_layout.h"
#else
static u32 triangleAddress(const void *tri) { return (u32)(uintptr_t)tri; }
#endif

/* Turns each element of the layout around: N64 order <-> host order (the same operation both ways). */
static void swapLayout(unsigned char *p, unsigned len, const char *layout) {
    unsigned pos = 0;
    const char *s = layout;
    while (*s && pos < len) {
        unsigned size = *s == 'b' ? 1 : *s == 'h' ? 2 : *s == 'w' ? 4 : *s == 'd' ? 8 : 0;
        unsigned count;
        char *end;
        if (!size) {
            fprintf(stderr, "equiv_runner: bad layout %s\n", layout);
            exit(2);
        }
        s++;
        count = *s == '*' || *s == ',' || !*s ? (len - pos) / size : (unsigned)strtoul(s, &end, 10);
        if (*s == '*') {
            s++;
        } else if (*s && *s != ',') {
            s = end;
        }
        if (*s == ',') {
            s++;
        }
        while (count-- && pos + size <= len) {
            unsigned i;
            for (i = 0; i < size / 2; i++) {
                unsigned char t = p[pos + i];
                p[pos + i] = p[pos + size - 1 - i];
                p[pos + size - 1 - i] = t;
            }
            pos += size;
        }
    }
}

static unsigned char *target(const char *t, unsigned len) {
    unsigned k;
    if (t[0] == '@') {
        uintptr_t a = strtoul(t + 1, NULL, 16);
        if (a >= 0xa0000000u && a < 0xa0000000u + RAM_SIZE) {
            a -= 0x20000000u; /* uncached vertex-store region aliases the mapped RDRAM */
        }
        if (a < RAM_BASE || a + len > RAM_BASE + RAM_SIZE) {
            fprintf(stderr, "equiv_runner: region %s is outside the RAM window\n", t);
            exit(2);
        }
        return P((u32)a);
    }
    for (k = 0; k < sizeof(gGlobals) / sizeof(gGlobals[0]); k++) {
        if (strcmp(gGlobals[k].name, t) == 0) {
            if (len > gGlobals[k].size) {
                fprintf(stderr, "equiv_runner: %s is %u bytes, not %u\n", t, gGlobals[k].size, len);
                exit(2);
            }
            return gGlobals[k].addr;
        }
    }
    fprintf(stderr, "equiv_runner: no global %s\n", t);
    exit(2);
}

#if PORT_H
static int isPointerGlobal(const void *host) {
    for (unsigned k = 0; k < sizeof(gGlobals) / sizeof(gGlobals[0]); k++) {
        if (gGlobals[k].addr == host) return gGlobals[k].pointer;
    }
    return 0;
}
#endif

static unsigned gFlush; /* FTZ (bit 15) and DAZ (bit 6), or 0 */

static void setMxcsr(u32 fcr31) {
    static const unsigned rc[4] = { 0u, 3u, 2u, 1u }; /* MIPS RN RZ RP RM -> x86 RC */
    unsigned csr = 0x1F80u | gFlush | (rc[fcr31 & 3] << 13);
    __asm__ volatile("ldmxcsr %0" : : "m"(csr));
}

static unsigned getMxcsr(void) {
    unsigned csr;
    __asm__ volatile("stmxcsr %0" : "=m"(csr));
    return csr;
}

static unsigned hexDigit(char c) {
    return c >= '0' && c <= '9' ? (unsigned)(c - '0') : c >= 'a' && c <= 'f' ? (unsigned)(c - 'a' + 10)
                                                                              : (unsigned)(c - 'A' + 10);
}

/* Not sscanf: glibc's sscanf takes the length of the whole rest of the string at each call, so a region of n bytes
   cost n^2 steps (port/docs/research/hasm-equiv.md, "The cost of the tests"). */
static int fromHex(const char *h, unsigned char *out, unsigned max) {
    unsigned n = 0;
    if (strcmp(h, "-") == 0) {
        return 0;
    }
    while (h[0] && h[1] && n < max) {
        out[n++] = (unsigned char)(hexDigit(h[0]) << 4 | hexDigit(h[1]));
        h += 2;
    }
    return (int)n;
}

int main(int argc, char **argv) {
    static char line[1 << 20];
    static unsigned char buf[1 << 19];
    if (argc > 2 || (argc == 2 && strcmp(argv[1], "flush") != 0)) {
        fprintf(stderr, "usage: equiv_runner [flush] < cases\n");
        return 2;
    }
    gFlush = argc == 2 ? (1u << 15) | (1u << 6) : 0u;
    if (mmap(P(RAM_BASE), RAM_SIZE, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1,
             0) != P(RAM_BASE)) {
        perror("equiv_runner: mmap of the RAM window");
        return 2;
    }
    while (fgets(line, sizeof(line), stdin)) {
        char *tok[3 + MAX_WORDS + 1 + 5 * MAX_REGIONS + 1];
        int ntok = 0, nw, nr, k, i, hasRet;
        u32 a[MAX_WORDS], fcr31, ret = 0;
        unsigned csr;
        Region reg[MAX_REGIONS];
        Adapter fn = NULL;
        char *s = strtok(line, " \n");
        while (s && ntok < (int)(sizeof(tok) / sizeof(tok[0]))) {
            tok[ntok++] = s;
            s = strtok(NULL, " \n");
        }
        if (ntok < 4) {
            continue;
        }
        for (k = 0; k < (int)(sizeof(gAdapters) / sizeof(gAdapters[0])); k++) {
            if (strcmp(gAdapters[k].name, tok[0]) == 0) {
                fn = gAdapters[k].fn;
            }
        }
        if (!fn) {
            fprintf(stderr, "equiv_runner: no adapter %s\n", tok[0]);
            return 2;
        }
        fcr31 = (u32)strtoul(tok[1], NULL, 16);
        nw = atoi(tok[2]);
        for (i = 0; i < nw && i < MAX_WORDS; i++) {
            a[i] = (u32)strtoul(tok[3 + i], NULL, 16);
        }
        nr = atoi(tok[3 + nw]);
        for (k = 0; k < nr && k < MAX_REGIONS; k++) {
            char **t = &tok[4 + nw + 5 * k];
            int len = fromHex(t[4], buf, sizeof(buf));
            reg[k].host = target(t[0], (unsigned)len);
            reg[k].len = (unsigned)len;
            snprintf(reg[k].layout, sizeof(reg[k].layout), "%s", t[1]);
            reg[k].out = atoi(t[2]);
            if (atoi(t[3])) {
                swapLayout(buf, (unsigned)len, t[1]);
                memcpy(reg[k].host, buf, (size_t)len);
#if PORT_H
                if (len == 4 && isPointerGlobal(reg[k].host)) widenPointer(reg[k].host);
#endif
            }
        }
#ifdef PORT_64BIT
        unpackCase(fn, a, reg, nr);
#endif
        setMxcsr(fcr31);
        hasRet = fn(a, &ret);
        csr = getMxcsr();
#ifdef PORT_64BIT
        if (fn == aProjectLevelFaces || fn == aProjectPropFaces) {
            ret = a[1] + (ret - a[1]) / sizeof(ShadowVtx) * 20;
        }
#endif
        if (hasRet) {
            printf("%08x %02x", ret, csr & 0x3Fu);
        } else {
            printf("- %02x", csr & 0x3Fu);
        }
        setMxcsr(0);
#ifdef PORT_64BIT
        packCase(reg, nr);
#endif
        for (k = 0; k < nr; k++) {
            unsigned j;
            if (!reg[k].out) {
                continue;
            }
            memcpy(buf, reg[k].host, reg[k].len);
            swapLayout(buf, reg[k].len, reg[k].layout);
            putchar(' ');
            for (j = 0; j < reg[k].len; j++) {
                printf("%02x", buf[j]);
            }
            if (!reg[k].len) {
                putchar('-');
            }
        }
        putchar('\n');
    }
    return 0;
}
