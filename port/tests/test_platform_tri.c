/*
 * The platform of actor_movePointWithPlatform with no model. A platform actor whose slot was cleared
 * has the model id 0xFF. The game then reads gModelTris[255], and the table has 187 entries. On the N64 that word is
 * gModelSavedTexCoords[67], which is always NULL, so the function returns. On the port another table lies there.
 *
 * The test runs the game's objectupdate.c, built with the game's flags. Its gModelTris has more words behind it, and
 * none of them is NULL. The platform with no model must leave the point as it is. The test also checks a model with no
 * triangles, and a platform that moves the point.
 */
#include <ultra64.h>
#include "structs.h"
#include "conker/actor.h"
#include "conker/collision.h"
#include "conker/math.h"
#include "conker/model.h"
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

/* gModelTris is the first 187 words of this table. */
VtxTri *testTris[256];
__asm__(".globl gModelTris\n.set gModelTris, testTris\n");
u8 *gModelData[187];
VtxRun *gModelVtxRuns[187];
u16 gModelVtxRunCounts[187];

void math_transformPoint(MtxF m, f32 x, f32 y, f32 z, f32 *outX, f32 *outY, f32 *outZ) {
    *outX = x + m[3][0], *outY = y + m[3][1], *outZ = z + m[3][2];
}

static void onFault(int sig) {
    static const char text[] = "actor_movePointWithPlatform used a word past gModelTris as a pointer\n";
    (void)sig;
    if (write(1, text, sizeof(text) - 1) < 0) _exit(2);
    _exit(1);
}

static int move(const char *name, int model, f32 dx, f32 dy, f32 dz) {
    static Actor platform;
    static MtxF before, now;
    f32 x = 10.0f, y = 0.0f, z = 10.0f;

    memset(&platform, 0, sizeof(platform));
    platform.character_type = model;
    now[3][0] = 5.0f, now[3][1] = 6.0f, now[3][2] = 7.0f;
    platform.prevBones = &before;
    platform.ob_matrix_ptr = &now;
    actor_movePointWithPlatform(&platform, &x, &y, &z, 0);
    if (x != 10.0f + dx || y != dy || z != 10.0f + dz) {
        printf("%s: the point is at %g, %g, %g\n", name, (double)x, (double)y, (double)z);
        return 1;
    }
    return 0;
}

int main(void) {
    static Vtx vertices[3];
    static VtxTri triangle = { { 0, sizeof(Vtx), 2 * sizeof(Vtx) } };
    static VtxRun run = { vertices, 3, 0 };
    int i, failed;

    for (i = 187; i < 256; i++) testTris[i] = (VtxTri *)0x359;
    vertices[1].v.ob[0] = 100;
    vertices[2].v.ob[2] = 100;
    testTris[1] = &triangle;
    gModelData[1] = (u8 *)vertices;
    gModelVtxRuns[1] = &run;
    gModelVtxRunCounts[1] = 1;
    signal(SIGSEGV, onFault);
    failed = move("a platform that moves", 1, 5.0f, 6.0f, 7.0f) + move("a model with no triangles", 2, 0.0f, 0.0f, 0.0f);
    failed += move("a platform with no model", 0xFF, 0.0f, 0.0f, 0.0f);
    if (failed == 0) printf("platform_tri: ok (%d-bit)\n", (int)sizeof(void *) * 8);
    return failed != 0;
}
