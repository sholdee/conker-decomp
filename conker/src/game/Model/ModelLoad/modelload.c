#include <ultra64.h>
#include "structs.h"

/*
 * Per-model tables, indexed by model id (0..186), linked at 0x800C4020..0x800C6650 in this order. They are
 * defined before the headers that declare them (conker/model.h): IDO lays out .bss in the order
 * it first sees each name, and that order also depends on the declarations before it (see init/Sched/SchedInit/schedinit.c).
 */
s32 *gModelVtxIndices[187];                 // per model: first vertex of each part
u16 gModelVtxIndexCounts[187];                  // per model: part count
#ifdef NATIVE_PORT /* port: phase 6, four-byte slot (question 7): the model file stores one word per display list */
u32 *gModelDlParts[187];                // per model: display-list parts (ModelHeader dlists)
u16 gModelDlPartCounts[187];                  // per model: display-list part count
u32 *gModelShadowDlParts[187];                // per model: the shadow display lists (ModelHeader shadowDlists)
#else
Gfx **gModelDlParts[187];                // per model: display-list parts (ModelHeader dlists)
u16 gModelDlPartCounts[187];                  // per model: display-list part count
Gfx **gModelShadowDlParts[187];                // per model: the shadow display lists (ModelHeader shadowDlists)
#endif
void *gModelBones[187];                // per model: bone table (16-byte entries)
u16 gModelBoneCounts[187];                  // per model: bone count
void *gModelNormals[187];                // per model: the vertex normals (ModelHeader normals)
ObjTexture *gModelTextures[187];          // per model: texture table
u16 gModelTextureCounts[187];                  // per model: texture count
u16 gModelVertexCounts[187];                  // per model: vertex count
u16 gModelTriCounts[187];                  // per model: triangle weight, see model_countTris
u16 gModelAnimCounts[187];                  // per model: animation count
VtxRun *gModelVtxRuns[187];              // per model: vertex runs (gModelVtxRunCounts[id] of them)
u16 gModelVtxRunCounts[187];                  // per model: vertex run count
VtxTri *gModelTris[187];              // per model: triangles
TexCoord *gModelSavedTexCoords[187];            // per model: saved texture coordinates (model_saveTexCoords)

#include "conker/collision.h"
#include "conker/event.h"
#include "conker/heap.h"
#include "conker/model.h"
#include "conker/rom.h"
#include "conker/texture.h"
#include "version.h"

/*
 * A model file, as loaded by model_load: seven (data, byte size) sections whose offsets
 * rom_loadPathTable has already relocated, followed by the model data proper (its vertices first),
 * which gModelData[id] points at. Offsets inside the sections are relative to the header.
 */
typedef struct ModelHeader {
#ifdef NATIVE_PORT /* port: phase 6, four-byte slot (question 7): each model section starts with a 32-bit address and a 32-bit size */
    /* 0x00 */ u32 vtxIndices; // indices into the model's vertices (gModelVtxIndices)
    /* 0x04 */ u32 vtxIndicesSize;
    /* 0x08 */ u32 dlists; // display-list parts (gModelDlParts)
    /* 0x0C */ u32 dlistsSize;
    /* 0x10 */ u32 bones; // 16-byte entries (gModelBones)
    /* 0x14 */ u32 bonesSize;
    /* 0x18 */ u32 textures; // gModelTextures
    /* 0x1C */ u32 texturesSize;
    /* 0x20 */ u32 normals; // the vertex normals, loaded by G_MOVEMEM 14 (gModelNormals)
    /* 0x24 */ u32 normalsSize;
    /* 0x28 */ u32 shadowDlists; // the shadow display lists, drawn by the shadow pass (gModelShadowDlParts)
    /* 0x2C */ u32 shadowDlistsSize;
    /* 0x30 */ u32 levelChannels; // per model: the bone channels of bone_addLevelCommands (entries 0 and 1), read by model_getLevelChannel
    /* 0x34 */ u32 levelChannelsSize;
#else
    /* 0x00 */ s32 *vtxIndices; // indices into the model's vertices (gModelVtxIndices)
    /* 0x04 */ u32 vtxIndicesSize;
    /* 0x08 */ Gfx **dlists; // display-list parts (gModelDlParts)
    /* 0x0C */ u32 dlistsSize;
    /* 0x10 */ void *bones; // 16-byte entries (gModelBones)
    /* 0x14 */ u32 bonesSize;
    /* 0x18 */ ObjTexture *textures; // gModelTextures
    /* 0x1C */ u32 texturesSize;
    /* 0x20 */ void *normals; // the vertex normals, loaded by G_MOVEMEM 14 (gModelNormals)
    /* 0x24 */ u32 normalsSize;
    /* 0x28 */ Gfx **shadowDlists; // the shadow display lists, drawn by the shadow pass (gModelShadowDlParts)
    /* 0x2C */ u32 shadowDlistsSize;
    /* 0x30 */ u8 *levelChannels; // per model: the bone channels of bone_addLevelCommands (entries 0 and 1), read by model_getLevelChannel
    /* 0x34 */ u32 levelChannelsSize;
#endif
} ModelHeader; // size 0x38

/* Byte view of a Gfx command. */
typedef struct GfxBytes {
    /* port: the opcode and G_MOVEMEM index occupy the high and low bytes of host-order w0. */
#ifndef NATIVE_PORT
    /* 0x0 */ s8 opcode;
    /* 0x1 */ u8 pad1[2];
    /* 0x3 */ u8 index; // G_MOVEMEM: what is moved
#else
    /* 0x0 */ u8 index;
    /* 0x1 */ u8 pad1[2];
    /* 0x3 */ s8 opcode;
#endif
    /* 0x4 */ s32 addr;
} GfxBytes;


/*
 * Loads model `id` (unless it is already loaded) and sets up its per-model tables. With
 * loadTextures, also loads its textures and patches them into its display lists. Returns 0, or an
 * OR of error bits (1 out of memory, 2/4 a missing data block, 8 no memory for the vertex runs,
 * 0x10 a missing texture), in which case everything loaded so far is freed again.
 */
s32 model_load(s32 id, s32 arg1, SpawnRecord *def, s32 loadTextures, s32 flags) {
    s32 ret;
    ModelHeader *hdr;
    u32 size;
    u32 n; // matching: one variable for the vertex end and the shadowDlists count (splitting it changes regalloc)
    s32 i;

    if (id == 0xFF) {
        return 0;
    }
    if (id >= 187) {
        return 0;
    }
    ret = 0;
    if (gModelData[id] != NULL) {
        return 0;
    }
    hdr = rom_loadPathTable(&size, 7, NULL, 2, 1, id);
    if (hdr == NULL) {
        return 1;
    }
    gModelData[id] = (u8 *)(hdr + 1);
#ifdef NATIVE_PORT /* port: phase 6, cast (question 7): read the section addresses from the model header words */
    gModelVtxIndices[id] = (s32 *)(size_t)hdr->vtxIndices;
    gModelDlParts[id] = (u32 *)(size_t)hdr->dlists;
    gModelShadowDlParts[id] = (u32 *)(size_t)hdr->shadowDlists;
    gModelBones[id] = (void *)(size_t)hdr->bones;
    gModelTextures[id] = (ObjTexture *)(size_t)hdr->textures;
    gModelNormals[id] = (void *)(size_t)hdr->normals;
#else
    gModelVtxIndices[id] = hdr->vtxIndices;
    gModelDlParts[id] = hdr->dlists;
    gModelShadowDlParts[id] = hdr->shadowDlists;
    gModelBones[id] = hdr->bones;
    gModelTextures[id] = hdr->textures;
    gModelNormals[id] = hdr->normals;
#endif
    gModelVtxIndexCounts[id] = hdr->vtxIndicesSize / sizeof(s32);
    // the vertices run up to the next section present
    if (gModelVtxIndices[id] != NULL) {
        n = (u32)gModelVtxIndices[id];
    } else {
        n = (u32)gModelDlParts[id];
    }
    gModelVertexCounts[id] = (n - (u32)hdr - sizeof(ModelHeader)) / sizeof(Vtx);
#ifdef NATIVE_PORT /* port: phase 6, cast (question 7): count display lists by the size of a file word */
    gModelDlPartCounts[id] = hdr->dlistsSize / sizeof(u32);
#else
    gModelDlPartCounts[id] = hdr->dlistsSize / sizeof(Gfx *);
#endif
    for (i = 0; i < gModelDlPartCounts[id]; i++) {
        model_relocateOffset((s32 *)&gModelDlParts[id][i], (s32)hdr);
#ifdef NATIVE_PORT /* port: phase 6, cast (question 7): read the display list address from a model table word */
        model_relocateDisplayList((s8 *)(size_t)gModelDlParts[id][i], (s32)hdr);
#else
        model_relocateDisplayList((s8 *)gModelDlParts[id][i], (s32)hdr);
#endif
    }
#ifdef NATIVE_PORT /* port: phase 6, cast (question 7): count shadow display lists by the size of a file word */
    n = hdr->shadowDlistsSize / sizeof(u32);
#else
    n = hdr->shadowDlistsSize / sizeof(Gfx *);
#endif
    for (i = 0; i < n; i++) {
        model_relocateOffset((s32 *)&gModelShadowDlParts[id][i], (s32)hdr);
#ifdef NATIVE_PORT /* port: phase 6, cast (question 7): read the display list address from a model table word */
        model_relocateDisplayList((s8 *)(size_t)gModelShadowDlParts[id][i], (s32)hdr);
#else
        model_relocateDisplayList((s8 *)gModelShadowDlParts[id][i], (s32)hdr);
#endif
    }
    gModelTextureCounts[id] = hdr->texturesSize / sizeof(ObjTexture);
    gModelBoneCounts[id] = hdr->bonesSize / 16;
    if (loadTextures) {
        ret |= model_loadTextures(id);
        if (ret == 0) {
            for (i = 0; i < gModelDlPartCounts[id]; i++) {
#ifdef NATIVE_PORT /* port: phase 6, cast (question 7): read the display list address from a model table word */
                texture_resolveDl((Gfx *)(size_t)gModelDlParts[id][i], 0, 0, 0x3E, NULL);
#else
                texture_resolveDl(gModelDlParts[id][i], 0, 0, 0x3E, NULL);
#endif
            }
        }
    }
    if (ret == 0) {
        model_countTris(id);
        ret |= model_saveTexCoords(id);
    }
    if (ret == 0 && ((def != NULL && (def->objFlags & 0x4000)) || (flags & 1))) {
        if (collision_buildVertexRuns(id) != 0) {
            ret |= 8;
        }
    }
#if VERSION >= VERSION_US
    if (ret == 0) {
#else
    if (ret == 0 && def == NULL) {
#endif
        ret |= model_loadDef(id, 0);
        if (ret == 0) {
            ret |= model_loadAnimTable(id, 0);
        }
    }
    if (ret != 0) {
#if VERSION < VERSION_US
        gModelData[id] = NULL;
#endif
        if (gModelSavedTexCoords[id] != NULL) {
            heap_free(gModelSavedTexCoords[id]);
        }
        model_freeTextures(id);
        if (gModelVtxRuns[id] != NULL) {
            heap_free((void *)(s32)gModelVtxRuns[id]); // matching: the int round trip keeps the load in v0
            gModelVtxRuns[id] = NULL;
        }
        if (gModelTris[id] != NULL) {
            heap_free((void *)(s32)gModelTris[id]); // matching: as above
            gModelTris[id] = NULL;
        }
#if VERSION >= VERSION_US
        if (gModelData[id] != NULL) {
            heap_free(gModelData[id] - sizeof(ModelHeader));
            gModelData[id] = NULL;
        }
#endif
    }
    return ret;
}

/* Relocates the vertex and normals addresses (G_VTX, G_MOVEMEM G_MV_NORMALS) in display list dl. */
void model_relocateDisplayList(s8 *dl, s32 base) {
    GfxBytes *cmd;
    s32 i;

    if (dl != NULL) {
        // matching: byte pointer indexed with i << 3 (a GfxBytes index gets strength-reduced)
        /* port: each command holds two host-order words. */
#ifndef NATIVE_PORT
        for (i = 0; dl[i << 3] != (s8)G_ENDDL; i++) {
#else
        for (i = 0; GFX_OPCODE(dl[i << 3]) != (s8)G_ENDDL; i++) {
#endif
            cmd = (GfxBytes *)&dl[i << 3];
            switch (cmd->opcode) {
            case G_VTX:
                model_relocateOffset(&cmd->addr, base);
                break;
            case (s8)G_MOVEMEM:
                if (cmd->index == G_MV_NORMALS) {
                    model_relocateOffset(&cmd->addr, base);
                }
                break;
            }
        }
    }
}

/* Adds base to the offset in *offsetSlot, unless it is 0 or already a segmented address. */
void model_relocateOffset(s32 *offsetSlot, s32 base) {
    s32 offset = *offsetSlot;

    if (offset != 0 && (offset & 0x0F000000) == 0) {
        *offsetSlot = offset + base;
    }
}

/* Adds base to every offset of a 0-terminated list. */
void model_relocateOffsetList(OffsetEntry *entry, s32 base) {
    s32 offset = entry->offset;

    while (offset != 0) {
        entry->offset = offset + base;
        offset = entry[1].offset;
        entry++;
    }
}

/* AnimHeader as loaded: its pointers are still offsets from the header, made absolute by model_loadAnimTable. */
typedef struct AnimHeaderRaw {
    /* 0x0 */ s32 scripts; // OffsetEntry list
    /* 0x4 */ s32 hits;
    /* 0x8 */ s32 reactions;
    /* 0xC */ u32 reactionsSize;
} AnimHeaderRaw;

/* Relocates the offsets of the animation table starting at anim and stores its length in gModelAnimCounts[id]. */
void model_relocateAnimTable(ActorAnim *anim, s32 id) {
    ActorAnim *anims = anim;

    while (anim->assetId != 999) {
        if (anim->offset != 0) {
            model_relocateOffset(&anim->offset, (s32)anims);
        }
        anim++;
    }

    gModelAnimCounts[id] = anim - anims;
}

/* Groups of model ids that share one animation table: gModelAnimGroupSizes[i] ids in row gModelAnimGroups[i]. */
static const u8 gModelAnimGroup0[] = {
    MODEL_CONKER, MODEL_CONKER_LOD1, MODEL_CONKER_LOD2, MODEL_CONKER_LOD3, MODEL_CONKER_LOD4,
    MODEL_WEASEL_PATTERNED_SHIRT, MODEL_CONKER_MECH_SUIT, MODEL_UGA_BUGA_RED_TUNIC, MODEL_UGA_BUGA_SUNGLASSES, MODEL_CONKER_MATRIX_OUTFIT,
    MODEL_WEASEL_BLACK_HELMET_AND_UNIFORM, MODEL_VILLAGER_BROWN_HAT, MODEL_VILLAGER_STRIPED_BONNET,
    MODEL_ZOMBIE_DARK_SUIT, MODEL_ZOMBIE_PURPLE_DRESS, MODEL_SHC_SERGEANT_VARIANT,
    MODEL_TEDIZ_BROAD_SHOULDERED_VARIANT, MODEL_GREGG_THE_GRIM_REAPER_HOODED,
#if VERSION >= VERSION_US
    MODEL_TEDIZ_VARIANT_2, MODEL_GREGG_THE_GRIM_REAPER_WITHOUT_ROBE,
#endif
};
static const u8 gModelAnimGroup1[] = { MODEL_WOODEN_CRATE, MODEL_METAL_BOX, MODEL_GIANT_FEMALE_BOX };
static const u8 gModelAnimGroup2[] = { MODEL_FIRE_IMP, MODEL_EXTINGUISHED_FIRE_IMP };
static const u8 gModelAnimGroup3[] = {
    MODEL_TEDIZ, MODEL_TEDIZ_VARIANT_1, MODEL_TEDIZ_VARIANT_1, MODEL_TEDIZ_AMMUNITION_BELT,
#if VERSION >= VERSION_US
    MODEL_TEDIZ_DOCTOR,
#endif
};
static const u8 gModelAnimGroup4[] = { MODEL_WASP, MODEL_WASP_WAYNE, MODEL_LARGE_WASP, MODEL_THIN_WASP };
#if VERSION >= VERSION_US
static const u8 gModelAnimGroupSizes[] = { 20, 3, 2, 5, 4 };
#else
static const u8 gModelAnimGroupSizes[] = { 18, 3, 2, 4, 4 };
#endif
static const u8 *gModelAnimGroups[] = { gModelAnimGroup0, gModelAnimGroup1, gModelAnimGroup2, gModelAnimGroup3, gModelAnimGroup4 };

/* Copies model id's animation table and count to the other models of its group. */
void model_shareAnimTable(s32 id) {
    s32 i;
    s32 j;
    s32 k;

    for (i = 0; i < 5; i++) {
        for (j = 0; j < gModelAnimGroupSizes[i]; j++) {
            if (gModelAnimGroups[i][j] == id) {
                for (k = 0; k < gModelAnimGroupSizes[i]; k++) {
                    gModelAnimTables[gModelAnimGroups[i][k]] = gModelAnimTables[id];
                    gModelAnimCounts[gModelAnimGroups[i][k]] = gModelAnimCounts[id];
                }
                return;
            }
        }
    }
}

#if VERSION >= VERSION_US
/* Looks id up in the 5 rows of gModelAnimGroups (row lengths in gModelAnimGroupSizes) and returns the
 * first entry of the row that contains it, or id itself when no row does.
 * The same loop as player_getBaseCharacterType (game/Player/SpawnPoint/spawnpoint), over another table (gCharacterTypeGroups). */
s32 model_getAnimGroupLeader(s32 id) {
    s32 i;
    s32 j;

    for (i = 0; i < 5; i++) {
        for (j = 0; j < gModelAnimGroupSizes[i]; j++) {
            if (gModelAnimGroups[i][j] == id) {
                return gModelAnimGroups[i][0];
            }
        }
    }
    return id;
}
#endif

/* gModelAnimTables[id] while it still points at the header (the original re-reads it on every use). */
#define HEADER (((AnimHeaderRaw **)gModelAnimTables)[id])

/*
 * Loads the animation table of model id (shared by its group, see model_shareAnimTable) into
 * gModelAnimTables[id], unless it is already loaded. Returns 0, or 4 if it is missing.
 */
s32 model_loadAnimTable(s32 id, s32 arg1) {
    u32 size;
    AnimHeaderRaw *data;

    if (HEADER != NULL) {
        return 0;
    }
#if VERSION >= VERSION_US
    data = rom_loadPath(&size, 2, 15, model_getAnimGroupLeader(id));
    if (data == NULL) {
        HEADER = NULL;
        gModelAnimCounts[id] = 0;
        model_shareAnimTable(id);
        return 4;
    }
    HEADER = data;
    if (HEADER->scripts != 0) {
        HEADER->scripts += (s32)HEADER;
        model_relocateOffsetList((OffsetEntry *)HEADER->scripts, (s32)(HEADER + 1));
    }
    if (HEADER->hits != 0) {
        HEADER->hits += (s32)HEADER;
    }
    if (HEADER->reactions != 0) {
        HEADER->reactions += (s32)HEADER;
    }
    HEADER++; // now the animation table proper
    model_relocateAnimTable((ActorAnim *)HEADER, id);
    model_shareAnimTable(id);
    return 0;
#else
    data = rom_loadPath(&size, 2, 15, id);
    if (size != 0 && data == NULL) {
        return 4;
    }
    if (size != 0) {
        HEADER = data;
        if (HEADER->scripts != 0) {
            HEADER->scripts += (s32)HEADER;
            model_relocateOffsetList((OffsetEntry *)HEADER->scripts, (s32)(HEADER + 1));
        }
        if (HEADER->hits != 0) {
            HEADER->hits += (s32)HEADER;
        }
        if (HEADER->reactions != 0) {
            HEADER->reactions += (s32)HEADER;
        }
        HEADER++; // now the animation table proper
        model_relocateAnimTable((ActorAnim *)HEADER, id);
        model_shareAnimTable(id);
    } else {
        HEADER = NULL;
        gModelAnimCounts[id] = 0;
        model_shareAnimTable(id);
    }
#endif
}

#undef HEADER

/* Loads model id's gModelDefs entry, unless it is already loaded. Returns 0, or 2 if it is missing. */
s32 model_loadDef(s32 id, s32 arg1) {
    u32 size;
    ModelDef **table;

    if (gModelDefs[id] != NULL) {
        return 0;
    }
    table = rom_loadPathTable(&size, 2, NULL, 2, 17, id);
#if VERSION >= VERSION_US
    // matching: if/else (an early return without the else schedules the stores differently)
    if (table == NULL) {
        gModelDefs[id] = NULL;
        return 2;
    } else {
        // the original stores the table, then replaces it with its first entry
        gModelDefs[id] = (ModelDef *)table;
#ifdef NATIVE_PORT /* port: phase 6, cast (question 7): read only the first word of the model definition table */
        gModelDefs[id] = (ModelDef *)(size_t)*(u32 *)table;
#else
        gModelDefs[id] = *table;
#endif
    }
    return 0;
#else
    if (table == NULL) {
        return 2;
    }
    if (size != 0) {
        gModelDefs[id] = (ModelDef *)table;
        gModelDefs[id] = *table;
    } else {
        gModelDefs[id] = NULL;
        return 2;
    }
#endif
}

/*
 * Saves the texture coordinates of the vertices that model 0x24 animates (94 of them, from its
 * first vertex index on) into gModelSavedTexCoords[id]. Returns 1 when out of memory.
 */
s32 model_saveTexCoords(s32 id) {
    s32 count;
    s32 first;
    Vtx *src;
    TexCoord *dst;
    s32 i;

    if (id == 0x24) {
        count = 94;
        first = 0;
    } else {
        first = -1;
        count = 0;
    }

    if (count == 0) {
        return 0;
    }
#if VERSION >= VERSION_US
    if (gModelSavedTexCoords[id] != NULL) {
        return 0;
    }
#endif

    src = (Vtx *)gModelData[id];
    if (first != -1) {
        src += gModelVtxIndices[id][first];
    }
    gModelSavedTexCoords[id] = allocate_memory(count * sizeof(TexCoord), 1, 0, 2);
    if (gModelSavedTexCoords[id] == NULL) {
        return 1;
    }
    dst = gModelSavedTexCoords[id];
    for (i = 0; i < count; i++) {
        dst[i].s = src[i].v.tc[0];
        dst[i].t = src[i].v.tc[1];
    }
    return 0;
}

/* Sums primitive weights over model id's display list, up to G_ENDDL: G_TRI1 1, G_TRI2 2, ops 0x10-0x1F 4. */
void model_countTris(s32 id) {
    s32 count = 0;
    s32 i;
    s32 j;
    Gfx *dl;
    s8 op;

    // only the first display-list part is counted; the binary keeps the one-pass loop
    for (i = 0; i < 1; i++) {
#ifdef NATIVE_PORT /* port: phase 6, cast (question 7): read the display list address from a model table word */
        dl = (Gfx *)(size_t)gModelDlParts[id][i];
#else
        dl = gModelDlParts[id][i];
#endif
        for (j = 0; (op = dl[j].words.w0 >> 24) != (s8)G_ENDDL; j++) {
            if (op == G_TRI1) {
                count += 1;
            } else if (op == G_TRI2) {
                count += 2;
            } else if ((op >> 4) == 1) {
                count += 4;
            }
        }
    }
    gModelTriCounts[id] = count;
}

/* Returns entry `index` of model id's levelChannels byte table, or 0xFF if there is none. */
s32 model_getLevelChannel(s32 id, s32 index) {
    u8 *data = gModelData[id];
    ModelHeader *hdr = (ModelHeader *)data - 1;
    u8 *table;
    s32 ret;

    if (data == NULL) {
        return 0xFF;
    }
    if (hdr->levelChannelsSize < index + 1) {
        return 0xFF;
    }
#ifdef NATIVE_PORT /* port: phase 6, cast (question 7): read the level channel table address from the model header */
    table = (u8 *)(size_t)hdr->levelChannels;
#else
    table = hdr->levelChannels;
#endif
    ret = (table != NULL) ? table[index] : 0xFF;
    return ret;
}

/*
 * Makes sure model id is loaded for obj (and, with loadTextures, its textures), then sets up obj's
 * model'th model with collision_initModelData. Returns 0, or the error bits of the step that failed.
 */
s32 model_loadForActor(Actor *obj, s32 id, s32 model, s32 loadTextures) {
    SpawnRecord *def;
    Gfx *dl;
    s32 ret;
    s32 i;

    def = obj->listpos_ptr;
    if (gModelData[id] == NULL) {
        ret = model_load(id, 0, def, loadTextures, obj->modelLoadFlags);
    } else {
        ret = 0;
        if ((def != NULL && (def->objFlags & 0x4000)) || (obj->modelLoadFlags & 1)) {
            if (gModelVtxRuns[id] == NULL) {
                collision_buildVertexRuns(id);
            }
        }
        // textures not loaded yet: the first entry's addr is still an offset
        if (loadTextures && gModelTextureCounts[id] != 0 && gModelTextures[id]->addr < 0x10000000) {
            ret = model_loadTextures(id);
            for (i = 0; i < gModelDlPartCounts[id]; i++) {
#ifdef NATIVE_PORT /* port: phase 6, cast (question 7): read the display list address from a model table word */
                dl = (Gfx *)(size_t)gModelDlParts[id][i];
#else
                dl = gModelDlParts[id][i];
#endif
                texture_resolveDl(dl, 0, 0, 0x3E, NULL);
            }
        }
    }
    if (ret == 0) {
        ret = collision_initModelData(obj, model);
    }
    return ret;
}

/* Loads model id's textures into its gModelTextures table. Returns 0x10 if any is missing, else 0. */
s32 model_loadTextures(s32 id) {
    s32 ret = 0;
    s32 i;

    for (i = 0; i < gModelTextureCounts[id]; i++) {
        gModelTextures[id][i].addr = texture_getAddress(gModelTextures[id][i].id, NULL, 0x3E, 1);
        if (gModelTextures[id][i].addr == 0x80000000) {
            ret |= 0x10;
        }
    }
    return ret;
}

/* Releases model id's loaded textures. */
void model_freeTextures(s32 id) {
    s32 i;

    for (i = 0; i < gModelTextureCounts[id]; i++) {
        ObjTexture *tex = &gModelTextures[id][i];

        if (tex->addr != 0x80000000 && tex->id != (s32)tex->addr) { // matching: the cast keeps the original operand order
#if VERSION >= VERSION_US
            texture_dropUseAndFree(tex->id);
#else
            texture_releaseId(tex->id);
#endif
        }
    }
}
