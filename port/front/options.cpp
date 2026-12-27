#include "options.h"
#include "pack_name.h"

#include <algorithm>
#include <charconv>
#include <cstdlib>
#include <cstring>

// A recording of ordinary play uses RT64. So the menu of RT64 play leaves out Renderer. In N64 mode the menu is off
// during a recording, and the player could not switch back there.
const std::vector<PadSource> padSources = {
    {"none", "None", -1, -1, 0},
    {"a", "A button", 0, -1, 0}, {"b", "B button", 1, -1, 0}, {"x", "X button", 2, -1, 0},
    // Back opens the menu (the launcher's "back"), and the system can take Guide, so neither is bindable.
    {"y", "Y button", 3, -1, 0}, {"start", "Start", 6, -1, 0}, {"leftstick", "Left stick press", 7, -1, 0},
    {"rightstick", "Right stick press", 8, -1, 0}, {"leftshoulder", "Left shoulder", 9, -1, 0},
    {"rightshoulder", "Right shoulder", 10, -1, 0}, {"dpup", "D-pad up", 11, -1, 0},
    {"dpdown", "D-pad down", 12, -1, 0}, {"dpleft", "D-pad left", 13, -1, 0}, {"dpright", "D-pad right", 14, -1, 0},
    {"-lefty", "Left stick up", -1, 1, -1}, {"+lefty", "Left stick down", -1, 1, 1},
    {"-leftx", "Left stick left", -1, 0, -1}, {"+leftx", "Left stick right", -1, 0, 1},
    {"-righty", "Right stick up", -1, 3, -1}, {"+righty", "Right stick down", -1, 3, 1},
    {"-rightx", "Right stick left", -1, 2, -1}, {"+rightx", "Right stick right", -1, 2, 1},
    {"lefttrigger", "Left trigger", -1, 4, 1}, {"righttrigger", "Right trigger", -1, 5, 1},
};

// SDL scancodes (SDL_scancode.h). Escape opens the menu and F11 changes fullscreen, so neither is here.
const std::vector<KeySource> keySources = {
    {"none", "None", -1},
    {"a", "A", 4}, {"b", "B", 5}, {"c", "C", 6}, {"d", "D", 7}, {"e", "E", 8}, {"f", "F", 9}, {"g", "G", 10},
    {"h", "H", 11}, {"i", "I", 12}, {"j", "J", 13}, {"k", "K", 14}, {"l", "L", 15}, {"m", "M", 16}, {"n", "N", 17},
    {"o", "O", 18}, {"p", "P", 19}, {"q", "Q", 20}, {"r", "R", 21}, {"s", "S", 22}, {"t", "T", 23}, {"u", "U", 24},
    {"v", "V", 25}, {"w", "W", 26}, {"x", "X", 27}, {"y", "Y", 28}, {"z", "Z", 29},
    {"1", "1", 30}, {"2", "2", 31}, {"3", "3", 32}, {"4", "4", 33}, {"5", "5", 34}, {"6", "6", 35}, {"7", "7", 36},
    {"8", "8", 37}, {"9", "9", 38}, {"0", "0", 39},
    {"return", "Enter", 40}, {"backspace", "Backspace", 42}, {"tab", "Tab", 43}, {"space", "Space", 44},
    {"minus", "-", 45}, {"equals", "=", 46}, {"leftbracket", "[", 47}, {"rightbracket", "]", 48},
    {"backslash", "\\", 49}, {"semicolon", ";", 51}, {"apostrophe", "'", 52}, {"grave", "`", 53}, {"comma", ",", 54},
    {"period", ".", 55}, {"slash", "/", 56}, {"capslock", "Caps Lock", 57},
    {"f1", "F1", 58}, {"f2", "F2", 59}, {"f3", "F3", 60}, {"f4", "F4", 61}, {"f5", "F5", 62}, {"f6", "F6", 63},
    {"f7", "F7", 64}, {"f8", "F8", 65}, {"f9", "F9", 66}, {"f10", "F10", 67}, {"f12", "F12", 69},
    {"insert", "Insert", 73}, {"home", "Home", 74}, {"pageup", "Page Up", 75}, {"delete", "Delete", 76},
    {"end", "End", 77}, {"pagedown", "Page Down", 78},
    {"right", "Right arrow", 79}, {"left", "Left arrow", 80}, {"down", "Down arrow", 81}, {"up", "Up arrow", 82},
    {"kp_divide", "Keypad /", 84}, {"kp_multiply", "Keypad *", 85}, {"kp_minus", "Keypad -", 86},
    {"kp_plus", "Keypad +", 87}, {"kp_enter", "Keypad Enter", 88}, {"kp_1", "Keypad 1", 89}, {"kp_2", "Keypad 2", 90},
    {"kp_3", "Keypad 3", 91}, {"kp_4", "Keypad 4", 92}, {"kp_5", "Keypad 5", 93}, {"kp_6", "Keypad 6", 94},
    {"kp_7", "Keypad 7", 95}, {"kp_8", "Keypad 8", 96}, {"kp_9", "Keypad 9", 97}, {"kp_0", "Keypad 0", 98},
    {"kp_period", "Keypad .", 99},
    {"lctrl", "Left Ctrl", 224}, {"lshift", "Left Shift", 225}, {"lalt", "Left Alt", 226},
    {"rctrl", "Right Ctrl", 228}, {"rshift", "Right Shift", 229}, {"ralt", "Right Alt", 230},
    {"mouse_left", "Left mouse button", MOUSE_CODE + 1}, {"mouse_middle", "Middle mouse button", MOUSE_CODE + 2},
    {"mouse_right", "Right mouse button", MOUSE_CODE + 3}, {"mouse_x1", "Mouse button 4", MOUSE_CODE + 4},
    {"mouse_x2", "Mouse button 5", MOUSE_CODE + 5},
};

const std::vector<const char *> deadZones = {"0", "5", "10", "12.5", "15", "20", "25", "30"};
static const std::vector<const char *> deadZoneLabels = {"0%", "5%", "10%", "12.5%", "15%", "20%", "25%", "30%"};

int deadZoneUnits(int choice) {
    static constexpr int units[] = {0, 1638, 3276, 4096, 4915, 6553, 8192, 9830}; // percent * 32768 / 100
    return units[choice];
}

// The rows of the controls. The defaults are the fixed map sdl-xbox-n64-v1 (launcher/input/pad.cpp) and the keyboard
// layout of launcher/keyboard.h.
static void addControls(std::vector<Setting> &table) {
    static const char *const players[PLAYERS] = {"player1", "player2", "player3", "player4"};
    static const char *const keys[N64_INPUTS] = {"a", "b", "z", "start", "l", "r", "c_up", "c_down", "c_left",
        "c_right", "d_up", "d_down", "d_left", "d_right", "stick_up", "stick_down", "stick_left", "stick_right"};
    static const char *const keyKeys[N64_INPUTS] = {"key_a", "key_b", "key_z", "key_start", "key_l", "key_r",
        "key_c_up", "key_c_down", "key_c_left", "key_c_right", "key_d_up", "key_d_down", "key_d_left", "key_d_right",
        "key_stick_up", "key_stick_down", "key_stick_left", "key_stick_right"};
    static const char *const labels[N64_INPUTS] = {"A", "B", "Z", "Start", "L", "R", "C up", "C down", "C left",
        "C right", "D-pad up", "D-pad down", "D-pad left", "D-pad right", "Stick up", "Stick down", "Stick left",
        "Stick right"};
    static const char *const pads[N64_INPUTS] = {"a", "b", "lefttrigger", "start", "leftshoulder", "rightshoulder",
        "-righty", "+righty", "-rightx", "+rightx", "dpup", "dpdown", "dpleft", "dpright", "-lefty", "+lefty", "-leftx",
        "+leftx"};
    static const char *const keyboard[N64_INPUTS] = {"space", "f", "lshift", "return", "q", "e", "up", "down", "left",
        "right", "i", "k", "j", "l", "w", "s", "a", "d"};
    static std::vector<const char *> padNames, padLabels, keyNames, keyLabels;
    for (const auto &source : padSources) padNames.push_back(source.name), padLabels.push_back(source.label);
    for (const auto &source : keySources) keyNames.push_back(source.name), keyLabels.push_back(source.label);
    auto index = [](const std::vector<const char *> &names, const char *name) {
        for (size_t i = 0; i < names.size(); ++i)
            if (!std::strcmp(names[i], name)) return int(i);
        return 0;
    };
    auto row = [&](const char *section, const char *key, const char *label, const std::vector<const char *> &names,
                   const std::vector<const char *> &texts, int initial, int control) {
        Setting entry{section, key, label, nullptr, Type::Choice, initial, names, 0, int(names.size()) - 1,
                      Process::Launcher, true};
        entry.control = control;
        entry.labels = texts;
        table.push_back(entry);
    };
    for (int player = 0; player < PLAYERS; ++player) {
        for (int input = 0; input < N64_INPUTS; ++input)
            row(players[player], keys[input], labels[input], padNames, padLabels, index(padNames, pads[input]),
                padRow(player, input));
        row(players[player], "dead_zone", "Stick dead zone", deadZones, deadZoneLabels, 3,
            padRow(player, N64_INPUTS));
    }
    for (int input = 0; input < N64_INPUTS; ++input)
        row(players[0], keyKeys[input], labels[input], keyNames, keyLabels, index(keyNames, keyboard[input]),
            keyRow(input));
}

const std::vector<Setting> settingsTable = [] {
    std::vector<Setting> table = {
    {"video", "fullscreen", "Fullscreen", &Options::fullscreen, Type::Toggle, 1,
     {"false", "true"}, 0, 1, Process::Presenter, true},
    {"video", "scaling", "Scaling", &Options::scaling, Type::Choice, 0,
     {"fit", "integer"}, 0, 1, Process::Presenter, true, false, true},
    {"video", "filter", "Filter", &Options::filter, Type::Choice, 0,
     {"nearest", "linear"}, 0, 1, Process::Presenter, true, false, true},
    {"video", "renderer", "Renderer", &Options::renderer, Type::Choice, 1,
     {"software", "rt64"}, 0, 1, Process::Launcher, false, false, true},
    // Interpolation is on by default in RT64 play (ADR 0023, step 7). tools/front_control.py has the same defaults for
    // a launcher without this program. Widescreen changes the game, so it is off by default.
    {"video", "frame_interpolation", "Frame interpolation", &Options::interpolation, Type::Toggle, 1,
     {"false", "true"}, 0, 1, Process::Launcher, false, true},
    // The rate of interpolation (ADR 0023): 60 by default, also in a file without the key. The game uses
    // the nearest rate that divides the refresh of the display evenly. Matching the display shows every refresh. Both
    // change at once: RT64 takes them when the menu closes.
    {"video", "frame_rate", "Frame rate", &Options::frameRate, Type::Integer, 60,
     {}, 31, 1000, Process::Renderer, true, true, false, "%d fps", true},
    {"video", "frame_rate_match_display", "Match refresh rate", &Options::frameRateMatch, Type::Toggle, 0,
     {"false", "true"}, 0, 1, Process::Renderer, true, true},
    {"video", "widescreen", "Widescreen", &Options::widescreen, Type::Toggle, 0,
     {"false", "true"}, 0, 1, Process::Launcher, false, true},
    // The resolution of RT64 play: Auto, the default, draws at the smallest whole multiple of the N64
    // picture that fills the window, and follows the window. 1x to 7x draw at that multiple in any window. 7x is the
    // largest scale of the shadow map. Comparisons and gates keep their own scale.
    {"video", "resolution", "Resolution", &Options::resolution, Type::Choice, 0,
     {"auto", "1x", "2x", "3x", "4x", "5x", "6x", "7x"}, 0, 7, Process::Launcher, false, true, false, "%d%%", false,
     false, true},
    // Anti-aliasing in RT64 play, off by default: multisampling with 2, 4 or 8 samples, and supersampling,
    // which draws at 2 to 4 times the resolution and shrinks the picture to the window. Both change only the picture.
    // Multisampling changes at once: RT64 takes it when the menu closes and makes its targets again.
    {"video", "msaa", "Multisampling (MSAA)", &Options::msaa, Type::Choice, 0,
     {"off", "2x", "4x", "8x"}, 0, 3, Process::Renderer, true, true, false, "%d%%", false, true, true},
    // Supersampling changes at once: RT64 takes it when the menu closes and makes its targets again.
    {"video", "supersampling", "Supersampling", &Options::supersampling, Type::Choice, 0,
     {"off", "2x", "3x", "4x"}, 0, 3, Process::Renderer, true, true, false, "%d%%", false, false, true},
    // Conker's most detailed model at every distance, off by default, because it changes the game.
    // No recording carries it, so the launcher does not record such a session. The row is the last on the page, because it
    // is an extra and not a setting of the display.
    {"video", "best_model", "Best Conker model", &Options::bestModel, Type::Toggle, 0,
     {"false", "true"}, 0, 1, Process::Launcher, false, true, false, "%d%%", false, false, true},
    // Only the pictures of the texture pack for text and menus, off by default. The row is below "Texture pack"
    // on the Game page (Panel::packRow), and RT64 takes both when the menu closes.
    {"video", "texture_pack_text_only", "Text and menus only", &Options::packTextOnly, Type::Toggle, 0,
     {"false", "true"}, 0, 1, Process::Renderer, true, true, false, "%d%%", false, false, true},
    // Sound changes at once: ordinary play always runs the game's audio path, and Sound off is a mute in
    // the sound helper. Without the helper (--no-audio, --silent, --fast) the launcher marks the row next start.
    {"audio", "enabled", "Sound", &Options::enabled, Type::Toggle, 1,
     {"false", "true"}, 0, 1, Process::Audio, true},
    {"audio", "volume", "Volume", &Options::volume, Type::Integer, 100,
     {}, 0, 100, Process::Audio, true},
    // The volumes of the shadow mix (ADR 0022). Each acts on its own part of the game's sound before
    // Volume acts on the whole. Speech is every streamed line, Effects the sound player's sounds (short voice clips
    // too), Music the rest. A replay and a recovery play the game's own mix, so their menu disables these rows.
    {"audio", "music", "Music", &Options::music, Type::Integer, 100,
     {}, 0, 100, Process::Mix, true, false, false, "%d%%", false, false, false, true},
    {"audio", "effects", "Effects", &Options::effects, Type::Integer, 100,
     {}, 0, 100, Process::Mix, true, false, false, "%d%%", false, false, false, true},
    {"audio", "speech", "Speech", &Options::speech, Type::Integer, 100,
     {}, 0, 100, Process::Mix, true, false, false, "%d%%", false, false, false, true},
    // Camera inversion, off by default: the launcher swaps C left and C right in the word that the game
    // gets, and the free camera gets its stick speed with a minus sign (lookPercent). So both turn the other way round,
    // each from its own default. The launcher swaps the buttons only while the two turn the camera
    // (src/platform/cameraturn.h): side steps, the gun of the tank and the team page keep the real buttons.
    // It changes at once: the launcher swaps from the next pad on. The menu of N64 mode tells it.
    {"input", "invert_camera_x", "Invert camera left/right", &Options::invertCameraX, Type::Toggle, 0,
     {"false", "true"}, 0, 1, Process::Launcher, true},
    // The modern controls (port/src/play/play_look.h): RT64 play only, off by default, because they change the
    // gameplay. The two switches take effect at the next start, and the speeds and directions at once. Up and down, the
    // right stick has one row for the free camera and one for an aim, and so has its speed.
    {"input", "invert_camera_y", "Invert camera up/down", &Options::invertCameraY, Type::Toggle, 0,
     {"false", "true"}, 0, 1, Process::Launcher, true, true, false, "%d%%", false, false, true, true},
    {"input", "camera_stick_speed", "Camera stick speed", &Options::cameraStickSpeed, Type::Integer, 100,
     {}, 10, 400, Process::Launcher, true, true, false, "%d%%", false, false, true, true},
    {"input", "free_camera", "Free camera (changes gameplay)", &Options::freeCamera, Type::Toggle, 0,
     {"false", "true"}, 0, 1, Process::Launcher, false, true, false, "%d%%", false, false, true, true},
    {"input", "modern_aiming", "Modern aiming (changes gameplay)", &Options::modernAiming, Type::Toggle, 0,
     {"false", "true"}, 0, 1, Process::Launcher, false, true, false, "%d%%", false, false, true, true},
    {"input", "look_stick_speed", "Aim stick speed", &Options::lookStickSpeed, Type::Integer, 100,
     {}, 10, 400, Process::Launcher, true, true, false, "%d%%", false, false, true, true},
    {"input", "look_stick_invert_y", "Invert aim up/down", &Options::lookStickInvertY, Type::Toggle, 0,
     {"false", "true"}, 0, 1, Process::Launcher, true, true, false, "%d%%", false, false, true, true},
    {"input", "look_mouse_speed", "Mouse speed", &Options::lookMouseSpeed, Type::Integer, 100,
     {}, 10, 400, Process::Launcher, true, true, false, "%d%%", false, false, true, true},
    {"input", "look_mouse_invert_y", "Invert mouse up/down", &Options::lookMouseInvertY, Type::Toggle, 0,
     {"false", "true"}, 0, 1, Process::Launcher, true, true, false, "%d%%", false, false, true, true},
    // Fast camera response, the late look of rt64/README.md: on by default, also for a file without the key. It
    // changes only the pictures. The window takes it at once, but only if the launcher allows it for the session
    // (CONKER_FAST_CAMERA): ordinary play with interpolation and a modern control. In every other session the row is disabled.
    {"input", "fast_camera_response", "Fast camera response", &Options::fastCamera, Type::Toggle, 1,
     {"false", "true"}, 0, 1, Process::Presenter, true, true, false, "%d%%", false, false, true, true},
    // The aiming dot (port/src/play/play_reticle.h) changes only the picture. The game takes it at its start.
    {"input", "aiming_dot", "Aiming dot", &Options::aimingDot, Type::Toggle, 0,
     {"false", "true"}, 0, 1, Process::Launcher, false, true, false, "%d%%", false, false, true},
    {"menu", "pause_on_focus_loss", "Pause on focus loss", &Options::pauseOnFocusLoss, Type::Toggle, 0,
     {"false", "true"}, 0, 1, Process::Presenter, true},
    // Show FPS, off by default: RT64 play draws two numbers in a corner of its window (rt64/show_fps.h). The
    // game, the recordings and the picture checks never see them. N64 mode has no such text yet, so its row is disabled.
    {"menu", "show_fps", "Show FPS", &Options::showFps, Type::Toggle, 0,
     {"false", "true"}, 0, 1, Process::Presenter, true, true},
    // Sharper text, off by default: RT64 play draws new letters, speech bubbles and menu pictures. It
    // makes them from the player's ROM (rt64/conker/rt64_conker_letters.h). RT64 takes the row when the menu closes. A
    // texture pack with the same pictures wins.
    {"menu", "sharp_text", "Sharper text", &Options::sharpText, Type::Toggle, 0,
     {"false", "true"}, 0, 1, Process::Renderer, true, true, false, "%d%%", false, false, true},
    // The recording of ordinary play. Until the player chooses, the value is "default": a release does not
    // record, every other build does. The launcher knows which it is, and in a release it gives the menu "false" to
    // show. The menu itself only chooses false or true.
    {"menu", "record_sessions", "Record sessions", &Options::recordSessions, Type::Toggle, 2,
     {"false", "true", "default"}, 0, 2, Process::Launcher, false},
    // The launcher gives the game a Rumble Pak in each controller that can rumble when the game starts: the change
    // takes effect at the next start. A recording keeps its paks, so the setting never changes a replay.
    {"input", "rumble", "Rumble", &Options::rumble, Type::Toggle, 1,
     {"false", "true"}, 0, 1, Process::Launcher, false},
    };
    addControls(table);
    return table;
}();

std::array<int, 5> lookPercent(const Options &options) {
    const int camera = options.cameraStickSpeed, aim = options.lookStickSpeed, mouse = options.lookMouseSpeed;
    return {options.invertCameraX ? -camera : camera, options.lookStickInvertY ? -aim : aim, mouse,
            options.lookMouseInvertY ? -mouse : mouse, options.invertCameraY ? -camera : camera};
}

bool modernRow(const Setting &entry) {
    for (int Options::*value : {&Options::invertCameraY, &Options::cameraStickSpeed, &Options::freeCamera,
                                &Options::modernAiming, &Options::lookStickSpeed, &Options::lookStickInvertY,
                                &Options::lookMouseSpeed, &Options::lookMouseInvertY, &Options::fastCamera, &Options::aimingDot})
        if (entry.value == value) return true;
    return false;
}

// The inputs of the buttons "Classic layout" and "Modern layout" by their row: Z is 2, L 4, R 5, C up 6, C down 7, C left 8
// and C right 9 (N64_INPUTS), each with its place in the modern layout. The classic place of an input is its default. L, C left
// and C right have the same place in both, because an older button or the player can have changed them. The right stick turns the
// camera: where a modern control uses the stick, the game takes its C buttons away (play_look.c), and elsewhere they turn
// the game's own camera. With the modern layout, RB and X have no input. The note of the buttons (layoutText) names the places.
static std::vector<std::pair<const Setting *, int>> layout(const Options &options, bool modern) {
    static const std::pair<int, const char *> pads[] = {{2, "righttrigger"}, {4, "leftshoulder"}, {5, "lefttrigger"},
        {6, "y"}, {7, "rightstick"}, {8, "-rightx"}, {9, "+rightx"}}, keys[] = {{2, "mouse_left"}, {5, "mouse_right"}};
    std::vector<std::pair<const Setting *, int>> changes;
    auto add = [&](int control, const char *name) {
        for (const auto &entry : settingsTable)
            if (entry.control == control) changes.emplace_back(&entry, modern ? entry.read(name).value() : entry.initial);
    };
    for (int player = 0; player < PLAYERS; ++player)
        for (const auto &[input, name] : pads) add(padRow(player, input), name);
    for (const auto &[input, name] : keys) add(keyRow(input), name);
    // No button of the layout sends a second input. An input that the player moved to one of them gets its default, and if that
    // default is the button of one more moved input, this one gets its default too. No layout has the default of an input
    // outside its list, and no two defaults of a device are the same, so each input is here one time at most, and none is
    // without a button. Two inputs that share another button stay.
    constexpr int rows = N64_INPUTS + 1; // of one device: padRow and keyRow
    for (std::size_t i = 0; i < changes.size(); ++i) {
        const int device = changes[i].first->control / rows, value = changes[i].second;
        for (const auto &entry : settingsTable)
            if (entry.control >= 0 && entry.control / rows == device && entry.control % rows < N64_INPUTS &&
                options.at(entry) == value &&
                std::none_of(changes.begin(), changes.end(), [&](const auto &change) { return change.first == &entry; }))
                changes.emplace_back(&entry, entry.initial);
    }
    return changes;
}

std::vector<std::pair<const Setting *, int>> classicLayout(const Options &options) { return layout(options, false); }
std::vector<std::pair<const Setting *, int>> modernLayout(const Options &options) { return layout(options, true); }

const char *const menuPageNames[MENU_PAGES] = {"Video", "Audio", "Controls", "Camera", "Game"};

MenuPage menuPage(const Setting &entry) {
    const std::string section = entry.section;
    if (entry.value == &Options::packTextOnly) return MenuPage::Game; // beside the row "Texture pack"
    if (section == "video") return MenuPage::Video;
    if (section == "audio") return MenuPage::Audio;
    // The camera and the aim. With the modern controls, they need a page of their own.
    if (section == "input") return entry.value == &Options::rumble ? MenuPage::Controls : MenuPage::Camera;
    // The controls of each player are in the sections player1 to player4.
    if (section == "player1" || section == "player2" || section == "player3" ||
        section == "player4")
        return MenuPage::Controls;
    return MenuPage::Game;
}

// Modern: RT64 play with widescreen, extra pictures at every refresh of the display and the resolution of the window.
// It never sets the renderer.
const std::vector<PresetValue> &presetValues(Preset preset) {
    static const std::vector<PresetValue> none, modern = {
        {&Options::interpolation, 1}, {&Options::frameRateMatch, 1}, {&Options::widescreen, 1},
        {&Options::resolution, 0},
    };
    return preset == Preset::Modern ? modern : none;
}

Preset presetOf(const Options &options) {
    const auto &values = presetValues(Preset::Modern);
    return std::all_of(values.begin(), values.end(), [&](auto v) { return options.*v.value == v.number; }) ?
           Preset::Modern : Preset::Custom;
}

Options::Options() {
    for (const auto &entry : settingsTable) at(entry) = entry.initial;
}

int &Options::at(const Setting &entry) {
    return entry.control >= 0 ? controls.at(size_t(entry.control)) : this->*entry.value;
}

int Options::at(const Setting &entry) const {
    return entry.control >= 0 ? controls.at(size_t(entry.control)) : this->*entry.value;
}

std::optional<int> Setting::read(const std::string &text) const {
    if (type == Type::Integer) {
        int number;
        auto end = text.data() + text.size();
        auto result = std::from_chars(text.data(), end, number);
        if (result.ec == std::errc{} && result.ptr == end && number >= minimum && number <= maximum) return number;
        return {};
    }
    auto it = std::find(choices.begin(), choices.end(), text);
    if (it == choices.end()) return {};
    return int(it - choices.begin());
}

std::string Setting::text(int value) const {
    return type == Type::Integer ? std::to_string(value) : choices.at(value);
}

std::string audioMessage(const Setting &entry, int value) {
    if (entry.process != Process::Audio) return {};
    if (entry.value == &Options::volume) return "volume " + std::to_string(value);
    return std::string("set ") + entry.section + "." + entry.key + "=" + entry.text(value);
}

std::string cameraMessage(int value) {
    return std::string("set input.invert_camera_x=") + (value ? "true" : "false");
}

std::string packMessage(const std::string &name) {
    return std::string("set ") + TEXTURE_PACK_KEY + "=" + name;
}

std::vector<std::string> runningValues(const char *text) {
    std::vector<std::string> values;
    std::string rest = text ? text : "";
    while (!rest.empty()) {
        const auto comma = rest.find(',');
        if (comma) values.push_back(rest.substr(0, comma));
        rest = comma == rest.npos ? "" : rest.substr(comma + 1);
    }
    return values;
}

bool Options::set(const std::string &text) {
    auto split = text.find('=');
    if (split == text.npos) return false;
    if (!text.compare(0, split, TEXTURE_PACK_KEY)) {
        const std::string name = text.substr(split + 1);
        if (!name.empty() && !packName(name)) return false;
        texturePack = name;
        return true;
    }
    for (const auto &entry : settingsTable) {
        if (text.compare(0, split, std::string(entry.section) + "." + entry.key)) continue;
        auto number = entry.read(text.substr(split + 1));
        if (number) at(entry) = *number;
        return number.has_value();
    }
    return false;
}
