#include "game_menu.h"

#include <imgui.h>
#include <charconv>
#include <cstdlib>
#include <cstdio>
#include <cstring>
#include <exception>
#include <utility>

GameMenu::GameMenu(std::string title, bool replay)
    : title(std::move(title)), replay(replay),
      panel(this->title, true, replay, MenuPage::Video, nextStartRows(getenv("CONKER_NEXT_START")), everyRefresh(),
            fastCamera()) {}

static bool one(const char *name) {
    const char *text = getenv(name);
    return text && !std::strcmp(text, "1");
}

bool GameMenu::everyRefresh() { return one("CONKER_EVERY_REFRESH"); }
bool GameMenu::fastCamera() { return one("CONKER_FAST_CAMERA"); }

// If the launcher is gone, play goes on without a menu. After another error the launcher still runs, and it can hold
// the game for the menu. It then finds the end of the channel and ends play, at the latest at the next controller read.
void GameMenu::lose(const char *reason) {
    std::fprintf(stderr, "The menu is off: %s\n", reason);
    lost = true;
    control.close();
    if (state == State::Open) {
        answer.clear();
        state = State::Leaving;
    } else if (state != State::Leaving) {
        state = State::Closed;
    }
}

void GameMenu::send(const std::string &message, bool key) {
    if (lost) return;
    try {
        if (key) control.sendKey(message);
        else control.send(message);
    } catch (const std::exception &error) {
        lose(error.what());
    }
}

void GameMenu::toggle() {
    if (state == State::Closed && available()) {
        state = State::Asked;
        send("open");
    } else if (state == State::Open) {
        answer = "close";
        state = State::Leaving;
    }
}

void GameMenu::forward(const std::string &message) {
    if (state == State::Closed && !replay && available()) send(message, true);
}

void GameMenu::focusLost() {
    if (state == State::Closed && options.pauseOnFocusLoss) toggle();
}

void GameMenu::receive() {
    while (available()) {
        std::optional<std::string> message;
        try {
            message = control.receive();
        } catch (const std::exception &error) {
            return lose(error.what());
        }
        if (!message) return;
        if (*message == "back") {
            toggle();
        } else if (*message == "held") {
            if (state == State::Asked) state = State::Held;
        } else if (*message == "saved" || *message == "unsaved") {
            unsaved = *message == "unsaved";
        } else if (message->compare(0, 4, "set ") == 0) {
            options.set(message->substr(4)); // A value that this version does not know keeps its default.
        } else if (message->compare(0, 4, "pad ") == 0) {
            unsigned now = 0;
            std::from_chars(message->data() + 4, message->data() + message->size(), now, 16);
            buttons(now);
        }
    }
}

// ImGui keeps the order of the events, so a short press between two pictures counts.
void GameMenu::buttons(unsigned now) {
    static constexpr std::pair<unsigned, ImGuiKey> keys[] = {
        {0, ImGuiKey_GamepadFaceDown}, {1, ImGuiKey_GamepadFaceRight}, {9, ImGuiKey_GamepadL1},
        {10, ImGuiKey_GamepadR1}, {11, ImGuiKey_GamepadDpadUp}, {12, ImGuiKey_GamepadDpadDown},
        {13, ImGuiKey_GamepadDpadLeft}, {14, ImGuiKey_GamepadDpadRight}};
    if (state == State::Open) {
        for (auto [bit, key] : keys)
            if ((now ^ pad) >> bit & 1) ImGui::GetIO().AddKeyEvent(key, now >> bit & 1);
    }
    pad = now; // A button that is already down when the menu opens does nothing there.
}

void GameMenu::opened() {
    Panel::style();
    // The launcher reads the controller, so ImGui's window code sees none.
    ImGui::GetIO().BackendFlags |= ImGuiBackendFlags_HasGamepad;
    // The menu opens on its last page, with the next-start rows of the session.
    panel = Panel(title, true, replay, panel.page(), nextStartRows(getenv("CONKER_NEXT_START")), everyRefresh(),
            fastCamera());
    panel.setSampleCounts(sampleCounts);
    panel.setSupersample(supersample[0], supersample[1], supersample[2], supersample[3]);
    panel.setAutoScale(autoScale);
    panel.setPacks(packs, shownNote = packNote, unconverted);
    openedPack = options.texturePack;
    state = State::Open;
}

void GameMenu::draw(bool fullscreen, unsigned refresh, const std::function<bool(bool)> &setFullscreen) {
    auto action = panel.draw(options, fullscreen, unsaved ? "Could not save settings." : nullptr,
                             [&](const Setting &entry, int value) {
        if (entry.value == &Options::fullscreen && !setFullscreen(value)) return;
        options.at(entry) = value;
        if (entry.process == Process::Renderer) live = true;
        // The line is about the pack before, but the progress of a conversion stays.
        if (entry.value == &Options::packTextOnly && !unconverted.count(options.texturePack))
            panel.setPacks(packs, "", unconverted);
        send(std::string("set ") + entry.section + "." + entry.key + "=" + entry.text(value));
    }, refresh);
    if (const auto pack = panel.takePack()) {
        // The pack that had the problem at this opening of the menu gets another try, also after a look at other packs.
        const bool retry = !pack->empty() && *pack == openedPack && !packNote.empty();
        if (retry) options.packAgain++;
        if (retry || options.texturePack != *pack) live = true;
        options.texturePack = *pack;
        // The line is about the pack before.
        panel.setPacks(packs, shownNote = unconverted.count(*pack) ? "The conversion starts now." : "", unconverted);
        send(packMessage(*pack)); // The launcher converts it, also once more.
    }
    if (state != State::Open || action == Panel::Action::None) return;
    answer = action == Panel::Action::Resume ? "close" : replay ? "stop" : "quit";
    state = State::Leaving;
}

void GameMenu::closed() {
    state = answer == "close" || lost ? State::Closed : State::Ended;
    if (!answer.empty()) send(answer);
}

void GameMenu::restore(int Options::*value, int number) {
    for (const auto &entry : settingsTable) {
        if (entry.value != value) continue;
        options.*value = number;
        send(std::string("set ") + entry.section + "." + entry.key + "=" + entry.text(number));
    }
}

bool GameMenu::takeLive() {
    const bool changed = live;
    live = false;
    return changed;
}
