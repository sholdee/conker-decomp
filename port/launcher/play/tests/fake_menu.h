// A menu that stays open, for tests/virtual_ports.py: fake_game.cpp (the window's menu of
// RT64 play, with menu-stay=1) and fake_presenter.cpp (the presenter's menu of N64 mode, with FAKEPRESENTER_MENU=stay)
// answer the launcher with it, as the real menus do:
// - "back" opens a closed menu (the answer "open") and closes an open one ("close");
// - the menu takes the buttons of "pad BITS" (SDL's buttons, bit 0 for A) as its start until "held" comes. From then on
//   an A press, down and then up again, chooses Resume ("close"). A button that was down at the start does nothing.
// - An open menu that gets no A press closes after 10 seconds (the answer "close" and the log line "timeout"), so that
//   a launcher that sends no buttons ends the test instead of hanging it.
#pragma once

#include <chrono>
#include <cstdlib>
#include <string>

struct StayingMenu {
    bool open = false;
    bool held = false;
    bool down = false;  // A went down after "held"
    unsigned pad = 0;
    std::chrono::steady_clock::time_point since;

    // The answer to a message of the launcher, or "" for none.
    std::string answer(const std::string &message) {
        if (message == "back") {
            open = !open;
            held = down = false;
            since = std::chrono::steady_clock::now();
            return open ? "open" : "close";
        }
        if (!open) return "";
        if (message == "held") {
            held = true;
            return "";
        }
        if (message.rfind("pad ", 0) != 0) return "";
        const unsigned now = unsigned(std::strtoul(message.c_str() + 4, nullptr, 16));
        const bool pressed = held && !(pad & 1) && (now & 1), released = (pad & 1) && !(now & 1);
        pad = now;
        if (pressed) down = true;
        if (released && down) {
            open = false;
            return "close";
        }
        return "";
    }

    // True once when an open menu has waited 10 seconds for an A press: the caller sends "close".
    bool timed_out() {
        if (!open || std::chrono::steady_clock::now() - since < std::chrono::seconds(10)) return false;
        open = false;
        return true;
    }
};
