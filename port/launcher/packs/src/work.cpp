#include "work.h"

#include <algorithm>
#include <fstream>
#include <vector>
#ifdef _WIN32
#include <windows.h>
#endif

namespace fs = std::filesystem;

namespace launcher {
namespace packs {
namespace {

std::string content(const fs::path &path) {
    std::string text(4096, '\0');  // A state file is shorter.
    std::ifstream in(path, std::ios::binary);
    in.read(text.data(), std::streamsize(text.size()));
    text.resize(size_t(in.gcount()));
    return text;
}

struct Files {
    std::vector<fs::path> pictures, state;
    bool pure = true;    // nothing else is in the folder
    bool links = false;  // a link has a name of the converter
};

Files list(const fs::path &work) {
    Files files;
    const auto add = [&](std::vector<fs::path> &to, const fs::path &path) {
        if (plainFile(path)) to.push_back(path);
        else files.pure = false, files.links = files.links || fs::is_symlink(path);
    };
    for (const auto &e : fs::directory_iterator(work)) {
        const fs::path name = e.path().filename();
        if (name == Kinds[0] || name == Kinds[1]) {
            if (!realFolder(e.path())) { files.pure = false, files.links = true; continue; }
            for (const auto &picture : fs::directory_iterator(e.path())) {
                if (pictureName(picture.path().filename())) add(files.pictures, picture.path());
                else files.pure = false;
            }
        } else if (name == "state" || name == "state.part") add(files.state, e.path());
        else if (name == "rt64.json" || name == "rt64.json.part") add(files.pictures, e.path());
        else files.pure = false;
    }
    return files;
}

}  // namespace

bool plainFile(const fs::path &path) { return fs::is_regular_file(fs::symlink_status(path)); }

fs::path workFolder(const fs::path &folder, const fs::path &name) {
    fs::path work = folder / ".";
    work += name;
    work += ".part";
    return work;
}

bool realFolder(const fs::path &path) {
#ifdef _WIN32
    const DWORD is = GetFileAttributesW(path.c_str());
    return is != INVALID_FILE_ATTRIBUTES && (is & FILE_ATTRIBUTE_DIRECTORY) && !(is & FILE_ATTRIBUTE_REPARSE_POINT);
#else
    return fs::is_directory(fs::symlink_status(path));
#endif
}

bool pictureName(const fs::path &name) {
    const auto &s = name.native();
    const fs::path end = s.size() > 16 ? fs::path(s.substr(16)) : fs::path();
    return (end == ".dds" || end == ".dds.part") &&
           std::all_of(s.begin(), s.begin() + 16, [](auto c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'); });
}

Work look(const fs::path &work) {
    Work found;
    found.there = fs::exists(fs::symlink_status(work));
    if (!found.there || !realFolder(work)) return found;
    const Files files = list(work);
    std::string begin;  // A computer that stops at the wrong moment leaves only state.part, or files without a byte.
    bool empty = true;
    for (const auto &file : files.state) {
        const std::string text = content(file);
        if (file.filename() == "state") found.state = text;
        if (file.filename() == "state" || begin.empty()) begin = text.empty() ? begin : text;
        empty = empty && text.empty();
    }
    for (const auto &file : files.pictures) empty = empty && fs::file_size(file) == 0;
    found.ours = begin.rfind("converter ", 0) == 0 || (files.pure && empty);
    found.pure = found.ours && files.pure;
    found.links = files.links;
    return found;
}

bool deleteWork(const fs::path &work) {
    std::error_code left;
    if (look(work).pure) {
        const Files files = list(work);
        for (const auto &file : files.pictures) fs::remove(file, left);
        // This deletes only an empty folder, so a file that came in the meantime stays.
        bool gone = true;
        for (const char *kind : Kinds) fs::remove(work / kind, left), gone = gone && !left;
        if (gone) {
            for (const auto &file : files.state) fs::remove(file, left);
            fs::remove(work, left);
        }
    }
    return !fs::exists(fs::symlink_status(work, left));
}

}  // namespace packs
}  // namespace launcher
