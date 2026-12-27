/* The 64-bit side of equiv_runner.c. A case uses N64 addresses and strides even after
   swapLayout puts its scalars in host order. Expand the typed arrays in the case before
   calling the real C routine. Pack the results back before comparing them with the N64.
   The interpreter, saved cases and byte comparisons all keep the original layout. */

/* Each pair starts a span of bytes copied together. The next pair ends it. The gaps
   on the native side are padding and the high halves of zero-extended pointers.
   Fields that the routines never use (such as Actor.modelData) travel as opaque bytes. */
typedef struct {
    unsigned n64, host;
} Offset;

#define FIELD(t, off, member) {off, offsetof(t, member)}
#define ROW_END(t, size) {size, sizeof(t)}, {0, 0}
static const Offset pointerLayout[] = {{0, 0}, ROW_END(void *, 4)};
static const Offset shadowLayout[] = {
    {0, 0}, FIELD(ShadowVtx, 12, model), FIELD(ShadowVtx, 16, unk10), ROW_END(ShadowVtx, 20)
};
static const Offset runLayout[] = {{0, 0}, FIELD(VtxRun, 4, count), ROW_END(VtxRun, 12)};
static const Offset candidateLayout[] = {
    {0, 0}, FIELD(GroundCandidate, 4, tri), FIELD(GroundCandidate, 8, vtxBase), ROW_END(GroundCandidate, 16)
};
static const Offset animLayout[] = {
    {0, 0}, FIELD(AnimInstance, 4, anim), FIELD(AnimInstance, 0x30, frameBuf[0]),
    FIELD(AnimInstance, 0x34, frameBuf[1]), FIELD(AnimInstance, 0x38, nextFrameOffset),
    {0x3e0, offsetof(AnimInstance, matrices)}, {0, 0}
};
static const Offset objectLayout[] = {
    {0, 0}, FIELD(WorldObject, 0x0c, model), FIELD(WorldObject, 0x10, x), FIELD(WorldObject, 0x1c, displayList),
    FIELD(WorldObject, 0x20, vertices[0]), FIELD(WorldObject, 0x24, vertices[1]), FIELD(WorldObject, 0x28, srcVertices),
    FIELD(WorldObject, 0x2c, xScale), FIELD(WorldObject, 0x38, moveProc), FIELD(WorldObject, 0x3c, moveData),
    FIELD(WorldObject, 0x40, floorHitAttrib), FIELD(WorldObject, 0x44, materials), FIELD(WorldObject, 0x48, pad48),
    FIELD(WorldObject, 0x78, onContact), FIELD(WorldObject, 0x7c, touch), FIELD(WorldObject, 0x88, fadeDistance),
    FIELD(WorldObject, 0x94, shadow), FIELD(WorldObject, 0x98, unk98), ROW_END(WorldObject, 0xa0)
};
static const Offset actorLayout[] = {
    {0, 0}, FIELD(Actor, 0x58, animBankTable), FIELD(Actor, 0x5c, basemtx), FIELD(Actor, 0x144, listpos_ptr),
    FIELD(Actor, 0x148, unk148), FIELD(Actor, 0x188, floorTriVerts), FIELD(Actor, 0x18c, floorTri),
    FIELD(Actor, 0x1c4, events), FIELD(Actor, 0x1c8, current_lod), FIELD(Actor, 0x1d4, ob_matrix_ptr),
    FIELD(Actor, 0x1d8, prevBones), FIELD(Actor, 0x1dc, unk1DC), FIELD(Actor, 0x218, scriptCmd),
    FIELD(Actor, 0x21c, scriptTimer), FIELD(Actor, 0x260, morph), FIELD(Actor, 0x264, hit_vtx_array),
    FIELD(Actor, 0x28c, modelData), FIELD(Actor, 0x2c4, modelIds), FIELD(Actor, 0x2c8, lodCount),
    FIELD(Actor, 0x2d0, anim), FIELD(Actor, 0x2d4, blobShadow), FIELD(Actor, 0x2d8, taskFloat),
    FIELD(Actor, 0x2f4, attachments), FIELD(Actor, 0x2f8, unk2F8), FIELD(Actor, 0x304, gfxLights),
    FIELD(Actor, 0x314, ambients), FIELD(Actor, 0x318, CameraPtr), FIELD(Actor, 0x31c, mv),
    FIELD(Actor, 0x320, unk320), FIELD(Actor, 0x324, camData), FIELD(Actor, 0x328, radarColor), ROW_END(Actor, 0x32c)
};
#undef FIELD
#undef ROW_END

static Region *regions;
static int regionCount;
static const Offset *outputs[MAX_REGIONS];

static Region *regionAt(const void *address) {
    for (int i = 0; i < regionCount; i++) {
        if (regions[i].host == address) return &regions[i];
    }
    return NULL;
}

/* The top half of a widened pointer: 0, or that of PORT_H (port/memory.h) when the word is not NULL. */
static void widenPointer(u8 *native) {
    u32 word;
    void *p;
    memcpy(&word, native, 4);
    p = port_hostPtr(word);
    memcpy(native, &p, sizeof(p));
}

/* Reject a fixture that leaves too little space, even if the overlapping bytes
   happen to be unused in this case. Object records can span adjacent regions. */
static void requireSpace(void *p, unsigned bytes, size_t expanded) {
    uintptr_t start = (uintptr_t)p - PORT_H;
    if (start >= RAM_BASE && start < RAM_BASE + RAM_SIZE) {
        if (expanded > RAM_BASE + RAM_SIZE - start) port_fatal("expanded array exceeds equivalence RAM");
        for (int i = 0; i < regionCount; i++) {
            uintptr_t offset = (uintptr_t)regions[i].host - PORT_H - start;
            if (offset >= bytes && offset < expanded) port_fatal("expanded array overlaps another equivalence region");
        }
        return;
    }
    for (unsigned i = 0; i < sizeof(gGlobals) / sizeof(gGlobals[0]); i++) {
        if (p == gGlobals[i].addr && expanded <= gGlobals[i].size) return;
    }
    port_fatal("expanded array exceeds equivalence global");
}

/* Widen from the end to preserve unread bytes. The reverse copy starts at the front. */
static void convertRows(void *p, unsigned bytes, const Offset *layout, int pack) {
    u8 *base = p;
    const Offset *end = layout;
    while (end[1].n64) end++;
    if (bytes % end->n64) port_fatal("incomplete N64 record in equivalence case");
    if (!pack && bytes) requireSpace(p, bytes, (size_t)(bytes / end->n64) * end->host);
    for (unsigned i = 0, count = bytes / end->n64; i < count; i++) {
        unsigned index = pack ? i : count - 1 - i;
        u8 *native = base + index * end->host, *compact = base + index * end->n64;
        if (pack) {
            for (const Offset *f = layout; f < end; f++) {
                memmove(compact + f->n64, native + f->host, f[1].n64 - f->n64);
            }
        } else {
            for (const Offset *f = end - 1;; f--) {
                unsigned size = f[1].n64 - f->n64;
                if (size > f[1].host - f->host) port_fatal("overlapping native fields in equivalence case");
                memmove(native + f->host, compact + f->n64, size);
                memset(native + f->host + size, 0, f[1].host - f->host - size);
                /* A gap after the low half of an 8-byte slot is a pointer's top half, or padding that nothing reads. */
                if (f[1].host - f->host - size >= 4 && (f->host + size) % 8 == 4) widenPointer(native + f->host + size - 4);
                if (f == layout) break;
            }
        }
    }
}

static void unpack(void *p, const Offset *layout) {
    Region *r = regionAt(p);
    if (r) {
        convertRows(p, r->len, layout, 0);
        if (r->out) outputs[r - regions] = layout;
    }
}

/* Ground candidates and the ray result point into the triangle tables. Keep the
   same triangle index when the native vertex slots are wider than the file slots. */
static Region *meshes[MAX_REGIONS];
static unsigned meshCount;

static void unpackMesh(void *p) {
    Region *r = regionAt(p);
    if (!r || sizeof(MeshTri) == 12) return;
    for (unsigned i = 0; i < meshCount; i++) {
        if (meshes[i] == r) return;
    }
    meshes[meshCount++] = r;
    convertRows(p, r->len, pointerLayout, 0);
}

static u32 triangleAddress(const void *tri) {
    for (unsigned i = 0; i < meshCount; i++) {
        uintptr_t delta = (uintptr_t)tri - (uintptr_t)meshes[i]->host;
        if (delta < meshes[i]->len * sizeof(MeshTri) / 12) {
            if (delta % sizeof(MeshTri)) port_fatal("unaligned triangle result");
            return (u32)(uintptr_t)meshes[i]->host + (u32)(delta / sizeof(MeshTri)) * 12;
        }
    }
    return (u32)(uintptr_t)tri;
}

static unsigned objectBytes;
static void unpackCase(Adapter fn, u32 *args, Region *reg, int nr) {
    regions = reg;
    regionCount = nr;
    memset(outputs, 0, sizeof(outputs));
    meshCount = objectBytes = 0;
    unpack(gMapTriTables, pointerLayout);
    unpack(gMapTriXZBounds, pointerLayout);
    unpack(gMapTriYBounds, pointerLayout);
    unpack(gMapQuadTrees, pointerLayout);
    unpack(gObjectLists, pointerLayout);
    unpack(gEffectAnimTextures, pointerLayout);
    unpack(gModelTris, pointerLayout);
    unpack(gModelVtxRuns, pointerLayout);
    unpack(movement_obj, actorLayout);
    unpack(gGroundCandidates, candidateLayout);
    if (regionAt(&gObjectBlocks)) unpack(gObjectBlocks, pointerLayout);
    if (regionAt(&db_Object_array)) {
        /* The prop shadow spec supplies just the two triangle fields of each object. */
        if (fn == aProjectPropFaces) {
            const u16 *props = P(args[0]);
            for (int i = 0; i < D_800DF0E4; i++) {
                unsigned id = props[i];
                memcpy(&db_Object_array[id].numTris, (u8 *)db_Object_array + id * 0xa0 + 0x56, 4);
            }
        } else {
            Region *r;
            while ((r = regionAt((u8 *)db_Object_array + objectBytes)) && r->len == 0xa0) objectBytes += 0xa0;
            convertRows(db_Object_array, objectBytes, objectLayout, 0);
        }
    }
    /* Only the pointers in gModelTris widen. Each VtxTri still holds three 32-bit offsets. */
    if (fn == aUpdateActorHitMesh) {
        unpack(gModelVtxRuns[actorAt(args[0])->character_type], runLayout);
    } else if (fn == aCastRayWorld) {
        unpackMesh(gMapTriTables[0]);
        unpackMesh(gMapTriTables[2]);
    } else if (fn == aProjectLevelFaces || fn == aProjectPropFaces) {
        unpackMesh(gShadowFaceTris);
        unpack(P(args[1]), shadowLayout);
        /* The end can be null, before the start, or partway through a face. */
        if (args[3] > args[1]) {
            unsigned bytes = args[3] - args[1];
            args[3] = args[1] + bytes / 20 * sizeof(ShadowVtx) + bytes % 20;
        }
    } else if (fn == aGatherGround || fn == aGatherPropGround || fn == aTransformPropTris) {
        unpackMesh(gCurMapTris);
    } else if (fn == aResolveMapWalls || fn == aFindLedge) {
        unpack(P(args[3]), actorLayout);
        if (gCurMap != 3) unpackMesh(gCurMapTris);
    } else if (fn == aTriHeightAt && !args[3]) {
        unpack(P(args[2]), pointerLayout);
    } else if (fn == aBuildBoneMatrices) {
        unpack(P(args[0]), pointerLayout);
        unpack(P(args[2]), animLayout);
    }
}

static void packCase(Region *reg, int nr) {
    if (objectBytes) convertRows(db_Object_array, objectBytes, objectLayout, 1);
    for (int i = 0; i < nr; i++) {
        if (!outputs[i]) continue;
        void *p = reg[i].host;
        if (p == gGroundCandidates) {
            for (unsigned k = 0; k < reg[i].len / 16; k++) {
                GroundCandidate *c = &gGroundCandidates[k];
                c->tri = P(triangleAddress(c->tri));
            }
        }
        convertRows(p, reg[i].len, outputs[i], 1);
    }
}
