#pragma once

#include <stdlib.h>
#include <string.h>

static inline const char *softwareWindowTitle(const char *mode) {
    if (mode && strcmp(mode, "Recording") == 0) return "Sloprano 64 - N64 mode - Recording";
    if (mode && strcmp(mode, "Replay") == 0) return "Sloprano 64 - N64 mode - Replay";
    return "Sloprano 64 - N64 mode";
}

/* The title names the graphics API that RT64 renders through. This presenter sets up
   only the Vulkan back end, so the name is Vulkan. A build on another back end defines RT64_LIVE_API_NAME,
   for example "D3D12". */
#ifndef RT64_LIVE_API_NAME
#define RT64_LIVE_API_NAME "Vulkan"
#endif

static inline const char *rt64WindowTitle(const char *mode) {
    if (mode && strcmp(mode, "Recording") == 0) return "Sloprano 64 - " RT64_LIVE_API_NAME " - Recording";
    if (mode && strcmp(mode, "Replay") == 0) return "Sloprano 64 - " RT64_LIVE_API_NAME " - Replay";
    return "Sloprano 64 - " RT64_LIVE_API_NAME;
}
