#include "n_libaudio.h"
#include "version.h"

#if VERSION == VERSION_DEBUG
/* Only the debug build links this file: the code of the SDK's n_alCSPSetTempo, under its debug-only name
 * (n_libaudio.h). The event is a meta event of the sequence player, as in the SDK. */
void func_debug_151FB1D0(N_ALCSPlayer *seqp, s32 tempo)
{
    N_ALEvent evt;

    evt.type             = AL_SEQP_META_EVT;
    evt.msg.tempo.status = AL_MIDI_Meta;
    evt.msg.tempo.type   = AL_MIDI_META_TEMPO;
    evt.msg.tempo.byte1  = (tempo & 0xff0000) >> 16;
    evt.msg.tempo.byte2  = (tempo & 0xff00) >> 8;
    evt.msg.tempo.byte3  = tempo & 0xff;

    n_alEvtqPostEvent(&seqp->evtq, &evt, 0, 2);
}
#endif
