/*
 * Tests of the VALUE compare of the oracle (port/src/replay/oraclevalue.c) on small recordings made here. A read that
 * equals the recording passes. A read with another value or source fails, and so does a read that the
 * recording does not have or a read of the recording that the port does not make. The STALE walk
 * gives the recorded bytes at a read of the same site and size in the same logic frame, and fails otherwise. The
 * rope byte of camera_updateFocus (site 2) is a STALE read of 1 byte, with a fixed free-play value. The
 * unset cappedByCeiling of camera_easeHeight (site 3) is a STALE read of a 4-byte word, free play TRUE.
 * The unset pan of mp3_startTrackAt (site 4) is a STALE read of a 4-byte word, free play 0.
 * The unwritten subX, subZ and subY of the drip template of func_150B19E0 (site 5) are a STALE read of 3
 * bytes, free play OSTALE_FREE_DRIP_BYTES.
 * The unwritten character_type, drawtype, inwater and noshove of the wall probe of camera_collide (site 6)
 * are a STALE read of 7 bytes, free play OSTALE_FREE_PROBE_TYPES and then 0.
 * The unset sound field of a swarm actor (site 8), a u16 of a heap block, is a STALE read of 2 bytes,
 * free play 0.
 * The unset sound handle of a rope (site 9), a u16 of a heap block, is a STALE read of 2 bytes, free play 0.
 * The unwritten sound of a blood strip template (site 10), a u16, is a STALE read of 2 bytes, free play 0.
 * The unwritten soundTimer of a falling stream (site 11) is a STALE read of 1 byte, free play 0.
 * The unset type of actor_startSpawnCutscene (site 12) is a STALE read of a 4-byte word, free play
 * OSTALE_FREE_SPAWN_TYPE.
 */
#include "../src/replay/oraclevalue.h"

#include <stdio.h>
#include <string.h>

static int gFailures;
#define CHECK(c) ((c) ? (void)0 : (void)(fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #c), gFailures++))

enum { K_PADS = 2, K_STATE = 6, K_VALUE = 7, K_DATA = 8, K_STALE = 11 };

static unsigned gRec[64], gN;

static void rec(unsigned kind, unsigned thread, unsigned words, const unsigned *payload) {
    unsigned i;
    gRec[gN++] = kind | words << 8 | thread << 24;
    for (i = 0; i < words; i++) {
        gRec[gN++] = payload[i];
    }
}

static void value(unsigned source, unsigned v) {
    unsigned p[2];
    p[0] = source;
    p[1] = v;
    rec(K_VALUE, 3, 2, p);
}

static void state(unsigned frame) {
    unsigned p[4] = {0, 0, 0, 0};
    p[0] = frame;
    rec(K_STATE, 3, 4, p);
}

/* Logic frame 0: audio_getSeqState 0, then mp3_getPlayState 0. Logic frame 1: audio_getSeqState 1. Records that
   the compare leaves out are between them: sources 7 and 6, source 10 of another thread, PADS and DATA. */
static void makeRecording(void) {
    unsigned other[2] = {10, 7}, pads[5] = {0, 0, 0, 0, 0}, data[4] = {8, 0, 1, 0x41000000u};
    gN = 0;
    rec(K_PADS, 3, 5, pads);
    value(10, 0);
    value(7, 1);
    rec(K_VALUE, 4, 2, other);
    value(1, 0);
    value(6, 2);
    state(0);
    rec(K_DATA, 3, 4, data);
    value(10, 1);
    state(1);
}

static int has(const char *why, const char *text) {
    return strstr(why, text) != NULL;
}

/* Logic frame 0: the swarm template (site 1, 7 bytes), with a STALE record of another thread before it. Logic frame
   1: none. Logic frame 2: two reads of site 1. */
static void makeStaleRecording(void) {
    unsigned a[4] = {1, 7, 0xBE11929Cu, 0xBE7E7500u}, b[4] = {1, 7, 0x03F824F0u, 0}, c[4] = {1, 7, 1, 0x02030400u};
    gN = 0;
    rec(K_STALE, 4, 4, b);
    value(10, 0);
    rec(K_STALE, 3, 4, a);
    state(0);
    state(1);
    rec(K_STALE, 3, 4, b);
    rec(K_STALE, 3, 4, c);
    state(2);
}

static void staleTests(void) {
    static const unsigned char first[7] = {0xBE, 0x11, 0x92, 0x9C, 0xBE, 0x7E, 0x75};
    static const unsigned char third[7] = {0, 0, 0, 1, 2, 3, 4};
    OracleStale s;
    unsigned char bytes[7];
    char why[256];

    /* Each read gets the recorded bytes, in N64 order, frame by frame. */
    makeStaleRecording();
    ostale_init(&s, gRec, gN, 0);
    CHECK(ostale_read(&s, 1, bytes, 7, why, sizeof(why)) == 0 && memcmp(bytes, first, 7) == 0);
    CHECK(ostale_endFrame(&s, why, sizeof(why)) == 0);
    CHECK(ostale_endFrame(&s, why, sizeof(why)) == 0);
    CHECK(ostale_read(&s, 1, bytes, 7, why, sizeof(why)) == 0 && bytes[0] == 0x03 && bytes[3] == 0xF0);
    CHECK(ostale_read(&s, 1, bytes, 7, why, sizeof(why)) == 0 && memcmp(bytes, third, 7) == 0);
    CHECK(ostale_endFrame(&s, why, sizeof(why)) == 0);
    CHECK(s.frame == 3);

    /* Another site or size stops by name. */
    ostale_init(&s, gRec, gN, 0);
    why[0] = 0;
    CHECK(ostale_read(&s, 22, bytes, 7, why, sizeof(why)) == 1);
    CHECK(has(why, "logic frame 0, stale read 1") && has(why, "an unknown site (STALE 22)"));
    CHECK(has(why, "the recording 7 bytes of swarm_createSwarm template"));
    ostale_init(&s, gRec, gN, 0);
    why[0] = 0;
    CHECK(ostale_read(&s, 1, bytes, 4, why, sizeof(why)) == 1 && has(why, "the port reads 4 bytes"));

    /* A missing read: the port ends frame 0 without the read. */
    ostale_init(&s, gRec, gN, 0);
    why[0] = 0;
    CHECK(ostale_endFrame(&s, why, sizeof(why)) == 1);
    CHECK(has(why, "logic frame 0 ends after 0 stale reads") && has(why, "(STALE 1)"));

    /* An extra read: frame 1 has none, and the next record is in frame 2. */
    ostale_init(&s, gRec, gN, 0);
    CHECK(ostale_read(&s, 1, bytes, 7, why, sizeof(why)) == 0);
    CHECK(ostale_endFrame(&s, why, sizeof(why)) == 0);
    why[0] = 0;
    CHECK(ostale_read(&s, 1, bytes, 7, why, sizeof(why)) == 1);
    CHECK(has(why, "logic frame 1, stale read 1") && has(why, "no more such reads in this frame"));

    /* A recording without STALE records: the first read stops by name. */
    gN = 0;
    state(0);
    ostale_init(&s, gRec, gN, 0);
    why[0] = 0;
    CHECK(ostale_read(&s, 1, bytes, 7, why, sizeof(why)) == 1 && has(why, "no more such reads"));

    /* A STALE record of the wrong length is not read. */
    gN = 0;
    {
        unsigned bad[3] = {1, 9, 0};
        rec(K_STALE, 3, 3, bad);
    }
    state(0);
    ostale_init(&s, gRec, gN, 0);
    CHECK(s.at == gN);
}

/* The rope byte of camera_updateFocus (site 2, 1 byte). Logic frame 0: none (no rope). Logic frames 1 and 2: the
   player rides a rope, at 0x801A4800 on the N64 (byte 0x00, as in Cog Land STATE 6,230), then at a block whose
   low byte is 0x70. */
static void ropeTests(void) {
    unsigned zero[3] = {2, 1, 0}, seventy[3] = {2, 1, 0x70000000u};
    OracleStale s;
    unsigned char byte, swarm[7];
    char why[256];

    gN = 0;
    state(0);
    rec(K_STALE, 3, 3, zero);
    state(1);
    rec(K_STALE, 3, 3, seventy);
    state(2);

    /* Strict replay reads the recorded byte, not the port's own address. */
    ostale_init(&s, gRec, gN, 0);
    CHECK(ostale_endFrame(&s, why, sizeof(why)) == 0);
    byte = 0x80;
    CHECK(ostale_read(&s, 2, &byte, 1, why, sizeof(why)) == 0 && byte == 0x00);
    CHECK(ostale_endFrame(&s, why, sizeof(why)) == 0);
    CHECK(ostale_read(&s, 2, &byte, 1, why, sizeof(why)) == 0 && byte == 0x70);
    CHECK(ostale_endFrame(&s, why, sizeof(why)) == 0);

    /* A rope read that the recording does not have stops by name. */
    ostale_init(&s, gRec, gN, 0);
    why[0] = 0;
    CHECK(ostale_read(&s, 2, &byte, 1, why, sizeof(why)) == 1);
    CHECK(has(why, "logic frame 0, stale read 1") && has(why, "camera_updateFocus rope byte (slow) (STALE 2)") &&
          has(why, "no more such reads in this frame"));

    /* A recorded rope read that the port does not make stops by name at the end of its frame. */
    ostale_init(&s, gRec, gN, 0);
    CHECK(ostale_endFrame(&s, why, sizeof(why)) == 0);
    why[0] = 0;
    CHECK(ostale_endFrame(&s, why, sizeof(why)) == 1);
    CHECK(has(why, "logic frame 1 ends after 0 stale reads") && has(why, "camera_updateFocus rope byte"));

    /* A read of another size at the rope's record stops by name. */
    ostale_init(&s, gRec, gN, 0);
    CHECK(ostale_endFrame(&s, why, sizeof(why)) == 0);
    why[0] = 0;
    CHECK(ostale_read(&s, 2, swarm, 4, why, sizeof(why)) == 1 && has(why, "the recording 1 bytes"));

    /* Free play: the fixed byte for the rope, 0 for the swarm template. */
    byte = 0x80;
    ostale_freePlay(2, &byte, 1);
    CHECK(byte == OSTALE_FREE_ROPE_BYTE);
    memset(swarm, 0xAA, sizeof(swarm));
    ostale_freePlay(1, swarm, sizeof(swarm));
    CHECK(swarm[0] == 0 && swarm[3] == 0 && swarm[6] == 0);
}

/* The unset cappedByCeiling of camera_easeHeight (site 3, 4 bytes). Logic frame 0: none. Logic frame 1: the word
   0xBED20A5D, as in Windy to Barn Boys STATE 1,609 (the port's host stack holds 0 there). Logic frame 2: none (the
   routine wrote the local). Logic frame 3: two reads (two calls), the second a word whose low byte is 0. */
static void cappedTests(void) {
    unsigned first[3] = {3, 4, 0xBED20A5Du}, second[3] = {3, 4, 0x3F02A70Bu}, third[3] = {3, 4, 0x3F000000u};
    OracleStale s;
    unsigned char word[4], rope;
    char why[256];

    gN = 0;
    state(0);
    rec(K_STALE, 3, 3, first);
    state(1);
    state(2);
    rec(K_STALE, 3, 3, second);
    rec(K_STALE, 3, 3, third);
    state(3);

    /* Strict replay reads the recorded words in N64 memory order, not the host stack's 0. */
    ostale_init(&s, gRec, gN, 0);
    CHECK(ostale_endFrame(&s, why, sizeof(why)) == 0);
    memset(word, 0, sizeof(word));
    CHECK(ostale_read(&s, 3, word, 4, why, sizeof(why)) == 0);
    CHECK(word[0] == 0xBE && word[1] == 0xD2 && word[2] == 0x0A && word[3] == 0x5D);
    CHECK(ostale_endFrame(&s, why, sizeof(why)) == 0);
    CHECK(ostale_endFrame(&s, why, sizeof(why)) == 0);
    CHECK(ostale_read(&s, 3, word, 4, why, sizeof(why)) == 0 && word[0] == 0x3F && word[3] == 0x0B);
    CHECK(ostale_read(&s, 3, word, 4, why, sizeof(why)) == 0 && word[0] == 0x3F && word[1] == 0 && word[3] == 0);
    CHECK(ostale_endFrame(&s, why, sizeof(why)) == 0);
    CHECK(s.at == gN);

    /* An unset read that the recording does not have (the edit's gate wider than the observer's) stops by name. */
    ostale_init(&s, gRec, gN, 0);
    CHECK(ostale_endFrame(&s, why, sizeof(why)) == 0);
    CHECK(ostale_read(&s, 3, word, 4, why, sizeof(why)) == 0);
    CHECK(ostale_endFrame(&s, why, sizeof(why)) == 0);
    why[0] = 0;
    CHECK(ostale_read(&s, 3, word, 4, why, sizeof(why)) == 1);
    CHECK(has(why, "logic frame 2, stale read 1") && has(why, "camera_easeHeight unset cappedByCeiling (STALE 3)") &&
          has(why, "no more such reads in this frame"));

    /* A recorded read that the port does not make (the edit's gate narrower) stops by name at the end of its frame. */
    ostale_init(&s, gRec, gN, 0);
    CHECK(ostale_endFrame(&s, why, sizeof(why)) == 0);
    why[0] = 0;
    CHECK(ostale_endFrame(&s, why, sizeof(why)) == 1);
    CHECK(has(why, "logic frame 1 ends after 0 stale reads") && has(why, "camera_easeHeight unset cappedByCeiling"));

    /* Another site at this record stops by name. */
    ostale_init(&s, gRec, gN, 0);
    CHECK(ostale_endFrame(&s, why, sizeof(why)) == 0);
    why[0] = 0;
    CHECK(ostale_read(&s, 2, &rope, 1, why, sizeof(why)) == 1 && has(why, "the recording 4 bytes"));

    /* Free play: TRUE, a big-endian word that is not 0. */
    memset(word, 0xAA, sizeof(word));
    ostale_freePlay(3, word, 4);
    CHECK(word[0] == 0 && word[1] == 0 && word[2] == 0 && word[3] == OSTALE_FREE_CAPPED_WORD);
    CHECK(OSTALE_FREE_CAPPED_WORD != 0);
}

/* The unset pan of mp3_startTrackAt (site 4, 4 bytes). Logic frame 1: the word 0xBF673A91, as in Barn to Cog Land
   STATE 8,202 (the port's host stack held a code address there). Free play: 0. */
static void panTests(void) {
    unsigned first[3] = {4, 4, 0xBF673A91u};
    OracleStale s;
    unsigned char word[4];
    char why[256];

    gN = 0;
    state(0);
    rec(K_STALE, 3, 3, first);
    state(1);

    ostale_init(&s, gRec, gN, 0);
    CHECK(ostale_endFrame(&s, why, sizeof(why)) == 0);
    memset(word, 0, sizeof(word));
    CHECK(ostale_read(&s, 4, word, 4, why, sizeof(why)) == 0);
    CHECK(word[0] == 0xBF && word[1] == 0x67 && word[2] == 0x3A && word[3] == 0x91);
    CHECK(ostale_endFrame(&s, why, sizeof(why)) == 0);
    CHECK(s.at == gN);

    /* A second unset read in the frame stops by name. */
    ostale_init(&s, gRec, gN, 0);
    CHECK(ostale_endFrame(&s, why, sizeof(why)) == 0);
    CHECK(ostale_read(&s, 4, word, 4, why, sizeof(why)) == 0);
    why[0] = 0;
    CHECK(ostale_read(&s, 4, word, 4, why, sizeof(why)) == 1);
    CHECK(has(why, "mp3_startTrackAt unset pan (STALE 4)"));

    memset(word, 0xAA, sizeof(word));
    ostale_freePlay(4, word, 4);
    CHECK(word[0] == 0 && word[1] == 0 && word[2] == 0 && word[3] == 0);
}

/* The drip template of func_150B19E0 (site 5, 3 bytes). Logic frame 1: the bytes 44 96 89, as at Windy STATE 29,845.
   A read of another size, or of site 1 in its place, stops by name. Free play: OSTALE_FREE_DRIP_BYTES. */
static void dripTests(void) {
    unsigned first[3] = {5, 3, 0x44968900u};
    OracleStale s;
    unsigned char bytes[4];
    char why[256];

    gN = 0;
    state(0);
    rec(K_STALE, 3, 3, first);
    state(1);

    ostale_init(&s, gRec, gN, 0);
    CHECK(ostale_endFrame(&s, why, sizeof(why)) == 0);
    memset(bytes, 0, sizeof(bytes));
    CHECK(ostale_read(&s, 5, bytes, 3, why, sizeof(why)) == 0);
    CHECK(bytes[0] == 0x44 && bytes[1] == 0x96 && bytes[2] == 0x89 && bytes[3] == 0);
    CHECK(ostale_endFrame(&s, why, sizeof(why)) == 0);
    CHECK(s.at == gN);

    ostale_init(&s, gRec, gN, 0);
    CHECK(ostale_endFrame(&s, why, sizeof(why)) == 0);
    why[0] = 0;
    CHECK(ostale_read(&s, 5, bytes, 4, why, sizeof(why)) == 1);
    CHECK(has(why, "func_150B19E0 drip template (subX, subZ, subY) (STALE 5)"));

    ostale_init(&s, gRec, gN, 0);
    CHECK(ostale_endFrame(&s, why, sizeof(why)) == 0);
    why[0] = 0;
    CHECK(ostale_read(&s, 1, bytes, 3, why, sizeof(why)) == 1);
    CHECK(has(why, "STALE 5"));

    memset(bytes, 0xAA, sizeof(bytes));
    ostale_freePlay(5, bytes, 3);
    CHECK(bytes[0] == (OSTALE_FREE_DRIP_BYTES >> 16 & 0xFF) && bytes[1] == (OSTALE_FREE_DRIP_BYTES >> 8 & 0xFF) &&
          bytes[2] == (OSTALE_FREE_DRIP_BYTES & 0xFF) && bytes[3] == 0xAA);
}

/* The wall probe of camera_collide (site 6, 7 bytes). Logic frame 1: character_type 0x80, drawtype 0x0C and noshove
   0x4E20 (bit 0x200 set), a value that the N64 gave 9 times in the Barn to Cog Land recording. A read of another size, or of site 5 in its place, stops
   by name. Free play: OSTALE_FREE_PROBE_TYPES, then 0. */
static void cameraProbeTests(void) {
    unsigned first[4] = {6, 7, 0x800C0000u, 0x004E2000u};
    OracleStale s;
    unsigned char bytes[8];
    char why[256];

    gN = 0;
    state(0);
    rec(K_STALE, 3, 4, first);
    state(1);

    ostale_init(&s, gRec, gN, 0);
    CHECK(ostale_endFrame(&s, why, sizeof(why)) == 0);
    memset(bytes, 0xAA, sizeof(bytes));
    CHECK(ostale_read(&s, 6, bytes, 7, why, sizeof(why)) == 0);
    CHECK(bytes[0] == 0x80 && bytes[1] == 0x0C && bytes[2] == 0 && bytes[3] == 0 && bytes[4] == 0 && bytes[5] == 0x4E &&
          bytes[6] == 0x20 && bytes[7] == 0xAA);
    CHECK(ostale_endFrame(&s, why, sizeof(why)) == 0);
    CHECK(s.at == gN);

    ostale_init(&s, gRec, gN, 0);
    CHECK(ostale_endFrame(&s, why, sizeof(why)) == 0);
    why[0] = 0;
    CHECK(ostale_read(&s, 6, bytes, 4, why, sizeof(why)) == 1);
    CHECK(has(why, "camera_collide wall probe (character_type, drawtype, inwater, noshove) (STALE 6)"));

    ostale_init(&s, gRec, gN, 0);
    CHECK(ostale_endFrame(&s, why, sizeof(why)) == 0);
    why[0] = 0;
    CHECK(ostale_read(&s, 5, bytes, 3, why, sizeof(why)) == 1);
    CHECK(has(why, "STALE 6"));

    memset(bytes, 0xAA, sizeof(bytes));
    ostale_freePlay(6, bytes, 7);
    CHECK(bytes[0] == (OSTALE_FREE_PROBE_TYPES >> 8) && bytes[1] == (OSTALE_FREE_PROBE_TYPES & 0xFF) && bytes[2] == 0 &&
          bytes[3] == 0 && bytes[4] == 0 && bytes[5] == 0 && bytes[6] == 0 && bytes[7] == 0xAA);
}

/* The unset sound field of a swarm actor (site 8, 2 bytes, a heap field). Logic frame 1: 0xDDDA, the N64's bytes at
   logic frame 4,768 of the Windy to Barn Boys recording. A read of another size, or of site 6 in its place, stops by
   name. Free play: 0. */
static void swarmSoundTests(void) {
    unsigned first[3] = {8, 2, 0xDDDA0000u};
    OracleStale s;
    unsigned char bytes[4];
    char why[256];

    gN = 0;
    state(0);
    rec(K_STALE, 3, 3, first);
    state(1);

    ostale_init(&s, gRec, gN, 0);
    CHECK(ostale_endFrame(&s, why, sizeof(why)) == 0);
    memset(bytes, 0xAA, sizeof(bytes));
    CHECK(ostale_read(&s, 8, bytes, 2, why, sizeof(why)) == 0);
    CHECK(bytes[0] == 0xDD && bytes[1] == 0xDA && bytes[2] == 0xAA);
    CHECK(ostale_endFrame(&s, why, sizeof(why)) == 0);
    CHECK(s.at == gN);

    ostale_init(&s, gRec, gN, 0);
    CHECK(ostale_endFrame(&s, why, sizeof(why)) == 0);
    why[0] = 0;
    CHECK(ostale_read(&s, 8, bytes, 4, why, sizeof(why)) == 1);
    CHECK(has(why, "swarm actor unset sound (heap) (STALE 8)"));

    ostale_init(&s, gRec, gN, 0);
    CHECK(ostale_endFrame(&s, why, sizeof(why)) == 0);
    why[0] = 0;
    CHECK(ostale_read(&s, 6, bytes, 7, why, sizeof(why)) == 1);
    CHECK(has(why, "STALE 8"));

    memset(bytes, 0xAA, sizeof(bytes));
    ostale_freePlay(8, bytes, 2);
    CHECK(bytes[0] == 0 && bytes[1] == 0 && bytes[2] == 0xAA);
}

/* The unset sound handle of a rope (site 9, 2 bytes, a heap field). Logic frame 1: 0xEF16, the N64's bytes that
   rope_update read at the first creak of the Cog Land to Bronto Cavern recording (logic frame 3,784). A read of
   another size, or of site 8 in its place, stops by name. Free play: 0. */
static void ropeSoundTests(void) {
    unsigned first[3] = {9, 2, 0xEF160000u};
    OracleStale s;
    unsigned char bytes[4];
    char why[256];

    gN = 0;
    state(0);
    rec(K_STALE, 3, 3, first);
    state(1);

    ostale_init(&s, gRec, gN, 0);
    CHECK(ostale_endFrame(&s, why, sizeof(why)) == 0);
    memset(bytes, 0xAA, sizeof(bytes));
    CHECK(ostale_read(&s, 9, bytes, 2, why, sizeof(why)) == 0);
    CHECK(bytes[0] == 0xEF && bytes[1] == 0x16 && bytes[2] == 0xAA);
    CHECK(ostale_endFrame(&s, why, sizeof(why)) == 0);
    CHECK(s.at == gN);

    ostale_init(&s, gRec, gN, 0);
    CHECK(ostale_endFrame(&s, why, sizeof(why)) == 0);
    why[0] = 0;
    CHECK(ostale_read(&s, 9, bytes, 4, why, sizeof(why)) == 1);
    CHECK(has(why, "rope unset soundHandle (heap) (STALE 9)"));

    ostale_init(&s, gRec, gN, 0);
    CHECK(ostale_endFrame(&s, why, sizeof(why)) == 0);
    why[0] = 0;
    CHECK(ostale_read(&s, 8, bytes, 2, why, sizeof(why)) == 1);
    CHECK(has(why, "STALE 9"));

    memset(bytes, 0xAA, sizeof(bytes));
    ostale_freePlay(9, bytes, 2);
    CHECK(bytes[0] == 0 && bytes[1] == 0 && bytes[2] == 0xAA);
}

/* Site 10: desc.sound of a blood strip template, a big-endian u16. Free play gives 0. */
static void bloodStripSoundTests(void) {
    unsigned first[3] = {10, 2, 0x41A80000u};
    OracleStale s;
    unsigned char bytes[4];
    char why[256];

    gN = 0;
    state(0);
    rec(K_STALE, 3, 3, first);
    state(1);

    ostale_init(&s, gRec, gN, 0);
    CHECK(ostale_endFrame(&s, why, sizeof(why)) == 0);
    memset(bytes, 0xAA, sizeof(bytes));
    CHECK(ostale_read(&s, 10, bytes, 2, why, sizeof(why)) == 0);
    CHECK(bytes[0] == 0x41 && bytes[1] == 0xA8 && bytes[2] == 0xAA);
    CHECK(ostale_endFrame(&s, why, sizeof(why)) == 0);
    CHECK(s.at == gN);

    ostale_init(&s, gRec, gN, 0);
    CHECK(ostale_endFrame(&s, why, sizeof(why)) == 0);
    why[0] = 0;
    CHECK(ostale_read(&s, 10, bytes, 4, why, sizeof(why)) == 1);
    CHECK(has(why, "blood strip template unset sound (desc.sound) (STALE 10)"));

    ostale_init(&s, gRec, gN, 0);
    CHECK(ostale_endFrame(&s, why, sizeof(why)) == 0);
    why[0] = 0;
    CHECK(ostale_read(&s, 9, bytes, 2, why, sizeof(why)) == 1);
    CHECK(has(why, "STALE 10"));

    memset(bytes, 0xAA, sizeof(bytes));
    ostale_freePlay(10, bytes, 2);
    CHECK(bytes[0] == 0 && bytes[1] == 0 && bytes[2] == 0xAA);
}

/* Site 11: state.soundTimer of a falling stream, one byte. Free play gives 0. */
static void streamTimerTests(void) {
    unsigned first[3] = {11, 1, 0x0C000000u};
    OracleStale s;
    unsigned char bytes[4];
    char why[256];

    gN = 0;
    state(0);
    rec(K_STALE, 3, 3, first);
    state(1);

    ostale_init(&s, gRec, gN, 0);
    CHECK(ostale_endFrame(&s, why, sizeof(why)) == 0);
    memset(bytes, 0xAA, sizeof(bytes));
    CHECK(ostale_read(&s, 11, bytes, 1, why, sizeof(why)) == 0);
    CHECK(bytes[0] == 0x0C && bytes[1] == 0xAA);
    CHECK(ostale_endFrame(&s, why, sizeof(why)) == 0);
    CHECK(s.at == gN);

    ostale_init(&s, gRec, gN, 0);
    CHECK(ostale_endFrame(&s, why, sizeof(why)) == 0);
    why[0] = 0;
    CHECK(ostale_read(&s, 11, bytes, 2, why, sizeof(why)) == 1);
    CHECK(has(why, "falling stream unset soundTimer (state.soundTimer) (STALE 11)"));

    ostale_init(&s, gRec, gN, 0);
    CHECK(ostale_endFrame(&s, why, sizeof(why)) == 0);
    why[0] = 0;
    CHECK(ostale_read(&s, 10, bytes, 1, why, sizeof(why)) == 1);
    CHECK(has(why, "STALE 11"));

    memset(bytes, 0xAA, sizeof(bytes));
    ostale_freePlay(11, bytes, 1);
    CHECK(bytes[0] == 0 && bytes[1] == 0xAA);
}

/* Site 12: the unset type of actor_startSpawnCutscene, a word. Free play gives OSTALE_FREE_SPAWN_TYPE. */
static void spawnTypeTests(void) {
    unsigned first[3] = {12, 4, 0x3EB1B6CDu};
    OracleStale s;
    unsigned char bytes[5];
    char why[256];

    gN = 0;
    state(0);
    rec(K_STALE, 3, 3, first);
    state(1);

    ostale_init(&s, gRec, gN, 0);
    CHECK(ostale_endFrame(&s, why, sizeof(why)) == 0);
    memset(bytes, 0xAA, sizeof(bytes));
    CHECK(ostale_read(&s, 12, bytes, 4, why, sizeof(why)) == 0);
    CHECK(bytes[0] == 0x3E && bytes[1] == 0xB1 && bytes[2] == 0xB6 && bytes[3] == 0xCD && bytes[4] == 0xAA);
    CHECK(ostale_endFrame(&s, why, sizeof(why)) == 0);
    CHECK(s.at == gN);

    ostale_init(&s, gRec, gN, 0);
    CHECK(ostale_endFrame(&s, why, sizeof(why)) == 0);
    why[0] = 0;
    CHECK(ostale_read(&s, 12, bytes, 2, why, sizeof(why)) == 1);
    CHECK(has(why, "spawn cutscene unset type (actor_startSpawnCutscene) (STALE 12)"));

    memset(bytes, 0xAA, sizeof(bytes));
    ostale_freePlay(12, bytes, 4);
    CHECK(bytes[0] == 0 && bytes[1] == 0 && bytes[2] == 0 && bytes[3] == OSTALE_FREE_SPAWN_TYPE && bytes[4] == 0xAA);
    CHECK(OSTALE_FREE_SPAWN_TYPE != 0 && OSTALE_FREE_SPAWN_TYPE != 1);
}

/* Site 13: the unset afterBestDist of sound_computePathPanVolume, a word. Free play gives 0. */
static void pathAfterTests(void) {
    unsigned first[3] = {13, 4, 0x000017E7u};
    OracleStale s;
    unsigned char bytes[5];
    char why[256];

    gN = 0;
    state(0);
    rec(K_STALE, 3, 3, first);
    state(1);

    ostale_init(&s, gRec, gN, 0);
    CHECK(ostale_endFrame(&s, why, sizeof(why)) == 0);
    memset(bytes, 0xAA, sizeof(bytes));
    CHECK(ostale_read(&s, 13, bytes, 4, why, sizeof(why)) == 0);
    CHECK(bytes[0] == 0 && bytes[1] == 0 && bytes[2] == 0x17 && bytes[3] == 0xE7 && bytes[4] == 0xAA);
    CHECK(ostale_endFrame(&s, why, sizeof(why)) == 0);
    CHECK(s.at == gN);

    ostale_init(&s, gRec, gN, 0);
    CHECK(ostale_endFrame(&s, why, sizeof(why)) == 0);
    why[0] = 0;
    CHECK(ostale_read(&s, 13, bytes, 2, why, sizeof(why)) == 1);
    CHECK(has(why, "path sound unset afterBestDist (sound_computePathPanVolume) (STALE 13)"));

    memset(bytes, 0xAA, sizeof(bytes));
    ostale_freePlay(13, bytes, 4);
    CHECK(bytes[0] == 0 && bytes[1] == 0 && bytes[2] == 0 && bytes[3] == 0 && bytes[4] == 0xAA);
}

/* Site 14: the unset pan of music_updateSeq34, a word. Free play gives OSTALE_FREE_SEQ34_PAN. */
static void seq34PanTests(void) {
    unsigned first[3] = {14, 4, 0x0000000Au};
    OracleStale s;
    unsigned char bytes[5];
    char why[256];

    gN = 0;
    state(0);
    rec(K_STALE, 3, 3, first);
    state(1);

    ostale_init(&s, gRec, gN, 0);
    CHECK(ostale_endFrame(&s, why, sizeof(why)) == 0);
    memset(bytes, 0xAA, sizeof(bytes));
    CHECK(ostale_read(&s, 14, bytes, 4, why, sizeof(why)) == 0);
    CHECK(bytes[0] == 0 && bytes[1] == 0 && bytes[2] == 0 && bytes[3] == 0x0A && bytes[4] == 0xAA);
    CHECK(ostale_endFrame(&s, why, sizeof(why)) == 0);
    CHECK(s.at == gN);

    ostale_init(&s, gRec, gN, 0);
    CHECK(ostale_endFrame(&s, why, sizeof(why)) == 0);
    why[0] = 0;
    CHECK(ostale_read(&s, 14, bytes, 2, why, sizeof(why)) == 1);
    CHECK(has(why, "music_updateSeq34 unset pan (STALE 14)"));

    memset(bytes, 0xAA, sizeof(bytes));
    ostale_freePlay(14, bytes, 4);
    CHECK(bytes[0] == 0 && bytes[1] == 0 && bytes[2] == 0 && bytes[3] == 0x0A && bytes[4] == 0xAA);
    CHECK(OSTALE_FREE_SEQ34_PAN == 0x0000000A);
}

/* Site 15: the unset fractions of a billboard template, 3 bytes. Free play gives 0. */
static void billboardFractionTests(void) {
    unsigned first[3] = {15, 3, 0x151B9900u};
    OracleStale s;
    unsigned char bytes[4];
    char why[256];

    gN = 0;
    state(0);
    rec(K_STALE, 3, 3, first);
    state(1);

    ostale_init(&s, gRec, gN, 0);
    CHECK(ostale_endFrame(&s, why, sizeof(why)) == 0);
    memset(bytes, 0xAA, sizeof(bytes));
    CHECK(ostale_read(&s, 15, bytes, 3, why, sizeof(why)) == 0);
    CHECK(bytes[0] == 0x15 && bytes[1] == 0x1B && bytes[2] == 0x99 && bytes[3] == 0xAA);
    CHECK(ostale_endFrame(&s, why, sizeof(why)) == 0);
    CHECK(s.at == gN);

    ostale_init(&s, gRec, gN, 0);
    CHECK(ostale_endFrame(&s, why, sizeof(why)) == 0);
    why[0] = 0;
    CHECK(ostale_read(&s, 15, bytes, 2, why, sizeof(why)) == 1);
    CHECK(has(why, "billboard template unset fractions (subX, subZ, subY) (STALE 15)"));

    memset(bytes, 0xAA, sizeof(bytes));
    ostale_freePlay(15, bytes, 3);
    CHECK(bytes[0] == 0 && bytes[1] == 0 && bytes[2] == 0 && bytes[3] == 0xAA);
}

/* Site 16: the unset spawnFlag of particle_updateActorEmitter, 1 byte. Free play gives 0. */
static void spawnFlagTests(void) {
    unsigned first[3] = {16, 1, 0x87000000u};
    OracleStale s;
    unsigned char bytes[2];
    char why[256];

    gN = 0;
    state(0);
    rec(K_STALE, 3, 3, first);
    state(1);

    ostale_init(&s, gRec, gN, 0);
    CHECK(ostale_endFrame(&s, why, sizeof(why)) == 0);
    memset(bytes, 0xAA, sizeof(bytes));
    CHECK(ostale_read(&s, 16, bytes, 1, why, sizeof(why)) == 0);
    CHECK(bytes[0] == 0x87 && bytes[1] == 0xAA);
    CHECK(ostale_endFrame(&s, why, sizeof(why)) == 0);
    CHECK(s.at == gN);

    ostale_init(&s, gRec, gN, 0);
    CHECK(ostale_endFrame(&s, why, sizeof(why)) == 0);
    why[0] = 0;
    CHECK(ostale_read(&s, 16, bytes, 2, why, sizeof(why)) == 1);
    CHECK(has(why, "actor emitter unset spawnFlag (particle_updateActorEmitter) (STALE 16)"));

    memset(bytes, 0xAA, sizeof(bytes));
    ostale_freePlay(16, bytes, 1);
    CHECK(bytes[0] == 0 && bytes[1] == 0xAA);
}

/* Site 17: the unset flags of the SteamWobble of the two area sprite spawners, 1 byte. Free play
   gives 0. */
static void wobbleFlagTests(void) {
    unsigned first[3] = {17, 1, 0x31000000u};
    OracleStale s;
    unsigned char bytes[2];
    char why[256];

    gN = 0;
    state(0);
    rec(K_STALE, 3, 3, first);
    state(1);

    ostale_init(&s, gRec, gN, 0);
    CHECK(ostale_endFrame(&s, why, sizeof(why)) == 0);
    memset(bytes, 0xAA, sizeof(bytes));
    CHECK(ostale_read(&s, 17, bytes, 1, why, sizeof(why)) == 0);
    CHECK(bytes[0] == 0x31 && bytes[1] == 0xAA);
    CHECK(ostale_endFrame(&s, why, sizeof(why)) == 0);
    CHECK(s.at == gN);

    ostale_init(&s, gRec, gN, 0);
    CHECK(ostale_endFrame(&s, why, sizeof(why)) == 0);
    why[0] = 0;
    CHECK(ostale_read(&s, 17, bytes, 2, why, sizeof(why)) == 1);
    CHECK(has(why, "area sprite unset wobble flags (SteamWobble.flags) (STALE 17)"));

    memset(bytes, 0xAA, sizeof(bytes));
    ostale_freePlay(17, bytes, 1);
    CHECK(bytes[0] == 0 && bytes[1] == 0xAA);
}

/* Site 19: the unset othermodeH and othermodeL of particle_drawFloorSprite, 8 bytes (two N64 words).
   Free play keeps the caller's bytes (the switch pair of the sprite's cycle). Site 18 is not a site. */
static void floorModeTests(void) {
    unsigned first[4] = {19, 8, 0x00100000u, 0x0C184B50u};
    OracleStale s;
    unsigned char bytes[9];
    unsigned i;
    char why[256];

    gN = 0;
    state(0);
    rec(K_STALE, 3, 4, first);
    state(1);

    ostale_init(&s, gRec, gN, 0);
    CHECK(ostale_endFrame(&s, why, sizeof(why)) == 0);
    memset(bytes, 0xAA, sizeof(bytes));
    CHECK(ostale_read(&s, 19, bytes, 8, why, sizeof(why)) == 0);
    CHECK(bytes[0] == 0x00 && bytes[1] == 0x10 && bytes[2] == 0x00 && bytes[3] == 0x00);
    CHECK(bytes[4] == 0x0C && bytes[5] == 0x18 && bytes[6] == 0x4B && bytes[7] == 0x50 && bytes[8] == 0xAA);
    CHECK(ostale_endFrame(&s, why, sizeof(why)) == 0);
    CHECK(s.at == gN);

    ostale_init(&s, gRec, gN, 0);
    CHECK(ostale_endFrame(&s, why, sizeof(why)) == 0);
    why[0] = 0;
    CHECK(ostale_read(&s, 19, bytes, 4, why, sizeof(why)) == 1);
    CHECK(has(why, "floor sprite unset other mode (othermodeH, othermodeL) (STALE 19)"));

    for (i = 0; i < 9; i++) {
        bytes[i] = (unsigned char)(0x10 + i);
    }
    ostale_freePlay(19, bytes, 8);
    for (i = 0; i < 9; i++) {
        CHECK(bytes[i] == (unsigned char)(0x10 + i));
    }
    CHECK(strcmp(ostale_name(18), "an unknown site") == 0);
}

/* Site 20: gActorQuadAnchor (x, y, z) over the view pointers of model_allocActorQuadVtx, 6 bytes.
   Free play gives OSTALE_FREE_QUAD_ANCHOR (0, 0, 0). */
static void quadAnchorTests(void) {
    unsigned first[4] = {20, 6, 0x8027A1E0u, 0x00000000u};
    OracleStale s;
    unsigned char bytes[7];
    unsigned i;
    char why[256];

    gN = 0;
    state(0);
    rec(K_STALE, 3, 4, first);
    state(1);

    ostale_init(&s, gRec, gN, 0);
    CHECK(ostale_endFrame(&s, why, sizeof(why)) == 0);
    memset(bytes, 0xAA, sizeof(bytes));
    CHECK(ostale_read(&s, 20, bytes, 6, why, sizeof(why)) == 0);
    CHECK(bytes[0] == 0x80 && bytes[1] == 0x27 && bytes[2] == 0xA1 && bytes[3] == 0xE0);
    CHECK(bytes[4] == 0x00 && bytes[5] == 0x00 && bytes[6] == 0xAA);
    CHECK(ostale_endFrame(&s, why, sizeof(why)) == 0);
    CHECK(s.at == gN);

    ostale_init(&s, gRec, gN, 0);
    CHECK(ostale_endFrame(&s, why, sizeof(why)) == 0);
    why[0] = 0;
    CHECK(ostale_read(&s, 20, bytes, 4, why, sizeof(why)) == 1);
    CHECK(has(why, "actor quad anchor over the view pointers (gActorQuadAnchor) (STALE 20)"));

    /* Free play: ostale_freePlay keeps the caller's bytes (the anchor's own), and ostale_freeQuadAnchor gives the
       fixed value in the bytes that the N64's stores covered: x and y for 1 view, x, y and z for 2 or 3. */
    for (i = 0; i < 7; i++) {
        bytes[i] = (unsigned char)(0x10 + i);
    }
    ostale_freePlay(20, bytes, 6);
    for (i = 0; i < 7; i++) {
        CHECK(bytes[i] == (unsigned char)(0x10 + i));
    }
    ostale_freeQuadAnchor(bytes, 0);
    for (i = 0; i < 7; i++) {
        CHECK(bytes[i] == (unsigned char)(0x10 + i));
    }
    ostale_freeQuadAnchor(bytes, 1);
    for (i = 0; i < 4; i++) {
        CHECK(bytes[i] == (unsigned char)(OSTALE_FREE_QUAD_ANCHOR >> (40 - 8 * i)));
    }
    CHECK(bytes[4] == 0x14 && bytes[5] == 0x15 && bytes[6] == 0x16);
    for (unsigned views = 2; views <= 3; views++) {
        for (i = 0; i < 7; i++) {
            bytes[i] = (unsigned char)(0x10 + i);
        }
        ostale_freeQuadAnchor(bytes, views);
        for (i = 0; i < 6; i++) {
            CHECK(bytes[i] == (unsigned char)(OSTALE_FREE_QUAD_ANCHOR >> (40 - 8 * i)));
        }
        CHECK(bytes[6] == 0x16);
    }
    /* The flag only rises: a 3-player match (views 1 and 2 cover z), then a 2-player match (view 1), then the first
       placement. z must get the fixed value, because on the N64 it still holds the first match's pointer half. */
    {
        unsigned char flag = 0;
        CHECK(ostale_quadAnchorCover(flag, 1) == 1);
        flag = ostale_quadAnchorCover(flag, 1);
        flag = ostale_quadAnchorCover(flag, 2);
        CHECK(flag == 2);
        flag = ostale_quadAnchorCover(flag, 3);
        CHECK(flag == 2);
        flag = ostale_quadAnchorCover(flag, 1);
        CHECK(flag == 2);
        for (i = 0; i < 7; i++) {
            bytes[i] = (unsigned char)(0x10 + i);
        }
        ostale_freeQuadAnchor(bytes, flag);
        for (i = 0; i < 6; i++) {
            CHECK(bytes[i] == (unsigned char)(OSTALE_FREE_QUAD_ANCHOR >> (40 - 8 * i)));
        }
        CHECK(bytes[6] == 0x16);
    }
    CHECK(strcmp(ostale_name(22), "an unknown site") == 0);
}

/* Site 21: the unset soundHandle2 of effect_spawnActorBeam,
   2 bytes in N64 memory order. Free play gives 0. */
static void beamSoundTests(void) {
    unsigned first[3] = {21, 2, 0x00FF0000u};
    OracleStale s;
    unsigned char bytes[3];
    char why[256];

    gN = 0;
    state(0);
    rec(K_STALE, 3, 3, first);
    state(1);

    ostale_init(&s, gRec, gN, 0);
    CHECK(ostale_endFrame(&s, why, sizeof(why)) == 0);
    memset(bytes, 0xAA, sizeof(bytes));
    CHECK(ostale_read(&s, 21, bytes, 2, why, sizeof(why)) == 0);
    CHECK(bytes[0] == 0x00 && bytes[1] == 0xFF && bytes[2] == 0xAA);
    CHECK(ostale_endFrame(&s, why, sizeof(why)) == 0);
    CHECK(s.at == gN);

    ostale_init(&s, gRec, gN, 0);
    CHECK(ostale_endFrame(&s, why, sizeof(why)) == 0);
    why[0] = 0;
    CHECK(ostale_read(&s, 21, bytes, 4, why, sizeof(why)) == 1);
    CHECK(has(why, "actor beam unset sound handle (ext.soundHandle2) (STALE 21)"));

    memset(bytes, 0xAA, sizeof(bytes));
    ostale_freePlay(21, bytes, 2);
    CHECK(bytes[0] == 0 && bytes[1] == 0 && bytes[2] == 0xAA);
}

int main(void) {
    OracleValues v;
    char why[256];

    CHECK(ovalue_compared(1) && ovalue_compared(4) && ovalue_compared(10) && ovalue_compared(11));
    CHECK(ovalue_compared(12) && ovalue_compared(2) && ovalue_compared(3) && ovalue_compared(5));
    CHECK(!ovalue_compared(0) && !ovalue_compared(6));
    CHECK(!ovalue_compared(7) && !ovalue_compared(8) && !ovalue_compared(9) && !ovalue_compared(0x10));

    /* Equal reads pass, frame by frame. A read of a source that is not compared is ignored. */
    makeRecording();
    ovalue_init(&v, gRec, gN, 0);
    CHECK(ovalue_read(&v, 10, 0, why, sizeof(why)) == 0);
    CHECK(ovalue_read(&v, 7, 0, why, sizeof(why)) == 0);
    CHECK(ovalue_read(&v, 1, 0, why, sizeof(why)) == 0);
    CHECK(ovalue_endFrame(&v, why, sizeof(why)) == 0);
    CHECK(ovalue_read(&v, 10, 1, why, sizeof(why)) == 0);
    CHECK(ovalue_endFrame(&v, why, sizeof(why)) == 0);
    CHECK(v.frame == 2);

    /* Another value: the message names the frame, the read and both values. */
    ovalue_init(&v, gRec, gN, 0);
    CHECK(ovalue_read(&v, 10, 0, why, sizeof(why)) == 0);
    CHECK(ovalue_read(&v, 1, 0, why, sizeof(why)) == 0);
    CHECK(ovalue_endFrame(&v, why, sizeof(why)) == 0);
    why[0] = 0;
    CHECK(ovalue_read(&v, 10, 0, why, sizeof(why)) == 1);
    CHECK(has(why, "logic frame 1, read 1") && has(why, "audio_getSeqState (VALUE 10) = 0"));
    CHECK(has(why, "the recording reads audio_getSeqState (VALUE 10) = 1"));

    /* Another source at the same place. */
    ovalue_init(&v, gRec, gN, 0);
    why[0] = 0;
    CHECK(ovalue_read(&v, 1, 0, why, sizeof(why)) == 1);
    CHECK(has(why, "logic frame 0, read 1") && has(why, "mp3_getPlayState (VALUE 1)"));

    /* A missing read: the port ends frame 0 after one read, and the recording has two. */
    ovalue_init(&v, gRec, gN, 0);
    CHECK(ovalue_read(&v, 10, 0, why, sizeof(why)) == 0);
    why[0] = 0;
    CHECK(ovalue_endFrame(&v, why, sizeof(why)) == 1);
    CHECK(has(why, "logic frame 0 ends after 1 reads") && has(why, "mp3_getPlayState (VALUE 1) = 0"));

    /* An extra read in frame 0, though the recording's next read is in frame 1. */
    ovalue_init(&v, gRec, gN, 0);
    CHECK(ovalue_read(&v, 10, 0, why, sizeof(why)) == 0);
    CHECK(ovalue_read(&v, 1, 0, why, sizeof(why)) == 0);
    why[0] = 0;
    CHECK(ovalue_read(&v, 10, 1, why, sizeof(why)) == 1);
    CHECK(has(why, "logic frame 0, read 3") && has(why, "no more such reads in this frame"));

    /* An extra read after the last record. */
    ovalue_init(&v, gRec, gN, 0);
    CHECK(ovalue_read(&v, 10, 0, why, sizeof(why)) == 0);
    CHECK(ovalue_read(&v, 1, 0, why, sizeof(why)) == 0);
    CHECK(ovalue_endFrame(&v, why, sizeof(why)) == 0);
    CHECK(ovalue_read(&v, 10, 1, why, sizeof(why)) == 0);
    CHECK(ovalue_read(&v, 11, 5, why, sizeof(why)) == 1);
    CHECK(has(why, "audio_getChannelFade (VALUE 11) = 5"));

    /* A record that runs past the end of the file is not read. */
    gN = 0;
    value(10, 3);
    gN--;
    ovalue_init(&v, gRec, gN, 0);
    CHECK(v.at == gN && v.stateAt == gN);

    staleTests();
    ropeTests();
    cappedTests();
    panTests();
    dripTests();
    cameraProbeTests();
    swarmSoundTests();
    ropeSoundTests();
    bloodStripSoundTests();
    streamTimerTests();
    spawnTypeTests();
    pathAfterTests();
    seq34PanTests();
    billboardFractionTests();
    spawnFlagTests();
    wobbleFlagTests();
    floorModeTests();
    quadAnchorTests();
    beamSoundTests();

    if (gFailures != 0) {
        fprintf(stderr, "test_oraclevalue: %d failures\n", gFailures);
        return 1;
    }
    printf("test_oraclevalue: ok\n");
    return 0;
}
