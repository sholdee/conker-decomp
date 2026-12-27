/*
 * The named stop of anim_buildBoneMatrices (src/asm/bonematrices.c): a channel that
 * actor_loadAnimFrames did not load (frame size 0), with an old frameBuf, whose decode takes bits.
 *
 *     test_framecheck CHANNEL
 *
 * CHANNEL 0: channel 0 is skipped. CHANNEL 1: channel 0 is loaded, a blend is in progress, and channel 1 is skipped.
 * The routine must stop with "check: anim_buildBoneMatrices: channel CHANNEL". The test's port_fatal prints the
 * message and exits with 0. If the routine returns, the test fails. The ctest checks the printed text.
 */
#include <ultra64.h>
#include "structs.h"
#include "port/host.h"
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The five handlers of the remap: the test passes no remap, so none is called. */
void func_15036CE8(void) { abort(); }
void aim_updateByType(void) { abort(); }
void func_1503A60C(void) { abort(); }
void aim_widenMouse(void) { abort(); }
void func_1503A7F0(void) { abort(); }

void port_fatal(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    fputs("conker: ", stdout);
    vprintf(fmt, ap);
    fputs("\n", stdout);
    va_end(ap);
    exit(0);
}

void anim_buildBoneMatrices(void *cursor, MtxF transform, AnimInstance *anim, void *bones, s32 numParts, s16 *arg5,
                            u8 *remap, s32 scale);

static AnimInstance sAnim;
static u8 sFrames[64]; /* a live buffer: without the stop, the decode reads it and the routine returns */
static f32 sBone[4] = { 0 }; /* parent 0, slot 0, channel 0, flags 0, then three floats */
static MtxF sPool[4];
static MtxF sTransform;
static s16 sMods[2] = { 0x1000, 0 };

int main(int argc, char **argv) {
    int ch = argc > 1 ? atoi(argv[1]) : 0;
    u8 *pool = (u8 *)sPool;
    int k;

    for (k = 0; k < 2; k++) {
        sAnim.header[k][1] = 2;    /* one channel after the root */
        sAnim.header[k][5] = 1;    /* loaded */
        sAnim.frameRom[k] = 1;
        sAnim.frameBuf[k] = sFrames + 1;
        sAnim.numFrames[k] = 2.0f;
    }
    sAnim.header[ch][5] = 0;       /* skipped by the loader: frameBuf is an old address */
    sAnim.header[ch][6] = 0x40;    /* 4 bits of the root's x */
    if (ch == 1) {
        sAnim.blendTimer = 0x100;
    }
    sTransform[0][0] = sTransform[1][1] = sTransform[2][2] = sTransform[3][3] = 1.0f;
    anim_buildBoneMatrices(&pool, sTransform, &sAnim, sBone, 1, sMods, NULL, 0);
    printf("test_framecheck: channel %d: the routine returned, with no named stop\n", ch);
    return 1;
}
