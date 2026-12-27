/*
 * ActorHitMesh/actorhitmesh.s (US). Build the animated collision vertices
 * and triangle bounds while another actor is within range.
 */
#include "port/memory.h"
#include <ultra64.h>
#include <xmmintrin.h>
#include "structs.h"
#include "conker/actor.h"
#include "conker/collision.h"
#include "conker/heap.h"
#include "conker/model.h"
#include "shared.h"
#include <stdint.h>

static f32 squareSingle(f32 x, unsigned rounding) {
    f32 square = x * x;
    if (rounding == _MM_ROUND_UP && square == 0.0f && x != 0.0f) {
        return 0x1p-126f;
    }
    return square;
}

static int hasNearbyActor(const Actor *actor, unsigned rounding) {
    f32 radiusSquared = squareSingle(actor->cull_radius_xz, rounding);
    keepFloat(radiusSquared);
    /* The scan ends at movement_obj + 0x4F4C bytes, before slot 25. */
    for (const Actor *other = movement_obj; other != movement_obj + 25; other++) {
        if (other != actor && other->type != 0) {
            f32 dx = addSingle(other->xpos, -actor->xpos, rounding);
            f32 dz = addSingle(other->zpos, -actor->zpos, rounding);
            if (squareSingle(dx, rounding) + squareSingle(dz, rounding) <= radiusSquared) {
                return 1;
            }
        }
    }
    return 0;
}

static void freeHitArray(s32 *field) {
    void *allocation = port_hostPtr((uint32_t)*field);
    *field = 0;
    if (allocation != NULL) {
        heap_free(allocation);
    }
}

static int ensureHitArray(s32 *field, s32 size) {
    if (*field == 0) {
        *field = (s32)(uintptr_t)allocate_memory(size, 1, 1, 2);
    }
    return *field != 0;
}

/* A run of gModelVtxRuns as the heap places it. collision_buildVertexRuns (quadtree.c) allocates the runs with
 * alignment class 0, so the heap aligns them to 4 bytes only, and at 64 bits (where the Vtx pointer makes VtxRun
 * 8-aligned) an array can start at 4 mod 8: an access through VtxRun * assumes 8 there, and the sanitizer stops
 * at it. HeapVtxRun is the same struct with the alignment that the heap gives (4 bytes). */
typedef VtxRun HeapVtxRun __attribute__((aligned(4)));

/* Each run uses one bone. The output is contiguous even when runs have
 * different source addresses. Only the first six bytes of each Vtx change. */
static void transformHitVertices(Actor *actor, const HeapVtxRun *run, u32 runCount, unsigned rounding) {
    Vtx *dst = (Vtx *)port_hostPtr((uint32_t)actor->hit_vtx_array);
    do {
        for (u32 i = 0; i != (u32)run->count; i++, dst++) {
            const s16 *src = run->start[i].v.ob;
            f32 (*bone)[4] = actor->ob_matrix_ptr[run->mtxIndex];
            f32 x = src[0], y = src[1], z = src[2];
            for (int axis = 0; axis < 3; axis++) {
                /* A nonzero integer coordinate times a normal coefficient cannot be tiny. */
                f32 xy = addSingle(bone[0][axis] * x, bone[1][axis] * y, rounding);
                f32 zt = addSingle(bone[2][axis] * z, bone[3][axis], rounding);
                dst->v.ob[axis] = (s16)cvtws(addSingle(xy, zt, rounding));
            }
        }
        run++;
    } while (--runCount != 0);
}

static void buildHitBounds(Actor *actor, const VtxTri *tri, u32 triCount) {
    const u8 *base = (const u8 *)port_hostPtr((uint32_t)actor->hit_vtx_array);
    s16 *xz = (s16 *)port_hostPtr((uint32_t)actor->hit_box_array);
    s16 *y = (s16 *)port_hostPtr((uint32_t)actor->hit_ylimit_array);
    do {
        const s16 *a = (const s16 *)(base + tri->v[0]);
        const s16 *b = (const s16 *)(base + tri->v[1]);
        const s16 *c = (const s16 *)(base + tri->v[2]);
        s16 min[3], max[3];
        for (int axis = 0; axis < 3; axis++) {
            min[axis] = a[axis] < b[axis] ? a[axis] : b[axis];
            max[axis] = a[axis] > b[axis] ? a[axis] : b[axis];
            if (c[axis] < min[axis]) {
                min[axis] = c[axis];
            }
            if (c[axis] > max[axis]) {
                max[axis] = c[axis];
            }
        }
        xz[0] = min[0];
        xz[1] = min[2];
        xz[2] = max[0];
        xz[3] = max[2];
        y[0] = min[1];
        y[1] = max[1];
        xz += 4;
        y += 2;
        tri++;
    } while (--triCount != 0);
}

void collision_updateActorHitMesh(Actor *actor) {
    u8 model = actor->character_type;
    unsigned rounding = _MM_GET_ROUNDING_MODE();
    if (actor->type != 0 && actor->ob_matrix_ptr != NULL && (actor->noshove & 0x4000) &&
        gModelVtxRuns[model] != NULL && hasNearbyActor(actor, rounding)) {
        if (ensureHitArray(&actor->hit_vtx_array, gModelVertexCounts[model] * 16) &&
            ensureHitArray(&actor->hit_box_array, gModelTriCounts[model] * 8) &&
            ensureHitArray(&actor->hit_ylimit_array, gModelTriCounts[model] * 4)) {
            transformHitVertices(actor, gModelVtxRuns[model], gModelVtxRunCounts[model], rounding);
            buildHitBounds(actor, gModelTris[model], gModelTriCounts[model]);
            return;
        }
    }
    freeHitArray(&actor->hit_vtx_array);
    freeHitArray(&actor->hit_box_array);
    freeHitArray(&actor->hit_ylimit_array);
}
