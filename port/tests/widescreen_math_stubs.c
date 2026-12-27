/* Windows only. These references come from sections that the ELF linker discards.
 * Stop on an unexpected call, as in missing_args_stubs.c. Give unused data symbols
 * address zero so that an unexpected access faults. */
#include <stdio.h>
#include <stdlib.h>

#define UNREACHED(name)                                                        \
    void name(void) {                                                          \
        fputs("test_widescreen_math: unexpected call of " #name "\n", stderr); \
        abort();                                                               \
    }
#define UNUSED_DATA(name) __asm__(".globl " #name "\n.set " #name ", 0")

/* viewlayout.c and views.c */
UNREACHED(save_getScreenCount)
UNREACHED(allocate_memory)
UNREACHED(music_initLevelViewState)
UNUSED_DATA(gIsMultiplayer);
UNUSED_DATA(gLastPlayerIndex);
UNUSED_DATA(gDisplayListBuffers);
UNUSED_DATA(gDisplayListPrologueEnds);
UNUSED_DATA(gFrameSetupDL);
UNUSED_DATA(gFramebuffers);
UNUSED_DATA(gRebuildFrameDisplayLists);
UNUSED_DATA(gViewLayoutChanged);
UNUSED_DATA(gZBuffer);
UNUSED_DATA(level);

/* projection.c */
UNREACHED(func_151EF954)
UNREACHED(texture_updateTint)
UNREACHED(texture_setTintColors)
UNREACHED(func_151733D8)
UNREACHED(effect_bindMaterialTextures)
UNREACHED(effect_bindFlagLightTextures)
UNREACHED(effect_bindBounceRecordFrames)
UNREACHED(effect_bindAnimatedTextures)
UNREACHED(effect_setScrolledTileSizes)
UNREACHED(collision_selectMap)
UNREACHED(light_pickLights)
UNREACHED(gfx_copyLevelDlCulled)
UNREACHED(camera_copyZRow)
UNREACHED(light_reemitLights)
UNREACHED(flare_runProbes)
UNUSED_DATA(camera_global_Cameras);
UNUSED_DATA(gCullFarZ);
UNUSED_DATA(gCullLevelDisplayList);
UNUSED_DATA(gCullVtxFlags);
UNUSED_DATA(gCutsceneHideWorld);
UNUSED_DATA(gCutsceneStates);
UNUSED_DATA(gEliminatedPlayers);
UNUSED_DATA(gFogFar);
UNUSED_DATA(gFogNear);
UNUSED_DATA(gIdentityMtx);
UNUSED_DATA(gLevelDisplayLists);
UNUSED_DATA(gLightingEnabled);
UNUSED_DATA(gMeshBuilt);
UNUSED_DATA(gStartWithMainUcode);
UNUSED_DATA(gViewMtxBuffers);

/* sky.c */
UNREACHED(zone_isActorOutsideId)
UNREACHED(texture_getAddress)
UNREACHED(heap_free)
UNREACHED(texture_releaseId)
UNREACHED(rom_loadPathTo)
UNREACHED(math_random)
UNREACHED(screen_drawStarSky)
UNREACHED(env_drawSkyGradient)
UNUSED_DATA(AssetSym_1673);
UNUSED_DATA(gCameraOffsets);
UNUSED_DATA(gCutsceneHideSky);
UNUSED_DATA(gCutsceneIds);
UNUSED_DATA(gCutsceneSolidSky);
UNUSED_DATA(gExpansionPak);
UNUSED_DATA(gLevelHeader);
UNUSED_DATA(gPauseCooldown);

/* cylinderinview.c and shared.c */
UNREACHED(collision_findPropsInBox)
UNREACHED(port_fatal)
UNUSED_DATA(gGroundCandidates);
UNUSED_DATA(gPortSurfSets);
