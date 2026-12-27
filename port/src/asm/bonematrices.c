/*
 * The C version of anim_buildBoneMatrices and its two subroutines, anim_decodeChannel and anim_halfAngleTerms
 * (conker/src/game/Anim/BoneMatrices/bonematrices.s, game/Anim/BoneMtxEval/bonemtxeval.s and the entry
 * anim_copyRootMtx of game/Anim/BoneMtxState/bonemtxstate.s; ADR 0008). The equivalence tool (port/tools/equiv,
 * spec anim.py) compares it with the original routines. port/docs/research/hasm-equiv.md, section
 * "anim_buildBoneMatrices", has the structure and the measurements.
 *
 * The routine builds one float matrix for each bone of a model, at the bone's slot in the matrix pool:
 * - It decodes one animation frame (anim_decodeChannel): a root position and, for each channel, three angles and
 *   three scales, read as a bit stream, interpolated with the next frame. With a blend in progress
 *   (blendTimer > 0) it decodes the previous animation too, and with header flag 0x10 the same frame a second time.
 * - Without a second decode, each bone's rotation is a product of the sines and cosines of its three angles. With
 *   one, the two rotations are half-angle quaternions (anim_halfAngleTerms), blended and turned into a matrix.
 * - Then each bone's matrix is multiplied by its parent's (the first bone's parent is the transform, moved by the
 *   root position), and a handler of the table after gAnimModAngle runs for each bone that the remap names.
 *
 * Data forms. The animation header (AnimInstance.header) and the frame data (frameBuf) are raw ROM bytes, which
 * no converter rule turns around (ADR 0013): the C reads them as big-endian bytes, as the original does. The bone
 * records are a u8 parent, a u8 slot, a u8 channel, a u8 flags byte and three f32 (host order, bank 0x01 rule).
 * The decoded angles, scales and translations are host-order halfwords.
 *
 * Registers that the original reads across code that it does not own: only the handlers' calls cross such code.
 * Each handler is a void(void) C function, and the original saves every register around the call and restores
 * it after. Their compiled code reads no argument or temporary register.
 *
 * The original keeps the decoded data below its stack pointer: angles at sp - 0x100 - 12n, scales 12n lower and
 * translations 12n lower again (n = header[0][1]). A write past one of them lands in the next one, so the C keeps
 * the three in one array in the same order (sAnimWork).
 */
#include <ultra64.h>
#include "structs.h"
#include "conker/collision.h"
#include "conker/aim.h"
#include "port/host.h"
#include <string.h>

/* The routine's .data (bonemtxstate.s and bonematrices.s), all zero at boot. gAnimModAngle and gAnimQuatLerpFrac are
   the first two words of the handler table: the handlers are sAnimHandlers. */
u8 *gAnimMtxCursor;
u8 **gAnimMtxCursorPtr;
u8 *gAnimBoneTable;
s16 *gAnimChannelTranslations;
s32 gAnimChannelOffset;
s32 gAnimRootMotion;
s32 gAnimRootMotionEnd;
s32 gAnimRootMotionCur;
s32 gAnimRootMotionAtEnd;
s32 gAnimQuatLerpNext;
s16 *gAnimTranslationCursor;
s16 *gAnimChannelScales;
s16 *gAnimBoneAngles;
s16 *gAnimBoneScales;
s16 *gAnimBoneTranslations;
s32 gAnimModAngle;
s32 gAnimQuatLerpFrac;

/* The handler table: index k is the pair of words at gAnimModAngle + 8k (bonematrices.s, .data). Index 0 is never
   called. Every entry has the flag 1, so the original calls it with every register saved (0x150A976C). An entry with
   the flag 0 would be entered with `jr` and would have to return into the routine itself: no entry has it. */
static const struct {
    void (*fn)(void);
    s32 flag;
} sAnimHandlers[6] = {
    { NULL, 0 }, { func_15036CE8, 1 }, { aim_updateByType, 1 }, { func_1503A60C, 1 }, { aim_widenMouse, 1 },
    { func_1503A7F0, 1 },
};

/* gQuarterSineTableStart (the last word of mtxrotscalef.s, 0) and gQuarterSineTable (triboxface.s): sin(k * pi /
   1024) for k = 0 to 512, as the .float lines of the .s file give them. */
static const f32 sQuarterSine[513] = {
    0.0f,
    0.003068f, 0.006136f, 0.009204f, 0.012272f, 0.015339f, 0.018407f, 0.021474f, 0.024541f,
    0.027608f, 0.030675f, 0.033741f, 0.036807f, 0.039873f, 0.042938f, 0.046003f, 0.049068f,
    0.052132f, 0.055195f, 0.058258f, 0.061321f, 0.064383f, 0.067444f, 0.070505f, 0.073565f,
    0.076624f, 0.079682f, 0.082740f, 0.085797f, 0.088854f, 0.091909f, 0.094963f, 0.098017f,
    0.101070f, 0.104122f, 0.107172f, 0.110222f, 0.113271f, 0.116319f, 0.119365f, 0.122411f,
    0.125455f, 0.128498f, 0.131540f, 0.134581f, 0.137620f, 0.140658f, 0.143695f, 0.146730f,
    0.149765f, 0.152797f, 0.155828f, 0.158858f, 0.161886f, 0.164913f, 0.167938f, 0.170962f,
    0.173984f, 0.177004f, 0.180023f, 0.183040f, 0.186055f, 0.189069f, 0.192080f, 0.195090f,
    0.198098f, 0.201105f, 0.204109f, 0.207111f, 0.210112f, 0.213110f, 0.216107f, 0.219101f,
    0.222094f, 0.225084f, 0.228072f, 0.231058f, 0.234042f, 0.237024f, 0.240003f, 0.242980f,
    0.245955f, 0.248928f, 0.251898f, 0.254866f, 0.257831f, 0.260794f, 0.263755f, 0.266713f,
    0.269668f, 0.272621f, 0.275572f, 0.278520f, 0.281465f, 0.284408f, 0.287347f, 0.290285f,
    0.293219f, 0.296151f, 0.299080f, 0.302006f, 0.304929f, 0.307850f, 0.310767f, 0.313682f,
    0.316593f, 0.319502f, 0.322408f, 0.325310f, 0.328210f, 0.331106f, 0.334000f, 0.336890f,
    0.339777f, 0.342661f, 0.345541f, 0.348419f, 0.351293f, 0.354164f, 0.357031f, 0.359895f,
    0.362756f, 0.365613f, 0.368467f, 0.371317f, 0.374164f, 0.377007f, 0.379847f, 0.382683f,
    0.385516f, 0.388345f, 0.391170f, 0.393992f, 0.396810f, 0.399624f, 0.402435f, 0.405241f,
    0.408044f, 0.410843f, 0.413638f, 0.416430f, 0.419217f, 0.422000f, 0.424780f, 0.427555f,
    0.430326f, 0.433094f, 0.435857f, 0.438616f, 0.441371f, 0.444122f, 0.446869f, 0.449611f,
    0.452350f, 0.455084f, 0.457813f, 0.460539f, 0.463260f, 0.465977f, 0.468689f, 0.471397f,
    0.474100f, 0.476799f, 0.479494f, 0.482184f, 0.484869f, 0.487550f, 0.490227f, 0.492898f,
    0.495565f, 0.498228f, 0.500885f, 0.503538f, 0.506187f, 0.508830f, 0.511469f, 0.514103f,
    0.516732f, 0.519356f, 0.521975f, 0.524590f, 0.527199f, 0.529804f, 0.532403f, 0.534998f,
    0.537587f, 0.540172f, 0.542751f, 0.545325f, 0.547894f, 0.550458f, 0.553017f, 0.555570f,
    0.558119f, 0.560662f, 0.563199f, 0.565732f, 0.568259f, 0.570781f, 0.573297f, 0.575808f,
    0.578314f, 0.580814f, 0.583309f, 0.585798f, 0.588282f, 0.590760f, 0.593232f, 0.595699f,
    0.598161f, 0.600616f, 0.603067f, 0.605511f, 0.607950f, 0.610383f, 0.612810f, 0.615232f,
    0.617647f, 0.620057f, 0.622461f, 0.624860f, 0.627252f, 0.629638f, 0.632019f, 0.634393f,
    0.636762f, 0.639124f, 0.641481f, 0.643832f, 0.646176f, 0.648514f, 0.650847f, 0.653173f,
    0.655493f, 0.657807f, 0.660114f, 0.662416f, 0.664711f, 0.667000f, 0.669283f, 0.671559f,
    0.673829f, 0.676093f, 0.678350f, 0.680601f, 0.682846f, 0.685084f, 0.687315f, 0.689541f,
    0.691759f, 0.693971f, 0.696177f, 0.698376f, 0.700569f, 0.702755f, 0.704934f, 0.707107f,
    0.709273f, 0.711432f, 0.713585f, 0.715731f, 0.717870f, 0.720003f, 0.722128f, 0.724247f,
    0.726359f, 0.728464f, 0.730563f, 0.732654f, 0.734739f, 0.736817f, 0.738887f, 0.740951f,
    0.743008f, 0.745058f, 0.747101f, 0.749136f, 0.751165f, 0.753187f, 0.755201f, 0.757209f,
    0.759209f, 0.761202f, 0.763188f, 0.765167f, 0.767139f, 0.769103f, 0.771061f, 0.773010f,
    0.774953f, 0.776888f, 0.778816f, 0.780737f, 0.782651f, 0.784557f, 0.786455f, 0.788346f,
    0.790230f, 0.792107f, 0.793975f, 0.795837f, 0.797691f, 0.799537f, 0.801376f, 0.803208f,
    0.805031f, 0.806848f, 0.808656f, 0.810457f, 0.812251f, 0.814036f, 0.815814f, 0.817585f,
    0.819348f, 0.821102f, 0.822850f, 0.824589f, 0.826321f, 0.828045f, 0.829761f, 0.831470f,
    0.833170f, 0.834863f, 0.836548f, 0.838225f, 0.839894f, 0.841555f, 0.843208f, 0.844854f,
    0.846491f, 0.848120f, 0.849742f, 0.851355f, 0.852961f, 0.854558f, 0.856147f, 0.857729f,
    0.859302f, 0.860867f, 0.862424f, 0.863973f, 0.865514f, 0.867046f, 0.868571f, 0.870087f,
    0.871595f, 0.873095f, 0.874587f, 0.876070f, 0.877545f, 0.879012f, 0.880471f, 0.881921f,
    0.883363f, 0.884797f, 0.886222f, 0.887640f, 0.889048f, 0.890449f, 0.891841f, 0.893224f,
    0.894599f, 0.895966f, 0.897325f, 0.898674f, 0.900016f, 0.901349f, 0.902673f, 0.903989f,
    0.905297f, 0.906596f, 0.907886f, 0.909168f, 0.910441f, 0.911706f, 0.912962f, 0.914210f,
    0.915449f, 0.916679f, 0.917901f, 0.919114f, 0.920318f, 0.921514f, 0.922701f, 0.923880f,
    0.925049f, 0.926210f, 0.927363f, 0.928506f, 0.929641f, 0.930767f, 0.931884f, 0.932993f,
    0.934093f, 0.935184f, 0.936266f, 0.937339f, 0.938404f, 0.939459f, 0.940506f, 0.941544f,
    0.942573f, 0.943594f, 0.944605f, 0.945607f, 0.946601f, 0.947586f, 0.948561f, 0.949528f,
    0.950486f, 0.951435f, 0.952375f, 0.953306f, 0.954228f, 0.955141f, 0.956045f, 0.956940f,
    0.957826f, 0.958703f, 0.959571f, 0.960431f, 0.961280f, 0.962121f, 0.962953f, 0.963776f,
    0.964590f, 0.965394f, 0.966190f, 0.966977f, 0.967754f, 0.968522f, 0.969281f, 0.970031f,
    0.970772f, 0.971504f, 0.972227f, 0.972940f, 0.973644f, 0.974339f, 0.975025f, 0.975702f,
    0.976370f, 0.977028f, 0.977677f, 0.978317f, 0.978948f, 0.979570f, 0.980182f, 0.980785f,
    0.981379f, 0.981964f, 0.982539f, 0.983105f, 0.983662f, 0.984210f, 0.984748f, 0.985278f,
    0.985798f, 0.986308f, 0.986809f, 0.987301f, 0.987784f, 0.988258f, 0.988722f, 0.989177f,
    0.989622f, 0.990058f, 0.990485f, 0.990903f, 0.991311f, 0.991710f, 0.992099f, 0.992480f,
    0.992850f, 0.993212f, 0.993564f, 0.993907f, 0.994240f, 0.994565f, 0.994879f, 0.995185f,
    0.995481f, 0.995767f, 0.996045f, 0.996313f, 0.996571f, 0.996820f, 0.997060f, 0.997290f,
    0.997511f, 0.997723f, 0.997925f, 0.998118f, 0.998302f, 0.998476f, 0.998640f, 0.998795f,
    0.998941f, 0.999078f, 0.999205f, 0.999322f, 0.999431f, 0.999529f, 0.999619f, 0.999699f,
    0.999769f, 0.999831f, 0.999882f, 0.999925f, 0.999958f, 0.999981f, 0.999995f, 1.000000f,
};

/* The work area below the original's stack pointer: translations, scales, angles (12n bytes each, n at most 255),
   then the 0x100 bytes up to the stack pointer, which the arrays can run into. */
static s16 sAnimWork[(3 * 255 * 12 + 0x100) / 2];

/* cvt.w.s: rounds with the FPU's mode, round to nearest even; cvtss2si does the same with the MXCSR's mode. */
static s32 cvtws(f32 f) {
    s32 r;
    __asm__ volatile("cvtss2si %1, %0" : "=r"(r) : "x"(f));
    return r;
}

/* floor.w.s: rounds toward minus infinity. cvtss2si with the MXCSR's rounding set to down, then the mode back; the
   flags that the conversion raised stay. */
static s32 floorws(f32 f) {
    u32 mode, after, down;
    s32 r;
    __asm__ volatile("stmxcsr %0" : "=m"(mode));
    down = (mode & ~0x6000u) | 0x2000u;
    __asm__ volatile("ldmxcsr %0" : : "m"(down));
    __asm__ volatile("cvtss2si %1, %0" : "=r"(r) : "x"(f));
    __asm__ volatile("stmxcsr %0" : "=m"(after));
    after = (after & ~0x6000u) | (mode & 0x6000u);
    __asm__ volatile("ldmxcsr %0" : : "m"(after));
    return r;
}

static u32 be16(const u8 *p) {
    return (u32)p[0] << 8 | p[1];
}

/* ldl and ldr of 8 bytes at any address: the bytes as a big-endian 64-bit value. */
static u64 be64(const u8 *p) {
    u64 v = 0;
    int i;
    for (i = 0; i < 8; i++) {
        v = v << 8 | p[i];
    }
    return v;
}

static s32 mul32(s32 a, s32 b) { /* mult, then mflo */
    return (s32)((u32)a * (u32)b);
}

/* The state of one decode: the registers of anim_decodeChannel that carry from one part to the next. */
typedef struct {
    AnimInstance *anim; /* $a2 */
    const u8 *hdr;      /* $a3: the animation header */
    const u8 *desc;     /* $t3: the next descriptor of the header */
    const u8 *cur;      /* $t4: this frame's data */
    const u8 *next;     /* $s4: the next frame's data */
    u64 a, b;           /* $s3 and $s7: the bit buffers of this frame and the next */
    s32 used;           /* $s2: the bits used of the buffers */
    s32 frac;           /* $t9: the fraction of the next frame, 0 to 1024 */
    s16 *angles;        /* $t5 */
    s16 *scales;        /* $t1 */
    f32 root[3];        /* $f22 to $f24 */
} AnimDecode;

/* The next n bits (1 to 15) of both buffers: the value of this frame in *v and the difference to the next frame in
   *dv (sub, which cannot overflow here). The caller combines them. */
static void takeBits(AnimDecode *d, s32 n, s32 *v, s32 *dv) {
    s32 sh = 64 - n;
    *v = (s32)(d->a >> sh);
    *dv = (s32)(d->b >> sh) - *v;
}

/* The bits of a descriptor: reloads both buffers when the next n bits do not fit (0x150A8E10, 0x150A8F68). */
static void needBits(AnimDecode *d, s32 n) {
    s32 skip;
    d->used += n;
    if (d->used < 65) {
        return;
    }
    d->used -= n;
    skip = d->used >> 3;
    d->cur += skip;
    d->next += skip;
    d->used &= 7;
    d->a = be64(d->cur) << d->used;
    d->b = be64(d->next) << d->used;
    d->used += n;
}

static void shiftBits(AnimDecode *d, s32 n) {
    d->a <<= n;
    d->b <<= n;
}

/* One coordinate of the root position (0x150A8C48 and 0x150A8CA4): a base byte << 12, plus the interpolated bits. */
static s32 rootBits(AnimDecode *d, s32 n, s32 base) {
    s32 v, dv, t8;
    if (n != 0) {
        d->used += n;
        takeBits(d, n, &v, &dv);
        t8 = mul32(dv, d->frac);
        v = (s32)((u32)v << 10);
        v = v + t8;
        base += v >> 5;
        shiftBits(d, n);
    }
    return base;
}

/*
 * The bits that one decode of header hdr takes from its frame data: the root nibbles, the nibble of each angle and
 * scale descriptor, and 48 for each set bit of the translation mask (flag 0x80). The walk is that of decodeChannel.
 * With no channel after the root (hdr[1] below 2) it gives 1, so that the caller treats the frame data as read.
 *
 * actor_loadAnimFrames skips a channel whose frame size (hdr[5]) is 0, or whose frameRom is 0. Then
 * frameBuf keeps the address that an earlier call stored: in the frameBuf array of an earlier actor_computeBones,
 * a dead stack frame. decodeChannel still loads 8 bytes there into each bit buffer. On the N64 that address is
 * stack memory, and the load gets whatever is there. A probe of the reference (tools/hasmtrace/bonesprobe.py)
 * measured each such decode in the attract run: every one takes 0 bits, so the loaded value reaches no result. The
 * C therefore skips the two loads when a decode takes 0 bits. This changes no result for any input. A decode of
 * a skipped channel that takes bits would use the dead frame's bytes, which the port does not have: the routine
 * then stops by name (anim_buildBoneMatrices).
 */
static s32 frameBits(const u8 *hdr) {
    const u8 *desc = hdr + 0xA;
    s32 nch = hdr[1], bits, k;

    if (nch < 2) {
        return 1;
    }
    bits = (hdr[6] >> 4) + (hdr[6] & 0xF) + (hdr[7] & 0xF);
    desc += ((hdr[7] & 0x40) >> 5) + ((hdr[7] & 0x20) >> 4);
    if (hdr[7] & 0x80) {
        u64 mask = be64(desc);
        for (k = 0; k < nch - 1 && k < 64; k++, mask <<= 1) {
            bits += (s64)mask < 0 ? 48 : 0;
        }
        desc += ((u32)(nch - 1 + 15) >> 4) << 1;
    }
    for (k = 0; k < (nch - 1) * 3; k++) {
        bits += desc[1] & 0xF;
        if (desc[1] & 0x10) {
            bits += desc[3] & 0xF;
            desc += 4;
        } else {
            desc += 2;
        }
    }
    return bits;
}

/* A named stop: channel ch was not loaded this frame, its frameBuf is an old address, and its
   decode takes bits from there. */
static void checkFrameData(AnimInstance *anim, s32 ch) {
    s32 bits;

    if ((anim->header[ch][5] != 0 && anim->frameRom[ch] != 0) || anim->frameBuf[ch] == NULL) {
        return;
    }
    bits = frameBits(anim->header[ch]);
    if (bits != 0) {
        port_fatal("check: anim_buildBoneMatrices: channel %d takes %d bits of frame data that actor_loadAnimFrames "
                   "did not load (frameRom 0x%08X, frame size %u): the N64 reads an old stack frame there",
                   (int)ch, (int)bits, (u32)anim->frameRom[ch], (unsigned)anim->header[ch][5]);
    }
}

/*
 * anim_decodeChannel (bonemtxeval.s, 0x150A8A18): decodes the frame of animation `ch` (0 or 1; $t0 is 4 * ch) of
 * header d->hdr. Writes the translations (header flag 0x80) at gAnimTranslationCursor, the root position into
 * d->root, and the angles and scales at d->angles and d->scales, which it advances. Then it applies the list of
 * changes `mods`. f4 is the frame number.
 */
static void decodeChannel(AnimDecode *d, s32 ch, const u8 *frameData, u32 nextOffset, f32 f4, s32 scale,
                          const s16 *mods) {
    AnimInstance *anim = d->anim;
    const u8 *hdr = d->hdr;
    s16 *angleBase, *t7, *end, *transStart;
    s32 nch, cnt, n, v, dv, t8;
    u32 flags, s0;
    f32 f6, f8, f22;

    gAnimChannelOffset = ch * 4;
    gAnimChannelScales = d->scales;
    if (frameData == NULL) {
        frameData = (const u8 *)gAnimBoneAngles;
    }
    angleBase = d->angles;
    d->desc = hdr + 0xA;
    nch = hdr[1];
    d->next = frameData + nextOffset;
    d->cur = frameData;

    /* The fraction of the next frame (0x150A8A50 to 0x150A8AE8). */
    f8 = anim->numFrames[ch] - 1.0f;
    if (!(f8 <= f4)) {
        f6 = (f32)(s32)(hdr[8] + 1);
        f22 = f8 / f6;
        f22 = (f32)floorws(f22);
        f22 = f22 * f6;
        if (!(f4 < f22)) {
            f4 = f4 - f22;
            f6 = f8 - f22;
        }
        f4 = f4 / f6;
    }
    f6 = (f32)floorws(f4);
    f8 = f4 - f6;
    f4 = f8 * 1024.0f;
    d->frac = cvtws(f4);
    if (hdr[7] & 0x10) { /* func_150A8A00 */
        gAnimQuatLerpFrac = d->frac;
        d->next = d->cur;
        d->frac = 0;
    }

    /* func_150A8B00: the optional halfwords at 0xA and 0xC, then the translations */
    flags = hdr[7];
    d->desc += ((flags & 0x40) >> 5) + ((flags & 0x20) >> 4);
    transStart = NULL;
    if (flags & 0x80) {
        u64 mask;
        t7 = gAnimTranslationCursor;
        transStart = t7;
        n = nch - 1;
        end = t7 + n * 3;
        mask = be64(d->desc);
        d->desc += ((u32)(n + 15) >> 4) << 1;
        do {
            if ((s64)mask >= 0) {
                /* sdl and sdr of $zero: 8 bytes, so the halfword after the channel too */
                t7[0] = 0, t7[1] = 0, t7[2] = 0, t7[3] = 0;
                t7 += 3;
                mask <<= 1;
            } else {
                s16 *stop = t7 + 3;
                u64 a = be64(d->cur), b = be64(d->next);
                d->cur += 6;
                d->next += 6;
                do {
                    s32 x = (s32)((s64)a >> 48), y = (s32)((s64)b >> 48);
                    y = y - x;
                    y = mul32(y, d->frac);
                    y = y >> 10;
                    *t7++ = (s16)(y + x);
                    a <<= 16;
                    b <<= 16;
                } while (stop != t7);
                mask <<= 1;
            }
        } while (end != t7);
        if (gAnimChannelOffset == 0) { /* func_150A8BEC */
            gAnimTranslationCursor = t7;
        }
    }
    gAnimChannelTranslations = transStart;

    /* The root position (0x150A8C0C to 0x150A8DF4) */
    cnt = (nch - 1) * 3;
    if (frameBits(hdr) == 0) { /* dead loads: no bit of the buffers reaches a result (frameBits) */
        d->a = 0;
        d->b = 0;
    } else {
        d->a = be64(d->cur);
        d->b = be64(d->next);
    }
    d->used = 0;
    d->root[0] = (f32)rootBits(d, hdr[6] >> 4, (s32)(s8)hdr[0] << 12);
    v = rootBits(d, hdr[6] & 0xF, (s32)(s8)hdr[2] << 12);
    v = v + (s32)((u32)scale << 12);
    d->root[1] = (f32)v;
    n = hdr[7] & 0xF;
    v = (s32)(s8)hdr[4] << 12;
    if (n != 0) {
        s32 base;
        d->used += n;
        takeBits(d, n, &base, &dv);
        if (hdr[7] & 0x40) { /* .L150A8D74: the root motion, not a position */
            v = 0;
            if (gAnimChannelOffset == 0) {
                f32 last, at;
                gAnimRootMotionEnd = (s16)be16(hdr + 0xA);
                last = anim->numFrames[0];
                last = last - 1.0f;
                at = anim->frame[0];
                if (last < at) { /* .L150A8D5C */
                    s32 endValue = (s16)be16(hdr + 0xA);
                    gAnimRootMotionAtEnd = endValue;
                    dv = endValue - base;
                }
                t8 = mul32(dv, d->frac); /* func_150A8DC4 */
                gAnimRootMotion = (s32)((u32)base << 10) + t8;
            }
        } else {
            t8 = mul32(dv, d->frac);
            base = (s32)((u32)base << 10);
            base = base + t8;
            v += base >> 5;
        }
        shiftBits(d, n); /* func_150A8DE4 */
    }
    d->root[2] = (f32)v;

    /* The angles and scales (.L150A8DFC) */
    do {
        s0 = be16(d->desc);
        n = s0 & 0xF;
        s0 &= 0xFFF0;
        if (n != 0) {
            s32 x;
            needBits(d, n);
            takeBits(d, n, &x, &dv);
            dv = (s32)((u32)dv << 21) >> 21;
            dv = mul32(dv, d->frac);
            dv = dv >> 10;
            x = x + dv;
            s0 += (u32)x << 5;
            shiftBits(d, n);
        }
        *d->angles = (s16)s0;
        if (s0 & 0x10) { /* .L150A8F4C: a scale follows */
            s0 = be16(d->desc + 2);
            d->desc += 4;
            d->angles++;
            n = s0 & 0xF;
            s0 &= 0xFFF0;
            if (n != 0) {
                s32 x;
                needBits(d, n);
                takeBits(d, n, &x, &dv);
                t8 = mul32(dv, d->frac);
                x = (s32)((u32)x << 7);
                t8 = t8 >> 3;
                x = x + t8;
                x = x >> 2;
                s0 += (u32)x;
                shiftBits(d, n);
            }
            *d->scales++ = (s16)s0;
        } else {
            *d->scales++ = 0;
            d->angles++;
            d->desc += 2;
        }
    } while (--cnt != 0);

    /* func_150A8EBC: the changes, up to 0x1000. An id below 0x800 is a byte offset into this decode's angles, which
       gets the value added; any other id names a scale (0 counts as 0x4000), which is multiplied by value / 0x4000. */
    for (;; mods += 2) {
        u32 id = (u16)mods[0];
        if (id == 0x1000) {
            return;
        }
        if ((s32)id < 0x800) {
            s16 *p = (s16 *)((u8 *)angleBase + id);
            *p = (s16)(*p + mods[1]);
        } else {
            s16 *p = (s16 *)((u8 *)gAnimChannelScales + (id & 0x7FF));
            s32 s = *p;
            if (s == 0) {
                s = 0x4000;
            }
            *p = (s16)((u32)mul32(s, mods[1]) >> 14);
        }
    }
}

/* One angle of anim_halfAngleTerms: the sine and the cosine of half the angle a (a full turn is 0x10000), from the
   table. A negative angle gives the negated sine first: (0 - T[i], T[512 - i]) in place of (T[512 - i], T[i]). */
static void halfAngle(s32 a, f32 *c, f32 *s) {
    u32 i = (((u32)a >> 6) << 2) & 0x7FC;
    if (a >= 0) {
        *s = sQuarterSine[i / 4];
        *c = sQuarterSine[(0x800 - i) / 4];
    } else {
        *c = sQuarterSine[i / 4];
        *s = sQuarterSine[(0x800 - i) / 4];
        *c = 0.0f - *c;
    }
}

/* anim_halfAngleTerms (0x150A8918): from the three angles at p, the products of the half-angle terms. f[0] to f[3]
   are $f6 to $f9, f[4] to f[7] are $f10 to $f13, and f[8], f[9] are $f18, $f19. */
static void halfAngleTerms(const s16 *p, f32 *f) {
    f32 c0, s0, c1, s1, c2, s2;
    halfAngle(p[0], &c0, &s0); /* $f0, $f1 */
    halfAngle(p[1], &c1, &s1); /* $f2, $f3 */
    f[0] = c0 * c1;
    f[1] = c0 * s1;
    f[2] = s0 * c1;
    f[3] = s0 * s1;
    halfAngle(p[2], &c2, &s2); /* $f18, $f19 */
    f[8] = c2;
    f[9] = s2;
    f[4] = f[0] * c2;
    f[5] = f[3] * s2;
    f[6] = f[2] * c2;
    f[7] = f[1] * s2;
}

/* The quaternion of one channel's angles (0x150A865C to 0x150A867C, and 0x150A8680 to 0x150A869C). */
static void quatOf(const s16 *p, f32 *q) {
    f32 f[10], f14, f15, f16, f17;
    halfAngleTerms(p, f);
    f14 = f[1] * f[8];
    q[0] = f[4] + f[5];
    f15 = f[2] * f[9];
    q[1] = f[6] - f[7];
    f16 = f[0] * f[9];
    q[2] = f14 + f15;
    f17 = f[3] * f[8];
    q[3] = f16 - f17;
}

/* One row of a bone matrix, scaled by s / 0x4000 when s is not 0. */
static void storeRow(f32 *m, u32 s, f32 x, f32 y, f32 z, f32 unit) {
    if (s != 0) {
        f32 k = (f32)(s32)s;
        k = k * unit;
        x = x * k;
        m[0] = x;
        y = y * k;
        m[1] = y;
        z = z * k;
        m[2] = z;
    } else {
        m[0] = x;
        m[1] = y;
        m[2] = z;
    }
}

/* The translation row of a bone: its offset, plus the decoded translation / 16 (func_150A8808, 0x150A9098). */
static void storeOffset(f32 *m, const u8 *bone, const s16 *tr) {
    f32 o[3];
    int k;
    memcpy(o, bone + 4, 12);
    if (tr != NULL) {
        for (k = 0; k < 3; k++) {
            f32 t = (f32)(s32)tr[k];
            t = t * 0.0625f;
            o[k] = o[k] + t;
        }
    }
    m[12] = o[0];
    m[13] = o[1];
    m[14] = o[2];
}

/* .L150A9000: without a second decode, each bone's rotation from its three angles (a full turn is 0x10000; the top
   two bits choose the quadrant), with its scales and translation. */
static void buildRotations(const u8 *bones, s32 numParts, const s16 *angles, const s16 *scales, const s16 *trans) {
    const f32 unit = 0x1p-14f;
    const u8 *bone = bones;
    do {
        f32 *m = (f32 *)(gAnimMtxCursor + (bone[1] << 6));
        u32 off = bone[2] * 3;
        const s16 *a = angles + off;
        const u16 *s = (const u16 *)(scales + off);
        f32 c[3], sn[3], f6, f7, f8, f9, f12, f13, f14, f15, f16, f17, f18, f19, f20;
        int k;
        storeOffset(m, bone, trans != NULL ? trans + off : NULL);
        for (k = 0; k < 3; k++) {
            /* the angles in the order 0, 2, 1 ($f0 and $f1, $f4 and $f5, $f2 and $f3) */
            static const int order[3] = { 0, 2, 1 };
            u32 v = (u16)a[order[k]] >> 5, q = v & 0x600, i = (v << 2) & 0x7FC;
            f32 *cs = &c[order[k]], *sv = &sn[order[k]];
            if (q == 0x600) {
                *cs = sQuarterSine[i / 4];
                *sv = sQuarterSine[(0x800 - i) / 4];
                *sv = 0.0f - *sv;
            } else if (q == 0x400) {
                *sv = sQuarterSine[i / 4];
                *cs = sQuarterSine[(0x800 - i) / 4];
                *sv = 0.0f - *sv;
                *cs = 0.0f - *cs;
            } else if (q == 0x200) {
                *cs = sQuarterSine[i / 4];
                *sv = sQuarterSine[(0x800 - i) / 4];
                *cs = 0.0f - *cs;
            } else {
                *sv = sQuarterSine[i / 4];
                *cs = sQuarterSine[(0x800 - i) / 4];
            }
            if (k == 1) { /* func_150A9218 */
                f6 = sn[0] * sn[2];
                f7 = c[0] * sn[2];
                f8 = sn[0] * c[2];
                f9 = c[0] * c[2];
            }
        }
        /* func_150A92A8: f0, f1 = c[0], sn[0]; f2, f3 = c[1], sn[1]; f4, f5 = c[2], sn[2] */
        f12 = c[1] * c[2];
        f13 = c[1] * sn[2];
        f14 = 0.0f - sn[1];
        storeRow(m, s[0], f12, f13, f14, unit);
        f15 = f8 * sn[1];
        f15 = f15 - f7;
        f16 = f6 * sn[1];
        f16 = f16 + f9;
        f17 = sn[0] * c[1];
        storeRow(m + 4, s[1], f15, f16, f17, unit);
        f18 = f9 * sn[1];
        f18 = f18 + f6;
        f19 = f7 * sn[1];
        f19 = f19 - f8;
        f20 = c[0] * c[1];
        storeRow(m + 8, s[2], f18, f19, f20, unit);
        bone += 16;
    } while (bone != bones + numParts * 16);
}

/* .L150A863C: with a second decode, each bone's rotation is the blend of two quaternions: the first with weight
   1 - w (f27), the second with weight w (f28), the second negated if their dot product is negative. */
static void blendRotations(const u8 *bones, s32 numParts, const s16 *angles1, const s16 *angles2,
                           const s16 *scales, const s16 *trans, f32 f27, f32 f28) {
    const f32 unit = 0x1p-14f;
    const u8 *bone = bones;
    s32 left = numParts;
    do {
        u32 off = bone[2] * 3;
        const u16 *s = (const u16 *)(scales + off);
        f32 q1[4], q2[4], q[4], dot, f0, f1, f2, f3, f4, f5, f6, f7, f8, f10, f15, f16, f17, f19, f20, f21, f25, f26;
        f32 *m;
        int k;
        quatOf(angles1 + off, q1);
        quatOf(angles2 + off, q2);
        dot = q1[0] * q2[0];
        dot = dot + q1[1] * q2[1];
        dot = dot + q1[2] * q2[2];
        dot = dot + q1[3] * q2[3];
        for (k = 0; k < 4; k++) {
            q1[k] = q1[k] * f27;
        }
        if (dot < 0.0f) {
            for (k = 0; k < 4; k++) {
                q2[k] = 0.0f - q2[k];
            }
        }
        for (k = 0; k < 4; k++) {
            q2[k] = q2[k] * f28;
            q[k] = q1[k] + q2[k];
        }
        f0 = q[0] * q[0];
        f1 = q[1] * q[1];
        f2 = q[2] * q[2];
        f0 = f0 + f1;
        f1 = q[3] * q[3];
        f0 = f0 + f2;
        f0 = f0 + f1;
        f4 = 2.0f / f0;
        f0 = q[1] * f4;
        f1 = q[2] * f4;
        f2 = q[3] * f4;
        m = (f32 *)(gAnimMtxCursor + (bone[1] << 6));
        f3 = q[0] * f0;
        f4 = q[0] * f1;
        f5 = q[0] * f2;
        f6 = q[1] * f0;
        f7 = q[1] * f1;
        f8 = q[1] * f2;
        f20 = f7 + f5;
        f17 = q[3] * f2;
        f21 = f8 - f4;
        f15 = q[2] * f1;
        f25 = f8 + f4;
        f16 = q[2] * f2;
        f19 = f15 + f17;
        f19 = 1.0f - f19;
        f26 = f16 - f3;
        f10 = f6 + f15;
        f10 = 1.0f - f10;
        f4 = f16 + f3;
        f2 = f7 - f5;
        f3 = f6 + f17;
        f3 = 1.0f - f3;
        storeRow(m, s[0], f19, f20, f21, unit);
        storeRow(m + 4, s[1], f2, f3, f4, unit);
        storeRow(m + 8, s[2], f25, f26, f10, unit);
        storeOffset(m, bone, trans != NULL ? trans + off : NULL);
        bone += 16;
    } while (--left != 0);
}

/* func_150A956C: m = m * p for the rotation rows and the translation row (column 3 is not read or written), in the
   original's order of products and sums. */
static void composeBone(f32 *m, const f32 *p) {
    f32 m0 = m[0], m1 = m[1], m2 = m[2], m4 = m[4], m5 = m[5], m6 = m[6], m8 = m[8], m9 = m[9], m10 = m[10];
    f32 m12 = m[12], m13 = m[13], m14 = m[14];
    m[0] = (m0 * p[0] + m1 * p[3]) + m2 * p[6];
    m[1] = (m2 * p[7] + m0 * p[1]) + m1 * p[4];
    m[2] = (m0 * p[2] + m1 * p[5]) + m2 * p[8];
    m[4] = (m4 * p[0] + m5 * p[3]) + m6 * p[6];
    m[5] = (m6 * p[7] + m4 * p[1]) + m5 * p[4];
    m[6] = (m4 * p[2] + m5 * p[5]) + m6 * p[8];
    m[8] = (m8 * p[0] + m9 * p[3]) + m10 * p[6];
    m[9] = (m10 * p[7] + m8 * p[1]) + m9 * p[4];
    m[10] = (m8 * p[2] + m9 * p[5]) + m10 * p[8];
    m[12] = ((m12 * p[0] + p[9]) + m13 * p[3]) + m14 * p[6];
    m[13] = ((m12 * p[1] + p[10]) + m13 * p[4]) + m14 * p[7];
    m[14] = ((m12 * p[2] + p[11]) + m13 * p[5]) + m14 * p[8];
}

/* The handler of remap index k, called as 0x150A976C does (every register saved, so it changes only memory). */
static void callHandler(u32 k) {
    if (k >= 6 || sAnimHandlers[k].flag == 0) {
        /* Past the table, or an entry that the original enters with `jr` (none has the flag 0). */
        port_fatal("anim_buildBoneMatrices: remap index %u has no handler", k);
    }
    sAnimHandlers[k].fn();
}

/* func_150A9400: the parent of the first bone is the transform, with the root position (/ 1024) turned by it and
   added to its translation; each other bone's parent is the matrix of its parent's slot, read after that bone was
   built. After each bone, the handler that the remap names, if any. The original's path that keeps the parent in
   registers (.L150A9538) is never taken: $s6 is -1 at each test (func_150A96DC). */
static void composeAll(const f32 *transform, const u8 *bones, s32 numParts, const u8 *remap, f32 *root) {
    f32 p[12], t;
    const u8 *bone = bones;
    const u8 *remapAt = remap;
    s32 left = numParts;
    int k;
    for (k = 0; k < 3; k++) {
        p[k] = transform[k];
        p[3 + k] = transform[4 + k];
        p[6 + k] = transform[8 + k];
        p[9 + k] = transform[12 + k];
    }
    for (k = 0; k < 3; k++) {
        root[k] = root[k] * 0x1p-10f;
    }
    *gAnimMtxCursorPtr = gAnimMtxCursor + numParts * 64;
    for (k = 0; k < 3; k++) {
        t = root[0] * p[k];
        t = t + root[1] * p[3 + k];
        t = t + root[2] * p[6 + k];
        p[9 + k] = p[9 + k] + t;
    }
    for (;;) {
        composeBone((f32 *)(gAnimMtxCursor + (bone[1] << 6)), p);
        left--;
        if (remap != NULL && *remapAt != 0) {
            callHandler(*remapAt);
        }
        if (left == 0) {
            return;
        }
        bone += 16;
        {
            const f32 *q = (const f32 *)(gAnimMtxCursor + (bone[0] << 6));
            for (k = 0; k < 3; k++) {
                p[k] = q[k];
                p[3 + k] = q[4 + k];
                p[6 + k] = q[8 + k];
                p[9 + k] = q[12 + k];
            }
            if (remap != NULL) {
                remapAt = remap + bone[1];
            }
        }
    }
}

/* func_150A8414: blends the two decodes with weight w (0 to 1023, of 1024) of the second. angles2 and scales2 are
   where the second decode started ($f13 and $f14). The scales: a scale of 0 counts as 0x4000 when the other is not
   0, and two scales of 0 stay 0. The translations and the root position: the first, moved toward the second. */
static void blend(AnimDecode *d, const f32 *first, s16 *angles2, s16 *scales2, const u8 *bones, s32 numParts,
                  s32 w) {
    s16 *s5 = gAnimBoneScales, *s7 = scales2, *end, *t8, *tend, *trans;
    s32 t1 = 0;
    f32 f20, f28, f27, dr[3];
    int k;

    if (d->hdr[7] & 0x20) {
        t1 = angles2[1];
    }
    gAnimModAngle = t1;
    f20 = (f32)w;
    f28 = f20 / 1024.0f;
    f27 = 1.0f - f28;
    for (k = 0; k < 3; k++) {
        dr[k] = first[k] - d->root[k];
    }
    for (k = 0; k < 3; k++) {
        dr[k] = dr[k] * f27;
    }
    end = s7 + numParts * 3;
    do { /* .L150A84DC */
        s32 b = (u16)*s7++, a = (u16)*s5++, t2;
        if (b == 0 && a == 0) {
            continue;
        }
        if (b == 0) {
            b = 0x4000;
        } else if (a == 0) {
            a = 0x4000;
        }
        t2 = b - a; /* func_150A851C */
        t2 = mul32(t2, w);
        t2 = t2 >> 10;
        s5[-1] = (s16)(t2 + a);
    } while (end != s7);

    t8 = gAnimBoneTranslations; /* func_150A8538 */
    tend = t8 + numParts * 3;
    trans = gAnimBoneTranslations;
    if (t8 == gAnimTranslationCursor) {
        if (gAnimChannelTranslations == NULL) {
            trans = NULL;
        } else {
            do { /* .L150A856C: only the second decode wrote translations, from the same place */
                s32 v = mul32(*t8, w);
                *t8++ = (s16)(v >> 10);
            } while (tend != t8);
        }
    } else if (gAnimChannelTranslations == NULL) {
        do { /* .L150A85AC: only the first */
            s32 x = *t8, v = -x;
            v = mul32(v, w);
            v = v >> 10;
            *t8++ = (s16)(v + x);
        } while (tend != t8);
    } else {
        const s16 *a = gAnimBoneTranslations, *b = gAnimChannelTranslations;
        do { /* .L150A85E4 */
            s32 x = *a++, v = *b++ - x;
            v = mul32(v, w);
            v = v >> 10;
            *t8++ = (s16)(v + x);
        } while (tend != t8);
    }
    for (k = 0; k < 3; k++) {
        d->root[k] = dr[k] + d->root[k];
    }
    blendRotations(bones, numParts, gAnimBoneAngles, angles2, gAnimBoneScales, trans, f27, f28);
}

/*
 * anim_buildBoneMatrices (bonematrices.s, 0x150A81D0). cursor points at the matrix pool's cursor, which ends past
 * the numParts matrices. mods is a list of (id, value) pairs up to the id 0x1000 (decodeChannel), applied to each
 * decode. remap (NULL: none) gives the handler of each bone slot. scale is added to the root's y (<< 12).
 */
void anim_buildBoneMatrices(void *cursor, MtxF transform, AnimInstance *anim, void *bones, s32 numParts, s16 *arg5,
                            u8 *remap, s32 scale) {
    AnimDecode d;
    s16 *work, *angles2, *scales2;
    u32 n12;
    s32 w;

    gAnimMtxCursorPtr = (u8 **)cursor;
    gAnimMtxCursor = *gAnimMtxCursorPtr;
    gAnimRootMotionEnd = 0;
    gAnimQuatLerpNext = 0;
    gAnimRootMotionAtEnd = 0;
    if (anim == NULL) { /* anim_copyRootMtx (bonemtxstate.s) */
        memcpy(gAnimMtxCursor, transform, 64);
        *gAnimMtxCursorPtr = gAnimMtxCursor + 64;
        return;
    }
    if (anim->blendTimer <= 0) {
        gAnimQuatLerpNext = anim->header[0][7] & 0x10;
    }
    n12 = anim->header[0][1] * 12;
    work = sAnimWork;
    gAnimBoneTranslations = work;
    gAnimBoneScales = work + n12 / 2;
    gAnimBoneAngles = work + n12;
    gAnimTranslationCursor = gAnimBoneTranslations;
    gAnimBoneTable = bones;

    checkFrameData(anim, 0);
    if (anim->blendTimer > 0) {
        checkFrameData(anim, 1);
    }
    d.anim = anim;
    d.hdr = anim->header[0];
    d.angles = gAnimBoneAngles;
    d.scales = gAnimBoneScales;
    decodeChannel(&d, 0, anim->frameBuf[0], (u8)anim->nextFrameOffset[0], anim->frame[0], scale, arg5);

    if (gAnimQuatLerpNext != 0) {
        /* The same frame again, from its next frame's data: the original keeps the first root in $f10 to $f12. */
        f32 first[3];
        memcpy(first, d.root, sizeof(first));
        gAnimRootMotionCur = gAnimRootMotion;
        angles2 = d.angles;
        scales2 = d.scales;
        d.hdr = anim->header[0];
        decodeChannel(&d, 0, anim->frameBuf[0] + (u8)anim->nextFrameOffset[0], 0, anim->frame[0], scale, arg5);
        w = gAnimQuatLerpFrac;
        if (gAnimRootMotionEnd != 0) {
            s32 v = gAnimRootMotionCur;
            if (gAnimRootMotionAtEnd == 0) {
                s32 c = gAnimRootMotionCur;
                v = mul32(gAnimRootMotion - c, w);
                v = (v >> 10) + c;
            }
            gAnimRootMotion = v;
        }
        blend(&d, first, angles2, scales2, bones, numParts, w);
    } else if (anim->blendTimer > 0) {
        /* The previous animation, channel 1 */
        f32 first[3];
        memcpy(first, d.root, sizeof(first));
        angles2 = d.angles;
        scales2 = d.scales;
        d.hdr = anim->header[1];
        decodeChannel(&d, 1, anim->frameBuf[1], (u8)anim->nextFrameOffset[1], anim->frame[1], scale, arg5);
        blend(&d, first, angles2, scales2, bones, numParts, anim->blendTimer);
    } else {
        s32 t1 = 0;
        if (anim->header[0][7] & 0x20) {
            t1 = gAnimBoneAngles[1];
        }
        gAnimModAngle = t1;
        buildRotations(bones, numParts, gAnimBoneAngles, gAnimBoneScales, gAnimChannelTranslations);
    }
    composeAll(transform[0], bones, numParts, remap, d.root);
}
