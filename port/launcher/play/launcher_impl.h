// The inside of the play role (launcher/play.h), shared by the files of this folder that hold the class
// Launcher. Only they include it.
#pragma once

#include "launcher/play.h"
#include "launcher/controls.h"

#include "menu.h"

#include "launcher/audio.h"
#include "launcher/crash.h"
#include "launcher/json.h"
#include "launcher/movie.h"
#include "launcher/packs.h"
#include "launcher/paths.h"
#include "launcher/player_save.h"
#include "launcher/proc.h"
#include "launcher/session_signals.h"
#include "launcher/sha.h"
#include "settings.h"  // port/front: the settings file, as `presenter --settings` reads it

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <exception>
#include <fstream>
#include <functional>
#include <limits>
#include <map>
#include <mutex>
#include <set>
#include <thread>
#include <utility>

#ifdef _WIN32
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace launcher::play {

namespace json = launcher::json;
using json::Array;
using json::Object;
using json::Value;

#ifdef _WIN32
constexpr bool WINDOWS = true;
#else
constexpr bool WINDOWS = false;
#endif

const char *const VULKAN_HINT = " RT64 needs a graphics card with an up-to-date Vulkan driver.";
const char *const NEEDS_RT64 = "needs RT64 in the game's own window";
const char *const STALL_NAME = "stalls.log";
constexpr double STALL_SECONDS = .05;
const char *const NEED_RT64 = "need RT64 in the game's own window";

// Python's try ... finally: body, then cleanup, and an error of the cleanup replaces the body's.
template <typename Body>
auto finally_run(Body body, const std::function<void()> &cleanup) -> decltype(body()) {
    std::exception_ptr error;
    std::optional<decltype(body())> result;
    try {
        result.emplace(body());
    } catch (...) {
        error = std::current_exception();
    }
    cleanup();
    if (error) std::rethrow_exception(error);
    return std::move(*result);
}

// --- The settings: presenter --settings as one snapshot (front_control._settings) ---

struct SavedValues {
    // SavedSettings.values: "section.key" and the value in the order of `presenter --settings`, without [rom].
    std::vector<std::pair<std::string, std::string>> values;
    std::map<std::string, std::map<std::string, std::string>> sections;

    std::optional<std::string> get(const std::string &key) const {
        for (const auto &[name, value] : values)
            if (name == key) return value;
        return std::nullopt;
    }
    std::optional<std::string> get(const std::string &section, const std::string &key) const {
        auto s = sections.find(section);
        if (s == sections.end()) return std::nullopt;
        auto k = s->second.find(key);
        if (k == s->second.end()) return std::nullopt;
        return k->second;
    }
};

using Identity = std::optional<std::pair<std::uint64_t, std::uint64_t>>;

struct Ending {
    std::optional<std::string> error;  // str() of the error that ended play
    std::exception_ptr errorObject;     // that error, for Python's "error is not ending.error"
    bool errorIsOs = false;             // that error is an OSError (plain() shows its strerror)
    std::string why;                    // why the game ended by itself
    std::string recording;              // what became of the recording
    std::string unrecorded;             // ordinary play: why its recording is not complete or not there, for the player
    bool unrecordedFull = false;        // because the disk is full
    bool lost = false, closed = false, stuck = false;
    save::PlayerSave *save = nullptr;   // the player's save, if this run has one
    std::optional<proc::Status> status; // the game's status when it ended by itself, for the crash report
};

// play_texts.cpp
std::string text(const fs::path &path);
bool is_os_error(const std::exception &e);
bool is_value_error(const std::exception &e);
bool is_game_ended(const std::exception &e);
bool is_connection_error(const std::exception &e);
[[noreturn]] void broken_pipe();
std::string repr(const Value &value);
bool space(char c);
std::string changes_repr(const std::vector<std::uint32_t> &changes);
std::string path_named(const std::system_error &error);
std::string sentence(std::string text, bool capital = true);
std::string quoted(const std::string &word);

// graphics_choice.cpp
SavedValues snapshot_now();
movie::View stored_view(const Value *replay);
// The widescreen of a movie for the player: "4:3", "16:9 widescreen" or "widescreen".
std::string view_name(const movie::View &view);
// view_name with the stored numbers, for a message about two views: "widescreen (shape 73:45)".
std::string view_shape(const movie::View &view);

// stalls.cpp
void stall(double start, const char *call, double threshold = STALL_SECONDS);
void stall_field();
void stall_end(bool give);
void stall_close(const std::optional<fs::path> &session);
#ifndef _WIN32
extern int gStallFd;
extern std::mutex gStallHold;
extern int gStallFile;
extern long gStallFaults;
long major_faults();
#endif

// session_folders.cpp
bool executable(const fs::path &path);
bool is_file(const fs::path &path);
bool is_dir(const fs::path &path);
bool space_needed(const movie::RecordJournal &journal);
bool remove_folder(const fs::path &path);
void discard_empty_session(const fs::path &directory);
bool drop_session(const fs::path &directory);
Identity folder_identity(const fs::path &directory);
void discard_failed_recovery(const fs::path &directory, const Identity &made);
void write_bytes(const fs::path &path, const std::string &data);

// renderer_choice.cpp
void start_drain(proc::Child &renderer, proc::Channel reader);

// movie_loop.cpp
std::string pad_message(const std::vector<std::uint32_t> &words);
std::vector<std::uint32_t> port_words(std::uint32_t port1, PadPorts *ports, int version, look::Sticks &sticks);
bool nonneutral(const Value &sample, int version);
look::Look look_input(look::Sticks sticks, std::vector<std::uint32_t> &words, MenuControl *menu, unsigned turns, bool invert,
                      const look::Start *looking, const look::Percent &percent, look::Away &away);
unsigned camera_turns(char byte);

class Launcher {
public:
    Launcher(Args &args, const Programs &programs, Platform &platform)
        : args_(args), p_(programs), platform_(platform) {}

    int run();
    // preferences(): the saved volume, and the saved renderer for free play (play's __main__).
    long long preferences();
    // --best-model in N64 mode, from the start or after RT64 failed: the option goes off, and the player reads it.
    void no_best_model();
    // Best Conker model of the menu: off until the player turns it on.
    bool best_model() { return settings().get("video", "best_model") == "true"; }
    void volume(long long value) { volume_ = value; }
    // Record sessions of the menu: the player's choice, else off in a release and on in every other build.
    bool records() {
        const auto saved = settings().get("menu", "record_sessions");
        return saved == "true" || (saved != "false" && !paths::release(p_.here));
    }
    // The facts file of the crash report (launcher/crash.h): the start role gave it, and a player is at the screen.
    void facts(fs::path path) { facts_ = std::move(path); }

private:
    Args &args_;
    const Programs &p_;
    Platform &platform_;
    Ending ending_;
    std::optional<SavedValues> saved_;
    Controls controls_;  // the maps of ordinary play: xbox, the ports and the menu point here
    std::optional<long long> volume_;  // play's __main__: preferences() when the presenter is usable
    std::unique_ptr<save::PlayerSave> save_;
    // The launcher's copy of the game's end of the save's channel. The save makes its last try when all copies are closed:
    // run() closes this one after the recording gave its space back.
    std::optional<save::ChildEnd> save_end_;
    // The folder of a failed recording without a confirmed pad is gone, and another session can have its name now: from
    // then on this session uses no path in it.
    bool released_ = false;
    signals::Session *session_ = nullptr;  // run(): the owner of SIGTERM and SIGHUP while the session lasts
    const proc::Graces &graces_ = proc::defaultGraces();
    std::optional<fs::path> facts_;  // the crash report's facts file, or none
    crash::Facts known_;             // what it holds

    // An automatic run: nobody plays, and no window waits for an answer.
    bool automatic() const {
        return args_.fast || args_.frames || args_.recover || args_.replay || args_.stopAfterPads;
    }
    // Ordinary play goes on without its recording when that cannot be written: the player did not ask for it, and the
    // game and the save matter more. --record and an automatic run end with the error.
    bool plays_on() const { return args_.defaultRecord && !automatic(); }
    // The recording of ordinary play ended by an error of its files. what: "stopped early", for the window.
    void unrecorded(const std::string &what, const FileError &error, bool went_on);
    void recording_failed(const movie::RecordJournal &journal, const FileError &error, bool went_on);
    // Ordinary play's recording is over, for any reason: its files take no more space, and on a full disk they give
    // back what --recover does not need. Before the save's last try.
    void recording_over(movie::RecordJournal &journal) const;

    // The crash report: the session's folder as soon as it exists, then what became of it.
    void note_session(const fs::path &directory);
    void note_recording(const char *state);

    const SavedValues &settings() {
        if (!saved_) saved_ = snapshot_now();
        return *saved_;
    }
    std::optional<std::vector<std::string>> select_renderer();
    std::vector<std::string> presenter_command();
    void require_game();
    std::vector<std::string> fallback(const std::string &reason, bool os_error);
    std::vector<std::string> chosen_graphics();
    std::string chosen_frame_rate();
    std::vector<std::string> chosen_antialiasing();
    std::string chosen_texture_pack();
    std::vector<std::string> chosen_resolution();
    bool camera_play() const;
    bool camera_inverted();
    std::vector<std::string> graphics_arguments(const std::vector<std::string> &saved, const Value *replay,
                                                const std::string &rate);
    void report_ignored();
    // runningValues, with what Record sessions means in a release while the player did not choose.
    std::vector<std::pair<std::string, std::string>> running_values(std::optional<bool> sound, bool mix);
    // play plain: the text of an error for the window, without the folders of this computer.
    std::string plain(const std::string &error, bool os_error = false) const;
    // play message_window: the text in a window, for a player without a terminal. Automatic runs never wait.
    void message_window(const std::string &text);
public:
    // play report: show why the session failed, if it did. error: the error that fail() got, with its text.
    void report(const std::exception_ptr &error = nullptr, const std::string &error_text = "None",
                bool error_is_os = false);
private:
    void game_ended(proc::PlayWindow *window, proc::Child *renderer, proc::Child &game);

    struct Movie {
        Array samples, states;
        std::optional<Value> endpoint;
        std::string final;
        Array device;  // version 6: the [read, ordinal] pairs of the device changes
    };
    struct Render {  // the renderer: the game's window (RT64) or the presenter
        proc::PlayWindow *window = nullptr;
        proc::Child *child = nullptr;
        std::optional<proc::Status> poll() { return window ? window->poll() : child->poll(); }
        proc::Status wait(double timeout) { return window ? window->wait(timeout) : child->wait(timeout); }
    };
    std::string receive(proc::Channel &channel, std::size_t size, Render &renderer, bool finishing = false,
                        const char *late = nullptr);
    std::string close_movie(proc::Channel &channel, Render &renderer);
    Movie movie_play(proc::Channel &channel, Render &renderer, Xbox &xbox, PadPorts *ports, const Value *replay,
                     movie::RecordJournal *journal, bool play_on_after_disconnect,
                     const std::function<void()> &recording_ended, MenuControl *menu, Motors *motors,
                     bool device = false, const look::Start *looking = nullptr);
    int launch(const fs::path *directory, const movie::Parent &parent_digest, const Value *replay,
               const std::string &seed, Xbox &xbox, movie::RecordJournal *journal, std::optional<std::vector<std::string>> render,
               bool recovering, save::PlayerSave *save);
};

}  // namespace launcher::play
