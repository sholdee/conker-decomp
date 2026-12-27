// The file calls of player_save.py, each with the error text that Python gives (internal to the save code).
//
// Python raises OSError("[Errno N] TEXT: 'FILE'") from the C library, and on Windows "[WinError N] TEXT: 'FILE'"
// from the Win32 calls of its os module (rename, unlink, mkdir, listdir, stat). Each call here uses the call that
// Python uses, so the texts and the error numbers are the same.
#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "launcher/player_save.h"

namespace launcher {
namespace save {
namespace files {

namespace fs = std::filesystem;
using Fault = std::function<int(const char *call)>;

// Python's repr() of the text of a path: 'NAME', or "NAME" if it holds a ' and no ".
std::string repr(const fs::path &path);

// OSError of a C library call: "[Errno N] TEXT" and ": 'A'" and " -> 'B'" for the names that are given.
[[noreturn]] void raiseErrno(int errnum, const fs::path *a = nullptr, const fs::path *b = nullptr);

#ifdef _WIN32
// Python's errno for a Windows error, for the errors that the save and the start meet (CPython's winerror_to_errno).
int errnoOf(unsigned long error);
// The text of a Windows error in an OSError: the system's, without its end of line and full stop, or
// "Windows Error 0xHEX" if the system has none.
std::wstring windowsText(unsigned long error);
#endif

// read_image's open and read: up to limit bytes, and the size of the open file. Nothing if no file exists.
struct Read {
    std::string data;
    std::uint64_t size = 0;
};
std::optional<Read> read(const fs::path &path, std::size_t limit);

// write_new: a new file with data, written through to the disk. It gets the access rights of like, if that exists,
// and the owner can always write it. After an error the new file is gone.
void writeNew(const fs::path &path, const std::string &data, const fs::path &like, const Fault &fault);

void unlink(const fs::path &path);           // Path.unlink()
void unlinkMissingOk(const fs::path &path);  // Path.unlink(missing_ok=True)
void rename(const fs::path &from, const fs::path &to);  // os.rename
void replace(const fs::path &from, const fs::path &to);  // oschannel.replace: rename over, survives a power loss
void flushFolder(const fs::path &path);  // oschannel.flush_folder: no error
void makeFolder(const fs::path &path, unsigned mode = 0700);  // Path.mkdir(mode, exist_ok=True)
// Path.mkdir(mode, parents, exist_ok): with parents, the missing parents get the mode 0o777 (less the umask).
void makeFolders(const fs::path &path, unsigned mode, bool parents, bool existOk);

// The tests of pathlib. They are false after an error.
bool isDir(const fs::path &path);
bool exists(const fs::path &path);     // follows links
bool lexists(const fs::path &path);    // os.path.lexists
bool isSymlink(const fs::path &path);
bool writable(const fs::path &path);   // os.access(path, os.W_OK)
bool samefile(const fs::path &a, const fs::path &b);  // false if either cannot be read
std::vector<fs::path::string_type> listdir(const fs::path &path);  // os.listdir

// The lock file: open(path, "ab") and oschannel.lock.
class Lock {
public:
    explicit Lock(const fs::path &path);
    ~Lock();
    Lock(const Lock &) = delete;
    Lock &operator=(const Lock &) = delete;
    // False if another process has the lock.
    bool take();

private:
    int fd_ = -1;
};

// Python's Path.resolve(strict=False), as os.path.realpath of Python 3.13 and newer on Linux and the Mac.
fs::path resolve(const fs::path &path);

}  // namespace files
}  // namespace save
}  // namespace launcher
