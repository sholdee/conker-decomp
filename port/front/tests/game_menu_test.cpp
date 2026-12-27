// The menu of RT64 play over the real menu channel, without a window or a GPU. The test is the launcher and draws.
#include "game_menu.h"
#include "launcher_end.h"
#include "menu_font.h"
#include "pack_name.h"

#include <imgui.h>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <vector>
#include <stdexcept>
#include <tuple>

// Does what rt64/live_menu.h does, with ImGui's null backend.
struct Window {
    GameMenu menu;
    bool full = false, refuse = false;
    std::vector<int> applied; // The frame rate that RT64 took at each close with a live change.
    std::string shown; // The text of the last picture of the menu.

    ImGuiContext *context = nullptr;

    explicit Window(bool replay = false) : menu("Game menu test", replay) {}
    ~Window() { remove(); }
    void remove() {
        if (context) ImGui::DestroyContext(context);
        context = nullptr;
    }
    void tick() {
        menu.receive();
        if (menu.held()) {
            context = ImGui::CreateContext();
            addMenuFont();
            auto &io = ImGui::GetIO();
            io.DisplaySize = {876, 648};
            io.DeltaTime = 1 / 60.f;
            unsigned char *pixels;
            int width, height;
            io.Fonts->GetTexDataAsRGBA32(&pixels, &width, &height);
            menu.opened();
            REQUIRE(!io.IniFilename); // ImGui must not write a file of its own.
        }
        if (menu.visible()) {
            // ImGui logs each text that it draws. The log goes to its clipboard function, not to a real clipboard.
            auto &platform = ImGui::GetPlatformIO();
            platform.Platform_ClipboardUserData = &shown;
            platform.Platform_SetClipboardTextFn = [](ImGuiContext *, const char *text) {
                auto &shown = *static_cast<std::string *>(ImGui::GetPlatformIO().Platform_ClipboardUserData);
                shown = text;
                // On Windows, ImGui ends each line of its log with "\r\n" (IM_NEWLINE).
                shown.erase(std::remove(shown.begin(), shown.end(), '\r'), shown.end());
            };
            ImGui::NewFrame();
            ImGui::LogToClipboard();
            menu.draw(full, 144, [this](bool on) {
                if (!refuse) full = on;
                return !refuse;
            });
            ImGui::LogFinish();
            ImGui::Render();
        }
        if (menu.leaving()) {
            remove();
            if (menu.takeLive()) applied.push_back(menu.values().frameRate); // as live_menu.h, before closed()
            menu.closed();
        }
    }
    void ticks(int count) {
        while (count--) tick();
    }
    void open(Launcher &launcher) {
        menu.toggle();
        REQUIRE(launcher.get() == "open");
        tick();
        REQUIRE(!menu.visible()); // The game still runs.
        launcher.send("pad 0"); // The launcher sends the pad of the moment before "held".
        launcher.send("held");
        ticks(3);
        REQUIRE(menu.visible());
    }
};

// A press and the release, in one burst, as a slow picture gets them.
static void tap(Launcher &launcher, Window &window, int button) {
    char message[32];
    std::snprintf(message, sizeof(message), "pad %x", 1 << button);
    launcher.send(message);
    launcher.send("pad 0");
    window.ticks(4);
}

enum { A = 0, LB = 9, RB = 10, Up = 11, Down = 12, Left = 13, Right = 14 };

// From the tab row down to a row of the page Game in RT64 play: the row of this setting, or "Texture pack" after them.
static void toGameRow(Launcher &launcher, Window &window, const std::string &key) {
    for (const auto &entry : settingsTable) {
        if (menuPage(entry) != MenuPage::Game || entry.needsN64 || entry.control >= 0 || entry.value == &Options::packTextOnly) continue;
        tap(launcher, window, Down);
        if (key == entry.key) return;
    }
    REQUIRE(key == "texture_pack");
    tap(launcher, window, Down);
}

static void values() {
    Launcher launcher;
    Window window;
    REQUIRE(window.menu.available());
    window.menu.focusLost();
    REQUIRE(launcher.get() == ""); // Off by default.
    // All values arrive together, before the first pause. An unknown one changes nothing.
    for (auto text : {"set video.fullscreen=false", "set video.later=7", "set video.widescreen=perhaps",
                      "set video.frame_rate=30", "set video.resolution=8x", "set video.msaa=16x",
                      "set video.supersampling=3x", "set audio.volume=70", "set menu.pause_on_focus_loss=true"})
        launcher.send(text);
    window.tick();
    window.menu.focusLost();
    REQUIRE(launcher.get() == "open");
    window.menu.focusLost();
    window.menu.toggle();
    REQUIRE(launcher.get() == ""); // The launcher has this question already.
    launcher.send("pad 1"); // A is still down from play. It must not press Resume.
    launcher.send("held");
    window.ticks(3);
    REQUIRE(window.menu.visible());
    launcher.send("pad 0");
    window.ticks(3);
    REQUIRE(window.menu.visible());

    // A refused change of the window is not saved. Down goes to the tab row, then to the preset row (panel_test
    // tests it) and to Fullscreen.
    window.refuse = true;
    tap(launcher, window, Down);
    tap(launcher, window, A);
    REQUIRE(launcher.get() == ""); // A on the tab row does nothing.
    tap(launcher, window, Down);
    tap(launcher, window, Down);
    tap(launcher, window, A);
    REQUIRE(launcher.get() == "" && !window.full);
    window.refuse = false;
    tap(launcher, window, A);
    REQUIRE(launcher.get() == "set video.fullscreen=true" && window.full);
    tap(launcher, window, Down);
    tap(launcher, window, A);
    REQUIRE(launcher.get() == "set video.frame_interpolation=false"); // on by default
    // The saved 60 (the 30 above is refused) shows as 72 fps on this 144 Hz display. The next lower rate is 48.
    tap(launcher, window, Down);
    tap(launcher, window, A);
    REQUIRE(launcher.get() == "");
    tap(launcher, window, Left);
    REQUIRE(launcher.get() == "set video.frame_rate=48");
    tap(launcher, window, Down);
    tap(launcher, window, A);
    REQUIRE(launcher.get() == "set video.frame_rate_match_display=true");
    tap(launcher, window, Down);
    tap(launcher, window, A);
    REQUIRE(launcher.get() == "set video.widescreen=true");
    // Resolution: the refused 8x leaves Auto. A opens the list, and Up goes round to 7x.
    tap(launcher, window, Down);
    tap(launcher, window, A);
    REQUIRE(launcher.get() == "");
    tap(launcher, window, Up);
    tap(launcher, window, A);
    REQUIRE(launcher.get() == "set video.resolution=7x");
    // Multisampling: the refused 16x leaves it off. A opens the list, and Up goes round to 8x.
    tap(launcher, window, Down);
    tap(launcher, window, A);
    REQUIRE(launcher.get() == "");
    tap(launcher, window, Up);
    tap(launcher, window, A);
    REQUIRE(launcher.get() == "set video.msaa=8x");
    // Supersampling starts at the 3x above. The next choice is 4x.
    tap(launcher, window, Down);
    tap(launcher, window, A);
    REQUIRE(launcher.get() == "");
    tap(launcher, window, Down);
    tap(launcher, window, A);
    REQUIRE(launcher.get() == "set video.supersampling=4x");
    tap(launcher, window, Down);
    tap(launcher, window, A);
    REQUIRE(launcher.get() == "set video.best_model=true"); // off by default
    // Sound is on the next page.
    tap(launcher, window, RB);
    tap(launcher, window, Down);
    tap(launcher, window, A);
    REQUIRE(launcher.get() == "set audio.enabled=false");
    launcher.send("unsaved");
    window.ticks(2);
    tap(launcher, window, Down);
    tap(launcher, window, A);
    tap(launcher, window, Left);
    const auto volume = launcher.get();
    REQUIRE(volume.compare(0, 17, "set audio.volume=") == 0 && std::stoi(volume.substr(17)) < 70);
    // Camera inversion, off by default, is two pages further, on Camera. The launcher swaps from the
    // next pad on. A leaves the slider first, because RB keeps the page while a slider is selected.
    tap(launcher, window, A);
    tap(launcher, window, RB);
    tap(launcher, window, RB);
    tap(launcher, window, Down);
    tap(launcher, window, A);
    REQUIRE(launcher.get() == "set input.invert_camera_x=true");
    tap(launcher, window, LB);
    tap(launcher, window, LB); // back to Audio
    launcher.send("back");
    window.tick();
    REQUIRE(!window.menu.visible() && launcher.get() == "close");
    // The frame rate rows change at once: RT64 takes the values once, when the menu closes.
    REQUIRE(window.applied == std::vector<int>{48});
    // The menu opens again on the last page, Audio, with Resume first.
    window.open(launcher);
    tap(launcher, window, Down);
    tap(launcher, window, Down);
    tap(launcher, window, A);
    REQUIRE(launcher.get() == "set audio.enabled=true");
    // LB goes back to Video. Down passes the preset row.
    tap(launcher, window, LB);
    tap(launcher, window, Down);
    tap(launcher, window, Down);
    tap(launcher, window, A);
    REQUIRE(launcher.get() == "set video.fullscreen=false");
    launcher.send("back");
    window.tick();
    REQUIRE(launcher.get() == "close");
    REQUIRE(window.applied == std::vector<int>{48}); // Sound and Fullscreen gave RT64 nothing.
}

// A change of a row that is not live, or no change at all, gives RT64 nothing at the close.
static void notLive() {
    Launcher launcher;
    Window window;
    window.open(launcher);
    tap(launcher, window, Down); // the tab row
    tap(launcher, window, Down); // the preset row
    tap(launcher, window, Down);
    tap(launcher, window, Down);
    tap(launcher, window, A);
    REQUIRE(launcher.get() == "set video.frame_interpolation=false");
    window.menu.toggle();
    window.tick();
    REQUIRE(launcher.get() == "close" && window.applied.empty());
    window.open(launcher);
    window.menu.toggle();
    window.tick();
    REQUIRE(launcher.get() == "close" && window.applied.empty());
}

// The Modern preset changes its rows as the player would: each is sent and saved, and RT64 takes Match refresh rate,
// the row of them that changes at once, when the menu closes.
static void preset() {
    Launcher launcher;
    Window window;
    window.open(launcher);
    tap(launcher, window, Down); // the tab row
    tap(launcher, window, Down); // the preset row
    tap(launcher, window, A);
    REQUIRE(launcher.get() == "");
    tap(launcher, window, A);
    // Each of its rows, also the ones that already hold, in the order of presetValues.
    REQUIRE(launcher.get() == "set video.frame_interpolation=true");
    REQUIRE(launcher.get() == "set video.frame_rate_match_display=true");
    REQUIRE(launcher.get() == "set video.widescreen=true");
    REQUIRE(launcher.get() == "set video.resolution=auto");
    REQUIRE(launcher.get() == "" && window.applied.empty());
    window.menu.toggle();
    window.tick();
    REQUIRE(launcher.get() == "close" && window.applied.size() == 1);
    REQUIRE(window.menu.values().frameRateMatch && window.menu.values().widescreen);
}

// Modern sends each of its rows, also a row whose running value already is Modern's: with --frame-rate display, Match
// refresh rate runs on but the file can say off, and choosing Modern must save it.
static void presetRunning() {
    Launcher launcher;
    Window window;
    launcher.send("set video.frame_rate_match_display=true"); // the running value of --frame-rate display
    window.open(launcher);
    tap(launcher, window, Down); // the tab row
    tap(launcher, window, Down); // the preset row
    tap(launcher, window, A);
    REQUIRE(launcher.get() == "");
    tap(launcher, window, A);
    REQUIRE(launcher.get() == "set video.frame_interpolation=true");
    REQUIRE(launcher.get() == "set video.frame_rate_match_display=true");
    REQUIRE(launcher.get() == "set video.widescreen=true");
    REQUIRE(launcher.get() == "set video.resolution=auto");
    REQUIRE(launcher.get() == "");
    window.menu.toggle();
    window.tick();
    REQUIRE(launcher.get() == "close");
}

// A row of CONKER_NEXT_START keeps "(next start)" at each opening of the menu, also after the first. Each opening
// starts a new panel, and the new panel must get the rows too.
static void nextStart() {
    // A replay names the volume rows that it disables, and keeps the text of Sound.
    {
        Window live, replay(true);
        for (const auto &entry : settingsTable) {
            if (entry.value == &Options::enabled) REQUIRE(replay.menu.label(entry) == "Sound");
            if (entry.value != &Options::music) continue;
            REQUIRE(live.menu.label(entry) == "Music");
            REQUIRE(replay.menu.label(entry) == "Music (play only)");
        }
    }
#ifdef _WIN32
    REQUIRE(_putenv_s("CONKER_NEXT_START", "audio.enabled") == 0);
#else
    REQUIRE(setenv("CONKER_NEXT_START", "audio.enabled", 1) == 0);
#endif
    {
        Launcher launcher;
        Window window;
        for (const auto &entry : settingsTable) {
            if (entry.value != &Options::enabled) continue;
            for (int opening = 0; opening < 2; ++opening) {
                window.open(launcher);
                REQUIRE(window.menu.label(entry) == "Sound (next start)");
                window.menu.toggle();
                window.tick();
                REQUIRE(launcher.get() == "close");
            }
        }
    }
#ifdef _WIN32
    _putenv_s("CONKER_NEXT_START", "");
#else
    unsetenv("CONKER_NEXT_START");
#endif
}

static void setVariable(const char *name, const char *value) {
#ifdef _WIN32
    REQUIRE(_putenv_s(name, value) == 0);
#else
    REQUIRE((*value ? setenv(name, value, 1) : unsetenv(name)) == 0);
#endif
}

// With a modern control, the launcher sets CONKER_EVERY_REFRESH=1. Then each opening of the menu has the
// two rows of the frame rate disabled: Down goes from Frame interpolation to Widescreen.
static void everyRefresh() {
    for (const char *value : {"", "0", "1"}) {
        const bool every = *value == '1';
        setVariable("CONKER_EVERY_REFRESH", value);
        Launcher launcher;
        Window window;
        for (int opening = 0; opening < 2; ++opening) {
            window.open(launcher);
            // The tab row, the preset row, Fullscreen, Frame interpolation, and the next row that is not disabled.
            for (int i = 0; i < 5; ++i) tap(launcher, window, Down);
            tap(launcher, window, A);
            tap(launcher, window, Left);
            const std::string rate = opening ? "set video.frame_rate=36" : "set video.frame_rate=48";
            const std::string wide = opening ? "set video.widescreen=false" : "set video.widescreen=true";
            REQUIRE(launcher.get() == (every ? wide : rate));
            // The line below the rows gives the reason. The rate 48 or 36 is every 3rd or 4th refresh of 144 Hz.
            const bool reason = window.shown.find("Every refresh (144 Hz): modern controls.") != std::string::npos;
            const bool step = window.shown.find(" refresh of this 144 Hz display.") != std::string::npos;
            REQUIRE(reason == every && step == !every);
            window.menu.toggle();
            window.ticks(3);
            REQUIRE(launcher.get() == "close");
        }
        setVariable("CONKER_EVERY_REFRESH", "");
    }
}

// The launcher allows Fast camera response with CONKER_FAST_CAMERA=1. Without it, the row is disabled in each
// opening of the menu, so the focus stays on the row above it.
static void fastCamera() {
    for (const char *value : {"", "0", "1"}) {
        const bool allowed = *value == '1';
        setVariable("CONKER_FAST_CAMERA", value);
        Launcher launcher;
        Window window;
        for (int opening = 0; opening < 2; ++opening) {
            window.open(launcher);
            if (!opening)
                for (int i = 0; i < 3; ++i) tap(launcher, window, RB); // to the Camera page. The menu keeps its page.
            for (int i = 0; i < 12; ++i) tap(launcher, window, Down);
            tap(launcher, window, A);
            const std::string row = allowed ? "set input.fast_camera_response=" : "set input.look_mouse_invert_y=";
            REQUIRE(launcher.get() == row + ((opening != 0) == allowed ? "true" : "false"));
            REQUIRE(window.menu.values().fastCamera == (allowed ? opening : 1));
            REQUIRE(window.shown.find(std::string("Fast camera response") + (allowed ? "\n" : " (needs modern controls)\n")) !=
                    std::string::npos);
            window.menu.toggle();
            window.ticks(3);
            REQUIRE(launcher.get() == "close");
        }
        setVariable("CONKER_FAST_CAMERA", "");
    }
    // The label that the player sees has the reason of the moment.
    for (const auto &[set, reason] : {std::pair{"set video.frame_interpolation=false", " (needs interpolation)\n"},
                                      {"set input.free_camera=true", " (next start)\n"}, {"set input.modern_aiming=true", " (next start)\n"}}) {
        Launcher launcher;
        Window window;
        launcher.send(set);
        window.open(launcher);
        for (int i = 0; i < 3; ++i) tap(launcher, window, RB);
        REQUIRE(window.shown.find(std::string("Fast camera response") + reason) != std::string::npos);
    }
}

// A sample count that RT64 refuses: the old count stays, so the menu takes its value back and the
// launcher saves it again. Otherwise the file keeps the refused count, and the next start uses it.
static void refused() {
    Launcher launcher;
    Window window;
    window.open(launcher);
    window.menu.restore(&Options::msaa, 2);
    REQUIRE(launcher.get() == "set video.msaa=4x" && window.menu.values().msaa == 2);
    window.menu.restore(&Options::msaa, 0);
    REQUIRE(launcher.get() == "set video.msaa=off" && window.menu.values().msaa == 0);
    REQUIRE(launcher.get() == "");
    window.menu.toggle();
    window.tick();
    REQUIRE(launcher.get() == "close" && window.applied.empty());
}

static void ends() {
    {
        Launcher launcher;
        Window window;
        window.open(launcher);
        tap(launcher, window, A); // Resume has the focus.
        REQUIRE(launcher.get() == "close" && !window.menu.visible());
        window.open(launcher); // It opens again.
        window.menu.toggle();
        window.tick();
        REQUIRE(launcher.get() == "close");
    }
    for (bool replay : {false, true}) {
        Launcher launcher;
        Window window(replay);
        window.open(launcher);
        // Quit is on the last page, Game, below the rows of the table and Texture pack. RB past the last page does nothing.
        for (int i = 0; i < MENU_PAGES; ++i) tap(launcher, window, RB);
        toGameRow(launcher, window, "texture_pack");
        tap(launcher, window, Down);
        tap(launcher, window, A);
        REQUIRE(launcher.get() == ""); // It asks first, and No has the focus.
        tap(launcher, window, Right);
        tap(launcher, window, A);
        REQUIRE(launcher.get() == (replay ? "stop" : "quit"));
        window.menu.toggle();
        launcher.send("back");
        window.tick();
        REQUIRE(launcher.get() == "" && !window.menu.visible()); // The game ends now.
    }
}

// A button that is down when the menu opens stays without effect, also when another button changes the pad.
static void heldAtOpen() {
    Launcher launcher;
    Window window;
    window.menu.toggle();
    REQUIRE(launcher.get() == "open");
    launcher.send("pad 1");
    launcher.send("held");
    window.ticks(3);
    REQUIRE(window.menu.visible());
    launcher.send("pad 1001"); // Down, with A still down
    window.ticks(3);
    REQUIRE(window.menu.visible() && launcher.get() == ""); // Resume was not pressed.
    launcher.send("pad 1");
    launcher.send("pad 0");
    window.ticks(3);
    tap(launcher, window, Down); // Down moved the focus to the tab row, this one to the preset row,
    tap(launcher, window, Down); // and this one to Fullscreen.
    tap(launcher, window, A);
    REQUIRE(launcher.get() == "set video.fullscreen=true");
    // RB that is down when the menu opens does not change the page either.
    launcher.send("back");
    window.tick();
    REQUIRE(launcher.get() == "close");
    window.menu.toggle();
    REQUIRE(launcher.get() == "open");
    launcher.send("pad 400");
    launcher.send("held");
    window.ticks(3);
    launcher.send("pad 1400"); // Down, with RB still down
    launcher.send("pad 400");
    launcher.send("pad 0");
    window.ticks(3);
    tap(launcher, window, Down); // still Video: the preset row
    tap(launcher, window, Down); // Fullscreen
    tap(launcher, window, A);
    REQUIRE(launcher.get() == "set video.fullscreen=false");
}

// A launcher that is gone must not end the game.
static void hangUp() {
    for (bool open : {false, true}) {
        Launcher launcher;
        Window window;
        if (open) window.open(launcher);
        launcher.hangUp();
        window.tick();
        REQUIRE(!window.menu.visible() && !window.menu.leaving() && !window.menu.available());
        window.menu.toggle();
        window.tick();
        REQUIRE(!window.menu.held());
    }
    Window alone; // For example with --record.
    REQUIRE(!alone.menu.available());
    alone.menu.toggle();
    alone.tick();
}

#ifdef _WIN32
// Another error than a launcher that is gone: here a message larger than the window reads. The launcher holds the game
// for the menu, so it must see the end of the channel. (A socket cuts such a message on Linux, without an error.)
static void channelError() {
    for (bool open : {false, true}) {
        Launcher launcher;
        Window window;
        if (open) window.open(launcher);
        REQUIRE(!launcher.ended());
        launcher.send(std::string(300, 'x'));
        window.ticks(2);
        REQUIRE(!window.menu.available() && !window.menu.visible() && !window.menu.leaving());
        REQUIRE(launcher.ended());
    }
}
#endif

// The sample counts of the card hold each time the menu opens. RT64 play sets them once, at the start.
static void sampleCounts() {
    Launcher launcher;
    Window window;
    window.menu.setSampleCounts(2 | 4); // The card lacks 8x.
    // Up from Off goes round to 4x, the last count that the card has. Then, after the menu opened again, Down from 4x
    // goes round to Off. Each choice sends exactly one message.
    for (auto [saved, key, sent] : {std::tuple{"off", Up, "set video.msaa=4x"}, std::tuple{"4x", Down, "set video.msaa=off"}}) {
        launcher.send(std::string("set video.msaa=") + saved);
        window.open(launcher);
        // Down to the tab row and the preset row, then past the six rows above Multisampling on the
        // Video page.
        for (int i = 0; i < 9; ++i) tap(launcher, window, Down);
        tap(launcher, window, A);
        tap(launcher, window, key);
        tap(launcher, window, A);
        const auto change = launcher.get();
        std::printf("sample counts 6, from %s: \"%s\"\n", saved, change.c_str());
        REQUIRE(change == sent);
        launcher.send("back");
        window.tick();
        REQUIRE(!window.menu.visible() && launcher.get() == "close");
    }
}

// The texture pack: the launcher gives the saved one, and a new choice sends one message, also for the
// longest name. Then RT64 gets the menu's values.
static void texturePack() {
    Launcher launcher;
    Window window;
    size_t choices = 0;
    const std::string longest = std::string(PACK_NAME_BYTES - 3, 'x') + "\xE6\x97\xA5"; // ends with one character of 3 bytes
    for (auto [saved, chosen] : {std::pair{std::string("Colors"), longest}, std::pair{longest, std::string("Colors")}}) {
        launcher.send("set video.texture_pack=" + saved);
        window.menu.setPacks({"Colors", longest}, "");
        window.open(launcher);
        REQUIRE(window.menu.values().texturePack == saved);
        // To the Game page with RB, once for each opening: the menu opens on its last page. Then past its rows.
        if (saved == "Colors") for (int i = 0; i < MENU_PAGES - 1; ++i) tap(launcher, window, RB);
        else tap(launcher, window, Down);
        toGameRow(launcher, window, "texture_pack");
        tap(launcher, window, A);
        tap(launcher, window, saved == "Colors" ? Down : Up);
        tap(launcher, window, A);
        REQUIRE(launcher.get() == "set video.texture_pack=" + chosen);
        REQUIRE(window.menu.values().texturePack == chosen);
        launcher.send("back");
        window.tick();
        REQUIRE(launcher.get() == "close");
        REQUIRE(window.applied.size() == ++choices); // RT64 took the change when the menu closed.
    }
    // "Text and menus only", the row below: RT64 takes it at once too, and the pack stays.
    window.open(launcher);
    tap(launcher, window, Down);
    toGameRow(launcher, window, "texture_pack");
    tap(launcher, window, Down);
    tap(launcher, window, A);
    REQUIRE(launcher.get() == "set video.texture_pack_text_only=true");
    REQUIRE(window.menu.values().packTextOnly == 1 && window.menu.values().texturePack == "Colors");
    launcher.send("back");
    window.tick();
    REQUIRE(launcher.get() == "close" && window.applied.size() == ++choices);
    // Sharper text: RT64 takes it when the menu closes too.
    window.open(launcher);
    tap(launcher, window, Down);
    toGameRow(launcher, window, "sharp_text");
    tap(launcher, window, A);
    REQUIRE(launcher.get() == "set menu.sharp_text=true" && window.menu.values().sharpText == 1);
    launcher.send("back");
    window.tick();
    REQUIRE(launcher.get() == "close" && window.applied.size() == ++choices);
    // The same pack after a problem: RT64 gets another try.
    window.menu.setPacks({"Colors", longest}, "Not used: it is missing.");
    window.open(launcher);
    tap(launcher, window, Down);
    toGameRow(launcher, window, "texture_pack");
    tap(launcher, window, A);
    tap(launcher, window, A);
    REQUIRE(launcher.get() == "set video.texture_pack=Colors");
    REQUIRE(window.menu.values().packAgain == 1 && window.menu.values().texturePack == "Colors");
    launcher.send("back");
    window.tick();
    REQUIRE(launcher.get() == "close" && window.applied.size() == ++choices);
    // Also after another pack in the same menu. The other pack itself is no second try.
    window.open(launcher);
    tap(launcher, window, Down);
    toGameRow(launcher, window, "texture_pack");
    for (auto [step, name, tries] : {std::tuple{Down, longest, 1u}, std::tuple{Up, std::string("Colors"), 2u}}) {
        tap(launcher, window, A);
        tap(launcher, window, step);
        tap(launcher, window, A);
        REQUIRE(launcher.get() == "set video.texture_pack=" + name && window.menu.values().packAgain == tries);
    }
    launcher.send("back");
    window.tick();
    REQUIRE(launcher.get() == "close" && window.applied.size() == ++choices);
    // --texture-pack none with a saved pack: the row shows None. Choosing it still saves it, and RT64 has nothing to do.
    launcher.send("set video.texture_pack=");
    window.menu.setPacks({"Colors", longest}, "");
    window.open(launcher);
    tap(launcher, window, Down);
    toGameRow(launcher, window, "texture_pack");
    tap(launcher, window, A);
    tap(launcher, window, A);
    REQUIRE(launcher.get() == "set video.texture_pack=" && window.menu.values().packAgain == 2);
    launcher.send("back");
    window.tick();
    REQUIRE(launcher.get() == "close" && window.applied.size() == choices);
    // --texture-pack Colors with another saved pack: the row shows Colors. Choosing it saves it, and RT64 has nothing to do.
    launcher.send("set video.texture_pack=Colors");
    window.open(launcher);
    tap(launcher, window, Down);
    toGameRow(launcher, window, "texture_pack");
    tap(launcher, window, A);
    tap(launcher, window, A);
    REQUIRE(launcher.get() == "set video.texture_pack=Colors" && window.menu.values().packAgain == 2);
    launcher.send("back");
    window.tick();
    REQUIRE(launcher.get() == "close" && window.applied.size() == choices);
    // A bad name changes nothing.
    launcher.send("set video.texture_pack=../x");
    window.tick();
    REQUIRE(window.menu.values().texturePack == "Colors");
}

// The text of Auto (Panel::resolutionText) keeps the scale of the window when the menu opens again.
static void autoScale() {
    Launcher launcher;
    Window window;
    const auto vertices = [&] {
        window.open(launcher);
        window.tick();
        window.tick();
        const int count = ImGui::GetDrawData()->TotalVtxCount;
        launcher.send("back");
        window.tick();
        REQUIRE(launcher.get() == "close");
        return count;
    };
    const int unknown = vertices();
    window.menu.setAutoScale(7);
    const int whole = 4 * int(std::string("(7x,1512lines)").size());
    REQUIRE(vertices() == unknown + whole);
    REQUIRE(vertices() == unknown + whole);
}

int main() {
    try {
        texturePack();
        autoScale();
        values();
        notLive();
        preset();
        presetRunning();
        refused();
        nextStart();
        everyRefresh();
        fastCamera();
        ends();
        heldAtOpen();
        hangUp();
#ifdef _WIN32
        channelError();
#endif
        sampleCounts();
    } catch (const std::exception &error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
    return 0;
}
