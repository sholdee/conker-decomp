#pragma once

#include "control.h"
#include "panel.h"
#include "settings.h"
#include <SDL.h>
#include <string>

// The menu of N64 mode: the panel, drawn by the SDL renderer of the presenter.
//
// The controller: with the launcher (ordinary play), the launcher reads the controller of port 1 and sends its buttons
// ("pad BITS", then "held", as to the menu of RT64 play, ADR 0022). The menu never reads a controller of its own then:
// the first controller that SDL lists here can be another player's, for example player 2's after player 1 connected
// again. A replay and a presenter without the launcher read the first controller themselves.
class Menu {
public:
    // page: the page to show first, the last page of the menu while the game runs.
    Menu(SDL_Window *window, SDL_Renderer *renderer, Control &control, bool replay, MenuPage page);
    ~Menu();
    void event(const SDL_Event &event);
    // "pad BITS" (SDL's buttons, bit 0 for A) or "held" from the launcher.
    void launcher(const std::string &message);
    // The caller applies and saves a change of fullscreen, because SDL can refuse it. running: the running values
    // (runningValues) that the menu shows in place of the saved ones. A change of a row removes its running value.
    Panel::Action draw(Settings &settings, bool &fullscreen, std::vector<std::string> &running);
    void save(const Settings &settings) { saveFailed = !settings.save(Settings::path()); }
    MenuPage page() const { return panel.page(); }

private:
    SDL_Renderer *renderer;
    Control &control;
    Panel panel;
    bool saveFailed = false;
    const bool launcherPad; // the launcher sends port 1's buttons
    bool held = false;      // "held" came: the buttons of the open menu count from here on
    unsigned pad = 0;       // the launcher's last buttons
};
