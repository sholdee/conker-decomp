#include <ultra64.h>

#include "conker/audio.h"
#include "conker/game.h"
#include "conker/level.h"
#include "conker/music.h"
#include "conker/script.h"
#include "version.h"

void music_init(void) {
    OSMesgQueue *msgQueue;
    s32 i;

    for (i = 0; i < 3; i++)
    {
        msgQueue = &gMarkerQueues[i];
        osCreateMesgQueue(msgQueue, gMarkerQueueBufs[i], 8);
        audio_setSeqMsgQueue(i, msgQueue);
    }

    func_100085A4(0, 6, 1); // stub function
    music_reset();
}

void func_15000090(void) {
    music_freeStoppedTunes();
}

void music_startLevelMusic(void) {
    LevelMusic q;
    s32 i;
    s32 j;
    s32 arr[3];
    s32 n;
    s32 cnt;
    s32 a2;

    cnt = 0;
    a2 = 0;
#if VERSION >= VERSION_US
    gMusicPaused = 0;
#endif
    if (gLevelHeader) {
        q = gLevelHeader->music;
    } else {
        q.mode = 1;
        q.volume = 0;
        q.volume2 = 0;
        q.unkD = 2;
        q.song = 0;
        q.song2 = 0;
    }
    gMusicEventFlags = 0;
    D_80041F08 = 0;
    D_80041F0C = 0;
    if (q.song == 1 && TASK_IS_DONE(TASK_27)) {
        q.song = 0x46;
        q.mutedChannels = 0x10;
    }
    switch (q.mode) {
    case 2:
        a2 = 1;
    case 4:
    case 0:
        music_freeStoppedTunes();
        break;
    case 3:
        a2 = 1;
    case 1:
        if (gLevelLoadState == 2) {
            music_freeStoppedTunes();
        } else if (gPrevLevel != 0x22) {
            a2 = 0;
            q.song = -1;
            q.song2 = -1;
        }
        break;
    }
    i = music_getPlayingIds(arr);
    n = i;
    for (; i < 3; i++) {
        arr[i] = -1;
    }
    if (q.mode == 4 && q.song2 >= 0) {
        for (i = 0; i < 3; i++) {
            if (q.song2 == arr[i]) {
                if (q.song >= 0) {
                    for (j = 0; j < 3; j++) {
                        if (q.song == arr[j]) {
                            q.song2 = 0;
                        }
                    }
                }
                if (q.song2 >= 0) {
                    q.song = q.song2;
                    q.mutedChannels = q.mutedChannels2;
                    q.volume = q.volume2;
                }
            }
        }
        if (q.song2 >= 0) {
            q.song2 = 0;
        }
    }
    music_pauseAll(0);
    if (a2 == 0) {
        for (i = 0; i < 3; i++) {
            if (arr[i] != -1) {
                if (q.song == arr[i]) {
                    music_fadeChannelVolume(q.song, 0, q.mutedChannels, 0);
                    music_fadeChannelVolume(q.song, 0x64, (q.mutedChannels ^ 0xFFFF), 0);
                    music_setVolume(q.song, q.volume);
                    music_setFade(q.song, 0x7FFF, 0);
                    arr[i] = -1;
                    q.song = -1;
                    n--;
                } else if (q.song2 == arr[i]) {
                    music_fadeChannelVolume(q.song2, 0, q.mutedChannels2, 0);
                    music_fadeChannelVolume(q.song2, 0x64, (q.mutedChannels2 ^ 0xFFFF), 0);
                    music_setVolume(q.song2, q.volume2);
                    music_setFade(q.song2, 0x7FFF, 0);
                    arr[i] = -1;
                    q.song2 = -1;
                    n--;
                }
            }
        }
    }
    if (q.song >= 0) {
        cnt = 1;
    }
    if (q.song2 >= 0) {
        cnt++;
    }
    if (n != 0 && cnt < n) {
        j = n - cnt;
        for (i = 2; i >= 0 && j != 0; i--) {
            if (arr[i] != -1) {
                music_stopTune(arr[i], 4);
                arr[i] = -1;
                j--;
            }
        }
    }
    if (q.song >= 0) {
        j = -1;
        for (i = 0; i < 3; i++) {
            if (arr[i] != -1) {
                j = i;
            }
        }
        if (j == -1) {
            if (q.song > 0) {
                music_playTune(q.song, 0, 0);
            }
        } else {
            if (q.song > 0) {
                music_playTune(q.song, arr[j], 5);
            } else {
                music_stopTune(arr[j], 4);
            }
            arr[j] = -1;
        }
        if (q.song > 0) {
            music_fadeChannelVolume(q.song, 0, q.mutedChannels, 0);
            music_setVolume(q.song, q.volume);
        }
    }
    if (q.song2 >= 0) {
        j = -1;
        for (i = 0; i < 3; i++) {
            if (arr[i] != -1) {
                j = i;
            }
        }
        if (j == -1) {
            if (q.song2 > 0) {
                music_playTune(q.song2, 0, 0);
            }
        } else {
            if (q.song2 > 0) {
                music_playTune(q.song2, arr[j], 5);
            } else {
                music_stopTune(arr[j], 4);
            }
            arr[j] = -1;
        }
        if (q.song2 > 0) {
            music_fadeChannelVolume(q.song2, 0, q.mutedChannels2, 0);
            music_setVolume(q.song2, q.volume2);
        }
    }
    audio_setBusReverbMode(1, q.unkD);
}
