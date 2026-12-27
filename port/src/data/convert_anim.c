/*
 * The hand-written rule for a model's animation table (bank 0x0F; docs/formats/anim.md, "Bank 0F"). No game
 * header declares these layouts: the header (AnimHeaderRaw), TimedEvent, ActorReaction and the script list are
 * local types of game files, and ActorAnim in structs.h has no field for the u16 at 0x2. So this rule swaps
 * their fields by hand, from the format and from those local types. HitReaction is a header type, so the
 * generic converter applies it (ADR 0013). The object scripts are bytes.
 *
 * The file: AnimHeaderRaw {s32 scripts; s32 hits; s32 reactions; u32 reactionsSize} (offsets from the file
 * start, 0 = none), then the table at 0x10: ActorAnim {u16 assetId; u16 callback; s32 events} up to the entry
 * whose assetId is 999. An entry's event list is an offset from the table, a run of TimedEvent {f32 time;
 * u8 pad[3]; u8 id; s32 parameter} that ends with the first event whose time is >= 900 (event_runTimedEvents).
 * Entries can share a list. reactions points at reactionsSize / 0x18 ActorReaction {u8 kind; u8 pad[3]; s32
 * sound; u8 unk8; u8 pad9; {u16 anim; u8 speed; u8 flags} sub[3]; u8 pad[2]}. hits points at HitReaction
 * records up to the next section. scripts points at {s32 script; u8 id; u8 pad[3]} entries up to script 0;
 * each script offset is from the table.
 */
#include "port/convert.h"
#include "port/host.h"
#include "port/typeconv.h"

#include <string.h>

#define TABLE 0x10u

static unsigned rd32(const unsigned char *p) {
    unsigned v;
    memcpy(&v, p, 4);
    return v;
}

static void need(unsigned off, unsigned len, unsigned size, const char *what) {
    if (off > size || len > size - off) {
        port_fatal("animation table: %s at +0x%X (0x%X bytes) is outside the 0x%X-byte file", what, off, len, size);
    }
}

/* Converts the TimedEvent at file offset off: the f32 time and the s32 parameter. The id is a byte. */
static void eventSlot(unsigned char *data, unsigned off) {
    port_convertScalars(data + off, 4, 1);
    port_convertScalars(data + off + 8, 4, 1);
}

/*
 * Converts the event list at file offset off, up to its terminator. A list can start inside another list
 * (Conker's table has two, at table offsets 0x1FD4 and 0x207C), and entries share lists. The walk stops at
 * the first event that the conversion map marks as converted: an earlier walk converted it and every event
 * after it, up to the terminator.
 */
static void eventList(unsigned char *data, unsigned size, unsigned off) {
    float time;
    for (;; off += 12) {
        need(off, 12, size, "a timed event");
        if (port_convertDone(data + off)) {
            return;
        }
        eventSlot(data, off);
        memcpy(&time, data + off, 4);
        if (time >= 900.0f) {
            return;
        }
    }
}

/*
 * Converts the slots between the end marker of the named list at off and the next named list as TimedEvent
 * slots, when they are a whole number of slots; eventList has converted every named list. No entry names these
 * slots, but the game reads them: an index that jumps past an end marker reads on to the next end marker
 * (event_skipEventsOnTaskBit skips 2 in Conker's anims 597, 598 and 600; the += 3 of
 * event_hitReactImpactAndKillNonRaptor lands after the raptor's anim 49, seen in a multiplayer game). A census of
 * every bank 0x0F file found 1,203 such gaps, 1,179 empty and 24 whole runs of events and end markers.
 * The bytes after a file's last named list are another section, or the ActorReaction
 * that 0F/21 does not point at, so they stay as they are (the raptor's reach past its
 * last list is not solved). So do the runs before a file's first list: the game reads
 * forward from a list start and never reaches them. A list that starts inside another
 * list shares its end marker, so the second walk finds the gap converted and leaves it.
 */
static void eventGap(unsigned char *data, unsigned n, unsigned off) {
    unsigned next = 0, start, i;
    float time;
    for (;; off += 12) {
        memcpy(&time, data + off, 4);
        if (time >= 900.0f) {
            break;
        }
    }
    off += 12;
    for (i = 0; i < n; i++) {
        start = rd32(data + TABLE + i * 8 + 4);
        if (start != 0 && TABLE + start >= off && (next == 0 || TABLE + start < next)) {
            next = TABLE + start;
        }
    }
    if (next == 0 || next == off || port_convertDone(data + off) || (next - off) % 12 != 0) {
        return;
    }
    for (; off < next; off += 12) {
        eventSlot(data, off);
    }
}

int port_convertAnimTable(unsigned char *data, unsigned size) {
    unsigned scripts, hits, reactions, reactionsSize, i, n, k, end;
    port_convertBegin(data, size);
    need(0, TABLE, size, "the header");
    port_convertScalars(data, 4, 4);
    scripts = rd32(data);
    hits = rd32(data + 4);
    reactions = rd32(data + 8);
    reactionsSize = rd32(data + 12);
    for (n = 0;; n++) {
        unsigned char *e = data + TABLE + n * 8;
        unsigned short id;
        need(TABLE + n * 8, 8, size, "an ActorAnim entry");
        port_convertScalars(e, 2, 2);
        port_convertScalars(e + 4, 4, 1);
        memcpy(&id, e, 2);
        if (id == 999) {
            break;
        }
        if (rd32(e + 4) != 0) {
            eventList(data, size, TABLE + rd32(e + 4));
        }
    }
    for (i = 0; i < n; i++) {
        if (rd32(data + TABLE + i * 8 + 4) != 0) {
            eventGap(data, n, TABLE + rd32(data + TABLE + i * 8 + 4));
        }
    }
    if (reactions != 0) {
        for (i = 0; i < reactionsSize / 0x18; i++) {
            unsigned char *r = data + reactions + i * 0x18;
            need(reactions + i * 0x18, 0x18, size, "an ActorReaction");
            port_convertScalars(r + 4, 4, 1);
            for (k = 0; k < 3; k++) {
                port_convertScalars(r + 0xA + k * 4, 2, 1);
            }
        }
    }
    end = size;
    if (scripts != 0) {
        for (i = scripts;; i += 8) {
            unsigned script;
            need(i, 8, size, "a script list entry");
            port_convertScalars(data + i, 4, 1);
            script = rd32(data + i);
            if (script == 0) {
                break;
            }
            if (TABLE + script < end) {
                end = TABLE + script;
            }
        }
        if (scripts < end) {
            end = scripts;
        }
    }
    if (hits != 0) {
        unsigned hitSize = port_convertType("HitReaction", data, 0);
        if (end < hits) {
            port_fatal("animation table: the hit reactions at +0x%X are after the next section (+0x%X)", hits, end);
        }
        port_convertType("HitReaction", data + hits, (end - hits) / hitSize);
    }
    port_convertEnd();
    return 1;
}
