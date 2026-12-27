/*
 * The C versions of the hand-written shadow_projectLevelFaces and shadow_projectPropFaces (conker/src/game/Shadow/ShadowFaces/shadowfaces.s;
 * ADR 0008), with its helper shadow_clipCodeVertex. The equivalence tool (port/tools/equiv, spec shadowfaces.py)
 * compares it with the original. The .bss of shadowfaces.s stays where port/tools/genstubs.py puts it, at its N64
 * layout, because game code reads it too (realtimeshadow.c).
 *
 * The routine projects the level faces that the caller marked in a bitmap into the light's view, for a shadow:
 *
 * 1. It walks the bitmap a word at a time, from `bits` up to gShadowFaceBitsEnd. A zero word skips 32 faces. In
 *    another word, it tests the bits from bit 0, and the face index advances by one for each bit.
 * 2. For a marked face, it tests the face's x/z bounds (gCurMapTriXZBounds: min x, min z, max x, max z) against the
 *    shadow's area (gShadowAreaMinX to gShadowAreaMaxZ).
 * 3. It projects the three vertices of the face (gShadowFaceTris, three pointers to s16 x, y, z) with the matrix and
 *    gives each one a clip code (clipCode). If one plane has all three vertices outside, the face is dropped.
 * 4. It drops a face that does not face the light: the cross product of two edges in x and y.
 * 5. It writes the three vertices to out: x, y and z in the light's view, the vertex pointer and the clip code. Then
 *    it moves out on, unless out has reached end. Then the routine returns the last out before that face: the face
 *    that reaches end is written, but not counted.
 *
 * What the original does that the C must keep:
 * - It loads the bitmap word at gShadowFaceBitsEnd before its end test. That word is past the caller's bitmap when
 *   the last marked face is in word 186 (shadow_gatherLevelFaces). The N64 ignores the value. The C tests first, so
 *   the host does not read past the caller's array.
 * - It writes a face before it compares out with end, so the first face is written even when out is at or past end
 *   at the entry. The compare is signed (`slt`).
 * - The face index is a 16-bit value at the end of a word: `andi 0xFFE0`.
 * - The sign of x in the clip code is the sign bit of x before the scale (`mfc1`, then `bltzl`), and the sign of y
 *   is the sign bit of y after its scale. So -0.0 counts as negative.
 * - The helper keeps the scales, the two planes and twelve matrix elements in $f16 to $f31 across its calls (FR=1),
 *   and gives its results in $f13 to $f15 and $t3. port/tools/hasmtrace/shadowprobe.py measured these registers in
 *   the reference attract run.
 */
#include "port/memory.h"
#include <ultra64.h>
#include <string.h>
#include "structs.h"
#include "conker/collision.h"
#include "conker/gfx.h"
#include "conker/shadow.h"
#include "shared.h"
#include <stdint.h>

extern s32 gShadowAreaMinX, gShadowAreaMaxX, gShadowAreaMinZ, gShadowAreaMaxZ;

extern s32 D_800DF0E4; /* number of props collected by shadow_gatherObjectFaces */

typedef struct {
    const s16 *bounds;
    MeshTri *tris;
    s32 minX, maxX, minZ, maxZ;
    f32 scaleX, scaleY, farZ, nearZ; /* $f16 to $f19 */
    f32 m[12];                       /* $f20 to $f31: elements 0, 1, 2, 4, 5, 6, 8, 9, 10, 12, 13, 14 */
} Proj;

static u32 bitsOf(f32 f) {
    u32 b;
    memcpy(&b, &f, 4);
    return b;
}

/* shadow_clipCodeVertex: the vertex at v in the light's view (x and y scaled, z the depth) and its clip code: 0x10
   at or in front of the near plane, else 0x20 at or behind the far plane; then, if |x| > -z, 2 for a negative x
   (before the scale) or 8; if |y| > -z, 4 for a negative y (after the scale) or 1. The original also ANDs the code
   into $s2. */
static u32 clipCode(const s16 *v, const Proj *p, f32 out[3]) {
    const f32 *m = p->m;
    f32 x = (f32)v[0], y = (f32)v[1], z = (f32)v[2];
    f32 depth = x * m[2] + m[11] + y * m[5] + z * m[8];
    f32 lx = x * m[0] + m[9] + y * m[3] + z * m[6];
    f32 ly, sx, sy, limit;
    u32 code;
    if (depth <= p->nearZ) {
        code = 0x10;
    } else if (p->farZ <= depth) {
        code = 0x20;
    } else {
        code = 0;
    }
    ly = x * m[1] + m[10] + y * m[4] + z * m[7];
    sx = lx * p->scaleX;
    sy = ly * p->scaleY;
    limit = -depth;
    if (!(__builtin_fabsf(sx) <= limit)) {
        code |= (s32)bitsOf(lx) < 0 ? 2 : 8;
    }
    if (!(__builtin_fabsf(sy) <= limit)) {
        code |= (s32)bitsOf(sy) < 0 ? 4 : 1;
    }
    out[0] = sx;
    out[1] = sy;
    out[2] = depth;
    return code;
}

static void initProjection(Proj *p, const f32 *mtx) {
    static const u8 kElem[12] = { 0, 1, 2, 4, 5, 6, 8, 9, 10, 12, 13, 14 };
    s32 i;

    p->bounds = (const s16 *)gCurMapTriXZBounds;
    p->tris = gShadowFaceTris;
    p->minX = gShadowAreaMinX;
    p->maxX = gShadowAreaMaxX;
    p->minZ = gShadowAreaMinZ;
    p->maxZ = gShadowAreaMaxZ;
    p->scaleX = gShadowProjScaleX;
    p->scaleY = gShadowProjScaleY;
    p->farZ = D_800D368C;
    p->nearZ = D_800D3688;
    for (i = 0; i < 12; i++) {
        p->m[i] = mtx[kElem[i]];
    }
}

/* Level triangles contain vertex addresses. Prop triangles hold offsets from the object's transformed vertex
   block. Both entries write the last triangle in full before checking the signed end pointer. */
static int projectFace(const Proj *p, u32 face, u32 vertexBase, ShadowVtx **cursor, ShadowVtx *end) {
    const s16 *b = p->bounds + face * 4;
    const MeshTri *tri;
    s16 *model[3];
    f32 v[3][3], ex, fx, ey, fy;
    u32 code[3];
    ShadowVtx *out = *cursor;
    s32 i;

    if (p->maxX < b[0] || p->maxZ < b[1] || b[2] < p->minX || b[3] < p->minZ) {
        return 1;
    }
    tri = &p->tris[face];
    for (i = 0; i < 3; i++) {
        model[i] = (s16 *)port_hostPtr(vertexBase + (u32)(uintptr_t)tri->verts[i]);
        code[i] = clipCode(model[i], p, v[i]);
    }
    if ((0xFF & code[0] & code[1] & code[2]) != 0) {
        return 1;
    }
    ex = v[0][0] - v[1][0];
    fx = v[0][0] - v[2][0];
    ey = v[0][1] - v[1][1];
    fy = v[0][1] - v[2][1];
    if (fy * ex <= fx * ey) {
        return 1;
    }
    for (i = 0; i < 3; i++) {
        out[i].x = v[i][0];
        out[i].y = v[i][1];
        out[i].z = v[i][2];
        out[i].model = model[i];
        out[i].unk10 = (s32)code[i];
    }
    if ((s32)(u32)(uintptr_t)(out + 3) >= (s32)(u32)(uintptr_t)end) {
        return 0;
    }
    *cursor = out + 3;
    return 1;
}

ShadowVtx *shadow_projectLevelFaces(u32 *bits, ShadowVtx *out, f32 *mtx, ShadowVtx *end) {
    Proj p;
    u32 *endBits = gShadowFaceBitsEnd;
    u32 face = 0;
    initProjection(&p, mtx);
    while (bits != endBits) {
        u32 word = *bits++;
        if (word == 0) {
            face += 32;
            continue;
        }
        for (;;) {
            u32 bit = word & 1;
            word >>= 1;
            if (bit && !projectFace(&p, face, 0, &out, end)) {
                return out;
            }
            if (word == 0) {
                face = (face + 32) & 0xFFE0;
                break;
            }
            face++;
        }
    }
    return out;
}

ShadowVtx *shadow_projectPropFaces(u16 *props, ShadowVtx *out, f32 *mtx, ShadowVtx *end) {
    Proj p;
    u16 *propsEnd = props + D_800DF0E4;
    initProjection(&p, mtx);
    do {
        u16 id = *props++;
        u32 vertexBase = (u32)(uintptr_t)blockSlotLoad(&gObjectBlocks[id]);
        u32 face = db_Object_array[id].firstTri;
        u32 endFace = face + db_Object_array[id].numTris;
        do {
            if (!projectFace(&p, face, vertexBase, &out, end)) {
                return out;
            }
        } while (++face != endFace);
    } while (props != propsEnd);
    return out;
}
