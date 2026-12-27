// The player's cartridge save: one raw EEPROM image of 2,048 bytes, in the format that emulators use. This is the
// native form of port/tools/player_save.py, with the same files, checks, repairs and texts.
//
// The launcher owns the file. The game sends the number and the 8 bytes of each block that it writes (9 bytes for each
// message, on the channel that PORT_LIVE_SAVE_FD names). A thread applies them to the image in memory and writes the
// file, so the game never waits for a disk.
//
// The files beside the save: FILE.lock (the lock of the game that uses it), FILE.bak (the save as the session found
// it), FILE.tmp (each new file before its rename), and FILE.damaged-YYYYMMDD-HHMMSS[-N] (a damaged file moved aside).
// Beside a file that the player named, or behind a link, the copy and the new file are FILE.sloprano64.bak and
// FILE.sloprano64.tmp, because FILE.bak and FILE.tmp can be the player's own files.
#pragma once

#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#include "launcher/paths.h"

namespace launcher {

// The ValueError of player_save.py. The text is for the player.
class SaveError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

// The OSError of Python, with the text that Python gives it: "[Errno 13] Permission denied: 'FILE'", or on Windows
// "[WinError 5] Access is denied: 'FILE'" for the calls that Python makes through the Win32 API.
class OsError : public std::runtime_error {
public:
    OsError(std::string text, int errnum, int winerror = 0)
        : std::runtime_error(std::move(text)), errnum(errnum), winerror(winerror) {}
    int errnum;    // the C errno, or Python's errno for a Windows error
    int winerror;  // the Windows error code, or 0
};

namespace save {

constexpr std::size_t SIZE = 2048;
constexpr std::size_t MESSAGE = 9;  // a block number and its 8 bytes
using Image = std::array<std::uint8_t, SIZE>;
Image blank();

// Why a file was not written, and what the player can do: Python's reason().
std::string reason(const std::exception &error);

// One lock for the launcher's lines on stderr. The save's thread holds it for each report. On Windows the menu holds
// it while its stderr goes to NUL (the in-process `presenter --set`), so that no report of the save is lost there.
std::recursive_mutex &stderrLock();

// The image, or nothing if no file exists. Throws SaveError if the file is not a save, OsError if it cannot be read.
std::optional<Image> readImage(const std::filesystem::path &path);

// Path.resolve() of Python: the absolute path with each link followed as far as it exists.
std::filesystem::path resolve(const std::filesystem::path &path);

// Whether the launcher itself writes and replaces this file (a resolved path).
bool ownCopy(const std::filesystem::path &path, const paths::Env &env = paths::processEnv());

// The game's end of the channel. Pass number() in PORT_LIVE_SAVE_FD (connect() sets it), let the game inherit it,
// and close it after the game started.
class ChildEnd {
public:
    ChildEnd() = default;
    explicit ChildEnd(std::intptr_t handle) : handle_(handle) {}
    ChildEnd(ChildEnd &&other) noexcept : handle_(other.handle_) { other.handle_ = -1; }
    ChildEnd &operator=(ChildEnd &&other) noexcept;
    ChildEnd(const ChildEnd &) = delete;
    ChildEnd &operator=(const ChildEnd &) = delete;
    ~ChildEnd() { close(); }
    // The descriptor on Linux and the Mac, the HANDLE on Windows.
    std::intptr_t number() const { return handle_; }
    // Write as the game does (for tests). False if the other end is gone.
    bool send(const void *data, std::size_t size);
    void close();

private:
    std::intptr_t handle_ = -1;
};

struct Options {
    double quiet = .25;  // The game writes one block at each logic frame. A save ends when no block comes for this long.
    double retry = 5;    // seconds before another try after an error
    double lastWait = 5; // seconds for the last write before Ctrl+C can end the launcher without it
    // Where the texts for the player go. The default writes each as one line to stderr.
    std::function<void(const std::string &)> report;
    // The time for the name of a damaged file, as YYYYMMDD-HHMMSS. The default is the local time now.
    std::function<std::string()> stamp;
    // The environment for the default place of the save (ownCopy).
    paths::Env env = paths::processEnv();
    // For tests: an errno that the next call of this name fails with ("fsync"), or 0. "rename" comes just before the
    // rename of a written file, after its check for a give-up; its answer is not used, so it can only wait.
    std::function<int(const char *call)> fault;
    // Catch SIGTERM and SIGHUP while the game runs, to write the last save first (Linux and the Mac).
    bool catchSignals = true;
};

class PlayerSave {
public:
    // Hold the save of one game. With repair, which is for the default file only, a damaged or missing file gets the
    // older copy. A file that the player named, or that a link of the player points to, never moves. Throws SaveError
    // with the whole text for the player.
    PlayerSave(const std::filesystem::path &path, bool repair = false, Options options = {});
    ~PlayerSave();
    PlayerSave(const PlayerSave &) = delete;
    PlayerSave &operator=(const PlayerSave &) = delete;

    // The resolved file.
    const std::filesystem::path &path() const;
    // The image that the game starts with (blank if there is no save yet).
    Image image() const;
    // Whether a save existed at the start, so the game reads the file through PORT_LIVE_EEPROM.
    bool hasStart() const;
    // For a player without a terminal: what happened to the save at the start, or "".
    const std::string &notice() const;
    // After close(): the text of a last save that did not reach the file, or "".
    std::string loss() const;

    // Give the game the starting image and the channel for its writes, and start the thread. Sets PORT_LIVE_SAVE_FD
    // and, if a save exists and env does not have it, PORT_LIVE_EEPROM. Neither end of the channel is inheritable as
    // made (close-on-exec on Linux, no inherit on Windows): the code that starts the game passes the game's end, as
    // oschannel.inherit does.
    ChildEnd connect(std::map<std::string, std::string> &env);

    // Words about a last save that is not in the file, or "". The final.eep of a recording can have it.
    std::string lost(const std::filesystem::path *recording = nullptr) const;

    // Call after the game ended. Waits until the thread wrote the last blocks. Throws SaveError with the text of a
    // lost save, unless the stack is unwinding for another exception (std::uncaught_exceptions); then it reports the
    // text. Inside a catch block nothing unwinds, so there it throws and replaces the first error: call it after the
    // catch block, or catch its SaveError there.
    //
    // If the disk does not answer and the player ends the wait with Ctrl+C, close() returns while the thread still
    // waits for the disk. That thread renames nothing more, and it keeps FILE.lock until it stops, so no other game
    // uses the save until then. (player_save.py releases the lock at once, and its thread can later replace the save
    // of the next game.)
    void close(const std::filesystem::path *recording = nullptr);

    // Before SIGTERM or SIGHUP ends the launcher: waits for the last write, as close() does, and reports a loss. The
    // session's signal thread calls it (launcher/session_signals.h, play), and so does the save's own handler
    // (Options::catchSignals) before it ends the launcher. It may run on another thread while close() runs.
    void finishForSignal();

    struct State;  // shared with the thread

private:
    std::shared_ptr<State> state_;
};

}  // namespace save
}  // namespace launcher
