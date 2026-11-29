/*
 * Functions that the game's C calls without a prototype in scope. C89 then assumes they return int, and
 * WebAssembly checks a call's signature against the callee's, so these definitions must return int even
 * though the real functions return nothing. This file includes no game header on purpose: the headers
 * declare them void. The linker (--fatal-warnings) reports any such mismatch as a build error.
 */

void game_mp3Request(int id, int volume, int pan);

/* Called by libultra/audio/n_sndplayer.c:audio_getSoundPlayState. One thread: nothing to mask. */
int __osDisableInt(void) {
    return 0;
}

int __osRestoreInt(int mask) {
    return 0;
}

/* Called by init/Audio/SeqCtrl/seqctrl.c: a sequence controller starts an MP3 track. */
int mp3_startTrack(int id, int volume, int pan) {
    game_mp3Request(id, volume, pan);
    return 0;
}
