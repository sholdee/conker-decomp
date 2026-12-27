// The native launcher's play role: the C++ form of port/tools/play in package mode. It starts the
// game with RT64 in the game's own window, or in N64 mode with the presenter, reads the controller,
// records the session, replays or recovers a movie, keeps the player's save, and starts the sound
// helper. The texts, the files and the bytes on each channel are those of Python play.
//
// This part has no SDL. The controller and the message windows sit behind Platform, so that the tests drive the same
// code with a scripted controller and a file of the message texts (the test variable SLOPRANO64_TEST,
// launcher/play_script.h). play/main.cpp gives the Platform of the real SDL.
//
// One addition to Python play: the crash report (launcher/crash.h). With SLOPRANO64_STOP_FACTS from the start role,
// --message-window and no automatic option, the play role writes the facts of the session and of a stop of the game,
// and leaves the stop's message window to the start role. It removes the variable from its environment at its start,
// so no child sees it.
#pragma once

#include "launcher/pad.h"

#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace launcher::play {

namespace fs = std::filesystem;

// Python's ValueError of play: a refusal or a failure with a text for the player.
struct ValueError : std::runtime_error {
    using std::runtime_error::runtime_error;
};
// play GameEnded: the game or its window ended by itself.
struct GameEnded : ValueError {
    using ValueError::ValueError;
};
// play WindowClosed: the player closed the window before there was anything to record.
struct WindowClosed : ValueError {
    using ValueError::ValueError;
};
// Python's ConnectionError (an OSError): the menu channel broke (front_control.py).
struct ConnectionError : std::runtime_error {
    using std::runtime_error::runtime_error;
};

// The options of play that the native launcher keeps, after argparse. The
// options that only developers use stay in Python play.
struct Args {
    std::optional<fs::path> rom;              // --rom FILE, or CONKER_ROM
    std::optional<std::string> renderer;      // --renderer software|rt64; None: the default
    std::optional<bool> interpolation;        // --interpolation, --no-interpolation
    std::optional<bool> widescreen;           // --widescreen, --no-widescreen
    std::optional<std::string> frameRate;     // --frame-rate N|display: "display" or the rate's decimal text
    std::optional<std::string> texturePack;   // --texture-pack NAME: the name, or empty for "none"
    bool window = false;                      // --window
    bool messageWindow = false;               // --message-window (the start role always gives it)
    std::optional<long long> frames;          // --frames N (hidden, tests)
    bool trace = false;                       // --trace (hidden)
    bool fast = false;                        // --fast (hidden, tests)
    std::optional<fs::path> record;           // --record SESSION (hidden, tests); the sessions folder by default
    bool noRecord = false;                    // --no-record
    std::optional<fs::path> replay;           // --replay MOVIE
    std::optional<fs::path> recover, out;     // --recover SESSION --out SESSION
    bool noSave = false;                      // --no-save
    bool bestModel = false;                   // --best-model: RT64 play without a recording
    std::optional<long long> stopAfterPads;   // --stop-after-pads N (hidden, tests)

    // Set by the launcher, as play's main sets them.
    bool defaultRecord = false;               // choose_default_recording
    bool recordingOff = false;                // Record sessions is off: ordinary play does not record
    bool ownSave = false;                     // choose_save
    std::optional<fs::path> save;             // the player's save in ordinary play
    std::optional<bool> audio;                // sound_on
};

// The result of the option parser: run the launcher, or end with a status and a text (help, usage error).
struct Parsed {
    Args args;
    std::optional<int> exitStatus;  // 0 for --help, 2 for a usage error
    std::string output;             // the text for stdout (help) or stderr (usage error)
};
// argparse of play with the kept options (play's __main__). program is the name in the usage line.
Parsed parseOptions(const std::vector<std::string> &arguments, const std::string &program);

// front_control.running_values: the menu rows that change at once whose value a launcher
// option sets for this run, as "section.key" and the text of the value. The window shows these in place of the saved
// values, and the file keeps its own until the player changes the row. frameRate is --frame-rate (Args::frameRate).
// sound is the sound of the helper at the start: nothing without a helper, else true, or false muted.
// mix is false when the game has no volume channel (a replay, a recovery, --record, --frames): it then plays its own
// mix, so the Music, Effects and Speech volumes that run are 100. With the channel, the saved volumes run.
std::vector<std::pair<std::string, std::string>> runningValues(const std::optional<std::string> &frameRate,
                                                               std::optional<bool> sound = std::nullopt,
                                                               bool mix = true);
// front_control.running_text: runningValues as the text of CONKER_RUNNING_VALUES for N64 mode.
std::string runningText(const std::vector<std::pair<std::string, std::string>> &values);
// The "set" lines of the menu's start, in order: each saved value, or its running value in its place, then the running
// values that saved does not name (a presenter that failed).
std::vector<std::pair<std::string, std::string>> startValues(
    const std::vector<std::pair<std::string, std::string>> &saved,
    const std::vector<std::pair<std::string, std::string>> &running);

// The system side that the launcher uses: SDL's controllers, or the test script's.
class Platform {
public:
    virtual ~Platform() = default;
    virtual PadApi &pads() = 0;
    // live_movie.Xbox(): SDL_InitSubSystem(SDL_INIT_GAMECONTROLLER). Throws ValueError with Python's text.
    virtual void startControllers() = 0;
    // play.controller_removed: SDL's queue held an SDL_CONTROLLERDEVICEREMOVED event (replay).
    virtual bool controllerRemoved() = 0;
    // MenuControl._wait in free play: SDL_FlushEvents(SDL_JOYAXISMOTION, SDL_CONTROLLERSENSORUPDATE).
    virtual void flushMotion() = 0;
    // MenuControl._resume: from now on, each SDL release event of a controller lowers the held buttons of its port
    // (SDL_AddEventWatch with launcher::release_event). Each pair is the SDL joystick instance of a port's open
    // controller and that port's held buttons. stopWatching ends it (SDL_DelEventWatch).
    virtual void watchReleases(std::vector<std::pair<int, HeldButtons *>> ports) = 0;
    virtual void stopWatching() = 0;
    // oschannel.show_message: a window with the text and one button, and wait for that button. False if it cannot.
    virtual bool showMessage(const std::string &text) = 0;
    // Whether the game's window remembers its monitor. Never in a test, unless its script says so.
    virtual bool keepsMonitor() const = 0;
};

// The folder and the programs of the package (play's HERE, PLAY, PRESENTER and NATIVE, oschannel.program).
struct Programs {
    fs::path here;       // the launcher's folder (the resolved path of its program)
    fs::path play;       // CONKER_PLAY, else conker-play beside the launcher
    fs::path presenter;  // presenter beside the launcher
    fs::path native;     // CONKER_NATIVE, else conker beside the launcher
    fs::path gpu;        // CONKER_RT64, else conker-live beside the launcher (play GPU: only plain() names it)
    fs::path nativeRt64; // CONKER_NATIVE_RT64, else conker-rt64 beside the launcher (only plain() names it)
    // The sound helper: this program in its helper role (live_audio.py in Python play).
    std::vector<std::string> audioHelper;
};
// self: the launcher's own program file.
Programs programs(const fs::path &self);

// play's __main__ after the options: the choices, the usage checks, run, and the exit status. Prints to stderr.
int main(const std::vector<std::string> &arguments, const std::string &program, const Programs &programs,
         Platform &platform);

}  // namespace launcher::play
