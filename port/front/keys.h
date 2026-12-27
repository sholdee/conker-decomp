// The keyboard and the mouse buttons of player 1: the game's window sends each press and release to the
// launcher on its menu channel while the menu is closed (port/launcher/include/launcher/keyboard.h has the rule).
// Escape (the menu), F11 and Alt+Enter (fullscreen) stay the window's own. A replay sends none.
#pragma once

#include <SDL.h>
#include <optional>
#include <string>

// The message for an event, or nothing: "key CODE 1|0" (SDL scancode), "mouse BUTTON 1|0" (SDL mouse button), or
// "keys clear" when the window loses the focus (its keys are then up for the game).
inline std::optional<std::string> keyMessage(const SDL_Event &event) {
    switch (event.type) {
    case SDL_KEYDOWN:
    case SDL_KEYUP: {
        if (event.key.repeat) return {};
        const SDL_Keysym &key = event.key.keysym;
        if (key.scancode == SDL_SCANCODE_ESCAPE || key.scancode == SDL_SCANCODE_F11) return {};
        const bool enter = key.scancode == SDL_SCANCODE_RETURN || key.scancode == SDL_SCANCODE_KP_ENTER;
        if (event.type == SDL_KEYDOWN && enter && (key.mod & KMOD_ALT)) return {};
        return "key " + std::to_string(int(key.scancode)) + (event.type == SDL_KEYDOWN ? " 1" : " 0");
    }
    case SDL_MOUSEBUTTONDOWN:
    case SDL_MOUSEBUTTONUP:
        return "mouse " + std::to_string(int(event.button.button)) + (event.type == SDL_MOUSEBUTTONDOWN ? " 1" : " 0");
    case SDL_WINDOWEVENT:
        if (event.window.event == SDL_WINDOWEVENT_FOCUS_LOST) return std::string("keys clear");
        return {};
    }
    return {};
}
