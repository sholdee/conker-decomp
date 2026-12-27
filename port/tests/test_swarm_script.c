#include <stdio.h>
#include "conker/actor.h"
#include "conker/collision.h"
#include "conker/script.h"
#include "conker/swarm.h"

static struct {
    u8 count, tag, owner;
    f32 *target;
    s32 x, y, z, unused, life, playSfx, size;
    unsigned calls;
} spawn;

void swarm_createSwarm(u8 count, f32 *target, u8 tag, s32 x, s32 y, s32 z, s32 unused,
                       s32 life, u8 owner, s32 playSfx, s32 size) {
    spawn.count = count;
    spawn.target = target;
    spawn.tag = tag;
    spawn.x = x;
    spawn.y = y;
    spawn.z = z;
    spawn.unused = unused;
    spawn.life = life;
    spawn.owner = owner;
    spawn.playSfx = playSfx;
    spawn.size = size;
    spawn.calls++;
}

Actor movement_obj[26];
static s32 followedObject;
static f32 *followedPosition;
static u8 followedTag;
static s16 followedOffset;

s32 collision_findSlotBySpawnIndex(s32 id) {
    followedObject = id;
    return 3;
}

void swarm_setTarget(u8 tag, f32 *target, s16 offset) {
    followedTag = tag;
    followedPosition = target;
    followedOffset = offset;
}

void swarm_setTargetPoint(u8 tag, s32 x, s32 y, s32 z, s16 offset) {
    (void)tag;
    (void)x;
    (void)y;
    (void)z;
    (void)offset;
}

int main(void) {
    /* The interpreter supplies host-order words. Task 55 uses count 12 and tag words 0x8001..0x8005. */
    union {
        s32 words[8];
        SwarmSpawnCmd cmd;
    } input = { .words = { 0x8000, 12, 0x8001, -1759, 321, -30, 7, 1 } };

    for (u8 tag = 1; tag <= 5; tag++) {
        input.words[2] = 0x8000 | tag;
        if (script_spawnSwarm(0, &input.cmd) != 1 || spawn.calls != tag ||
            spawn.count != 12 || spawn.tag != tag || spawn.target != NULL || spawn.x != -1759 ||
            spawn.y != 321 || spawn.z != -30 || spawn.unused != 7 || spawn.life != 0x7fff ||
            spawn.owner != 0xff || spawn.playSfx != 1 || spawn.size != 0) {
            fprintf(stderr, "spawn %u: count=%u tag=%u, expected 12 and %u\n", tag, spawn.count, spawn.tag, tag);
            return 1;
        }
    }

    input.words[1] = 0x123456ff;
    input.words[2] = 0x10203000;
    if (script_spawnSwarm(0, &input.cmd) != 1 || spawn.calls != 6 || spawn.count != 255 || spawn.tag != 0) {
        fprintf(stderr, "spawn must use the low byte of both argument words\n");
        return 1;
    }
    SwarmTargetCmd follow = { .target = 0x2007, .argC = 0x1234ffe9 };
    if (script_swarmCommand(0x8105, SWARM_CMD_FOLLOW_OBJECT, &follow) != 1 ||
        followedObject != 7 || followedPosition != &movement_obj[3].xpos ||
        followedTag != 5 || followedOffset != -23) {
        fprintf(stderr, "follow: expected actor 7, tag 5 and signed offset -23, got %d, %u and %d\n",
                followedObject, followedTag, followedOffset);
        return 1;
    }
    return 0;
}
