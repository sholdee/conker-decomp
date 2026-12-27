/* World sprites for in-between pictures (ADR 0023). Record what the two emitters read while their arguments
   are live, then join the records with the commands of the final task. Game memory is only read. */
#include "play_sprites.h"
#include <stddef.h>
#include <string.h>
#include "conker/actor.h"
#include "conker/boot.h"
#include "conker/effect.h"
#include "conker/game.h"
#include "conker/particle.h"
#include "conker/sprite.h"
#include "conker/texture.h"
#include "conker/view.h"
#include "play_groups.h"
#include "port/host.h"

typedef struct {
    u32 begin, end, pc; /* the emitter's commands, and its rectangle or 0 */
    ConkerSpriteDraw draw;
    ConkerSprite sprite;
} Mark;

typedef struct {
    Mark *marks;
    unsigned count, capacity;
    ConkerSpriteView views[4];
} Frame;

static Frame writing[2], pending[2];
static ConkerSprite *flat;
static unsigned flatCapacity;

static u32 word(const void *p) {
    return (u32)(uintptr_t)p;
}

/* Private prefix of SpriteFx (objectlist.c). */
typedef struct {
    EffectHeader link;
    TextureDesc *anim;
    s16 frame, frameStep, x, y, z;
} FadingSprite;

static int placed(const EffectHeader *h, unsigned type, const SpriteParams *p) {
    if (!h || h->type != type) return 0;
    switch (type) {
    case 3: {
        const FadingSprite *fx = (const FadingSprite *)h;
        return fx->x == p->x && fx->y == p->y && fx->z == p->z;
    }
    case 5: case 59: case 66: { /* a swarm member starts with the same template */
        const BillboardTemplate *t = &((const BillboardParticle *)h)->tmpl;
        return t->x == p->x && t->y == p->y && t->z == p->z;
    }
    case 18: case 103: {
        const StyleParticle *s = (const StyleParticle *)h;
        return s->x == p->x && s->y == p->y && s->z == p->z;
    }
    }
    return 0;
}

/* effect_drawObjectGroup posts the type and keeps the next object of its walk. The object before that one
   is being drawn, or the last object of one of the two lists. Check it against the emitter's position. */
static const EffectHeader *walkedObject(const SpriteParams *p) {
    unsigned type = gDebugStatusCode & 0xffffff;
    if ((u32)gDebugStatusCode >> 24 != 7 || type >= OBJ_TYPE_COUNT || gObjectWalkDepth < 0 || gObjectWalkDepth >= 6)
        return NULL;
    const EffectHeader *following = gObjectWalkNext[gObjectWalkDepth], *found = NULL;
    if (following) return placed(following->prev, type, p) ? following->prev : NULL;
    for (int list = 0; list < 2; list++) {
        const EffectHeader *h = gObjectLists[list][type];
        while (h && h->next) h = h->next;
        if (!placed(h, type, p)) continue;
        if (found) return NULL;
        found = h;
    }
    return found;
}

static void record(const Gfx *first, const Gfx *end, ConkerSprite sprite, const float (*matrix)[4]) {
    if (gDrawBufferIndex >= 2 || sprite.view >= 4 || sprite.view > gScreenLayout) return;
    Frame *f = &writing[gDrawBufferIndex];
    /* The game can take back whole draws when the list is full. */
    while (f->count && (f->marks[f->count - 1].end > word(first) || f->marks[f->count - 1].begin > word(first))) --f->count;

    const RenderView *v = &gViews[sprite.view];
    const Vp *vp = &v->viewports[gDrawBufferIndex];
    ConkerSpriteView view = {
        .left = v->left, .top = v->top, .right = v->right, .bottom = v->bottom,
        .center = {v->centerX, v->centerY}, .half = {v->halfWidth + 5.0f, v->halfHeight + 5.0f},
        .project = {v->projScaleX, v->projScaleY}, .depthScale = vp->vp.vscale[2], .depthOffset = vp->vp.vtrans[2],
        .nearest = gDefaultNear, .ticks = 1
    };
    ConkerSpriteView *known = &f->views[sprite.view];
    if (!known->ticks) *known = view;

    Mark m = {.begin = word(first), .end = word(end)};
    for (const Gfx *g = first; g < end; ++g) if (g->words.w0 >> 24 == G_TEXRECT) m.pc = word(g);
    int drawn = sprite_place_world(&sprite, &view, matrix, &m.draw);
    /* port_spritesResolve compares the words, in the final task. */
    sprite.exact = !memcmp(known, &view, sizeof(view)) && drawn == !!m.pc && !(drawn && m.draw.wraps);
    m.sprite = sprite;
    if (f->count == f->capacity) {
        f->capacity = f->capacity ? f->capacity * 2 : 64;
        f->marks = host_bufResize(f->marks, sizeof(Mark) * f->capacity);
    }
    f->marks[f->count++] = m;
}

void port_spriteWorld(const Gfx *first, const Gfx *end, const SpriteParams *p) {
    if (!port_groupsActive() || (unsigned)gCurrentView >= 4) return;
    ConkerSprite s = {
        .rule = SPRITE_WORLD, .view = (u8)gCurrentView, .position = {p->x, p->y, p->z},
        .size = {p->scaleX * gScreenScaleX, p->scaleY * gScreenScaleY},
        .texture = {p->tex->width, p->tex->height}, .flags = p->flip & 3
    };
    if ((u32)gDebugStatusCode >> 24 == 1) { /* actor_drawPass, and only it, posts the slot */
        int slot = gDebugStatusCode & 0xffffff;
        s.lifetime = port_sideActor(slot, &s.moved);
        if (s.lifetime && ((s16)movement_obj[slot].xpos != p->x || (s16)movement_obj[slot].zpos != p->z)) s.lifetime = 0;
    } else {
        const EffectHeader *h = walkedObject(p);
        s.lifetime = port_sideLifetime(h);
        s.list = h ? h->kind : 0;
        s.type = h ? h->type : 255;
    }
    record(first, end, s, (const float (*)[4])gSpriteViewMtx[gCurrentView]);
}

void port_spriteParticle(const Gfx *first, const Gfx *end, const SpriteParticle *particle, int view) {
    if (!port_groupsActive() || (unsigned)view >= 4) return;
    const ParticleDesc *d = &particle->head.desc;
    /* No projection and no commands: the particle is not for this view. Its next draw starts a new pair. */
    if (first == end && (((d->flags & PARTICLE_VIEWS) && !(d->views & (1 << view))) ||
        ((d->flags & PARTICLE_VIEW_MASK) && d->viewMask && !(d->viewMask->views & (1 << view))))) return;
    const TextureDesc *t = &gEffectTextures[d->texture];
    const EffectHeader *h = (const EffectHeader *)particle;
    ConkerSprite s = {
        .rule = SPRITE_PARTICLE, .view = (u8)view, .position = {d->pos.x, d->pos.y, d->pos.z},
        .size = {d->size.width, d->size.height}, .smallest = d->minSize, .largest = d->maxSize,
        .texture = {t->width, t->height}, .lifetime = port_sideLifetime(h), .list = h->kind, .type = h->type,
        .flags = (d->flags & PARTICLE_FLIP_S ? SPRITE_FLIP_S : 0) | (d->flags & PARTICLE_FLIP_T ? SPRITE_FLIP_T : 0) |
                 (d->flags & PARTICLE_MIN_SIZE ? SPRITE_MIN : 0) | (d->flags & PARTICLE_MAX_SIZE ? SPRITE_MAX : 0)
    };
    if (d->flags & PARTICLE_USE_OFFSET) {
        s.position[0] += d->offset.x;
        s.position[1] += d->offset.y;
        s.position[2] += d->offset.z;
    }
    record(first, end, s, (const float (*)[4])gViewProjMatrices[view]);
}

void port_spritesSubmit(const ConkerSubmission *s) {
    if (!port_groupsActive() || (unsigned)s->buffer >= 2) return;
    Frame old = pending[s->buffer];
    pending[s->buffer] = writing[s->buffer];
    writing[s->buffer] = old;
    writing[s->buffer].count = 0;
    memset(writing[s->buffer].views, 0, sizeof(old.views)); /* the lens belongs to one picture */
    for (int i = 0; i < 4; i++)
        if (pending[s->buffer].views[i].ticks) pending[s->buffer].views[i].ticks = s->ticks;
}

static Mark *find(Frame *f, u32 pc) {
    unsigned lo = 0, hi = f->count;
    while (lo < hi) { /* begin never falls, and only a mark without commands shares it */
        unsigned mid = lo + (hi - lo) / 2;
        if (f->marks[mid].end <= pc) lo = mid + 1;
        else hi = mid;
    }
    return lo < f->count && f->marks[lo].pc == pc ? &f->marks[lo] : NULL;
}

void port_spritesResolve(ConkerSideList *side, const u32 *commands) {
    const ConkerSubmission *s = &side->submission;
    side->spriteCount = 0;
    side->sprites = NULL;
    if (!port_groupsActive() || !side->drawCount || (unsigned)s->buffer >= 2 || s->slot != s->buffer) return;
    Frame *f = &pending[s->buffer];
    while (f->count && f->marks[f->count - 1].end > s->end) --f->count;
    for (unsigned i = 0; i < f->count; i++) f->marks[i].sprite.index = SPRITE_CLIPPED;
    unsigned previous = 0; /* the draw before this one */
    for (unsigned i = 0; i < side->drawCount; i++) {
        const ConkerDraw *d = &side->draws[i];
        const unsigned index = d->command.index, from = previous;
        previous = index;
        if (d->w0 >> 24 != G_TEXRECT) continue;
        Mark *m = find(f, d->command.pc);
        if (!m || m->sprite.index != SPRITE_CLIPPED || memcmp(commands + 2 * index, m->draw.words, sizeof(m->draw.words))) continue;
        for (unsigned j = index; j-- > from;) {
            if (commands[2 * j] >> 24 != G_SETPRIMDEPTH) continue;
            if (commands[2 * j + 1] == m->draw.depth) {
                m->sprite.index = index;
                m->sprite.depthIndex = j;
            }
            break;
        }
    }
    if (f->count > flatCapacity) {
        flatCapacity = f->count * 2;
        flat = host_bufResize(flat, flatCapacity * sizeof(*flat));
    }
    /* The renderer never changes a sprite that is not exact. */
    for (unsigned i = 0; i < f->count; i++) {
        flat[i] = f->marks[i].sprite;
        if (f->marks[i].pc && flat[i].index == SPRITE_CLIPPED) flat[i].exact = 0;
    }
    side->spriteCount = f->count;
    side->sprites = flat;
    memcpy(side->spriteViews, f->views, sizeof(side->spriteViews));
}
