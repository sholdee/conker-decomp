#include "play_graphics.h"
#include "bestmodel.h"
#include "port/host.h"
#include <stdio.h>
#include <string.h>

/* 31 to 1000 in decimal digits only, as the launcher writes it. Zero for any other text. */
static int frameRate(const char *text) {
    int rate = 0;
    for (const char *c = text; *c; ++c) {
        if (*c < '0' || *c > '9' || c - text > 3) return 0;
        rate = rate * 10 + (*c - '0');
    }
    return rate > 30 && rate <= 1000 ? rate : 0;
}

/* One of the digits in allowed, alone, as the launcher writes it. Zero for any other text. */
static int factor(const char *text, const char *allowed) {
    return text[0] && !text[1] && strchr(allowed, text[0]) ? text[0] - '0' : 0;
}

/* 1 to 7, one digit alone, as the launcher writes it. Zero for any other text. */
static int resolution(const char *text) {
    return text[0] >= '1' && text[0] <= '7' && !text[1] ? text[0] - '0' : 0;
}

ConkerGraphics port_playGraphics(int argc, char **argv) {
    ConkerGraphics graphics = {0};
    /* A native movie accepts both options. Its launcher stores the view and
       passes it back for a replay. An oracle or pipe request wins over any argument. */
    if (!host_getenv("PORT_LIVE_PAD_FD") || host_getenv("PORT_ORACLE_REPLAY") ||
        host_getenv("PORT_ORACLE_AV_OUT") || host_getenv("PORT_RT64_REPLAY_FD") ||
        host_getenv("PORT_RT64_COMPARE_FD") || host_getenv("PORT_RT64_COMPARE_PLAY") ||
        host_getenv("PORT_LIVE_RDP_FD") || host_getenv("PORT_LIVE_VIDEO_FD")) return graphics;

    char rest;
    int bestModel = 0;
    for (int i = 2; i < argc; ++i) {
        if (!strcmp(argv[i], "--interpolation")) graphics.interpolation = 1;
        else if (!strcmp(argv[i], "--widescreen")) graphics.widescreen = 1;
        else if (sscanf(argv[i], "--widescreen=%d:%d%c", &graphics.aspect[0], &graphics.aspect[1], &rest) == 2)
            graphics.widescreen = 1;
        else if (!strcmp(argv[i], "--frame-rate=display")) graphics.rate = 0;
        else if (!strncmp(argv[i], "--frame-rate=", 13) && (graphics.rate = frameRate(argv[i] + 13))) {}
        /* Anti-aliasing changes only the picture, so a replay uses the player's choice. */
        else if (!strncmp(argv[i], "--msaa=", 7) && (graphics.msaa = factor(argv[i] + 7, "248"))) {}
        else if (!strncmp(argv[i], "--supersample=", 14) && (graphics.supersample = factor(argv[i] + 14, "234"))) {}
        /* The resolution changes only the picture, so a replay uses the player's choice. */
        else if (!strncmp(argv[i], "--resolution=", 13) && (graphics.resolution = resolution(argv[i] + 13))) {}
        /* The best model changes the game, and no recording carries it: the launcher gives it only to play
           without one. */
        else if (!strcmp(argv[i], "--best-model")) bestModel = 1;
        else return (ConkerGraphics){0};
    }
    /* The rate belongs to interpolation (ADR 0023). */
    if (!graphics.interpolation) graphics.rate = 0;
    if (bestModel) port_bestModelStart();
    return graphics;
}
