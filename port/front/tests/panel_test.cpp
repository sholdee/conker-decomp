// The menu panel in both play modes, without a window, an SDL backend or a GPU.
#include "menu_font.h"
#include "pack_name.h"
#include "panel.h"

#include <imgui.h>
#include <imgui_internal.h> // the item with the focus, and its place
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#define REQUIRE(test) do { if (!(test)) throw std::runtime_error(#test); } while (0)

struct Run {
    Panel panel;
    Options options;
    std::vector<std::pair<const Setting *, int>> changes;
    Panel::Action action = Panel::Action::None;
    float scroll = 0, scrollX = 0; // how far the page can go
    float scrolled = 0;            // where it is
    float used = 0, height = 0, width = 0; // the height of the content, and the size of the panel
    ImVec2 at;                  // the top left corner of the panel

    unsigned refresh;

    Run(bool rt64, bool replay, unsigned refresh = 240, int rate = 60, int match = 0,
        MenuPage page = MenuPage::Video, bool looks = false, bool fast = false)
        : panel("Panel test", rt64, replay, page, {}, looks, fast), refresh(refresh) {
        options.frameRate = rate;
        options.frameRateMatch = match;
        ImGui::CreateContext();
        addMenuFont();
        Panel::style();
        auto &io = ImGui::GetIO();
        io.DisplaySize = {876, 648};
        io.DeltaTime = 1 / 60.f;
        io.BackendFlags |= ImGuiBackendFlags_HasGamepad;
        unsigned char *pixels;
        int width, height;
        io.Fonts->GetTexDataAsRGBA32(&pixels, &width, &height);
        for (int i = 0; i < 3; ++i) frame();
    }
    ~Run() { ImGui::DestroyContext(); }

    void frame() {
        ImGui::NewFrame();
        action = panel.draw(options, options.fullscreen, "A notice", [&](const Setting &entry, int value) {
            options.at(entry) = value;
            changes.push_back({&entry, value});
        }, refresh);
        ImGui::Begin("Sloprano 64"); // Continue the same window, only to read its layout.
        scroll = ImGui::GetScrollMaxY();
        scrolled = ImGui::GetScrollY();
        const auto &style = ImGui::GetStyle();
        used = ImGui::GetCursorPosY() - style.ItemSpacing.y + style.WindowPadding.y;
        height = ImGui::GetWindowHeight();
        width = ImGui::GetWindowWidth();
        at = ImGui::GetWindowPos();
        scrollX = ImGui::GetScrollMaxX();
        ImGui::End();
        ImGui::Render();
    }
    Panel::Action tap(ImGuiKey key) {
        ImGui::GetIO().AddKeyEvent(key, true);
        frame();
        auto first = action;
        ImGui::GetIO().AddKeyEvent(key, false);
        frame();
        auto result = first != Panel::Action::None ? first : action;
        frame();
        return result;
    }
    // A click of the left mouse button at x, y in the panel.
    Panel::Action click(float x, float y) {
        auto &io = ImGui::GetIO();
        io.AddMousePosEvent(at.x + x, at.y + y);
        frame();
        io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
        frame();
        io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
        frame();
        auto result = action;
        frame();
        return result;
    }
    // The item with the focus is the button with this label.
    bool on(const char *label) const {
        return ImGui::GetCurrentContext()->NavId == ImGui::FindWindowByName("Sloprano 64")->GetID(label);
    }
    // The place of the item with the focus on the screen.
    ImRect place() const {
        auto *window = ImGui::FindWindowByName("Sloprano 64");
        return ImGui::WindowRectRelToAbs(window, window->NavRectRel[0]);
    }
    std::string keys() const {
        std::string text;
        for (auto [entry, value] : changes) text += std::string(entry->key) + " ";
        return text;
    }
};

constexpr auto down = ImGuiKey_GamepadDpadDown, up = ImGuiKey_GamepadDpadUp, left = ImGuiKey_GamepadDpadLeft,
               right = ImGuiKey_GamepadDpadRight, a = ImGuiKey_GamepadFaceDown, lb = ImGuiKey_GamepadL1,
               rb = ImGuiKey_GamepadR1;

static const char *name(MenuPage page) {
    return menuPageNames[int(page)];
}

// Press A on each row of a page, from the top. Return the keys that changed. The Game page ends with Quit.
static std::string rows(bool rt64, MenuPage page, int count) {
    Run run(rt64, false, 240, 60, 0, page);
    if (run.scroll || run.scrollX)
        std::printf("rt64=%d %s: %.0f pixels do not fit down, %.0f across\n", rt64, name(page), run.scroll, run.scrollX);
    REQUIRE(run.scroll == 0); // Every row and the notice fit.
    REQUIRE(run.scrollX == 0); // Each label fits beside its control, with its "(next start)" note.
    REQUIRE(run.panel.page() == page);
    REQUIRE(run.tap(down) == Panel::Action::None); // Resume to the tab row
    // Past the preset row of RT64 play, which presets() tests.
    if (rt64 && page == MenuPage::Video) REQUIRE(run.tap(down) == Panel::Action::None);
    for (int i = 0; i < count; ++i) {
        REQUIRE(run.tap(down) == Panel::Action::None);
        size_t before = run.changes.size();
        REQUIRE(run.tap(a) == Panel::Action::None);
        if (run.changes.size() == before) { // Left moves a slider, and Up a list.
            run.tap(left);
            if (run.changes.size() == before) run.tap(up);
            run.tap(a);
        }
        REQUIRE(run.changes.size() > before);
    }
    REQUIRE(run.panel.page() == page);
    const auto keys = run.keys();
    if (page != MenuPage::Game) return keys;
    // The next row is Quit, in RT64 play after Texture pack (packs()). It asks first, and No has the focus.
    if (rt64) run.tap(down);
    run.tap(down);
    REQUIRE(run.tap(a) == Panel::Action::None);
    REQUIRE(run.scroll == 0);
    REQUIRE(run.tap(right) == Panel::Action::None);
    REQUIRE(run.tap(a) == Panel::Action::Quit);
    return keys;
}

// The frame rate slider of RT64 play moves over the even rates of the display. Return each change as
// "key=value", after Down to the tab row, to the preset row and to Fullscreen, two more Downs and the given taps.
static std::string rates(unsigned refresh, int rate, int match, std::initializer_list<ImGuiKey> keys,
                         bool looks = false) {
    Run run(true, false, refresh, rate, match, MenuPage::Video, looks);
    REQUIRE(run.scroll == 0 && run.scrollX == 0);
    for (int i = 0; i < 5; ++i) run.tap(down);
    for (auto key : keys) run.tap(key);
    std::string text;
    for (auto [entry, value] : run.changes) text += std::string(entry->key) + "=" + entry->text(value) + " ";
    std::printf("%u Hz, saved %d: %s\n", refresh, rate, text.c_str());
    return text;
}

// The multisampling row of RT64 play, below Resolution, on a card with the given sample counts. Open the
// list, then press the given taps. Return each change as "key=value".
static std::string samples(unsigned counts, std::initializer_list<ImGuiKey> keys) {
    Run run(true, false);
    run.panel.setSampleCounts(counts);
    REQUIRE(run.scroll == 0);
    // Down to the tab row and the preset row, then past the six rows above Multisampling.
    for (int i = 0; i < 9; ++i) run.tap(ImGuiKey_GamepadDpadDown);
    run.tap(ImGuiKey_GamepadFaceDown);
    for (auto key : keys) run.tap(key);
    std::string text;
    for (auto [entry, value] : run.changes) text += std::string(entry->key) + "=" + entry->text(value) + " ";
    std::printf("sample counts %u: %s\n", counts, text.c_str());
    return text;
}

// The middle of a tab, relative to the panel of run: below the title, a separator and Resume.
static ImVec2 tabMiddle(const Run &run, int page) {
    const auto &style = ImGui::GetStyle();
    const float y = style.WindowPadding.y + ImGui::GetTextLineHeightWithSpacing() + 1 + style.ItemSpacing.y + 35 +
                    style.ItemSpacing.y + ImGui::GetFrameHeight() / 2;
    const float width = run.width - 2 * style.WindowPadding.x;
    return {style.WindowPadding.x + width * (page + 0.5f) / MENU_PAGES, y};
}

// Whether a tab in the last frame has the hover colour of a button. y is the middle of the tab row on the screen.
static bool hoverColour(float y) {
    const ImU32 colour = ImGui::GetColorU32(ImGuiCol_ButtonHovered);
    const ImDrawData *data = ImGui::GetDrawData();
    for (int i = 0; i < data->CmdListsCount; ++i)
        for (const auto &vertex : data->CmdLists[i]->VtxBuffer)
            if (vertex.col == colour && std::abs(vertex.pos.y - y) <= ImGui::GetFrameHeight() / 2) return true;
    return false;
}

// The pages. Run the taps from the open menu, then return the page and each changed key.
static std::string pages(bool replay, std::initializer_list<ImGuiKey> keys, MenuPage start = MenuPage::Video) {
    Run run(true, replay, 240, 60, 0, start);
    for (auto key : keys) REQUIRE(run.tap(key) == Panel::Action::None);
    std::string text = std::string(name(run.panel.page())) + ": " + run.keys();
    std::printf("pages: %s\n", text.c_str());
    return text;
}

// The room of each page. The menu must fit a window of 876 x 648 pixels, the size of --window. Each
// page must also keep room for the rows that planned changes add to it: a row is a frame and the spacing below
// it, and a caption is its lines of text at 0.85 of the font size with a spacing of 3 pixels.
static void room() {
    struct Planned {
        bool rt64;
        MenuPage page;
        int rows, lines;
        const char *what;
    };
    static const Planned planned[] = {
        // The rows Multisampling, Supersampling and Resolution, and the preset row and
        // its caption are there now. N64 mode leaves out the rows of RT64 only (rt64Menu) and shows only the caption.
        {true, MenuPage::Video, 0, 0, "no planned change"},
        {false, MenuPage::Video, 0, 0, "no planned change"},
        // The rows Music, Effects and Speech are in the table now.
        // Invert camera and Rumble are in the table, and the button to the controls of each player
        // is on the page. Those controls keep their own page with Back (it scrolls: 18 inputs and a dead zone
        // do not fit any window of 648 pixels). No planned change adds a row here.
        {true, MenuPage::Controls, 0, 0, "none"},
        {false, MenuPage::Controls, 0, 0, "none"},
        {true, MenuPage::Camera, 0, 0, "none"},
        {false, MenuPage::Camera, 0, 0, "none"},
        {true, MenuPage::Game, 1, 0, "one more game action"},
        {false, MenuPage::Game, 1, 0, "one more game action"},
    };
    for (const auto &[rt64, page, rows, lines, what] : planned) {
        Run run(rt64, false, 240, 60, 0, page);
        const float pitch = ImGui::GetFrameHeightWithSpacing();
        const float need = rows * pitch + lines * ImGui::GetFontSize() * 0.85f + (lines ? 3 : 0);
        const float free = run.height - run.used;
        std::printf("room: %s %-8s panel %.1f of 648, content %.1f, free %.1f (%.2f rows of %.1f); the planned changes "
                    "need %.1f, %.1f left (%s)\n", rt64 ? "RT64" : "N64 ", name(page), run.height, run.used, free,
                    free / pitch, pitch, need, free - need, what);
        REQUIRE(run.scroll == 0 && run.height <= 648);
        REQUIRE(free >= need);
    }
    // A replay adds a text to the labels of the rows that it disables. They still fit the width.
    for (int page = 0; page < MENU_PAGES; ++page) {
        Run run(true, true, 240, 60, 0, MenuPage(page));
        std::printf("room: RT64 %-8s in a replay: %.1f pixels too wide\n", name(MenuPage(page)), run.scrollX);
        REQUIRE(run.scroll == 0 && run.scrollX == 0);
    }
    // The line that even 1x does not fit the card, with a notice below it (for example a failed save).
    // The Video page of RT64 play must still fit.
    {
        Run run(true, false);
        run.options.supersampling = 3;
        run.panel.setSupersample(4, 1, true);
        for (int i = 0; i < 3; ++i) run.frame();
        REQUIRE(!Panel::supersampleNote(3, 4, 1, true).empty());
        const float without = run.used;
        run.panel.setSupersample(4, 1, true, true); // The line that names the texture pack is no longer.
        for (int i = 0; i < 3; ++i) run.frame();
        REQUIRE(run.used <= without);
        std::printf("room: RT64 Video with the card memory line: panel %.1f of 648, content %.1f\n", run.height,
                    run.used);
        REQUIRE(run.scroll == 0 && run.height <= 648 && run.height - run.used >= 0);
    }
}

// The row "Texture pack", after the rows of the table on the Game page. Open the list, press the
// taps, and return the pack that the player chose, "None" for no pack and "-" for no change.
static std::string pack(const std::string &saved, std::vector<std::string> names, std::initializer_list<ImGuiKey> keys,
                        const char *note = "") {
    Run run(true, false, 240, 60, 0, MenuPage::Game);
    run.options.texturePack = saved;
    run.panel.setPacks(std::move(names), note);
    // Down to the tab row, then past the four rows of the table.
    for (int i = 0; i < 6; ++i) run.tap(down);
    run.tap(a);
    for (auto key : keys) run.tap(key);
    REQUIRE(run.changes.empty());
    const auto chosen = run.panel.takePack();
    REQUIRE(!run.panel.takePack());
    const std::string text = !chosen ? "-" : chosen->empty() ? "None" : *chosen;
    std::printf("texture pack from \"%s\": %s\n", saved.c_str(), text.c_str());
    return text;
}

static void packs() {
    const std::vector<std::string> two = {"Colors", "Grid.rtz"};
    REQUIRE(pack("", two, {down, a}) == "Colors");
    REQUIRE(pack("", two, {down, down, a}) == "Grid.rtz");
    REQUIRE(pack("", two, {a}) == "None"); // None is always a choice: the file can have a pack that the row does not show.
    REQUIRE(pack("Colors", two, {ImGuiKey_GamepadDpadUp, a}) == "None");
    // The same pack is a choice too: after --texture-pack, the file can have another one.
    REQUIRE(pack("Grid.rtz", two, {a}) == "Grid.rtz");
    REQUIRE(pack("Grid.rtz", two, {ImGuiKey_GamepadFaceRight}) == "-"); // B closes the list
    // A saved pack that is gone stays in the list after the others.
    REQUIRE(pack("Gone", two, {a}) == "Gone");
    REQUIRE(pack("Gone", two, {ImGuiKey_GamepadDpadUp, a}) == "Grid.rtz");
    REQUIRE(pack("", {}, {a}) == "None");
    // With a line below the row too: another try.
    REQUIRE(pack("Colors", two, {a}, "Not used: it is missing.") == "Colors");
    // "Text and menus only" is the row below: one change with a pack, none without.
    for (const char *saved : {"", "Colors"}) {
        Run run(true, false, 240, 60, 0, MenuPage::Game);
        run.options.texturePack = saved;
        run.panel.setPacks(two, "");
        for (int i = 0; i < 7; ++i) run.tap(down);
        run.tap(a);
        std::printf("text and menus only with \"%s\": %zu changes\n", saved, run.changes.size());
        REQUIRE(run.changes.size() == (*saved ? 1 : 0));
        if (*saved) REQUIRE(run.changes[0].first->value == &Options::packTextOnly && run.changes[0].second == 1);
        REQUIRE(!run.panel.takePack());
    }
    // A name with ## is whole in the box and in the list, as any other name of the same length, and the choice is the name itself.
    {
        int boxes[2], lists[2], k = 0;
        for (const std::string name : {"a##b###c", "axxbxxxc"}) {
            Run run(true, false, 240, 60, 0, MenuPage::Game);
            run.options.texturePack = name;
            run.panel.setPacks({name, "Other"}, "");
            for (int i = 0; i < 5; ++i) run.tap(down);
            // The letters of each kind: # and x have one quad each.
            boxes[k] = ImGui::GetDrawData()->TotalVtxCount;
            run.tap(a);
            run.frame();
            lists[k++] = ImGui::GetDrawData()->TotalVtxCount;
            for (auto key : {down, a, a, up, a}) {
                run.tap(key);
                if (const auto other = run.panel.takePack()) run.options.texturePack = *other;
            }
            REQUIRE(run.options.texturePack == name);
        }
        std::printf("a pack name with ##: %d and %d vertices, with the list %d and %d\n", boxes[0], boxes[1], lists[0], lists[1]);
        REQUIRE(boxes[0] == boxes[1] && lists[0] == lists[1]);
    }
    // N64 mode has no such row, and its page has no more in it than before.
    float used[2];
    for (int k = 0; k < 2; ++k) {
        Run run(false, false, 240, 60, 0, MenuPage::Game);
        run.options.texturePack = k ? "Colors" : "";
        if (k) run.panel.setPacks(two, "A note");
        for (int i = 0; i < 3; ++i) run.frame();
        used[k] = run.used;
    }
    REQUIRE(used[0] == used[1]);
    // A pack that the launcher converts first has a mark in the list, and the choice is its name.
    {
        Run old(true, false, 240, 60, 0, MenuPage::Game);
        old.panel.setPacks({"Colors", "Old"}, "", {"Old"});
        for (int i = 0; i < 6; ++i) old.tap(down);
        for (auto key : {a, down, down, a}) old.tap(key);
        REQUIRE(old.panel.takePack() == std::optional<std::string>("Old"));
    }
    // The page fits with the longest name, a reason of two lines, and the line that Record sessions has with the best model.
    Run run(true, false, 240, 60, 0, MenuPage::Game);
    run.options.bestModel = 1;
    run.options.texturePack = std::string(PACK_NAME_BYTES, 'W');
    run.panel.setPacks({run.options.texturePack}, "Not used: it is made for a newer version of RT64. The original textures stay.");
    for (int i = 0; i < 3; ++i) run.frame();
    std::printf("room: RT64 Game with a texture pack: panel %.1f of 648, content %.1f\n", run.height, run.used);
    REQUIRE(run.scroll == 0 && run.scrollX == 0 && run.height <= 648 && run.height - run.used >= 0);
}

// The rows of the table on the Controls page of RT64 play: the button to the controls of each player follows them.
static int controlsRows() {
    int count = 0;
    for (const auto &entry : settingsTable)
        count += !entry.needsN64 && entry.control < 0 && menuPage(entry) == MenuPage::Controls;
    return count;
}

// The controls of each player: from the Controls page, Down to the tab row, past its rows to the button,
// then A. Return each change as "section.key=value".
static std::string controlKeys(Run &run) {
    std::string text;
    for (auto [entry, value] : run.changes)
        text += std::string(entry->section) + "." + entry->key + "=" + entry->text(value) + " ";
    return text;
}
static void openControls(Run &run) {
    // Resume, the tab row, the rows and the row of "Classic layout" and "Modern layout" come before it.
    for (int i = 0; i < controlsRows() + 2; ++i) REQUIRE(run.tap(down) == Panel::Action::None);
    REQUIRE(run.tap(down) == Panel::Action::None);
    REQUIRE(run.tap(a) == Panel::Action::None);
    REQUIRE(run.changes.empty());
}
static std::string playerControls(std::initializer_list<ImGuiKey> keys, void (*setup)(Options &) = nullptr) {
    Run run(true, false, 240, 60, 0, MenuPage::Controls);
    if (setup) setup(run.options);
    openControls(run);
    for (auto key : keys) REQUIRE(run.tap(key) == Panel::Action::None);
    std::string text = controlKeys(run);
    std::printf("controls: %s\n", text.c_str());
    return text;
}

// "Classic layout" and "Modern layout" stand side by side. The D-pad and the arrow keys reach both from the rows around them,
// also in a window so low that the page scrolls, and with the focus on either, the note below them is in view.
static void layoutButtons() {
    const char *const classic = "Classic layout", *const modern = "Modern layout", *const each = "Controls of each player";
    struct Keys { ImGuiKey down, up, left, right, press; };
    for (const ImVec2 window : {ImVec2{640, 200}, ImVec2{640, 480}, ImVec2{876, 648}})
        for (const Keys &key : {Keys{down, up, left, right, a}, Keys{ImGuiKey_DownArrow, ImGuiKey_UpArrow, ImGuiKey_LeftArrow,
                                                                     ImGuiKey_RightArrow, ImGuiKey_Enter}}) {
            Run run(true, false, 240, 60, 0, MenuPage::Controls);
            ImGui::GetIO().DisplaySize = window;
            for (int i = 0; i < 2; ++i) run.frame();
            REQUIRE((run.scroll > 0) == (window.y < 480) && run.scrollX == 0);
            ImRect places[2];
            // Press a key. The focus is then on this button, and the button and the note are in view.
            const auto go = [&](ImGuiKey step, const char *label) {
                REQUIRE(run.tap(step) == Panel::Action::None);
                for (int i = 0; i < 3; ++i) run.frame();
                if (!run.on(label))
                    throw std::runtime_error(std::string(ImGui::GetKeyName(step)) + " in a window of " +
                                             std::to_string(int(window.y)) + " lines does not go to " + label);
                const ImRect at = places[label == modern] = run.place();
                const float note = at.Max.y + ImGui::GetStyle().ItemSpacing.y + 0.85f * ImGui::CalcTextSize(layoutText).y;
                if (at.Min.y < run.at.y || note > run.at.y + run.height)
                    throw std::runtime_error(std::string("not in view: ") + label);
                // The label is whole in its button.
                REQUIRE(ImGui::CalcTextSize(label).x + 2 * ImGui::GetStyle().FramePadding.x <= at.GetWidth());
            };
            const auto leave = [&](ImGuiKey step, const char *label) {
                REQUIRE(run.tap(step) == Panel::Action::None);
                for (int i = 0; i < 3; ++i) run.frame();
                REQUIRE(run.on(label));
            };
            const char *const row = "Rumble (next start)";
            for (int i = 0; i < controlsRows() + 1; ++i) run.tap(key.down);
            REQUIRE(run.on(row));
            go(key.down, classic);
            go(key.right, modern);
            // One row: the same height and width, and only the space of the style between them.
            REQUIRE(places[0].Min.y == places[1].Min.y && places[0].Max.y == places[1].Max.y);
            REQUIRE(std::abs(places[0].GetWidth() - places[1].GetWidth()) <= 1);
            REQUIRE(std::abs(places[1].Min.x - places[0].Max.x - ImGui::GetStyle().ItemSpacing.x) <= 1);
            go(key.left, classic);
            leave(key.down, each);
            go(key.up, classic); // Up and Down keep the side of the row.
            leave(key.up, row);
            go(key.down, classic);
            go(key.right, modern);
            leave(key.down, each);
            go(key.up, modern);
            leave(key.up, row);
            REQUIRE(run.changes.empty());
            // Classic does nothing with the defaults, and it takes back all of Modern.
            const Options before = run.options;
            // From the top of the page, also Modern brings the note into view.
            for (int i = 0; i < controlsRows() + 1; ++i) run.tap(key.up);
            REQUIRE(run.on("Resume"));
            const float top = run.scrolled;
            for (int i = 0; i < controlsRows() + 1; ++i) run.tap(key.down);
            go(key.down, modern);
            REQUIRE((run.scrolled > top) == (run.scroll > 0));
            go(key.left, classic);
            run.tap(key.press);
            REQUIRE(run.changes.empty());
            go(key.right, modern);
            run.tap(key.press);
            REQUIRE(run.changes.size() == std::size_t(4 * PLAYERS + 2));
            go(key.left, classic);
            run.tap(key.press);
            REQUIRE(run.changes.size() == std::size_t(2 * (4 * PLAYERS + 2)) && run.options.controls == before.controls);
            // The mouse.
            if (run.scroll == 0)
                for (const int button : {1, 0}) {
                    const std::size_t count = run.changes.size();
                    const ImVec2 middle = places[button].GetCenter();
                    run.click(middle.x - run.at.x, middle.y - run.at.y);
                    REQUIRE(run.changes.size() == count + 4 * PLAYERS + 2);
                    REQUIRE((run.options.controls == before.controls) == !button);
                }
        }
    // N64 mode has neither: after its rows comes the button to the controls of each player, alone in its row.
    Run run(false, false, 240, 60, 0, MenuPage::Controls);
    for (int i = 0; i < 10 && !run.on(each); ++i) {
        run.tap(down);
        for (auto key : {right, left}) {
            if (i) run.tap(key); // not on the tab row, where they change the page
            REQUIRE(!run.on(classic) && !run.on(modern));
        }
    }
    REQUIRE(run.on(each) && run.changes.empty());
}

// The modern controls: their rows are on the Camera page of RT64 play for each player, and the
// buttons "Classic layout" and "Modern layout" are on its Controls page. N64 mode leaves them out.
static void modernMenu() {
    {
        // The two layout buttons follow the rows, "Modern layout" on the right: one change for each input that it moves. After an
        // older button (C left on X, C right on RB) or another choice, one press also brings L, C left and C right back.
        for (const bool older : {false, true}) {
            Run run(true, false, 240, 60, 0, MenuPage::Controls);
            if (older)
                for (const char *text : {"player1.l=none", "player1.c_left=x", "player1.c_right=rightshoulder"})
                    REQUIRE(run.options.set(text));
            for (int i = 0; i < controlsRows() + 2; ++i) run.tap(down);
            run.tap(right);
            REQUIRE(run.changes.empty() && run.tap(a) == Panel::Action::None);
            const auto text = controlKeys(run);
            REQUIRE(text.find(older ? "player1.z=righttrigger player1.l=leftshoulder player1.r=lefttrigger player1.c_up=y "
                                      "player1.c_down=rightstick player1.c_left=-rightx player1.c_right=+rightx player2.z=" :
                                      "player1.z=righttrigger player1.r=lefttrigger player1.c_up=y "
                                      "player1.c_down=rightstick player2.z=") == 0);
            REQUIRE(run.changes.size() == std::size_t(4 * PLAYERS + 2 + 3 * older));
            REQUIRE(text.find("player1.key_z=mouse_left player1.key_r=mouse_right ") != text.npos);
            for (const auto &[entry, value] : modernLayout(run.options)) REQUIRE(run.options.at(*entry) == value);
        }
    }
    layoutButtons();
    for (const ImVec2 window : {ImVec2{640, 480}, ImVec2{876, 648}}) {
        {
            // The Controls page has room for its buttons and the note between them, also in a small window.
            Run run(true, false, 240, 60, 0, MenuPage::Controls);
            ImGui::GetIO().DisplaySize = window;
            for (int i = 0; i < 2; ++i) run.frame();
            REQUIRE(run.scroll == 0 && run.scrollX == 0);
            const float room = run.width - 2 * ImGui::GetStyle().WindowPadding.x;
            std::printf("layout note: %.0f of %.0f pixels\n", 0.85f * ImGui::CalcTextSize(layoutText).x, room);
            REQUIRE(0.85f * ImGui::CalcTextSize(layoutText).x <= room);
            for (const char *tab : menuPageNames) REQUIRE(ImGui::CalcTextSize(tab).x <= room / MENU_PAGES - 4);
        }
        // Fast camera response, the row above the aiming dot. The session decides: without interpolation or without a
        // modern control at the start, the row is disabled with the reason in its label, whatever the rows of the next start have.
        // Each reason fits in both windows.
        for (const int reason : {0, 1, 2, 3}) {
            const bool fast = !reason;
            Run camera(true, false, 240, 60, 0, MenuPage::Camera, true, fast);
            camera.options.interpolation = reason != 1;
            camera.options.freeCamera = reason == 3; // 2: no modern control, 3: from the next start on
            ImGui::GetIO().DisplaySize = window;
            for (int i = 0; i < 2; ++i) camera.frame();
            for (int i = 0; i < 12; ++i) REQUIRE(camera.tap(down) == Panel::Action::None);
            for (int i = 0; i < 3; ++i) camera.frame();
            std::printf("fast camera response, reason %d: %.0f of %.0f pixels in a window of %.0fx%.0f\n", reason, camera.scrolled,
                        camera.scroll, window.x, window.y);
            if (camera.scrollX) std::printf("%.0f pixels too wide\n", camera.scrollX);
            REQUIRE((camera.scroll > 0) == (window.y < 648) && camera.scrollX == 0);
            for (int i = 0; i < 2; ++i) REQUIRE(camera.tap(a) == Panel::Action::None);
            REQUIRE(camera.keys() == (fast ? "fast_camera_response fast_camera_response " : "look_mouse_invert_y look_mouse_invert_y "));
            if (fast) REQUIRE(camera.changes[0].second == 0 && camera.changes[1].second == 1); // On at first.
        }
        // The aiming dot is the last row of the Camera page. It can be chosen only with the modern aiming. Its
        // note is in view with the focus on the row.
        for (const bool aiming : {false, true}) {
            Run camera(true, false, 240, 60, 0, MenuPage::Camera);
            camera.options.modernAiming = aiming;
            ImGui::GetIO().DisplaySize = window;
            for (int i = 0; i < 2; ++i) camera.frame();
            for (int i = 0; i < 12; ++i) REQUIRE(camera.tap(down) == Panel::Action::None);
            for (int i = 0; i < 3; ++i) camera.frame();
            if (aiming) REQUIRE(camera.scroll - camera.scrolled <= ImGui::GetTextLineHeightWithSpacing() + 1 +
                                2 * ImGui::GetStyle().ItemSpacing.y + ImGui::GetStyle().WindowPadding.y);
            std::printf("aiming dot, modern aiming %d: %.0f of %.0f pixels in a window of %.0fx%.0f\n", aiming, camera.scrolled,
                        camera.scroll, window.x, window.y);
            REQUIRE((camera.scroll > 0) == (window.y < 648) && camera.scrollX == 0);
            REQUIRE(camera.tap(a) == Panel::Action::None);
            REQUIRE(camera.keys() == (aiming ? "aiming_dot " : "look_mouse_invert_y "));
        }
    }
}

// The resolution row of RT64 play, below Widescreen. Open the list, then press the given taps. Return
// each change as "key=value".
static std::string resolution(std::initializer_list<ImGuiKey> keys) {
    Run run(true, false);
    REQUIRE(run.scroll == 0);
    // Down to the tab row and the preset row, then past the five rows above Resolution.
    for (int i = 0; i < 8; ++i) run.tap(ImGuiKey_GamepadDpadDown);
    run.tap(ImGuiKey_GamepadFaceDown);
    for (auto key : keys) run.tap(key);
    std::string text;
    for (auto [entry, value] : run.changes) text += std::string(entry->key) + "=" + entry->text(value) + " ";
    std::printf("resolution: %s\n", text.c_str());
    return text;
}

// The texts of the Resolution row. Each must be whole in its box, and its label beside it, also in the smallest window. ImGui draws one
// quad for each visible letter and none for a letter behind the edge of the box or of the panel.
static void resolutionTexts() {
    REQUIRE(Panel::resolutionText(0, 0) == "Auto" && Panel::resolutionText(0, 7) == "Auto (7x, 1512 lines)");
    REQUIRE(Panel::resolutionText(1, 7) == "1x (216 lines)" && Panel::resolutionText(5, 0) == "5x (1080 lines)");
    REQUIRE(Panel::resolutionText(7, 3) == "7x (1512 lines)" && Panel::resolutionText(0, 32) == "Auto (32x, 6912 lines)");
    auto letters = [](const std::string &text) { return int(text.size() - std::count(text.begin(), text.end(), ' ')); };
    for (const ImVec2 window : {ImVec2{640, 480}, ImVec2{876, 648}, ImVec2{1280, 720}, ImVec2{1920, 1080}}) {
        Run run(true, false);
        ImGui::GetIO().DisplaySize = window;
        int before = -1, lettersBefore = 0;
        for (auto [choice, scale] : {std::pair{0, 0}, {0, 3}, {0, 10}, {0, 32}, {1, 3}, {2, 3}, {3, 3}, {4, 3}, {5, 3},
                                     {6, 3}, {7, 3}}) {
            run.options.resolution = choice;
            run.panel.setAutoScale(scale);
            for (int i = 0; i < 2; ++i) run.frame();
            const std::string text = Panel::resolutionText(choice, scale);
            const int vertices = ImGui::GetDrawData()->TotalVtxCount, count = letters(text);
            if (before >= 0 && vertices - before != 4 * (count - lettersBefore))
                throw std::runtime_error("cut in the box: " + text);
            before = vertices, lettersBefore = count;
            REQUIRE(run.scrollX == 0);
        }
        std::printf("resolution texts: whole in a window of %.0fx%.0f\n", window.x, window.y);
    }
    // N64 mode has no such row, and nothing of its page changes.
    Run n64(false, false);
    const int vertices = ImGui::GetDrawData()->TotalVtxCount;
    n64.panel.setAutoScale(7);
    n64.frame();
    REQUIRE(ImGui::GetDrawData()->TotalVtxCount == vertices);
}

// The preset row of RT64 play, the first row of the Video page. Start from options, open the list,
// then press the given taps. Return each change as "key=value", and the preset shown afterwards.
static std::string presets(bool rt64, const Options &start, std::initializer_list<ImGuiKey> keys, Preset &after) {
    Run run(rt64, false);
    run.options = start;
    run.frame();
    REQUIRE(run.scroll == 0);
    run.tap(down); // to the tab row
    run.tap(down);
    run.tap(a);
    for (auto key : keys) run.tap(key);
    std::string text;
    for (auto [entry, value] : run.changes) text += std::string(entry->key) + "=" + entry->text(value) + " ";
    after = presetOf(run.options);
    std::printf("presets rt64=%d: %s\n", rt64, text.c_str());
    return text;
}

static Options modern() {
    Options options;
    for (auto [value, number] : presetValues(Preset::Modern)) options.*value = number;
    REQUIRE(presetOf(options) == Preset::Modern);
    return options;
}

// Each name of a button or key must be whole in its box, also in the smallest window that the menu is made for. ImGui
// draws one quad for each visible letter and none for a letter behind the edge of the box.
static void controlNames() {
    for (const ImVec2 window : {ImVec2{876, 648}, ImVec2{640, 480}}) {
        for (const int control : {padRow(0, 0), keyRow(0)}) {
            Run run(true, false, 240, 60, 0, MenuPage::Controls);
            ImGui::GetIO().DisplaySize = window;
            openControls(run);
            if (control == keyRow(0))
                for (auto key : {down, down, a, down, a}) REQUIRE(run.tap(key) == Panel::Action::None);
            const Setting *entry = nullptr;
            for (const auto &e : settingsTable) if (e.control == control) entry = &e;
            auto letters = [](const std::string &text) { return int(text.size() - std::count(text.begin(), text.end(), ' ')); };
            int before = -1, lettersBefore = 0;
            for (int value = 0; value < int(entry->labels.size()); ++value) {
                run.options.at(*entry) = value;
                run.frame();
                const int vertices = ImGui::GetDrawData()->TotalVtxCount, count = letters(entry->labels[value]);
                if (before >= 0 && vertices - before != 4 * (count - lettersBefore))
                    throw std::runtime_error(std::string("cut in the box: ") + entry->labels[value - 1] + " or " +
                                             entry->labels[value]);
                before = vertices, lettersBefore = count;
            }
            REQUIRE(run.scrollX == 0);
            std::printf("names of controls: %zu whole in a window of %.0fx%.0f\n", entry->labels.size(), window.x, window.y);
        }
    }
}

// The same for the Device box. The other rows change with the device, so this counts only the vertices in its own row.
static void deviceNames() {
    for (const ImVec2 window : {ImVec2{876, 648}, ImVec2{640, 480}}) {
        Run run(true, false, 240, 60, 0, MenuPage::Controls);
        ImGui::GetIO().DisplaySize = window;
        openControls(run);
        for (int i = 0; i < 2; ++i) run.frame();
        REQUIRE(run.scrolled == 0); // It opens at its top, also from the button at the end of a scrolled page.
        auto row = [&] {
            const auto &style = ImGui::GetStyle();
            const float top = run.at.y + style.WindowPadding.y + ImGui::GetTextLineHeightWithSpacing() + 1 +
                              style.ItemSpacing.y + 35 + style.ItemSpacing.y + ImGui::GetFrameHeightWithSpacing();
            int count = 0;
            for (const ImDrawList *list : ImGui::GetDrawData()->CmdLists)
                for (const auto &vertex : list->VtxBuffer)
                    count += vertex.pos.y >= top && vertex.pos.y <= top + ImGui::GetFrameHeight();
            return count;
        };
        for (auto key : {down, down}) REQUIRE(run.tap(key) == Panel::Action::None);
        REQUIRE(run.scroll > 0 && run.scrollX == 0);
        const int controller = row();
        for (auto key : {a, down, a}) REQUIRE(run.tap(key) == Panel::Action::None);
        const int keyboard = row();
        std::printf("device box: %d and %d vertices in a window of %.0fx%.0f\n", controller, keyboard, window.x, window.y);
        REQUIRE(keyboard - controller == 4 * (int(std::strlen("Keyboardandmouse")) - int(std::strlen("Controller"))));
    }
}

// In a small window the page scrolls. The note below a row must come into view with the focus on the row, also the note
// of the last row, and a note that comes later. The mouse wheel can then scroll away from it.
static void notesInView() {
    // The end of the page below the note of the last row: the line of the notice.
    auto rest = [] {
        return ImGui::GetTextLineHeightWithSpacing() + 1 + 2 * ImGui::GetStyle().ItemSpacing.y +
               ImGui::GetStyle().WindowPadding.y;
    };
    for (const ImVec2 window : {ImVec2{640, 480}, ImVec2{876, 648}}) {
        Run run(true, false);
        ImGui::GetIO().DisplaySize = window;
        for (int i = 0; i < 2; ++i) run.frame();
        for (int i = 0; i < 11; ++i) REQUIRE(run.tap(down) == Panel::Action::None); // to Best Conker model
        for (int i = 0; i < 3; ++i) run.frame();
        const float at = run.scrolled, last = run.scroll;
        std::printf("note of the last row: %.0f of %.0f pixels in a window of %.0fx%.0f\n", at, last, window.x, window.y);
        REQUIRE((last > 0) == (window.y < 648) && last - at <= rest());
        run.tap(a);
        REQUIRE(run.keys() == "best_model ");
        if (!last) continue;
        ImGui::GetIO().AddMousePosEvent(run.at.x + 20, run.at.y + 300);
        ImGui::GetIO().AddMouseWheelEvent(0, 2);
        for (int i = 0; i < 10; ++i) run.frame();
        std::printf("after the mouse wheel: %.0f pixels\n", run.scrolled);
        REQUIRE(run.scrolled < at - 20);
        // With the keys back on the last row, the note is in view again.
        run.tap(up);
        for (int i = 0; i < 12; ++i) run.tap(down);
        std::printf("again on the last row: %.0f pixels\n", run.scrolled);
        REQUIRE(std::abs(run.scrolled - at) < 2);
    }
    // The note of Supersampling comes some pictures after the choice.
    Run run(true, false);
    ImGui::GetIO().DisplaySize = {640, 480};
    run.options.supersampling = 3;
    for (int i = 0; i < 2; ++i) run.frame();
    for (int i = 0; i < 10; ++i) REQUIRE(run.tap(down) == Panel::Action::None);
    const float before = run.scrolled;
    run.panel.setSupersample(4, 1, true);
    for (int i = 0; i < 4; ++i) run.frame();
    std::printf("a note that comes later: %.0f, then %.0f pixels\n", before, run.scrolled);
    REQUIRE(run.scrolled > before);
}

int main() {
    try {
        // Each row is on the page of its section.
        for (const auto &entry : settingsTable) {
            const std::string section = entry.section;
            const bool player = entry.control >= 0; // the controls of each player: [player1] to [player4]
            REQUIRE(section == "video" || section == "audio" || section == "input" || section == "menu" ||
                    (player && (section == "player1" || section == "player2" || section == "player3" ||
                                section == "player4")));
            REQUIRE(menuPage(entry) == (entry.value == &Options::packTextOnly ? MenuPage::Game :
                                        section == "video" ? MenuPage::Video : section == "audio" ? MenuPage::Audio :
                                        player || entry.value == &Options::rumble ? MenuPage::Controls :
                                        section == "input" ? MenuPage::Camera : MenuPage::Game));
        }
        // The sections of the four players go to Controls. Other names that start with "player" do not.
        for (auto [section, page] : {std::pair{"player1", MenuPage::Controls}, {"player2", MenuPage::Controls},
                                     {"player3", MenuPage::Controls}, {"player4", MenuPage::Controls},
                                     {"player", MenuPage::Game}, {"player0", MenuPage::Game}, {"player5", MenuPage::Game},
                                     {"player10", MenuPage::Game}, {"players", MenuPage::Game}}) {
            Setting entry = settingsTable.front();
            entry.section = section;
            if (menuPage(entry) != page) std::printf("section %s: page %s\n", section, name(menuPage(entry)));
            REQUIRE(menuPage(entry) == page);
        }
        room();
        notesInView();
        controlNames();
        deviceNames();
        // Each sample count that the card has can be chosen. Up from Off goes round to the last one.
        REQUIRE(samples(2 | 4 | 8, {ImGuiKey_GamepadDpadUp, ImGuiKey_GamepadFaceDown}) == "msaa=8x ");
        REQUIRE(samples(2 | 4 | 8, {ImGuiKey_GamepadDpadDown, ImGuiKey_GamepadFaceDown}) == "msaa=2x ");
        // A count that the card lacks stays in the list, but it cannot be chosen.
        REQUIRE(samples(2 | 4, {ImGuiKey_GamepadDpadUp, ImGuiKey_GamepadFaceDown}).find("8x") == std::string::npos);
        REQUIRE(samples(2 | 4, {ImGuiKey_GamepadDpadDown, ImGuiKey_GamepadDpadDown, ImGuiKey_GamepadFaceDown}) ==
                "msaa=4x ");
        REQUIRE(samples(0, {ImGuiKey_GamepadDpadDown, ImGuiKey_GamepadFaceDown}) == "");
        REQUIRE(samples(0, {ImGuiKey_GamepadDpadUp, ImGuiKey_GamepadFaceDown}) == "");
        const auto video64 = rows(false, MenuPage::Video, 4), audio64 = rows(false, MenuPage::Audio, 5),
                   controls64 = rows(false, MenuPage::Controls, 1), camera64 = rows(false, MenuPage::Camera, 1), game64 = rows(false, MenuPage::Game, 2);
        const auto video = rows(true, MenuPage::Video, 9), audio = rows(true, MenuPage::Audio, 5),
                   controls = rows(true, MenuPage::Controls, 1), camera = rows(true, MenuPage::Camera, 9), game = rows(true, MenuPage::Game, 4);
        std::printf("N64 mode: %s| %s| %s| %s| %s\nRT64: %s| %s| %s| %s| %s\n", video64.c_str(), audio64.c_str(),
                    controls64.c_str(), camera64.c_str(), game64.c_str(), video.c_str(), audio.c_str(), controls.c_str(),
                    camera.c_str(), game.c_str());
        // N64 mode shows the rows of RT64 only disabled, so Down skips them.
        REQUIRE(video64 == "fullscreen scaling filter renderer ");
        // RT64 play leaves out the rows of N64 mode, and N64 mode the rows of the resolution and of
        // anti-aliasing.
        REQUIRE(video == "fullscreen frame_interpolation frame_rate frame_rate_match_display widescreen resolution "
                         "msaa supersampling best_model ");
        // Best Conker model is the last row, and Up goes back to Supersampling. A replay leaves it out.
        for (bool replay : {false, true}) {
            Run run(true, replay);
            REQUIRE(run.scroll == 0 && run.scrollX == 0);
            for (int i = 0; i < 10; ++i) run.tap(down); // Supersampling
            if (!replay) {
                for (auto key : {down, a}) run.tap(key);
                REQUIRE(run.keys() == "best_model ");
                run.changes.clear();
                run.tap(up);
            }
            for (auto key : {a, down, a}) run.tap(key);
            REQUIRE(run.keys() == "supersampling ");
            for (auto key : {down, a, a}) run.tap(key);
            REQUIRE((run.keys().find("best_model") == std::string::npos) == replay);
        }
        // Each resolution can be chosen. Down from Auto is 1x, and Up goes round to 7x.
        REQUIRE(resolution({down, a}) == "resolution=1x ");
        REQUIRE(resolution({up, a}) == "resolution=7x ");
        REQUIRE(resolution({down, down, down, a}) == "resolution=3x ");
        resolutionTexts();
        REQUIRE(audio64 == "enabled volume music effects speech " && audio == audio64);
        // A replay shows Music, Effects and Speech disabled: no row that the focus reaches on Audio changes them.
        for (bool mode : {false, true}) {
            for (int n = 1; n <= 6; ++n) {
                Run replay(mode, true, 240, 60, 0, MenuPage::Audio);
                REQUIRE(replay.scroll == 0);
                for (int i = 0; i <= n; ++i) replay.tap(down);
                replay.tap(a);
                replay.tap(left);
                replay.tap(a);
                const auto keys = replay.keys();
                REQUIRE(keys.find("music") == std::string::npos && keys.find("effects") == std::string::npos &&
                        keys.find("speech") == std::string::npos);
            }
        }
        REQUIRE(controls64 == "rumble " && controls == controls64 && camera64 == "invert_camera_x ");
        // The aiming dot is disabled while the modern aiming is off, and Fast camera response in a session that
        // cannot use it, so Down skips them.
        REQUIRE(camera == "invert_camera_x invert_camera_y camera_stick_speed free_camera modern_aiming look_stick_speed "
                            "look_stick_invert_y look_mouse_speed look_mouse_invert_y ");
        modernMenu();
        // Show FPS is a row of RT64 play. N64 mode shows it disabled, and leaves out Sharper text.
        // Record sessions is in both menus.
        REQUIRE(game64 == "pause_on_focus_loss record_sessions " && game == "pause_on_focus_loss show_fps sharp_text record_sessions ");

        // The shoulder buttons change the page from anywhere, and the focus goes to the tab row. Down then goes to
        // the first row of the page, which is the preset row on Video. LB on the first page and RB on the last do nothing, also to the focus.
        REQUIRE(pages(false, {rb, down, a}) == "Audio: enabled ");
        REQUIRE(pages(false, {lb, down, down, down, a}) == "Video: fullscreen ");
        REQUIRE(pages(false, {rb, rb, rb, down, a}) == "Camera: invert_camera_x ");
        REQUIRE(pages(false, {rb, rb, rb, rb, rb, down, a}) == "Game: pause_on_focus_loss ");
        REQUIRE(pages(false, {down, down, down, rb, lb, down, down, a}) == "Video: fullscreen ");
        // Left and right on the tab row change the page. A there does nothing.
        REQUIRE(pages(false, {down, right, right, a, down, a}) == "Controls: rumble ");
        REQUIRE(pages(false, {down, right, right, right, right, right, down, a}) == "Game: pause_on_focus_loss ");
        REQUIRE(pages(false, {down, right, left, left, down, down, a}) == "Video: fullscreen ");
        // Left and right on a row change that row, not the page.
        REQUIRE(pages(false, {rb, down, down, a, right, left}) == "Audio: volume ");
        // While a slider is selected, RB moves it faster (ImGui) and keeps the page.
        REQUIRE(pages(false, {rb, down, down, a, rb, left}) == "Audio: volume ");
        // The panel starts on the page that its owner kept.
        REQUIRE(pages(false, {down, down, a}, MenuPage::Game) == "Game: pause_on_focus_loss ");
        REQUIRE(pages(false, {}, MenuPage::Controls) == "Controls: ");
        // A replay has no pad in RT64 play: Q and E change the page, and the arrow keys and Space work as always.
        REQUIRE(pages(true, {ImGuiKey_E, ImGuiKey_DownArrow, ImGuiKey_Space}) == "Audio: enabled ");
        REQUIRE(pages(true, {ImGuiKey_E, ImGuiKey_E, ImGuiKey_Q, ImGuiKey_DownArrow, ImGuiKey_Space}) ==
                "Audio: enabled ");
        REQUIRE(pages(true, {ImGuiKey_DownArrow, ImGuiKey_RightArrow, ImGuiKey_RightArrow, ImGuiKey_RightArrow, ImGuiKey_RightArrow,
                             ImGuiKey_DownArrow, ImGuiKey_Space}) == "Game: pause_on_focus_loss ");
        // The mouse selects the tab under it.
        {
            Run run(true, true);
            for (int page : {3, 1, 4, 2, 0}) {
                const auto middle = tabMiddle(run, page);
                REQUIRE(run.click(middle.x, middle.y) == Panel::Action::None);
                REQUIRE(run.panel.page() == MenuPage(page));
            }
            REQUIRE(run.changes.empty());
        }
        // The hover colour follows the mouse, not the focus of the controller. With the mouse in the empty part of the
        // panel at the x of Controls and the focus on the tab row, no tab has it. With the mouse on Controls, that tab
        // has it.
        {
            Run run(true, false);
            const auto middle = tabMiddle(run, int(MenuPage::Controls));
            ImGui::GetIO().AddMousePosEvent(run.at.x + middle.x, run.at.y + run.height - 30);
            run.frame();
            REQUIRE(run.tap(down) == Panel::Action::None); // Resume to the tab row
            const float row = run.at.y + middle.y;
            if (hoverColour(row)) std::printf("hover colour on a tab with the focus on the tab row, mouse elsewhere\n");
            REQUIRE(!hoverColour(row));
            ImGui::GetIO().AddMousePosEvent(run.at.x + middle.x, run.at.y + middle.y);
            run.frame();
            REQUIRE(hoverColour(row));
            REQUIRE(run.panel.page() == MenuPage::Video && run.changes.empty());
        }
        // The confirmation of Quit takes no page change: LB does nothing there.
        {
            Run run(true, false, 240, 60, 0, MenuPage::Game);
            for (auto key : {down, down, down, down, down, down, down, a, lb}) REQUIRE(run.tap(key) == Panel::Action::None);
            REQUIRE(run.panel.page() == MenuPage::Game);
            REQUIRE(run.tap(right) == Panel::Action::None);
            REQUIRE(run.tap(a) == Panel::Action::Quit);
        }
        // An open list takes no page change: A on Scaling (N64 mode) opens its list, and RB keeps the page and the
        // list. Down and A then choose in the list.
        {
            Run run(false, false);
            for (auto key : {down, down, down, a, rb}) REQUIRE(run.tap(key) == Panel::Action::None);
            REQUIRE(run.panel.page() == MenuPage::Video && run.changes.empty());
            REQUIRE(ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId));
            for (auto key : {down, a}) REQUIRE(run.tap(key) == Panel::Action::None);
            REQUIRE(run.panel.page() == MenuPage::Video && run.keys() == "scaling ");
            REQUIRE(!ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId));
        }

        // The controls of each player. Back, Player, Device, then A of player 1: open its list, one
        // down, select.
        REQUIRE(playerControls({down, down, down, a, down, a}) == "player1.a=b ");
        // Player 2 has no Device row: its first row follows Player.
        REQUIRE(playerControls({down, a, down, a, down, a, down, a}) == "player2.a=b ");
        // The keyboard of player 1: its first row is A, Space by default, and one up is the key before it, Tab.
        REQUIRE(playerControls({down, down, a, down, a, down, a, up, a}) == "player1.key_a=tab ");
        // The dead zone follows Stick right. Reset to defaults is the last row and resets only the rows of the page.
        {
            const std::vector<ImGuiKey> last(30, down);
            auto resetRun = [&](std::initializer_list<ImGuiKey> start) {
                Run run(true, false, 240, 60, 0, MenuPage::Controls);
                run.options.controls[padRow(0, 2)] = 0;
                run.options.controls[padRow(0, N64_INPUTS)] = 0;
                run.options.controls[padRow(1, 0)] = 0;
                run.options.controls[keyRow(0)] = 0;
                openControls(run);
                for (auto key : start) REQUIRE(run.tap(key) == Panel::Action::None);
                for (auto key : last) REQUIRE(run.tap(key) == Panel::Action::None);
                REQUIRE(run.tap(a) == Panel::Action::None);
                const std::string text = controlKeys(run);
                std::printf("reset: %s\n", text.c_str());
                return text;
            };
            REQUIRE(resetRun({}) == "player1.z=lefttrigger player1.dead_zone=12.5 ");
            REQUIRE(resetRun({down, down, a, down, a}) == "player1.key_a=space ");
        }
        // Back returns to the tabbed menu on the Controls page, with Resume first. The shoulder buttons do not turn
        // the page of the controls.
        {
            Run run(true, false, 240, 60, 0, MenuPage::Controls);
            openControls(run);
            REQUIRE(run.tap(rb) == Panel::Action::None);
            REQUIRE(run.panel.page() == MenuPage::Controls);
            REQUIRE(run.tap(a) == Panel::Action::None);
            REQUIRE(run.panel.page() == MenuPage::Controls);
            REQUIRE(run.tap(a) == Panel::Action::Resume);
        }
        // The controls of each player are not rows of the tabbed pages.
        for (const auto &entry : settingsTable)
            if (entry.control >= 0) REQUIRE(menuPage(entry) == MenuPage::Controls);

        // The saved 60 is every 4th refresh at 240 Hz, every 2nd (72 fps) at 144 Hz and every 3rd (55 fps) at 165 Hz.
        // Showing that rate saves nothing. A selects the slider, as for Volume. Each press then moves to the next even
        // rate, and the menu saves the real rate.
        REQUIRE(rates(240, 60, 0, {a}) == "");
        REQUIRE(rates(240, 60, 0, {a, left, left}) == "frame_rate=48 frame_rate=40 ");
        REQUIRE(rates(240, 60, 0, {a, right, right, right}) == "frame_rate=80 frame_rate=120 frame_rate=240 ");
        REQUIRE(rates(144, 60, 0, {a, left}) == "frame_rate=48 ");
        REQUIRE(rates(144, 60, 0, {a, right}) == "frame_rate=144 ");
        REQUIRE(rates(165, 60, 0, {a, right}) == "frame_rate=83 ");
        REQUIRE(rates(165, 60, 0, {a, left}) == "frame_rate=41 ");
        REQUIRE(rates(240, 31, 0, {a, right}) == "frame_rate=40 ");
        // The slider is disabled with Match refresh rate, on a display with one rate and on an unknown display. The
        // focus then goes from Frame interpolation to Match refresh rate.
        for (auto [refresh, match] : {std::pair{240u, 1}, {60u, 0}, {0u, 0}})
            REQUIRE(rates(refresh, 60, match, {a}) ==
                    std::string("frame_rate_match_display=") + (match ? "false " : "true "));
        // With a modern control, RT64 shows every refresh. Both rows are disabled, so the player's values
        // stay: the focus goes from Frame interpolation to Widescreen. The longer line fits the panel (rates).
        for (unsigned refresh : {240u, 1000u, 60u, 0u})
            for (int match : {0, 1}) REQUIRE(rates(refresh, 60, match, {a}, true) == "widescreen=true ");
        // The labels: a row that RT64 changes at once has no "(next start)".
        auto label = [](int Options::*value, bool rt64) {
            for (const auto &entry : settingsTable)
                if (entry.value == value) return Panel::label(entry, rt64);
            throw std::runtime_error("no such row");
        };
        REQUIRE(label(&Options::frameRate, true) == "Frame rate");
        REQUIRE(label(&Options::supersampling, true) == "Supersampling");
        REQUIRE(label(&Options::resolution, true) == "Resolution (next start)");
        REQUIRE(label(&Options::msaa, true) == "Multisampling (MSAA)");
        REQUIRE(label(&Options::frameRateMatch, true) == "Match refresh rate");
        REQUIRE(label(&Options::frameRate, false) == "Frame rate (RT64 only)");
        REQUIRE(label(&Options::showFps, true) == "Show FPS" && label(&Options::showFps, false) == "Show FPS (RT64 only)");
        REQUIRE(label(&Options::interpolation, true) == "Frame interpolation (next start)");
        REQUIRE(label(&Options::widescreen, true) == "Widescreen (next start)");
        REQUIRE(label(&Options::bestModel, true) == "Best Conker model (next start)");
        REQUIRE(label(&Options::enabled, true) == "Sound");
        REQUIRE(label(&Options::enabled, false) == "Sound");
        // Without the sound helper (--no-audio, --silent, --fast) the launcher names Sound in CONKER_NEXT_START.
        for (const auto &entry : settingsTable)
            if (entry.value == &Options::enabled) {
                REQUIRE(Panel::label(entry, true, false, true) == "Sound (next start)");
                REQUIRE(Panel::label(entry, true, true, false) == "Sound"); // A replay keeps the row.
            }
        // Fast camera response says what is missing. Each label fits the smallest window (modernMenu).
        {
            Options options;
            REQUIRE(Panel::fastCameraReason(options) == " (needs modern controls)");
            options.freeCamera = 1;
            REQUIRE(Panel::fastCameraReason(options) == " (next start)");
            options.interpolation = 0;
            REQUIRE(Panel::fastCameraReason(options) == " (needs interpolation)");
            options = Options();
            options.modernAiming = 1;
            REQUIRE(Panel::fastCameraReason(options) == " (next start)");
        }
        REQUIRE(nextStartRows(nullptr).empty() && nextStartRows("").empty());
        REQUIRE(nextStartRows("audio.enabled") == std::set<std::string>{"audio.enabled"});
        REQUIRE(nextStartRows("video.x,audio.enabled") == (std::set<std::string>{"audio.enabled", "video.x"}));
        REQUIRE(label(&Options::volume, true) == "Volume");
        // The row keeps the player's choice, and a line below it names the factor that runs when the card
        // gives a smaller one. Nothing for a factor that fits, an unknown one (0), or a choice that RT64 has not taken.
        REQUIRE(Panel::supersampleNote(3, 4, 2) == "Runs at 2x: the card has too little memory.");
        REQUIRE(Panel::supersampleNote(2, 3, 1) == "Runs off: the card has too little memory.");
        REQUIRE(Panel::supersampleNote(3, 4, 4).empty() && Panel::supersampleNote(3, 0, 0).empty());
        REQUIRE(Panel::supersampleNote(1, 4, 2).empty() && Panel::supersampleNote(0, 1, 1).empty());
        // Even 1x does not fit. The line says so, also with supersampling off.
        REQUIRE(Panel::supersampleNote(0, 1, 1, true) == "Too little card memory, even when off.");
        REQUIRE(Panel::supersampleNote(3, 4, 1, true) == "Too little card memory, even when off.");
        REQUIRE(Panel::supersampleNote(2, 4, 1, true).empty());
        // The texture pack is the reason.
        REQUIRE(Panel::supersampleNote(3, 4, 2, false, true) == "Runs at 2x: the texture pack needs card memory.");
        REQUIRE(Panel::supersampleNote(3, 4, 1, true, true) == "Too little card memory with this texture pack.");
        packs();
        // A preset only sets other rows. The defaults are Custom (RT64 at 4:3 with interpolation at 60 fps). Any change
        // of a row that Modern sets gives Custom again; other rows do not count.
        REQUIRE(presetOf(Options()) == Preset::Custom);
        for (auto [value, number] : presetValues(Preset::Modern)) {
            Options options = modern();
            options.*value = number ? 0 : 1;
            REQUIRE(presetOf(options) == Preset::Custom);
        }
        {
            Options options = modern();
            options.volume = 10;
            options.fullscreen = !options.fullscreen;
            REQUIRE(presetOf(options) == Preset::Modern);
        }
        // Modern is interpolation at every refresh, widescreen and the Auto resolution. No preset sets the renderer:
        // Original is only the start option --original.
        Options all = modern();
        REQUIRE(all.interpolation && all.frameRateMatch && all.widescreen && all.resolution == 0);
        for (auto preset : {Preset::Custom, Preset::Modern})
            for (auto [value, number] : presetValues(preset)) REQUIRE(value != &Options::renderer);
        REQUIRE(presetValues(Preset::Custom).empty());
        // The label of Original, exactly: it names the emulator, and nothing about a console.
        REQUIRE(std::string(presetOriginalText) ==
                "Checked frame by frame against the original game running on a reference emulator.");
        for (const char *text : {presetOriginalText, presetOriginalStart}) {
            const std::string line = text;
            REQUIRE(line.find("console") == line.npos && line.find("real N64") == line.npos);
        }
        // From the defaults (Custom), the list offers Modern. Choosing it sends each of its rows, also the ones that
        // already hold, because a running value can differ from the file. Then the row shows it.
        // Choosing the shown preset sends the rows again. No tap ever saves a renderer.
        const std::string modernRows = "frame_interpolation=true frame_rate_match_display=true widescreen=true resolution=auto ";
        Preset after;
        REQUIRE(presets(true, Options(), {ImGuiKey_GamepadFaceDown}, after) == modernRows);
        REQUIRE(after == Preset::Modern);
        REQUIRE(presets(true, modern(), {ImGuiKey_GamepadFaceDown}, after) == modernRows);
        REQUIRE(after == Preset::Modern);
        Options software = Options();
        software.renderer = 0;
        for (const Options &start : {Options(), modern(), software}) {
            for (auto keys : {std::initializer_list<ImGuiKey>{ImGuiKey_GamepadFaceDown},
                              {ImGuiKey_GamepadDpadUp, ImGuiKey_GamepadFaceDown},
                              {ImGuiKey_GamepadDpadDown, ImGuiKey_GamepadDpadDown, ImGuiKey_GamepadFaceDown}})
                REQUIRE(presets(true, start, keys, after).find("renderer=") == std::string::npos);
        }
        // N64 mode is Original: its preset line offers nothing, so Down from the tab row reaches Fullscreen.
        REQUIRE(presets(false, software, {}, after) == "fullscreen=false ");
        Run run(true, true);
        REQUIRE(run.tap(a) == Panel::Action::Resume);
        REQUIRE(run.changes.empty());
    } catch (const std::exception &error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
    return 0;
}
