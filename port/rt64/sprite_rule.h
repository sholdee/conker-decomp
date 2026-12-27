/* World sprites that the CPU projects to screen rectangles (ADR 0023). The game side records the input of
   each sprite, and the renderer calculates its commands again for an in-between picture. Both use the rules
   below: the steps of sprite_drawWorld (spritedraw.c) and particle_drawSpriteParticle (spriteparticle.c)
   from the world position to the display list, in the same order and precision. */
#pragma once
#include "side_list.h"

typedef struct {
    uint32_t depth;    /* second word of G_SETPRIMDEPTH */
    uint32_t words[6]; /* G_TEXRECT, G_RDPHALF_1, G_RDPHALF_2 */
    float origin;      /* projected centre in X (ConkerPlacement.origin) */
    int cut;           /* ConkerPlacement.cut */
    int wraps;         /* an edge does not fit in the 12 bits of the command */
} ConkerSpriteDraw;

static inline int sprite_clamp16(int v) {
    int16_t s = (int16_t)v;
    return s > 0 ? s : 0;
}

/* gSPScisTextureRectangle */
static inline void sprite_rectangle(ConkerSpriteDraw *out, int xl, int yl, int xh, int yh,
                                    int s, int t, int dsdx, int dtdy) {
    const int x = sprite_clamp16(xl), y = sprite_clamp16(yl), right = sprite_clamp16(xh), low = sprite_clamp16(yh);
    if ((int16_t)xl < 0) {
        const int cut = ((int16_t)xl * (int16_t)dsdx) >> 7;
        s -= (int16_t)dsdx < 0 ? (cut > 0 ? cut : 0) : (cut < 0 ? cut : 0);
    }
    if (yl < 0) {
        const int cut = ((int16_t)yl * (int16_t)dtdy) >> 7;
        t -= (int16_t)dtdy < 0 ? (cut > 0 ? cut : 0) : (cut < 0 ? cut : 0);
    }
    out->wraps = x > 4095 || y > 4095 || right > 4095 || low > 4095 || xl != (int16_t)xl || yl != (int16_t)yl ||
                 xh != (int16_t)xh || yh != (int16_t)yh;
    out->words[0] = 0xe4000000 | (uint32_t)(right & 4095) << 12 | (uint32_t)(low & 4095);
    out->words[1] = (uint32_t)(x & 4095) << 12 | (uint32_t)(y & 4095);
    out->words[2] = 0xe1000000;
    out->words[3] = (uint32_t)s << 16 | ((uint32_t)t & 0xffff);
    out->words[4] = 0xf1000000;
    out->words[5] = (uint32_t)dsdx << 16 | ((uint32_t)dtdy & 0xffff);
}

/* 1 if the game would draw the sprite. The matrix is view times projection, with the translation in row 3. */
static inline int sprite_place_world(const ConkerSprite *p, const ConkerSpriteView *v, const float (*m)[4],
                                     ConkerSpriteDraw *out) {
    float clip[4];
    for (int i = 0; i < 4; i++) {
        float a = m[0][i] * p->position[0], b = m[1][i] * p->position[1], c = m[2][i] * p->position[2];
        a = a + b;
        c = c + m[3][i];
        clip[i] = a + c;
    }
    const float w = clip[3];
    if (!((p->rule == SPRITE_WORLD ? 4000.0f : 6000.0f) > w) || !(w > v->nearest) || w == 0) return 0;
    const float inverse = 1.0f / w;
    if (p->rule == SPRITE_WORLD) {
        float x = v->half[0] * clip[0] * inverse, y = v->half[1] * clip[1] * inverse;
        x += v->center[0];
        y = v->center[1] - y;
        if (p->size[0] == 0 || p->size[1] == 0) return 0;
        const float sx = p->size[0] * v->project[0], sy = p->size[1] * v->project[1];
        float width = p->texture[0] * sx * inverse, height = p->texture[1] * sy * inverse;
        x -= width * 0.5f;
        y -= height * 0.5f;
        if (!(v->left <= x + width && x < v->right && v->top <= y + height && y < v->bottom)) return 0;
        out->origin = x + width * 0.5f;
        out->cut = x < 0 && x > -8192 ? (int)x * 4 : 0;
        const int ix = (int)x, iy = (int)y, iw = (int)w, wide = (int)sx, high = (int)sy;
        /* The game divides by these. A sprite smaller than one unit never reaches the screen there. */
        if (!wide || !high) return 0;
        if (width < 2.0f) width = 2.0f;
        int dsdx = (iw << 10) / wide, dtdy = (iw << 10) / high;
        const int tfrac = (int)(((32.0f - (y - iy) * 32) * w) / high);
        int s = (int)(((32.0f - (x - ix) * 32) * w) / wide) + 0x2000, t = tfrac + 0x2000;
        if (p->flags & SPRITE_FLIP_S) {
            s = (p->texture[0] + 0xff) << 5;
            dsdx = -dsdx & 0xffff;
        }
        if (p->flags & SPRITE_FLIP_T) {
            t = ((p->texture[1] + 0xff) << 5) - tfrac;
            dtdy = -dtdy & 0xffff;
        }
        const float depth = (clip[2] / w * v->depthScale + v->depthOffset) * 32.0f;
        out->depth = (uint32_t)(int)depth << 16;
        sprite_rectangle(out, ix * 4, iy * 4, ((int)(width - 1.0f) + ix) * 4, ((int)(height - 1.0f) + iy) * 4,
                         s, t, dsdx, dtdy);
        return 1;
    }
    const float x = v->center[0] + (clip[0] * v->half[0]) * inverse;
    const float y = v->center[1] - (clip[1] * v->half[1]) * inverse;
    float sx = p->size[0] * inverse * v->project[0] * 16.94900131f;
    float sy = p->size[1] * inverse * v->project[1] * 16.94900131f;
    if (p->flags & SPRITE_MAX) {
        if (p->largest < sx) sx = p->largest;
        if (p->largest < sy) sy = p->largest;
    }
    if (p->flags & SPRITE_MIN) {
        if (sx < p->smallest) sx = p->smallest;
        if (sy < p->smallest) sy = p->smallest;
    }
    float left = x - sx, right = x + sx, top = y - sy, low = y + sy;
    if (!(v->left <= right && left <= v->right && v->top <= low && top <= v->bottom)) return 0;
    left *= 4.0f;
    top *= 4.0f;
    right *= 4.0f;
    low *= 4.0f;
    out->origin = x;
    out->cut = left < 0 && left >= -32768 ? (int)left : 0;
    int dsdx = left < right ? (int)((4096.0f * p->texture[0]) / (right - left)) : 0;
    int dtdy = low - top > 0.0f ? (int)((4096.0f * p->texture[1]) / (low - top)) : 0;
    int s = 0, t = 0;
    if (p->flags & SPRITE_FLIP_S) {
        s = (p->texture[0] - 1) << 5;
        dsdx = -dsdx & 0xffff;
    }
    if (p->flags & SPRITE_FLIP_T) {
        t = (p->texture[1] - 1) << 5;
        dtdy = -dtdy & 0xffff;
    }
    const float depth = (clip[2] * inverse * v->depthScale + v->depthOffset) * 32.0f;
    out->depth = (uint32_t)(int)depth << 16;
    sprite_rectangle(out, (int)left, (int)top, (int)right, (int)low, s, t, dsdx, dtdy);
    return 1;
}
