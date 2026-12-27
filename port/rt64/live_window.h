// The game's window and its keys. The pipe and the in-process renderer share them.
#pragma once

#include <SDL.h>
#include <cstdio>
#include <stdexcept>

#include "../front/window_icon.h"

namespace {
    // place: SDL's x and y of the window (WindowMonitor::place).
    SDL_Window *openWindow(const char *title, int width, int height, Uint32 flags, int place = SDL_WINDOWPOS_CENTERED) {
        auto *window = SDL_CreateWindow(title, place, place, width, height, flags);
        // SDL 2.32 itself ignores a refused change at the start and returns a window.
        if (!window && (flags & SDL_WINDOW_FULLSCREEN)) {
            fprintf(stderr, "Warning: SDL did not open a fullscreen window (%s). The game starts in a normal window.\n",
                    SDL_GetError());
            window = SDL_CreateWindow(title, place, place, width, height, flags & ~SDL_WINDOW_FULLSCREEN_DESKTOP);
        }
        if (!window) throw std::runtime_error(SDL_GetError());
        setWindowIcon(window);
        return window;
    }

    // Whether the player closes the window or presses Escape while the video thread opens a texture pack. It only looks: the
    // events stay for the next normal look, which ends play or opens the menu.
    inline bool openingStops() {
        SDL_PumpEvents();
        if (SDL_HasEvent(SDL_QUIT)) return true;
        const auto waits = [](Uint32 type, bool (*stops)(const SDL_Event &)) {
            SDL_Event events[64];
            const int count = SDL_PeepEvents(events, 64, SDL_PEEKEVENT, type, type);
            for (int i = 0; i < count; ++i)
                if (stops(events[i])) return true;
            return false;
        };
        return waits(SDL_WINDOWEVENT, [](const SDL_Event &event) { return event.window.event == SDL_WINDOWEVENT_CLOSE; }) ||
               waits(SDL_KEYDOWN, [](const SDL_Event &event) { return event.key.keysym.sym == SDLK_ESCAPE && !event.key.repeat; });
    }

    struct Quit {};
    bool pumpEvents(SDL_Window *window) {
        bool redraw = false;
        SDL_Event event;
        while (SDL_PollEvent(&event)) {
            if (event.type == SDL_QUIT || (event.type == SDL_WINDOWEVENT && event.window.event == SDL_WINDOWEVENT_CLOSE))
                throw Quit{};
            if (event.type == SDL_WINDOWEVENT && event.window.windowID == SDL_GetWindowID(window) &&
                (event.window.event == SDL_WINDOWEVENT_EXPOSED || event.window.event == SDL_WINDOWEVENT_SIZE_CHANGED))
                redraw = true;
            if (event.type != SDL_KEYDOWN || event.key.repeat) continue;
            const auto key = event.key.keysym.sym;
            if (key == SDLK_ESCAPE) throw Quit{};
            if (key == SDLK_F11 || ((key == SDLK_RETURN || key == SDLK_KP_ENTER) && (event.key.keysym.mod & KMOD_ALT))) {
                bool fullscreen = SDL_GetWindowFlags(window) & SDL_WINDOW_FULLSCREEN;
                // SDL then keeps the old state of the window, and the picture is not affected.
                if (SDL_SetWindowFullscreen(window, fullscreen ? 0 : SDL_WINDOW_FULLSCREEN_DESKTOP) < 0)
                    fprintf(stderr, "Warning: SDL refused to change fullscreen (%s). The window stays as it is.\n",
                            SDL_GetError());
            }
        }
        return redraw;
    }
}
