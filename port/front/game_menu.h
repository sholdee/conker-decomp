#pragma once

#include "control.h"
#include "panel.h"
#include <functional>
#include <string>

// The menu of RT64 play without its drawing (ADR 0022). RT64 owns the window and the graphics device, and
// rt64/live_menu.h draws there. Tests run this part on every system without a GPU.
//
// The launcher must stop the game before the menu opens, and it starts the game again after the menu closed:
// Closed -> Asked ("open") -> Held ("held") -> Open -> Leaving -> Closed ("close") or Ended ("quit", "stop").
class GameMenu {
public:
    GameMenu(std::string title, bool replay);
    // CONKER_EVERY_REFRESH=1: the launcher started this play with a modern control, so RT64 shows every refresh of the
    // display, whatever the rows of the frame rate have.
    static bool everyRefresh();
    // CONKER_FAST_CAMERA=1: the launcher allows the late look in this session, and its row turns it on and off.
    static bool fastCamera();
    // Without a menu, Escape closes the window, for example with --record.
    bool available() const { return control.connected() && !lost; }
    void toggle(); // Escape, or Back on the controller.
    void focusLost();
    void receive(); // Read every message that waits.
    // A key or mouse button message of player 1 (front/keys.h): sent only while the menu is closed, not in a replay.
    void forward(const std::string &message);

    bool playing() const { return state == State::Closed; } // The menu is closed and not asked for.
    bool held() const { return state == State::Held; } // The window can open the menu.
    bool visible() const { return state == State::Open; }
    bool leaving() const { return state == State::Leaving; } // The window must remove the menu, then call closed().
    void opened(); // The window has an ImGui context now.
    // Draw into the current ImGui frame. setFullscreen returns false if the window did not change. refresh is the
    // display rate of RT64 in Hz, 0 if unknown.
    void draw(bool fullscreen, unsigned refresh, const std::function<bool(bool)> &setFullscreen);
    // Panel::setSampleCounts. The menu keeps them, because each opening starts a new panel.
    void setSampleCounts(unsigned counts) { panel.setSampleCounts(sampleCounts = counts); }
    // Panel::setSupersample. The menu keeps them too.
    void setSupersample(int chosen, int running, bool tooLittle = false, bool pack = false) {
        panel.setSupersample(supersample[0] = chosen, supersample[1] = running, supersample[2] = tooLittle,
                             supersample[3] = pack);
    }
    // Panel::setAutoScale. The menu keeps it too.
    void setAutoScale(int scale) { panel.setAutoScale(autoScale = scale); }
    // Panel::setPacks, before opened(): the packs that the player has now, and the line of the running one.
    void setPacks(std::vector<std::string> names, std::string note, std::set<std::string> convert = {}) {
        packs = std::move(names), packNote = std::move(note), unconverted = std::move(convert);
    }
    // A new line below the row while the menu is open: the progress of a conversion.
    void setPackNote(const std::string &note) {
        if (note != shownNote) panel.setPacks(packs, shownNote = note, unconverted);
    }
    void closed();
    // Whether the player changed a row that RT64 takes at once (Process::Renderer) since the last call.
    // live_menu.h asks when the menu has closed and RT64 is idle, then gives values() to the renderer.
    bool takeLive();
    // A row that RT64 could not take (a refused sample count) goes back to number: the menu shows it, and the launcher
    // saves it again.
    void restore(int Options::*value, int number);
    const Options &values() const { return options; }
    // The text of a row as the menu shows it now (Panel::rowLabel).
    std::string label(const Setting &entry) const { return panel.rowLabel(entry); }

private:
    enum class State { Closed, Asked, Held, Open, Leaving, Ended };
    void send(const std::string &message, bool key = false);
    void lose(const char *reason);
    void buttons(unsigned now);

    Control control;
    Options options;
    const std::string title;
    const bool replay;
    Panel panel;
    State state = State::Closed;
    std::string answer;
    unsigned pad = 0;
    unsigned sampleCounts = ~0u;
    int supersample[4] = {0, 0, 0, 0}; // chosen, running, whether even 1x is too large, and for a pack
    int autoScale = 0;
    std::vector<std::string> packs;
    std::string packNote, openedPack; // the line of this opening of the menu, and the pack that it is about
    std::string shownNote; // the line now: setPackNote changes it
    std::set<std::string> unconverted;
    bool unsaved = false, lost = false, live = false;
};
