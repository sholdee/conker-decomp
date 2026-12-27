// CPU cases for a fullscreen change that SDL refuses. A stand-in for SDL runs the window code of the game.
#pragma once
#include "session_cases.h"
#include <chrono>
#include <SDL.h>
#include <deque>
#include <vector>

namespace RT64::Conker::FakeSDL {
    inline std::deque<SDL_Event> events;
    inline std::vector<Uint32> created; // the flags of each new window
    inline std::vector<std::pair<int, int>> places; // the place of each new window
    inline unsigned refusedWindows = 0; // so many new windows fail
    inline bool refuses = false;        // each fullscreen change fails
    inline unsigned changes = 0;
    inline Uint32 state = 0;
    inline SDL_Window *const window = reinterpret_cast<SDL_Window *>(uintptr_t(1));

    inline SDL_Window *create(const char *, int x, int y, int, int, Uint32 flags) {
        created.push_back(flags);
        places.emplace_back(x, y);
        if (created.size() <= refusedWindows) return nullptr;
        state = flags;
        return window;
    }
    // As SDL 2.32.10: a refused change leaves the old flags.
    inline int change(SDL_Window *, Uint32 flags) {
        changes++;
        if (refuses) return -1;
        state = (state & ~SDL_WINDOW_FULLSCREEN_DESKTOP) | flags;
        return 0;
    }
    inline std::vector<std::pair<SDL_Window *, int>> icons; // the window and the width of each icon
    inline void icon(SDL_Window *window, SDL_Surface *image) {
        icons.emplace_back(window, image && image->h == image->w ? image->w : -1);
    }
    inline int poll(SDL_Event *event) {
        if (events.empty()) return 0;
        *event = events.front();
        events.pop_front();
        return 1;
    }
    inline bool held = false, refusesMouse = false; // the relative mouse mode
    inline std::chrono::steady_clock::time_point freed; // the last time that it ended
    inline int relative(SDL_bool on) {
        if (refusesMouse) return -1;
        if (held && !on) freed = std::chrono::steady_clock::now();
        held = on == SDL_TRUE;
        return 0;
    }
    // SDL_PeepEvents with SDL_GETEVENT for one event.
    inline int peep(SDL_Event *event, int, SDL_eventaction, Uint32 from, Uint32 to) {
        for (auto next = events.begin(); next != events.end(); ++next) {
            if (next->type < from || next->type > to) continue;
            *event = *next;
            events.erase(next);
            return 1;
        }
        return 0;
    }
    inline void press(SDL_Keycode key, Uint16 mod = 0, bool repeat = false) {
        SDL_Event event{};
        event.type = SDL_KEYDOWN;
        event.key.keysym.sym = key;
        event.key.keysym.mod = mod;
        event.key.repeat = repeat;
        events.push_back(event);
    }
}

#define SDL_CreateWindow RT64::Conker::FakeSDL::create
#define SDL_SetWindowFullscreen RT64::Conker::FakeSDL::change
#define SDL_PollEvent RT64::Conker::FakeSDL::poll
#define SDL_GetError() "planted"
#define SDL_GetWindowFlags(window) RT64::Conker::FakeSDL::state
#define SDL_GetWindowID(window) 1u
#define SDL_SetWindowIcon RT64::Conker::FakeSDL::icon
#include "../../live_window.h"
#undef SDL_CreateWindow
#undef SDL_SetWindowFullscreen
#undef SDL_PollEvent
#undef SDL_GetError
#undef SDL_GetWindowFlags
#undef SDL_GetWindowID
#undef SDL_SetWindowIcon

namespace RT64::Conker {
    inline void probeWindow() {
        constexpr Uint32 Full = SDL_WINDOW_FULLSCREEN_DESKTOP, Plain = SDL_WINDOW_VULKAN | SDL_WINDOW_RESIZABLE;
        const std::string refused = "Warning: SDL refused to change fullscreen (planted). The window stays as it is.\n";
        const std::string normal = "Warning: SDL did not open a fullscreen window (planted). The game starts in a normal window.\n";
        // Each case runs in a child, so it starts with a fresh stand-in. An error ends it with status 2.
        auto check = [](const char *name, const std::string &expected, const std::function<void()> &body) {
            const std::string actual = endOf([&] {
                try {
                    body();
                } catch (...) {
                    stopOnError();
                }
            });
            if (actual != expected) throw std::runtime_error(std::string("window, ") + name + ": " + actual);
        };
        auto require = [](bool right, const char *what) { if (!right) throw std::runtime_error(what); };
        for (const Uint32 old : {Plain, Plain | Full}) {
            for (const auto &[key, mod] : {std::make_pair(SDLK_F11, 0), std::make_pair(SDLK_RETURN, int(KMOD_LALT)),
                                          std::make_pair(SDLK_KP_ENTER, int(KMOD_RALT))}) {
                check("refused change", refused + "0", [&, key = key, mod = mod] {
                    FakeSDL::state = old;
                    FakeSDL::refuses = true;
                    FakeSDL::press(key, Uint16(mod));
                    SDL_Event shown{};
                    shown.type = SDL_WINDOWEVENT;
                    shown.window.windowID = 1;
                    shown.window.event = SDL_WINDOWEVENT_EXPOSED;
                    FakeSDL::events.push_back(shown);
                    require(pumpEvents(FakeSDL::window), "the event after the key is lost");
                    require(!pumpEvents(FakeSDL::window) && FakeSDL::changes == 1, "more than one try");
                    require(FakeSDL::state == old, "another window state");
                });
                check("change", "0", [&, key = key, mod = mod] {
                    FakeSDL::state = old;
                    for (const Uint32 expected : {old ^ Full, old}) {
                        FakeSDL::press(key, Uint16(mod));
                        pumpEvents(FakeSDL::window);
                        require(FakeSDL::state == expected, "wrong window state");
                    }
                });
            }
        }
        check("held key, and Enter without Alt", "0", [&] {
            FakeSDL::refuses = true;
            FakeSDL::press(SDLK_F11, 0, true);
            FakeSDL::press(SDLK_RETURN, KMOD_LALT, true);
            FakeSDL::press(SDLK_RETURN);
            FakeSDL::press(SDLK_KP_ENTER);
            pumpEvents(FakeSDL::window);
            require(FakeSDL::events.empty() && !FakeSDL::changes, "a change without a new key");
        });
        check("change after a refusal", refused + "0", [&] {
            FakeSDL::state = Plain;
            FakeSDL::refuses = true;
            FakeSDL::press(SDLK_F11);
            pumpEvents(FakeSDL::window);
            FakeSDL::refuses = false;
            FakeSDL::press(SDLK_F11);
            pumpEvents(FakeSDL::window);
            require(FakeSDL::state == (Plain | Full), "the next key does not work");
        });
        // The window has the program icon (port/package/icon/README.md): on Linux the 128 x 128 image of the
        // .ico; Windows takes it from the resource of conker-play.exe (front/window_icon.h), so SDL is not asked.
#ifdef _WIN32
        const std::vector<std::pair<SDL_Window *, int>> icon;
#else
        const std::vector<std::pair<SDL_Window *, int>> icon{{FakeSDL::window, 128}};
#endif
        check("start", "0", [&] {
            require(openWindow("", 876, 648, Plain | Full) && FakeSDL::created == std::vector<Uint32>{Plain | Full}, "wrong window");
            require(FakeSDL::icons == icon, "the window has no program icon");
        });
        check("refused start", normal + "0", [&] {
            FakeSDL::refusedWindows = 1;
            require(openWindow("", 876, 648, Plain | Full), "no window");
            require(FakeSDL::created == std::vector<Uint32>{Plain | Full, Plain}, "wrong second window");
            require(FakeSDL::icons == icon, "the normal window has no program icon");
        });
        // The monitor of the last play (../../../front/monitor.h), also for the normal window after a refusal.
        for (const int place : {int(SDL_WINDOWPOS_CENTERED), int(SDL_WINDOWPOS_CENTERED_DISPLAY(1))})
            check("monitor", normal + "0", [&] {
                FakeSDL::refusedWindows = 1;
                if (place == int(SDL_WINDOWPOS_CENTERED)) openWindow("", 876, 648, Plain | Full);
                else openWindow("", 876, 648, Plain | Full, place);
                require(FakeSDL::places == std::vector<std::pair<int, int>>(2, {place, place}), "wrong place");
            });
        check("no window at all", normal + "RT64 preview: planted\n2", [&] {
            FakeSDL::refusedWindows = 2;
            openWindow("", 876, 648, Plain | Full);
        });
        check("no normal window", "RT64 preview: planted\n2", [&] {
            FakeSDL::refusedWindows = 1;
            openWindow("", 876, 648, Plain);
        });
        printf("window passed\n");
    }
}
