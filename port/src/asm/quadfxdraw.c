/* Native version of Effects/ObjectList/quadfxdraw.s. */
#include "port/memory.h"
#include "shared.h"
#include "conker/effect.h"
#include "conker/game.h"
#include "conker/math.h"
#include "conker/sprite.h"
#include "conker/texture.h"
#include "port/host.h"
#include <stdint.h>

extern u8 gShadowTexBuffer[0x1040];

/* The US code adds its offsets to the address of camera_global_Cameras, a pointer-sized global.
   The four player indices land inside these objects. Select bit 0 of the big-endian word. */
static int viewHidden(s16 view) {
    switch (view) {
    case 0: return gParticleModelUseCounts[0x17a / 2] & 1;
    case 1: return (u32)(uintptr_t)gObjectLists[0][0x130 / 4] & 1;
    case 2: return gSpriteTypeFrames[0x4a8 / 4] & 1;
    case 3: {
        /* The shadow pass renders CI8 texels at the first 64-byte boundary in the buffer.
           The US byte at 0x800de2c3 is row 9, column 3 from its image origin at 0x800de080. */
        u32 padding = (0u - (u32)(uintptr_t)gShadowTexBuffer) & 63u;
        return gShadowTexBuffer[padding + 9 * 64 + 3] & 1;
    }
    default: port_fatal("effect_drawQuadFx: invalid player view %d", view);
    }
}

/* texturetables.c defines these descriptors with a pointer to a static array of asset IDs. A signed
   comparison in the US assembly uses that pointer itself as the key. Its low halfword survives in
   gCachedTexture. Use the original array address for these descriptors even when the host relocates it. */
static u32 textureKey(const TextureDesc *desc) {
    static const struct {
        const TextureDesc *desc;
        u32 address;
    } tables[] = {
        { &D_80090388, 0x80090358 }, { &D_80090494, 0x80090480 }, { &D_800904B4, 0x800904a0 },
        { &D_8009053C, 0x80090538 }, { &D_80090600, 0x800905fc }, { &D_80090634, 0x80090620 },
        { &D_8009066C, 0x80090640 }, { &D_80090660, 0x80090648 }, { &D_80090678, 0x80090650 },
        { &D_80090684, 0x80090658 }, { &D_800906C4, 0x8009069c }, { &D_800906F8, 0x800906d0 },
        { &D_80090730, 0x8009071c }, { &D_8009077C, 0x80090768 }, { &D_8009078C, 0x80090788 },
        { &D_80090798, 0x80090788 }, { &D_800907FC, 0x800907f8 }, { &D_8009080C, 0x80090808 }
    };
    if ((s32)desc->addr < 0) {
        for (u32 i = 0; i < sizeof(tables) / sizeof(tables[0]); i++) {
            if (desc == tables[i].desc) {
                return tables[i].address;
            }
        }
    }
    return desc->addr;
}

static Gfx *command(Gfx *dl, u32 w0, u32 w1) {
    dl->words.w0 = w0;
    dl->words.w1 = w1;
    return dl + 1;
}

static void rotate(f32 *y, f32 *axis, f32 sine, f32 cosine) {
    f32 oldY = *y;
    *y = oldY * cosine + *axis * sine;
    *axis = *axis * cosine - oldY * sine;
}

Gfx *effect_drawQuadFx(Gfx *dl, QuadFx *fx, s16 view) {
    QuadFxData *q = &fx->data;
    if ((q->flags & 0x8000) && viewHidden(view)) {
        return dl;
    }

    TextureDesc *desc = gEffectAnimTextures[q->animIndex];
    u32 frame = (u32)(s32)q->frame >> 8;
    u32 texture = textureKey(desc);
    if ((s32)texture >= 0x10000000) {
        texture = *(u32 *)port_hostPtr(texture + frame * 4);
        frame = 0;
    }
    int sync = ((s32)texture == (s16)((u32)gCachedTexture >> 16) &&
                (s32)frame == (s16)((u32)gCachedTextureFrame >> 16));
    if (!sync) {
        gCachedTexture = (s32)((texture << 16) | ((u32)gCachedTexture & 0xffff));
        gCachedTextureFrame = (s32)((frame << 16) | ((u32)gCachedTextureFrame & 0xffff));
        /* Both draw dispatches keep fx in s0. Its spill is the ninth argument at sp+32. */
        dl = sprite_loadDescFrame(dl, desc, q->frame, NULL, 0, 0, 0, 2, (s32)(uintptr_t)fx);
    }

    u8 tilt = (u16)q->unk9C >> 8, heading = q->heading >> 8;
    f32 st = 0, ct = 0, sh = 0, ch = 0;
    if (tilt) {
        st = math_sinBinAngle(tilt);
        ct = math_cosBinAngle(tilt);
    }
    if (heading) {
        sh = math_sinBinAngle(heading);
        ch = math_cosBinAngle(heading);
    }

    f32 dx = q->halfWidth * gMainCameraAngleSinCos[1];
    f32 dz = q->halfWidth * gMainCameraAngleSinCos[0];
    f32 bottom = -(f32)q->halfHeight, top = q->halfHeight;
    u16 flags = q->flags;
    if (flags & 0x200) {
        bottom = 0;
        top *= 2;
    } else if (flags & 0x4000) {
        bottom *= 2;
        top = 0;
    }
    f32 x[4] = { dx, -dx, -dx, dx };
    f32 y[4] = { bottom, bottom, top, top };
    f32 z[4] = { -dz, dz, dz, -dz };
    if (tilt) {
        for (int i = 0; i < 4; i++) {
            rotate(&y[i], &z[i], st, ct);
        }
    }
    if (heading) {
        for (int i = 0; i < 4; i++) {
            rotate(&y[i], &x[i], sh, ch);
        }
    }

    /* The original completes all twelve conversions before its first vertex store. */
    s32 offset[4][3];
    for (int i = 0; i < 4; i++) {
        offset[i][0] = cvtws(x[i]);
        offset[i][1] = cvtws(y[i]);
        offset[i][2] = cvtws(z[i]);
    }
    /* The index is loaded with lb. Write the cached mapping, and emit the uncached address. */
    Vtx *v = (Vtx *)port_hostPtr((u32)(uintptr_t)q + (s8)gDrawBufferIndex * 64u);
    s16 cx = q->x, cy = q->y, cz = q->z;
    for (int i = 0; i < 4; i++) {
        v[i].v.ob[0] = (s16)((u32)offset[i][0] + cx);
        v[i].v.ob[1] = (s16)((u32)offset[i][1] + cy);
        v[i].v.ob[2] = (s16)((u32)offset[i][2] + cz);
        v[i].v.flag = 0;
    }

    /* With no combine flag, t2 still holds the last vertex's packed Y (bits 47..32). Its low
       halfword is always zero, but the equality test uses all 64 bits. */
    u64 combine = (u64)(u16)v[3].v.ob[1] << 32;
    if (flags & 8) combine = 1;
    else if (flags & 0x10) combine = 2;
    else if (flags & 0x400) combine = 4;
    else if (flags & 0x1000) combine = 5;
    else if (flags & 0x2000) combine = 6;
    if (combine != (u64)(s64)gCachedCombineKey) {
        gCachedCombineKey = (s16)combine;
        if (sync) {
            dl = command(dl, 0xe7000000, 0);
        }
        sync = 0;
        switch (combine) {
        case 1: dl = command(dl, 0xfc121824, 0xff33ffff); break;
        case 2: dl = command(dl, 0xfcffffff, 0xfffcf279); break;
        case 4: dl = command(dl, 0xfc123224, 0xff67ffff); break;
        case 5: dl = command(dl, 0xfcffb3ff, 0xff667f3f); break;
        case 6:
            dl = command(dl, 0xef182c0f, 0x0c184b50);
            dl = command(dl, 0xfc1235ff, 0xfffffe38);
            break;
        default: dl = command(dl, 0xfcff99ff, 0xff327f3f); break;
        }
    }
    if ((flags & 0x800) && gCachedPrimA != q->alpha) {
        gCachedPrimA = q->alpha;
        dl = command(dl, 0xfa000000, q->alpha);
    }
    s16 mode = (flags & 0x20) ? 1 : (flags & 0x2000) ? 3 : 2;
    if (gCachedRenderModeKey != mode) {
        gCachedRenderModeKey = mode;
        if (mode != 3) {
            if (sync) {
                dl = command(dl, 0xe7000000, 0);
            }
            dl = command(dl, 0xef082c0f | gSpriteTlutMode, mode == 1 ? 0x0f0a3238 : 0x00504b50);
        }
    }
    dl = command(dl, 0x01004008, (u32)(uintptr_t)v | 0xa0000000);
    dl = command(dl, 0x05000402, 0);
    return command(dl, 0x05000604, 0);
}
