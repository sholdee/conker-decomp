/* ADR 0024, step 5. Observe the game emitters while their arguments are
   live. Only the RT64 side list receives the placement, never the Gfx. */
#include "widescreen_hud.h"
#include "widescreen_views.h"
#include "live_rdp.h"
#include "play_sprites.h"
#include "conker/cutscene.h"
#include "conker/game.h"
#include "conker/hud.h"
#include "conker/player.h"
#include "conker/save.h"
#include "conker/screen.h"
#include "conker/sprite.h"
#include "conker/text.h"
#include "conker/texture.h"
#include "conker/view.h"
#include "port/host.h"
#include <stddef.h>
#include <string.h>

extern Mtx *gHudClockMtx;
extern f32 gSpriteLeft, gSpriteWidth;
extern f32 gIrisCentres[4][2];

typedef struct {
    u32 pc, w0, w1;
    u32 texture[4];
    ConkerPlacement place;
    const char *role;
} Mark;

typedef struct {
    Mark *marks;
    unsigned count, capacity;
} Frame;

static Frame writing[2], pending[2];
static ConkerAnchor *flat;
static unsigned flatCapacity;

static u32 word(const void *p) {
    return (u32)(uintptr_t)p;
}

static ConkerPlacement center(void) {
    return (ConkerPlacement){.origin = 146, .right = 292, .bottom = 216};
}

/* The overlay view can be index four. It has no player. */
static ConkerPlacement playerView(int i) {
    if ((unsigned)i >= 4 || i > gScreenLayout || !gViews) return center();
    const RenderView *v = &gViews[i];
    return (ConkerPlacement){.origin = v->centerX, .left = v->left, .right = v->right,
                             .top = v->top, .bottom = v->bottom};
}

static void mark(const Gfx *g, ConkerPlacement place, const char *role) {
    Frame *f = &writing[gDrawBufferIndex];
    /* A rewind or a more specific enclosing emitter replaces the suffix. */
    while (f->count && f->marks[f->count - 1].pc >= word(g)) --f->count;
    if (f->count == f->capacity) {
        f->capacity = f->capacity ? f->capacity * 2 : 64;
        f->marks = host_bufResize(f->marks, sizeof(Mark) * f->capacity);
    }
    Mark *m = &f->marks[f->count++];
    *m = (Mark){.pc=word(g), .w0=g->words.w0, .w1=g->words.w1, .place=place, .role=role};
    if (m->w0 >> 24 == G_TEXRECT)
        memcpy(m->texture, g + 1, sizeof(m->texture));
}

static void art(Gfx *g, Gfx *end, ConkerPlacement place, const char *role) {
    for (; g < end; ++g) {
        unsigned op = g->words.w0 >> 24;
        if (op == G_FILLRECT) mark(g, (ConkerPlacement){0}, "background");
        if (op == G_TEXRECT || (op == G_MTX && (g->words.w0 & G_MTX_PROJECTION)))
            mark(g, place, role);
    }
}

void wide_hudCards(Gfx *first, Gfx *end) {
    /* The only background fills in HudOverlay are full-screen. */
    if (wide_enabled()) art(first, end, center(), "card");
}

void wide_hudSquare(Gfx *first, Gfx *end, int player) {
    if (wide_enabled()) art(first, end, playerView(player), "eliminated");
}

/* The dot is at a point of the world, so its center moves with the wide picture. Its shape does not. */
void wide_hudDot(Gfx *first, Gfx *end, int view, float x) {
    if (!wide_enabled()) return;
    ConkerPlacement p = playerView(view);
    p.origin = x;
    for (Gfx *g = first; g < end; ++g)
        if (g->words.w0 >> 24 == G_FILLRECT) mark(g, p, "dot");
}

void wide_hudSubmit(const ConkerSubmission *s) {
    if (!wide_enabled() || (unsigned)s->buffer >= 2) return;
    int b = s->buffer;
    Frame old = pending[b];
    pending[b] = writing[b];
    writing[b] = old;
    writing[b].count = 0;
}

static const Mark *find(const Frame *f, u32 pc, u32 w0, u32 w1) {
    unsigned lo = 0, hi = f->count;
    while (lo < hi) {
        unsigned mid = lo + (hi - lo) / 2;
        const Mark *m = &f->marks[mid];
        if (pc == m->pc) return w0 == m->w0 && w1 == m->w1 ? m : NULL;
        if (pc < m->pc) hi = mid;
        else lo = mid + 1;
    }
    return NULL;
}

static void anchor(ConkerSideList *s, u32 index, ConkerPlacement place) {
    if (s->anchorCount == flatCapacity) {
        flatCapacity = flatCapacity ? flatCapacity * 2 : 64;
        flat = host_bufResize(flat, flatCapacity * sizeof(*flat));
    }
    flat[s->anchorCount++] = (ConkerAnchor){index, place};
}

/* Merge in flat order. A model load in the root selects the anchor of
   the entire called model, even if its list runs again under another load. */
void wide_hudResolve(ConkerSideList *s, ConkerDraw *draws, const u32 *commands) {
    const ConkerSubmission *sub = &s->submission;
    if (!wide_enabled()) return;
    /* The marks belong to a submitted game list. A task without one still stretches the software's copies. */
    const Frame *f = (unsigned)sub->buffer < 2 && sub->slot == sub->buffer ? &pending[sub->buffer] : NULL;
    unsigned stretchCount, si = 0;
    const u32 *stretched = port_liveStretched(&stretchCount);
    if (!f && !stretchCount) return;
    unsigned mi = 0;
    for (unsigned i = 0; i <= s->drawCount; ++i) {
        ConkerDraw *d = i < s->drawCount ? &draws[i] : NULL;
        u32 index = d ? d->command.index : UINT32_MAX;
        while (f && mi < s->matrixCount && s->matrices[mi].command.index < index) {
            const ConkerMatrix *m = &s->matrices[mi++];
            u32 w0 = commands[2*m->command.index];
            if (w0 & G_MTX_PROJECTION) continue;
            const Mark *tag = find(f, m->command.pc, w0, m->operand);
            if (tag) anchor(s, m->command.index, tag->place);
        }
        if (!d || (d->target != 0x100000 && d->target != 0x200000)) continue;
        /* One anchor for each command: a stretched copy takes no other placement. */
        while (si < stretchCount && stretched[si] < index) ++si;
        int stretch = si < stretchCount && stretched[si] == index && d->w0 >> 24 == G_TEXRECT;
        if (stretch) anchor(s, index, (ConkerPlacement){.stretch = 1});
        const Mark *tag = f ? find(f, d->command.pc, d->w0, d->operand) : NULL;
        /* The walker retains both half commands. A rewind can replace
           just the texture origin or step at the same screen position. */
        if (tag && d->w0 >> 24 == G_TEXRECT &&
            memcmp(tag->texture, commands + 2*index + 2, sizeof(tag->texture))) continue;
        if (tag) {
            d->role = tag->role;
            d->why = "emitter";
            if (tag->place.right && !stretch) anchor(s, index, tag->place);
        } else if (!stretch && !strcmp(d->role, "ortho")) {
            int view = d->command.view;
            if ((unsigned)view < 4) {
                const int16_t *v = sub->cameras[view].rectangle;
                /* view_setupView adds five pixels on each side. */
                int x = v[2]/4, y = v[3]/4, w = v[0]/4-5, h = v[1]/4-5;
                if (w > 0 && h > 0)
                    anchor(s, index, (ConkerPlacement){.origin=x, .left=x-w, .right=x+w, .top=y-h, .bottom=y+h});
            }
        }
    }
    s->anchors = flat;
}

/* PlayerOverlay uses the full overlay viewport even in split screen.
   Identify the sheet before using the rectangle to select a player. */
static int playerAt(int x, int y) {
    for (int i = 0; i <= gScreenLayout && i < 4; ++i) {
        const RenderView *v = &gViews[i];
        if (x >= (int)v->left && x < v->right && y >= (int)v->top && y < v->bottom) return i;
    }
    return -1;
}

static void multiplayer(Gfx *first, Gfx *end) {
    unsigned format = 0, size = 0, combine = 0, extent = 0;
    int panel = -1;
    ConkerPlacement group = {0};
    for (Gfx *g = first; g < end; ++g) {
        u32 a = g->words.w0, b = g->words.w1;
        unsigned op = a >> 24;
        if (op == G_SETTIMG) {
            format = (a >> 21) & 7;
            size = (a >> 19) & 3;
            panel = -1;
        }
        if (op == G_SETCOMBINE) combine = a & 0xffffff;
        if (op == G_SETTILESIZE) extent = b & 0xfff;
        if (op != G_TEXRECT && op != G_FILLRECT) continue;
        if (op == G_TEXRECT && format == G_IM_FMT_IA) {
            /* Both panels use the same two combiners. A new panel starts
               the next live player's group. Dots can cross a view boundary. */
            if (combine == 0x129a25) {
                do ++panel;
                while (panel < gHumanCount && panel < 4 && gMatchState.players[panel].lives <= 0);
                if (panel >= gHumanCount || panel >= 4) continue;
                group = playerView(panel);
                group.origin = group.right;
                /* The 64x64 map uses view zero's X. The 32x32 radar
                   already takes its X from the correct view. */
                if (extent == (63 << G_TEXTURE_IMAGE_FRAC))
                    group.offset = group.right - playerView(0).right;
            }
            if (panel >= 0 && panel < gHumanCount && (combine == 0x129a25 || combine == 0x62fec5))
                mark(g, group, "panel");
            continue;
        }
        int i = playerAt(((a >> 12 & 4095) + (b >> 12 & 4095)) / 8,
                         ((a & 4095) + (b & 4095)) / 8);
        if (i < 0) continue;
        ConkerPlacement p = playerView(i);
        /* Stat digits use RGBA32. The grenade row uses RGBA16.
           The left bars in the icon sheet always sample (0x620,0xa0). */
        int left = op == G_TEXRECT && ((format == G_IM_FMT_RGBA && size == G_IM_SIZ_32b) ||
                                       (end - g >= 3 && g[1].words.w1 == 0x062000a0));
        p.origin = left ? p.left : p.right;
        mark(g, p, left ? "stat" : "item");
    }
}

static int inOverlay, inCountdown;
void wide_hudBegin(void) {
    inOverlay = wide_enabled();
}

void wide_hudOverlay(Gfx *first, Gfx *end) {
    if (!inOverlay) return;
    inOverlay = 0;
    if (gIsMultiplayer) {
        multiplayer(first, end);
        return;
    }
    for (Gfx *g = first; g < end; ++g) {
        unsigned op = g->words.w0 >> 24;
        ConkerPlacement p = center();
        p.origin = p.right;
        if (op == G_MTX && !(g->words.w0 & G_MTX_PROJECTION)) {
            u32 m = g->words.w1;
            if (m != word(&gHudWaterStage.mtx[gDrawBufferIndex]) &&
                (!gHudClockShown || m != word(&gHudClockMtx[gDrawBufferIndex])))
                p.origin = p.left; /* block stack and detached pieces */
            mark(g, p, "hud-model");
        } else if (op == G_TEXRECT) mark(g, p, "hud");
    }
}

Gfx *__real_hud_drawMain(Gfx *);
Gfx *__wrap_hud_drawMain(Gfx *gfx) {
    Gfx *end = __real_hud_drawMain(gfx);
    wide_hudCards(gfx, end);
    return end;
}

/* Capture player-owned queue allocations instead of forwarding the
   variadic text_printAt. At text_drawString the node has its final
   screen Y and both shadow and foreground pass the same text pointer.
   Mirror the private US TextQueueNode layout in textqueue.c. */
typedef struct {
    Actor *actor;
    float scale;
    s16 x, y;
    u8 attributes[12];
    void *next;
    u8 text[64];
} Line;

static struct {
    const void *node;
    int countdown;
} *lines;
static unsigned lineCount, lineCapacity;
static int queue, box, projectedText;
static float textX;

void wide_hudAllocation(void *ptr, int size) {
    if (!ptr || size != (int)sizeof(Line) || (!(inOverlay && gIsMultiplayer) && !inCountdown)) return;
    if (lineCount == lineCapacity) {
        lineCapacity = lineCapacity ? lineCapacity * 2 : 16;
        lines = host_bufResize(lines, sizeof(*lines) * lineCapacity);
    }
    lines[lineCount].node = ptr;
    lines[lineCount++].countdown = inCountdown;
}

void wide_hudFree(void *ptr) {
    if (queue) projectedText = 0;
    for (unsigned i = 0; i < lineCount; ++i) {
        if (lines[i].node == ptr) {
            lines[i] = lines[--lineCount];
            break;
        }
    }
}

s32 __real_mp_update(void);
s32 __wrap_mp_update(void) {
    inCountdown = wide_enabled();
    s32 result = __real_mp_update();
    inCountdown = 0;
    return result;
}

static ConkerPlacement linePlace(const u8 *str) {
    if (projectedText) {
        ConkerPlacement p = playerView(0);
        p.origin = textX;
        return p;
    }
    for (unsigned i = 0; i < lineCount; ++i) {
        const u8 *node = lines[i].node;
        if (node + offsetof(Line, text) != str) continue;
        s16 xy[2];
        memcpy(xy, node + offsetof(Line, x), sizeof(xy));
        int player = playerAt(xy[0], xy[1]);
        if (player < 0) break;
        ConkerPlacement p = playerView(player);
        /* PlayerOverlay: lap and last lap. Rank/score at the top
           and all three parts of elapsed time at the bottom stay centered. */
        if (!lines[i].countdown && (xy[1] == p.top + 19 || xy[1] == p.top + 30)) p.origin = p.left;
        return p;
    }
    return center();
}

Gfx *__real_text_drawQueue(Gfx *);
Gfx *__wrap_text_drawQueue(Gfx *gfx) {
    queue = wide_enabled();
    projectedText = 0;
    Gfx *end = __real_text_drawQueue(gfx);
    queue = projectedText = 0;
    lineCount = 0;
    return end;
}

s32 __real_sprite_project(f32, f32, f32, f32 *, f32 *, f32 *, f32 *, f32);
s32 __wrap_sprite_project(f32 x, f32 y, f32 z, f32 *sx, f32 *sy, f32 *sz, f32 *sw, f32 far) {
    s32 visible = __real_sprite_project(x, y, z, sx, sy, sz, sw, far);
    if (queue && visible) {
        projectedText = 1;
        textX = *sx;
    }
    return visible;
}

Gfx *__real_text_drawString(Gfx *, f32, f32, u8 *, u8, u8, u8, u8, f32, f32, s32);
Gfx *__wrap_text_drawString(Gfx *gfx, f32 x, f32 y, u8 *str, u8 r, u8 g, u8 b, u8 a, f32 sx, f32 sy, s32 len) {
    Gfx *end = __real_text_drawString(gfx, x, y, str, r, g, b, a, sx, sy, len);
    if (wide_enabled() && !box) {
        ConkerPlacement p = linePlace(str);
        if (!queue) p.origin = 0; /* direct calls in debug_drawTaskMenu */
        art(gfx, end, p, "line");
    }
    return end;
}

Gfx *__real_hud_drawSprite(Gfx *, HudSprite *, s32, s32, s32, s32, f32, s32);
Gfx *__wrap_hud_drawSprite(Gfx *gfx, HudSprite *s, s32 x, s32 y, s32 w, s32 h, f32 scale, s32 frame) {
    Gfx *end = __real_hud_drawSprite(gfx, s, x, y, w, h, scale, frame);
    if (queue) {
        ConkerPlacement p = center();
        for (unsigned i = 0; i < lineCount; ++i) {
            const u8 *node = lines[i].node;
            s16 xy[2];
            memcpy(xy, node + offsetof(Line, x), sizeof(xy));
            if (x == xy[0] && y == xy[1]) {
                p = linePlace(node + offsetof(Line, text));
                break;
            }
        }
        art(gfx, end, p, "icon");
    }
    return end;
}

Gfx *__real_text_drawFixedString(Gfx *, s32, s32, u8 *);
Gfx *__wrap_text_drawFixedString(Gfx *gfx, s32 x, s32 y, u8 *str) {
    Gfx *end = __real_text_drawFixedString(gfx, x, y, str);
    if (wide_enabled()) {
        ConkerPlacement p = center();
        p.origin = 0;
        art(gfx, end, p, "diagnostic");
    }
    return end;
}

/* Cutscenes can place a box past the left or right edge of the original
   view. The rectangle macro cuts a negative left edge to zero there, and the
   game skips the letters and tails outside the view. Draw such a box at the
   center instead. The same distance in its placement puts it back. The
   widest authored box covers 249 pixels of the 288 in the view. Scenes also
   hide a box by placing all of it outside the view. Leave that one alone. */
static float boxShift(const TextBox *b) {
    if (gScreenLayout || !(b->config->flags & 0x8000)) return 0; /* TEXTBOX_SCREEN_POS */
    /* text_drawBox scales the 64-texel body by 2 * width * 2355.2 / 4096.
       Its shadow adds five pixels on the right. */
    float half = b->width * .575f;
    float left = b->centerX - half, right = b->centerX + half + 5;
    if (left >= 0 && right + 1 <= gViews->right) return 0;
    if (right < gViews->left || left >= gViews->right) return 0;
    return (int)(gViews->centerX - b->centerX);
}

/* The trailing bubble of a thought box goes 30% of its way in each draw, as
   in text_drawBox. This is that step from the authored position. The step of
   the shifted box rounds differently, so it cannot be shifted back. */
static float trailStep(const TextBox *b) {
    float reach = b->width / gTextBoxTexture.width * gTextBoxTailTexture.width * 0.25f * b->scale;
    if (!(b->angle > 1.5707964f)) reach = -reach;
    return b->bubbleX + (b->x + reach - b->bubbleX) * 0.3f;
}

Gfx *__real_text_drawBox(Gfx *, TextBox *, s32);
Gfx *__wrap_text_drawBox(Gfx *gfx, TextBox *b, s32 view) {
    box = wide_enabled();
    float shift = box ? boxShift(b) : 0;
    const TextBox old = *b;
    if (shift) {
        b->x += shift;
        b->anchorX += shift;
        b->centerX += shift;
        b->bubbleX += shift;
    }
    const float trail = b->bubbleX;
    Gfx *end = __real_text_drawBox(gfx, b, view);
    if (shift) {
        b->x = old.x;
        b->anchorX = old.anchorX;
        b->centerX = old.centerX;
        b->bodyX = old.bodyX;
        b->bubbleX = (b->config->flags & 2) && (gfx < end || b->bubbleX != trail) /* TEXTBOX_BUBBLES */
                   ? trailStep(&old) : old.bubbleX;
    }
    if (box && gfx < end) {
        ConkerPlacement p = center();
        p.offset = -shift;
        if (!(b->config->flags & 0x8000)) { /* TEXTBOX_SCREEN_POS */
            p = playerView(0);
            /* text_placeBox saves the projected point before its narrow
               clamp. Undo just that clamp, then constrain the entire group. */
            p.origin = b->baseX;
            p.offset = b->baseX - b->anchorX;
            float k = wide_horizontalScale();
            float x = b->bodyX + p.offset + (k - 1) * p.origin;
            float half = b->width * .5f;
            if (x < k * p.left + half) p.offset += k * p.left + half - x;
            else if (x > k * p.right - half) p.offset += k * p.right - half - x;
        }
        art(gfx, end, p, "dialogue");
    }
    box = 0;
    return end;
}

Gfx *__real_sprite_drawImage(Gfx *, TextureDesc *, f32, f32, f32, f32, s32, s32, s32, s32, s32, s32);
Gfx *__wrap_sprite_drawImage(Gfx *gfx, TextureDesc *tex, f32 sx, f32 sy, f32 x, f32 y,
                             s32 w, s32 h, s32 flags, s32 s, s32 extra, s32 frame) {
    Gfx *end = __real_sprite_drawImage(gfx, tex, sx, sy, x, y, w, h, flags, s, extra, frame);
    if (wide_enabled() && gfx < end) {
        /* sprite_drawImage emits columns, top to bottom. The scissor
           macro clamps both X endpoints if the entire column is left
           of zero. Match the emitter's rounding and short last column. */
        int border = (flags & 1) * 2;
        int width = tex->width - border;
        int height = tex->height - border;
        int rows = (h + height - 1) / height;
        int row = 0;
        float left = x - w * sx / 8192;
        float right = left;
        ConkerPlacement p = center();
        for (Gfx *g = gfx; g < end; ++g) {
            if (g->words.w0 >> 24 != G_TEXRECT) continue;
            if (!row) {
                int tile = w < width ? w : width;
                right = left + tile * sx / 4096;
                int endX = (int)right + extra;
                p.cut = left < 0 && left >= -8192 ? (int)left * 4 : 0;
                p.cutRight = endX < 0 && endX >= -8192 ? endX * 4 : 0;
                w -= tile;
            }
            mark(g, p, "strip");
            if (++row == rows) {
                row = 0;
                left = right;
            }
        }
    }
    return end;
}

Gfx *__real_sprite_drawScreenSprite(Gfx *, ScreenSprite *, s16);
Gfx *__wrap_sprite_drawScreenSprite(Gfx *gfx, ScreenSprite *s, s16 view) {
    Gfx *end = __real_sprite_drawScreenSprite(gfx, s, view);
    if (wide_enabled() && end > gfx) {
        ConkerPlacement p = playerView(gCurrentView);
        unsigned update = s->updateFunc & 15;
        if (update == 5) p.origin = (s->info.flags & 2) ? p.right : p.left;
        if (update == 11) {
            if (s->info.texture == 0xb5) p.edge = -1;
            if (s->info.texture == 0xb8) p.edge = 1;
        }
        const RenderView *v = &gViews[gCurrentView];
        float left = v->centerX + s->info.pos.x * v->scaleX - s->info.halfWidth * v->scaleX;
        if (left < 0 && left > -8192) p.cut = (int)(left * 4);
        art(gfx, end, p, "sight");
    }
    return end;
}

Gfx *__real_sprite_drawWorld(Gfx *, SpriteParams *);
Gfx *__wrap_sprite_drawWorld(Gfx *gfx, SpriteParams *sprite) {
    Gfx *end = __real_sprite_drawWorld(gfx, sprite);
    port_spriteWorld(gfx, end, sprite);
    if (wide_enabled() && end > gfx) {
        /* sprite_place and sprite_drawPlacedEx are in the same file.
           Their saved placement still contains the pre-clip bounds. */
        ConkerPlacement p = playerView(gCurrentView);
        p.origin = gSpriteLeft + gSpriteWidth * .5f;
        if (gSpriteLeft < 0 && gSpriteLeft > -8192) p.cut = (int)gSpriteLeft * 4;
        art(gfx, end, p, "sprite");
    }
    return end;
}

static int particle;
static float particleX, particleScale;

s32 __real_math_projectToScreen(f32 *, f32 *, f32 *, f32 *, f32 *, int);
s32 __wrap_math_projectToScreen(f32 *pos, f32 *screen, f32 *a, f32 *z, f32 *inv, int view) {
    s32 ok = __real_math_projectToScreen(pos, screen, a, z, inv, view);
    if (particle && ok) {
        particleX = screen[0];
        particleScale = *inv;
    }
    return ok;
}

Gfx *__real_particle_drawSpriteParticle(Gfx *, SpriteParticle *, s16);
Gfx *__wrap_particle_drawSpriteParticle(Gfx *gfx, SpriteParticle *sprite, s16 view) {
    particle = wide_enabled();
    Gfx *end = __real_particle_drawSpriteParticle(gfx, sprite, view);
    port_spriteParticle(gfx, end, sprite, view);
    if (particle && end - gfx >= 3 && end[-3].words.w0 >> 24 == G_TEXRECT) {
        ConkerPlacement p = playerView(view);
        p.origin = particleX;
        /* The right edge is already rounded. Recover the original left
           edge with the particle's own size caps before rounding once. */
        if (!(end[-3].words.w1 & 0xfff000)) {
            float radius = sprite->head.desc.size.width * particleScale * gViews[view].projScaleX * 16.94900131f;
            if ((sprite->head.desc.flags & PARTICLE_MAX_SIZE) && radius > sprite->head.desc.maxSize)
                radius = sprite->head.desc.maxSize;
            if ((sprite->head.desc.flags & PARTICLE_MIN_SIZE) && radius < sprite->head.desc.minSize)
                radius = sprite->head.desc.minSize;
            float left = 4 * (particleX - radius);
            if (left < 0 && left >= -32768) p.cut = (int)left;
        }
        mark(end - 3, p, "particle");
    }
    particle = 0;
    return end;
}

/* Identify effects for the census. Their transforms belong to steps 6-7. */
void wide_effectRange(Gfx *first, Gfx *end, const char *role) {
    if (!wide_enabled()) return;
    for (Gfx *g = first; g < end; ++g) {
        unsigned op = g->words.w0 >> 24;
        if (op == G_TEXRECT || op == G_FILLRECT) mark(g, (ConkerPlacement){0}, role);
    }
}

Gfx *__real_screen_drawLetterbox(Gfx *);
Gfx *__wrap_screen_drawLetterbox(Gfx *gfx) {
    Gfx *end = __real_screen_drawLetterbox(gfx);
    wide_effectRange(gfx, end, "letterbox");
    return end;
}

Gfx *__real_screen_drawImage(Gfx *, void *, s32, s32);
Gfx *__wrap_screen_drawImage(Gfx *gfx, void *image, s32 offset, s32 mode) {
    Gfx *end = __real_screen_drawImage(gfx, image, offset, mode);
    wide_effectRange(gfx, end, "image");
    return end;
}

Gfx *__real_screen_drawFrameEcho(Gfx *);
Gfx *__wrap_screen_drawFrameEcho(Gfx *gfx) {
    Gfx *end = __real_screen_drawFrameEcho(gfx);
    wide_effectRange(gfx, end, "echo");
    return end;
}

Gfx *__real_screen_drawOverlay(Gfx *, ScreenOverlay *, s16);
Gfx *__wrap_screen_drawOverlay(Gfx *gfx, ScreenOverlay *overlay, s16 id) {
    Gfx *end = __real_screen_drawOverlay(gfx, overlay, id);
    wide_effectRange(gfx, end, "overlay");
    return end;
}

/* The red and green views (screen_drawTintEffect) load the finished picture in
   strips and draw it again in one color. The game's tile is one column and one
   row larger than the strip that it loaded. RT64 uses its wide copy of the
   picture only if the load holds the whole tile. Without the copy it draws the
   strip at the original width. So give each tile the size of its load. The
   rectangles are 1:1 and have that size too, so they read nothing else. */
static void tintTiles(Gfx *first, Gfx *end) {
    u32 size = 0;
    for (Gfx *g = first; g < end; ++g) {
        unsigned op = g->words.w0 >> 24;
        if (op == G_LOADTILE) size = (g->words.w1 & 0xffffff) - (g->words.w0 & 0xffffff);
        if (op == G_SETTILESIZE) g->words.w1 = (g->words.w1 & 0xff000000) | size;
    }
}

Gfx *__real_screen_drawTintByType(void *, struct ScreenTint *, s16);
Gfx *__wrap_screen_drawTintByType(void *gfx, struct ScreenTint *effect, s16 view) {
    Gfx *end = __real_screen_drawTintByType(gfx, effect, view);
    if (wide_enabled()) tintTiles(gfx, end);
    wide_effectRange(gfx, end, "tint");
    return end;
}

/* The game finds a light with the wide camera and puts the flares on the line from the light through the center of the
   picture. So the center of each flare moves like a point of the world, and its shape stays. The extra view of a split
   screen (game_drawScreenPass) has no player and no wide camera: a flare there keeps its distance from the center. */
static int inFlare;
Gfx *__real_flare_drawAll(Gfx *, s32);
Gfx *__wrap_flare_drawAll(Gfx *gfx, s32 levelId) {
    inFlare = wide_enabled();
    Gfx *end = __real_flare_drawAll(gfx, levelId);
    inFlare = 0;
    return end;
}

Gfx *__real_sprite_drawScreen(Gfx *, SpriteParams *, f32, f32);
Gfx *__wrap_sprite_drawScreen(Gfx *gfx, SpriteParams *sprite, f32 x, f32 y) {
    Gfx *end = __real_sprite_drawScreen(gfx, sprite, x, y);
    if (inFlare) {
        ConkerPlacement p = playerView(gCurrentView);
        if (gCurrentView <= gScreenLayout) p.origin = x;
        if (gSpriteLeft < 0 && gSpriteLeft > -8192) p.cut = (int)gSpriteLeft * 4;
        art(gfx, end, p, "flare");
    }
    return end;
}

/* The fade or the flash of one player's view is one rectangle as large as the view. RT64 widens a rectangle by itself
   only if it covers the clip of the whole picture, and a view of a split screen does not. So this one goes from the left
   border of the picture to far past the right one, and the placement clips it to the columns of the view. */
void wide_viewFill(Gfx *first, Gfx *end, int view) {
    if (!wide_enabled()) return;
    ConkerPlacement p = playerView(view);
    p.edge = -1;
    p.offset = 2 * gScreenWidth;
    for (Gfx *g = first; g < end; ++g)
        if (g->words.w0 >> 24 == G_FILLRECT) mark(g, p, "fade");
}

Gfx *__real_screen_drawViewFlash(Gfx *, s32);
Gfx *__wrap_screen_drawViewFlash(Gfx *gfx, s32 view) {
    Gfx *end = __real_screen_drawViewFlash(gfx, view);
    wide_viewFill(gfx, end, view);
    return end;
}

/* ADR 0024, circle wipe. The game draws four black rectangles around a square
   and four quarter circles in it. Keep that square and its distance to the
   target, then cover the rest of the player's view. The game's rectangles end
   at the original edges, and it draws none where the square reaches past them. */
Gfx *wide_iris(Gfx *gfx, Gfx *end, int view) {
    if (!wide_enabled() || end == gfx) return end;
    float closure = gIrisClosures[view];
    if (gCutsceneIrisOn) closure = gCutsceneStates[0] == 1 ? *gCutsceneIrisClosure * 0.01f : 1;
    int size = closure <= 0 ? 400 : closure < 1 ? (int)(-399.0f * closure + 400.0f) : 0;
    float x = gIrisCentres[view][0] + gViews[view].halfWidth;
    float y = gIrisCentres[view][1] + gViews[view].halfHeight;
    /* screen_moveIris projects a point of the world with the wide camera, so
       the target moves as a world sprite does. The script of a cutscene gives
       a distance from the center instead, and that stays the same. */
    ConkerPlacement p = playerView(view);
    if (!gCutsceneIrisOn) p.origin = x;
    int left = (int)(x - size), right = (int)(x + size);
    int top = (int)(y - size), bottom = (int)(y + size);

    /* Insert the black in front of the game's own, under the same state. */
    Gfx *first = gfx;
    for (int modes = 0; modes < 2; ++first) {
        if (first == end) port_fatal("unexpected circle wipe");
        modes += first->words.w0 >> 24 == G_GEOMETRYMODE;
    }
    enum { sides = 4 };
    memmove(first + sides, first, (end - first) * sizeof(Gfx));
    end += sides;
    for (int i = 0; i < sides; ++i) {
        /* Stretch one column from its inner edge to the edge of the picture.
           The rows above and below the square take the whole width. Let the sides
           overlap the square's black edge a little: the sums that place both
           can round half a pixel two ways, and a gap would stay open. */
        const float overlap = 1 / 256.0f;
        ConkerPlacement fill = p;
        int column = i == 1 ? p.right - 1 : p.left, upper = p.top, lower = p.bottom;
        fill.edge = i == 1 ? 1 : -1;
        fill.offset = i == 0 ? left - column + overlap : i == 1 ? right - (column + 1) - overlap : 2 * gScreenWidth;
        if (i == 2 && top < lower) lower = top;
        if (i == 3 && bottom > upper) upper = bottom;
        Gfx *g = first + i;
        if (upper >= lower) {
            gDPPipeSync(g);
            continue;
        }
        gDPFillRectangle(g, column, upper, column + 1, lower);
        mark(g, fill, "iris");
    }
    int quarter = 0;
    for (Gfx *g = first + sides; g < end; ++g) {
        unsigned op = g->words.w0 >> 24;
        if (op == G_FILLRECT) mark(g, p, "iris");
        if (op != G_TEXRECT) continue;
        /* The right half comes first in each pair. Undo the clamp at zero. */
        ConkerPlacement art = p;
        int from = quarter & 1 ? left : (int)x, to = quarter & 1 ? (int)x : right;
        if (from < 0 && from >= -8192) art.cut = from * 4;
        if (to < 0 && to >= -8192) art.cutRight = to * 4;
        mark(g, art, "iris");
        ++quarter;
    }
    return end;
}
