#include "picture_assets.h"
#ifdef PORT_WIDE_VIEWS
#include "widescreen_hud.h"
#endif
#ifdef PORT_RT64_FEATURES
#include "play_points.h"
#endif
#include "conker/cutscene.h"
#include "conker/effect.h"
#include "conker/game.h"
#include "conker/model.h"
#include "conker/particle.h"
#include "conker/camera.h"
#include "port/host.h"
#include "port/memory.h"
#include <stdint.h>

static u32 modelFxTeardown, irisSetup, quadSetup, fadeBurstVertices, spinDebrisList, spinDebrisVertices, actorQuadList,
    puffQuadVertices, multiplayerHudSetup, eliminatedSquareSetup;

/* Both spin debris setups (4 commands each) call one private 9-command list as their third command. */
extern Gfx gSpinDebrisZbSetupDl[4], gSpinDebrisNoZSetupDl[4];

Gfx *__real_particle_drawSpinDebris(Gfx *gfx, SpinDebrisParticle *particle, s16 view);
Gfx *__wrap_particle_drawSpinDebris(Gfx *gfx, SpinDebrisParticle *particle, s16 view) {
    static const Gfx call = gsSPDisplayList(0), vertices = gsSPVertex(0, 6, 0);
    Gfx *end = __real_particle_drawSpinDebris(gfx, particle, view);
    /* A drawn particle ends with a call of its private 6-command list, which
       loads the 6 private vertices with its first command. */
    if (!spinDebrisList && end != gfx && end[-1].words.w0 == call.words.w0) {
        const Gfx *list = (const Gfx *)port_hostPtr(end[-1].words.w1);
        if (list && list->words.w0 == vertices.words.w0) {
            spinDebrisList = end[-1].words.w1;
            spinDebrisVertices = list->words.w1;
        }
    }
    return end;
}

static u32 spinDebrisSetupBytes(u32 address) {
    static const Gfx call = gsSPDisplayList(0);
    const Gfx *setups[] = {gSpinDebrisZbSetupDl, gSpinDebrisNoZSetupDl};
    for (unsigned i = 0; i < 2; i++) {
        u32 offset = address - (u32)(uintptr_t)setups[i];
        if (offset < 4 * sizeof(Gfx)) return 4 * sizeof(Gfx) - offset;
        if (setups[i][2].words.w0 != call.words.w0) continue;
        offset = address - setups[i][2].words.w1;
        if (offset < 9 * sizeof(Gfx)) return 9 * sizeof(Gfx) - offset;
    }
    return 0;
}

/* puffquad.c: each of the three quads of a puff loads the 6 private vertices with its second command, after its
   matrix (Windy to Barn Boys task 34,737).
   sizes: Vtx gPuffQuadVerts[6] */
Gfx *__real_particle_drawPuffQuad(Gfx *gfx, PuffQuadEffect *obj, s32 view);
Gfx *__wrap_particle_drawPuffQuad(Gfx *gfx, PuffQuadEffect *obj, s32 view) {
    static const Gfx vertices = gsSPVertex(0, 6, 0);
    Gfx *end = __real_particle_drawPuffQuad(gfx, obj, view);
    if (!puffQuadVertices && end - gfx > 1 && gfx[1].words.w0 == vertices.words.w0) puffQuadVertices = gfx[1].words.w1;
    return end;
}

Gfx *__real_effect_drawFadeBurst(Gfx *gfx, FadeBurstEffect *burst, s32 view);
Gfx *__wrap_effect_drawFadeBurst(Gfx *gfx, FadeBurstEffect *burst, s32 view) {
    static const Gfx vertices = gsSPVertex(0, 4, 0);
    Gfx *end = __real_effect_drawFadeBurst(gfx, burst, view);
    /* An active burst emits 12 pieces, seven commands apiece. Each piece
       loads the same four private vertices after its second matrix command. */
    if (!fadeBurstVertices && end - gfx == 12 * 7 && gfx[3].words.w0 == vertices.words.w0)
        fadeBurstVertices = gfx[3].words.w1;
    return end;
}


Gfx *__real_screen_drawIris(Gfx *gfx, s32 view);
Gfx *__wrap_screen_drawIris(Gfx *gfx, s32 view) {
    static const Gfx call = gsSPDisplayList(0);
    Gfx *end = __real_screen_drawIris(gfx, view);
#ifdef PORT_WIDE_VIEWS
    end = wide_iris(gfx, end, view);
#endif
    /* An active iris always begins by calling its private seven-command list. */
    if (!irisSetup && end != gfx && gfx->words.w0 == call.words.w0)
        irisSetup = gfx->words.w1;
    return end;
}

/* playeroverlay.c: in multiplayer, hud_drawOverlay emits its two projection commands (gSPPerspNormalize, gSPMatrix)
   and then calls hud_drawMultiplayerHud, which always begins with a call of its private 4-command list. That list
   ends the list. The call of hud_drawMultiplayerHud is in its own file, which the link cannot wrap, so the wrap is on
   hud_drawOverlay, which mainloop.c calls (a multiplayer recording, task 1,421). An overflow returns the start.
   sizes: Gfx gMultiplayerHudDl[4] */
Gfx *__real_hud_drawOverlay(Gfx *gfx);
Gfx *__wrap_hud_drawOverlay(Gfx *gfx) {
    static const Gfx call = gsSPDisplayList(0), end = gsSPEndDisplayList();
#ifdef PORT_WIDE_VIEWS
    wide_hudBegin();
#endif
    Gfx *next = __real_hud_drawOverlay(gfx);
#ifdef PORT_WIDE_VIEWS
    wide_hudOverlay(gfx, next);
#endif
    if (!multiplayerHudSetup && gIsMultiplayer && next - gfx > 2 && gfx[2].words.w0 == call.words.w0) {
        const Gfx *list = (const Gfx *)port_hostPtr(gfx[2].words.w1);
        if (list && list[3].words.w0 == end.words.w0) multiplayerHudSetup = gfx[2].words.w1;
    }
    return next;
}

/* killrespawn.c: a drawn eliminated square always begins with a call of its private 4-command list, which ends the
   list. Its early return (the square is gone) comes after that call.
   sizes: Gfx gEliminatedSquareDl[4] */
Gfx *__real_actor_drawEliminatedSquare(Gfx *gfx, s32 player);
Gfx *__wrap_actor_drawEliminatedSquare(Gfx *gfx, s32 player) {
    static const Gfx call = gsSPDisplayList(0), end = gsSPEndDisplayList();
    Gfx *next = __real_actor_drawEliminatedSquare(gfx, player);
#ifdef PORT_WIDE_VIEWS
    wide_hudSquare(gfx, next, player);
#endif
    if (!eliminatedSquareSetup && next != gfx && gfx->words.w0 == call.words.w0) {
        const Gfx *list = (const Gfx *)port_hostPtr(gfx->words.w1);
        if (list && list[3].words.w0 == end.words.w0) eliminatedSquareSetup = gfx->words.w1;
    }
    return next;
}

Gfx *__real_effect_drawQuadFx(Gfx *gfx, QuadFx *fx, s16 view);
Gfx *__wrap_effect_drawQuadFx(Gfx *gfx, QuadFx *fx, s16 view) {
    /* The type-14 group emits its setup call and clears lighting immediately
       before passing this cursor to the draw callback for its first object. */
    static const Gfx call = gsSPDisplayList(0), clear = gsSPClearGeometryMode(G_LIGHTING);
    if (!quadSetup && gDrawBufferIndex < 2 && gDisplayListBuffers[gDrawBufferIndex] &&
        (&fx->link == gObjectLists[0][14] || &fx->link == gObjectLists[1][14])) {
        u32 offset = (u32)(uintptr_t)gfx - (u32)(uintptr_t)gDisplayListBuffers[gDrawBufferIndex];
        if (offset >= 2 * sizeof(Gfx) && gDisplayListLimit >= 2 &&
            offset / sizeof(Gfx) <= (u32)gDisplayListLimit &&
            gfx[-2].words.w0 == call.words.w0 && gfx[-1].words.w0 == clear.words.w0 &&
            gfx[-1].words.w1 == clear.words.w1)
            quadSetup = gfx[-2].words.w1;
    }
    Gfx *end = __real_effect_drawQuadFx(gfx, fx, view);
#ifdef PORT_RT64_FEATURES
    port_pointsQuadFx(fx, gfx, end, view);
#endif
    return end;
}

/* objectlist.c: a group that draws ModelFx objects (type 16) ends them with a call of their private teardown list.
   The call follows the last object's matrix and display list calls. The list loads gIdentityMtx and ends (Bronto to
   Club Solid task 2,136). Only an address in the linked data is read. If a group with ModelFx objects has
   no such call, the run stops, so that a change in the game's output cannot drop the extent without notice. A group
   that overflows the display list ends without its G_ZBUFFER command and drops types: it is not checked.
   sizes: Gfx gModelFxRenderTeardownDl[2] */
extern char _end[];
Gfx *__real_effect_drawObjectGroup(Gfx *gfx, s32 group, s16 view, s32 list);
Gfx *__wrap_effect_drawObjectGroup(Gfx *gfx, s32 group, s16 view, s32 list) {
    static const Gfx call = gsSPDisplayList(0), end = gsSPEndDisplayList(), zbuffer = gsSPSetGeometryMode(G_ZBUFFER),
                     load = gsSPMatrix(0, G_MTX_MODELVIEW | G_MTX_LOAD | G_MTX_NOPUSH);
    s32 first, last;
    Gfx *next = __real_effect_drawObjectGroup(gfx, group, view, list);
    effect_getDrawGroupTypes(group, &first, &last);
    if ((u32)list > 1 || first > OBJ_TYPE_10 || last <= OBJ_TYPE_10 || !gObjectLists[list][OBJ_TYPE_10] ||
        next - gfx < 1 || next[-1].words.w0 != zbuffer.words.w0 || next[-1].words.w1 != zbuffer.words.w1)
        return next;
    for (const Gfx *g = gfx; next - g >= 3; g++) {
        u32 address = g[2].words.w1;
        if (g[0].words.w0 != load.words.w0 || g[1].words.w0 != call.words.w0 || g[2].words.w0 != call.words.w0 ||
            address < PORT_RAM_BASE + PORT_RAM_SIZE || address > (u32)(uintptr_t)_end - 2 * sizeof(Gfx) || (address & 7))
            continue;
        const Gfx *teardown = (const Gfx *)port_hostPtr(address);
        if (teardown[0].words.w0 == load.words.w0 && teardown[0].words.w1 == (u32)(uintptr_t)&gIdentityMtx &&
            teardown[1].words.w0 == end.words.w0) {
            modelFxTeardown = address;
            return next;
        }
    }
    port_fatal("ModelFx teardown: object group %d, list %d draws ModelFx objects without a call of their teardown list",
               (int)group, (int)list);
}

/* actorquad.c: a drawn quad begins with a call of its private 6-command
   render state list, which ends the list. The quad's vertices are actor 0's
   buffer, the global template (only actor 0 draws a quad).
   sizes: Gfx gActorQuadDl[6]
   sizes: Vtx gActorQuadVtxTemplate[5] */
Gfx *__real_model_drawActorQuad(Gfx *gfx, s32 index, s32 view);
Gfx *__wrap_model_drawActorQuad(Gfx *gfx, s32 index, s32 view) {
    static const Gfx call = gsSPDisplayList(0), end = gsSPEndDisplayList();
    Gfx *next = __real_model_drawActorQuad(gfx, index, view);
#ifdef PORT_RT64_FEATURES
    extern void port_sideQuad(Gfx *, Gfx *, int);
    port_sideQuad(gfx, next, view);
#endif
    if (!actorQuadList && next != gfx && gfx->words.w0 == call.words.w0) {
        const Gfx *list = (const Gfx *)port_hostPtr(gfx->words.w1);
        if (list && list[5].words.w0 == end.words.w0) actorQuadList = gfx->words.w1;
    }
    return next;
}

/* The effect actor lists of characterwatcher.c are private, and the global table
   gEffectActorDisplayLists names them. Each loads its private vertices with
   its second command. The sizes (the static symbols of the program, checked by
   picture_asset_sizes.py):
   sizes: Gfx gTumblePieceBipyramidDl[9], gTumblePieceTetrahedronDl[7], gTumblePieceAltBipyramidDl[9]
   sizes: Gfx gTumblePieceAltTetrahedronDl[7], gOctahedronDl[11]
   sizes: Vtx gTumblePieceBipyramidVtx[5], gTumblePieceTetrahedronVtx[4], gTumblePieceAltBipyramidVtx[5]
   sizes: Vtx gTumblePieceAltTetrahedronVtx[4], gOctahedronVtx[6] */
static u32 effectActorBytes(u32 address) {
    static const unsigned commands[] = {9, 7, 9, 7, 11}, vertices[] = {5, 4, 5, 4, 6};
    for (unsigned i = 0; i < sizeof commands / sizeof commands[0] && gEffectActorDisplayLists[i]; i++) {
        const Gfx *list = gEffectActorDisplayLists[i];
        u32 offset = address - (u32)(uintptr_t)list;
        if (offset < commands[i] * sizeof(Gfx)) return commands[i] * sizeof(Gfx) - offset;
        /* gsSPVertex(v, n, 0): the count is bits 12 to 19 of the first word. */
        if (list[1].words.w0 >> 24 != (u8)G_VTX || ((list[1].words.w0 >> 12) & 0xff) != vertices[i]) continue;
        offset = address - list[1].words.w1;
        if (offset < vertices[i] * sizeof(Vtx)) return vertices[i] * sizeof(Vtx) - offset;
    }
    return 0;
}

u32 port_effectAssetBytes(u32 address) {
    u32 offset = address - modelFxTeardown;
    if (modelFxTeardown && offset < 2 * sizeof(Gfx)) return 2 * sizeof(Gfx) - offset;
    offset = address - irisSetup;
    if (irisSetup && offset < 7 * sizeof(Gfx)) return 7 * sizeof(Gfx) - offset;
    offset = address - multiplayerHudSetup;
    if (multiplayerHudSetup && offset < 4 * sizeof(Gfx)) return 4 * sizeof(Gfx) - offset;
    offset = address - eliminatedSquareSetup;
    if (eliminatedSquareSetup && offset < 4 * sizeof(Gfx)) return 4 * sizeof(Gfx) - offset;
    offset = address - quadSetup;
    if (quadSetup && offset < 3 * sizeof(Gfx)) return 3 * sizeof(Gfx) - offset;
    offset = address - fadeBurstVertices;
    if (fadeBurstVertices && offset < 4 * sizeof(Vtx)) return 4 * sizeof(Vtx) - offset;
    offset = address - spinDebrisList;
    if (spinDebrisList && offset < 6 * sizeof(Gfx)) return 6 * sizeof(Gfx) - offset;
    offset = address - spinDebrisVertices;
    if (spinDebrisVertices && offset < 6 * sizeof(Vtx)) return 6 * sizeof(Vtx) - offset;
    offset = address - puffQuadVertices;
    if (puffQuadVertices && offset < 6 * sizeof(Vtx)) return 6 * sizeof(Vtx) - offset;
    offset = address - actorQuadList;
    if (actorQuadList && offset < 6 * sizeof(Gfx)) return 6 * sizeof(Gfx) - offset;
    offset = address - (u32)(uintptr_t)gActorQuadVtxTemplate;
    if (offset < sizeof(gActorQuadVtxTemplate)) return sizeof(gActorQuadVtxTemplate) - offset;
    u32 bytes = spinDebrisSetupBytes(address);
    return bytes ? bytes : effectActorBytes(address);
}
