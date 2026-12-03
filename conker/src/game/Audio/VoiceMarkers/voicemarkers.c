#include <ultra64.h>
#include "version.h"
#include "n_synthInternals.h"

#if VERSION == VERSION_DEBUG
/*
 * Only the debug build has this file: it follows libultra/audio/n_resample, whose n_alResamplePull calls
 * audio_stepVoiceMarkers for a voice with a marker list (N_PVoice.unk94). Unoptimised -g output, like the
 * audio library around it: its second `jr ra` (0x1520BE34, once read as an empty function) is -g's epilogue.
 */

/* Steps the voice's marker list: once the voice has played up to the current marker's sample, a kind 'B'
 * marker sets unk98 from its value and the list moves on; the end marker (sample 0xFFFF) clears the list. */
void audio_stepVoiceMarkers(N_PVoice *f) {
    if (f->unk94->sample <= f->dc_sample) {
        if (f->unk94->kind == 'B') {
            f->unk98 = f->unk94->value;
            f->unk94++;
        }
        if (f->unk94->sample == 0xFFFF) {
            f->unk94 = NULL;
        }
    }
}
#endif
