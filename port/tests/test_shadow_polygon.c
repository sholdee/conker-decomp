/* shadow_emitClippedPolygon copies each ShadowVtx corner of a ground polygon into a ClipVtx. Both are 0x14 bytes on the
   N64. ShadowVtx holds a pointer, so it is 0x20 bytes at 64 bits. A walk over the corners with a ClipVtx pointer then
   reads the wrong position from the second corner on, and the shadow on the ground falls apart. The 32-bit builds pass
   either way. */
#include <stdio.h>
#include "conker/gfx.h"
#include "conker/shadow.h"

/* The clip planes: the .bss of shadowfaces.s, which the test does not link. */
f32 D_800D3688;
f32 D_800D368C;
extern f32 gShadowAlpha;

#define CORNERS 4

int main(void) {
    /* Inside all six planes, so each corner keeps its place and its values. */
    static const f32 position[CORNERS][3] = {
        { -40.0f, -30.0f, -102.0f }, { 50.0f, -60.0f, -204.0f }, { 20.0f, 25.0f, -51.0f }, { -70.0f, 80.0f, -102.0f },
    };
    /* 1024 - x * 1020 / z, 1024 + y * 1020 / z, and the alpha that fades from 128 at z 0 to 0 at z -256. */
    static const s32 expected[CORNERS][3] = {
        { 624, 1324, 77 }, { 1274, 1324, 26 }, { 1424, 524, 102 }, { 324, 224, 77 },
    };
    static s16 model[CORNERS][3];
    static ShadowVtx in[CORNERS];
    static Vtx out[26];
    s32 quadEnd[5];
    s32 count;
    int failed = 0;

    D_800D3688 = -256.0f;
    D_800D368C = 0.0f;
    gShadowAlpha = 128.0f;
    for (int i = 0; i < CORNERS; i++) {
        for (int k = 0; k < 3; k++) {
            model[i][k] = (s16)(100 * i + k + 1);
        }
        in[i].x = position[i][0];
        in[i].y = position[i][1];
        in[i].z = position[i][2];
        in[i].model = model[i];
    }
    for (int corners = 3; corners <= CORNERS; corners++) {
        count = shadow_emitClippedPolygon(in, corners, 26, out, quadEnd, 0);
        if (count != corners || quadEnd[0] != 0 || quadEnd[1] != corners || quadEnd[4] != corners) {
            fprintf(stderr, "%d corners: %d vertices, ranges end at %d and %d\n", corners, count, quadEnd[1], quadEnd[4]);
            failed = 1;
            continue;
        }
        for (int i = 0; i < corners; i++) {
            const Vtx_t *v = &out[i].v;

            if (v->ob[0] != model[i][0] || v->ob[1] != model[i][1] || v->ob[2] != model[i][2] ||
                v->tc[0] != expected[i][0] || v->tc[1] != expected[i][1] || v->cn[3] != expected[i][2]) {
                fprintf(stderr, "corner %d of %d: model %d %d %d, texture %d %d, alpha %d; expected %d %d %d, %d %d, %d\n",
                        i, corners, v->ob[0], v->ob[1], v->ob[2], v->tc[0], v->tc[1], v->cn[3], model[i][0], model[i][1],
                        model[i][2], (int)expected[i][0], (int)expected[i][1], (int)expected[i][2]);
                failed = 1;
            }
        }
    }
    return failed;
}
