#include <ultra64.h>
#include "conker/mp3.h"
#include "conker/music.h"
#include "conker/script.h"

/* Script command handler (gScriptCommandHandlers[5]): opcode 0 starts `track` via mp3_startTrack at volume a[0]
 * (0x7FFF when omitted), 1 passes a[0] (and a[1] when given) to mp3_setVolume, 2 calls mp3_stop.
 * Returns 1 when the opcode is handled. */
s32 script_streamCommand(s32 track, s32 opcode, ScriptCmd *cmd) {
    switch (opcode) {
    case STREAM_CMD_START: {
        s32 volume = 0x7FFF;

        if (gScriptCmdWordCount >= 3) {
            volume = cmd->a[0].w;
        }
        mp3_startTrack(track, volume, 64);
        return 1;
    }
    case STREAM_CMD_SET_VOLUME:
        if (gScriptCmdWordCount == 4) {
            mp3_setVolume(cmd->a[0].w, cmd->a[1].w);
        } else {
            mp3_setVolume(cmd->a[0].w, 0);
        }
        return 1;
    case STREAM_CMD_STOP:
        mp3_stop();
        return 1;
    }
    return 0;
}

/* Script query handler (gScriptQueryHandlers[5]): opcode 3 returns whether mp3_getPlayState() == 1, else 0. */
s32 script_streamQuery(s32 track, s32 opcode, ScriptCmd *cmd) {
    if (opcode == STREAM_QUERY_IS_PLAYING) {
        return mp3_getPlayState() == 1;
    }
    return 0;
}

/* Script command handler (gScriptCommandHandlers[9]): forwards the low 12 bits of `tune` and the parameters to
 * the func_1000Dxxx/func_1000Exxx routine selected by `opcode`. Optional parameters default when
 * the command is short. Returns 0 for an unknown opcode. */
s32 script_musicCommand(s32 tune, u32 opcode, ScriptCmd *cmd) {
    s32 mode;

    switch (opcode) {
    case MUSIC_CMD_PLAY:
        music_playTune(tune & 0xFFF, cmd->a[0].w, cmd->a[1].w);
        return 1;
    case MUSIC_CMD_SET_FADE:
        music_setFade(tune & 0xFFF, cmd->a[0].w, 0);
        return 1;
    case MUSIC_CMD_SET_FADE_NOW:
        music_setFade(tune & 0xFFF, cmd->a[0].w, 1);
        return 1;
    case MUSIC_CMD_STOP:
        music_stopTune(tune & 0xFFF, cmd->a[0].w);
        return 1;
    case MUSIC_CMD_FADE_CHANNEL_VOLUME:
        if (gScriptCmdWordCount == 5) {
            return music_fadeChannelVolume(tune & 0xFFF, cmd->a[0].w, cmd->a[1].w, cmd->a[2].w);
        }
        return music_fadeChannelVolume(tune & 0xFFF, cmd->a[0].w, cmd->a[1].w, 60);
    case MUSIC_CMD_JUMP_TO_MARKER:
        if (gScriptCmdWordCount == 5) {
            return music_jumpToMarker(tune & 0xFFF, cmd->a[0].w, cmd->a[1].w, cmd->a[2].w & 0xFFF);
        }
        return music_jumpToMarker(tune & 0xFFF, cmd->a[0].w, cmd->a[1].w, tune & 0xFFF);
    case MUSIC_CMD_PAUSE:
        mode = 1;
        if (gScriptCmdWordCount == 3) {
            mode = cmd->a[0].w;
        }
        music_pauseTune(tune & 0xFFF, mode);
        return 1;
    default:
        // matching: a return 0 reached by goto gets its own block; a plain return lets IDO fill the delay slot with it
        goto unknown;
    }
unknown:
    return 0;
}

/* Script query handler (gScriptQueryHandlers[9]): opcode 7 returns music_isTuneActive(tune), 8 returns
 * music_getMarkers(tune), anything else 0. */
s32 script_musicQuery(s32 tune, s32 opcode, ScriptCmd *cmd) {
    switch (opcode) {
    case MUSIC_QUERY_IS_ACTIVE:
        return music_isTuneActive(tune);
    case MUSIC_QUERY_MARKERS:
        return music_getMarkers(tune);
    }
    return 0;
}
