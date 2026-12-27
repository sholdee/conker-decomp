/* The record of a world sprite: the rule against the game's own emitters, and the identity of each object. */
#include <ultra64.h>
#include <string.h>
#include "conker/actor.h"
#include "conker/boot.h"
#include "conker/effect.h"
#include "conker/game.h"
#include "conker/gfx.h"
#include "conker/heap.h"
#include "conker/math.h"
#include "conker/particle.h"
#include "conker/script.h"
#include "conker/sprite.h"
#include "conker/texture.h"
#include "conker/view.h"
#include "port/host.h"
#include "../src/play/play_groups.h"
#include "../src/play/play_sprites.h"

#define EXPECT(expr) do { if (!(expr)) port_fatal("sprite_cases line %d: %s", __LINE__, #expr); } while (0)

enum { SPRITES = 400 };
static Gfx list[SPRITES * 16];
static Gfx *cursor;
static ConkerSideList side;
static ConkerDraw draws[SPRITES];
static u32 seed = 1;

static f32 between(f32 low, f32 high) {
    seed = seed * 1103515245 + 12345;
    return low + (high - low) * ((seed >> 8 & 0xffff) / 65535.0f);
}

static u32 word(const void *p) {
    return (u32)(uintptr_t)p;
}

/* The task, as port_sideFreeze sees it. */
static void freeze(void) {
    side = (ConkerSideList){.submission = {.slot = 0, .buffer = 0, .ticks = 2, .end = word(cursor)}, .draws = draws};
    port_spritesSubmit(&side.submission);
    const u32 *commands = (const u32 *)list;
    for (unsigned i = 0; list + i < cursor; i++) {
        if (commands[2 * i] >> 24 != G_TEXRECT) continue;
        draws[side.drawCount++] = (ConkerDraw){.command = {.index = i, .pc = word(list + i)}, .w0 = commands[2 * i]};
    }
    if (!side.drawCount) draws[side.drawCount++] = (ConkerDraw){0};
    port_spritesResolve(&side, commands);
    cursor = list;
}

static void draw(SpriteParams *p) {
    Gfx *first = cursor;
    cursor = sprite_drawWorld(first, p);
    port_spriteWorld(first, cursor, p);
}

static void drawParticle(SpriteParticle *p, int view) {
    Gfx *first = cursor;
    cursor = particle_drawSpriteParticle(first, p, view);
    port_spriteParticle(first, cursor, p, view);
}

/* Each recorded sprite must be exact. A rectangle that does not fit in the command is the one exception. */
static unsigned exact(void) {
    unsigned shown = 0;
    EXPECT(side.spriteCount == SPRITES);
    for (unsigned i = 0; i < side.spriteCount; i++) {
        const ConkerSprite *s = &side.sprites[i];
        ConkerSpriteDraw d = {0};
        MtxF *m = s->rule == SPRITE_WORLD ? &gSpriteViewMtx[s->view] : &gViewProjMatrices[s->view];
        int visible = sprite_place_world(s, &side.spriteViews[s->view], (const float (*)[4])*m, &d);
        EXPECT(s->exact == !(visible && d.wraps));
        if (!s->exact) continue;
        EXPECT(visible == (s->index != SPRITE_CLIPPED));
        if (!visible) continue;
        EXPECT(!memcmp(&list[s->index], d.words, sizeof(d.words)) && list[s->depthIndex].words.w1 == d.depth);
        EXPECT(s->depthIndex < s->index && list[s->depthIndex].words.w0 >> 24 == G_SETPRIMDEPTH);
        shown++;
    }
    return shown;
}

static void random(MtxF m) {
    /* A camera at the origin that looks along -Z, with a little of each axis in the others. */
    for (int i = 0; i < 4; i++) for (int j = 0; j < 4; j++) m[i][j] = between(-0.05f, 0.05f);
    m[0][0] = between(1, 2);
    m[1][1] = between(1, 2);
    m[2][2] = m[2][3] = -1;
    m[3][2] = -20;
    m[3][3] = between(0, 50);
}

/* The particle emitter finds texture 0 already loaded. Returns the old entry. */
static TextureDesc loadTexture(void) {
    static u32 frames[1] = {1};
    const TextureDesc before = gEffectTextures[0];
    gEffectTextures[0].addr = word(frames);
    gEffectTextures[0].width = gEffectTextures[0].height = 32;
    gCachedTextureId = 1;
    gCachedTextureCm = 2;
    gCachedTextureS = gCachedTextureT = 0;
    gCachedTextureSprite = NULL;
    return before;
}

static void testRules(void) {
    static Texture texture;
    static SpriteParticle particle;
    unsigned worlds = 0, particles = 0;
    const TextureDesc before = loadTexture();
    for (int round = 0; round < 40; round++) {
        for (int v = 0; v < 2; v++) {
            random(gSpriteViewMtx[v]);
            random(gViewProjMatrices[v]);
        }
        gScreenScaleX = between(0.9f, 1.1f);
        gScreenScaleY = between(0.9f, 1.1f);
        for (int i = 0; i < SPRITES; i++) {
            gCurrentView = i & 1;
            texture.width = 1 << (int)between(2, 6.9f);
            texture.height = 1 << (int)between(2, 6.9f);
            SpriteParams p = {.tex = &texture, .x = between(-900, 900), .y = between(-700, 700), .z = between(-1500, 60),
                              .scaleX = between(3, 3000), .scaleY = between(3, 3000), .flip = (int)between(0, 3.9f)};
            if (i % 50 == 0) p.scaleX = 0;
            draw(&p);
        }
        freeze();
        worlds += exact();
        for (int i = 0; i < SPRITES; i++) {
            ParticleDesc *d = &particle.head.desc;
            gEffectTextures[0].width = 1 << (int)between(2, 6.9f);
            gEffectTextures[0].height = 1 << (int)between(2, 6.9f);
            d->flags = ((int)between(0, 1.9f) ? PARTICLE_FLIP_S : 0) | ((int)between(0, 1.9f) ? PARTICLE_FLIP_T : 0) |
                       ((int)between(0, 1.9f) ? PARTICLE_MIN_SIZE : 0) | ((int)between(0, 1.9f) ? PARTICLE_MAX_SIZE : 0) |
                       ((int)between(0, 1.9f) ? PARTICLE_USE_OFFSET : 0);
            d->minSize = (int)between(1, 12);
            d->maxSize = between(12, 60);
            d->pos = (Vec3f){between(-900, 900), between(-700, 700), between(-1500, 60)};
            d->offset = (Vec3f){between(-9, 9), between(-9, 9), between(-9, 9)};
            d->size.width = between(0.5f, 40);
            d->size.height = between(0.5f, 40);
            drawParticle(&particle, i & 1);
        }
        freeze();
        particles += exact();
    }
    gEffectTextures[0] = before;
    EXPECT(worlds > 2000 && particles > 2000); /* most of them reach the screen */
}

static SpriteParams at(const BillboardTemplate *t) {
    static Texture texture = {.width = 32, .height = 32};
    return (SpriteParams){.tex = &texture, .x = t->x, .y = t->y, .z = t->z, .scaleX = 300, .scaleY = 300};
}

static EffectHeader *member(int x) {
    BillboardParticle *b = allocate_memory(sizeof(*b), 1, 2, 0);
    b->link = (EffectHeader){.type = 59};
    b->tmpl.x = x;
    b->tmpl.y = 0;
    b->tmpl.z = -300;
    return &b->link;
}

/* As effect_drawObjectGroup: the next object is stored before each draw. */
static void drawSwarm(void) {
    for (EffectHeader *h = gObjectLists[0][59]; h; h = h->next) {
        gObjectWalkNext[0] = h->next;
        SpriteParams p = at(&((BillboardParticle *)h)->tmpl);
        draw(&p);
    }
}

static void testIdentity(void) {
    memset(gSpriteViewMtx[0], 0, sizeof(MtxF));
    gSpriteViewMtx[0][0][0] = gSpriteViewMtx[0][1][1] = 1;
    gSpriteViewMtx[0][2][2] = gSpriteViewMtx[0][2][3] = -1;
    gCurrentView = 0;
    gObjectWalkDepth = 0;
    gDebugStatusCode = 59 | 0x7000000;
    EffectHeader *bees[3];
    for (int i = 0; i < 3; i++) bees[i] = member(20 * i);
    for (int i = 0; i < 3; i++) {
        bees[i]->prev = i ? bees[i - 1] : NULL;
        bees[i]->next = i < 2 ? bees[i + 1] : NULL;
    }
    gObjectLists[0][59] = bees[0];
    drawSwarm();
    freeze();
    uint64_t life[3];
    EXPECT(side.spriteCount == 3 && side.spriteViews[0].ticks == 2 && !side.spriteViews[1].ticks);
    for (int i = 0; i < 3; i++) {
        EXPECT(side.sprites[i].exact && side.sprites[i].type == 59 && side.sprites[i].position[0] == 20 * i);
        life[i] = side.sprites[i].lifetime;
        EXPECT(life[i] && (!i || life[i] != life[i - 1]));
    }

    /* One bee moves out of the view: it keeps its record, for the picture in which it comes back. */
    ((BillboardParticle *)bees[1])->tmpl.x = 5000;
    drawSwarm();
    freeze();
    EXPECT(side.spriteCount == 3 && side.sprites[1].index == SPRITE_CLIPPED && side.sprites[1].exact);
    for (int i = 0; i < 3; i++) EXPECT(side.sprites[i].lifetime == life[i]);

    /* A bee dies, and a new one gets its block at the same place. */
    s16 x = ((BillboardParticle *)bees[2])->tmpl.x;
    heap_free(bees[2]);
    EffectHeader *next = member(x);
    EXPECT(next == bees[2]);
    next->prev = bees[1];
    drawSwarm();
    freeze();
    EXPECT(side.sprites[2].lifetime && side.sprites[2].lifetime != life[2] && side.sprites[0].lifetime == life[0]);

    /* The walked object is not where the emitter draws: no identity. The place alone is still known. */
    gObjectWalkNext[0] = bees[1];
    SpriteParams other = at(&((BillboardParticle *)bees[1])->tmpl);
    other.x = 40;
    draw(&other);
    gDebugStatusCode = 2 << 24;
    other.x = 0;
    draw(&other);
    freeze();
    EXPECT(side.spriteCount == 2 && !side.sprites[0].lifetime && !side.sprites[1].lifetime && side.sprites[0].exact);

    /* The game takes back the last draw and writes over it. */
    gDebugStatusCode = 59 | 0x7000000;
    drawSwarm();
    cursor = list;
    drawSwarm();
    freeze();
    EXPECT(side.spriteCount == 3 && side.sprites[0].lifetime == life[0] && side.sprites[0].index != SPRITE_CLIPPED);

    /* A camera that changes between two draws of one picture: not exact, so the renderer keeps the sprite. */
    drawSwarm();
    gSpriteViewMtx[0][0][0] = 1.5f;
    gViews[0].centerX += 3;
    drawSwarm();
    gViews[0].centerX -= 3;
    freeze();
    EXPECT(side.spriteCount == 6 && side.sprites[0].exact && !side.sprites[3].exact);
    gObjectLists[0][59] = NULL;
    gDebugStatusCode = 0;
}

/* Draws that the record must refuse, and the lens of a view without sprites. */
static void testRecords(void) {
    static Texture texture = {.width = 32, .height = 32};
    static SpriteParticle particle;
    SpriteParams p = {.tex = &texture, .z = -300, .scaleX = 300, .scaleY = 300};
    gCurrentView = 0;
    gDebugStatusCode = 0;

    /* The depth of the list is not that of the rule. */
    Gfx *first = cursor, *depth = NULL;
    cursor = sprite_drawWorld(first, &p);
    for (Gfx *g = first; g < cursor; g++) if (g->words.w0 >> 24 == G_SETPRIMDEPTH) depth = g;
    EXPECT(depth);
    depth->words.w1 += 1 << 16;
    port_spriteWorld(first, cursor, &p);
    /* The final task has another rectangle than the emitter's list. */
    Gfx *second = cursor;
    draw(&p);
    for (Gfx *g = second; g < cursor; g++) if (g->words.w0 >> 24 == G_TEXRECT) g->words.w1 += 4;
    draw(&p);
    /* The emitter gives nothing for a sprite that the rule shows. */
    port_spriteWorld(cursor, cursor, &p);
    freeze();
    EXPECT(side.spriteCount == 4 && !side.sprites[0].exact && !side.sprites[1].exact && side.sprites[2].exact);
    EXPECT(!side.sprites[3].exact);

    /* A particle for the second player only. */
    const TextureDesc before = loadTexture();
    ParticleDesc *d = &particle.head.desc;
    d->flags = PARTICLE_VIEWS;
    d->views = 1 << 1;
    d->pos.z = -300;
    d->size.width = d->size.height = 10;
    drawParticle(&particle, 0);
    drawParticle(&particle, 1);
    gEffectTextures[0] = before;
    freeze();
    EXPECT(side.spriteCount == 1 && side.sprites[0].view == 1);
    EXPECT(!side.spriteViews[0].ticks && side.spriteViews[1].ticks == 2);

    /* A picture without sprites has no lens, so an old one never comes back. */
    const f32 scale = gViews[0].projScaleX;
    for (int i = 0; i < 4; i++) {
        draw(&p);
        freeze();
        EXPECT(side.spriteViews[0].ticks == 2 && side.spriteViews[0].project[0] == gViews[0].projScaleX);
        for (int empty = 0; empty <= i; empty++) {
            freeze();
            EXPECT(!side.spriteCount && !side.spriteViews[0].ticks);
        }
        gViews[0].projScaleX *= 2;
    }
    draw(&p);
    freeze();
    EXPECT(side.sprites[0].exact && side.spriteViews[0].project[0] == 16 * scale);
    gViews[0].projScaleX = scale;
}

/* The sprite of an actor has the serial of its slot, and the serial of its last jump. */
static void testActor(void) {
    Actor *a = actor_alloc();
    a->type = 1;
    a->listpos = 77;
    a->xpos = 10;
    a->ypos = 0;
    a->zpos = -300;
    gDebugStatusCode = 1 << 24 | (int)(a - movement_obj);
    SpriteParams p = at(&(BillboardTemplate){.x = 10, .z = -300});
    draw(&p);
    freeze();
    const ConkerSprite before = side.sprites[0];
    EXPECT(before.lifetime && !before.type && before.exact);

    /* A place that is not the actor's. */
    for (int i = 0; i < 2; i++) {
        SpriteParams other = p;
        *(i ? &other.x : &other.z) += 30;
        draw(&other);
    }
    freeze();
    EXPECT(side.spriteCount == 2 && !side.sprites[0].lifetime && !side.sprites[1].lifetime);

    /* A script puts the actor at another place. */
    ScriptCmd *command = allocate_memory(sizeof(*command), 1, 2, 0);
    memset(command, 0, sizeof(*command));
    command->a[0].w = 40;
    command->a[2].w = -300;
    script_actorCommand(77, ACTOR_CMD_SET_POSITION, command);
    EXPECT(a->xpos == 40);
    p.x = 40;
    draw(&p);
    freeze();
    EXPECT(side.sprites[0].lifetime == before.lifetime && side.sprites[0].moved != before.moved);
    gDebugStatusCode = 0;
}

void testSprites(void) {
    port_groupsStart(1, 0);
    gDrawBufferIndex = 0;
    gDefaultNear = 10;
    cursor = list;
    for (int v = 0; v < 2; v++) {
        gViews[v].left = 0;
        gViews[v].top = 0;
        gViews[v].right = 292;
        gViews[v].bottom = 216;
        gViews[v].centerX = 146;
        gViews[v].centerY = 108;
        gViews[v].halfWidth = 146;
        gViews[v].halfHeight = 108;
        gViews[v].projScaleX = 0.9f + v * 0.2f;
        gViews[v].projScaleY = 1.1f - v * 0.2f;
        gViews[v].viewports[0].vp.vscale[2] = gViews[v].viewports[0].vp.vtrans[2] = 511;
    }
    testRules();
    testIdentity();
    testRecords();
    testActor();
    port_groupsStart(0, 0);
    Gfx *first = cursor;
    SpriteParams p = {0};
    port_spriteWorld(first, first, &p); /* without interpolation nothing is recorded */
}
