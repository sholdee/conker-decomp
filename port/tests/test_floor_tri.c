/*
 * The floor triangle of a sprite or a ground hit. A world mesh triangle (MeshTri) holds three
 * four-byte vertex addresses. particle_layQuadOnFloor and effect_scatterGroundHits get such a triangle from the
 * floor query and pass it on to readers that take three native vertex pointers (shadow_getTriSlopes and
 * effect_sprayDebris). effect_spawnGroundImpactsUnder passes those readers three native pointers to its stack.
 *
 * The test puts a sloped triangle at a low address, as the game's memory is, and gives the floor queries a packed
 * MeshTri for it. Then it checks that the quad laid from the packed triangle equals the quad laid from three native
 * pointers to a copy of the vertices on the stack, and that the ground hit passes the right three vertices on. On a
 * 64-bit host the native pointers are eight bytes, so a packed triangle read as pointers fails here.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include "conker/collision.h"
#include "conker/effect.h"
#include "conker/particle.h"

#define LOW_PAGE ((void *)0x10000000)

static MeshTri *packedTri;
static Vtx *lowVerts;

/* The floor queries: each finds the packed triangle, with the floor at y 0. */
void collision_findFloor(void **outTri, Vec3s *outVerts, f32 *outFloorY, f32 *outPropFloorY, u32 *outFlags,
                         s16 *outType, f32 x, f32 y, f32 z, f32 refY, u16 group, Actor *obj) {
    (void)outVerts, (void)outPropFloorY, (void)outType, (void)x, (void)y, (void)z, (void)refY, (void)group, (void)obj;
    *outTri = packedTri;
    *outFloorY = 0.0f;
    *outFlags = 0;
}

s32 collision_findMeshFloorNear(s32 x, s32 y, s32 z, s32 *outTri) {
    (void)x, (void)y, (void)z;
    *outTri = (s32)(size_t)packedTri;
    return 0;
}

s32 collision_getSurfaceType(s32 flags) {
    return flags & 0x1F;
}

s32 math_randomU8(void) {
    return 0;
}

MeshTri *gCurMapTris;
s32 gCurMapTriCount;
u32 *gMeshTriMaterials;
static u32 materials[1] = { 5 };

static int impacts;
void effect_spawnMaterialImpact(f32 x, f32 y, f32 z, s32 size, s32 material, s16 **tri, s32 slot) {
    int i, j;

    (void)x, (void)y, (void)z, (void)size, (void)slot;
    if (material != 5 || tri == NULL) {
        fprintf(stderr, "ground hit: material %d, triangle %p\n", (int)material, (void *)tri);
        exit(1);
    }
    for (i = 0; i < 3; i++) {
        for (j = 0; j < 3; j++) {
            if (tri[i][j] != lowVerts[i].v.ob[j]) {
                fprintf(stderr, "ground hit: vertex %d coordinate %d is %d, expected %d\n", i, j, tri[i][j],
                        lowVerts[i].v.ob[j]);
                exit(1);
            }
        }
    }
    impacts++;
}

static void setVertex(Vtx *v, s16 x, s16 y, s16 z) {
    memset(v, 0, sizeof(*v));
    v->v.ob[0] = x;
    v->v.ob[1] = y;
    v->v.ob[2] = z;
}

int main(void) {
    u8 *page = mmap(LOW_PAGE, 0x1000, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
    Vtx stackVerts[3];
    Vec3s *native[3];
    Vtx fromPacked[4];
    Vtx fromNative[4];
    s32 packedResult, nativeResult;
    int i;

    if (page != LOW_PAGE) {
        fprintf(stderr, "cannot map the low page\n");
        return 1;
    }
    lowVerts = (Vtx *)page;
    packedTri = (MeshTri *)(page + 0x100);
    /* A sloped triangle, so that both slopes are nonzero. */
    setVertex(&lowVerts[0], 0, 0, 0);
    setVertex(&lowVerts[1], 0, 40, 100);
    setVertex(&lowVerts[2], 100, 20, 0);
    for (i = 0; i < 3; i++) {
        packedTri->verts[i] = (__typeof__(packedTri->verts[i]))(size_t)&lowVerts[i];
        stackVerts[i] = lowVerts[i];
        native[i] = (Vec3s *)&stackVerts[i];
    }

    /* The sprite: laid from the packed triangle (particle_layQuadOnFloor) and from native pointers. */
    memset(fromPacked, 0, sizeof(fromPacked));
    memset(fromNative, 0, sizeof(fromNative));
    packedResult = particle_layQuadOnFloor(fromPacked, 30.0f, 50.0f, 20.0f, 45.0f, 0, 24, 32);
    nativeResult = particle_layQuadOnTri(fromNative, native, 30.0f, 0.0f, 20.0f, 45.0f, 24, 32);
    if (packedResult != 1 || nativeResult != 1) {
        fprintf(stderr, "sprite: packed %d, native %d, expected 1\n", (int)packedResult, (int)nativeResult);
        return 1;
    }
    if (memcmp(fromPacked, fromNative, sizeof(fromPacked)) != 0) {
        fprintf(stderr, "sprite: the quad from the packed triangle differs from the quad from native pointers\n");
        return 1;
    }
    if (fromPacked[0].v.ob[1] == fromPacked[2].v.ob[1] && fromPacked[1].v.ob[1] == fromPacked[3].v.ob[1]) {
        fprintf(stderr, "sprite: the quad does not follow the slope\n");
        return 1;
    }

    /* The ground hit: effect_scatterGroundHits passes the packed triangle's vertices on. */
    gCurMapTris = packedTri;
    gCurMapTriCount = 1;
    gMeshTriMaterials = materials;
    effect_scatterGroundHits(2);
    if (impacts != 2) {
        fprintf(stderr, "ground hit: %d impacts, expected 2\n", impacts);
        return 1;
    }
    printf("floor triangle: packed and native sprite quads match; ground hits pass 3 vertices\n");
    return 0;
}
