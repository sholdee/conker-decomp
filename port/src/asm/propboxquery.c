/*
 * The C versions of the hand-written collision_findPropsInBox and collision_applyCameraZoneVisibility
 * (conker/src/game/Collision/PropBoxQuery/propboxquery.s; ADR 0008), with the .bss of propboxquery.s. The equivalence
 * tool (port/tools/equiv, spec propboxquery.py) compares them with the original routines.
 */

#include "port/memory.h"
#include <ultra64.h>
#include "structs.h"
#include "conker/collision.h"
#include "conker/gfx.h"
#include "conker/game.h"
#include "conker/heap.h"
#include "conker/actor.h"
#include "conker/model.h"
#include "conker/zone.h"
#include "conker/view.h"
#include "port/mathasm.h"
#include "port/host.h"
#include "port/oracle.h"
#include "shared.h"
#include <stdint.h>

/* The .bss of propboxquery.s as one block: gSurfSetA (40 entries), then gSurfSetB (8). src/data/layout.ld gives the
   two names their places in it. Past its 40 entries, gSurfSetA runs into gSurfSetB, as on the N64: the
   original code depends on it. */
u16 gPortSurfSets[48];

/*
 * collision_findPropsInBox: lists the active world objects (db_Object_array) whose cull box overlaps the box
 * (ix, x) x (iz, z), and in y (minY, maxY) unless object_status has 0x40. Object `group` - 1 is left out, and so
 * are objects whose object_status bits 0x60 are 0x20. Objects with bits 0x60 clear go into gSurfSetA, and their
 * count is the result. The others go into gSurfSetB, and their count goes into *groups. The lists have no bound.
 */
s32 collision_findPropsInBox(s16 x, s16 z, s32 *groups, u16 group, s32 ix, s32 iz, s32 minY, s32 maxY) {
    WorldObject *obj, *end;
    s32 countA = 0, countB = 0;
    s32 skip = group - 1;
    s32 i, kind;

    *groups = 0;
    if (gWorldObjectCount == 0) {
        return 0;
    }
    obj = db_Object_array;
    end = (WorldObject *)((u8 *)obj + MUL(sizeof(WorldObject), gWorldObjectCount));
    i = 0;
    do {
        if (obj->inactive != 0) {
            goto next;
        }
        kind = obj->object_status & 0x60;
        if (kind == 0x20) {
            goto next;
        }
        if (!(obj->x - obj->cullRadiusXZ < ix) || !(x < obj->x + obj->cullRadiusXZ)) {
            goto next;
        }
        if (!(obj->z - obj->cullRadiusXZ < iz) || !(z < obj->z + obj->cullRadiusXZ)) {
            goto next;
        }
        if ((obj->object_status & 0x40) != 0x40) {
            if (!(obj->y - obj->cullRadiusY < maxY) || !(minY < obj->y + obj->cullRadiusY)) {
                goto next;
            }
        }
        if (i == skip) {
            goto next;
        }
        if (kind != 0) {
            surfSetWrite(40 + countB, i);
            countB++;
        } else {
            surfSetWrite(countA, i);
            countA++;
        }
    next:
        obj++;
        i++;
    } while (obj != end);
    *groups = countB;
    return countA;
}

/* Two words of the .bss of codetree.s, which func_150183D0 sets: the table of zone rows and the code tree of their bit
   stream. No game C reads them, so the port defines them here; the stream (D_800BE5D0, 0 when the map has none) is
   game data that quadtree.c clears. */
u8 *D_800BE5D4, *gBitmapCodeTree;

/*
 * collision_applyCameraZoneVisibility (propboxquery.s, after collision_findPropsInBox): sets bit `index` of the
 * first halfword of each node of the current quad tree from the row of the camera's zone (gViewCameraZones). The
 * rows are a bit stream, coded with a code tree. Entry z of the table holds the byte offset (lhu) and the bit (lh)
 * where the row of zone z starts. A record of the tree is three halfwords: a value of 0 or more is a symbol, and a
 * negative value is a branch, with the offsets from the tree's start for bit 0 and bit 1. Bits are read from the
 * high bit of each byte down. One symbol gives the bits of 8 nodes, from bit 0 up. The walk takes a node's child
 * first, else its next sibling; the tree is threaded (collision_threadQuadTree), so the walk ends at an offset of 0.
 */
void collision_applyCameraZoneVisibility(s32 index) {
    u8 *stream = (u8 *)port_hostPtr((uint32_t)D_800BE5D0);
    u8 *row;
    s16 *code;
    ZoneNode *node;
    u32 keep, byte;
    s32 zone, bit, sym = 0, slot;
    u16 offset;

    if (stream == NULL) {
        return;
    }
    keep = ~(1u << (index & 31));
    node = gCurMapQuadTree;
    slot = 0;
    zone = gViewCameraZones[index];
    row = D_800BE5D4 + zone * 4;
    bit = *(s16 *)(row + 2);
    offset = *(u16 *)row;
    if (zone == 0 && offset == 0xFFFF && bit == 0) {
        /* The builder stores row 0's start as offset -1 and bit 0: the first step goes to bit 7 of byte 0. The N64
           reads the offset without its sign, so it takes row 0 from other memory, 64 KiB further, and hides random
           parts of the level. Free play reads the real row: bit 8 of byte 0 is the same start. */
        if (port_replayActive()) {
            port_fatal("check: collision_applyCameraZoneVisibility: camera in zone 0, and its N64 data is not known");
        }
        offset = 0;
        bit = 8;
    }
    stream += offset;
    byte = *stream;
    if (node == NULL) {
        return;
    }
    for (;;) {
        if (slot == 0) { /* the next symbol (func_150A67D0) */
            code = (s16 *)gBitmapCodeTree;
            while ((sym = code[0]) < 0) {
                if (bit-- == 0) { /* the original tests the bit before it steps it down */
                    stream++;
                    byte = *stream;
                    bit = 7;
                }
                code = (s16 *)(gBitmapCodeTree + ((byte >> (bit & 31)) & 1 ? code[2] : code[1]));
            }
        }
        node->hiddenViews = (s16)(u16)(((u32)(s32)node->hiddenViews & keep) |
                                       ((((u32)sym >> slot) & 1) << (index & 31)));
        if (slot < 7) {
            slot++;
        } else {
            slot = 0;
        }
        if (node->child != 0) {
            node = (ZoneNode *)((u8 *)node + node->child);
        } else if (node->next != 0) {
            node = (ZoneNode *)((u8 *)node + node->next);
        } else {
            return;
        }
    }
}
