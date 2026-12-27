/*
 * The VALUE compare of the oracle (port/oracle/README.md, "VALUE records in the port"). port/src/replay/oracle.c
 * calls it at each read that the port compares and at each STATE record that it writes.
 */
#include "oraclevalue.h"
#include "port/host.h"

#define MAIN_THREAD 3
enum { K_STATE = 6, K_VALUE = 7, K_STALE = 11 };

/* The sources of port/oracle/orc.py (SOURCES) that are results of game code that the port runs. A link wrap sees
   each read of 1, 4, 10, 11 and 12, and port edits in dynamicsound.c each read of 2, 3 and 5. */
int ovalue_compared(unsigned source) {
    return (source >= 1 && source <= 5) || source == 10 || source == 11 || source == 12;
}

const char *ovalue_name(unsigned source) {
    switch (source) {
        case 1: return "mp3_getPlayState";
        case 2: return "sound_isPlaying";
        case 3: return "sound_isLooping";
        case 4: return "sound_isSoundPlaying";
        case 5: return "sound_startVoice";
        case 6: return "osEepromProbe";
        case 7: return "the EEPROM timer poll";
        case 10: return "audio_getSeqState";
        case 11: return "audio_getChannelFade";
        case 12: return "func_10008B2C (the tempo)";
        default: return "an unknown source";
    }
}

/* The word index of the next main-thread record at or after `at` that is a STATE record (state != 0) or a
   compared VALUE record (state == 0), or v->count when there is none. */
static unsigned next(const OracleValues *v, unsigned at, int state) {
    while (at < v->count) {
        unsigned h = v->words[at], kind = h & 0xFF, words = (h >> 8) & 0xFFFF;
        if (h >> 24 == MAIN_THREAD && at + words < v->count) {
            if (state && kind == K_STATE) {
                return at;
            }
            if (!state && kind == K_VALUE && words == 2 && ovalue_compared(v->words[at + 1])) {
                return at;
            }
        }
        at += 1 + words;
    }
    return v->count;
}

static unsigned after(const OracleValues *v, unsigned at) {
    return at + 1 + ((v->words[at] >> 8) & 0xFFFF);
}

void ovalue_init(OracleValues *v, const unsigned *words, unsigned count, unsigned first) {
    v->words = words;
    v->count = count;
    v->at = next(v, first, 0);
    v->stateAt = next(v, first, 1);
    v->frame = 0;
    v->read = 0;
}

int ovalue_read(OracleValues *v, unsigned source, unsigned value, char *why, unsigned size) {
    unsigned rs, rv;
    if (!ovalue_compared(source)) {
        return 0;
    }
    if (v->at == v->count || v->at > v->stateAt) {
        port_format(why, size,
                    "oracle: logic frame %u, read %u: the port reads %s (VALUE %u) = %d, and the recording has no"
                    " more such reads in this frame",
                    v->frame, v->read + 1, ovalue_name(source), source, (int)value);
        return 1;
    }
    rs = v->words[v->at + 1];
    rv = v->words[v->at + 2];
    if (rs != source || rv != value) {
        port_format(why, size,
                    "oracle: logic frame %u, read %u: the port reads %s (VALUE %u) = %d, the recording reads %s"
                    " (VALUE %u) = %d",
                    v->frame, v->read + 1, ovalue_name(source), source, (int)value, ovalue_name(rs), rs, (int)rv);
        return 1;
    }
    v->at = next(v, after(v, v->at), 0);
    v->read++;
    return 0;
}

int ovalue_endFrame(OracleValues *v, char *why, unsigned size) {
    if (v->at < v->stateAt) {
        port_format(why, size,
                    "oracle: logic frame %u ends after %u reads, and the recording has one more: %s (VALUE %u) = %d",
                    v->frame, v->read, ovalue_name(v->words[v->at + 1]), v->words[v->at + 1],
                    (int)v->words[v->at + 2]);
        return 1;
    }
    if (v->stateAt < v->count) {
        v->stateAt = next(v, after(v, v->stateAt), 1);
    }
    v->frame++;
    v->read = 0;
    return 0;
}

/* The sites of port/oracle/orc.py (STALE_SITES). */
const char *ostale_name(unsigned site) {
    switch (site) {
        case 1: return "swarm_createSwarm template (steer, subX, subZ, subY)";
        case 2: return "camera_updateFocus rope byte (slow)";
        case 3: return "camera_easeHeight unset cappedByCeiling";
        case 4: return "mp3_startTrackAt unset pan";
        case 5: return "func_150B19E0 drip template (subX, subZ, subY)";
        case 6: return "camera_collide wall probe (character_type, drawtype, inwater, noshove)";
        case 8: return "swarm actor unset sound (heap)";
        case 9: return "rope unset soundHandle (heap)";
        case 10: return "blood strip template unset sound (desc.sound)";
        case 11: return "falling stream unset soundTimer (state.soundTimer)";
        case 12: return "spawn cutscene unset type (actor_startSpawnCutscene)";
        case 13: return "path sound unset afterBestDist (sound_computePathPanVolume)";
        case 14: return "music_updateSeq34 unset pan";
        case 15: return "billboard template unset fractions (subX, subZ, subY)";
        case 16: return "actor emitter unset spawnFlag (particle_updateActorEmitter)";
        case 17: return "area sprite unset wobble flags (SteamWobble.flags)";
        case 19: return "floor sprite unset other mode (othermodeH, othermodeL)";
        case 20: return "actor quad anchor over the view pointers (gActorQuadAnchor)";
        case 21: return "actor beam unset sound handle (ext.soundHandle2)";
        default: return "an unknown site";
    }
}

/* Site 20: the flag of gActorQuadAnchor after a store of view `view` past gActorQuadVtx. View 1 covers x and y (1), and
   views 2 and 3 cover z too (2). The flag only rises: a store of fewer views does not uncover a byte that an earlier
   store covered, because on the N64 the byte keeps the pointer half until the read. */
unsigned char ostale_quadAnchorCover(unsigned char flag, unsigned view) {
    unsigned cover = view >= 2 ? 2 : view;
    return cover > flag ? (unsigned char)cover : flag;
}

/* Site 20 in free play: OSTALE_FREE_QUAD_ANCHOR in the bytes that the N64's stores covered (x and y for flag 1, and z
   too for flag 2), the caller's bytes (the anchor's own) in the others. */
void ostale_freeQuadAnchor(unsigned char bytes[6], unsigned views) {
    unsigned i;
    unsigned covered = views >= 2 ? 6 : views == 1 ? 4 : 0;
    for (i = 0; i < covered; i++) {
        bytes[i] = (unsigned char)(OSTALE_FREE_QUAD_ANCHOR >> (40 - 8 * i));
    }
}

/* The free-play bytes of each site (port/oracle/README.md, "Stale stack values", the table of sites). */
void ostale_freePlay(unsigned site, unsigned char *bytes, unsigned size) {
    unsigned i;
    if (site == 19 || site == 20) {
        return; /* the caller's bytes: the switch pair of the floor sprite's cycle (19), the anchor's own (20) */
    }
    for (i = 0; i < size; i++) {
        bytes[i] = 0;
    }
    if (site == 2 && size == 1) {
        bytes[0] = OSTALE_FREE_ROPE_BYTE;
    }
    if (site == 3 && size == 4) {
        for (i = 0; i < 4; i++) {
            bytes[i] = (unsigned char)((unsigned)OSTALE_FREE_CAPPED_WORD >> (24 - 8 * i)); /* N64 memory order */
        }
    }
    if (site == 6 && size == 7) {
        bytes[0] = (unsigned char)(OSTALE_FREE_PROBE_TYPES >> 8); /* character_type */
        bytes[1] = (unsigned char)(OSTALE_FREE_PROBE_TYPES & 0xFF); /* drawtype; inwater and noshove stay 0 */
    }
    if (site == 5 && size == 3) {
        for (i = 0; i < 3; i++) {
            bytes[i] = (unsigned char)((unsigned)OSTALE_FREE_DRIP_BYTES >> (16 - 8 * i)); /* N64 memory order */
        }
    }
    if (site == 12 && size == 4) {
        for (i = 0; i < 4; i++) {
            bytes[i] = (unsigned char)((unsigned)OSTALE_FREE_SPAWN_TYPE >> (24 - 8 * i)); /* N64 memory order */
        }
    }
    if (site == 14 && size == 4) {
        for (i = 0; i < 4; i++) {
            bytes[i] = (unsigned char)((unsigned)OSTALE_FREE_SEQ34_PAN >> (24 - 8 * i)); /* N64 memory order */
        }
    }
}

/* The word index of the next main-thread record at or after `at` that is a STATE record (state != 0) or a
   well-formed STALE record (state == 0), or s->count when there is none. */
static unsigned staleNext(const OracleStale *s, unsigned at, int state) {
    while (at < s->count) {
        unsigned h = s->words[at], kind = h & 0xFF, words = (h >> 8) & 0xFFFF;
        if (h >> 24 == MAIN_THREAD && at + words < s->count) {
            if (state && kind == K_STATE) {
                return at;
            }
            if (!state && kind == K_STALE && words >= 2 && words == 2 + (s->words[at + 2] + 3) / 4) {
                return at;
            }
        }
        at += 1 + words;
    }
    return s->count;
}

void ostale_init(OracleStale *s, const unsigned *words, unsigned count, unsigned first) {
    s->words = words;
    s->count = count;
    s->at = staleNext(s, first, 0);
    s->stateAt = staleNext(s, first, 1);
    s->frame = 0;
    s->read = 0;
}

int ostale_read(OracleStale *s, unsigned site, unsigned char *bytes, unsigned size, char *why, unsigned whySize) {
    unsigned rsite, rsize, i;
    if (s->at == s->count || s->at > s->stateAt) {
        port_format(why, whySize,
                    "oracle: logic frame %u, stale read %u: the port reads %u bytes of %s (STALE %u), and the "
                    "recording has no more such reads in this frame",
                    s->frame, s->read + 1, size, ostale_name(site), site);
        return 1;
    }
    rsite = s->words[s->at + 1];
    rsize = s->words[s->at + 2];
    if (rsite != site || rsize != size) {
        port_format(why, whySize,
                    "oracle: logic frame %u, stale read %u: the port reads %u bytes of %s (STALE %u), the "
                    "recording %u bytes of %s (STALE %u)",
                    s->frame, s->read + 1, size, ostale_name(site), site, rsize, ostale_name(rsite), rsite);
        return 1;
    }
    for (i = 0; i < size; i++) {
        bytes[i] = (unsigned char)(s->words[s->at + 3 + i / 4] >> (24 - 8 * (i % 4)));
    }
    s->at = staleNext(s, s->at + 1 + ((s->words[s->at] >> 8) & 0xFFFF), 0);
    s->read++;
    return 0;
}

int ostale_endFrame(OracleStale *s, char *why, unsigned size) {
    if (s->at < s->stateAt) {
        port_format(why, size,
                    "oracle: logic frame %u ends after %u stale reads, and the recording has one more: %s (STALE %u)",
                    s->frame, s->read, ostale_name(s->words[s->at + 1]), s->words[s->at + 1]);
        return 1;
    }
    if (s->stateAt < s->count) {
        s->stateAt = staleNext(s, s->stateAt + 1 + ((s->words[s->stateAt] >> 8) & 0xFFFF), 1);
    }
    s->frame++;
    s->read = 0;
    return 0;
}
