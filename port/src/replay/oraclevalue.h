/*
 * The VALUE compare of the oracle (port/oracle/README.md, "VALUE records in the port"). It walks the main
 * thread's VALUE records of a recording, of the sources that the port compares, and checks each read of the
 * port against the next one. It has scalar types only, so a test links it without the game.
 */
#ifndef PORT_ORACLEVALUE_H
#define PORT_ORACLEVALUE_H

typedef struct OracleValues {
    const unsigned *words; /* the recording: header, type codes, records */
    unsigned count;        /* its number of words */
    unsigned at;           /* the next compared VALUE record of the main thread, or count */
    unsigned stateAt;      /* the next STATE record of the main thread, or count */
    unsigned frame;        /* the logic frame of the port: the STATE records that it wrote */
    unsigned read;         /* the compared reads of the port in this logic frame */
} OracleValues;

/* 1 when the port compares the VALUE records of this source, else 0. */
int ovalue_compared(unsigned source);
/* The name of a VALUE source, for messages. */
const char *ovalue_name(unsigned source);
/* Starts the walk at the first record (word `first`). */
void ovalue_init(OracleValues *v, const unsigned *words, unsigned count, unsigned first);
/* One read of the port on the main thread. Returns 0 when the read is the recording's next read of this
   logic frame, with the same source and value. Otherwise it writes the difference to why and returns 1. */
int ovalue_read(OracleValues *v, unsigned source, unsigned value, char *why, unsigned size);
/* The end of a logic frame (the port writes its STATE record). Returns 0 when the recording has no other
   compared read in this frame. Otherwise it writes the read that the port did not make to why and returns 1. */
int ovalue_endFrame(OracleValues *v, char *why, unsigned size);

/* The STALE records of a recording (port/oracle/README.md, "Stale stack values"): the bytes
   that the original read from a local that its code never writes. The port takes them at the same read, in order,
   in the same logic frame. */
typedef struct OracleStale {
    const unsigned *words; /* the recording */
    unsigned count;        /* its number of words */
    unsigned at;           /* the next STALE record of the main thread, or count */
    unsigned stateAt;      /* the next STATE record of the main thread, or count */
    unsigned frame;        /* the logic frame of the port */
    unsigned read;         /* the stale reads of the port in this logic frame */
} OracleStale;

/* The name of a stale-read site, for messages. */
const char *ostale_name(unsigned site);
/* The free-play value of site 2, the byte `slow` of camera_updateFocus while the player rides a rope.
   Only 0 against not 0 reaches the game: not 0 slows the camera. In the Cog Land recording the N64's byte is not 0
   in 7 of 10 rides and 1,355 of 1,638 reads; 0x18 is the byte of the most reads (oracle/README.md). */
#define OSTALE_FREE_ROPE_BYTE 0x18
/* The free-play value of site 3, the unset word cappedByCeiling of camera_easeHeight. Only 0 against not
   0 reaches the game: not 0 gives the height spring the gains 5 and 9. All 2,386 unset reads of the Windy to Barn Boys
   recording are not 0. 1 is TRUE, the value that the routine itself writes when the ceiling caps the height
   (oracle/README.md). */
#define OSTALE_FREE_CAPPED_WORD 1
/* The free-play value of site 5, the bytes subX, subZ and subY of the drip template of func_150B19E0, in
   N64 memory order. They are the fractions (1/256) of a new drop's x, z and y. The N64's bytes vary between spawns.
   0x449689 is the value of the most reads: 4 of the 107 reads of the Windy and Windy to Barn Boys recordings
   (oracle/README.md). */
#define OSTALE_FREE_DRIP_BYTES 0x449689
/* The free-play character_type (high byte) and drawtype (low byte) of site 6, the wall probe of camera_collide.
   Its inwater and noshove are 0. The 7 bytes 80 0C 00 00 00 00 00 are the value of the most reads:
   15,575 of the 48,897 reads of the seven campaign references. They take the wall code's usual path: the two
   heights are the height and half of it, and map set 3 is tested (oracle/README.md). */
#define OSTALE_FREE_PROBE_TYPES 0x800C
/* The free-play word of site 12, the type of actor_startSpawnCutscene when player_getSpawnPoint did not write it.
   The routine starts the spawn cutscene only for 0 or 1. 0x93 is the N64's word at both unset reads of
   the Cog recording and at 2 of the 4 of Club Solid (the others, and all 7 of hoverboard, have 0x3EB1B6CD), so no
   cutscene starts (oracle/README.md). */
#define OSTALE_FREE_SPAWN_TYPE 0x93
/* The free-play word of site 14, the pan of music_updateSeq34 when sound_getPanVolumeAt did not write it.
   0x0000000A is the N64's word at 72($sp) at all 1,065 first calls of segments 11 and 12, and at the one unset read
   (segment 11, frame 135,314). Its high bits are 0, so tuneStatus keeps no stray bits (oracle/README.md). */
#define OSTALE_FREE_SEQ34_PAN 0x0000000A
/* The free-play bytes of site 20, gActorQuadAnchor (x, y, z, big-endian s16) at the first model_placeActorQuadAnchor
   after model_allocActorQuadVtx with more than one view. The N64's bytes there are halves of the heap
   pointers that the routine stores past gActorQuadVtx[0], which no fixed value gives. Only the bytes that a store
   covers are stale: view 1's store (gScreenLayout 1 or more) covers x and y, and only view 2's (gScreenLayout 2 or
   more) covers z. View 3's lands on the file's padding at 0x800C3FCC. Free play gives 0 (the world origin) in the
   covered bytes and keeps the anchor's own bytes in the others (ostale_freeQuadAnchor). The ease branch then moves
   vertex 0 from there to its target, as the N64 moves it from the pointer halves. Strict replay takes all 6 bytes
   from the record.
   No reference reaches the read. One multiplayer recording arms the site once (STATE 1,421) and
   never places the quad, and no campaign reference has a layout above 0 (oracle/README.md). The protection is the
   stop: a recording with no site 20 record in the frame of a read makes ostale_read refuse it, and port_staleBytes
   then calls port_fatal. */
#define OSTALE_FREE_QUAD_ANCHOR 0x000000000000ull
/* The bytes of a site in free play, with no recording: 0, except the byte of site 2 (OSTALE_FREE_ROPE_BYTE), the
   word of site 3 (OSTALE_FREE_CAPPED_WORD, big-endian) and the bytes of site 5 (OSTALE_FREE_DRIP_BYTES). Site 4,
   the unset pan of mp3_startTrackAt, gets 0: the pan of a stream that starts out of range is then 0, as at all 3
   unset reads of the Barn to Cog Land recording, whose words are negative (oracle/README.md). Site 6 gets
   OSTALE_FREE_PROBE_TYPES in its first two bytes. Site 8, the unset sound field of a swarm actor (a heap field),
   gets 0: then swarm_updateFlight makes no sound_isPlaying call for the actor. Site 9, the unset sound
   handle of a rope (a heap field), gets 0: then rope_update makes no sound_isPlaying call at the rope's first creak.
   Site 10, the unset sound of a blood strip template, gets 0: then blood_destroyStrip and blood_freeStrip make no
   sound_stop call for the strip. Site 11, the unset soundTimer of a falling stream, gets 0: then the stream plays
   its first sound at its first update. Site 12, the unset type of actor_startSpawnCutscene, gets
   OSTALE_FREE_SPAWN_TYPE (big-endian). Site 13, the unset afterBestDist of sound_computePathPanVolume, gets 0: at the
   compare beforeBestDist > bestDist > 28,000, so beforeBestDist < 0 is false: the path sound takes the segment before
   (best--), as at 9,328 of the 9,353 unset reads of the hoverboard recording. Site 14, the unset pan of
   music_updateSeq34, gets OSTALE_FREE_SEQ34_PAN (big-endian). Site 15, the unset subX, subZ and subY of the billboard
   templates of particle_spawnFallingParticle and particle_spawnWakePuff, gets 0: the fractions only place the particle
   inside one unit, and 0 is a value that the N64 gives at both routines (4,359 of the 15,425 reads of the played
   recordings). Site 16, the unset spawnFlag of particle_updateActorEmitter, gets 0: the N64 byte before each routine
   call's first palette callback is 0 in cog, bronto and hoverboard, and in 124 of the 415 such reads of clubsolid.
   Site 17, the unset flags of the SteamWobble of particle_spawnAreaSprites and particle_spawnAreaLargeSprites, gets
   0: bit 0 clear keeps the size wobble, as in 769 of the 963 reads of the recordings (the small sprites' 0x62
   among them). Site 19, the unset othermodeH and othermodeL of particle_drawFloorSprite, keeps the caller's 8 bytes:
   the edit fills them with the pair that the routine's switch writes for the sprite's cycle type, because the N64's
   words follow the cycle (cycle 1 at 29,958 reads, cycle 3 at 5,729, each the switch pair of its
   cycle). There is no site 18: the fade sprite cycleType is a constant edit of 0 (as for site 7).
   Site 20, gActorQuadAnchor over the view pointers of model_allocActorQuadVtx, keeps the caller's 6 bytes (the
   anchor's own): port_staleBytes then gives OSTALE_FREE_QUAD_ANCHOR in the bytes that the N64's stores covered
   (ostale_freeQuadAnchor). Site 21, the unset soundHandle2 of effect_spawnActorBeam,
   gets 0: then effect_releaseActorBeam makes no second sound_stop call for the beam.
   */
void ostale_freePlay(unsigned site, unsigned char *bytes, unsigned size);
/* Site 20 in free play: OSTALE_FREE_QUAD_ANCHOR in the bytes that the N64's stores covered (x and y for 1 view, and z
   too for 2 or more), the caller's bytes in the others. */
void ostale_freeQuadAnchor(unsigned char bytes[6], unsigned views);
/* Site 20: the raised flag after a store of view `view` (1, or 2 for views 2 and 3). The flag never falls. */
unsigned char ostale_quadAnchorCover(unsigned char flag, unsigned view);
/* Starts the walk at the first record (word `first`). */
void ostale_init(OracleStale *s, const unsigned *words, unsigned count, unsigned first);
/* One stale read of the port. Returns 0 when the recording's next STALE record is in this logic frame and has the
   same site and size: then it copies the recorded bytes to bytes. Otherwise it writes the difference to why and
   returns 1. */
int ostale_read(OracleStale *s, unsigned site, unsigned char *bytes, unsigned size, char *why, unsigned whySize);
/* The end of a logic frame. Returns 0 when the recording has no other STALE record in this frame. Otherwise it
   writes the read that the port did not make to why and returns 1. */
int ostale_endFrame(OracleStale *s, char *why, unsigned size);

#endif
