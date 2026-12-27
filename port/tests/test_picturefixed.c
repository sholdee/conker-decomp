/* The fixed heap bytes of the picture check (port/src/replay/picturefixed.c).

   Without an argument the test expects the option off: the wrapper must pass every call on unchanged and write
   nothing. ctest runs it with neither variable, with PORT_PICTURE=1 alone (as in every AV replay) and with
   PORT_PICTURE_HASH alone. With the argument "on", ctest sets PORT_PICTURE_HASH and PORT_PICTURE=1: the wrapper must
   set the marker's bobPhase to 0 and nothing else. port_pictureFixObject is tested directly in every run. */
#include <ultra64.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include "conker/effect.h"
#include "../src/replay/picturehash.h"

void *__wrap_effect_newObject(s32 type, s32 list, s32 size, s32 align, s32 owner, s32 mode);

static int failures;

static void expect(int ok, const char *what) {
    if (!ok) {
        fprintf(stderr, "FAIL: %s\n", what);
        failures++;
    }
}

/* The game's heap block: old bytes, as heap_alloc leaves them. */
static union {
    PlayerMarker marker;
    u8 bytes[sizeof(PlayerMarker)];
} block;
static u8 old[sizeof(PlayerMarker)];
static s32 seen[6];
static void *answer;

static void fill(void) {
    for (unsigned i = 0; i < sizeof block.bytes; i++) block.bytes[i] = (u8)(0xA5 ^ (i * 37));
    memcpy(old, block.bytes, sizeof old);
}

/* Each byte equal to the old one, except bobPhase, which must be want (or old when want is -1). */
static int onlyPhase(int want) {
    size_t at = offsetof(PlayerMarker, bobPhase);
    for (size_t i = 0; i < sizeof old; i++) {
        int expected = (i == at && want >= 0) ? want : old[i];
        if (block.bytes[i] != expected) return 0;
    }
    return 1;
}

/* The real effect_newObject in this test: it records its arguments and returns answer. */
void *__real_effect_newObject(s32 type, s32 list, s32 size, s32 align, s32 owner, s32 mode) {
    s32 args[6] = {type, list, size, align, owner, mode};
    memcpy(seen, args, sizeof seen);
    return answer;
}

int main(int argc, char **argv) {
    int on = argc > 1 && strcmp(argv[1], "on") == 0;
    expect(port_pictureHashOn() == on, on ? "the option is on" : "the option is off");

    /* The byte is old heap, not 0, before the test writes it. */
    fill();
    expect(block.marker.bobPhase != 0, "the old byte is not 0");

    /* port_pictureFixObject on its own. */
    port_pictureFixObject(0, OBJ_TYPE_PLAYER_MARKER, &block);
    expect(onlyPhase(-1), "off: the marker is not touched");
    port_pictureFixObject(1, OBJ_TYPE_PLAYER_MARKER - 1, &block);
    expect(onlyPhase(-1), "on: another type is not touched");
    port_pictureFixObject(1, OBJ_TYPE_PLAYER_MARKER + 1, &block);
    expect(onlyPhase(-1), "on: the next type is not touched");
    port_pictureFixObject(1, OBJ_TYPE_PLAYER_MARKER, NULL); /* must not crash */
    port_pictureFixObject(1, OBJ_TYPE_PLAYER_MARKER, &block);
    expect(onlyPhase(0), "on: the marker's bobPhase is 0 and no other byte changed");

    /* The wrapper: the arguments go on unchanged, and the result comes back unchanged. */
    fill();
    answer = &block;
    void *result = __wrap_effect_newObject(OBJ_TYPE_PLAYER_MARKER, 0, sizeof(PlayerMarker), 1, 0xFF, 1);
    expect(result == &block, "the wrapper returns the object");
    expect(seen[0] == OBJ_TYPE_PLAYER_MARKER && seen[1] == 0 && seen[2] == (s32)sizeof(PlayerMarker) &&
               seen[3] == 1 && seen[4] == 0xFF && seen[5] == 1,
           "the wrapper passes the arguments on");
    expect(onlyPhase(on ? 0 : -1), on ? "on: the wrapper sets bobPhase only" : "off: the wrapper writes nothing");

    fill();
    result = __wrap_effect_newObject(OBJ_TYPE_PLAYER_MARKER - 1, 1, 0x40, 0, 7, 0);
    expect(result == &block && seen[0] == OBJ_TYPE_PLAYER_MARKER - 1 && seen[4] == 7, "another type passes on");
    expect(onlyPhase(-1), "another type is never touched");

    answer = NULL;
    result = __wrap_effect_newObject(OBJ_TYPE_PLAYER_MARKER, 0, sizeof(PlayerMarker), 1, 0xFF, 1);
    expect(result == NULL, "a refused allocation stays NULL");

    if (failures == 0) printf("picturefixed (%s): ok\n", on ? "on" : "off");
    return failures != 0;
}
