/*
 * Compiles init/Audio/SeqPlayer/seqplayer.c unchanged and adds accessors for its static variables
 * (the sequence players and the sequence table), which the exported API needs.
 */
#include "init/Audio/SeqPlayer/seqplayer.c"

N_ALCSPlayer *seqplayer_get(s32 player) {
    return gSeqPlayers[player];
}

/* ALSeqFile.seqCount of the sequence table that audio_init loaded. */
s32 seqplayer_count(void) {
    return gSeqFile->seqCount;
}

u32 seqplayer_seqLength(s32 sequence) {
    return gSeqFile->seqArray[sequence].len;
}
