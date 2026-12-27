#include <ultra64.h>
#include "version.h"

/*
 * US file boundary chosen at 0x15002F40 (collision_setFloorReach starts the next file): debug and ECTS prove a
 * boundary before collision_loadMapSettings (4 zero bytes in both), but no US evidence pins this address against
 * 0x15002FA0 (collision_setFloorReach, US only, is non-static, called from game/Game/LevelStart/levelstart.c and
 * touches game/Collision/Floor/floor.c's gFloorQueryReach); either address builds identical ROMs.
 */

/*
 * Collision state, linked at 0x800B0DC0..0x800B0DF0 in this order (debug: the last four come first). It is
 * defined before the subsystem headers: an earlier declaration changes IDO's .bss order.
 */
#if VERSION < VERSION_US
static u16 gQuadMinSplitTris;  /* quadtree: fewest triangles in a node that is split */
static u8 *gQuadBuffer;  /* quadtree buffer */
static u8 *gQuadCursor;  /* quadtree buffer cursor */
static s32 gAllMapsTriCount;  /* triangles added for all maps */
#endif
u8 *gTriArenaCursor;         /* triangle-data arena: cursor */
static u8 *gTriArenaStart;  /* triangle-data arena: start */
static u8 *gTriArenaEnd;  /* triangle-data arena: end */
static s32 gQuadNodeCount;  /* quadtree node count */
static s32 gQuadLeafCount;  /* quadtree leaf count */
static s32 gQuadMinSplitSize;  /* quadtree: smallest node size that is split */
#if VERSION >= VERSION_US
static u16 gQuadMinSplitTris;  /* quadtree: fewest triangles in a node that is split */
static u8 *gQuadBuffer;  /* quadtree buffer */
static u8 *gQuadCursor;  /* quadtree buffer cursor */
static s32 gAllMapsTriCount;  /* triangles added for all maps */
#endif

#include "conker/boot.h"
#include "conker/collision.h"
#include "conker/game.h"
#include "conker/heap.h"
#include "conker/level.h"
#include "conker/math.h"
#include "conker/model.h"
#include "conker/os.h"
#include "conker/rom.h"
#include "conker/save.h"
#include "conker/script.h"
#include "conker/sprite.h"
#include "conker/view.h"
#include "conker/zone.h"

#include "macros.h"
#include "piint.h"

/* Size of the quadtree buffer of each level (collision_allocQuadTree). */
static const s32 gQuadBufferSizes[LEVEL_COUNT] = {
    15000, 10000, 20000, 30000, 30000, 30000, 30000, 10000, 30000, 30000,
    15000, 10000, 20000, 30000, 20000, 30000, 20000, 30000, 10000, 30000,
    40000, 30000, 30000, 30000, 30000, 30000, 20000, 10000, 20000, 10000,
    10000, 30000, 30000, 10000, 30000, 20000, 30000, 30000, 30000, 30000,
    30000, 30000, 30000, 30000, 10000, 20000, 10000, 10000, 30000, 10000,
    50000, 50000, 50000, 50000, 50000, 50000, 50000, 50000, 50000, 50000,
    50000, 50000, 50000, 50000, 50000, 50000, 50000, 50000, 50000,
};

/* Size of the triangle-data arena of each level (collision_initTriArena). */
static const s32 gTriArenaSizes[LEVEL_COUNT] = {
    45000, 60000, 100000, 100000, 70000, 100000, 125000, 50000, 100000, 100000,
    61000, 60000, 100000, 100000, 70000, 100000, 60000, 100000, 24000, 110000,
    50000, 100000, 100000, 110000, 30000, 100000, 70000, 70000, 110000, 40000,
    40000, 100000, 100000, 20000, 100000, 83000, 91000, 100000, 100000, 100000,
    100000, 100000, 100000, 105000, 100000, 105000, 50000, 50000, 100000, 50000,
    100000, 100000, 120000, 100000, 135000, 100000, 36000, 100000, 100000, 120000,
    150000, 130000, 130000, 130000, 100000, 100000, 8000, 54000, 18000,
};

// Quadtree node, built into the gQuadBuffer buffer. Links are byte offsets from the node itself.
struct QuadNode {
    /* 0x0 */ s16 minY;
    /* 0x2 */ s16 maxY;
    /* 0x4 */ s16 next;     // next sibling (0: none)
    /* 0x6 */ u16 halfSize;
    /* 0x8 */ s16 x;        // centre
    /* 0xA */ s16 z;
    /* 0xC */ s16 child;    // first of four children (0: leaf; its triangle stream follows the node)
};

typedef struct YRange {
    s16 min;
    s16 max;
} YRange;

typedef struct XZRange {
    s16 minx;
    s16 minz;
    s16 maxx;
    s16 maxz;
} XZRange;

// Read a byte of a display-list command by its offset in the two N64 words.
/* port: display-list words are in host order. Select the N64 byte within its word. */
#ifndef NATIVE_PORT
#define DL_BYTE(cmd, n) (((u8 *)(cmd))[(n)])
#else
#define DL_BYTE(cmd, n) ((u8)(((const u32 *)(cmd))[(n) >> 2] >> (24 - 8 * ((n) & 3))))
#endif

/**
 * Appends every triangle drawn by display list `dl` to the triangle table gCurMapTris
 * and records its bounding box: x/z in gCurMapTriXZBounds, y in gCurMapTriYBounds.
 */
void collision_addDlTris(Gfx *dl) {
    s32 i;
    Gfx *gfx;
    s32 opcode;
    s32 count;
    s32 t;
    s32 numTris;
    s32 j;
    s32 k;
    u32 addr;
    s32 m;
    /* port: a G_VTX of 32 vertices writes verts[31], and triangles read it. On the N64 it is frame padding
       (question 82) */
#ifndef NATIVE_PORT
    Vtx *verts[31];
#else
    Vtx *verts[32];
#endif
    s16 numVerts;
    s16 first;
    s16 tris[4][3];
    s16 min[3];
    s16 max[3];

    if (dl == NULL) {
        return;
    }
    count = gMapTriCollected;
    for (i = 0; GFX_OPCODE(dl[i]) != (s8)G_ENDDL; i++) {
        gfx = &dl[i];
        numTris = 0;
        opcode = GFX_OPCODE(*gfx);
        if ((opcode >> 4) == 1) {
            // Conker's G_TRI4 (opcodes 0x10-0x1F): four triangles, 5-bit vertex indices
            tris[0][0] = (gfx->words.w1 >> 25) & 0x1F;
            tris[0][1] = (gfx->words.w1 >> 20) & 0x1F;
            tris[0][2] = (gfx->words.w1 >> 15) & 0x1F;
            tris[1][0] = (gfx->words.w1 >> 10) & 0x1F;
            tris[1][1] = (gfx->words.w1 >> 5) & 0x1F;
            tris[1][2] = gfx->words.w1 & 0x1F;
            tris[2][0] = (gfx->words.w0 >> 10) & 0x1F;
            tris[2][1] = (gfx->words.w0 >> 5) & 0x1F;
            tris[2][2] = gfx->words.w0 & 0x1F;
            tris[3][0] = (gfx->words.w0 >> 23) & 0x1F;
            tris[3][1] = (gfx->words.w0 >> 18) & 0x1F;
            tris[3][2] = ((gfx->words.w1 >> 30) & 3) | ((gfx->words.w0 >> 13) & 0x1C);
            numTris = 4;
        } else if (opcode == G_TRI2) {
            tris[0][0] = (gfx->words.w0 >> 17) & 0x1F;
            tris[0][1] = (gfx->words.w0 >> 9) & 0x1F;
            tris[0][2] = (gfx->words.w0 >> 1) & 0x1F;
            tris[1][0] = (gfx->words.w1 >> 17) & 0x1F;
            tris[1][1] = (gfx->words.w1 >> 9) & 0x1F;
            tris[1][2] = (gfx->words.w1 >> 1) & 0x1F;
            numTris = 2;
        } else if (opcode == G_VTX) {
            addr = gfx->words.w1;
            if ((addr >> 24) & 0xF) {
                // segmented address: rebase through the segment table
                addr = gSegmentBases[(addr >> 24) & 0xF] + addr - (gAddingObjectTris << 24);
            }
            numVerts = ((s32)gfx->words.w0 >> 12) & 0xFF;
            first = ((s32)gfx->words.w0 >> 1) & 0x7F;
            first -= numVerts;
            // (sic) the bound is the vertex count, not first + count
            for (m = first; m < numVerts; m++) {
                verts[m] = (Vtx *)addr;
                addr += sizeof(Vtx);
            }
        } else if (opcode == G_TRI1) {
            for (k = 0; k < 3; k++) {
                tris[0][k] = DL_BYTE(gfx, k + 1) >> 1;
            }
            numTris = 1;
        }
        for (t = 0; t < numTris; t++) {
            if ((u32)verts[0] > 0x100000) {
                // matching: `opcode` doubles as the axis counter; a separate local reallocates registers
                for (opcode = 0; opcode < 3; opcode++) {
                    if (gTriBoundsFull == 0) {
                        min[opcode] = max[opcode] = verts[tris[t][0]]->v.ob[opcode];
                        for (k = 1; k < 3; k++) {
                            if (verts[tris[t][k]]->v.ob[opcode] < min[opcode]) {
                                min[opcode] = verts[tris[t][k]]->v.ob[opcode];
                            } else if (max[opcode] < verts[tris[t][k]]->v.ob[opcode]) {
                                max[opcode] = verts[tris[t][k]]->v.ob[opcode];
                            }
                            if (verts[tris[t][k]]->v.ob[opcode] < min[opcode]) {
                                min[opcode] = verts[tris[t][k]]->v.ob[opcode];
                            } else if (max[opcode] < verts[tris[t][k]]->v.ob[opcode]) {
                                max[opcode] = verts[tris[t][k]]->v.ob[opcode];
                            }
                        }
                    } else {
                        min[opcode] = -0x8000;
                        max[opcode] = 0x7FFF;
                    }
                }
            }
            for (j = 0; j < 3; j++) {
#ifdef NATIVE_PORT /* port: phase 6, cast (question 7): store the vertex address in a four-byte slot */
                gCurMapTris[count].verts[j] = (__typeof__(gCurMapTris[count].verts[j]))(size_t)verts[tris[t][j]];
#else
                gCurMapTris[count].verts[j] = verts[tris[t][j]];
#endif
            }
            gCurMapTriXZBounds[count].minx = min[0];
            gCurMapTriXZBounds[count].maxx = max[0];
            gCurMapTriXZBounds[count].minz = min[2];
            gCurMapTriXZBounds[count].maxz = max[2];
            gCurMapTriYBounds[count].min = min[1];
            gCurMapTriYBounds[count].max = max[1];
            count++;
        }
    }
    gMapTriCollected = count;
}

/** Resets the triangle counters and allocates this map's triangle-data arena (gTriArenaCursor..gTriArenaEnd). */
void collision_initTriArena(void) {
    s32 i;
    s32 size;

    gAllMapsTriCount = 0;
    gTriBoundsFull = 0;
    for (i = 0; i < 4; i++) {
        gMapTriCounts[i] = 0;
    }
    size = gTriArenaSizes[level];
    gTriArenaCursor = allocate_memory(size, 1, 0, 0);
    gTriArenaEnd = size + gTriArenaCursor;
    gTriArenaStart = gTriArenaCursor;
}

/**
 * Allocates the quadtree buffer for the current map (gQuadBuffer) and resets the node counters.
 * From US on, the buffer is doubled when the cartridge word at ROM offset 0xD24 is not the expected one.
 */
void collision_allocQuadTree(void) {
    s32 size;
#if VERSION >= VERSION_US
    u32 stat;
    s32 romWord;
#endif
    s32 i;

    size = gQuadBufferSizes[level];

#if VERSION >= VERSION_US
    __osPiGetAccess();
    stat = IO_READ(PI_STATUS_REG);
    while (stat & (PI_STATUS_IO_BUSY | PI_STATUS_DMA_BUSY)) {
        stat = IO_READ(PI_STATUS_REG);
    }
    romWord = IO_READ(D_80000308 | 0xB0000D24);
    __osPiRelAccess();

    /* Cartridge check: the ROM word at 0xB0000D24 (boot code) must be 0x98CCE31A; if not, the buffer is
       twice as large. */
    if (romWord != 0x98CCE31A) {
        size <<= 1;
    }
#endif

    gQuadBuffer = allocate_memory(size, 1, 0, 0);
    gQuadCursor = gQuadBuffer;
    gQuadNodeCount = 0;
    gQuadLeafCount = 0;
    for (i = 0; i < 4; i++) {
        gViewCameraZones[i] = 0;
    }
}

/* Empty: its address ends the tamper checksum over collision_allocQuadTree in effect_spawnAttachedBursts. */
void collision_allocQuadTreeChecksumEnd(void) {
}

/** Appends a new quadtree node (with no child or sibling) to the 4-byte-aligned end of the buffer. */
QuadNode *collision_newQuadNode(void) {
    QuadNode *node;
#if VERSION == VERSION_DEBUG
    s32 size;
#endif

    gQuadCursor = (u8 *)ALIGN4(gQuadCursor);
#if VERSION == VERSION_DEBUG
    size = gQuadBufferSizes[level];
    if (gQuadCursor + sizeof(QuadNode) >= gQuadBuffer + size) {
        gDebugStatusCode = 0xC00004B;
        debug_fatalTrap();
    }
#endif
    gQuadNodeCount++;

    node = (QuadNode *)gQuadCursor;
    node->child = 0;
    node->next = 0;

    gQuadCursor += sizeof(QuadNode);
    return node;
}

/** Appends one byte to the quadtree buffer. */
void collision_quadPutByte(u8 value) {
    *gQuadCursor++ = value;
}

/** Appends a big-endian halfword to the quadtree buffer. */
void collision_quadPutHalf(u16 value) {
#if VERSION == VERSION_DEBUG
    s32 size;

    size = gQuadBufferSizes[level];
    if (gQuadCursor + 2 >= gQuadBuffer + size) {
        gDebugStatusCode = 0xC00004B;
        debug_fatalTrap();
    }
#endif
    gQuadCursor[0] = value >> 8;
    gQuadCursor[1] = value & 0xFF;
    gQuadCursor += 2;
}

/**
 * Builds the quadtree of map `map` over its gCurMapTriCount triangles and stores the root in
 * gMapQuadTrees[map]. Optionally returns the total node count and the leaf count.
 */
void collision_buildQuadTree(s32 map, s16 *nodeCount, s16 *leafCount) {
    QuadNode *root;
    u16 *triList;
    s32 i;

    collision_selectMap(map);
    gQuadMinSplitTris = 10;
    gQuadMinSplitSize = 512;
    triList = allocate_memory((gCurMapTriCount + 1) << 1, 1, 0, 0);

    triList[0] = gCurMapTriCount;
    for (i = 0; i < gCurMapTriCount; i++) {
        triList[i + 1] = i;
    }

    root = collision_buildQuadNode(0, 0, 0x8000, 0x8000, 0, triList);
    gMapQuadTrees[map] = root;
    collision_threadQuadTree(root, NULL);
    heap_free(triList);

#if VERSION == VERSION_DEBUG
    if (gQuadBufferSizes[level] < gQuadCursor - gQuadBuffer) {
        gDebugStatusCode = 0xC00004B;
        debug_fatalTrap();
    }
#endif

    if (nodeCount != NULL) {
        *nodeCount = gQuadNodeCount;
    }
    if (leafCount != NULL) {
        *leafCount = gQuadLeafCount;
    }
}

/** Gives map `map` a single-leaf quadtree that covers the whole map and holds all its triangles. */
void collision_buildLeafQuadTree(s32 map) {
    QuadNode *root;
    u16 *triList;
    s32 i;

    collision_selectMap(map);
    root = collision_newQuadNode();

    gMapQuadTrees[map] = root;

    root->minY = -0x8000;
    root->maxY = 0x7FFF;
    root->next = 0;
    root->halfSize = 0x8000;
    root->x = 0;
    root->z = 0;
    root->child = 0;

    triList = allocate_memory((gCurMapTriCount + 1) << 1, 1, 0, 0);

    triList[0] = gCurMapTriCount;
    for (i = 0; i < gCurMapTriCount; i++) {
        triList[i + 1] = i;
    }

    collision_writeLeafTris(-0x8000, 0x8000, -0x8000, 0x8000, triList);
    heap_free(triList);
}

/**
 * Recursively builds the quadtree node centred on (x, z) with half-extents (halfX, halfZ) from the
 * triangles in `triList` (a count followed by triangle indices). A node becomes a leaf, followed in
 * the buffer by its triangle stream, when it overlaps fewer than gQuadMinSplitTris triangles or is narrower
 * than gQuadMinSplitSize; otherwise it gets four children, chained through their `next` offsets.
 */
QuadNode *collision_buildQuadNode(s32 x, s32 z, s32 halfX, s32 halfZ, s32 arg4, u16 *triList) {
    QuadNode *node;
    QuadNode *child0;
    QuadNode *child1;
    QuadNode *child2;

    s32 minY;
    s32 maxY;

    s32 minTris;
    s32 minSize;

    s32 pad; // matching: unused stack slot keeps the original frame layout
    s32 maxZ;
    s32 minZ;
    s32 maxX;
    s32 minX;
    u16 *subList;

    minTris = gQuadMinSplitTris;
    minSize = gQuadMinSplitSize;

    minX = x - halfX;
    maxX = x + halfX;
    minZ = z - halfZ;
    maxZ = z + halfZ;

    if ((collision_collectBoxTris(minX, maxX, minZ, maxZ, &minY, &maxY, triList, &subList) < minTris) || (halfX < minSize)) {
        node = collision_newQuadNode();
        gQuadLeafCount++;
        node->minY = minY;
        node->maxY = maxY;
        node->halfSize = halfX;
        node->x = x;
        node->z = z;
        node->next = 0;
        node->child = 0;
        collision_writeLeafTris(minX, maxX, minZ, maxZ, subList);
    } else {
        node = collision_newQuadNode();
        node->minY = minY;
        node->maxY = maxY;
        node->halfSize = halfX;
        node->x = x;
        node->z = z;
        node->next = 0;

        child0 = collision_buildQuadNode(x - (halfX >> 1), z - (halfZ >> 1), halfX >> 1, halfZ >> 1, 0, subList);
        node->child = (u8 *)child0 - (u8 *)node;
        child1 = collision_buildQuadNode(x - (halfX >> 1), (halfZ >> 1) + z, halfX >> 1, halfZ >> 1, 0, subList);
        child0->next = (u8 *)child1 - (u8 *)child0;
        child2 = collision_buildQuadNode((halfX >> 1) + x, z - (halfZ >> 1), halfX >> 1, halfZ >> 1, 0, subList);
        child1->next = (u8 *)child2 - (u8 *)child1;
        child2->next = (u8 *)collision_buildQuadNode((halfX >> 1) + x, (halfZ >> 1) + z, halfX >> 1, halfZ >> 1, 0, subList) - (u8 *)child2;
    }
    heap_free(subList);
    return node;
}

/**
 * Appends to the quadtree buffer the triangles of `triList` that overlap the box
 * [minX, maxX] x [minZ, maxZ], as a stream of index deltas: a byte for a delta below 0x80,
 * otherwise a big-endian halfword index with bit 15 set. The stream ends with a 0 byte.
 */
void collision_writeLeafTris(s32 minX, s32 maxX, s32 minZ, s32 maxZ, u16 *triList) {
    MeshTri *tri;
    s32 count;
    s32 index;
    s32 prev;
    s32 delta;
    s32 i;
    s32 j;
    Tri3f pos;

    prev = -1;
    count = triList[0];

    math_setTestBox(maxX - minX, 32000.0f, maxZ - minZ);

    for (i = 1; i <= count; i++) {
        index = triList[i];
        tri = &((MeshTri *)gCurMapTris)[index]; // matching: the no-op cast keeps IDO's addu operand order

        for (j = 0; j < 3; j++) {
            if ((u32)tri->verts[j] > 0x80000000) {
#ifdef NATIVE_PORT /* port: phase 6, cast (question 7): read the vertex at the address in the four-byte slot */
                pos.pts[j].x = ((Vtx *)(size_t)tri->verts[j])->v.ob[0] - (minX + maxX) / 2;
#else
                pos.pts[j].x = tri->verts[j]->v.ob[0] - (minX + maxX) / 2;
#endif
#ifdef NATIVE_PORT /* port: phase 6, cast (question 7): read the vertex at the address in the four-byte slot */
                pos.pts[j].y = ((Vtx *)(size_t)tri->verts[j])->v.ob[1];
#else
                pos.pts[j].y = tri->verts[j]->v.ob[1];
#endif
#ifdef NATIVE_PORT /* port: phase 6, cast (question 7): read the vertex at the address in the four-byte slot */
                pos.pts[j].z = ((Vtx *)(size_t)tri->verts[j])->v.ob[2] - (minZ + maxZ) / 2;
#else
                pos.pts[j].z = tri->verts[j]->v.ob[2] - (minZ + maxZ) / 2;
#endif
            } else {
                pos.pts[j].x = 0.0f;
                pos.pts[j].y = 0.0f;
                pos.pts[j].z = 0.0f;
            }
        }

        if (math_testTriBox(pos) == 0) {
            delta = index - prev;
            if (prev == -1) {
                collision_quadPutHalf(index | 0x8000);
            } else if (delta < 0x80) {
                collision_quadPutByte(delta);
            } else {
                collision_quadPutHalf(index | 0x8000);
            }
            prev = index;
        }
    }

    collision_quadPutByte(0);
}

/**
 * Collects into a new list (*subList: count, then indices) the triangles of `triList` that
 * overlap the box [minX, maxX] x [minZ, maxZ], and returns their combined y range in
 * *minY / *maxY, widened to a multiple of 2 << gScreenLayout. Returns the count.
 */
int collision_collectBoxTris(s32 minX, s32 maxX, s32 minZ, s32 maxZ, s32 *minY, s32 *maxY, u16 *triList, u16 **subList) {
    s32 i;
    s32 j;
    s32 count;
    s32 total;
    s32 index;
    u16 *out;
    MeshTri *tri;
    s32 bound;
    s32 haveRange;
    s32 result;
    s32 lowBits;
    s32 highBits;
    Tri3f pos;

    lowBits = (1 << (gScreenLayout + 1)) - 1;
    highBits = -(1 << (gScreenLayout + 1));

    math_setTestBox(maxX - minX, 32000.0f, maxZ - minZ);

    total = triList[0] + 1;
    count = 0;
    out = allocate_memory(total << 1, 1, 0, 0);
    *subList = out;
    *minY = 0;
    *maxY = 0;
    haveRange = FALSE;

    for (i = 1; i < total; i++) {
        index = triList[i];
        tri = &((MeshTri *)gCurMapTris)[index]; // matching: the no-op cast keeps IDO's addu operand order

        for (j = 0; j < 3; j++) {
            if ((u32)tri->verts[j] > 0x80000000) {
#ifdef NATIVE_PORT /* port: phase 6, cast (question 7): read the vertex at the address in the four-byte slot */
                pos.pts[j].x = ((Vtx *)(size_t)tri->verts[j])->v.ob[0] - ((minX + maxX) >> 1);
#else
                pos.pts[j].x = tri->verts[j]->v.ob[0] - ((minX + maxX) >> 1);
#endif
#ifdef NATIVE_PORT /* port: phase 6, cast (question 7): read the vertex at the address in the four-byte slot */
                pos.pts[j].y = ((Vtx *)(size_t)tri->verts[j])->v.ob[1];
#else
                pos.pts[j].y = tri->verts[j]->v.ob[1];
#endif
#ifdef NATIVE_PORT /* port: phase 6, cast (question 7): read the vertex at the address in the four-byte slot */
                pos.pts[j].z = ((Vtx *)(size_t)tri->verts[j])->v.ob[2] - ((minZ + maxZ) >> 1);
#else
                pos.pts[j].z = tri->verts[j]->v.ob[2] - ((minZ + maxZ) >> 1);
#endif
            } else {
                pos.pts[j].x = 0.0f;
                pos.pts[j].y = 0.0f;
                pos.pts[j].z = 0.0f;
            }
        }

        result = math_testTriBox(pos);
        if (result == 0) {
            count++;
            out[count] = index;

            if (haveRange) {
                bound = (gCurMapTriYBounds[index].min - lowBits) & highBits;
                if (bound < *minY) {
                    *minY = bound;
                }
                bound = ((gCurMapTriYBounds[index].max + lowBits) & highBits) + lowBits;
                if (*maxY < bound) {
                    *maxY = bound;
                }
            } else {
                haveRange = TRUE;
                *minY = (gCurMapTriYBounds[index].min - lowBits) & highBits;
                *maxY = ((gCurMapTriYBounds[index].max + lowBits) & highBits) + lowBits;
            }
        }
    }

    out[0] = count;
    return count;
}

/**
 * Threads the quadtree for traversal: every node without a sibling gets its `next` link pointed
 * at `parentNext`, the node that follows its parent (none at the root).
 */
void collision_threadQuadTree(QuadNode *node, QuadNode *parentNext) {
    s32 offset;
    QuadNode *next;
    QuadNode *child;

    // matching: for (;;) keeps the null test at the loop top; IDO rotates a plain while
    for (;;) {
        if (node == NULL) {
            return;
        }
        if (node->next == 0) {
            if (parentNext != NULL) {
                offset = (u8 *)parentNext - (u8 *)node;
            } else {
                offset = 0;
            }
            node->next = offset;
        }
        offset = node->child;
        if (offset == 0) {
            return;
        }
        child = (QuadNode *)((u8 *)node + offset);
        while (child->next != 0) {
            next = (QuadNode *)((u8 *)child + child->next);
            collision_threadQuadTree(child, next);
            child = next;
        }
        // the last child inherits this node's parentNext
        node = child;
    }
}

/**
 * Loads this map's two resources (2 * map and 2 * map + 1 of resource table 5) and hands them to
 * func_150183D0 with a row stride of ceil(gMap0QuadNodeCount / 8) bytes, rounded up to 16. Clears
 * D_800BE5D0 when the map has no such resource.
 */
void collision_loadQuadNodeBitmap(void) {
    s32 width;
    s32 height;
    u8 *res0;
    s32 *res1;

    width = gMap0QuadNodeCount;
    height = gMap0QuadLeafCount;

    gQuadNodeBitmapStride = (((width + 7) / 8) + 15) & 0xFFF0;
    res0 = rom_loadPath(NULL, 2, 5, level * 2);
    res1 = rom_loadPath(NULL, 2, 5, level * 2 + 1);
    if (res0 == NULL) {
        D_800BE5D0 = 0;
    } else {
        func_150183D0(gQuadNodeBitmapStride, height, res0, res1);
        heap_free(res1);
    }
}

/** Starts collecting the triangles of map `map`. */
void collision_beginMapTris(s32 map) {
    gMapTriCollected = 0;
    collision_selectMap(map);
}

/** Records the number of triangles collected for map `map`. */
void collision_endMapTris(s32 map) {
    gMapTriCounts[map] = gMapTriCollected;
    gCurMapTriCount = gMapTriCollected;
    gAllMapsTriCount += gMapTriCollected;
}

/** Adds the triangle count of display list `dl` to the running count. */
void collision_addDlTriCount(Gfx *dl) {
    gMapTriCollected += collision_countDlTris(dl);
}

/**
 * Carves the current map's triangle table (gMapTriTables), x/z bounds (gMapTriXZBounds) and
 * y bounds (gMapTriYBounds) out of the triangle-data arena, sized for the counted triangles.
 */
void collision_allocMapTriTables(void) {
    s32 count;
    s32 map;

#if VERSION >= VERSION_US
    gMapTriTables[gCurMap] = gTriArenaCursor = (u8 *)ALIGN4(gTriArenaCursor);
#else
    gTriArenaCursor = (u8 *)ALIGN4(gTriArenaCursor);
    count = gMapTriCollected;
    if (gTriArenaEnd < gTriArenaCursor + count * (sizeof(MeshTri) + sizeof(XZRange) + sizeof(YRange))) {
        gDebugStatusCode = 0xC00004A;
        debug_fatalTrap();
    }
    gMapTriTables[gCurMap] = gTriArenaCursor;
#endif
    count = gMapTriCollected;
    map = gCurMap;
    gTriArenaCursor += count * sizeof(MeshTri);
    gMapTriXZBounds[map] = gTriArenaCursor;
    gTriArenaCursor += count * sizeof(XZRange);
    gMapTriYBounds[map] = gTriArenaCursor;
    gTriArenaCursor += count * sizeof(YRange);
    collision_selectMap(map);
    gMapTriCollected = 0;
}

/** Returns the number of triangles drawn by display list `dl` (G_TRI1, G_TRI2 and Conker's G_TRI4). */
s32 collision_countDlTris(Gfx *dl) {
    s32 i;
    s32 numTris;
    s32 opcode;

    if (dl == NULL) {
        return 0;
    }
    i = 0;
    numTris = 0;
    for (opcode = GFX_OPCODE(*dl); opcode != (s8)G_ENDDL; opcode = GFX_OPCODE(dl[i])) {
        i++;
        if ((opcode >> 4) == 1) {
            numTris += 4;
        } else if (opcode == G_TRI2) {
            numTris += 2;
        } else if (opcode == G_TRI1) {
            numTris += 1;
        }
    }
    return numTris;
}

/** Returns the largest per-map triangle count (gMapTriCounts[0..3]). */
s32 collision_getMaxMapTriCount(void) {
    s32 i;
    s32 count;
    s32 highest;

    highest = gMapTriCounts[0];

    for (i = 1; i < 4; i++) {
        count = gMapTriCounts[i];
        if (highest < count) {
            highest = count;
        }
    }

    return highest;
}


// matching: these stay macros; naming them as locals changes the frame and register allocation
#define CMD (dl + (j << 3)) // command j of the display list, as bytes
#define W0 (*(s32 *)CMD)
#define W1 (*(s32 *)(CMD + 4))
#define RUNS (&gModelVtxRuns[map])
#define TRIS (&gModelTris[map])

/**
 * Builds map `map`'s vertex runs (gModelVtxRuns[map], gModelVtxRunCounts[map] of them, sorted by address)
 * and triangle list (gModelTris[map]) by walking its display list. Returns 1 when out of memory.
 */
s32 collision_buildVertexRuns(s32 map) {
    VtxRun *run;
    s32 vaddr;
    s32 numLists;
    u32 vtxIndex;
    s32 i;
    s32 j;
    s32 k;
    s32 m;
    s32 count;
    s32 numRuns;
    s32 numTris;
    u32 mtxIndex;
    s8 *dl;
    s32 base;
    s32 verts[32];
    s8 *list;
    s32 opcode;

    mtxIndex = 0;
    if (*RUNS != NULL) {
        return 0;
    }
    numLists = 1;
    count = 0;
    for (i = 0; i < numLists; i++) {
#ifdef NATIVE_PORT /* port: phase 6, cast (question 7): read the display list address from a model table word */
        list = (s8 *)(size_t)gModelDlParts[map][i]; // the display list read as bytes
#else
        list = (s8 *)gModelDlParts[map][i]; // the display list read as bytes
#endif
        j = 0;
        while (GFX_OPCODE(list[j << 3]) != (s8)G_ENDDL) {
            if (GFX_OPCODE(list[j << 3]) == G_VTX) {
                count++;
            }
            j++;
        }
    }
    *RUNS = (VtxRun *)allocate_memory(count * sizeof(VtxRun), 1, 0, 2);
    if (*RUNS == NULL) {
        return 1;
    }
    *TRIS = (VtxTri *)allocate_memory(gModelTriCounts[map] * sizeof(VtxTri), 1, 0, 2);
    if (*TRIS == NULL) {
        heap_free(*RUNS);
        *RUNS = NULL;
        return 1;
    }
    numRuns = 0;
    numTris = 0;
    base = (s32)gModelData[map];
    for (i = 0; i < numLists; i++) {
#ifdef NATIVE_PORT /* port: phase 6, cast (question 7): read the display list address from a model table word */
        dl = (s8 *)(size_t)gModelDlParts[map][i];
#else
        dl = (s8 *)gModelDlParts[map][i];
#endif
        j = 0;
        while (GFX_OPCODE(*CMD) != (s8)G_ENDDL) {
            opcode = DL_BYTE(CMD, 0);
            k = 0;
            if (opcode == G_VTX) {
                s32 first;

                count = (W0 >> 12) & 0xFF;
                first = (W0 >> 1) & 0x7F;
                first -= count;
                vaddr = (W1 & 0xFFFFFF) - 0x38;
                vtxIndex = (u32)((W1 - 0x38) & 0xFFFFFF) >> 4;
                for (k = 0; k < count; k++) {
                    verts[k + first] = (k << 4) + vaddr;
                }
                if (numRuns != 0 && base + vtxIndex * 16 == (u32)(*RUNS)[numRuns - 1].start + (*RUNS)[numRuns - 1].count * 16 &&
                    mtxIndex == (*RUNS)[numRuns - 1].mtxIndex) {
                    (*RUNS)[numRuns - 1].count += count;
                } else {
                    (*RUNS)[numRuns].start = (Vtx *)(vtxIndex * 16 + base);
                    (*RUNS)[numRuns].mtxIndex = mtxIndex;
                    (*RUNS)[numRuns].count = count;
                    numRuns++;
                }
            } else if (opcode == G_MTX) {
                mtxIndex = (u32)W1 & 0xFFFFFF;
                mtxIndex >>= 6;
            } else if (opcode == G_TRI1) {
                for (k = 0; k < 3; k++) {
                    vaddr = DL_BYTE(CMD, k + 1); // matching: vertex index byte reuses vaddr
                    (*TRIS)[numTris].v[k] = verts[vaddr >> 1];
                }
                numTris++;
            } else if (opcode == G_TRI2) {
                for (m = 0; m < 2; m++) {
                    for (k = 0; k < 3; k++) {
                        vaddr = DL_BYTE(CMD + m * 4, k + 1);
                        (*TRIS)[numTris].v[k] = verts[vaddr >> 1];
                    }
                    numTris++;
                }
            } else if ((opcode >> 4) == 1) {
                s32 tri[3];

                for (m = 0; m < 4; m++) {
                    if (m == 0) {
                        tri[0] = (W1 >> 25) & 0x1F;
                        tri[1] = (W1 >> 20) & 0x1F;
                        tri[2] = (W1 >> 15) & 0x1F;
                    } else if (m == 1) {
                        tri[0] = (W1 >> 10) & 0x1F;
                        tri[1] = (W1 >> 5) & 0x1F;
                        tri[2] = W1 & 0x1F;
                    } else if (m == 2) {
                        tri[0] = (W0 >> 10) & 0x1F;
                        tri[1] = (W0 >> 5) & 0x1F;
                        tri[2] = W0 & 0x1F;
                    } else {
                        tri[0] = (W0 >> 23) & 0x1F;
                        tri[1] = (W0 >> 18) & 0x1F;
                        tri[2] = ((W0 >> 13) & 0x1C) | ((W1 >> 30) & 3);
                    }
                    for (k = 0; k < 3; k++) {
                        (*TRIS)[numTris].v[k] = verts[tri[k]];
                    }
                    numTris++;
                }
            }
            j++;
        }
    }
    gModelVtxRunCounts[map] = numRuns;
    // gnome sort of the runs by address
    // matching: for (;;) + break keeps the test at the loop top; IDO rotates a plain while
    j = 1;
    for (;;) {
        if (j >= gModelVtxRunCounts[map]) {
            break;
        }
        run = &(*RUNS)[j];
        if (run->start < run[-1].start) {
            VtxRun swap;

            swap = *run;
            *run = run[-1];
            (*RUNS)[j - 1] = swap;
            if (j >= 2) {
                j--;
            }
        } else {
            j++;
        }
    }
    return 0;
}
#undef DL_BYTE
#undef RUNS
#undef TRIS
#undef W1
#undef W0
#undef CMD
