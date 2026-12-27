// The folder .NAME.part, where the converter works. It lies beside the player's own files, so nothing is deleted by its
// name alone.
#pragma once

#include <filesystem>
#include <string>

namespace launcher {
namespace packs {

// Flat pictures have no smaller levels, so each kind has a folder.
constexpr const char *Kinds[] = {"2d", "3d"};

std::filesystem::path workFolder(const std::filesystem::path &folder, const std::filesystem::path &name);

// A folder that is no link (Windows: and no junction).
bool realFolder(const std::filesystem::path &path);

// A file that is no link.
bool plainFile(const std::filesystem::path &path);

// The name of a picture that the converter writes, or of one that it did not finish: 16 digits, .dds, and .part.
bool pictureName(const std::filesystem::path &name);

struct Work {
    bool there = false;  // something has this name
    bool ours = false;   // a real folder with the state file of the converter, or one without any content
    bool pure = false;   // ours, and it holds only what the converter writes
    bool links = false;  // a link has the name of a file or folder of the converter, so writing goes to another place
    std::string state;
};
Work look(const std::filesystem::path &work);

// Deletes the folder if it is pure, file by file, and the state file last. False if something still has the name.
bool deleteWork(const std::filesystem::path &work);

}  // namespace packs
}  // namespace launcher
