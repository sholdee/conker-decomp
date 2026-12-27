#include "menu.h"
#include "menu_font.h"

#include <imgui.h>
#include <imgui_impl_sdl2.h>
#include <imgui_impl_sdlrenderer2.h>
#include <algorithm>
#include <charconv>
#include <cstdlib>
#include <stdexcept>
#include <utility>

Menu::Menu(SDL_Window *window, SDL_Renderer *renderer, Control &control, bool replay, MenuPage page)
    : renderer(renderer), control(control),
      panel("Sloprano 64  /  N64 mode", false, replay, page, nextStartRows(getenv("CONKER_NEXT_START"))),
      launcherPad(control.connected() && !replay) {
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    addMenuFont();
    Panel::style();
    if (!ImGui_ImplSDL2_InitForSDLRenderer(window, renderer) || !ImGui_ImplSDLRenderer2_Init(renderer))
        throw std::runtime_error("Could not start the menu");
    // No controller list at all: the backend then opens none, also when one connects.
    if (launcherPad) ImGui_ImplSDL2_SetGamepadMode(ImGui_ImplSDL2_GamepadMode_Manual, nullptr, 0);
}

Menu::~Menu() {
    ImGui_ImplSDLRenderer2_Shutdown();
    ImGui_ImplSDL2_Shutdown();
    ImGui::DestroyContext();
}

void Menu::event(const SDL_Event &event) {
    ImGui_ImplSDL2_ProcessEvent(&event);
}

// As GameMenu::buttons: ImGui keeps the order of the events, so a short press between two pictures counts. A button
// that is already down when the menu opens (the pad before "held") does nothing.
void Menu::launcher(const std::string &message) {
    if (!launcherPad) return; // a replay: the launcher sends no buttons that count
    if (message == "held") {
        held = true;
        return;
    }
    unsigned now = 0;
    std::from_chars(message.data() + 4, message.data() + message.size(), now, 16);
    static constexpr std::pair<unsigned, ImGuiKey> keys[] = {
        {0, ImGuiKey_GamepadFaceDown}, {1, ImGuiKey_GamepadFaceRight}, {9, ImGuiKey_GamepadL1},
        {10, ImGuiKey_GamepadR1}, {11, ImGuiKey_GamepadDpadUp}, {12, ImGuiKey_GamepadDpadDown},
        {13, ImGuiKey_GamepadDpadLeft}, {14, ImGuiKey_GamepadDpadRight}};
    if (held)
        for (auto [bit, key] : keys)
            if ((now ^ pad) >> bit & 1) ImGui::GetIO().AddKeyEvent(key, now >> bit & 1);
    pad = now;
}

Panel::Action Menu::draw(Settings &settings, bool &fullscreen, std::vector<std::string> &running) {
    ImGui_ImplSDLRenderer2_NewFrame();
    ImGui_ImplSDL2_NewFrame();
    // The backend clears this flag in each frame without a controller of its own. Without it, ImGui ignores the
    // launcher's buttons.
    if (launcherPad) ImGui::GetIO().BackendFlags |= ImGuiBackendFlags_HasGamepad;
    ImGui::NewFrame();
    const char *notice = saveFailed ? "Could not save settings." :
                         !control.connected() ? "Launcher disconnected. Play continues." : nullptr;
    Options shown = settings;
    for (const auto &text : running) shown.set(text);
    auto action = panel.draw(shown, fullscreen, notice, [&](const Setting &entry, int value) {
        if (entry.value == &Settings::fullscreen) {
            fullscreen = value;
            return;
        }
        settings.change(entry, value);
        const std::string key = std::string(entry.section) + "." + entry.key + "=";
        running.erase(std::remove_if(running.begin(), running.end(),
                                     [&](const std::string &text) { return text.compare(0, key.size(), key) == 0; }),
                      running.end());
        const std::string message = audioMessage(entry, value);
        if (!message.empty()) control.send(message);
        if (entry.process == Process::Mix)
            control.send("mix " + std::to_string(settings.music) + " " + std::to_string(settings.effects) + " " +
                         std::to_string(settings.speech));
        // The launcher maps the controllers and the keyboard, and applies a change of the controls at once.
        if (entry.control >= 0) control.send(std::string("set ") + entry.section + "." + entry.key + "=" + entry.text(value));
        save(settings);
        if (entry.value == &Settings::invertCameraX) control.send(cameraMessage(value));
    });
    ImGui::Render();
    if (action == Panel::Action::None) ImGui_ImplSDLRenderer2_RenderDrawData(ImGui::GetDrawData(), renderer);
    return action;
}
