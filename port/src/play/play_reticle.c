/* The aiming dot (play_reticle.h). No strict program compiles this file. */
#include "play_reticle.h"
#include "play_look.h"
#include "play_ranges.h"
#include "widescreen_hud.h"
#include "conker/actor.h"
#include "conker/effect.h"
#include "conker/gfx.h"
#include "conker/particle.h"
#include "conker/math.h"
#include "conker/save.h"
#include "conker/view.h"
#include "port/host.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

void collision_selectMap(s32 map); /* floor.c; collision.h has it without a prototype */
extern u16 gPortSurfSets[48];      /* asm/shared.h */

/* Half of the sizes in pixels of the game: a white square in a dark one. */
#define DOT 1
#define BORDER 2
#define FAR 4000.0f /* the view ends at 6000. A point farther away goes to this place on the same line of sight */

static struct {
    u8 shown;
    Vec3f point;
} dots[4];

static int on(void) {
    static int value = -1;
    if (value < 0) {
#ifdef PORT_LOOK_SCRIPT
        const char *text = getenv("LOOK_DOT"); /* the test program replays a recording, which hides PORT_LIVE_DOT */
#else
        const char *text = host_getenv("PORT_LIVE_DOT");
#endif
        value = text != NULL && strcmp(text, "1") == 0;
    }
    return value;
}

/* A part of the host's memory that grows and is never given back. */
typedef struct {
    u8 *bytes;
    unsigned size;
} Copy;

static u8 *room(Copy *copy, unsigned size) {
    if (size > copy->size) {
        copy->size = size * 2;
        copy->bytes = host_alloc(copy->size); /* at an address that fits a word of the game */
    }
    return copy->bytes;
}

static u8 *copyOf(Copy *copy, const void *from, unsigned size) {
    u8 *to = room(copy, size + 1);
    if (size != 0) {
        memcpy(to, from, size);
    }
    return to;
}

#define MOST_VERTICES 0x400000u /* no level comes near this: it is all the memory of the game */
static Copy vertices;
static unsigned used;
static int lacking;

/* The block for the vertices of one object, in place of allocate_memory. The ray takes one for each object at most, so they
   fit. If they ever do not, the ray gets a place of its own, and its result does not count. */
static void *borrow(s32 size) {
    static Copy spare;
    void *block = vertices.bytes + used;
    if ((unsigned)size > vertices.size - used) {
        lacking = 1;
        return room(&spare, (unsigned)size);
    }
    used += (unsigned)size;
    return block;
}

static int castWithoutTrace(Actor *self, const Vec3f *from, const Vec3f *dir, f32 longest, RayHit *hit) {
    static Copy blocks, delays, sides, heights;
    void **const realBlocks = gObjectBlocks;
    u8 *const realDelays = gObjectBlockDelays;
    void *const realSides = gMapTriXZBounds[2], *const realHeights = gMapTriYBounds[2];
    const s32 map = gCurMap;
    const unsigned count = gWorldObjectCount > 0 ? (unsigned)gWorldObjectCount : 0;
    const unsigned triangles = gMapTriCounts[2] > 0 ? (unsigned)gMapTriCounts[2] : 0;
    u16 sets[48];
    unsigned i, most = 0;
    for (i = 0; i < count; i++) {
        most += (unsigned)db_Object_array[i].numVertices << 4;
    }
    if (most >= MOST_VERTICES) {
        hit->hitType = 0;
        return 0;
    }
    room(&vertices, most + 1);
    used = 0;
    lacking = 0;
    memcpy(sets, gPortSurfSets, sizeof(sets));
    gObjectBlocks = (void **)copyOf(&blocks, realBlocks, count * sizeof(*realBlocks));
    gObjectBlockDelays = copyOf(&delays, realDelays, count);
    gMapTriXZBounds[2] = copyOf(&sides, realSides, triangles * 4 * sizeof(s16));
    gMapTriYBounds[2] = copyOf(&heights, realHeights, triangles * 2 * sizeof(s16));
    port_borrowed = borrow;
    collision_castRay(self, from->x, from->y, from->z, dir->x, dir->y, dir->z, hit, longest, 0, 0, 0, -1, 0, 0);
    port_borrowed = NULL;
    gObjectBlocks = realBlocks;
    gObjectBlockDelays = realDelays;
    gMapTriXZBounds[2] = realSides;
    gMapTriYBounds[2] = realHeights;
    memcpy(gPortSurfSets, sets, sizeof(sets));
    collision_selectMap(map);
    return !lacking;
}

int port_rayCast(Actor *self, const Vec3f *from, const Vec3f *dir, f32 longest, RayHit *hit) {
#ifdef PORT_LOOK_SCRIPT
    int enough;
    port_lookScriptRay(0);
    enough = castWithoutTrace(self, from, dir, longest, hit);
    port_lookScriptRay(1);
    return enough;
#else
    return castWithoutTrace(self, from, dir, longest, hit);
#endif
}

/* The point that a shot of the gun of zone 0x3B hits, as particle_castGunRay has it. 0: no answer. */
static int gunHit(Actor *actor, Vec3f *point) {
    Vec3f muzzle, forward, side, up, start, way, delta;
    Vec3f *from, *dir;
    RayHit hit;
    f32 length;
    particle_getGunAxes(actor, &muzzle, &forward, &side, &up, gGunMuzzlePoints[0], *gGunMuzzleBones[0]);
    particle_intersectAimPlane(actor, &muzzle, &forward, &side, &up, &start, &way, &from, &dir, NULL);
    if (from == NULL) {
        from = &muzzle;
    }
    if (dir == NULL) {
        dir = &forward;
    }
    point->x = from->x + dir->x * 9999.0f;
    point->y = from->y + dir->y * 9999.0f;
    point->z = from->z + dir->z * 9999.0f;
    delta.x = point->x - muzzle.x;
    delta.y = point->y - muzzle.y;
    delta.z = point->z - muzzle.z;
    if (math_vec3Normalize(&delta, &delta, &length, NULL) != 0) {
        if (!port_rayCast(actor, &muzzle, &delta, length * 1.01f, &hit)) {
            return 0;
        }
        if (hit.hitType != 0) {
            *point = hit.pos;
        }
    }
    return 1;
}

/* The point on the line of sight, as actor_castAimRay has it: a projectile of zone 0x18 flies to it. */
static int sightHit(Actor *actor, Vec3f *point) {
    const ActorCtl *mv = actor->mv;
    RayHit hit;
    if (!port_rayCast(actor, &mv->aimEye, &mv->aimDir, 0.0f, &hit)) {
        return 0;
    }
    if (hit.hitType != 0) {
        *point = hit.pos;
    } else {
        point->x = mv->aimEye.x + mv->aimDir.x * FAR;
        point->y = mv->aimEye.y + mv->aimDir.y * FAR;
        point->z = mv->aimEye.z + mv->aimDir.z * FAR;
    }
    return 1;
}

/* The work that the game queued for this frame (actor_runPending): a ray from the eye, and one from each muzzle. */
#define EYE_RAY 1
#define MUZZLE_RAYS (4 | 8)

static void find(int player) {
    const Camera *camera = &camera_global_Cameras[player];
    const ActorCtl *mv = camera->mv;
    Actor *actor = camera->CharPtr;
    Vec3f *point = &dots[player].point;
    dots[player].shown = 0;
    if (mv == NULL || actor == NULL || actor->mv != mv || mv->bot != 0 || actor->energy == 0 ||
        mv->weapon_status != WEAPON_STATUS_READY || camera->CharContext != mv->rt_context_b) {
        return;
    }
    if (mv->rt_context_b == 0x3B && camera->DoingAim == 2 && mv->AimState == 2 && mv->SniperState == 0) {
        /* The game chooses the ray before the camera starts the aim. So in the first frame of the aim, a shot still has the ray
           from the eye. */
        const int eye = (mv->deferredActions & (EYE_RAY | MUZZLE_RAYS)) == EYE_RAY;
        if (!(eye ? sightHit : gunHit)(actor, point)) {
            return;
        }
    } else if (mv->rt_context_b == 0x18 && mv->SniperState == 2) {
        if (!sightHit(actor, point)) {
            return;
        }
    } else {
        return;
    }
    {
        /* From the eye of the picture: aimEye has the sideways offset of the gun in it. */
        const Vec3f *eye = &camera->eye;
        const f32 x = point->x - eye->x, y = point->y - eye->y, z = point->z - eye->z;
        const f32 distance = sqrtf(x * x + y * y + z * z);
        if (!(distance < FAR)) {
            point->x = eye->x + x * (FAR / distance);
            point->y = eye->y + y * (FAR / distance);
            point->z = eye->z + z * (FAR / distance);
        }
    }
    dots[player].shown = isfinite(point->x) && isfinite(point->y) && isfinite(point->z);
}

/* The game does the shots of this frame directly after this call, so all targets have their place. */
void __real_gfx_updateObjectShadows(void);
void __wrap_gfx_updateObjectShadows(void) {
    int i;
    __real_gfx_updateObjectShadows();
    if (!on()) {
        return;
    }
    for (i = 0; i < 4; i++) {
        dots[i].shown = 0;
        if (i <= gScreenLayout && port_lookPlaying()) {
            find(i);
        }
    }
}

/* A square of whole pixels: the software picture, which RT64 play makes too, stops at a rectangle with parts of a pixel. */
static Gfx *square(Gfx *gfx, f32 x, f32 y, int half) {
    const int left = (int)lroundf(x) - half, top = (int)lroundf(y) - half;
    if (left >= 0 && top >= 0) {
        gDPFillRectangle(gfx++, left, top, left + 2 * half, top + 2 * half);
    }
    return gfx;
}

/* The last passes of a view: its viewport and its scissor are set, and its fade comes over the dot. */
Gfx *__real_screen_drawViewFade(Gfx *gfx, s32 view);
Gfx *__wrap_screen_drawViewFade(Gfx *gfx, s32 view) {
    f32 screen[2];
    if (on() && view >= 0 && view < 4 && dots[view].shown && port_lookPlaying() &&
        math_projectToScreen(&dots[view].point.x, screen, NULL, NULL, NULL, (u8)view)) {
        Gfx *first = gfx;
        /* A hit on the line of sight is in the middle. Rounding does not move it by a pixel then. */
        if (fabsf(screen[0] - gViews[view].centerX) < 0.25f && fabsf(screen[1] - gViews[view].centerY) < 0.25f) {
            screen[0] = gViews[view].centerX;
            screen[1] = gViews[view].centerY;
        }
        gDPPipeSync(gfx++);
        gDPSetCombineMode(gfx++, G_CC_PRIMITIVE, G_CC_PRIMITIVE);
        gDPSetOtherMode(gfx++, 0x002CFF, 0x504344); /* as screen_fillView */
        gDPSetPrimColor(gfx++, 0, 0, 0, 0, 0, 160);
        gfx = square(gfx, screen[0], screen[1], BORDER);
        gDPSetPrimColor(gfx++, 0, 0, 255, 255, 255, 255);
        gfx = square(gfx, screen[0], screen[1], DOT);
        gDPPipeSync(gfx++);
        wide_hudDot(first, gfx, view, screen[0]);
#ifdef PORT_LOOK_SCRIPT
        port_lookScriptDot(view, &dots[view].point, screen);
#endif
    }
    Gfx *fade = gfx;
    gfx = __real_screen_drawViewFade(gfx, view);
    wide_viewFill(fade, gfx, view);
    return gfx;
}
