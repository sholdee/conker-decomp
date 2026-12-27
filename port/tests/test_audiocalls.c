/*
 * Tests of the walk of the measured audio calls (port/src/replay/audiocalls.c) on records made here. The calls of a
 * recording pass in order. A sequencer call that the recording does not have, a call in another order and a
 * recorded call that the port does not make each stop with the names of the calls. So do a sound_stop call that
 * the recording does not have (an extra call) and a recorded sound_stop that the port passes over (a missing call).
 * The later kinds (ACP4 to ACP6) are checked in the same way.
 */
#include "../src/replay/audiocalls.h"

#include <stdio.h>
#include <string.h>

static int gFailures;
#define CHECK(c) ((c) ? (void)0 : (void)(fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #c), gFailures++))

enum { PAUSE = 21, VOLUME = 19, PLAY = 1 };

static int has(const char *text, const char *part) {
    return strstr(text, part) != NULL;
}

int main(void) {
    char why[160];
    const AudioCall *call;
    AudioCalls c;
    /* Frame 7: the game pauses the music (volume, then pause, on player 0); frame 9: it plays again. */
    const AudioCall calls[] = {
        {CALL_PLAY_SOUND, 7, 0x6F, 10},
        {CALL_SEQUENCER, 7, VOLUME << 8 | 0, 11},
        {CALL_SEQUENCER, 7, PAUSE << 8 | 0, 11},
        {DISPATCH_PREFIX, 7, 0, 12},
        {CALL_SEQUENCER, 9, PLAY << 8 | 1, 14},
    };
    const unsigned n = sizeof(calls) / sizeof(calls[0]);

    CHECK(strcmp(acall_sequencerName(PAUSE), "audio_pauseSeq") == 0);
    CHECK(strcmp(acall_sequencerName(PLAY), "audio_playSeqIfStopped") == 0);
    CHECK(acall_sequencerName(0) == NULL && acall_sequencerName(SEQ_CALL_COUNT + 1) == NULL);

    /* The recorded order passes, and each call gives its dispatch. */
    CHECK(acall_init(&c, ACALL_MAGIC2, calls, n, 10, 14, why, sizeof(why)) == 0 && c.sequencer);
    /* A peek gives the next record and does not take it (sound_startVoice, VALUE 5, port/src/replay/oracle.c). */
    CHECK(acall_peek(&c) == &calls[0] && acall_peek(&c) == &calls[0] && c.next == 0);
    CHECK(acall_take(&c, CALL_PLAY_SOUND, 7, 0x6F, &call, why, sizeof(why)) == 0 && call->dispatch == 10);
    CHECK(acall_peek(&c) == &calls[1]);
    CHECK(acall_take(&c, CALL_SEQUENCER, 7, VOLUME << 8, &call, why, sizeof(why)) == 0 && call->dispatch == 11);
    CHECK(acall_take(&c, CALL_SEQUENCER, 7, PAUSE << 8, &call, why, sizeof(why)) == 0);
    CHECK(acall_endFrame(&c, 7, why, sizeof(why)) == 0);
    c.next++; /* the frame's dispatch prefix */
    CHECK(acall_endFrame(&c, 8, why, sizeof(why)) == 0);
    CHECK(acall_take(&c, CALL_SEQUENCER, 9, PLAY << 8 | 1, &call, why, sizeof(why)) == 0 && call->dispatch == 14);
    CHECK(acall_endFrame(&c, 9, why, sizeof(why)) == 0 && c.next == n);
    CHECK(acall_peek(&c) == NULL);

    /* Reordered: the port pauses before it sets the volume. */
    acall_init(&c, ACALL_MAGIC2, calls, n, 10, 14, why, sizeof(why));
    CHECK(acall_take(&c, CALL_PLAY_SOUND, 7, 0x6F, &call, why, sizeof(why)) == 0);
    CHECK(acall_take(&c, CALL_SEQUENCER, 7, PAUSE << 8, &call, why, sizeof(why)) == 1);
    CHECK(has(why, "expected audio_setSeqVolume (player 0) in frame 7, got audio_pauseSeq (player 0) in frame 7"));

    /* Missing record: the port makes a sequencer call that the recording does not have. */
    acall_init(&c, ACALL_MAGIC2, calls, n, 10, 14, why, sizeof(why));
    c.next = n;
    CHECK(acall_take(&c, CALL_SEQUENCER, 9, 20 << 8 | 2, &call, why, sizeof(why)) == 1);
    CHECK(has(why, "extra call audio_stopSeq (player 2) in frame 9"));

    /* Missing call: frame 7 ends before the port pauses the music. */
    acall_init(&c, ACALL_MAGIC2, calls, n, 10, 14, why, sizeof(why));
    acall_take(&c, CALL_PLAY_SOUND, 7, 0x6F, &call, why, sizeof(why));
    acall_take(&c, CALL_SEQUENCER, 7, VOLUME << 8, &call, why, sizeof(why));
    CHECK(acall_endFrame(&c, 7, why, sizeof(why)) == 1);
    CHECK(has(why, "frame 7 ended before audio_pauseSeq (player 0) of frame 7"));

    /* The other kinds keep their message. */
    acall_init(&c, ACALL_MAGIC2, calls, n, 10, 14, why, sizeof(why));
    CHECK(acall_take(&c, CALL_PLAY_SOUND, 7, 0x70, &call, why, sizeof(why)) == 1);
    CHECK(has(why, "expected kind 3 arg 111 in frame 7, got kind 3 arg 112 in frame 7"));

    /* An ACP1 file has no sequencer records, and a sequencer record or an unknown call is invalid. */
    CHECK(acall_init(&c, ACALL_MAGIC1, calls, n, 10, 14, why, sizeof(why)) == 1 && has(why, "invalid record 1"));
    CHECK(acall_init(&c, ACALL_MAGIC1, calls, 1, 10, 14, why, sizeof(why)) == 0 && !c.sequencer);
    {
        const AudioCall unknown[] = {{CALL_SEQUENCER, 1, (SEQ_CALL_COUNT + 1) << 8, 1}};
        CHECK(acall_init(&c, ACALL_MAGIC2, unknown, 1, 10, 14, why, sizeof(why)) == 1);
    }
    CHECK(acall_init(&c, 0x37504341, calls, n, 10, 14, why, sizeof(why)) == 1 && has(why, "unknown file version"));
    CHECK(acall_init(&c, ACALL_MAGIC2, calls, n, 10, 14, why, sizeof(why)) == 0 && !c.soundStop);

    /* ACP3: sound_stop calls. Frame 7 stops voice 0x0374, then plays a sound; frame 8 stops 0x0011. */
    {
        const AudioCall stops[] = {
            {CALL_SOUND_STOP, 7, 0x0374, 10},
            {CALL_PLAY_SOUND, 7, 0x6F, 10},
            {DISPATCH_PREFIX, 7, 0, 11},
            {CALL_SOUND_STOP, 8, 0x0011, 12},
        };
        const unsigned m = sizeof(stops) / sizeof(stops[0]);
        const AudioCall bad[] = {{CALL_SOUND_STOP, 7, 0x10000, 10}};
        /* An ACP2 file has no sound_stop records, and a handle has 16 bits. */
        CHECK(acall_init(&c, ACALL_MAGIC2, stops, m, 10, 14, why, sizeof(why)) == 1 && has(why, "invalid record 0"));
        CHECK(acall_init(&c, ACALL_MAGIC3, bad, 1, 10, 14, why, sizeof(why)) == 1);
        /* The recorded calls pass, and each gives its dispatch. */
        CHECK(acall_init(&c, ACALL_MAGIC3, stops, m, 10, 14, why, sizeof(why)) == 0 && c.soundStop && c.sequencer);
        CHECK(acall_take(&c, CALL_SOUND_STOP, 7, 0x0374, &call, why, sizeof(why)) == 0 && call->dispatch == 10);
        CHECK(acall_take(&c, CALL_PLAY_SOUND, 7, 0x6F, &call, why, sizeof(why)) == 0);
        CHECK(acall_endFrame(&c, 7, why, sizeof(why)) == 0);
        c.next++; /* the frame's dispatch prefix */
        CHECK(acall_take(&c, CALL_SOUND_STOP, 8, 0x0011, &call, why, sizeof(why)) == 0 && call->dispatch == 12);
        CHECK(acall_endFrame(&c, 8, why, sizeof(why)) == 0 && c.next == m);

        /* Extra call: a sound_stop with a handle that no record of the frame has (the blood-strip case). */
        acall_init(&c, ACALL_MAGIC3, stops, m, 10, 14, why, sizeof(why));
        CHECK(acall_take(&c, CALL_SOUND_STOP, 7, 0x932A, &call, why, sizeof(why)) == 1);
        CHECK(has(why, "extra call sound_stop (handle 0x932a) in frame 7 (the next record is sound_stop (handle "
                       "0x0374) in frame 7)"));
        /* in a frame with no record, and after the last record */
        acall_init(&c, ACALL_MAGIC3, stops, m, 10, 14, why, sizeof(why));
        c.next = 3;
        CHECK(acall_take(&c, CALL_SOUND_STOP, 8, 0x4FF4, &call, why, sizeof(why)) == 1);
        CHECK(has(why, "extra call sound_stop (handle 0x4ff4) in frame 8"));
        c.next = m;
        CHECK(acall_take(&c, CALL_SOUND_STOP, 9, 0x10B4, &call, why, sizeof(why)) == 1);
        CHECK(has(why, "extra call sound_stop (handle 0x10b4) in frame 9"));

        /* Missing call: the port plays the sound and does not stop 0x0374 first. */
        acall_init(&c, ACALL_MAGIC3, stops, m, 10, 14, why, sizeof(why));
        CHECK(acall_take(&c, CALL_PLAY_SOUND, 7, 0x6F, &call, why, sizeof(why)) == 1);
        CHECK(has(why, "missing call sound_stop (handle 0x0374) in frame 7 (the port made kind 3 arg 111 first)"));
        /* or frame 8 ends before its stop */
        acall_init(&c, ACALL_MAGIC3, stops, m, 10, 14, why, sizeof(why));
        c.next = 3;
        CHECK(acall_endFrame(&c, 8, why, sizeof(why)) == 1);
        CHECK(has(why, "missing call: frame 8 ended before sound_stop (handle 0x0011) of frame 8"));
    }
    /* ACP4: the stores of gReleaseRawBanksPending. Frame 7 stores the flag, then plays a sound. */
    {
        const AudioCall stores[] = {
            {CALL_SOUND_STOP, 7, 0x0374, 10},
            {CALL_RELEASE_BANKS, 7, 0, 11},
            {CALL_PLAY_SOUND, 7, 0x6F, 11},
            {CALL_RELEASE_BANKS, 8, 0, 13},
        };
        const unsigned m = sizeof(stores) / sizeof(stores[0]);
        const AudioCall bad[] = {{CALL_RELEASE_BANKS, 7, 1, 10}};
        /* An ACP3 file has no store records, and a store's argument is 0. */
        CHECK(acall_init(&c, ACALL_MAGIC3, stores, m, 10, 14, why, sizeof(why)) == 1 && has(why, "invalid record 1"));
        CHECK(acall_init(&c, ACALL_MAGIC4, bad, 1, 10, 14, why, sizeof(why)) == 1);
        CHECK(acall_init(&c, ACALL_MAGIC3, stores, 1, 10, 14, why, sizeof(why)) == 0 && !c.releaseBanks);
        /* The recorded calls pass, and each gives its dispatch. */
        CHECK(acall_init(&c, ACALL_MAGIC4, stores, m, 10, 14, why, sizeof(why)) == 0 && c.releaseBanks &&
              c.soundStop && c.sequencer);
        CHECK(acall_take(&c, CALL_SOUND_STOP, 7, 0x0374, &call, why, sizeof(why)) == 0);
        CHECK(acall_take(&c, CALL_RELEASE_BANKS, 7, 0, &call, why, sizeof(why)) == 0 && call->dispatch == 11);
        CHECK(acall_take(&c, CALL_PLAY_SOUND, 7, 0x6F, &call, why, sizeof(why)) == 0);
        CHECK(acall_take(&c, CALL_RELEASE_BANKS, 8, 0, &call, why, sizeof(why)) == 0 && call->dispatch == 13);
        CHECK(acall_endFrame(&c, 8, why, sizeof(why)) == 0 && c.next == m);

        /* Extra call: a store in a frame whose records have none left. */
        acall_init(&c, ACALL_MAGIC4, stores, m, 10, 14, why, sizeof(why));
        c.next = 2;
        CHECK(acall_take(&c, CALL_RELEASE_BANKS, 7, 0, &call, why, sizeof(why)) == 1);
        CHECK(has(why, "extra call the bank release of game_loadLevel in frame 7 (the next record is kind 3 arg 111 "
                       "in frame 7)"));
        /* Missing call: the port plays the sound before the store. */
        acall_init(&c, ACALL_MAGIC4, stores, m, 10, 14, why, sizeof(why));
        c.next = 1;
        CHECK(acall_take(&c, CALL_PLAY_SOUND, 7, 0x6F, &call, why, sizeof(why)) == 1);
        CHECK(has(why, "missing call the bank release of game_loadLevel in frame 7 (the port made kind 3 arg 111 "
                       "first)"));
        /* or frame 8 ends before its store */
        acall_init(&c, ACALL_MAGIC4, stores, m, 10, 14, why, sizeof(why));
        c.next = 3;
        CHECK(acall_endFrame(&c, 8, why, sizeof(why)) == 1);
        CHECK(has(why, "missing call: frame 8 ended before the bank release of game_loadLevel of frame 8"));
    }
    /* ACP5: the masked sections of the sound player. Frame 7 plays sound 0x6F: its allocation runs
       before dispatch 11 and its post after it, as in frame 32,507 of a recording. */
    {
        const AudioCall queue[] = {
            {CALL_PLAY_SOUND, 7, 0x6F, 10},
            {CALL_SOUND_ALLOC, 7, 0x6E, 10},
            {CALL_SOUND_POST, 7, 0x4000, 11},
            {CALL_SOUND_POST, 8, 0x8, 12},
        };
        const unsigned m = sizeof(queue) / sizeof(queue[0]);
        const AudioCall bad[] = {{CALL_SOUND_POST, 7, 0x10000, 10}};
        /* An ACP4 file has no such records, and an argument has 16 bits. */
        CHECK(acall_init(&c, ACALL_MAGIC4, queue, m, 10, 14, why, sizeof(why)) == 1 && has(why, "invalid record 1"));
        CHECK(acall_init(&c, ACALL_MAGIC5, bad, 1, 10, 14, why, sizeof(why)) == 1);
        CHECK(acall_init(&c, ACALL_MAGIC4, queue, 1, 10, 14, why, sizeof(why)) == 0 && !c.soundQueue);
        /* The recorded calls pass, and each gives its dispatch. */
        CHECK(acall_init(&c, ACALL_MAGIC5, queue, m, 10, 14, why, sizeof(why)) == 0 && c.soundQueue &&
              c.releaseBanks && c.soundStop && c.sequencer);
        CHECK(acall_take(&c, CALL_PLAY_SOUND, 7, 0x6F, &call, why, sizeof(why)) == 0 && call->dispatch == 10);
        CHECK(acall_take(&c, CALL_SOUND_ALLOC, 7, 0x6E, &call, why, sizeof(why)) == 0 && call->dispatch == 10);
        CHECK(acall_take(&c, CALL_SOUND_POST, 7, 0x4000, &call, why, sizeof(why)) == 0 && call->dispatch == 11);
        CHECK(acall_take(&c, CALL_SOUND_POST, 8, 0x8, &call, why, sizeof(why)) == 0 && call->dispatch == 12);
        CHECK(acall_endFrame(&c, 8, why, sizeof(why)) == 0 && c.next == m);

        /* Extra call: a post in a frame whose records have none left. */
        acall_init(&c, ACALL_MAGIC5, queue, m, 10, 14, why, sizeof(why));
        c.next = 3;
        CHECK(acall_take(&c, CALL_SOUND_POST, 7, 0x400, &call, why, sizeof(why)) == 1);
        CHECK(has(why, "extra call the sound player post of event 0x400 in frame 7 (the next record is the sound "
                       "player post of event 0x8 in frame 8)"));
        /* Missing call: the port posts before the allocation (another order). */
        acall_init(&c, ACALL_MAGIC5, queue, m, 10, 14, why, sizeof(why));
        c.next = 1;
        CHECK(acall_take(&c, CALL_SOUND_POST, 7, 0x4000, &call, why, sizeof(why)) == 1);
        CHECK(has(why, "missing call audio_allocSoundState (sound 0x6e) in frame 7 (the port made the sound player "
                       "post of event 0x4000 first)"));
        /* or frame 8 ends before its post */
        acall_init(&c, ACALL_MAGIC5, queue, m, 10, 14, why, sizeof(why));
        c.next = 3;
        CHECK(acall_endFrame(&c, 8, why, sizeof(why)) == 1);
        CHECK(has(why, "missing call: frame 8 ended before the sound player post of event 0x8 of frame 8"));
    }
    /* ACP5 loops: audio_stopSoundsWithFlags (1) and audio_setSoundGroupVolume (2) are named by their arguments. */
    {
        const AudioCall loops[] = {
            {CALL_SOUND_LOOP, 7, 1u << 24 | 3, 10},
            {CALL_SOUND_LOOP, 7, 2u << 24 | 1u << 16 | 0x59D8, 10},
        };
        const AudioCall badFlags[] = {{CALL_SOUND_LOOP, 7, 1u << 24 | 0x103, 10}};
        const AudioCall badNumber[] = {{CALL_SOUND_LOOP, 7, 3u << 24, 10}};
        CHECK(acall_init(&c, ACALL_MAGIC5, badFlags, 1, 10, 14, why, sizeof(why)) == 1);
        CHECK(acall_init(&c, ACALL_MAGIC5, badNumber, 1, 10, 14, why, sizeof(why)) == 1);
        CHECK(acall_init(&c, ACALL_MAGIC5, loops, 2, 10, 14, why, sizeof(why)) == 0);
        CHECK(acall_take(&c, CALL_SOUND_LOOP, 7, 2u << 24 | 1u << 16 | 0x59D8, &call, why, sizeof(why)) == 1);
        CHECK(has(why, "missing call audio_stopSoundsWithFlags (flags 0x3) in frame 7 (the port made "
                       "audio_setSoundGroupVolume (group 1, volume 0x59d8) first)"));
    }
    /* ACP6: the returns of 1 from sound_isPlaying, as in a recording of segment 14. Frame 7 reads voice
       0x0374 as playing, and a dispatch ends before the read returns to the game, as in seg14 frame 33,861. */
    {
        const AudioCall reads[] = {
            {CALL_IS_PLAYING, 7, 0x0374, 10},
            {CALL_IS_PLAYING, 7, 0x0374, 11},
            {CALL_SOUND_POST, 7, 0x4, 11},
            {CALL_IS_PLAYING, 8, 0x0011, 12},
        };
        const unsigned m = sizeof(reads) / sizeof(reads[0]);
        const AudioCall bad[] = {{CALL_IS_PLAYING, 7, 0x10000, 10}};
        /* An ACP5 file has no such records, and a handle has 16 bits. An ACP5 file sets no isPlaying. */
        CHECK(acall_init(&c, ACALL_MAGIC5, reads, m, 10, 14, why, sizeof(why)) == 1 && has(why, "invalid record 0"));
        CHECK(acall_init(&c, ACALL_MAGIC6, bad, 1, 10, 14, why, sizeof(why)) == 1);
        CHECK(acall_init(&c, ACALL_MAGIC5, &reads[2], 1, 10, 14, why, sizeof(why)) == 0 && !c.isPlaying &&
              c.soundQueue);
        /* The recorded calls pass, and each gives its dispatch. */
        CHECK(acall_init(&c, ACALL_MAGIC6, reads, m, 10, 14, why, sizeof(why)) == 0 && c.isPlaying &&
              c.soundQueue && c.releaseBanks && c.soundStop && c.sequencer);
        CHECK(acall_take(&c, CALL_IS_PLAYING, 7, 0x0374, &call, why, sizeof(why)) == 0 && call->dispatch == 10);
        CHECK(acall_take(&c, CALL_IS_PLAYING, 7, 0x0374, &call, why, sizeof(why)) == 0 && call->dispatch == 11);
        CHECK(acall_take(&c, CALL_SOUND_POST, 7, 0x4, &call, why, sizeof(why)) == 0 && call->dispatch == 11);
        CHECK(acall_take(&c, CALL_IS_PLAYING, 8, 0x0011, &call, why, sizeof(why)) == 0 && call->dispatch == 12);
        CHECK(acall_endFrame(&c, 8, why, sizeof(why)) == 0 && c.next == m);

        /* Extra call: a return of 1 with a handle that no record of the frame has. */
        acall_init(&c, ACALL_MAGIC6, reads, m, 10, 14, why, sizeof(why));
        CHECK(acall_take(&c, CALL_IS_PLAYING, 7, 0x0375, &call, why, sizeof(why)) == 1);
        CHECK(has(why, "extra call sound_isPlaying (handle 0x0375) returning 1 in frame 7 (the next record is "
                       "sound_isPlaying (handle 0x0374) returning 1 in frame 7)"));
        /* Missing call: the port posts before its second read of 1. */
        acall_init(&c, ACALL_MAGIC6, reads, m, 10, 14, why, sizeof(why));
        c.next = 1;
        CHECK(acall_take(&c, CALL_SOUND_POST, 7, 0x4, &call, why, sizeof(why)) == 1);
        CHECK(has(why, "missing call sound_isPlaying (handle 0x0374) returning 1 in frame 7 (the port made the sound "
                       "player post of event 0x4 first)"));
        /* or frame 8 ends before its read */
        acall_init(&c, ACALL_MAGIC6, reads, m, 10, 14, why, sizeof(why));
        c.next = 3;
        CHECK(acall_endFrame(&c, 8, why, sizeof(why)) == 1);
        CHECK(has(why, "missing call: frame 8 ended before sound_isPlaying (handle 0x0011) returning 1 of frame 8"));
    }
    /* Records out of order, past the frames or past the timing are invalid. */
    CHECK(acall_init(&c, ACALL_MAGIC2, calls, n, 9, 14, why, sizeof(why)) == 1);
    CHECK(acall_init(&c, ACALL_MAGIC2, calls, n, 10, 13, why, sizeof(why)) == 1);

    if (gFailures != 0) {
        fprintf(stderr, "test_audiocalls: %d failures\n", gFailures);
        return 1;
    }
    printf("test_audiocalls: ok\n");
    return 0;
}
