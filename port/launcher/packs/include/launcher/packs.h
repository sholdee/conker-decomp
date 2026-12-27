// Texture packs of N64 emulators (.htc), converted into packs for RT64: a folder with rt64.json and DDS pictures.
//
// An .htc file is a gzip file with one picture (RGBA, 8 bits) after the other. Each picture has the old name of a
// texture: a checksum of the texels and one of the palette. port/textures/names.txt gives the RT64 names for it.
#pragma once

#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <filesystem>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>

namespace launcher {
namespace packs {

// A pack that cannot be converted. The text is for the player.
class PackError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

// The pack itself is at fault, so another try with the same file cannot help. The converter's work is gone.
class BadPack : public PackError {
public:
    using PackError::PackError;
};

// Shared with the thread that converts.
struct Progress {
    std::atomic<int> percent{0};
    std::atomic<bool> stop{false};  // set by the caller, once: the conversion ends soon and keeps its finished pictures
};

struct Result {
    bool finished = false;   // false: stopped. The next call goes on from the finished pictures.
    size_t pictures = 0;     // in the pack
    size_t written = 0;      // converted by this call
    size_t kept = 0;         // converted by an earlier call that was stopped
    size_t equal = 0;        // the same picture as an earlier one, so it has no file of its own
    size_t twice = 0;        // a second picture with the same old name: the first one counts
    size_t noTexture = 0;    // for no texture of this game
    size_t otherKind = 0;    // not RGBA with 8 bits: left out
    size_t names = 0;        // RT64 names in rt64.json
    uint64_t memory = 0;     // the most bytes for pictures at one time, as counted before each picture is read
};

// The tests give smaller ones.
struct Limits {
    uint64_t unpacked = 16ull << 30;   // bytes of a pack
    uint64_t memory = 256ull << 20;    // bytes for pictures at one time. A picture that needs more is alone.
    uint64_t disk = ~0ull;             // free bytes that may be used
};

// The table of names in this program (port/textures/names.txt).
std::string_view textureNames();

// Converts FILE (NAME.htc) into the folder FOLDER/NAME. It works in FOLDER/.NAME.part and renames that folder at the
// end, so a half pack never has the name of a pack. The calling thread reads and threads more threads compress, all
// with low priority: call it from a thread of its own.
//
// Memory: each picture counts with all that the work on it needs, before it is read. Together that is up to 256 MiB. A
// picture that needs more is alone: the largest one, 8192 x 8192, needs about 660 MiB.
//
// After a stop, a crash or an error of the disk, the next call with the same file goes on. It takes a finished picture
// again if its name and its size are right and does not read what is in it.
//
// Throws PackError, also if FOLDER/NAME exists, if another process converts a pack in FOLDER (FOLDER/.lock), or if
// .NAME.part is not the converter's own.
Result convertHtc(const std::filesystem::path &file, const std::filesystem::path &folder, unsigned threads,
                  Progress &progress, std::string_view names = textureNames(), const Limits &limits = {});

// Deletes the unfinished folders in FOLDER that no call goes on with, because their .htc file is gone or NAME is there.
// It asks the state file in each folder for that file, and does not touch a folder without a state file of the converter
// or with any other file in it. No error: what cannot be deleted stays.
// With KEEP (UTF-8, empty for none), the folder of every other pack goes too, because the player chose KEEP.
void clearUnfinished(const std::filesystem::path &folder, const std::optional<std::string> &keep = {});

// Converts the pack that the player chose, while the game runs. The menu is in the game's process, so it learns the
// state from a file in the folder of the packs: .converting has three lines, "Sloprano 64 converts", the name of the
// pack, and the percent or "!" and the reason of a failure. When the folder NAME exists, the pack is ready. A file of the
// player with this name stays as it is, and the menu then shows no percent.
class Converter {
public:
    // threads: those that compress, beside the one that reads. One during play, because the game must stay smooth.
    explicit Converter(std::filesystem::path folder, unsigned threads = 1, std::string_view names = textureNames());
    // Stops a conversion. Its finished pictures stay for the next time.
    ~Converter();
    Converter(const Converter &) = delete;
    Converter &operator=(const Converter &) = delete;
    // The chosen pack (UTF-8), or empty for none. If it is only there as NAME.htc, its conversion starts. A running
    // conversion of another pack stops. This call does not wait for a conversion, only for a write of the state file.
    void choose(const std::string &name);

private:
    void run();
    void convert(const std::string &name, std::unique_lock<std::mutex> &lock);

    const std::filesystem::path folder;
    const unsigned threads;
    const std::string_view names;
    std::mutex mutex;
    std::condition_variable changed;
    std::string wanted;
    bool fresh = false, over = false;
    std::thread thread;  // starts with the first pack that needs it
};

}  // namespace packs
}  // namespace launcher
