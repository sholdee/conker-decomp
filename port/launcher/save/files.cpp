#include "files.h"

#include <cerrno>
#include <cstring>
#include <cwchar>
#include <map>
#include <system_error>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#include <sys/stat.h>
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>
#include <dirent.h>
#endif

namespace launcher {
namespace save {
namespace files {

namespace {

using String = fs::path::string_type;

// The code points of a path's text. Linux and the Mac: UTF-8, and each byte that is not UTF-8 as U+DC80 to U+DCFF,
// as Python's file system encoding gives it. Windows: UTF-16, with a lone surrogate as it is.
std::vector<std::uint32_t> codePoints(const fs::path &path) {
    std::vector<std::uint32_t> out;
#ifdef _WIN32
    const std::wstring &text = path.native();
    for (size_t i = 0; i < text.size(); ++i) {
        std::uint32_t c = static_cast<std::uint16_t>(text[i]);
        if (c >= 0xd800 && c < 0xdc00 && i + 1 < text.size()) {
            std::uint32_t low = static_cast<std::uint16_t>(text[i + 1]);
            if (low >= 0xdc00 && low < 0xe000) {
                out.push_back(0x10000 + ((c - 0xd800) << 10) + (low - 0xdc00));
                ++i;
                continue;
            }
        }
        out.push_back(c);
    }
#else
    const std::string &text = path.native();
    for (size_t i = 0; i < text.size();) {
        unsigned char lead = text[i];
        size_t length = lead < 0x80 ? 1 : (lead >> 5) == 6 ? 2 : (lead >> 4) == 14 ? 3 : (lead >> 3) == 30 ? 4 : 0;
        std::uint32_t code = length == 1 ? lead : lead & (0x7f >> length);
        bool good = length && i + length <= text.size();
        for (size_t k = 1; good && k < length; ++k) {
            unsigned char next = text[i + k];
            good = (next >> 6) == 2;
            code = code << 6 | (next & 0x3f);
        }
        static constexpr std::uint32_t smallest[] = {0, 0, 0x80, 0x800, 0x10000};
        if (good && (code < smallest[length] || code > 0x10ffff || (code >= 0xd800 && code <= 0xdfff))) good = false;
        if (!good) {
            out.push_back(0xdc00 + lead);
            ++i;
        } else {
            out.push_back(code);
            i += length;
        }
    }
#endif
    return out;
}

void utf8(std::string &out, std::uint32_t c) {
    if (c < 0x80) {
        out.push_back(static_cast<char>(c));
    } else if (c < 0x800) {
        out.push_back(static_cast<char>(0xc0 | c >> 6));
        out.push_back(static_cast<char>(0x80 | (c & 0x3f)));
    } else if (c < 0x10000) {
        out.push_back(static_cast<char>(0xe0 | c >> 12));
        out.push_back(static_cast<char>(0x80 | (c >> 6 & 0x3f)));
        out.push_back(static_cast<char>(0x80 | (c & 0x3f)));
    } else {
        out.push_back(static_cast<char>(0xf0 | c >> 18));
        out.push_back(static_cast<char>(0x80 | (c >> 12 & 0x3f)));
        out.push_back(static_cast<char>(0x80 | (c >> 6 & 0x3f)));
        out.push_back(static_cast<char>(0x80 | (c & 0x3f)));
    }
}

// str.isprintable() of Python for the characters outside ASCII that a file name is likely to hold: the controls,
// separators other than the space, format characters, surrogates and private use are not printable. Python also
// escapes unassigned code points; this table does not know them.
bool printable(std::uint32_t c) {
    if (c < 0xa0) return false;  // C1 controls (ASCII is handled before)
    if (c == 0xa0 || c == 0xad || c == 0x1680 || (c >= 0x2000 && c <= 0x200f) || (c >= 0x2028 && c <= 0x202f) ||
        (c >= 0x205f && c <= 0x2064) || (c >= 0x2066 && c <= 0x206f) || c == 0x3000 || c == 0xfeff ||
        (c >= 0xfff9 && c <= 0xfffb) || c == 0x61c || c == 0x180e)
        return false;
    if (c >= 0xd800 && c <= 0xdfff) return false;
    if ((c >= 0xe000 && c <= 0xf8ff) || c >= 0xf0000) return false;
    if (c == 0xfffe || c == 0xffff) return false;
    return true;
}

std::string message(int errnum) {
    return std::string("[Errno ") + std::to_string(errnum) + "] " + std::strerror(errnum);
}

[[noreturn]] void raise(std::string text, int errnum, int winerror, const fs::path *a, const fs::path *b) {
    if (a) text += ": " + repr(*a);
    if (b) text += " -> " + repr(*b);
    throw OsError(text, errnum, winerror);
}

#ifdef _WIN32
std::string utf8(const std::wstring &text) {
    if (text.empty()) return {};
    int size = WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0, nullptr, nullptr);
    std::string out(size, '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), out.data(), size, nullptr, nullptr);
    return out;
}

// OSError of a Win32 call, as PyErr_SetExcFromWindowsErrWithFilenameObject.
[[noreturn]] void raiseWindows(DWORD error, const fs::path *a, const fs::path *b = nullptr) {
    raise("[WinError " + std::to_string(error) + "] " + utf8(windowsText(error)), errnoOf(error),
          static_cast<int>(error), a, b);
}

DWORD attributes(const fs::path &path) { return GetFileAttributesW(path.c_str()); }
#endif

}  // namespace

std::string repr(const fs::path &path) {
    std::vector<std::uint32_t> text = codePoints(path);
    bool single = false, dbl = false;
    for (auto c : text) {
        single = single || c == '\'';
        dbl = dbl || c == '"';
    }
    char quote = single && !dbl ? '"' : '\'';
    static const char digits[] = "0123456789abcdef";
    std::string out(1, quote);
    for (auto c : text) {
        if (c == static_cast<std::uint32_t>(quote) || c == '\\') {
            out.push_back('\\');
            out.push_back(static_cast<char>(c));
        } else if (c == '\t') {
            out += "\\t";
        } else if (c == '\n') {
            out += "\\n";
        } else if (c == '\r') {
            out += "\\r";
        } else if (c < 0x20 || c == 0x7f) {
            out += "\\x";
            out.push_back(digits[c >> 4]);
            out.push_back(digits[c & 15]);
        } else if (c < 0x7f || printable(c)) {
            utf8(out, c);
        } else {
            int width = c <= 0xff ? 2 : c <= 0xffff ? 4 : 8;
            out += width == 2 ? "\\x" : width == 4 ? "\\u" : "\\U";
            for (int shift = (width - 1) * 4; shift >= 0; shift -= 4) out.push_back(digits[c >> shift & 15]);
        }
    }
    out.push_back(quote);
    return out;
}

void raiseErrno(int errnum, const fs::path *a, const fs::path *b) { raise(message(errnum), errnum, 0, a, b); }

#ifdef _WIN32

int errnoOf(unsigned long error) {
    switch (error) {
    // All of these are ENOENT, so makeFolders makes the missing parents after each of them, as Python.
    case ERROR_FILE_NOT_FOUND:
    case ERROR_PATH_NOT_FOUND:
    case ERROR_INVALID_DRIVE:
    case ERROR_NO_MORE_FILES:
    case ERROR_BAD_NETPATH:
    case ERROR_BAD_NET_NAME:
    case ERROR_BAD_PATHNAME:
    case ERROR_FILENAME_EXCED_RANGE:
        return ENOENT;
    case ERROR_ACCESS_DENIED:
    case ERROR_SHARING_VIOLATION:
    case ERROR_LOCK_VIOLATION:
        return EACCES;
    case ERROR_ALREADY_EXISTS:
    case ERROR_FILE_EXISTS:
        return EEXIST;
    case ERROR_DISK_FULL:
    case ERROR_HANDLE_DISK_FULL:
        return ENOSPC;
    case ERROR_DIRECTORY:
        return ENOTDIR;
    default:
        return EINVAL;
    }
}

std::wstring windowsText(unsigned long error) {
    wchar_t *buffer = nullptr;
    DWORD size = FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM |
                                    FORMAT_MESSAGE_IGNORE_INSERTS,
                                nullptr, error, MAKELANGID(LANG_NEUTRAL, SUBLANG_DEFAULT),
                                reinterpret_cast<wchar_t *>(&buffer), 0, nullptr);
    std::wstring text;
    if (size && buffer) {
        text.assign(buffer, size);
        while (!text.empty() && (text.back() <= L' ' || text.back() == L'.')) text.pop_back();
    } else {
        wchar_t number[24];
        std::swprintf(number, 24, L"%lx", error);
        text = std::wstring(L"Windows Error 0x") + number;
    }
    if (buffer) LocalFree(buffer);
    return text;
}

std::optional<Read> read(const fs::path &path, std::size_t limit) {
    int fd = _wopen(path.c_str(), _O_RDONLY | _O_BINARY | _O_NOINHERIT);
    if (fd < 0) {
        if (errno == ENOENT) return std::nullopt;
        raiseErrno(errno, &path);
    }
    Read out;
    out.data.resize(limit);
    size_t got = 0;
    while (got < limit) {
        int n = _read(fd, out.data.data() + got, static_cast<unsigned>(limit - got));
        if (n < 0) {
            int error = errno;
            _close(fd);
            raiseErrno(error);
        }
        if (n == 0) break;
        got += n;
    }
    out.data.resize(got);
    struct _stat64 info;
    if (_fstat64(fd, &info) != 0) {
        int error = errno;
        _close(fd);
        raiseErrno(error);
    }
    out.size = info.st_size;
    _close(fd);
    return out;
}

void writeNew(const fs::path &path, const std::string &data, const fs::path &, const Fault &fault) {
    // Python's os.chmod on Windows only sets or clears the read-only flag, and the owner must be able to write: a new
    // file is never read-only.
    int fd = _wopen(path.c_str(), _O_WRONLY | _O_CREAT | _O_TRUNC | _O_BINARY | _O_NOINHERIT, _S_IREAD | _S_IWRITE);
    if (fd < 0) {
        // Python's try covers the open too, and its unlink is DeleteFileW, which refuses a read-only file. So a
        // read-only file that an earlier game left stays, and the start fails with the [WinError 5] of the delete, as
        // in Windows Python. (On Linux and the Mac the file goes, and the next start works.)
        int error = errno;
        unlinkMissingOk(path);
        raiseErrno(error, &path);
    }
    try {
        size_t done = 0;
        while (done < data.size()) {
            int n = _write(fd, data.data() + done, static_cast<unsigned>(data.size() - done));
            if (n < 0) raiseErrno(errno);
            done += n;
        }
        int injected = fault ? fault("fsync") : 0;
        if (injected) raiseErrno(injected);
        if (_commit(fd) != 0) raiseErrno(errno);
        int closed = _close(fd);
        fd = -1;
        if (closed != 0) raiseErrno(errno);
    } catch (...) {
        if (fd >= 0) _close(fd);
        unlinkMissingOk(path);
        throw;
    }
}

void unlink(const fs::path &path) {
    if (!DeleteFileW(path.c_str())) raiseWindows(GetLastError(), &path);
}

void unlinkMissingOk(const fs::path &path) {
    if (!DeleteFileW(path.c_str())) {
        DWORD error = GetLastError();
        if (error != ERROR_FILE_NOT_FOUND && error != ERROR_PATH_NOT_FOUND) raiseWindows(error, &path);
    }
}

void rename(const fs::path &from, const fs::path &to) {
    if (!MoveFileExW(from.c_str(), to.c_str(), 0)) raiseWindows(GetLastError(), &from, &to);
}

void replace(const fs::path &from, const fs::path &to) {
    // oschannel.replace raises ctypes.WinError: the text keeps its full stop and names no file.
    if (!MoveFileExW(from.c_str(), to.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        DWORD error = GetLastError();
        wchar_t *buffer = nullptr;
        DWORD size = FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM |
                                        FORMAT_MESSAGE_IGNORE_INSERTS,
                                    nullptr, error, MAKELANGID(LANG_NEUTRAL, SUBLANG_DEFAULT),
                                    reinterpret_cast<wchar_t *>(&buffer), 0, nullptr);
        std::wstring text = size && buffer ? std::wstring(buffer, size) : L"<no description>";
        if (buffer) LocalFree(buffer);
        while (!text.empty() && text.back() <= L' ') text.pop_back();
        size_t first = text.find_first_not_of(L" \t\r\n");
        text = first == std::wstring::npos ? L"" : text.substr(first);
        throw OsError("[WinError " + std::to_string(error) + "] " + utf8(text), errnoOf(error),
                      static_cast<int>(error));
    }
}

void flushFolder(const fs::path &) {}  // Windows has no such call. MoveFileExW writes through.

void makeFolder(const fs::path &path, unsigned mode) { makeFolders(path, mode, false, true); }

void makeFolders(const fs::path &path, unsigned mode, bool parents, bool existOk) {
    if (CreateDirectoryW(path.c_str(), nullptr)) return;  // Windows has no access rights of this form
    DWORD error = GetLastError();
    if (errnoOf(error) == ENOENT && parents && path.parent_path() != path && !path.parent_path().empty()) {
        makeFolders(path.parent_path(), 0777, true, true);
        makeFolders(path, mode, false, existOk);
        return;
    }
    if (existOk && isDir(path)) return;
    raiseWindows(error, &path);
}

bool isDir(const fs::path &path) {
    DWORD a = attributes(path);
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY);
}

bool exists(const fs::path &path) {
    std::error_code error;
    return fs::exists(path, error);
}

bool lexists(const fs::path &path) { return attributes(path) != INVALID_FILE_ATTRIBUTES; }

bool isSymlink(const fs::path &path) {
    std::error_code error;
    return fs::is_symlink(fs::symlink_status(path, error));
}

bool writable(const fs::path &path) {
    DWORD a = attributes(path);
    return a != INVALID_FILE_ATTRIBUTES && (!(a & FILE_ATTRIBUTE_READONLY) || (a & FILE_ATTRIBUTE_DIRECTORY));
}

std::vector<String> listdir(const fs::path &path) {
    std::vector<String> names;
    WIN32_FIND_DATAW found;
    HANDLE search = FindFirstFileW((path / L"*.*").c_str(), &found);
    if (search == INVALID_HANDLE_VALUE) {
        DWORD error = GetLastError();
        if (error == ERROR_FILE_NOT_FOUND) return names;
        raiseWindows(error, &path);
    }
    do {
        String name = found.cFileName;
        if (name != L"." && name != L"..") names.push_back(name);
    } while (FindNextFileW(search, &found));
    FindClose(search);
    return names;
}

Lock::Lock(const fs::path &path) {
    fd_ = _wopen(path.c_str(), _O_WRONLY | _O_CREAT | _O_APPEND | _O_BINARY | _O_NOINHERIT, _S_IREAD | _S_IWRITE);
    if (fd_ < 0) raiseErrno(errno, &path);
    _lseeki64(fd_, 0, SEEK_END);  // Python opens "ab" at the end, and msvcrt.locking locks from there
}

Lock::~Lock() {
    if (fd_ >= 0) _close(fd_);
}

bool Lock::take() {
    // The byte that msvcrt.locking(fd, LK_NBLCK, 1) of Python locks: one byte at the position, through LockFile.
    // LockFileEx on the same byte excludes it, and its error code does not depend on the C runtime (under Wine,
    // _locking fails without setting errno).
    HANDLE handle = reinterpret_cast<HANDLE>(_get_osfhandle(fd_));
    long long at = _lseeki64(fd_, 0, SEEK_CUR);
    OVERLAPPED where{};
    where.Offset = static_cast<DWORD>(at);
    where.OffsetHigh = static_cast<DWORD>(at >> 32);
    if (LockFileEx(handle, LOCKFILE_EXCLUSIVE_LOCK | LOCKFILE_FAIL_IMMEDIATELY, 0, 1, 0, &where)) return true;
    DWORD error = GetLastError();
    if (error == ERROR_LOCK_VIOLATION || error == ERROR_IO_PENDING) return false;
    raiseWindows(error, nullptr);
}

fs::path resolve(const fs::path &path) {
    std::error_code error;
    fs::path full = fs::absolute(path, error);
    if (error) return path;
    fs::path out = fs::weakly_canonical(full, error);
    if (error) return full;
    std::wstring text = out.native();
    if (text.rfind(L"\\\\?\\UNC\\", 0) == 0) text = L"\\" + text.substr(7);
    else if (text.rfind(L"\\\\?\\", 0) == 0) text = text.substr(4);
    return text;
}

#else

namespace {

void closeKeep(int fd) {
    int error = errno;
    ::close(fd);
    errno = error;
}

}  // namespace

std::optional<Read> read(const fs::path &path, std::size_t limit) {
    int fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) {
        if (errno == ENOENT) return std::nullopt;
        raiseErrno(errno, &path);
    }
    struct stat info;
    if (fstat(fd, &info) != 0) {
        closeKeep(fd);
        raiseErrno(errno);
    }
    if (S_ISDIR(info.st_mode)) {  // Python's FileIO refuses a folder after its open
        ::close(fd);
        raiseErrno(EISDIR, &path);
    }
    Read out;
    out.data.resize(limit);
    size_t got = 0;
    while (got < limit) {
        ssize_t n = ::read(fd, out.data.data() + got, limit - got);
        if (n < 0 && errno == EINTR) continue;
        if (n < 0) {
            closeKeep(fd);
            raiseErrno(errno);
        }
        if (n == 0) break;
        got += n;
    }
    out.data.resize(got);
    if (fstat(fd, &info) != 0) {
        closeKeep(fd);
        raiseErrno(errno);
    }
    out.size = info.st_size;
    ::close(fd);
    return out;
}

void writeNew(const fs::path &path, const std::string &data, const fs::path &like, const Fault &fault) {
    int fd = ::open(path.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0666);
    if (fd < 0) {
        // Python's try covers the open too: a left-over file that cannot be opened goes, so the next start works.
        int error = errno;
        unlinkMissingOk(path);
        raiseErrno(error, &path);
    }
    try {
        struct stat old;
        if (::stat(like.c_str(), &old) == 0) ::chmod(path.c_str(), (old.st_mode & 07777) | S_IWUSR);
        size_t done = 0;
        while (done < data.size()) {
            ssize_t n = ::write(fd, data.data() + done, data.size() - done);
            if (n < 0 && errno == EINTR) continue;
            if (n < 0) raiseErrno(errno);
            done += n;
        }
        int injected = fault ? fault("fsync") : 0;
        if (injected) raiseErrno(injected);
        if (::fsync(fd) != 0) raiseErrno(errno);
        int closed = ::close(fd);
        fd = -1;
        if (closed != 0) raiseErrno(errno);
    } catch (...) {
        if (fd >= 0) ::close(fd);
        unlinkMissingOk(path);
        throw;
    }
}

void unlink(const fs::path &path) {
    if (::unlink(path.c_str()) != 0) raiseErrno(errno, &path);
}

void unlinkMissingOk(const fs::path &path) {
    if (::unlink(path.c_str()) != 0 && errno != ENOENT) raiseErrno(errno, &path);
}

void rename(const fs::path &from, const fs::path &to) {
    if (::rename(from.c_str(), to.c_str()) != 0) raiseErrno(errno, &from, &to);
}

void replace(const fs::path &from, const fs::path &to) {
    files::rename(from, to);
    flushFolder(to.parent_path().empty() ? fs::path(".") : to.parent_path());
}

void flushFolder(const fs::path &path) {
    int fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) return;
    ::fsync(fd);
    ::close(fd);
}

void makeFolder(const fs::path &path, unsigned mode) { makeFolders(path, mode, false, true); }

void makeFolders(const fs::path &path, unsigned mode, bool parents, bool existOk) {
    if (::mkdir(path.c_str(), mode) == 0) return;
    int error = errno;
    if (error == ENOENT && parents && path.parent_path() != path && !path.parent_path().empty()) {
        makeFolders(path.parent_path(), 0777, true, true);
        makeFolders(path, mode, false, existOk);
        return;
    }
    if (existOk && isDir(path)) return;
    raiseErrno(error, &path);
}

bool isDir(const fs::path &path) {
    struct stat info;
    return ::stat(path.c_str(), &info) == 0 && S_ISDIR(info.st_mode);
}

bool exists(const fs::path &path) {
    struct stat info;
    return ::stat(path.c_str(), &info) == 0;
}

bool lexists(const fs::path &path) {
    struct stat info;
    return ::lstat(path.c_str(), &info) == 0;
}

bool isSymlink(const fs::path &path) {
    struct stat info;
    return ::lstat(path.c_str(), &info) == 0 && S_ISLNK(info.st_mode);
}

bool writable(const fs::path &path) { return ::access(path.c_str(), W_OK) == 0; }

std::vector<String> listdir(const fs::path &path) {
    std::vector<String> names;
    DIR *folder = ::opendir(path.c_str());
    if (!folder) raiseErrno(errno, &path);
    while (dirent *entry = ::readdir(folder)) {
        String name = entry->d_name;
        if (name != "." && name != "..") names.push_back(name);
    }
    ::closedir(folder);
    return names;
}

Lock::Lock(const fs::path &path) {
    fd_ = ::open(path.c_str(), O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0666);
    if (fd_ < 0) raiseErrno(errno, &path);
}

Lock::~Lock() {
    if (fd_ >= 0) ::close(fd_);
}

bool Lock::take() {
    // flock, as Python's fcntl.flock: a Python launcher and this one exclude each other.
    if (::flock(fd_, LOCK_EX | LOCK_NB) == 0) return true;
    if (errno == EWOULDBLOCK || errno == EAGAIN || errno == EACCES || errno == EPERM) return false;
    raiseErrno(errno);
}

fs::path resolve(const fs::path &path) {
    // os.path.realpath(strict=False) of Python 3.13 and newer. A link is followed even if its target is missing, a
    // name that cannot be read stays as it is, and a loop of links stops at the link.
    const std::string sep = "/";
    std::string filename = path.native();
    while (filename.size() > 1 && filename.back() == '/') filename.pop_back();
    if (filename == "/") filename.clear();
    struct Part {
        std::string name;
        bool marker;  // the link below it is resolved now
    };
    std::vector<Part> rest;
    auto pushSplit = [&](const std::string &text) {
        std::vector<std::string> names;
        size_t start = 0;
        while (true) {
            size_t at = text.find('/', start);
            names.push_back(text.substr(start, at == std::string::npos ? std::string::npos : at - start));
            if (at == std::string::npos) break;
            start = at + 1;
        }
        for (auto name = names.rbegin(); name != names.rend(); ++name) rest.push_back({*name, false});
        return names.size();
    };
    size_t count = pushSplit(filename);
    std::string resolved;
    if (!filename.empty() && filename[0] == '/') {
        resolved = sep;
    } else if (filename.empty() && path.native().size() && path.native()[0] == '/') {
        resolved = sep;
    } else {
        std::error_code error;
        resolved = fs::current_path(error).native();
    }
    std::map<std::string, std::optional<std::string>> seen;
    while (count) {
        Part part = rest.back();
        rest.pop_back();
        if (part.marker) {
            seen[rest.back().name] = resolved;
            rest.pop_back();
            continue;
        }
        --count;
        const std::string &name = part.name;
        if (name.empty() || name == ".") continue;
        if (name == "..") {
            size_t at = resolved.rfind('/');
            resolved = at == 0 || at == std::string::npos ? sep : resolved.substr(0, at);
            continue;
        }
        std::string next = resolved == sep ? resolved + name : resolved + sep + name;
        struct stat info;
        if (::lstat(next.c_str(), &info) != 0) {
            resolved = next;
            continue;
        }
        if (!S_ISLNK(info.st_mode)) {
            resolved = next;
            continue;
        }
        auto known = seen.find(next);
        if (known != seen.end()) {
            if (known->second) {
                resolved = *known->second;
                continue;
            }
            resolved = next;  // a loop
            continue;
        }
        std::string target(4096, '\0');
        ssize_t n = ::readlink(next.c_str(), target.data(), target.size());
        if (n < 0) {
            resolved = next;
            continue;
        }
        target.resize(n);
        if (!target.empty() && target[0] == '/') resolved = sep;
        seen[next] = std::nullopt;
        rest.push_back({next, false});
        rest.push_back({"", true});
        count += pushSplit(target);
    }
    return resolved;
}

#endif

bool samefile(const fs::path &a, const fs::path &b) {
    std::error_code error;
    bool same = fs::equivalent(a, b, error);
    return !error && same;
}

}  // namespace files
}  // namespace save
}  // namespace launcher
