#pragma once

#include <array>
#include <optional>
#include <string>
#include <utility>
#include <vector>

struct Setting;

// The controls: one binding set for each of the 4 players. Each player binds every N64 input to an input
// of an SDL game controller, and has a dead zone for the stick. Player 1 also binds each N64 input to a key or a mouse
// button. The launcher maps with them in ordinary play (port/launcher/include/launcher/controls.h).
constexpr int PLAYERS = 4;
// The N64 inputs in the order of the rows: A, B, Z, Start, L, R, C up, down, left, right, D-pad up, down, left, right,
// then the stick up, down, left, right.
constexpr int N64_INPUTS = 18;
// The rows of the controls: for each player its N64 inputs and its dead zone, then the keys of player 1.
constexpr int CONTROL_ROWS = PLAYERS * (N64_INPUTS + 1) + N64_INPUTS;
constexpr int keyRow(int input) { return PLAYERS * (N64_INPUTS + 1) + input; }
constexpr int padRow(int player, int input) { return player * (N64_INPUTS + 1) + input; } // input N64_INPUTS: dead zone

// An input of an SDL game controller that a player can bind: a button (SDL_GameControllerButton), or one direction of
// an axis (SDL_GameControllerAxis). name is its text in the settings file, as in SDL's mapping strings.
struct PadSource {
    const char *name, *label;
    int button;    // 0 to 14, or -1 for an axis
    int axis;      // 0 to 5, or -1 for a button
    int direction; // 1 or -1 for an axis
};
extern const std::vector<PadSource> padSources; // the first is "none"
// A key (an SDL scancode) or a mouse button (code 1000 + SDL button number) that player 1 can bind.
struct KeySource {
    const char *name, *label;
    int code;
};
constexpr int MOUSE_CODE = 1000;
extern const std::vector<KeySource> keySources; // the first is "none"
// The dead zones of the stick, in percent of the axis. 12.5 is 4096 of SDL's 32768 (live_movie.map_pad).
extern const std::vector<const char *> deadZones;
int deadZoneUnits(int choice); // the dead zone in SDL axis units

// The menu's options and their values, without any file access. RT64 play draws the menu inside the game process,
// and that process must never open the settings file (ADR 0022). So it uses this header, not settings.h.
// Choices use their index in choices. Keep the window's effective fullscreen state separate, so that --window
// never gets written back with an unrelated edit.
struct Options {
    int fullscreen, scaling, filter, renderer, enabled, volume, music, effects, speech, pauseOnFocusLoss;
    int showFps; // the pictures of the display and of the game each second, in a corner of the window
    int interpolation, frameRate, frameRateMatch, widescreen, resolution, msaa, supersampling, invertCameraX;
    // The modern controls: off by default, and the speeds in percent with their directions.
    int freeCamera, modernAiming, invertCameraY, cameraStickSpeed, lookStickSpeed, lookStickInvertY, lookMouseSpeed, lookMouseInvertY;
    int fastCamera; // each picture turns the view by the newest movement of the mouse and the stick
    int aimingDot; // a dot at the point that a shot hits, where the game shows no sight of its own
    int rumble; // a Rumble Pak for each controller that can rumble
    int recordSessions; // 0 off, 1 on, 2 no choice yet: off in a release, else on

    // The texture pack of RT64 play, by its name (pack_name.h), or empty for none. It is no row of the table,
    // because its choices are the packs that the player has. No preset changes it.
    std::string texturePack;
    int bestModel;    // Conker's most detailed model at every distance
    int packTextOnly; // only the pictures of the pack for text and menus
    int sharpText; // new letters, speech bubbles and menu pictures at a higher resolution, from the ROM
    unsigned packAgain = 0; // How often the player chose the same pack again after a problem. RT64 then opens it again. Not saved.

    // The value of each row of the controls, by its row number (padRow, keyRow): an index in padSources, deadZones
    // or keySources.
    std::array<int, CONTROL_ROWS> controls;

    Options();
    bool set(const std::string &text); // "section.key=value". False if the option or its value is unknown.
    int &at(const Setting &entry);     // the value of a row of the table
    int at(const Setting &entry) const;
};

enum class Type { Toggle, Choice, Integer };
// Renderer: RT64 play takes the row at once, when the menu closes. The launcher also passes it at the start.
// Audio: the sound helper takes the row at once (volume, and Sound as a mute). Mix: a volume of the shadow
// mix (Music, Effects, Speech). The launcher sends it to the game, only in ordinary play.
enum class Process { Presenter, Launcher, Audio, Renderer, Mix };

struct Setting {
    const char *section, *key, *label;
    int Options::*value;
    Type type;
    int initial;
    std::vector<const char *> choices;
    int minimum, maximum;
    Process process;
    bool immediate;
    bool needsRt64 = false; // The menu of N64 mode shows the row but disables it.
    bool needsN64 = false;  // The menu of RT64 play leaves the row out.
    const char *format = "%d%%"; // The value of an integer slider.
    bool refreshRates = false; // The slider moves over the even rates of the display (frame_rate.h).
    bool sampleCounts = false; // Each choice after the first is a sample count that the card may lack.
    bool rt64Menu = false; // The menu of N64 mode leaves the row out, so that its rows fit at 648 pixels.
    bool notInReplay = false; // The menu of a replay or a recovery shows the row but disables it.
    int control = -1; // A row of the controls (Options::controls), not of the main menu. value is then nullptr.
    std::vector<const char *> labels = {}; // The texts of the choices in the menu, if not the choices themselves.

    std::optional<int> read(const std::string &text) const;
    std::string text(int value) const;
};

// The message that the menu of N64 mode sends to the launcher for a change of camera inversion, which applies at once.
// That menu saves the file itself. The RT64 window sends the same line.
std::string cameraMessage(int value);
// The message for a new texture pack, "set video.texture_pack=NAME". The launcher saves it as any other row.
constexpr const char *TEXTURE_PACK_KEY = "video.texture_pack";
std::string packMessage(const std::string &name);
// The rows of CONKER_RUNNING_VALUES, "section.key=value" separated by commas: a value that a launcher option runs in
// this session (front_control.running_values). N64 mode reads the file itself, so the launcher names these. The menu
// shows them in place of the saved values until the player changes the row, and the file keeps its own.
std::vector<std::string> runningValues(const char *text);

extern const std::vector<Setting> settingsTable;

// The speeds of the modern controls in percent, negative in the other direction: stick X, stick Y in an aim, mouse X, mouse Y
// and stick Y for the free camera (launcher/look.h). Camera inversion also turns the right stick round.
std::array<int, 5> lookPercent(const Options &options);

// The rows of the modern controls. The menu of RT64 play has them, and N64 mode leaves them out.
bool modernRow(const Setting &entry);

// The button "Modern layout" on the Controls page: each control row that it changes, with the
// value. Aim (R) goes to the left trigger and the right mouse button, and fire (Z) to the right trigger and the left
// mouse button. If the player gave one of these buttons to another input, that input gets its default back (options.cpp).
std::vector<std::pair<const Setting *, int>> modernLayout(const Options &options);
// The button "Classic layout" beside it: the same rows with their defaults, and the same rule for another input.
std::vector<std::pair<const Setting *, int>> classicLayout(const Options &options);

// The message that the menu of N64 mode sends to the launcher for a change of a sound helper row: "volume N", or
// "set audio.enabled=true|false" (Sound). Empty for another row. That menu saves the file itself.
std::string audioMessage(const Setting &entry, int value);

// The line below Record sessions in N64 mode. While it records, Escape ends the session and there is no menu.
constexpr const char *recordText = "Keeps your input for a fault report. Connect a controller before the start.";
// The line in RT64 play, where a session with a modern control records without a controller too.
constexpr const char *recordModernText = "Keeps your input for a fault report. Connect a controller before the start, or "
                                         "turn on free camera or modern aiming.";
// The best model changes the game, and no recording carries it. The line below its row, and the line
// below Record sessions while it is on.
constexpr const char *bestModelText = "Best model: single player only. Sessions are not recorded.";
constexpr const char *recordBestModelText = "A session with Best Conker model is not recorded, also with this row on.";
constexpr const char *recordN64Text =
    "While it records, N64 mode has no menu. To turn it off, start without a controller.";

// The line below Free camera (port_freeCameraTakes).
constexpr const char *freeCameraText = "Off in the multiplayer levels where left and right C walk sideways.";
// The line below Aiming dot.
constexpr const char *aimingDotText = "Only with modern aiming, and only for two weapons without a sight.";
// The note below the buttons "Classic layout" and "Modern layout": what each sets, to read before the press.
constexpr const char *layoutText = "Classic: Z left trigger, R right shoulder button,\n"
                                   "C buttons right stick.\n"
                                   "Modern: aim left trigger, fire right trigger,\n"
                                   "camera right stick. Mouse: right aims, left fires.";

// The pages of the menu, in the order of its tab row. A row of the table is on the page of its section in
// the settings file: [video] on Video, [audio] on Audio, [input] on Camera, but Rumble and [player1] to [player4] on
// Controls, and [menu] and any other section on Game. So a new row needs no page of its own.
enum class MenuPage { Video, Audio, Controls, Camera, Game };
constexpr int MENU_PAGES = 5;
extern const char *const menuPageNames[MENU_PAGES];
MenuPage menuPage(const Setting &entry);

// The presets. A preset only sets other settings and is never saved itself: the menu of RT64
// play shows Modern while all its values hold, and Custom after any other change. Original is N64 mode, reached only
// at the start (--original, the same as --renderer software), so choosing a preset never switches the
// renderer.
enum class Preset { Custom, Modern };
struct PresetValue {
    int Options::*value;
    int number;
};
const std::vector<PresetValue> &presetValues(Preset preset); // empty for Custom
// The label of Original. The menu shows it below the preset row.
constexpr const char *presetOriginalText =
    "Checked frame by frame against the original game running on a reference emulator.";
// RT64 play: how to start Original, before the label.
constexpr const char *presetOriginalStart = "Original: start the game with --original.";
Preset presetOf(const Options &options);
