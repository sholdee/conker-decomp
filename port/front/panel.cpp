#include "panel.h"

#include "frame_rate.h"

#include <imgui.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <utility>

Panel::Panel(std::string title, bool rt64, bool replay, MenuPage page, std::set<std::string> later, bool looks,
             bool fastCamera)
    : title(std::move(title)), rt64(rt64), replay(replay), current(page), later(std::move(later)), looks(looks),
      fastCamera(fastCamera) {}

std::set<std::string> nextStartRows(const char *text) {
    std::set<std::string> rows;
    std::string rest = text ? text : "";
    while (!rest.empty()) {
        const auto comma = rest.find(',');
        if (comma) rows.insert(rest.substr(0, comma));
        rest = comma == rest.npos ? "" : rest.substr(comma + 1);
    }
    return rows;
}

std::string Panel::supersampleNote(int choice, int chosen, int running, bool tooLittle, bool pack) {
    if (running < 1 || choice + 1 != chosen) return {};
    if (tooLittle) return pack ? "Too little card memory with this texture pack." : "Too little card memory, even when off.";
    if (running >= chosen) return {};
    return (running > 1 ? "Runs at " + std::to_string(running) + "x" : std::string("Runs off")) +
           (pack ? ": the texture pack needs card memory." : ": the card has too little memory.");
}

std::string Panel::resolutionText(int choice, int autoScale) {
    const int scale = choice ? choice : autoScale;
    const std::string multiple = std::to_string(scale) + "x", lines = std::to_string(scale * pictureLines) + " lines";
    if (choice) return multiple + " (" + lines + ")";
    return scale > 0 ? "Auto (" + multiple + ", " + lines + ")" : "Auto";
}

void Panel::style() {
    auto &io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard | ImGuiConfigFlags_NavEnableGamepad;
    io.ConfigNavCursorVisibleAlways = true;
    io.FontGlobalScale = 1.4f;
    auto &style = ImGui::GetStyle();
    style.WindowPadding = {20, 16};
    style.ItemSpacing = {10, 7};
    style.FramePadding = {8, 5};
    style.WindowRounding = 10;
    style.FrameRounding = 4;
    style.Colors[ImGuiCol_WindowBg] = {0.07f, 0.09f, 0.14f, 0.98f};
    style.Colors[ImGuiCol_NavCursor] = {1, 0.77f, 0.36f, 1};
}

// The slider of the frame rate shows the real rate of the display, and each position saves one even rate. A saved
// rate that the display cannot show exactly is shown as its nearest even rate, and nothing is saved until the player
// moves the slider.
static bool rate(const Setting &entry, int &value, const std::string &label, unsigned refresh) {
    const auto rates = evenFrameRates(refresh);
    const int shown = rates.empty() ? value : shownFrameRate(refresh, refreshStep(refresh, value));
    char text[32];
    std::snprintf(text, sizeof text, entry.format, shown);
    int position = int(std::find(rates.begin(), rates.end(), shown) - rates.begin());
    const int last = std::max(int(rates.size()) - 1, 0);
    if (!ImGui::SliderInt(label.c_str(), &position, 0, last, text,
                          ImGuiSliderFlags_AlwaysClamp | ImGuiSliderFlags_NoInput) || rates.empty()) return false;
    value = rates[std::clamp(position, 0, last)];
    return value != shown;
}

std::string Panel::label(const Setting &entry, bool rt64, bool replay, bool nextStart) {
    std::string text = entry.label;
    if (entry.needsRt64 && !rt64) text += " (RT64 only)";
    else if (entry.notInReplay && replay) text += " (play only)";
    else if (!entry.immediate || nextStart) text += " (next start)";
    return text;
}

std::string Panel::fastCameraReason(const Options &options) {
    if (!options.interpolation) return " (needs interpolation)";
    if (!options.freeCamera && !options.modernAiming) return " (needs modern controls)";
    return " (next start)";
}

// A list of sample counts. Choice i above 0 is 1 << i samples. The card may lack one: it stays in the
// list, so that the player sees it, but cannot be chosen.
static bool samples(const Setting &entry, int &value, const std::string &label, unsigned counts) {
    if (!ImGui::BeginCombo(label.c_str(), entry.choices.at(value))) return false;
    bool changed = false;
    for (int i = 0; i < int(entry.choices.size()); ++i) {
        const bool available = i == 0 || (counts & (1u << i));
        const bool selected = i == value;
        if (ImGui::Selectable(entry.choices[i], selected, available ? 0 : ImGuiSelectableFlags_Disabled) && !selected) {
            value = i;
            changed = true;
        }
        if (selected) ImGui::SetItemDefaultFocus();
    }
    ImGui::EndCombo();
    return changed;
}

// The rows of the Video page of RT64 play are wider, so that the longest text of Resolution is whole (32x is the largest
// scale of RT64). The label of that row then ends at the edge of the page.
static float rowWidth(bool video, bool rt64) {
    if (!video || !rt64) return 155;
    return ImGui::CalcTextSize(Panel::resolutionText(0, 32).c_str()).x + ImGui::GetStyle().FramePadding.x + ImGui::GetFrameHeight();
}

// The resolution with the lines of each choice. The saved values stay "auto" and "1x" to "7x".
static bool resolution(const Setting &entry, int &value, const std::string &label, int autoScale) {
    std::vector<std::string> texts;
    for (int i = 0; i < int(entry.choices.size()); ++i) texts.push_back(Panel::resolutionText(i, autoScale));
    std::vector<const char *> shown;
    for (const auto &text : texts) shown.push_back(text.c_str());
    return ImGui::Combo(label.c_str(), &value, shown.data(), int(shown.size()));
}

static bool edit(const Setting &entry, int &value, bool rt64, bool replay, bool nextStart, unsigned refresh,
                 unsigned counts, int autoScale, const std::string &reason = "") {
    const std::string label = Panel::label(entry, rt64, replay, nextStart) + reason;
    ImGui::SetNextItemWidth(rowWidth(menuPage(entry) == MenuPage::Video, rt64));
    switch (entry.type) {
    case Type::Toggle: {
        bool on = value != 0;
        if (!ImGui::Checkbox(label.c_str(), &on)) return false;
        value = on;
        return true;
    }
    case Type::Choice: {
        if (entry.sampleCounts) return samples(entry, value, label, counts);
        if (entry.value == &Options::resolution) return resolution(entry, value, label, autoScale);
        const auto &texts = entry.labels.empty() ? entry.choices : entry.labels;
        return ImGui::Combo(label.c_str(), &value, texts.data(), int(texts.size()));
    }
    case Type::Integer:
        if (entry.refreshRates) return rate(entry, value, label, refresh);
        return ImGui::SliderInt(label.c_str(), &value, entry.minimum, entry.maximum, entry.format,
                                ImGuiSliderFlags_AlwaysClamp);
    }
    return false;
}

// A smaller grey caption, so that the Video page keeps room.
static void caption(const std::string &text) {
    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, {10, 3});
    ImGui::SetWindowFontScale(0.85f);
    ImGui::TextWrapped("%s", text.c_str());
    ImGui::SetWindowFontScale(1.0f);
    ImGui::PopStyleVar();
    ImGui::PopStyleColor();
}

// ImGui scrolls to the row with the focus, but not to the note below it. Call this after the note. It scrolls once for
// each new note, so that the mouse wheel can scroll away from it, and never while a mouse button is down, because the row
// would move away from under the pointer.
void Panel::noteInView(bool focused) {
    if (!focused) return;
    rowFocused = true;
    const float end = ImGui::GetCursorPosY(), seen = std::exchange(noteEnd, end);
    // The place of the same note changes by a pixel with the scroll. A line of text is higher than 8 pixels.
    if (std::abs(end - seen) < 8 || ImGui::IsMouseDown(ImGuiMouseButton_Left)) return;
    if (end - ImGui::GetScrollY() > ImGui::GetWindowHeight()) ImGui::SetScrollHereY(1);
}

// The preset row. RT64 play shows Modern or Custom, and the list offers Modern. Custom is shown,
// never chosen: it is what any other change gives. Choosing Modern sends each of its rows, also one that already
// shows Modern's value (a launcher option such as --frame-rate display can run a value that the file does not hold),
// and never the renderer. Its label keeps "(next start)": Match refresh rate changes at once, but
// its other rows do not. Below it, how to start Original, with its label. N64 mode is Original:
// it shows that and the label, and offers nothing. Return true if the player chose Modern.
static bool presetRow(const Options &options, bool rt64) {
    if (!rt64) {
        caption(std::string("Preset: Original. ") + presetOriginalText);
        return false;
    }
    const Preset shown = presetOf(options);
    bool chosen = false;
    ImGui::SetNextItemWidth(rowWidth(true, rt64));
    if (ImGui::BeginCombo("Preset (next start)", shown == Preset::Modern ? "Modern" : "Custom")) {
        if (ImGui::Selectable("Modern", shown == Preset::Modern)) chosen = true;
        if (shown == Preset::Modern) ImGui::SetItemDefaultFocus();
        ImGui::EndCombo();
    }
    caption(std::string(presetOriginalStart) + " " + presetOriginalText);
    return chosen;
}

// ImGui hides the text of a list after "##", also in the closed box. It draws nothing for \r, so one between the two
// signs shows the whole name.
static std::string wholeName(std::string name) {
    for (size_t at = 0; (at = name.find("##", at)) != name.npos; at += 2) name.insert(at + 1, "\r");
    return name;
}

// The packs that the player has. A saved pack that is gone stays in the list, so that the row tells the
// truth, and the line below it gives the reason. The list opens with None. Below it, whether the pack gives only its
// pictures for text and menus: grey without a pack.
void Panel::packRow(const Options &options, const std::function<void(const Setting &, int)> &change) {
    ImGui::SetNextItemWidth(155);
    const std::string &now = options.texturePack;
    if (ImGui::BeginCombo("Texture pack", now.empty() ? "None" : wholeName(now).c_str())) {
        // None is always a choice: after --texture-pack none, the row shows None and the file still has a pack.
        if (ImGui::Selectable("None", now.empty())) chosenPack = "";
        if (now.empty()) ImGui::SetItemDefaultFocus();
        const bool gone = !now.empty() && std::find(packs.begin(), packs.end(), now) == packs.end();
        for (size_t i = 0; i < packs.size() + size_t(gone); ++i) {
            const std::string &name = i < packs.size() ? packs[i] : now;
            ImGui::PushID(int(i));
            const std::string label = wholeName(name) + (unconverted.count(name) ? " (convert)" : "");
            // The same pack is a choice too: the file can have another one after --texture-pack. After a problem, it is
            // another try.
            if (ImGui::Selectable(label.c_str(), name == now)) chosenPack = name;
            ImGui::PopID();
            if (name == now) ImGui::SetItemDefaultFocus();
        }
        ImGui::EndCombo();
    }
    const bool focused = ImGui::IsItemFocused();
    if (!packNote.empty()) caption(packNote);
    noteInView(focused);
    for (const auto &entry : settingsTable) {
        if (entry.value != &Options::packTextOnly) continue;
        int value = options.packTextOnly;
        ImGui::BeginDisabled(now.empty());
        const bool changed = edit(entry, value, true, false, false, 0, 0, 0);
        ImGui::EndDisabled();
        if (changed) change(entry, value);
    }
}

void Panel::turn(int step) {
    current = MenuPage(std::clamp(int(current) + step, 0, MENU_PAGES - 1));
}

// The tab row. It is one item, so that Up and Down pass it in one step and Left and Right stay on it.
void Panel::tabs() {
    const auto &style = ImGui::GetStyle();
    const ImVec2 at = ImGui::GetCursorScreenPos();
    const float width = ImGui::GetContentRegionAvail().x, height = ImGui::GetFrameHeight(), tab = width / MENU_PAGES;
    if (focusTabs) ImGui::SetKeyboardFocusHere();
    focusTabs = false;
    const bool pressed = ImGui::InvisibleButton("Pages", {width, height}, ImGuiButtonFlags_EnableNav);
    // The mouse is over the row. Without NoNavOverride, ImGui also says so for the focus of the controller or the
    // keyboard, wherever the mouse is.
    const bool hovered = ImGui::IsItemHovered(ImGuiHoveredFlags_NoNavOverride);
    const int under = hovered ? std::clamp(int((ImGui::GetMousePos().x - at.x) / tab), 0, MENU_PAGES - 1) : -1;
    // A press by the mouse selects the tab under it. A press by A or Enter does nothing.
    if (pressed && hovered && ImGui::IsMouseReleased(ImGuiMouseButton_Left)) current = MenuPage(under);
    if (ImGui::IsItemFocused()) {
        if (ImGui::IsKeyPressed(ImGuiKey_GamepadDpadLeft) || ImGui::IsKeyPressed(ImGuiKey_GamepadLStickLeft) ||
            ImGui::IsKeyPressed(ImGuiKey_LeftArrow))
            turn(-1);
        if (ImGui::IsKeyPressed(ImGuiKey_GamepadDpadRight) || ImGui::IsKeyPressed(ImGuiKey_GamepadLStickRight) ||
            ImGui::IsKeyPressed(ImGuiKey_RightArrow))
            turn(1);
    }
    auto *list = ImGui::GetWindowDrawList();
    for (int i = 0; i < MENU_PAGES; ++i) {
        const bool selected = i == int(current);
        const ImVec2 min{at.x + i * tab + 2, at.y}, max{at.x + (i + 1) * tab - 2, at.y + height};
        list->AddRectFilled(min, max, ImGui::GetColorU32(selected ? ImGuiCol_ButtonActive : i == under ?
                                                         ImGuiCol_ButtonHovered : ImGuiCol_Button),
                            style.FrameRounding);
        const ImVec2 size = ImGui::CalcTextSize(menuPageNames[i]);
        list->AddText({(min.x + max.x - size.x) / 2, (min.y + max.y - size.y) / 2},
                      ImGui::GetColorU32(selected ? ImGuiCol_Text : ImGuiCol_TextDisabled), menuPageNames[i]);
    }
}

// One size for every page, so that the panel keeps its place when the page changes. The width holds the longest label,
// "Frame interpolation (next start)", beside its control. The height
// fits a window of 648 pixels, the size of --window, and leaves room
// on each page for more rows (tests/panel_test.cpp, room()).
static constexpr float panelWidth = 530, panelHeight = 640;

static const char *const deviceNames[] = {"Controller", "Keyboard and mouse"};

// The width that shows the longest name of a device, button or key whole beside the arrow. One width for all rows, so
// that their labels stand in one column.
static float controlWidth() {
    float longest = 0;
    for (const char *text : deviceNames) longest = std::max(longest, ImGui::CalcTextSize(text).x);
    for (const auto &entry : settingsTable)
        if (entry.control >= 0)
            for (const char *text : entry.labels) longest = std::max(longest, ImGui::CalcTextSize(text).x);
    return longest + 2 * ImGui::GetStyle().FramePadding.x + ImGui::GetFrameHeight();
}

// The controls of one player: its controller, or for player 1 also its keyboard and mouse buttons. A
// change applies when the menu closes, and the file keeps it.
void Panel::controls(const Options &options, const std::function<void(const Setting &, int)> &change) {
    ImGui::TextUnformatted("Controls");
    ImGui::Separator();
    if (focus) ImGui::SetKeyboardFocusHere();
    focus = false;
    if (ImGui::Button("Back", {-1, 35})) {
        subpage = Page::Main;
        focus = true;
    }
    static const char *const players[] = {"1", "2", "3", "4"};
    const float width = controlWidth();
    ImGui::SetNextItemWidth(width);
    if (ImGui::Combo("Player", &player, players, PLAYERS)) device = 0;
    if (player == 0) {
        ImGui::SetNextItemWidth(width);
        ImGui::Combo("Device", &device, deviceNames, 2);
    }
    auto shown = [&](const Setting &entry) {
        if (entry.control < 0) return false;
        if (device == 1) return entry.control >= keyRow(0);
        return entry.control < keyRow(0) && entry.control / (N64_INPUTS + 1) == player;
    };
    for (const auto &entry : settingsTable) {
        if (!shown(entry)) continue;
        int value = options.at(entry);
        ImGui::SetNextItemWidth(width);
        const auto &texts = entry.labels.empty() ? entry.choices : entry.labels;
        if (ImGui::Combo(entry.label, &value, texts.data(), int(texts.size()))) change(entry, value);
    }
    ImGui::Separator();
    if (ImGui::Button("Reset to defaults", {-1, 35}))
        for (const auto &entry : settingsTable)
            if (shown(entry) && options.at(entry) != entry.initial) change(entry, entry.initial);
}

Panel::Action Panel::draw(const Options &options, bool fullscreen, const char *notice,
                          const std::function<void(const Setting &, int)> &change, unsigned refresh) {
    auto size = ImGui::GetIO().DisplaySize;
    ImGui::GetBackgroundDrawList()->AddRectFilled({0, 0}, size, IM_COL32(0, 0, 0, 144));
    ImGui::SetNextWindowPos({size.x / 2, size.y / 2}, ImGuiCond_Always, {0.5f, 0.5f});
    ImGui::SetNextWindowSize({std::min(panelWidth, size.x), std::min(confirm ? 138.f : panelHeight, size.y)});
    // The controls of each player open at their top. In a small window, the page with their button can be scrolled.
    if (focus && subpage == Page::Controls) ImGui::SetNextWindowScroll({-1, 0});
    ImGui::Begin("Sloprano 64", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                                        ImGuiWindowFlags_NoSavedSettings);
    Action action = Action::None;
    // A shoulder button that is down when the panel opens is not a press: the player may hold R and press Back. Each
    // turns the page only after the controller showed it up once.
    if (ImGui::GetIO().BackendFlags & ImGuiBackendFlags_HasGamepad) {
        shoulderUp[0] |= !ImGui::IsKeyDown(ImGuiKey_GamepadL1);
        shoulderUp[1] |= !ImGui::IsKeyDown(ImGuiKey_GamepadR1);
    }
    if (subpage == Page::Controls && !confirm) {
        controls(options, change);
    } else if (confirm) {
        ImGui::TextUnformatted(replay ? "Stop the replay?" : "Quit the game?");
        ImGui::Separator();
        if (focus) ImGui::SetKeyboardFocusHere();
        focus = false;
        if (ImGui::Button("No", {170, 36})) {
            confirm = false;
            focus = true;
        }
        ImGui::SameLine();
        if (ImGui::Button("Yes", {170, 36})) action = Action::Quit;
    } else {
        // LB and RB, or Q and E, change the page, but not while a slider or a list takes the input.
        if (!ImGui::IsAnyItemActive() && !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId)) {
            const bool forward = (shoulderUp[1] && ImGui::IsKeyPressed(ImGuiKey_GamepadR1, false)) ||
                                 ImGui::IsKeyPressed(ImGuiKey_E, false);
            const bool back = (shoulderUp[0] && ImGui::IsKeyPressed(ImGuiKey_GamepadL1, false)) ||
                              ImGui::IsKeyPressed(ImGuiKey_Q, false);
            const int step = forward - back;
            const MenuPage before = current;
            turn(step);
            if (current != before) focusTabs = true;
        }
        ImGui::TextUnformatted(title.c_str());
        static const char hint[] = "LB / RB or Q / E";
        ImGui::SameLine(ImGui::GetWindowWidth() - ImGui::GetStyle().WindowPadding.x - ImGui::CalcTextSize(hint).x);
        ImGui::TextDisabled("%s", hint);
        ImGui::Separator();
        if (focus) ImGui::SetKeyboardFocusHere();
        focus = false;
        if (ImGui::Button("Resume", {-1, 35})) action = Action::Resume;
        tabs();
        ImGui::Separator();
        // The rows of the page, in the order of the table. Rows that are not in the table go before them (the preset
        // row first on Video) or after them (Quit on Game; the button to the controls of each player on Controls).
        // The rows of the controls themselves are on their own page (controls()).
        if (current == MenuPage::Video && presetRow(options, rt64)) {
            for (const auto &[value, number] : presetValues(Preset::Modern)) {
                for (const auto &entry : settingsTable)
                    if (entry.value == value) change(entry, number);
            }
        }
        rowFocused = false;
        for (const auto &entry : settingsTable) {
            if (rt64 ? entry.needsN64 : entry.rt64Menu) continue;
            if (menuPage(entry) != current || entry.control >= 0 || entry.value == &Options::packTextOnly) continue;
            int value = entry.value == &Options::fullscreen ? int(fullscreen) : options.at(entry);
            if (entry.value == &Options::bestModel && replay) continue; // No recording carries it.
            // The frame rate needs a known display with more than one even rate, and Match refresh rate off.
            const bool fixed = entry.refreshRates ? looks || options.frameRateMatch || evenFrameRates(refresh).size() < 2 :
                                                    looks && entry.value == &Options::frameRateMatch;
            // The aiming dot belongs to the modern aiming.
            const bool noAim = entry.value == &Options::aimingDot && !options.modernAiming;
            const bool noFast = entry.value == &Options::fastCamera && !fastCamera;
            ImGui::BeginDisabled((entry.needsRt64 && !rt64) || (entry.notInReplay && replay) || fixed || noAim || noFast);
            bool changed = edit(entry, value, rt64, replay, nextStart(entry), refresh, sampleCounts, autoScale,
                                noFast && rt64 && !replay ? fastCameraReason(options) : "");
            const bool focused = ImGui::IsItemFocused();
            if (rt64 && entry.value == &Options::supersampling) {
                const std::string note = supersampleNote(value, supersample[0], supersample[1], supersample[2],
                                                         supersample[3]);
                if (!note.empty()) caption(note);
            }
            ImGui::EndDisabled();
            if (changed) change(entry, value);
            if (entry.value == &Options::recordSessions)
                caption(rt64 ? recordModernText : std::string(recordText) + " " + recordN64Text);
            if (entry.value == &Options::freeCamera) caption(freeCameraText);
            if (entry.value == &Options::aimingDot) caption(aimingDotText);
            if (entry.value == &Options::recordSessions && rt64 && options.bestModel) caption(recordBestModelText);
            if (entry.value == &Options::bestModel) caption(bestModelText);
            if (entry.refreshRates && rt64)
                ImGui::TextDisabled("%s", refreshText(refresh, options.frameRateMatch ? 1 :
                                                      refreshStep(refresh, options.frameRate), looks).c_str());
            noteInView(focused);
        }
        if (current == MenuPage::Game && rt64) packRow(options, change); // The Video page has no room for one more row.
        if (current == MenuPage::Controls) {
            if (rt64) {
                // One row, so that the page needs no more room for the second button.
                const float half = (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x) / 2;
                const bool classic = ImGui::Button("Classic layout", {half, 35});
                bool focused = ImGui::IsItemFocused();
                ImGui::SameLine();
                const bool modern = ImGui::Button("Modern layout", {-1, 35});
                focused |= ImGui::IsItemFocused();
                caption(layoutText);
                noteInView(focused);
                if (classic || modern)
                    for (const auto &[entry, value] : classic ? classicLayout(options) : modernLayout(options))
                        if (options.at(*entry) != value) change(*entry, value);
            }
            if (ImGui::Button("Controls of each player", {-1, 35})) {
                subpage = Page::Controls;
                focus = true;
            }
        }
        if (!rowFocused) noteEnd = 0;
        if (current == MenuPage::Game) {
            ImGui::Separator();
            if (ImGui::Button(replay ? "Stop replay" : "Quit", {-1, 35})) {
                confirm = true;
                focus = true;
            }
        }
        if (notice) {
            ImGui::Separator();
            ImGui::TextUnformatted(notice);
        }
    }
    ImGui::End();
    return action;
}
