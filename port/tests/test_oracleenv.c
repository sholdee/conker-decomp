#define _POSIX_C_SOURCE 200809L
#include "port/host.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *const liveOptions[] = {
    "PORT_LIVE_PAD_FD", "PORT_LIVE_AUDIO_FD", "PORT_LIVE_MIX_FD", "PORT_LIVE_RDP_FD", "PORT_LIVE_QUIT_FD",
    "PORT_LIVE_VIDEO_FD", "PORT_LIVE_SAVE_FD", "PORT_LIVE_STATE", "PORT_LIVE_MOVIE", "PORT_LIVE_MOVIE_VERSION",
    "PORT_LIVE_EEPROM", "PORT_LIVE_PADS", "PORT_LIVE_PAKS", "PORT_LIVE_LOOK", "PORT_LIVE_CAMERA_TURNS",
    "PORT_LIVE_DOT", "PORT_REALTIME"
};
static int failures;

static void expect(const char *name, const char *expected) {
    const char *actual = host_getenv(name);
    if (expected == NULL ? actual != NULL : actual == NULL || strcmp(expected, actual) != 0) {
        fprintf(stderr, "%s: expected %s, got %s\n", name, expected ? expected : "(unset)", actual ? actual : "(unset)");
        failures++;
    }
}

static void expectLiveOptions(const char *expected) {
    for (size_t i = 0; i < sizeof(liveOptions) / sizeof(liveOptions[0]); i++) {
        expect(liveOptions[i], expected);
    }
}

int main(void) {
    unsetenv("PORT_ORACLE_REPLAY");
    unsetenv("PORT_ORACLE_AV_OUT");
    for (size_t i = 0; i < sizeof(liveOptions) / sizeof(liveOptions[0]); i++) {
        setenv(liveOptions[i], "1", 1);
    }
    setenv("PORT_ORACLE_FRAMES", "2403", 1);
    setenv("PORT_ORACLE_EEPROM", "seed.eep", 1);
    setenv("PORT_ORACLE_AUDIO_TIMING", "timing.bin", 1);
    setenv("PORT_PICTURE", "0", 1);
    setenv("PORT_AUDIO_MIXER", "0", 1);
    setenv("PORT_DUMP", "debug.pdmp", 1);

    expectLiveOptions("1");
    expect("PORT_PICTURE", "0");
    expect("PORT_AUDIO_MIXER", "0");

    setenv("PORT_ORACLE_REPLAY", "reference.orc", 1);
    expectLiveOptions(NULL);
    expect("PORT_ORACLE_REPLAY", "reference.orc");
    expect("PORT_ORACLE_FRAMES", "2403");
    expect("PORT_ORACLE_EEPROM", "seed.eep");
    expect("PORT_ORACLE_AUDIO_TIMING", "timing.bin");
    expect("PORT_PICTURE", "0");
    expect("PORT_AUDIO_MIXER", "0");
    expect("PORT_DUMP", "debug.pdmp");

    setenv("PORT_ORACLE_AV_OUT", "capture.nvo", 1);
    expectLiveOptions(NULL);
    expect("PORT_ORACLE_AV_OUT", "capture.nvo");
    expect("PORT_PICTURE", "1");
    expect("PORT_AUDIO_MIXER", "1");

    unsetenv("PORT_ORACLE_REPLAY");
    expectLiveOptions(NULL);

    unsetenv("PORT_ORACLE_AV_OUT");
    expectLiveOptions("1");
    return failures != 0;
}
