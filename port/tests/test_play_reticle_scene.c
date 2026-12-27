/* The ray of the aiming dot and the limits of the late look (port/src/play/play_reticle.c, play_freecam.c) in a small scene, with the real collision code of the game: two
   solid squares, one behind the other. It compares all memory of the game before and after a ray. The dot's ray leaves nothing
   behind. The control is the ray of the game: it must leave something, or this test sees nothing. */
#include "../rt64/inproc.h"
#include "../src/play/play_freecam.h"
#include "../src/play/play_reticle.h"
#include "conker/actor.h"
#include "conker/collision.h"
#include "conker/gfx.h"
#include "conker/heap.h"
#include "conker/game.h"
#include "conker/level.h"
#include "conker/prop.h"
#include "conker/zone.h"
#include "port/host.h"
#include "port/memory.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#if defined(__has_feature)
#if __has_feature(address_sanitizer)
#define SANITIZED 1
#endif
#endif
#if defined(__SANITIZE_ADDRESS__) || defined(SANITIZED)
#include <sanitizer/asan_interface.h>
#else
#define __asan_region_is_poisoned(start, size) ((void *)NULL)
#define __asan_address_is_poisoned(at) 0
#endif

void collision_selectMap(s32 map);
/* The graphics library. This test draws nothing. */
void conker_gpu_write(uint32_t address, const uint16_t *pixels, uint32_t count) { (void)address; (void)pixels; (void)count; }
void conker_gpu_task(const uint32_t header[6], const uint32_t *commands, const uint8_t *payload,
                     const uint16_t *colors[2], uint32_t pixels, const ConkerSideList *side) {
    (void)header; (void)commands; (void)payload; (void)colors; (void)pixels; (void)side;
}
void conker_gpu_vi(const uint32_t regs[14], const uint16_t *pixels, const uint32_t *comparison) { (void)regs; (void)pixels; (void)comparison; }
void conker_gpu_mouse(int movement[2], int playing) { (void)playing; movement[0] = movement[1] = 0; }
extern unsigned char __data_start[], _end[];

static int failures;
#define CHECK(ok, ...) do { if (!(ok)) { failures++; printf("FAIL line %d: ", __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static struct {
    ZoneNode node;
    u8 triangles[2]; /* none */
} world = {{.halfSize = 8000}, {0}};
static MeshTri tris[6];
static s16 sides[6][4], heights[6][2];
static Vtx corners[8]; /* 4 upright, 4 level */

static void *address(unsigned value) { return port_hostPtr(value); }

/* The next part of memory that the program can read, from *AT on: its size, or 0 at the end. The address sanitizer puts guard zones
   between the objects of the program, and only these are left out. Without the sanitizer the part is all the memory. */
static size_t part(unsigned char **at, unsigned char *end) {
    unsigned char *guard;
    while (*at < end && __asan_address_is_poisoned(*at)) (*at)++;
    if (*at == end) return 0;
    guard = __asan_region_is_poisoned(*at, (size_t)(end - *at));
    return (size_t)((guard != NULL ? guard : end) - *at);
}

static void copyParts(unsigned char *copy, unsigned char *start, size_t size) {
    unsigned char *at = start;
    size_t bytes;
    for (; (bytes = part(&at, start + size)) != 0; at += bytes) {
        memcpy(copy + (at - start), at, bytes);
    }
}

/* The number of changed words from START on, SIZE bytes. */
static unsigned changed(const unsigned char *copy, unsigned char *start, size_t size) {
    unsigned char *at = start;
    unsigned words = 0;
    size_t bytes, i;
    for (; (bytes = part(&at, start + size)) != 0; at += bytes) {
        for (i = 0; i < bytes; i += 4) {
            words += memcmp(copy + (at - start) + i, at + i, bytes - i < 4 ? bytes - i : 4) != 0;
        }
    }
    return words;
}

static const Vec3f from = {10.0f, 20.0f, 0.0f}, dir = {0.0f, 0.0f, 1.0f};
static RayHit hits[2];

/* The words of the program and of its RAM that one ray changes. */
static unsigned ray(int control) {
    const size_t program = (size_t)(_end - __data_start);
    unsigned char *a = malloc(program), *b = malloc(PORT_RAM_SIZE);
    RayHit hit;
    unsigned words;
    memset(&hit, 0, sizeof(hit));
    memcpy(b, address(PORT_RAM_BASE), PORT_RAM_SIZE);
    copyParts(a, __data_start, program);
    if (control) {
        collision_castRay(NULL, from.x, from.y, from.z, dir.x, dir.y, dir.z, &hit, 0.0f, 0, 0, 0, -1, 0, 0);
    } else if (!port_rayCast(NULL, &from, &dir, 0.0f, &hit)) {
        hit.hitType = 99;
    }
    words = changed(a, __data_start, program) + changed(b, address(PORT_RAM_BASE), PORT_RAM_SIZE);
    hits[control] = hit;
    free(a);
    free(b);
    return words;
}

/* The lift of the Boiler Room (prop_lowerAndRaise), where a late look that asked for the ground after the frame gave the next frame the
   old place of the lift. QUESTION 1: the late look comes before the lift moves. 2: a plain floor question, as the control. */
static Camera camera;
static Actor body;

static f32 floorOf(f32 y) {
    f32 floorY = 0.0f, water;
    collision_findFloorInRange(NULL, NULL, &floorY, &water, NULL, NULL, 0.0f, y, -3000.0f, y, 0, NULL, -10000.0f, y);
    return floorY;
}

static f32 lift(int question) {
    WorldObject *o = &db_Object_array[2];
    f32 view[3], found;
    memset(gObjectBlocks, 0, 3 * sizeof(void *));
    memset(gObjectBlockDelays, 0, 3);
    level = LEVEL_W2_BOILERROOM;
    o->y = 100;
    o->task_flag = TASK_FLAG_GOING_ON;
    if (question == 1) {
        port_freeCameraLate(&camera, view);
        CHECK(view[1] <= view[0] && view[0] <= view[2], "the limits: %f, %f, %f", view[1], view[0], view[2]);
    } else if (question == 2) {
        floorOf(200.0f);
    }
    prop_lowerAndRaise(o);
    found = floorOf(200.0f);
    CHECK(o->y == 97, "the lift moves to %d", o->y);
    collision_selectMap(1);
    return found;
}

static void lifts(void) {
    const size_t program = (size_t)(_end - __data_start);
    unsigned char *a = malloc(program), *b = malloc(PORT_RAM_SIZE);
    f32 view[3], without, with, control;
    unsigned words;
    body.floorY = 100.0f;
    body.ceilingY = 20000.0f;
    camera.CharPtr = &body;
    camera.floorY = 100.0f;
    camera.target = (Vec3f){0.0f, 200.0f, -3000.0f};
    camera.eye = (Vec3f){0.0f, 220.0f, -2850.0f};
    without = lift(0);
    with = lift(1);
    control = lift(2);
    CHECK(without == 97.0f && with == without, "the late look changes the floor of a lift: %f, %f", without, with);
    CHECK(control == 100.0f, "the plain question leaves no old place: %f", control);
    memcpy(b, address(PORT_RAM_BASE), PORT_RAM_SIZE);
    copyParts(a, __data_start, program);
    port_freeCameraLate(&camera, view);
    words = changed(a, __data_start, program) + changed(b, address(PORT_RAM_BASE), PORT_RAM_SIZE);
    CHECK(words == 0, "the late look changes %u words of the game", words);
    free(a);
    free(b);
}

int main(void) {
    static const s16 square[4][2] = {{-200, -200}, {200, -200}, {200, 200}, {-200, 200}};
    static const u32 parts[2][3] = {{0, 16, 32}, {0, 32, 48}};
    unsigned i, j, words;
    host_mapFixed(PORT_RAM_BASE, PORT_RAM_SIZE, 3, "the RAM of the scene");
    gHeapEnd = PORT_RAM_BASE + 0x400000;
    heap_init();
    gWorldObjectCount = 3;
    db_Object_array = allocate_memory(3 * sizeof(WorldObject), 1, 2, 0);
    gObjectBlocks = allocate_memory(3 * sizeof(void *), 1, 2, 0);
    gObjectBlockDelays = allocate_memory(3, 1, 2, 0);
    memset(db_Object_array, 0, 3 * sizeof(WorldObject));
    memset(gObjectBlocks, 0, 3 * sizeof(void *));
    memset(gObjectBlockDelays, 0, 3);
    for (i = 0; i < 4; i++) {
        corners[i].v.ob[0] = square[i][0];
        corners[i].v.ob[1] = square[i][1];
        corners[4 + i].v.ob[0] = square[i][0];
        corners[4 + i].v.ob[2] = (s16)-square[i][1];
    }
    for (i = 0; i < 6; i++) {
        for (j = 0; j < 3; j++) {
            memcpy(&tris[i].verts[j], &parts[i & 1][j], sizeof(u32)); /* offsets in the vertices of the object */
        }
    }
    for (i = 0; i < 3; i++) {
        WorldObject *o = &db_Object_array[i];
        o->xScale = o->yScale = o->zScale = 1.0f;
        o->z = i < 2 ? (s16)(1000 + 1000 * i) : -3000;
        o->srcVertices = i < 2 ? corners : corners + 4;
        o->numVertices = 4;
        o->numTris = 2;
        o->firstTri = (u16)(2 * i);
        o->cullRadiusXZ = o->cullRadiusY = 300;
    }
    gMapQuadTrees[0] = gMapQuadTrees[2] = (struct QuadNode *)&world;
    gMapTriTables[0] = gMapTriTables[2] = tris;
    gMapTriXZBounds[0] = gMapTriXZBounds[2] = sides;
    gMapTriYBounds[0] = gMapTriYBounds[2] = heights;
    gMapTriCounts[2] = 6;
    collision_selectMap(1);

    ray(0); /* the first ray takes the memory for its copies */
    CHECK(hits[0].hitType == 1 && hits[0].pos.z == 1000.0f && hits[0].pos.y == 20.0f && hits[0].surface == &db_Object_array[0],
          "the hit: type %d at %f, %f", hits[0].hitType, hits[0].pos.y, hits[0].pos.z);
    words = ray(0);
    CHECK(words == 0, "the ray of the dot changes %u words of the game", words);
    CHECK(gObjectBlocks[0] == NULL && gObjectBlockDelays[0] == 0 && gCurMap == 1 && sides[0][0] == 0, "a trace of the dot's ray");
    /* The control. */
    words = ray(1);
    CHECK(words > 0 && gObjectBlocks[0] != NULL && gObjectBlocks[1] != NULL && gObjectBlockDelays[0] == 3 && gCurMap == 2 &&
          sides[0][0] == -200, "the ray of the game leaves no trace: %u words", words);
    CHECK(memcmp(&hits[0].pos, &hits[1].pos, sizeof(Vec3f)) == 0 && hits[0].surface == hits[1].surface, "two different hits");
    lifts();
    printf("play_reticle_scene: the control changes %u words, the dot 0; %d failures\n", words, failures);
    return failures != 0;
}
