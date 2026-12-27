/* ADR 0024, proposed anchors. Use synthetic inputs and the game's image emitter. */
#include "../src/play/draw_census.h"
#include "../src/play/play_groups.h"
#include "../src/play/play_sprites.h"
#include "../src/play/widescreen_hud.h"
#include "../src/play/widescreen_views.h"
#include "conker/boot.h"
#include "conker/cutscene.h"
#include "conker/flare.h"
#include "conker/game.h"
#include "conker/hud.h"
#include "conker/level.h"
#include "conker/particle.h"
#include "conker/player.h"
#include "conker/save.h"
#include "conker/screen.h"
#include "conker/sprite.h"
#include "conker/text.h"
#include "conker/texture.h"
#include "conker/view.h"
#include "port/host.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

#define EXPECT(test) do { if (!(test)) port_fatal("HUD fixture line %d layout %d: %s", \
    __LINE__, gScreenLayout, #test); } while (0)
extern Mtx *gHudClockMtx;
extern float gSpriteLeft, gSpriteWidth;
extern f32 gSpriteScaleX, gSpriteScaleY, gSpriteTop, gSpriteDepth, gSpriteHeight;
extern f32 gIrisCentres[4][2];
extern u8 gFlashAlphas[4], gFadeFixedAlphas[4];
static Gfx dl[128];
static ConkerDraw draws[128];
static ConkerMatrix matrices[8];
static ConkerSideList side;

static Gfx *rect(Gfx *p, int x, int y) {
    gSPScisTextureRectangle(p++, x*4, y*4, (x+8)*4, (y+8)*4, 0, 0, 0, 1024, 1024);
    return p;
}

/* Keep original PCs and operands, just as the walker does before relocation. */
static const ConkerAnchor *resolve(Gfx *end, unsigned count) {
    u32 words[256];
    side = (ConkerSideList){.submission = {.slot = gDrawBufferIndex, .buffer = gDrawBufferIndex},
                            .matrices = matrices, .draws = draws};
    for (int i = 0; dl + i < end; ++i) {
        u32 a = words[2*i] = dl[i].words.w0, b = words[2*i+1] = dl[i].words.w1;
        ConkerCommand cmd = {i, (u32)(uintptr_t)(dl+i), gCurrentView};
        unsigned op = a >> 24;
        if (op == G_MTX)
            matrices[side.matrixCount++] = (ConkerMatrix){.command=cmd, .operand=b};
        if (op == G_TEXRECT || op == G_FILLRECT || (op == G_MTX && (a & G_MTX_PROJECTION)))
            draws[side.drawCount++] = (ConkerDraw){.command=cmd, .operand=b, .w0=a,
                                                   .target=0x100000, .role="unknown"};
    }
    wide_hudSubmit(&side.submission);
    wide_hudResolve(&side, draws, words);
    EXPECT(side.anchorCount == (wide_enabled() ? count : 0));
    for (unsigned i = 1; i < side.anchorCount; ++i)
        EXPECT(side.anchors[i-1].index < side.anchors[i].index);
    for (int i = 0; dl+i < end; ++i)
        EXPECT(words[2*i] == dl[i].words.w0 && words[2*i+1] == dl[i].words.w1);
    return side.anchors;
}

static void cards(void) {
    static Mtx clock[2];
    gHudClockMtx = clock;
    gHudClockShown = 1;
    gIsMultiplayer = 0;
    Gfx *p = dl;
    gSPMatrix(p++, 0x1000, G_MTX_LOAD);
    gSPMatrix(p++, 0x2000, G_MTX_LOAD);
    gSPMatrix(p++, (u32)(uintptr_t)&clock[gDrawBufferIndex], G_MTX_LOAD);
    gSPMatrix(p++, (u32)(uintptr_t)&gHudWaterStage.mtx[gDrawBufferIndex], G_MTX_LOAD);
    p = rect(p, 230, 56);
    wide_hudBegin();
    wide_hudOverlay(dl, p);
    const ConkerAnchor *a = resolve(p, 5);
    if (wide_enabled()) for (int i = 0; i < 5; ++i)
        EXPECT(a[i].place.origin == (i < 2 ? 0 : 292));
    gHudClockShown = 0;

    /* Fixed pause stack, results columns and pips, tiled title and cursor. */
    p = dl;
    gDPFillRectangle(p++, 0, 0, 291, 215);
    gSPMatrix(p++, 0x3000, G_MTX_LOAD | G_MTX_PROJECTION);
    gSPMatrix(p++, 0x1000, G_MTX_LOAD);
    for (int i = 0; i < 8; ++i) p = rect(p, 120+i*8, 42);
    wide_hudCards(dl, p);
    a = resolve(p, 9);
    if (!wide_enabled()) return;
    EXPECT(!strcmp(draws[0].role, "background"));
    for (int i = 0; i < 9; ++i) EXPECT(a[i].place.origin == 146);

    /* A replaced command at the same PC must lose its old role. */
    wide_hudCards(dl, p);
    p[-3].words.w1++;
    resolve(p, 8);
    EXPECT(!strcmp(draws[side.drawCount-1].role, "unknown"));
    wide_hudCards(dl, p);
    p[-1].words.w1++;
    resolve(p, 8);
    EXPECT(!strcmp(draws[side.drawCount-1].role, "unknown"));
}

static void multiplayer(void) {
    gIsMultiplayer = 1;
    gHumanCount = gScreenLayout + 1;
    Gfx *p = dl;
    for (int i = 0; i < gHumanCount; ++i) {
        gMatchState.players[i].lives = 1;
        int l = gViews[i].left + 8, r = gViews[i].right - 18, y = gViews[i].top + 8;
        gDPSetTextureImage(p++, G_IM_FMT_RGBA, G_IM_SIZ_32b, 1, 0);
        p = rect(p, l, y);
        gDPSetTextureImage(p++, G_IM_FMT_RGBA, G_IM_SIZ_16b, 1, 0);
        p = rect(p, l, y+8);
        p[-2].words.w1 = 0x062000a0;
        p = rect(p, r, y);
        p = rect(p, r, y+8);
    }
    for (int size = 63; size >= 31; size -= 32) {
        gDPSetTextureImage(p++, G_IM_FMT_IA, G_IM_SIZ_16b, 1, 0);
        gDPSetTileSize(p++, 0, 0, 0, size*4, size*4);
        for (int i = 0; i < gHumanCount; ++i) {
            gDPSetCombine(p++, 0x129a25, 0xff37ffff);
            p = rect(p, gViews[size == 63 ? 0 : i].right - 40, gViews[i].top + 25);
            gDPSetCombine(p++, 0x62fec5, 0xfffffbfd);
            p = rect(p, 145, 108); /* dot outside the panel */
        }
    }
    wide_hudBegin();
    wide_hudOverlay(dl, p);
    const ConkerAnchor *a = resolve(p, 8*gHumanCount);
    for (int i = 0; i < gHumanCount; ++i) {
        int l = gViews[i].left, r = gViews[i].right;
        for (int j = 0; j < 4; ++j) {
            ConkerPlacement q = a[4*i+j].place;
            EXPECT(q.left == l && q.right == r && q.origin == (j < 2 ? l : r));
            q = a[(j < 2 ? 4 : 6)*gHumanCount + 2*i + j%2].place;
            EXPECT(q.origin == r && q.offset == (j < 2 ? r - (int)gViews[0].right : 0));
            EXPECT(q.top == (int)gViews[i].top && q.bottom == (int)gViews[i].bottom);
        }
    }
}

/* Stand in for the private queue node and the draws inside its drain. */
static struct { Actor *actor; float scale; s16 x, y; u8 attr[12]; void *next; u8 text[64]; } line;
static int projected;
s32 fixture_sprite_project(float x, float y, float z, float *sx, float *sy, float *sz, float *sw, float far) {
    (void)far;
    *sx = x;
    /* The lens flares (readBacks) also read the other results. */
    if (sy) *sy = y;
    if (sz) *sz = z;
    if (sw) *sw = 1;
    return 1;
}

/* The build names the fixtures as the real functions. These are the game's own. */
#undef __real_text_drawBox
#undef __real_text_drawString
Gfx *__real_text_drawBox(Gfx *, TextBox *, s32);
Gfx *__real_text_drawString(Gfx *, f32, f32, u8 *, u8, u8, u8, u8, f32, f32, s32);
static int useReal;

Gfx *fixture_text_drawString(Gfx *p, float x, float y, u8 *s, u8 r, u8 g, u8 b, u8 a, float sx, float sy, s32 n) {
    if (useReal) return __real_text_drawString(p, x, y, s, r, g, b, a, sx, sy, n);
    return rect(p, x, y);
}

Gfx *fixture_text_drawQueue(Gfx *p) {
    float x;
    if (projected) sprite_project(46.25f, 0, 0, &x, NULL, NULL, NULL, 0);
    for (int i = 1; i >= 0; --i)
        p = text_drawString(p, line.x+i, line.y+i, line.text, 0, 0, 0, 0, 1, 1, 1);
    wide_hudFree(&line);
    return p;
}

Gfx *fixture_text_drawBox(Gfx *p, TextBox *b, s32 v) {
    if (useReal) return __real_text_drawBox(p, b, v);
    if (!b->visible && b->config->flags & 2) return p; /* as the game does */
    if (b->visible) {
        if (b->config->flags & 2) { /* the filter of text_drawBox */
            float xoff = b->width / gTextBoxTexture.width * gTextBoxTailTexture.width * 0.25f * b->scale;
            if (b->angle > 1.5707964f) b->bubbleX += (b->x + xoff - b->bubbleX) * 0.3f;
            else b->bubbleX += (b->x - xoff - b->bubbleX) * 0.3f;
        }
        /* The body, and a letter that the game skips outside the view. */
        float half = b->width * .575f, letter = b->centerX + b->halfTextWidth;
        gSPScisTextureRectangle(p++, (s32)(b->centerX - half) * 4, 16, (s32)(b->centerX + half) * 4, 80,
                                0, 0, 0, 1024, 1024);
        if (letter + 8 < gViews[0].left || letter >= gViews[0].right) return p;
        return rect(p, letter, 6);
    }
    return rect(rect(rect(p, 12, 4), 13, 5), 11, 6);
}

static Gfx ref[128];
static void same(const Gfx *refEnd, const Gfx *end) {
    EXPECT(refEnd - ref == end - dl);
    for (long i = 0; i < end - dl; ++i)
        EXPECT(ref[i].words.w0 == dl[i].words.w0 && ref[i].words.w1 == dl[i].words.w1);
}

/* Authored boxes past either edge keep both ends and every letter. A box
   wholly outside the original view stays hidden. */
static void edgeBoxes(void) {
    TextBoxConfig config = {.flags = 0x8000};
    /* At 95 only the wide body passes the edge, at 183 only the shadow. At
       -104 the shadow alone is in view. The last two boxes are hidden. */
    const int centers[] = {87, -90, 146, 200, 260, 95, 183, -104, -110, 394};
    for (int i = 0; i < 10; ++i) {
        TextBox b = {.config = &config, .visible = 1, .width = 180, .halfTextWidth = 70,
                     .centerX = centers[i], .x = centers[i] + .1f, .anchorX = centers[i] + .1f, .bubbleX = 9.5f};
        const TextBox before = b;
        Gfx *end = text_drawBox(dl, &b, 0);
        EXPECT(b.centerX == before.centerX && b.x == before.x && b.anchorX == before.anchorX && b.bubbleX == 9.5f);
        if (!wide_enabled()) {
            EXPECT((int)((dl->words.w1 >> 12) & 4095) == (centers[i] < 104 ? 0 : (centers[i] - 104) * 4));
            continue;
        }
        if (i > 7) {
            same(fixture_text_drawBox(ref, &b, 0), end);
            EXPECT(!resolve(end, 1)->place.offset);
            continue;
        }
        const ConkerAnchor *a = resolve(end, 2);
        float left = ((dl->words.w1 >> 12) & 4095) / 4.f + a->place.offset;
        float right = ((dl->words.w0 >> 12) & 4095) / 4.f + a->place.offset;
        float letter = ((dl[3].words.w1 >> 12) & 4095) / 4.f + a[1].place.offset;
        EXPECT(left <= centers[i] - 103.5f + 1 && left >= centers[i] - 103.5f - 1);
        EXPECT(right <= centers[i] + 103.5f + 1 && right >= centers[i] + 103.5f - 1);
        EXPECT(letter == centers[i] + 70 && a->place.origin == 146 && a->place.right == 292);
        EXPECT((a->place.offset != 0) == (i != 2));
    }

    /* A box that follows a character is clamped in its placement only. */
    config.flags = 0;
    TextBox b = {.config = &config, .visible = 1, .width = 180, .halfTextWidth = 70, .centerX = 60, .x = 60};
    same(fixture_text_drawBox(ref, &b, 0), text_drawBox(dl, &b, 0));
}

/* The trailing bubble of a thought box keeps the exact value of a draw
   without the shift, in every draw and at each position. */
static void thoughtBoxes(void) {
    TextBoxConfig config = {.flags = 0x8003};
    for (int i = 0; i < 2000; ++i) {
        float x = -120 + i * .2437f;
        TextBox b = {.config = &config, .visible = i % 8 != 7, .width = 60 + i % 97 * 1.31f, .scale = 1,
                     .centerX = (int)x - 40, .x = x, .anchorX = x, .bubbleX = x, .angle = i & 1 ? 1 : 2};
        TextBox plain = b;
        for (int step = 0; step < 60; ++step) {
            fixture_text_drawBox(dl, &plain, 0);
            text_drawBox(dl, &b, 0);
            EXPECT(b.bubbleX == plain.bubbleX && b.x == x && b.anchorX == x && b.centerX == plain.centerX);
        }
    }
}

static int left4(const Gfx *g) {
    return g->words.w0 >> 24 == G_TEXRECT ? (int)((g->words.w1 >> 12) & 4095) : -1;
}

static int width4(const Gfx *g) {
    return (int)((g->words.w0 >> 12) & 4095) - left4(g);
}

/* The game's own text_drawBox, at places across and past both edges. Each
   rectangle has the width and place of the same box drawn at the center, so no
   edge cut it. The game rounds toward zero, which can move one by a pixel. */
static void realBoxes(void) {
    extern f32 gScreenScaleX, gScreenScaleY;
    static u8 text[] = "a\nb";
    const int kinds[] = {0x8011, 0x8013, 0x8019};
    Gfx *list = gDisplayListBuffers[gDrawBufferIndex];
    s32 limit = gDisplayListLimit;
    u8 fade = D_800E0BDC;
    float scaleX = gScreenScaleX, scaleY = gScreenScaleY;
    gCurrentView = 0;
    gDisplayListLimit = 128;
    D_800E0BDC = 255;
    gScreenScaleX = gScreenScaleY = 1;
    for (int i = 0; i < 0x5f; ++i) gFontGlyphs[0][i].w = gFontGlyphs[0][i].h = 8;
    useReal = 1;
    int moved = 0;
    for (int i = 0; i < 1200; ++i) {
        float x = -40 + i * .151f, y = 70, angle = i % 101;
        TextBoxConfig config = {.flags = kinds[i % 3], .screenXPercent = &x, .screenYPercent = &y,
                                .anglePercent = &angle};
        TextBox b = {.config = &config, .visible = 1, .width = 70 + i % 89 * 1.7f, .height = 40, .scale = 1,
                     .text = text, .textAlpha = 255, .halfTextWidth = 20, .halfTextHeight = 10};
        text_placeBox(&b);
        b.bubbleX = b.anchorX;
        TextBox plain = b, inner = b;
        gDisplayListBuffers[gDrawBufferIndex] = ref;
        Gfx *refEnd = __real_text_drawBox(ref, &plain, 0);
        gDisplayListBuffers[gDrawBufferIndex] = dl;
        Gfx *end = text_drawBox(dl, &b, 0);
        EXPECT(b.x == plain.x && b.anchorX == plain.anchorX && b.centerX == plain.centerX &&
               b.bubbleX == plain.bubbleX);
        if (!wide_enabled()) {
            same(refEnd, end);
            continue;
        }
        unsigned count = 0;
        for (Gfx *g = dl; g < end; ++g) count += left4(g) >= 0;
        const ConkerAnchor *a = resolve(end, count);
        float offset = count ? a->place.offset : 0;
        for (unsigned j = 0; j < count; ++j)
            EXPECT(a[j].place.offset == offset);
        moved += offset != 0;
        if (!offset) same(refEnd, end);
        else EXPECT(b.bodyX == inner.bodyX && plain.bodyX != inner.bodyX);
        float half = b.width * .575f;
        if (b.centerX + half + 5 < 2 || b.centerX - half >= 290) {
            EXPECT(!offset);
            continue;
        }
        int shift = (int)(146 - b.centerX);
        inner.x += shift;
        inner.anchorX += shift;
        inner.centerX += shift;
        inner.bubbleX += shift;
        gDisplayListBuffers[gDrawBufferIndex] = ref;
        refEnd = __real_text_drawBox(ref, &inner, 0);
        EXPECT(refEnd - ref == end - dl);
        for (unsigned j = 0; j < count; ++j) {
            const Gfx *want = ref + a[j].index, *got = dl + a[j].index;
            int error = left4(got) + 4 * (int)offset - (left4(want) - 4 * shift);
            EXPECT(error >= -4 && error <= 4 && width4(got) == width4(want));
        }
    }
    EXPECT(!wide_enabled() || moved > 300);
    useReal = 0;
    gDisplayListBuffers[gDrawBufferIndex] = list;
    gDisplayListLimit = limit;
    D_800E0BDC = fade;
    gScreenScaleX = scaleX;
    gScreenScaleY = scaleY;
}

static void textCases(int i) {
    RenderView *v = &gViews[i];
    line.x = v->left + 10;
    const int rows[] = {19, 30, 8, 79};
    for (int j = 0; j < 6; ++j) {
        line.y = v->top + rows[j%4];
        projected = j == 5;
        if (j < 4) {
            wide_hudBegin();
            wide_hudAllocation(&line, sizeof(line));
            wide_hudOverlay(dl, dl);
        }
        const ConkerAnchor *a = resolve(text_drawQueue(dl), 2);
        float want = projected ? 46.25f : j == 4 ? 146 : j < 2 ? (int)v->left : v->centerX;
        EXPECT(a[0].place.origin == want && a[1].place.origin == want);
    }
    EXPECT(resolve(text_drawString(dl, 4, 4, line.text, 0, 0, 0, 0, 1, 1, 1), 1)->place.origin == 0);
    TextBoxConfig config = {.flags = 0x8000};
    TextBox box = {.config = &config, .width = 40, .centerX = 146, .bodyX = 20, .anchorX = 20, .baseX = 1};
    const ConkerAnchor *a = resolve(text_drawBox(dl, &box, 0), 3);
    EXPECT(a[0].place.origin == 146 && !a[2].place.offset);
    config.flags = 0;
    a = resolve(text_drawBox(dl, &box, 0), 3);
    for (int j = 0; j < 3; ++j) {
        ConkerPlacement q = a[j].place;
        EXPECT(q.origin == 1 && q.offset == a[0].place.offset);
        EXPECT(20 + q.offset + (wide_horizontalScale()-1) >= q.left * wide_horizontalScale() + 19.99f);
    }
}

static void maskedFill(void) {
    Gfx *p = dl;
    gDPSetColorImage(p++, G_IM_FMT_RGBA, G_IM_SIZ_16b, 292, 0x100000);
    gDPFillRectangle(p++, 2, 0, 290, 216);
    u32 words[4];
    memcpy(words, dl, sizeof(words));
    ConkerDraw draw = {.command = {.index=1}, .w0=words[2], .operand=words[3]};
    ConkerSideList list = {.drawCount=1, .draws=&draw};
    drawCensusFinish(1, &list, &draw, words);
    EXPECT(!strcmp(draw.role, wide_enabled() ? "coverage" : "unknown"));
    EXPECT(!strcmp(draw.why, wide_enabled() ? "masked-screen-fill" : "no-emitter-evidence"));
}

static void column(const ConkerAnchor *a, int left, int right) {
    const Gfx *g = dl + a->index;
    int xl = (g->words.w1 >> 12) & 4095, xr = (g->words.w0 >> 12) & 4095;
    EXPECT(a->place.origin == 146 && g->words.w0 >> 24 == G_TEXRECT);
    EXPECT(xl == (left < 0 ? 0 : left * 4) && xr == (right < 0 ? 0 : right * 4));
    EXPECT(xl + a->place.cut == left * 4 && xr + a->place.cutRight == right * 4);
}

static void imageStrips(void) {
    TextureDesc image = {.addr=1, .width=16, .height=8, .siz=G_IM_SIZ_16b};
    /* Partly and fully beyond either edge of the original 292-pixel view. */
    const int centers[] = {-16, -4, 296, 308};
    for (unsigned i = 0; i < 4; ++i) {
        int x = centers[i];
        Gfx *end = sprite_drawImage(dl, &image, 4096, 4096, x, 16, 16, 8, 0, 0, 0, 0);
        const ConkerAnchor *a = resolve(end, 1);
        if (wide_enabled()) column(a, x - 8, x + 8);
    }
    if (!wide_enabled()) return;

    /* Two rows per column, a border, mirrored S, fractional X and a
       four-texel last column. The extra pixel extends only the right edge. */
    image.width = image.height = 10;
    const ConkerAnchor *a = resolve(sprite_drawImage(dl, &image, 6144, 4096, -20.5f, 16,
                                                     20, 12, 3, 0, 1, 0), 6);
    for (int row = 0; row < 2; ++row) {
        column(a + row, -35, -22);
        column(a + 2 + row, -23, -10);
        column(a + 4 + row, -11, -4);
    }
    a = resolve(sprite_drawImage(dl, &image, 4096, 4096, 4, 16, 16, 8, 1, 0, 0, 0), 2);
    column(a, -4, 4);
    column(a + 1, 4, 12);
}

Gfx *fixture_sprite_drawScreenSprite(Gfx *p, ScreenSprite *s, s16 view) {
    (void)s; (void)view;
    return rect(p, 42, 32);
}

Gfx *fixture_sprite_drawWorld(Gfx *p, SpriteParams *s) {
    (void)s;
    gSpriteLeft = -3;
    gSpriteWidth = 12;
    return rect(p, 0, 18);
}

s32 fixture_math_projectToScreen(float *pos, float *screen, float *a, float *z, float *inv, int view) {
    (void)pos; (void)a; (void)z; (void)view;
    *inv = 1;
    *screen = 37;
    return 1;
}

Gfx *fixture_particle_drawSpriteParticle(Gfx *p, SpriteParticle *s, s16 view) {
    extern s32 math_projectToScreen(float *, float *, float *, float *, float *, int);
    float x, inv;
    math_projectToScreen(NULL, &x, NULL, NULL, &inv, view);
    return rect(p, s->head.desc.flags ? 0 : x-4, 10);
}

/* In-between pictures: the wrappers of the game's two emitters give each draw to the record. */
static void spriteRecords(int i) {
    static Texture texture = {.width = 8, .height = 8};
    SpriteParams world = {.tex = &texture, .x = 11};
    SpriteParticle particle = {0};
    ConkerSubmission s = {.slot = gDrawBufferIndex, .buffer = gDrawBufferIndex, .ticks = 1};
    port_groupsStart(1, 0);
    port_spritesSubmit(&s);
    gCurrentView = i;
    Gfx *p = sprite_drawWorld(dl, &world);
    particle.head.desc.pos.x = 12;
    p = particle_drawSpriteParticle(p, &particle, i);
    s.end = (u32)(uintptr_t)p;
    port_spritesSubmit(&s);
    side = (ConkerSideList){.submission = s, .drawCount = 1, .draws = draws};
    draws[0] = (ConkerDraw){0};
    port_spritesResolve(&side, (const u32 *)dl);
    port_groupsStart(0, 0);
    EXPECT(side.spriteCount == 2 && side.sprites[0].view == i && side.sprites[1].view == i);
    EXPECT(side.sprites[0].rule == SPRITE_WORLD && side.sprites[0].position[0] == 11);
    EXPECT(side.sprites[1].rule == SPRITE_PARTICLE && side.sprites[1].position[0] == 12);
}

static void sprites(int i) {
    RenderView *v = &gViews[i];
    gCurrentView = i;
    const ConkerAnchor *a;
    ScreenSprite sight = {0};
    for (int j = -1; j <= 1; ++j) {
        sight.updateFunc = j ? 5 : 0;
        sight.info.flags = j > 0 ? 2 : 0;
        a = resolve(sprite_drawScreenSprite(dl, &sight, i), 1);
        EXPECT(a->place.origin == (j < 0 ? (int)v->left : j > 0 ? (int)v->right : v->centerX));
        sight.updateFunc = 11;
        sight.info.texture = j < 0 ? 0xb5 : j ? 0xb8 : 0xb6;
        a = resolve(sprite_drawScreenSprite(dl, &sight, i), 1);
        EXPECT(a->place.origin == v->centerX && a->place.edge == j);
    }
    Gfx *p = rect(dl, 0, 0);
    wide_hudSquare(dl, p, i);
    EXPECT(resolve(p, 1)->place.origin == v->centerX);
    a = resolve(sprite_drawWorld(dl, NULL), 1);
    EXPECT(a->place.origin == 3 && a->place.cut == -12);
    SpriteParticle particle = {0};
    EXPECT(resolve(particle_drawSpriteParticle(dl, &particle, i), 1)->place.origin == 37);
    particle.head.desc.flags = PARTICLE_MIN_SIZE;
    particle.head.desc.minSize = 40;
    EXPECT(resolve(particle_drawSpriteParticle(dl, &particle, i), 1)->place.cut == -12);

    /* Orthographic effect, then the world projection and a shadow target. */
    u32 words[] = {0xda380007, 0, 0xda380007, 0, 0xda380007, 0};
    side = (ConkerSideList){.submission={.buffer=gDrawBufferIndex, .slot=gDrawBufferIndex}, .drawCount=3};
    int16_t *vp = side.submission.cameras[i].rectangle;
    vp[0] = 4 * 78;
    vp[1] = 4 * 59;
    vp[2] = 4 * 219;
    vp[3] = 4 * 54;
    for (unsigned j = 0; j < 3; ++j)
        draws[j] = (ConkerDraw){.command={j, 0, i}, .w0=words[2*j], .role=j == 1 ? "world" : "ortho",
                               .target=j == 2 ? 0x400000 : 0x100000};
    wide_hudSubmit(&side.submission);
    wide_hudResolve(&side, draws, words);
    EXPECT(side.anchorCount == 1 && side.anchors->index == 0);
    EXPECT(side.anchors->place.origin == 219 && side.anchors->place.left == 146 &&
           side.anchors->place.right == 292 && side.anchors->place.bottom == 108);
}

/* The edges of one rectangle in target pixels, as placeArt and clipArt give them. */
static void placed(const Gfx *g, const ConkerPlacement *p, float width, int m, int *left, int *right) {
    float shift = (width / 292 - m) * p->origin + m * p->offset;
    int xl = g->words.w1 >> 12 & 4095, xr = g->words.w0 >> 12 & 4095;
    float l = roundf((!xl && p->cut ? p->cut : xl) * .25f * m + shift);
    float r = roundf((!xr && p->cutRight ? p->cutRight : xr) * .25f * m + shift);
    float clipL = width / 2 + lroundf((p->left - 146) * width / 292);
    float clipR = width / 2 + lroundf((p->right - 146) * width / 292);
    *left = (int)fmaxf(clipL, p->edge < 0 ? 0 : p->edge > 0 ? r : l);
    *right = (int)fminf(clipR, p->edge < 0 ? l : p->edge > 0 ? width : r);
}

/* The aiming dot: both squares keep their shape around the point, and the point moves as a point of the world does. */
static void dot(int view) {
    const RenderView *v = &gViews[view];
    const float width[] = {292, 584, 1038, 2076, 3114};
    for (int step = -3; step <= 3; ++step) {
        const float x = v->centerX + step * v->halfWidth / 4 + .25f;
        const int y = (int)v->centerY;
        Gfx *p = dl;
        for (int half = 2; half >= 1; half--) {
            const int left = (int)lroundf(x) - half;
            gDPFillRectangle(p++, left, y - half, left + 2 * half, y + half);
        }
        wide_hudDot(dl, p, view, x);
        const ConkerAnchor *a = resolve(p, 2);
        for (unsigned i = 0; i < 2; ++i) {
            EXPECT(a[i].place.origin == x && !a[i].place.edge && !a[i].place.cut && !a[i].place.cutRight);
            for (unsigned w = 0; w < sizeof(width) / sizeof(width[0]); ++w)
                for (int m = 1; m <= 4; ++m) {
                    int left, right;
                    placed(&dl[i], &a[i].place, width[w], m, &left, &right);
                    EXPECT(fabsf((left + right) / 2.f - x * width[w] / 292) <= .5f * m + 1 && abs(right - left - m * (i ? 2 : 4)) <= 1);
                }
        }
    }
}

Gfx *__real_screen_drawIris(Gfx *, s32);

/* One picture of the circle wipe. A world target moves with the wide view. A
   script target keeps its distance from the center of the picture. The circle
   keeps its size, and everything in the view around its square is black. The
   whole view is black while the script wipe is on and no scene plays. */
static void iris(int view, float cx, float cy, float closure, int script, int state) {
    static Gfx original[128];
    static f32 percent[3];
    const RenderView *v = &gViews[view];
    gCutsceneIrisOn = script;
    gCutsceneStates[0] = state;
    gCutsceneIrisClosure = &percent[0];
    gCutsceneIrisX = &percent[1];
    gCutsceneIrisY = &percent[2];
    percent[0] = closure * 100;
    percent[1] = cx / gViews[0].width * 100;
    percent[2] = -cy / gViews[0].height * 100;
    /* Values of an old world target must not matter while a script runs. */
    gIrisClosures[view] = script ? .77f : closure;
    gIrisCentres[view][0] = script ? -33 : cx;
    gIrisCentres[view][1] = script ? 12 : cy;
    if (script && state != 1) closure = 1;
    int count = __real_screen_drawIris(original, view) - original;
    Gfx *end = screen_drawIris(dl, view);
    if (!wide_enabled() || closure <= 0) {
        EXPECT(end - dl == count && !memcmp(dl, original, count * sizeof(Gfx)));
        EXPECT((closure <= 0) == !count);
        return;
    }
    /* Four fills more, and nothing else is different. */
    int first = 0;
    while (first < count && !memcmp(&dl[first], &original[first], sizeof(Gfx))) ++first;
    EXPECT(end - dl == count + 4 && !memcmp(dl + first + 4, original + first, (count - first) * sizeof(Gfx)));

    unsigned rects = 0;
    for (Gfx *g = dl; g < end; ++g) rects += g->words.w0 >> 24 == G_FILLRECT || g->words.w0 >> 24 == G_TEXRECT;
    const ConkerAnchor *a = resolve(end, rects);
    for (int m = 1; m <= 3; m += 2) {
        int width = 2 * (int)lroundf(146 * wide_horizontalScale() * m);
        int size = closure < 1 ? (int)(-399.0f * closure + 400) : 0;
        float target = width / 2.0f + (script ? (v->centerX - 146) * width / 292 + m * (cx + v->halfWidth - v->centerX)
                                              : (cx + v->halfWidth - 146) * width / 292);
        int top = (int)fmaxf(v->top, (int)(cy + v->halfHeight - size));
        int bottom = (int)fminf(v->bottom, (int)(cy + v->halfHeight + size));
        static u8 seen[216][1200]; /* 1 black, 2 a quarter of the circle */
        EXPECT(width <= 1200);
        memset(seen, 0, sizeof(seen));
        int low = width, high = 0, quarters = 0;
        for (unsigned i = 0; i < rects; ++i) {
            const Gfx *g = dl + a[i].index;
            int left, right, art = g->words.w0 >> 24 == G_TEXRECT;
            EXPECT(!strcmp(draws[i].role, "iris"));
            placed(g, &a[i].place, width, m, &left, &right);
            int y0 = (g->words.w1 & 4095) / 4, y1 = (g->words.w0 & 4095) / 4;
            quarters += art;
            if (art && left < low) low = left;
            if (art && right > high) high = right;
            for (int y = y0; y < y1 && y < (int)v->bottom; ++y)
                for (int x = left; x < right; ++x) seen[y][x] |= art ? 2 : 1;
        }
        EXPECT(quarters == (closure < 1 ? 4 : 0));
        int l = width / 2 + lroundf(((int)v->left - 146) * (float)width / 292);
        int r = width / 2 + lroundf(((int)v->right - 146) * (float)width / 292);
        if (quarters && low < high) {
            /* Both sides of the square are within a logical pixel of the target. */
            if (low > l) EXPECT(fabsf(target - m * size - low) <= m + 1);
            if (high < r) EXPECT(fabsf(target + m * size - high) <= m + 1);
            if (low > l && high < r) EXPECT(abs(high - low - 2 * size * m) <= m);
        } else if (quarters) {
            EXPECT(target + m * size <= l + m + 1 || target - m * size >= r - m - 1);
        }
        for (int y = (int)v->top; y < (int)v->bottom; ++y)
            for (int x = l; x < r; ++x) {
                /* The black beside the square can cover one column of pixels at its edge. */
                if (quarters && y >= top && y < bottom && x >= low && x < high)
                    EXPECT(seen[y][x] == 2 || (seen[y][x] == 3 && (x == low || x == high - 1)));
                else EXPECT(seen[y][x] == 1);
            }
    }
}

static void irisCases(int view) {
    static const float closures[] = {0, .3f, .5f, .6f, .65f, .9f, .99f, 1};
    static const float targets[][2] = {{0, 0}, {-7.6f, 16}, {43.8f, 41.04f}, {-70.3f, -50}, {140.6f, 90}, {-180, 20},
                                       {-1500, 20}, {500, -60}, {30, 400}, {30, -400}};
    for (int c = 0; c < 8; ++c) {
        for (int t = 0; t < 10; ++t) {
            /* World targets for the opening and for a death, then the script of a cutscene. */
            iris(view, targets[t][0], targets[t][1], closures[c], 0, 0);
            if (!view) iris(view, targets[t][0], targets[t][1], closures[c], 1, 1);
        }
        if (!view) iris(view, 43.8f, 41.04f, closures[c], 1, 0);
    }
    /* At 16:9 the right edges of these squares are next to half a pixel, at one and
       three pixels a column. The black and the circle must not round two ways. */
    iris(view, 103.152115f - gViews[view].halfWidth, 0, .4474f, 0, 0);
    iris(view, 101.036194f - gViews[view].halfWidth, 0, .4875f, 0, 0);
    gCutsceneStates[0] = gCutsceneIrisOn = 0;
    gIrisClosures[view] = 0;
}

static int sameAnchor(const ConkerAnchor *a, const ConkerAnchor *b) {
    const ConkerPlacement *p = &a->place, *q = &b->place;
    return a->index == b->index && p->origin == q->origin && p->offset == q->offset && p->left == q->left &&
           p->top == q->top && p->right == q->right && p->bottom == q->bottom && p->cut == q->cut &&
           p->cutRight == q->cutRight && p->edge == q->edge;
}

/* The side bars come after the wipe. Neither changes the other. */
void irisWithBars(void) {
    Gfx before[64];
    ConkerAnchor anchors[16];
    gIrisClosures[0] = .5f;
    gIrisCentres[0][0] = 43.8f;
    for (int bars = 0; bars < 2; ++bars) {
        Gfx *end = screen_drawIris(dl, 0), *all = end;
        unsigned rects = 0, count = end - dl;
        for (Gfx *g = dl; g < end; ++g) rects += g->words.w0 >> 24 == G_FILLRECT || g->words.w0 >> 24 == G_TEXRECT;
        EXPECT(rects && rects <= 16 && count <= 64);
        if (bars) {
            gDPFullSync(all++);
            gSPEndDisplayList(all++);
            all = wide_drawSideBars(all);
            EXPECT(all == end + 2 + wideBarCommands);
            EXPECT(!memcmp(before, dl, count * sizeof(Gfx)));
        }
        const ConkerAnchor *a = resolve(all, rects);
        for (unsigned i = 0; bars && i < rects; ++i) EXPECT(sameAnchor(&anchors[i], &a[i]));
        memcpy(anchors, a, rects * sizeof(*a));
        memcpy(before, dl, count * sizeof(Gfx));
    }
    gIrisClosures[0] = gIrisCentres[0][0] = 0;
}

Gfx *__real_screen_drawTintByType(void *, struct ScreenTint *, s16);

/* The red and green views. RT64 draws a strip at the wide scale only if the
   whole tile lies inside the loaded words of texture memory. rt64_state.cpp
   makes the same sum. At 4:3 the list keeps the game's tiles, and RT64 checks
   the texels that each rectangle reaches instead (ADR 0024). */
static void tints(int player) {
    static Gfx game[512], list[512];
    struct ScreenTint effect = {.viewport = player, .red = 255}, gameEffect = effect;
    const RenderView *view = &gViews[player];
    int left = view->left, width = view->width, strips = 0, area = 0;
    Gfx *gameEnd = __real_screen_drawTintByType(game, &gameEffect, player);
    Gfx *end = screen_drawTintByType(list, &effect, player);
    EXPECT(end - list <= 512 && end - list == gameEnd - game);
    /* The wrapper changes only the size of each tile: the low 24 bits of the
       second word of G_SETTILESIZE. Every other word stays the game's. */
    for (long i = 0; i < end - list; ++i) {
        u32 keep = game[i].words.w0 >> 24 == G_SETTILESIZE && wide_enabled() ? 0xff000000u : 0xffffffffu;
        EXPECT(game[i].words.w0 == list[i].words.w0 && (game[i].words.w1 & keep) == (list[i].words.w1 & keep));
    }
    unsigned line = 0, loaded = 0, columns = 0, rows = 0;
    for (Gfx *g = list; g < end; ++g) {
        u32 a = g->words.w0, b = g->words.w1;
        if (a >> 24 == G_SETTILE) line = a >> 9 & 511;
        if (a >> 24 == G_LOADTILE) {
            int s = (a >> 14) & 1023;
            rows = ((b >> 2) & 1023) - ((a >> 2) & 1023) + 1;
            loaded = line * rows;
            columns = ((b >> 14) & 1023) - s + 1;
            EXPECT(s >= left && loaded <= 512);
        }
        if (a >> 24 == G_SETTILESIZE) {
            unsigned w = (((b >> 12) & 4095) - ((a >> 12) & 4095) + 4) / 4, h = ((b & 4095) - (a & 4095) + 4) / 4;
            if (wide_enabled()) EXPECT(w == columns && h == rows && line * (h - 1) + (w * 2 >> 3) <= loaded);
            else EXPECT(w == columns + 1 && h == rows + 1);
            ++strips;
        }
        if (a >> 24 == G_TEXRECT) {
            int w = (int)((a >> 14 & 1023) - (b >> 14 & 1023)), h = (int)((a >> 2 & 1023) - (b >> 2 & 1023));
            area += w * h;
        }
    }
    EXPECT(strips && area == width * (int)view->height);
}

Gfx *__real_screen_drawImage(Gfx *, void *, s32, s32);
Gfx *__real_screen_drawFrameEcho(Gfx *);
Gfx *__real_screen_drawOverlay(Gfx *, ScreenOverlay *, s16);
Gfx *__real_flare_drawAll(Gfx *, s32);
extern u8 gFlareRenderStateSet;

/* Only the red and green views get the tiles of their loads. The pause
   picture (screen_drawImage) and the frame echo (screen_drawFrameEcho) read the
   picture back too. The multiplayer overlay (screen_drawOverlay) and the lens
   flares (flare_drawAll) load a texture with a tile of its own. The wrappers of
   all four keep every word of the game's list. */
static void readBacks(void) {
    enum { image, echo, overlay, flare, cases };
    static Gfx game[4096], list[4096];
    static u16 picture[320 * 8];
    u16 *copy = gScreenCopy;
    u8 alpha = gScreenCopyAlpha, paused = gPaused;
    LensFlare *flares = gLensFlares;
    s32 ticks = gFrameTicks;
    /* flare_drawAll and sprite_place leave these set. */
    u8 primR = gSpritePrimR, primG = gSpritePrimG, primB = gSpritePrimB;
    u8 keepPrim = gSpriteKeepPrimColor, flareState = gFlareRenderStateSet;
    f32 spriteScaleX = gSpriteScaleX, spriteScaleY = gSpriteScaleY, spriteLeft = gSpriteLeft, spriteTop = gSpriteTop;
    f32 spriteDepth = gSpriteDepth, spriteWidth = gSpriteWidth, spriteHeight = gSpriteHeight;
    f32 screenScaleX = gScreenScaleX, screenScaleY = gScreenScaleY;
    const RenderView *view = &gViews[gCurrentView];
    /* A flare that is not the sun, inside the view, with its brightness up. */
    const LensFlare lit = {.pos = {view->left + view->width / 3, view->top + view->height / 3, 0}, .brightness = 200, .alpha = 255};
    LensFlare one;
    ScreenOverlay sheet = {.id = 1, .scroll = 5, .alpha = 64};
    for (int c = 0; c < cases; ++c) {
        Gfx *gameEnd = game, *end = list;
        switch (c) {
        case image:
            gameEnd = __real_screen_drawImage(game, picture, 0, 1);
            end = screen_drawImage(list, picture, 0, 1);
            break;
        case echo:
            gScreenCopy = picture;
            gScreenCopyAlpha = 128;
            gPaused = 0;
            gameEnd = __real_screen_drawFrameEcho(game);
            end = screen_drawFrameEcho(list);
            break;
        case overlay:
            gameEnd = __real_screen_drawOverlay(game, &sheet, 1);
            end = screen_drawOverlay(list, &sheet, 1);
            break;
        case flare:
            /* Each draw moves the brightness, so both start from the same flare. */
            gLensFlares = &one;
            gFrameTicks = 1;
            /* The fixture never sets the screen scale. At 0, sprite_place
               draws no sprite. */
            gScreenScaleX = gScreenScaleY = 1;
            one = lit;
            gameEnd = __real_flare_drawAll(game, 0);
            one = lit;
            end = flare_drawAll(list, 0);
            gScreenScaleX = screenScaleX;
            gScreenScaleY = screenScaleY;
            break;
        }
        EXPECT(gameEnd - game <= 4096 && end - list == gameEnd - game);
        int tiles = 0, rects = 0;
        for (long i = 0; i < gameEnd - game; ++i) {
            EXPECT(game[i].words.w0 == list[i].words.w0 && game[i].words.w1 == list[i].words.w1);
            tiles += game[i].words.w0 >> 24 == G_SETTILESIZE;
            rects += game[i].words.w0 >> 24 == G_TEXRECT;
        }
        /* The overlay and the flare must draw, or the compare tests nothing. */
        EXPECT(tiles > (c < overlay) && (c < overlay || rects > 0));
    }
    gScreenCopy = copy;
    gScreenCopyAlpha = alpha;
    gPaused = paused;
    gLensFlares = flares;
    gFrameTicks = ticks;
    gSpritePrimR = primR;
    gSpritePrimG = primG;
    gSpritePrimB = primB;
    gSpriteKeepPrimColor = keepPrim;
    gFlareRenderStateSet = flareState;
    gSpriteScaleX = spriteScaleX;
    gSpriteScaleY = spriteScaleY;
    gSpriteLeft = spriteLeft;
    gSpriteTop = spriteTop;
    gSpriteDepth = spriteDepth;
    gSpriteWidth = spriteWidth;
    gSpriteHeight = spriteHeight;
}

/* A light at LIGHT_X puts seven flares on the line through the center of the picture. In wide play each center goes to K
   times its place, as the light does, and each flare keeps its size. A flare can cross both side edges. */
static void flares(void) {
    static const float lights[] = {4, 30, 73, 140, 146, 200, 262, 288};
    static const int sizes[] = {128, 64, 128, 255, 128, 64, 128}; /* gFlareSpriteSizes, lensflare.c */
    const float width[] = {292, 584, 1038, 2076, 3114};
    LensFlare *flares = gLensFlares;
    s32 ticks = gFrameTicks, current = gCurrentView;
    f32 screenScaleX = gScreenScaleX, screenScaleY = gScreenScaleY;
    int cutLeft = 0, cutRight = 0;
    /* A split screen draws the flares in the extra view, which has no wide camera. */
    if (gScreenLayout) gCurrentView = gScreenLayout + 1;
    const RenderView *v = &gViews[gCurrentView];
    gFrameTicks = 1;
    gScreenScaleX = gScreenScaleY = 1;
    for (unsigned n = 0; n < sizeof(lights) / sizeof(lights[0]); ++n) {
        LensFlare one = {.pos = {lights[n], 98, 0}, .brightness = 200, .alpha = 255};
        gLensFlares = &one;
        Gfx *end = flare_drawAll(dl, 0);
        unsigned count = 0;
        float x[7], w[7];
        for (int i = 0; i < 7; ++i) {
            x[count] = lights[n] - (lights[n] - 146) * ((i + 1) * 2) / 5;
            w[count] = gFlareTexture.width * (sizes[i] << 12) / 255.0f * v->scaleX / 4096;
            count += v->left <= x[count] + w[count] / 2 && x[count] - w[count] / 2 < v->right;
        }
        EXPECT(end - dl <= 128 && count >= 5);
        const ConkerAnchor *a = resolve(end, count);
        for (unsigned i = 0; i < count; ++i) {
            const ConkerPlacement *p = &a[i].place;
            EXPECT(!strcmp(draws[i].role, "flare") && !p->edge);
            if (gScreenLayout) {
                EXPECT(p->origin == 146);
                continue;
            }
            for (unsigned t = 0; t < sizeof(width) / sizeof(width[0]); ++t)
                for (int m = 1; m <= 4; ++m) {
                    const float k = width[t] / 292, low = v->left, high = v->right;
                    int left, right;
                    placed(&dl[a[i].index], p, width[t], m, &left, &right);
                    /* The game takes whole pixels: up to one less at the left, up to two less at the right. */
                    const float l = fmaxf(k * low, k * x[i] - m * w[i] / 2), r = fminf(k * high, k * x[i] + m * w[i] / 2);
                    EXPECT(left - l <= 2 && l - left <= m + 2 && right - r <= 2 && r - right <= 2 * m + 2);
                    cutLeft += p->cut && l == k * low && r > l;
                    cutRight += r == k * high && r > l;
                }
        }
    }
    EXPECT(gScreenLayout || (cutLeft && cutRight));
    gLensFlares = flares;
    gFrameTicks = ticks;
    gCurrentView = current;
    gScreenScaleX = screenScaleX;
    gScreenScaleY = screenScaleY;
}

/* The fade and the flash of a view cover the columns of this view in the wide picture, all of them and no others. */
static void viewFills(void) {
    for (int flash = 0; flash < 2; ++flash)
        for (int m = 1; m <= 7; ++m) {
            static u8 seen[216][2800];
            const int width = 2 * (int)lroundf(146 * wide_horizontalScale() * m);
            EXPECT(width <= 2800);
            memset(seen, 0, sizeof(seen));
            for (int i = 0; i <= gScreenLayout; ++i) {
                const RenderView *v = &gViews[i];
                u16 frames = gFlashFrames[i];
                u8 alpha = gFlashAlphas[i], fixed = gFadeFixedAlphas[i];
                gFlashFrames[i] = 1;
                gFlashAlphas[i] = gFadeFixedAlphas[i] = 51;
                Gfx *end = flash ? screen_drawViewFlash(dl, i) : screen_drawViewFade(dl, i);
                /* The wrapper of the fade is with the aiming dot (play_reticle.c). This program does not hold it. */
                if (!flash) wide_viewFill(dl, end, i);
                gFlashFrames[i] = frames;
                gFlashAlphas[i] = alpha;
                gFadeFixedAlphas[i] = fixed;
                const ConkerAnchor *a = resolve(end, 1);
                EXPECT(!strcmp(draws[0].role, "fade"));
                int left, right;
                placed(&dl[a->index], &a->place, width, m, &left, &right);
                EXPECT(left == width / 2 + lroundf(((int)v->left - 146) * (float)width / 292));
                EXPECT(right == width / 2 + lroundf(((int)v->right - 146) * (float)width / 292));
                EXPECT(a->place.top == (int)v->top && a->place.bottom == (int)v->bottom);
                EXPECT(left >= 0 && right <= width && left < right);
                for (int y = v->top; y < (int)v->bottom; ++y)
                    for (int x = left; x < right; ++x) EXPECT(!seen[y][x]++);
            }
        }
}

void hudCases(void) {
    int current = gCurrentView, mp = gIsMultiplayer, humans = gHumanCount;
    if (!gScreenLayout) {
        edgeBoxes();
        thoughtBoxes();
        realBoxes();
    }
    maskedFill();
    imageStrips();
    cards();
    for (int i = 0; i <= gScreenLayout; ++i) irisCases(i);
    for (int i = 0; i <= gScreenLayout; ++i) tints(i);
    readBacks();
    if (wide_enabled()) {
        multiplayer();
        flares();
        viewFills();
        for (int i = 0; i <= gScreenLayout; ++i) {
            textCases(i);
            sprites(i);
            dot(i);
            spriteRecords(i);
        }
        /* Later effect passes keep their existing transforms. */
        Gfx *p = rect(dl, 0, 0);
        wide_effectRange(dl, p, "iris");
        resolve(p, 0);
        EXPECT(!strcmp(draws[0].role, "iris"));
    }
    gCurrentView = current;
    gHumanCount = humans;
    gIsMultiplayer = mp;
}
