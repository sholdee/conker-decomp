#include "../src/picture/picture_assets.h"
#include "conker/effect.h"
#include "conker/particle.h"
#include "port/host.h"
#include "port/memory.h"
#include <setjmp.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

EffectHeader *gObjectLists[2][OBJ_TYPE_COUNT];
Gfx *gDisplayListBuffers[2];
u8 gDrawBufferIndex;
s32 gDisplayListLimit;

static const struct { Gfx list[7], outside; } iris;
static const struct { Gfx list[3], outside; } quad;
static const Gfx unrelated[2];
static QuadFx objects[2];
static Gfx commands[5];
static int emit;
static const struct { Vtx piece[4], outside; } burstVertices;
static Gfx burstCommands[84];
Gfx *__wrap_effect_drawFadeBurst(Gfx *gfx, FadeBurstEffect *burst, s32 view);
Gfx *__real_effect_drawFadeBurst(Gfx *gfx, FadeBurstEffect *burst, s32 view) {
    (void)burst;
    if (view != 0) return gfx;
    gSPVertex(&gfx[3], burstVertices.piece, 4, 0);
    return gfx + 84;
}

/* The puff quad: its second command loads its 6 private vertices; a call that emits nothing or another count does not
   name them. */
static const struct { Vtx piece[6], outside; } puffVertices;
static const Vtx otherPuffVertices[5];
static Gfx puffCommands[8];
Gfx *__wrap_particle_drawPuffQuad(Gfx *gfx, PuffQuadEffect *obj, s32 view);
Gfx *__real_particle_drawPuffQuad(Gfx *gfx, PuffQuadEffect *obj, s32 view) {
    (void)obj;
    if (view == 1) return gfx;
    if (view == 2) {
        gSPVertex(&gfx[1], otherPuffVertices, 5, 0);
    } else {
        gSPVertex(&gfx[1], puffVertices.piece, 6, 0);
    }
    return gfx + 8;
}

static const struct { Gfx list[9], outside; } spinCommon;
Gfx gSpinDebrisZbSetupDl[4], gSpinDebrisNoZSetupDl[4];
static const struct { Vtx piece[6], outside; } spinVertices;
static struct { Gfx list[6], outside; } spinList;
static Gfx spinCommands[3];
Gfx *__wrap_particle_drawSpinDebris(Gfx *gfx, SpinDebrisParticle *particle, s16 view);
Gfx *__real_particle_drawSpinDebris(Gfx *gfx, SpinDebrisParticle *particle, s16 view) {
    (void)particle;
    if (view == 1) return gfx;
    gSPDisplayList(gfx++, view == 2 ? unrelated : spinList.list);
    return gfx;
}

/* The effect actor lists: the first has the bipyramid's 9 commands and 5 vertices, the second a wrong vertex count. */
static const struct { Vtx piece[5], outside; } actorVertices;
static const Vtx otherVertices[4];
static struct { Gfx list[9], outside; } actorBipyramid;
static struct { Gfx list[7], outside; } actorTetrahedron;
Gfx *gEffectActorDisplayLists[] = { actorBipyramid.list, actorTetrahedron.list, NULL };

/* The actor quad: its private 6-command list ends the list; another 6-command list does not. */
Vtx gActorQuadVtxTemplate[5];
static struct { Gfx list[6], outside; } quadState, otherState;
static Gfx quadCommands[2];
Gfx *__wrap_model_drawActorQuad(Gfx *gfx, s32 index, s32 view);
Gfx *__real_model_drawActorQuad(Gfx *gfx, s32 index, s32 view) {
    if (index != 0) return gfx;
    gSPDisplayList(gfx++, view == 1 ? otherState.list : quadState.list);
    return gfx;
}

/* The multiplayer HUD: in multiplayer, hud_drawOverlay's third command calls the private 4-command list, which ends
   the list. hudEmit selects the output: 0 an overflow (the start is returned), 1 a call of a list that does not end
   with its fourth command, 2 the call of the HUD list. */
u8 gIsMultiplayer;
static struct { Gfx list[4], outside; } hudSetup, otherHud;
static Gfx hudCommands[5];
static int hudEmit;
Gfx *__wrap_hud_drawOverlay(Gfx *gfx);
Gfx *__real_hud_drawOverlay(Gfx *gfx) {
    gSPDisplayList(&gfx[2], hudEmit == 1 ? otherHud.list : hudSetup.list);
    return hudEmit == 0 ? gfx : gfx + 5;
}

/* The eliminated square: its first command calls the private 4-command list. player 1 emits nothing, player 2 calls
   a list that does not end with its fourth command. */
static struct { Gfx list[4], outside; } squareSetup, otherSquare;
static Gfx squareCommands[2];
Gfx *__wrap_actor_drawEliminatedSquare(Gfx *gfx, s32 player);
Gfx *__real_actor_drawEliminatedSquare(Gfx *gfx, s32 player) {
    if (player == 1) return gfx;
    gSPDisplayList(gfx++, player == 2 ? otherSquare.list : squareSetup.list);
    return gfx + 1;
}

/* The ModelFx teardown: a group with ModelFx objects ends them with a call of the private 2-command list after the
   last object's matrix and list calls. The program is linked as the port is, so these lists are linked data above
   8 MiB. modelFxEmit selects the group's output: 0 the call, 1 no call, 2 a call of another list, 3 an overflow, 4 a
   call of an address that is not 8-aligned, 5 a call of a list whose second command is not ENDDL. */
Mtx gIdentityMtx;
static struct { Gfx list[2], outside; } modelFxTeardown, modelFxNoEnd;
static Gfx modelFxOther[2], modelFxModel[1], groupCommands[8];
static Mtx modelFxMatrix;
static EffectHeader modelFxObject;
static int modelFxEmit;
void effect_getDrawGroupTypes(s32 group, s32 *first, s32 *last) {
    *first = group == 0 ? OBJ_TYPE_01 : OBJ_TYPE_11;
    *last = group == 0 ? OBJ_TYPE_11 : OBJ_TYPE_12;
}
Gfx *__wrap_effect_drawObjectGroup(Gfx *gfx, s32 group, s16 view, s32 list);
Gfx *__real_effect_drawObjectGroup(Gfx *gfx, s32 group, s16 view, s32 list) {
    (void)group, (void)view, (void)list;
    gSPMatrix(gfx++, &gIdentityMtx, G_MTX_MODELVIEW | G_MTX_LOAD | G_MTX_NOPUSH);
    gSPMatrix(gfx++, &modelFxMatrix, G_MTX_MODELVIEW | G_MTX_LOAD | G_MTX_NOPUSH);
    gSPDisplayList(gfx++, modelFxModel);
    if (modelFxEmit == 0) gSPDisplayList(gfx++, modelFxTeardown.list);
    if (modelFxEmit == 2) gSPDisplayList(gfx++, modelFxOther);
    if (modelFxEmit == 4) gSPDisplayList(gfx++, (u8 *)modelFxTeardown.list + 4);
    if (modelFxEmit == 5) gSPDisplayList(gfx++, modelFxNoEnd.list);
    if (modelFxEmit == 3) {
        gSPSetGeometryMode(gfx, G_ZBUFFER);
        return gfx;
    }
    gSPSetGeometryMode(gfx++, G_ZBUFFER);
    return gfx;
}

static jmp_buf fatalJump;
static char fatalMessage[200];
void port_fatal(const char *fmt, ...) {
    va_list args;
    va_start(args, fmt);
    vsnprintf(fatalMessage, sizeof fatalMessage, fmt, args);
    va_end(args);
    longjmp(fatalJump, 1);
}

/* 1 if the wrapper stops the run, 0 if it returns the group's end. */
static int drawGroup(s32 group, s32 list, int emit) {
    modelFxEmit = emit;
    fatalMessage[0] = '\0';
    if (setjmp(fatalJump)) return 1;
    static const int commands[] = {5, 4, 5, 3, 5, 5};
    return __wrap_effect_drawObjectGroup(groupCommands, group, 0, list) == groupCommands + commands[emit] ? 0 : -1;
}

Gfx *__wrap_screen_drawIris(Gfx *gfx, s32 view);
Gfx *__wrap_effect_drawQuadFx(Gfx *gfx, QuadFx *fx, s16 view);

Gfx *__real_screen_drawIris(Gfx *gfx, s32 view) {
    if (emit && view == 0) gSPDisplayList(gfx++, iris.list);
    return gfx;
}

Gfx *__real_effect_drawQuadFx(Gfx *gfx, QuadFx *fx, s16 view) {
    return gfx + (view == 1 && fx == &objects[0]);
}

#define CHECK(c) do { if (!(c)) { fprintf(stderr, "line %d: %s\n", __LINE__, #c); return 1; } } while (0)

int main(void) {
    CHECK(__wrap_screen_drawIris(commands, 0) == commands);
    CHECK(port_effectAssetBytes((u32)(uintptr_t)iris.list) == 0);
    emit = 1;
    CHECK(__wrap_screen_drawIris(commands, 0) == commands+1);
    CHECK(port_effectAssetBytes((u32)(uintptr_t)iris.list) == sizeof(iris.list));
    CHECK(port_effectAssetBytes((u32)(uintptr_t)iris.list + sizeof(iris.list)-1) == 1);
    CHECK(port_effectAssetBytes((u32)(uintptr_t)&iris.outside) == 0);

    gDisplayListBuffers[1] = commands;
    gDrawBufferIndex = 1;
    gDisplayListLimit = 5;
    gObjectLists[1][14] = &objects[0].link;
    gSPDisplayList(&commands[0], unrelated);
    gSPClearGeometryMode(&commands[1], G_LIGHTING);
    __wrap_effect_drawQuadFx(commands+2, &objects[1], 1);
    __wrap_effect_drawQuadFx(commands+1, &objects[0], 1);
    CHECK(port_effectAssetBytes((u32)(uintptr_t)unrelated) == 0);
    gSPDisplayList(&commands[0], quad.list);
    CHECK(__wrap_effect_drawQuadFx(commands+2, &objects[0], 1) == commands+3);
    CHECK(port_effectAssetBytes((u32)(uintptr_t)quad.list) == sizeof(quad.list));
    CHECK(port_effectAssetBytes((u32)(uintptr_t)quad.list + sizeof(quad.list)-1) == 1);
    CHECK(port_effectAssetBytes((u32)(uintptr_t)&quad.outside) == 0);
    CHECK(__wrap_effect_drawFadeBurst(burstCommands, NULL, 1) == burstCommands);
    CHECK(port_effectAssetBytes((u32)(uintptr_t)burstVertices.piece) == 0);
    CHECK(__wrap_effect_drawFadeBurst(burstCommands, NULL, 0) == burstCommands + 84);
    CHECK(port_effectAssetBytes((u32)(uintptr_t)burstVertices.piece) == sizeof(burstVertices.piece));
    CHECK(port_effectAssetBytes((u32)(uintptr_t)&burstVertices.outside) == 0);
    CHECK(__wrap_particle_drawPuffQuad(puffCommands, NULL, 1) == puffCommands);
    CHECK(__wrap_particle_drawPuffQuad(puffCommands, NULL, 2) == puffCommands + 8);
    CHECK(port_effectAssetBytes((u32)(uintptr_t)otherPuffVertices) == 0);
    CHECK(port_effectAssetBytes((u32)(uintptr_t)puffVertices.piece) == 0);
    CHECK(__wrap_particle_drawPuffQuad(puffCommands, NULL, 0) == puffCommands + 8);
    CHECK(port_effectAssetBytes((u32)(uintptr_t)puffVertices.piece) == sizeof(puffVertices.piece));
    CHECK(port_effectAssetBytes((u32)(uintptr_t)&puffVertices.piece[5]) == sizeof(Vtx));
    CHECK(port_effectAssetBytes((u32)(uintptr_t)&puffVertices.outside) == 0);

    CHECK(port_effectAssetBytes((u32)(uintptr_t)gSpinDebrisZbSetupDl) == sizeof(gSpinDebrisZbSetupDl));
    CHECK(port_effectAssetBytes((u32)(uintptr_t)&gSpinDebrisNoZSetupDl[3]) == sizeof(Gfx));
    /* The spin debris setups name their private common list in their third command. */
    CHECK(port_effectAssetBytes((u32)(uintptr_t)spinCommon.list) == 0);
    gSPDisplayList(&gSpinDebrisNoZSetupDl[2], spinCommon.list);
    CHECK(port_effectAssetBytes((u32)(uintptr_t)spinCommon.list) == sizeof(spinCommon.list));
    CHECK(port_effectAssetBytes((u32)(uintptr_t)&spinCommon.list[8]) == sizeof(Gfx));
    CHECK(port_effectAssetBytes((u32)(uintptr_t)&spinCommon.outside) == 0);
    /* The draw call's last command calls the private list, which loads the private vertices. */
    gSPVertex(&spinList.list[0], spinVertices.piece, 6, 0);
    CHECK(__wrap_particle_drawSpinDebris(spinCommands, NULL, 1) == spinCommands);
    CHECK(__wrap_particle_drawSpinDebris(spinCommands, NULL, 2) == spinCommands + 1);
    CHECK(port_effectAssetBytes((u32)(uintptr_t)spinList.list) == 0);
    CHECK(port_effectAssetBytes((u32)(uintptr_t)spinVertices.piece) == 0);
    CHECK(__wrap_particle_drawSpinDebris(spinCommands, NULL, 0) == spinCommands + 1);
    CHECK(port_effectAssetBytes((u32)(uintptr_t)spinList.list) == sizeof(spinList.list));
    CHECK(port_effectAssetBytes((u32)(uintptr_t)&spinList.outside) == 0);
    CHECK(port_effectAssetBytes((u32)(uintptr_t)spinVertices.piece) == sizeof(spinVertices.piece));
    CHECK(port_effectAssetBytes((u32)(uintptr_t)&spinVertices.outside) == 0);

    /* The effect actor lists, and the vertices that their second command loads with the expected count. */
    gSPVertex(&actorBipyramid.list[1], actorVertices.piece, 5, 0);
    gSPVertex(&actorTetrahedron.list[1], otherVertices, 3, 0);
    CHECK(port_effectAssetBytes((u32)(uintptr_t)actorBipyramid.list) == sizeof(actorBipyramid.list));
    CHECK(port_effectAssetBytes((u32)(uintptr_t)&actorBipyramid.list[8]) == sizeof(Gfx));
    CHECK(port_effectAssetBytes((u32)(uintptr_t)&actorBipyramid.outside) == 0);
    CHECK(port_effectAssetBytes((u32)(uintptr_t)actorTetrahedron.list) == sizeof(actorTetrahedron.list));
    CHECK(port_effectAssetBytes((u32)(uintptr_t)&actorTetrahedron.outside) == 0);
    CHECK(port_effectAssetBytes((u32)(uintptr_t)actorVertices.piece) == sizeof(actorVertices.piece));
    CHECK(port_effectAssetBytes((u32)(uintptr_t)&actorVertices.piece[4]) == sizeof(Vtx));
    CHECK(port_effectAssetBytes((u32)(uintptr_t)&actorVertices.outside) == 0);
    CHECK(port_effectAssetBytes((u32)(uintptr_t)otherVertices) == 0);

    /* The actor quad's vertices are the global template; its list is known once a quad is drawn. */
    CHECK(port_effectAssetBytes((u32)(uintptr_t)gActorQuadVtxTemplate) == sizeof(gActorQuadVtxTemplate));
    CHECK(port_effectAssetBytes((u32)(uintptr_t)&gActorQuadVtxTemplate[4]) == sizeof(Vtx));
    CHECK(port_effectAssetBytes((u32)(uintptr_t)gActorQuadVtxTemplate + sizeof(gActorQuadVtxTemplate) - 1) == 1);
    gSPEndDisplayList(&quadState.list[5]);
    gSPEndDisplayList(&otherState.list[4]);
    CHECK(__wrap_model_drawActorQuad(quadCommands, 1, 0) == quadCommands);
    CHECK(__wrap_model_drawActorQuad(quadCommands, 0, 1) == quadCommands + 1);
    CHECK(port_effectAssetBytes((u32)(uintptr_t)otherState.list) == 0);
    CHECK(port_effectAssetBytes((u32)(uintptr_t)quadState.list) == 0);
    CHECK(__wrap_model_drawActorQuad(quadCommands, 0, 0) == quadCommands + 1);
    CHECK(port_effectAssetBytes((u32)(uintptr_t)quadState.list) == sizeof(quadState.list));
    CHECK(port_effectAssetBytes((u32)(uintptr_t)&quadState.list[5]) == sizeof(Gfx));
    CHECK(port_effectAssetBytes((u32)(uintptr_t)&quadState.outside) == 0);
    CHECK(port_effectAssetBytes((u32)(uintptr_t)otherState.list) == 0);

    /* The multiplayer HUD list is known after the first multiplayer HUD that is not an overflow. */
    gSPEndDisplayList(&hudSetup.list[3]);
    gSPEndDisplayList(&otherHud.list[2]);
    hudEmit = 2;
    CHECK(__wrap_hud_drawOverlay(hudCommands) == hudCommands + 5);
    CHECK(port_effectAssetBytes((u32)(uintptr_t)hudSetup.list) == 0);
    gIsMultiplayer = 1;
    hudEmit = 0;
    CHECK(__wrap_hud_drawOverlay(hudCommands) == hudCommands);
    CHECK(port_effectAssetBytes((u32)(uintptr_t)hudSetup.list) == 0);
    hudEmit = 1;
    CHECK(__wrap_hud_drawOverlay(hudCommands) == hudCommands + 5);
    CHECK(port_effectAssetBytes((u32)(uintptr_t)otherHud.list) == 0);
    hudEmit = 2;
    CHECK(__wrap_hud_drawOverlay(hudCommands) == hudCommands + 5);
    CHECK(port_effectAssetBytes((u32)(uintptr_t)hudSetup.list) == sizeof(hudSetup.list));
    CHECK(port_effectAssetBytes((u32)(uintptr_t)&hudSetup.list[3]) == sizeof(Gfx));
    CHECK(port_effectAssetBytes((u32)(uintptr_t)&hudSetup.outside) == 0);
    CHECK(port_effectAssetBytes((u32)(uintptr_t)otherHud.list) == 0);

    /* The eliminated square's list is known after the first drawn square. */
    gSPEndDisplayList(&squareSetup.list[3]);
    gSPEndDisplayList(&otherSquare.list[2]);
    CHECK(__wrap_actor_drawEliminatedSquare(squareCommands, 1) == squareCommands);
    CHECK(__wrap_actor_drawEliminatedSquare(squareCommands, 2) == squareCommands + 2);
    CHECK(port_effectAssetBytes((u32)(uintptr_t)otherSquare.list) == 0);
    CHECK(port_effectAssetBytes((u32)(uintptr_t)squareSetup.list) == 0);
    CHECK(__wrap_actor_drawEliminatedSquare(squareCommands, 0) == squareCommands + 2);
    CHECK(port_effectAssetBytes((u32)(uintptr_t)squareSetup.list) == sizeof(squareSetup.list));
    CHECK(port_effectAssetBytes((u32)(uintptr_t)&squareSetup.list[3]) == sizeof(Gfx));
    CHECK(port_effectAssetBytes((u32)(uintptr_t)&squareSetup.outside) == 0);
    CHECK(port_effectAssetBytes((u32)(uintptr_t)otherSquare.list) == 0);

    /* The ModelFx teardown list. */
    CHECK((uintptr_t)modelFxTeardown.list >= PORT_H + 0x80800000u);
    CHECK(port_inWindow(modelFxTeardown.list)); /* a 32-bit word holds its address */
    gSPMatrix(&modelFxTeardown.list[0], &gIdentityMtx, G_MTX_MODELVIEW | G_MTX_LOAD | G_MTX_NOPUSH);
    gSPEndDisplayList(&modelFxTeardown.list[1]);
    gSPMatrix(&modelFxOther[0], &modelFxMatrix, G_MTX_MODELVIEW | G_MTX_LOAD | G_MTX_NOPUSH);
    gSPEndDisplayList(&modelFxOther[1]);
    CHECK((uintptr_t)modelFxNoEnd.list >= PORT_H + 0x80800000u);
    CHECK(port_inWindow(modelFxNoEnd.list));
    gSPMatrix(&modelFxNoEnd.list[0], &gIdentityMtx, G_MTX_MODELVIEW | G_MTX_LOAD | G_MTX_NOPUSH);
    gSPMatrix(&modelFxNoEnd.list[1], &gIdentityMtx, G_MTX_MODELVIEW | G_MTX_LOAD | G_MTX_NOPUSH);
    /* No ModelFx object, or a group without type 16, or an overflow: nothing is checked or named. */
    CHECK(drawGroup(0, 1, 1) == 0);
    gObjectLists[1][OBJ_TYPE_10] = &modelFxObject;
    CHECK(drawGroup(1, 1, 1) == 0);
    CHECK(drawGroup(0, 0, 1) == 0);
    CHECK(drawGroup(0, 1, 3) == 0);
    CHECK(port_effectAssetBytes((u32)(uintptr_t)modelFxTeardown.list) == 0);
    /* ModelFx objects without the call, or with a call of another list: the run stops by name. */
    CHECK(drawGroup(0, 1, 1) == 1);
    CHECK(strstr(fatalMessage, "ModelFx teardown: object group 0, list 1") != NULL);
    CHECK(drawGroup(0, 1, 2) == 1);
    CHECK(port_effectAssetBytes((u32)(uintptr_t)modelFxOther) == 0);
    CHECK(port_effectAssetBytes((u32)(uintptr_t)modelFxTeardown.list) == 0);
    /* A call of an address that is not 8-aligned, or of a list that loads the identity matrix but does not end
       next: the run stops by name, and neither list gets an extent. */
    CHECK(drawGroup(0, 1, 4) == 1);
    CHECK(strstr(fatalMessage, "ModelFx teardown: object group 0, list 1") != NULL);
    CHECK(drawGroup(0, 1, 5) == 1);
    CHECK(strstr(fatalMessage, "ModelFx teardown: object group 0, list 1") != NULL);
    CHECK(port_effectAssetBytes((u32)(uintptr_t)modelFxTeardown.list) == 0);
    CHECK(port_effectAssetBytes((u32)(uintptr_t)modelFxNoEnd.list) == 0);
    /* The call names the list, with its 2 commands. */
    CHECK(drawGroup(0, 1, 0) == 0);
    CHECK(port_effectAssetBytes((u32)(uintptr_t)modelFxTeardown.list) == sizeof(modelFxTeardown.list));
    CHECK(port_effectAssetBytes((u32)(uintptr_t)&modelFxTeardown.list[1]) == sizeof(Gfx));
    CHECK(port_effectAssetBytes((u32)(uintptr_t)&modelFxTeardown.outside) == 0);
    /* Each later group is checked again. */
    CHECK(drawGroup(0, 1, 1) == 1);
    return 0;
}
