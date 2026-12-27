// The software VI pipe is local. All words are little-endian.
#include "window.h"
#include "field_reader.h"
#include "presenter_status.h"
#include "rom_dialog.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <utility>
#ifndef _WIN32
#include <fcntl.h>
#endif

namespace {
bool option(const char *name, const char *value) {
    const char *setting = std::getenv(name);
    return setting && !std::strcmp(setting, value);
}

void present(bool windowed) {
    Settings settings;
    settings.load(Settings::path());
    Window window(std::move(settings), windowed);
    bool compare = option("CONKER_LIVE_TRACE", "hash");
    bool trace = compare || option("CONKER_LIVE_TRACE", "1");
    Counts counts; // Print the summary only after the reader joins.
    FieldReader fields(compare, counts);
    std::optional<Field> field;
    while (window.events() && fields.take(field, window.deadline())) {
        if (!field) continue;
        const auto &pixels = field->pixels;
        auto [w, h, fit] = window.field(field->width, field->height, pixels.empty() ? nullptr : pixels.data());
        ++counts.shown;
        if (trace) {
            char hash[24] = {};
            if (compare) std::snprintf(hash, sizeof(hash), " hash=%08x", SDL_crc32(0, pixels.data(), pixels.size() * 2));
            std::fprintf(stderr, "Software VI field=%u %dx%d blank=%d viewport=%dx%d fit=%d,%d,%d,%d%s\n",
                         field->number, field->width, field->height, pixels.empty(), w, h,
                         fit.x, fit.y, fit.w, fit.h, hash);
        }
    }
}
} // namespace

int main(int argc, char **argv) {
    // Give the Python launcher the validated values without starting SDL.
    if (argc == 2 && !std::strcmp(argv[1], "--settings")) {
        Settings settings;
        settings.load(Settings::path());
        std::fputs(settings.ini(false).c_str(), stdout);
        return 0;
    }
    // The launcher changes the file for the menu of RT64 play, and keeps the path of the player's ROM in it.
    if (argc > 2 && !std::strcmp(argv[1], "--set")) {
        auto arguments = utf8Arguments(argc, argv); // a ROM path can have any letter
        Settings settings;
        settings.load(Settings::path());
        for (size_t i = 2; i < arguments.size(); ++i) {
            if (settings.set(arguments[i])) continue;
            std::fprintf(stderr, "Unknown setting: %s\n", arguments[i].c_str());
            return 2;
        }
        return settings.save(Settings::path()) ? 0 : 1;
    }
    // The file dialog of the first start. The launcher checks the file and saves its path.
    if (argc == 2 && !std::strcmp(argv[1], "--choose-rom")) {
        std::string path, reason;
        int status = chooseRom(path, reason);
        if (status == 0) std::printf("%s\n", path.c_str());
        if (status == 3) std::fprintf(stderr, "%s\n", reason.c_str());
        return status;
    }
    if (argc > 2 || (argc == 2 && std::strcmp(argv[1], "--window"))) {
        std::fprintf(stderr,
                     "usage: presenter [--window | --settings | --set SECTION.KEY=VALUE... | --choose-rom]\n");
        return 2;
    }
#ifdef _WIN32
    SDL_SetMainReady();
    SDL_SetHint(SDL_HINT_DIRECTINPUT_ENABLED, "0");
    SDL_SetHint(SDL_HINT_JOYSTICK_WGI, "0");
    SDL_SetHint(SDL_HINT_JOYSTICK_RAWINPUT, "0");
#else
    // A normal field exceeds the default Linux pipe size. A lower limit is OK.
    fcntl(STDIN_FILENO, F_SETPIPE_SZ, 1 << 20);
#endif
    try {
        if (SDL_Init(SDL_INIT_VIDEO) < 0) { // also a named driver that does not work
            std::fprintf(stderr, "%s\n", SDL_GetError());
            SDL_Quit();
            return NO_SCREEN_STATUS;
        }
#ifndef _WIN32
        // Without a desktop SDL takes its "offscreen" driver, and the game runs on where nobody sees it. SDL reads a
        // wish for a driver from this hint, which is also the variable SDL_VIDEODRIVER. An empty wish is none.
        const char *wish = SDL_GetHint(SDL_HINT_VIDEODRIVER), *driver = SDL_GetCurrentVideoDriver();
        if ((!wish || !*wish) && (!std::strcmp(driver, "offscreen") || !std::strcmp(driver, "dummy"))) {
            const char *x11 = std::getenv("DISPLAY"), *wayland = std::getenv("WAYLAND_DISPLAY");
            const bool desktop = (x11 && *x11) || (wayland && *wayland);
            std::fputs(desktop ? "SDL cannot use the desktop to show the window of the game. The desktop does not answer, "
                                 "or a library of X11 or Wayland is missing.\n"
                               : "No desktop found: the game has no screen to show its window on.\n", stderr);
            SDL_Quit();
            return NO_SCREEN_STATUS;
        }
#endif
        SDL_InitSubSystem(SDL_INIT_GAMECONTROLLER);
        present(argc == 2 || option("CONKER_FULLSCREEN", "0"));
    } catch (const std::exception &error) {
        std::fprintf(stderr, "%s\n", error.what());
        SDL_Quit();
        return 1;
    }
    SDL_Quit();
    return 0;
}
