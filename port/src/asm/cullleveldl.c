/*
 * The C version of the hand-written gfx_copyLevelDlCulled (conker/src/game/Gfx/CullLevelDl/cullleveldl.s), with
 * its helpers func_150A5828 (flushState) and gfx_clipCodePoint (clipCode). ADR 0008: the original stays in the
 * matching tree; port/tools/equiv/specs/cull.py compares this file with its words.
 *
 * The routine draws the level's display list for one view, without the faces that the view cannot see.
 *
 * 1. It clears the face flag table (gShadowFaceFlags up to gShadowFaceFlagsEnd, 8 bytes at a time) and walks the
 *    zone tree of the current map (gCurMapQuadTree). For each node it clears the view's bit in `views`. A node
 *    hidden from the view (`hiddenViews`), or whose 8 corners are all outside one plane of the view, is skipped with
 *    its subtree, whose `views` bits it clears too. Otherwise the node gets the bit, and a leaf sets the flag of each
 *    face of its list to 1. A node whose 8 corners are all inside marks its whole subtree visible, with no tests.
 * 2. It copies the display list. A triangle command is copied only if the flag of one of its faces is set. The
 *    state commands are held back, and the routine writes them (flushState) only before the next triangle that it
 *    copies, without the ones equal to the last one written. It drops the syncs of the list and writes its own.
 *
 * The original keeps the state in registers and in a table in its frame. This file keeps the same values in
 * locals. Each command is a doubleword of the N64; here it is the two host-order words of a Gfx (ADR 0013).
 * Three things that the original reads come from outside the routine:
 * - $gp: the face list gives each face as a step from the one before, and the first step of a call is from the
 *   caller's $gp. The reference has $gp 0 at all 2392 calls of the attract run, and no first list starts with a
 *   step (port/tools/hasmtrace/cullprobe.py). So `prev` starts at 0.
 * - $t9: gfx_clipCodePoint tests it, and both paths go to the same place.
 * - $f1 and $f4 hold the two sync commands as doublewords, and the routine clears $f0 and $f5 later. That works
 *   only with 64-bit registers (FR=1), which bootmain.c sets. The reference stores the syncs (cullprobe.py).
 */
#include <ultra64.h>
#include "structs.h"
#include "conker/collision.h"
#include "port/host.h"
#include <stdint.h>

/* The .bss of culldl.s that the routine reads. conker/gfx.h declares gFrustumSlopeX as one f32 and spells
   gFrustumSlopeY as (&gCullVtxFlags)[-1]; the label has 8 bytes, and the original reads the second word as
   gFrustumSlopeX + 4. The array type says so to the sanitizers. */
extern f32 gFrustumSlopeX[2];
extern f32 gCullFarZ;
extern u8 *gShadowFaceFlags;
extern u8 *gShadowFaceFlagsEnd;

/* The opcodes, as the original compares them (F3DEX2 numbers) */
#define OP_VTX 0x01
#define OP_TRI1 0x05
#define OP_TRI2 0x06
#define OP_TEXTURE 0xD7
#define OP_ENDDL 0xDF
#define OP_LOADSYNC 0xE6
#define OP_PIPESYNC 0xE7
#define OP_SETOTHERMODE 0xEF
#define OP_LOADTLUT 0xF0
#define OP_SETTILESIZE 0xF2
#define OP_LOADBLOCK 0xF3
#define OP_SETTILE 0xF5
#define OP_SETCOMBINE 0xFC
#define OP_SETTIMG 0xFD

#define CMD_PIPESYNC 0xE700000000000000ULL /* G_RDPPIPESYNC, the original's $f4 */
#define CMD_LOADSYNC 0xE600000000000000ULL /* G_RDPLOADSYNC, the original's $f1 */

/* The dirty bits of $t4 */
#define DIRTY_VTX 0x1
#define DIRTY_LOAD 0x2
#define DIRTY_OTHERMODE 0x20
#define DIRTY_COMBINE 0x40
#define DIRTY_TEXTURE 0x80
#define DIRTY_TILE 0x200

/* The frame table of the original, 32 doublewords from 0x58($sp): the pending G_SETTILE of each tile, the last one
   written, the pending G_SETTILESIZE and the last one written. A tile byte above 7 reaches the other parts, as on
   the N64. */
#define TILE_PENDING 0
#define TILE_LAST 8
#define SIZE_PENDING 16
#define SIZE_LAST 24

typedef struct {
    f32 m00, m01, m02, m10, m11, m12, m20, m21, m22, m30, m31, m32; /* $f20 $f1 $f2 $f22 $f3 $f4 $f24 $f5 $f6 ... */
    f32 slopeX, slopeY, farZ;                                       /* $f28 $f27 $f29 */
    s32 farQuietNaN; /* farZ is a MIPS quiet NaN: see clipCode */
} Frustum;

/* The state of the copy (phase 2), in the original's registers. */
typedef struct {
    Gfx *out;                        /* $a1 */
    s32 dirty;                       /* $t4 */
    u64 vtx;                         /* $t6, G_VTX */
    u64 load;                        /* $t5, G_LOADBLOCK */
    u64 othermode, lastOthermode;    /* $t9, $s2: G_RDPSETOTHERMODE */
    u64 combine, lastCombine;        /* $s3, $s4: G_SETCOMBINE */
    u64 timg, lastTimg;              /* $s5, $s6: G_SETTIMG */
    u64 loadTimg;                    /* $a3: a G_SETTIMG after a G_LOADBLOCK */
    u64 texture, lastTexture;        /* $f7, $f8: G_TEXTURE */
    u64 tlut;                        /* $s7: G_LOADTLUT */
    u64 tiles[32];                   /* 0x58($sp) */
} CopyState;

static u32 bitsOf(f32 f) {
    union {
        f32 f;
        u32 w;
    } u;
    u.f = f;
    return u.w;
}

static u64 cmdRead(const Gfx *g) {
    return ((u64)g->words.w0 << 32) | g->words.w1;
}

static void emit(CopyState *s, u64 cmd) {
    s->out->words.w0 = (u32)(cmd >> 32);
    s->out->words.w1 = (u32)cmd;
    s->out++;
}

/* gfx_clipCodePoint: the clip code of a point. 0x10 beyond the far plane, 0x20 behind the eye, 8 or 2 outside a
   side plane (by the sign of x), 1 or 4 outside the top or bottom plane (by the sign of y). Each operation is the
   original's, in its order. */
static s32 clipCode(const Frustum *f, s32 x, s32 y, s32 z) {
    f32 fx = (f32)x, fy = (f32)y, fz;
    f32 dz, tx, ty, tz, rx, vx, vy, vz, ax, ay;
    s32 code;

    dz = fx * f->m02;
    tx = fx * f->m00;
    dz = dz + f->m32;
    tz = fy * f->m12;
    fz = (f32)z;
    ty = fy * f->m10;
    dz = dz + tz;
    tz = fz * f->m22;
    tx = tx + f->m30;
    vz = dz + tz;
    rx = fz * f->m20;
    /* c.ole.s is the quiet compare. It raises V only on a MIPS signaling NaN (top fraction bit set), and on the
       host such bits are a quiet NaN, which this compare flags too. A MIPS quiet NaN (top fraction bit clear) is a
       signaling NaN on the host, and every host compare of it raises invalid. So that case is false with no compare.
       farZ is only compared, never used in arithmetic. vz comes from arithmetic: if it were a NaN, the N64 would
       have trapped before this point. */
    if (!f->farQuietNaN && vz <= f->farZ) {
        code = 0x10;
    } else if (0.0f <= vz) {
        code = 0x20;
    } else {
        code = 0;
    }
    ty = tx + ty;
    dz = fx * f->m01;
    vx = ty + rx;
    tx = fy * f->m11;
    dz = dz + f->m31;
    rx = fz * f->m21;
    dz = dz + tx;
    ax = __builtin_fabsf(vx);
    vy = dz + rx;
    ax = ax * f->slopeX;
    ay = __builtin_fabsf(vy);
    ay = ay * f->slopeY;
    if (!(vz <= ax)) {
        code |= (s32)bitsOf(vx) < 0 ? 8 : 2;
    }
    if (!(vz <= ay)) {
        code |= (s32)bitsOf(vy) < 0 ? 1 : 4;
    }
    return code;
}

/* The 8 corners of a node, in the original's order. Returns 0 for a node partly inside, 1 for a node that all
   corners have inside, and 2 for one that one plane has all corners outside of. The original stops at the first
   corner inside after one outside. */
static s32 testNode(const Frustum *f, ZoneNode *node, s32 yLo, s32 yHi) {
    s32 x = node->x, z = node->z, h = node->halfSize;
    s32 xs[8] = { x + h, x + h, x - h, x - h, x + h, x + h, x - h, x - h };
    s32 zs[8] = { z + h, z + h, z + h, z + h, z - h, z - h, z - h, z - h };
    s32 all, sum, i, code;

    all = sum = clipCode(f, xs[0], yLo, zs[0]);
    for (i = 1; i < 8; i++) {
        code = clipCode(f, xs[i], (i & 1) ? yHi : yLo, zs[i]);
        all &= code;
        sum += code;
        if (code == 0 && sum != 0 && i < 7) {
            return 0;
        }
    }
    if (all != 0) {
        return 2;
    }
    return sum != 0 ? 0 : 1;
}

/* func_150A5828: write the held-back state before a triangle, each item only if it is set, and clear it. */
static void flushState(CopyState *s) {
    s32 i;

    s->dirty &= 0xFFFE;
    if (s->dirty != 0) {
        emit(s, CMD_PIPESYNC);
    }
    if (s->othermode != 0) {
        emit(s, s->othermode);
        s->lastOthermode = s->othermode;
    }
    if (s->texture != 0) { /* c.eq.d with 0.0: a G_TEXTURE command is a normal double, never 0.0 */
        emit(s, s->texture);
        s->lastTexture = s->texture;
    }
    if (s->combine != 0) {
        emit(s, s->combine);
        s->lastCombine = s->combine;
    }
    if (s->timg != 0) {
        emit(s, s->timg);
        s->lastTimg = s->timg;
    }
    for (i = 0; i < 8; i++) {
        if (s->tiles[TILE_PENDING + i] != 0) {
            emit(s, s->tiles[TILE_PENDING + i]);
            s->tiles[TILE_LAST + i] = s->tiles[TILE_PENDING + i];
            s->tiles[TILE_PENDING + i] = 0;
        }
        if (s->tiles[SIZE_PENDING + i] != 0) {
            emit(s, s->tiles[SIZE_PENDING + i]);
            s->tiles[SIZE_LAST + i] = s->tiles[SIZE_PENDING + i];
            s->tiles[SIZE_PENDING + i] = 0;
        }
    }
    if (s->load != 0) {
        emit(s, s->load);
    }
    if (s->loadTimg != 0) {
        emit(s, s->loadTimg);
        s->lastTimg = s->loadTimg; /* the original keeps both in $s6 */
    }
    if (s->tlut != 0) {
        emit(s, CMD_LOADSYNC);
        emit(s, s->tlut);
    }
    if (s->vtx != 0) {
        emit(s, s->vtx);
    }
    s->othermode = s->texture = s->combine = s->timg = s->load = s->tlut = s->loadTimg = s->vtx = 0;
    s->dirty = 0;
}

/* Phase 1: the walk of the zone tree. */
static void markVisibleFaces(const Frustum *f, s32 viewMask) {
    ZoneNode *node = gCurMapQuadTree, *end, *sub;
    u8 *flags = gShadowFaceFlags, *list, *p;
    ZoneNode *insideEnd = NULL; /* $s5: the end of a subtree that is all inside */
    s32 inside = 0;             /* $a3 == 1 */
    u32 prev = 0;               /* $gp, from the caller: see the top of the file */
    s32 yLo, yHi, kind, b;
    u32 index;

    for (;;) {
        if (!((s32)(u32)(uintptr_t)node < (s32)(u32)(uintptr_t)insideEnd)) { /* slt: a signed compare of the addresses */
            inside = 0;
        }
        yHi = node->views & ~viewMask;
        node->views = (s16)yHi;
        yLo = node->hiddenViews;
        kind = 0;
        if (yLo & viewMask) {
            kind = 2;
        } else if (!inside) {
            kind = testNode(f, node, yLo, yHi);
            if (kind == 1) {
                insideEnd = (ZoneNode *)((u8 *)node + node->next);
                inside = 1;
            }
        }
        if (kind == 2) { /* hidden: clear the view's bit in the whole subtree */
            end = (ZoneNode *)((u8 *)node + node->next);
            sub = node;
            for (;;) {
                sub->views = (s16)(sub->views & ~viewMask);
                if (sub->child != 0) {
                    sub = (ZoneNode *)((u8 *)sub + sub->child);
                    continue;
                }
                b = sub->next;
                sub = (ZoneNode *)((u8 *)sub + b);
                if (b == 0) {
                    return;
                }
                if (sub == end) {
                    break;
                }
            }
        } else {
            node->views = (s16)(yHi | viewMask);
            if (node->child != 0) {
                node = (ZoneNode *)((u8 *)node + node->child);
                continue;
            }
            for (list = (u8 *)(node + 1); *list != 0;) { /* the list follows the 14-byte node */
                b = *list++;
                index = b & 0x7F;
                if (b == (s32)index) {
                    index += prev;
                } else {
                    index = (index << 8) | *list++;
                }
                p = flags + index;
                prev = index;
                if (*p == 0) {
                    *p = 1;
                }
            }
        }
        if (node->next == 0) {
            return;
        }
        node = (ZoneNode *)((u8 *)node + node->next);
    }
}

Gfx *gfx_copyLevelDlCulled(Gfx *dl, Gfx *gfx, MtxF viewMtx, s32 arg3, s32 arg4, s32 viewMask) {
    Frustum f;
    CopyState s;
    u8 *flagsPtr;
    s32 op, visible, loading = 0; /* loading: $a2 */
    u32 i;
    u64 cmd;

    (void)arg3;
    (void)arg4;
    flagsPtr = gShadowFaceFlags;
    do { /* the original stores first, so the table must hold a multiple of 8 bytes, and at least 8 */
        for (i = 0; i < 8; i++) {
            flagsPtr[i] = 0;
        }
        flagsPtr += 8;
    } while (flagsPtr != gShadowFaceFlagsEnd);
    f.slopeX = -gFrustumSlopeX[0];
    f.slopeY = -gFrustumSlopeX[1]; /* gFrustumSlopeY */
    f.farZ = gCullFarZ;
    __builtin_memcpy(&i, &gCullFarZ, sizeof(i)); /* the bits, with no float operation */
    f.farQuietNaN = (i & 0x7F800000) == 0x7F800000 && (i & 0x7FFFFF) != 0 && (i & 0x400000) == 0;
    f.m00 = viewMtx[0][0], f.m01 = viewMtx[0][1], f.m02 = viewMtx[0][2];
    f.m10 = viewMtx[1][0], f.m11 = viewMtx[1][1], f.m12 = viewMtx[1][2];
    f.m20 = viewMtx[2][0], f.m21 = viewMtx[2][1], f.m22 = viewMtx[2][2];
    f.m30 = viewMtx[3][0], f.m31 = viewMtx[3][1], f.m32 = viewMtx[3][2];
    markVisibleFaces(&f, viewMask);

    s = (CopyState){ 0 };
    s.out = gfx;
    flagsPtr = gShadowFaceFlags;
    for (;; dl++) {
        op = (s8)(dl->words.w0 >> 24);
        cmd = cmdRead(dl);
        if (((u32)op >> 4) == 1) { /* a command of 4 faces: the flags as one big-endian word */
            visible = (((u32)flagsPtr[0] << 24) | ((u32)flagsPtr[1] << 16) | ((u32)flagsPtr[2] << 8) | flagsPtr[3]) &
                      0x01010101;
            flagsPtr += 4;
        } else if (op == OP_VTX) {
            s.vtx = cmd;
            s.dirty |= DIRTY_VTX;
            continue;
        } else if (op == OP_TRI1) {
            visible = (s32)(s8)flagsPtr[0] & 0x01010101; /* lb: a flag of 0x80 or more is visible too */
            flagsPtr += 1;
        } else if (op == OP_TRI2) {
            visible = (s32)(((u32)(s32)(s8)flagsPtr[0] << 8) | (u32)(s32)(s8)flagsPtr[1]) & 0x01010101;
            flagsPtr += 2;
        } else {
            switch ((u8)op) {
            case OP_SETTILE:
            case OP_SETTILESIZE: {
                s32 tile = (u8)(dl->words.w1 >> 24);
                s32 pending = ((u8)op == OP_SETTILE ? TILE_PENDING : SIZE_PENDING) + tile;
                s32 last = ((u8)op == OP_SETTILE ? TILE_LAST : SIZE_LAST) + tile;
                if (last >= 32 || pending >= 32) {
                    port_fatal("gfx_copyLevelDlCulled: tile %d reaches the routine's saved registers", tile);
                }
                s.dirty = DIRTY_TILE; /* the original sets the bit and then the whole register */
                s.tiles[pending] = cmd == s.tiles[last] ? 0 : cmd;
                continue;
            }
            case OP_LOADBLOCK:
                s.load = cmd;
                loading = 1;
                s.tlut = 0;
                s.dirty |= DIRTY_LOAD;
                continue;
            case OP_SETOTHERMODE:
                s.othermode = cmd;
                s.dirty |= DIRTY_OTHERMODE;
                if (s.othermode == s.lastOthermode) {
                    s.othermode = 0;
                    s.dirty ^= DIRTY_OTHERMODE;
                }
                continue;
            case OP_SETCOMBINE:
                s.combine = cmd;
                s.dirty |= DIRTY_COMBINE;
                if (s.combine == s.lastCombine) {
                    s.combine = 0;
                    s.dirty ^= DIRTY_COMBINE;
                }
                continue;
            case OP_SETTIMG:
                if (loading) {
                    s.loadTimg = cmd;
                } else {
                    s.timg = cmd;
                    if (s.timg == s.lastTimg) {
                        s.timg = 0;
                    }
                }
                continue;
            case OP_TEXTURE: /* c.eq.d of two G_TEXTURE commands: normal doubles, equal when their bits are */
                s.texture = cmd;
                s.dirty |= DIRTY_TEXTURE;
                if (s.texture == s.lastTexture) {
                    s.texture = 0;
                    s.dirty ^= DIRTY_TEXTURE;
                }
                continue;
            case OP_LOADTLUT:
                s.tlut = cmd;
                continue;
            case OP_PIPESYNC:
            case OP_LOADSYNC:
                continue;
            case OP_ENDDL: /* the held-back state is dropped, and G_ENDDL is not copied */
                return s.out;
            default:
                emit(&s, cmd);
                continue;
            }
        }
        loading = 0;
        if (visible == 0) {
            continue;
        }
        if (s.dirty != 0) {
            flushState(&s);
        }
        emit(&s, cmd);
    }
}
