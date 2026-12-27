// The start role: port/package/start.py in C++ (launcher/start.h). The functions keep start.py's names and order.
#include "launcher/start.h"

#include "files.h"  // port/launcher/save: Python's mkdir and its error texts
#include "launcher/crash.h"
#include "launcher/json.h"
#include "launcher/movie.h"
#include "launcher/player_save.h"  // OsError
#include "launcher/proc.h"
#include "launcher/sha.h"
#include "pystr.h"
#include "rom_dialog.h"  // port/front front_rom
#include "settings.h"    // port/front front_settings

#include <algorithm>
#include <cerrno>
#include <charconv>
#include <climits>
#include <clocale>
#include <csignal>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <deque>
#include <exception>
#include <optional>
#include <thread>
#include <utility>

#ifdef _WIN32
#include <windows.h>
#include <fcntl.h>
#include <io.h>
#include <shellapi.h>
#include <sys/stat.h>
#else
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/utsname.h>
#include <unistd.h>
#endif

namespace launcher::start {

using py::Str;
using py::S;

namespace {

#ifdef _WIN32
constexpr bool WINDOWS = true;
constexpr Word::value_type SEP = L'\\';
#else
constexpr bool WINDOWS = false;
constexpr Word::value_type SEP = '/';
#endif

// A text that print() or sys.exit() writes, with its end of line: Python's text streams write each "\n" as "\r\n"
// on Windows.
std::string textLine(std::string bytes) {
    bytes += "\n";
    if (!WINDOWS) return bytes;
    std::string out;
    for (char c : bytes) {
        if (c == '\n') out += '\r';
        out += c;
    }
    return out;
}

// A ValueError, an OSError or a UnicodeEncodeError of start.py: main catches it, and sys.exit prints str(error).
struct PyError {
    Str message;
    Str window = {};          // the text of the message window (start.h, Failure::window). Empty: the message
    bool known = false;       // the player cancelled, or a window already gave the reason: no window
    bool replayLast = false;  // the error of --replay-last itself: its window comes also in this automatic run
};
[[noreturn]] void raise(Str message) { throw PyError{std::move(message)}; }
[[noreturn]] void raise(Str message, Str window) { throw PyError{std::move(message), std::move(window)}; }

const char *const EXTENSIONS[] = {".z64", ".n64", ".v64", ".rom", ".bin"};
// Runs without a player at the screen never open a dialog (the same list as message_window in play).
const char *const AUTOMATIC[] = {"--controllers", "--fast",           "--frames",  "--recover", "--replay",
                                 "--replay-last", "--stop-after-pads", "--virtual", "-h",        "--help"};
// The options of play whose value is a file or a folder: their value is never the player's ROM.
const char *const PATH_OPTIONS[] = {"--record", "--replay", "--recover", "--out", "--from-session", "--save"};
const char NO_ROM_1[] = "Sloprano 64 needs your own ROM of the US version of the game. The package does not contain it.\n"
                        "Choose the ROM file when Sloprano 64 asks for it, or copy it into this folder";
const char NO_ROM_2[] = ":\n  ";
const char NO_ROM_3[] = "\nThe file must be in the big-endian format (.z64). Its SHA-1 is ";
const char WRONG_ROM_1[] = "This file is not the ROM of the US version of the game:\n  ";
const char WRONG_ROM_2[] = "\nChoose the US ROM in the big-endian format (.z64). Its SHA-1 is ";
const char START_AGAIN[] = " Then start Sloprano 64 again.";

Word W(const char *ascii) {
    Word out;
    for (; *ascii; ++ascii) out.push_back(static_cast<Word::value_type>(*ascii));
    return out;
}

bool startsWith(const Word &word, const char *ascii) {
    std::size_t n = std::strlen(ascii);
    if (word.size() < n) return false;
    for (std::size_t i = 0; i < n; ++i)
        if (word[i] != static_cast<Word::value_type>(ascii[i])) return false;
    return true;
}

bool equals(const Word &word, const char *ascii) { return word.size() == std::strlen(ascii) && startsWith(word, ascii); }

template <std::size_t N>
bool among(const Word &word, const char *const (&list)[N]) {
    return std::any_of(std::begin(list), std::end(list), [&](const char *x) { return equals(word, x); });
}

bool endsWithExtension(const Str &lowered) {
    for (const char *extension : EXTENSIONS) {
        Str e = S(extension);
        if (lowered.size() >= e.size() && lowered.compare(lowered.size() - e.size(), e.size(), e) == 0) return true;
    }
    return false;
}

// The name of an option, without its =VALUE.
Word optionName(const Word &option) { return option.substr(0, option.find(static_cast<Word::value_type>('='))); }

// A run that no player watches: one of the AUTOMATIC options.
bool automatic(const Words &options) {
    return std::any_of(options.begin(), options.end(),
                       [](const Word &option) { return among(optionName(option), AUTOMATIC); });
}

// --replay-last is one of the AUTOMATIC options, but a player gives it too: the other options decide.
Words withoutReplayLast(Words options) {
    options.erase(std::remove_if(options.begin(), options.end(),
                                 [](const Word &option) { return equals(option, "--replay-last"); }),
                  options.end());
    return options;
}

// str(Path(word)): pathlib's form.
Word pure(const Word &word) { return paths::pure(word); }
Str text(const Word &word) { return py::fromWord(pure(word)); }
// Path / name for a plain name.
Word child(const Word &folder, const Word &name) { return pure(folder + SEP + name); }
Word parent(const Word &path) {
    fs::path p(pure(path));
    if (p.has_relative_path()) return pure(p.parent_path().native());
    return p.native();  // an anchor is its own parent
}

// Path equality: the text, and on Windows its lower case (pathlib's _str_normcase).
bool samePath(const Word &a, const Word &b) {
    Str x = text(a), y = text(b);
    return WINDOWS ? py::lower(x) == py::lower(y) : x == y;
}

// The bytes of a text for the log. A Linux file name keeps its own bytes (start.py encoded()).
std::string encoded(const Str &text) {
    try {
        return py::encode(text, py::Errors::SurrogateEscape);
    } catch (const py::EncodeError &) {
        return py::encode(text, py::Errors::BackslashReplace);
    }
}

// Text for the log and the console. A Linux file name keeps its bytes (start.py printable()). Throws the
// UnicodeEncodeError of a lone surrogate that is not a Linux byte, as Python does.
Str printable(const Str &text) {
    try {
        return py::decodeReplace(py::encode(text, py::Errors::SurrogateEscape));
    } catch (const py::EncodeError &error) {
        raise(S(error.what()));
    }
}

// Python's OSError of a C library call that names a file: "[Errno N] TEXT: 'FILE'".
Str errnoText(int code, const Word &path) {
    return S("[Errno ") + py::number(code) + S("] ") + S(std::strerror(code)) + S(": ") + py::repr(text(path));
}

// The C library's text of an OSError, as a str.
Str errorText(const std::exception &error) { return py::decodeEscape(error.what()); }

// --- The texts of the message windows for a failed start. The console keeps Python's text. ----------------------------

// The reason of a system error in words: "[Errno N] " and the file name of Python's text are no help to a player.
Str reasonText(const OsError &error) {
#ifdef _WIN32
    if (error.winerror) return py::fromWide(save::files::windowsText(static_cast<unsigned long>(error.winerror)));
#endif
    return S(std::strerror(error.errnum));
}

bool diskFull(int code) {
#ifdef EDQUOT
    if (code == EDQUOT) return true;
#endif
    return code == ENOSPC;
}

Str diskFullWindow(const Word &folder) {
    return S("Sloprano 64 cannot start, because the disk is full. It cannot write its log in this folder:\n  ") +
           text(folder) + S("\n\nFree some space on this disk.") + S(START_AGAIN);
}

// The folder of the logs cannot be made.
Str logFolderWindow(const Word &folder, const OsError &error) {
    if (diskFull(error.errnum)) return diskFullWindow(folder);
    return S("Sloprano 64 cannot start, because it cannot make the folder for its logs:\n  ") + text(folder) +
           S("\nThe reason: ") + reasonText(error) +
           S(".\n\nMake sure that each part of this path is a folder, not a file, and that you can write there.") +
           S(START_AGAIN);
}

// The log cannot be opened or written.
Str logWindow(const Word &file, int code) {
    if (diskFull(code)) return diskFullWindow(parent(file));
    return S("Sloprano 64 cannot start, because it cannot write its log:\n  ") + text(file) + S("\nThe reason: ") +
           S(std::strerror(code)) + S(".\n\nMake sure that you can write in this folder.") + S(START_AGAIN);
}

Str manyRomsWindow(const Words &roms) {
    Str window = S("Sloprano 64 can use only one ROM, but it got more than one:");
    for (const Word &rom : roms) window += S("\n  ") + text(rom);
    return window + S("\n\nStart Sloprano 64 again with only one of them.");
}

// The words that are ROM files by their extension, and not the value of an option. More than one: the player dropped
// two files on the program. start.py takes one of them, and play then refuses the other as an unknown option.
Words romWords(const Words &args) {
    Words roms;
    for (std::size_t i = 0; i < args.size(); ++i)
        if (!startsWith(args[i], "-") && endsWithExtension(py::lower(py::fromWord(args[i]))) &&
            (i == 0 || !(among(args[i - 1], PATH_OPTIONS) || equals(args[i - 1], "--rom"))))
            roms.push_back(args[i]);
    return roms;
}

// The play role refused its options (status 2): "usage: NAME [options]", then "NAME: error: TEXT" at the end of its
// output. It shows no window for that. Nothing for any other end.
Str usageWindow(long long status, const std::vector<std::string> &tail, const Words &args) {
    if (status != 2) return {};
    static const std::string usage = "usage: ", options = " [options]", mark = ": error: ";
    std::string reason;
    // An option can hold a line break, so the error can have more than one line.
    for (std::size_t i = 0; i + 1 < tail.size() && reason.empty(); ++i) {
        const std::string &first = tail[i];
        if (first.size() <= usage.size() + options.size() || first.compare(0, usage.size(), usage) != 0 ||
            first.compare(first.size() - options.size(), options.size(), options) != 0)
            continue;
        const std::string head = first.substr(usage.size(), first.size() - usage.size() - options.size()) + mark;
        if (tail[i + 1].compare(0, head.size(), head) != 0) continue;
        reason = tail[i + 1].substr(head.size());
        for (std::size_t more = i + 2; more < tail.size(); ++more) reason += "\n" + tail[more];
    }
    if (reason.empty()) return {};
    Str window;
    static const std::string unknown = "unrecognized arguments: ", argument = "argument ";
    if (reason.compare(0, unknown.size(), unknown) == 0) {
        const Words roms = romWords(args);
        if (roms.size() > 1) return manyRomsWindow(roms);
        reason.erase(0, unknown.size());
        window = S(reason.find(' ') == std::string::npos ? "Sloprano 64 does not know this option:\n  "
                                                         : "Sloprano 64 does not know these options:\n  ");
    } else {
        if (reason.compare(0, argument.size(), argument) == 0) reason.erase(0, argument.size());
        window = S("Sloprano 64 cannot start with these options:\n  ");
    }
    return window + py::decodeReplace(reason) +
           S("\n\nCorrect the options. The README has a list of them. If you use a shortcut, the options are in the "
             "properties of the shortcut.") +
           S(START_AGAIN);
}

const char REPLAY_FAILED[] = "Sloprano 64 cannot play your last session again. The reason:\n  ";
const char NO_REPLAY[] = "\n\nYou can play as usual if you start Sloprano 64 without --replay-last.";

// The session of --replay-last cannot be read or is damaged. Play refused it, but it shows no window in a replay. The
// same check runs here only after play failed, so a good replay is read once. Nothing if the session is good, or if
// play ended for another reason: then the text of this error is not the end of play's output.
Str sessionWindow(const fs::path &folder, const std::vector<std::string> &tail) {
    std::string output;
    for (const std::string &line : tail) output += "\n" + line;
    const auto refused = [&output](const std::exception &error) {
        const std::string end = "\n" + std::string(error.what());
        return output.size() >= end.size() && output.compare(output.size() - end.size(), end.size(), end) == 0;
    };
    Str reason;
    try {
        movie::load_session(folder);
        return {};
    } catch (const FileError &error) {  // "[Errno N] TEXT: 'FILE'", or without the file
        if (!refused(error)) return {};
        std::string text = error.what();
        const std::size_t number = text.find("] "), file = text.find(": '");
        if (file != std::string::npos) text.erase(file);
        if (text.compare(0, 1, "[") == 0 && number != std::string::npos) text.erase(0, number + 2);
        reason = S("A file of the session cannot be read (") + py::decodeReplace(text) + S(").");
    } catch (const std::exception &error) {
        if (!refused(error)) return {};
        reason = S("The recording is damaged (") + py::decodeReplace(error.what()) + S(").");
    }
    return S(REPLAY_FAILED) + reason + S("\n\nThe session is in this folder:\n  ") + text(folder.native()) +
           S(NO_REPLAY);
}

// play() could not start the launcher's play role. Any other error of play() comes after a session.
struct CannotStart : std::runtime_error {
    using std::runtime_error::runtime_error;
};

// Seconds as Python's format(value, ".Nf").
std::string fixed(double value, int digits) {
    char buffer[400];
    auto result = std::to_chars(buffer, buffer + sizeof(buffer), value, std::chars_format::fixed, digits);
    return std::string(buffer, result.ptr);
}

#ifdef _WIN32
std::string utf8(const std::wstring &text) { return py::encode(py::fromWide(text), py::Errors::Replace); }
#endif

// --- The ROM --------------------------------------------------------------------------------------------------------

// Is a file the US ROM? error is the errno if the file cannot be read, and 0 if it can and is another file.
struct RomCheck {
    bool us = false;
    int error = 0;
};
RomCheck checkRom(const Word &path, const Context &context) {
    Sha1 sha;
    std::vector<char> buffer(1 << 18);
#ifdef _WIN32
    struct _stat64 info;
    if (_wstat64(path.c_str(), &info) != 0) return {false, errno};
    if ((info.st_mode & _S_IFMT) != _S_IFREG || std::uint64_t(info.st_size) != ROM_SIZE) return {};
    int fd = _wopen(path.c_str(), _O_RDONLY | _O_BINARY | _O_NOINHERIT);
    if (fd < 0) return {false, errno};
    for (;;) {
        int n = _read(fd, buffer.data(), static_cast<unsigned>(buffer.size()));
        if (n < 0) {
            const int code = errno;
            _close(fd);
            return {false, code};
        }
        if (n == 0) break;
        sha.update(buffer.data(), static_cast<std::size_t>(n));
    }
    _close(fd);
#else
    struct stat info;
    if (::stat(path.c_str(), &info) != 0) return {false, errno};
    if (!S_ISREG(info.st_mode) || std::uint64_t(info.st_size) != ROM_SIZE) return {};
    int fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) return {false, errno};
    for (;;) {
        ssize_t n = ::read(fd, buffer.data(), buffer.size());
        if (n < 0 && errno == EINTR) continue;
        if (n < 0) {
            const int code = errno;
            ::close(fd);
            return {false, code};
        }
        if (n == 0) break;
        sha.update(buffer.data(), static_cast<std::size_t>(n));
    }
    ::close(fd);
#endif
    return {sha.hexdigest() == context.usSha1, 0};
}

// is_us_rom: the US ROM. False for any other file, and for a file that cannot be read.
bool isUsRom(const Word &path, const Context &context) { return checkRom(path, context).us; }

// Path.suffix of a name: from its last dot, unless the name starts with it or ends with it.
Str suffix(const Str &name) {
    std::size_t dot = name.rfind(U'.');
    if (dot == Str::npos || dot == 0 || dot == name.size() - 1) return {};
    return name.substr(dot);
}

// find_rom: the US ROM in this folder, under any name, or nothing.
std::optional<Word> findRom(const Word &folder, const Context &context) {
    std::vector<Word> names;
    std::error_code error;
    fs::directory_iterator it(fs::path(folder), error), end;
    if (error) return std::nullopt;
    for (; it != end; it.increment(error)) {
        if (error) return std::nullopt;
        names.push_back(it->path().filename().native());
    }
    // sorted(paths): the paths share their folder, so the names decide, by code point (on Windows in lower case).
    auto key = [](const Word &name) { return WINDOWS ? py::lower(py::fromWord(name)) : py::fromWord(name); };
    std::stable_sort(names.begin(), names.end(), [&](const Word &a, const Word &b) { return key(a) < key(b); });
    for (const Word &name : names) {
        Str extension = suffix(py::fromWord(name));
        bool rom = std::any_of(std::begin(EXTENSIONS), std::end(EXTENSIONS),
                               [&](const char *x) { return py::lower(extension) == S(x); });
        Word path = child(folder, name);
        if (rom && isUsRom(path, context)) return path;
    }
    return std::nullopt;
}

// package_root: the folder of the file that the player started. The single .exe and the AppImage name it. Without
// it this is the folder above the program folder.
Word packageRoot(const Context &context) {
    auto named = context.env("SLOPRANO64_FOLDER");
    if (named && !named->empty()) return pure(*named);
    return parent(pure(context.program.native()));
}

// OSError(code) without a file name: "[Errno N] TEXT".
Str plainErrnoText(int code) { return S("[Errno ") + py::number(code) + S("] ") + S(std::strerror(code)); }

// The presenter's stderr, which start.py captures: the messages of front_settings while it reads or writes the file.
// error is the errno when there is no pipe for them; then work did not run, as start.py's presenter would not start.
// A pipe, because a file needs a usable folder of TEMP.
struct Captured {
    int error = 0;
    std::string data;
};
// The same open file with a number above 2. In a program without a stderr the pipe can get the number 2.
int aboveStderr(int file) {
    if (file > 2) return file;
#ifdef _WIN32
    const int next = _dup(file), result = next < 0 ? next : aboveStderr(next);
    _close(file);
#else
    const int result = ::fcntl(file, F_DUPFD_CLOEXEC, 3);
    ::close(file);
#endif
    return result;
}
template <typename F>
Captured capturedStderr(F &&work) {
    std::fflush(stderr);
    int ends[2];
#ifdef _WIN32
    if (_pipe(ends, 4096, _O_BINARY | _O_NOINHERIT)) return Captured{errno, {}};
#else
    if (::pipe2(ends, O_CLOEXEC)) return Captured{errno, {}};
#endif
    for (int &end : ends) end = aboveStderr(end);
#ifdef _WIN32
    const auto closeFile = ::_close;
    const int saved = _dup(2);  // -1 in a program of the GUI subsystem, which has no stderr
#else
    const auto closeFile = ::close;
    const int saved = ::dup(2);  // -1 if there is no stderr (fd 2 was closed)
#endif
    int error = ends[0] < 0 || ends[1] < 0 || (saved < 0 && errno == EMFILE) ? EMFILE : 0;
    std::exception_ptr failure;  // of work(): stderr and the thread come first
    const auto run = [&] {
        try {
            work();
        } catch (...) {
            failure = std::current_exception();
        }
    };
    std::string data;
    const auto drain = [&data, end = ends[0]] {
        char buffer[4096];
#ifdef _WIN32
        for (int n; (n = _read(end, buffer, sizeof(buffer))) > 0;) data.append(buffer, static_cast<std::size_t>(n));
        _close(end);
#else
        for (ssize_t n; (n = ::read(end, buffer, sizeof(buffer))) > 0 || (n < 0 && errno == EINTR);)
            if (n > 0) data.append(buffer, static_cast<std::size_t>(n));
        ::close(end);
#endif
    };
    std::thread reader;  // work() never waits for room in the pipe
    try {
        if (!error) reader = std::thread(drain);
    } catch (const std::exception &) {  // the system has no room for one more thread
        error = EAGAIN;
    }
    if (error) {
        for (int file : {ends[0], ends[1], saved})
            if (file >= 0) closeFile(file);
        return Captured{error, {}};
    }
#ifdef _WIN32
    _dup2(ends[1], 2);
    _close(ends[1]);
    _setmode(2, _O_TEXT);  // the presenter's stderr is in text mode: "\n" becomes "\r\n"
    run();
    std::fflush(stderr);
    if (saved >= 0) {
        _dup2(saved, 2);
        _close(saved);
    } else {
        _close(2);  // leave no stderr, as before
    }
#else
    ::dup2(ends[1], 2);
    ::close(ends[1]);
    run();
    std::fflush(stderr);
    if (saved >= 0) {
        ::dup2(saved, 2);
        ::close(saved);
    } else {
        ::close(2);  // leave no stderr, as before
    }
#endif
    reader.join();
    if (failure) std::rethrow_exception(failure);
    return Captured{0, data};
}

class Starter {
public:
    explicit Starter(const Context &context) : context_(context) {}

    void out(const std::string &bytes) const { context_.hooks.out(bytes); }
    void err(const std::string &bytes) const { context_.hooks.err(bytes); }
    // print(text): sys.stdout encodes with surrogateescape (Python's UTF-8 mode).
    void print(const Str &line) const {
        try {
            out(textLine(py::encode(line, py::Errors::SurrogateEscape)));
        } catch (const py::EncodeError &error) {
            raise(S(error.what()));
        }
    }
    // print(text, file=sys.stderr): backslashreplace.
    void printErr(const Str &line) const { err(textLine(py::encode(line, py::Errors::BackslashReplace))); }

    // saved_rom: the path that the last start kept (presenter --settings, read by configparser).
    std::optional<Word> savedRom() const {
        Settings settings;
        // start.py: no saved ROM when the presenter cannot run.
        if (capturedStderr([&] { settings.load(Settings::path()); }).error) return std::nullopt;
        Str value = py::strip(py::decodeEscape(settings.romPath));  // configparser strips the value
        if (value.empty()) return std::nullopt;
        return pure(py::toWord(value));
    }

    // remember: keep the path of a ROM that the player gave, for the next start (presenter --set rom.path=PATH).
    // fromDialog: the player chose it in the file dialog and sees no console, so a window says that the next start asks
    // again (start.py has that reason on the console only).
    void remember(const Word &given, const std::optional<Word> &saved, bool fromDialog = false) const {
        Word path = absolute(given);
        if (saved && samePath(path, *saved)) return;
        Str name = text(path);
        if (py::hasSurrogate(name)) {  // Linux: settings.ini holds UTF-8 only (port/front/settings.cpp)
            printErr(S("The path of the ROM is not UTF-8 text, so the next start does not know it: ") + printable(name));
            if (fromDialog)
                showMessage(S("Sloprano 64 cannot remember this ROM, because its path is not UTF-8 text:\n") +
                            printable(name) +
                            S("\n\nThis game starts, but the next start asks for the ROM again. To stop that, rename "
                              "the file or its folder."));
            return;
        }
        std::string argument = "rom.path=" + py::encode(name, py::Errors::Strict);
        int status = 0;
        Captured output = capturedStderr([&] {
            Settings settings;
            settings.load(Settings::path());
            if (!settings.set(argument)) {
                std::fprintf(stderr, "Unknown setting: %s\n", argument.c_str());
                status = 2;
                return;
            }
            status = settings.save(Settings::path()) ? 0 : 1;
        });
        if (output.error) {  // start.py: the presenter did not start (OSError)
            printErr(S("Cannot keep the path of the ROM (") + plainErrnoText(output.error) + S(")"));
            return;
        }
        if (status) printErr(S("Cannot keep the path of the ROM: ") + py::strip(py::decodeReplace(output.data)));
    }

    // os.path.abspath, then Path.
    static Word absolute(const Word &path) {
#ifdef _WIN32
        DWORD size = GetFullPathNameW(path.c_str(), 0, nullptr, nullptr);
        if (size == 0) return pure(path);
        std::wstring full(size, L'\0');
        size = GetFullPathNameW(path.c_str(), size, full.data(), nullptr);
        full.resize(size);
        return pure(full);
#else
        std::string joined = path;
        if (path.empty() || path[0] != '/') {
            std::string cwd(4096, '\0');
            while (!::getcwd(cwd.data(), cwd.size())) {
                if (errno != ERANGE) return pure(path);
                cwd.resize(cwd.size() * 2);
            }
            cwd.resize(std::strlen(cwd.c_str()));
            joined = cwd + (cwd.empty() || cwd.back() == '/' ? "" : "/") + path;
        }
        return pure(normpath(joined));
#endif
    }

#ifndef _WIN32
    // posixpath.normpath.
    static std::string normpath(const std::string &path) {
        if (path.empty()) return ".";
        int slashes = path[0] == '/' ? (path.size() > 1 && path[1] == '/' && (path.size() == 2 || path[2] != '/') ? 2 : 1)
                                     : 0;
        std::vector<std::string> parts;
        std::size_t start = 0;
        for (;;) {
            std::size_t next = path.find('/', start);
            std::string part = path.substr(start, next == std::string::npos ? std::string::npos : next - start);
            if (part.empty() || part == ".") {
            } else if (part != ".." || (!slashes && parts.empty()) || (!parts.empty() && parts.back() == "..")) {
                parts.push_back(part);
            } else if (!parts.empty()) {
                parts.pop_back();
            }
            if (next == std::string::npos) break;
            start = next + 1;
        }
        std::string out(static_cast<std::size_t>(slashes), '/');
        for (std::size_t i = 0; i < parts.size(); ++i) out += (i ? "/" : "") + parts[i];
        return out.empty() ? "." : out;
    }
#endif

    // ask: the file dialog. (0, path), (1, nothing) for a cancel, or (3, nothing) if there is no dialog.
    std::pair<int, std::optional<Word>> ask() const {
        std::string path, reason;
        int status = context_.hooks.chooseRom(path, reason);
        if (status == 0) {
            while (!path.empty() && (path.back() == '\r' || path.back() == '\n')) path.pop_back();
            if (!path.empty()) {
#ifdef _WIN32
                return {0, pure(py::toWide(py::decodeEscape(path)))};
#else
                return {0, pure(path)};
#endif
            }
        }
        return {status == 1 ? 1 : 3, std::nullopt};
    }

    // given_rom: take the ROM that the player gave out of the options: the first word, or --rom FILE. Only one.
    // Windows puts a file that the player drops on a shortcut after the shortcut's own options, so a last word with
    // the extension of a ROM file counts too, unless it is the value of an option of PATH_OPTIONS.
    static std::optional<Word> givenRom(Words &options) {
        std::vector<Word> given;
        if (!options.empty() && !startsWith(options[0], "-")) {
            given.push_back(options[0]);
            options.erase(options.begin());
        }
        if (given.empty() && !options.empty() && !startsWith(options.back(), "-") &&
            endsWithExtension(py::lower(py::fromWord(options.back()))) &&
            (options.size() < 2 || !(among(options[options.size() - 2], PATH_OPTIONS) ||
                                     equals(options[options.size() - 2], "--rom")))) {
            given.push_back(options.back());
            options.pop_back();
        }
        for (std::size_t i = 0; i < options.size();) {
            if (equals(options[i], "--rom") && i + 1 < options.size()) {
                given.push_back(options[i + 1]);
                options.erase(options.begin() + static_cast<long>(i), options.begin() + static_cast<long>(i) + 2);
            } else if (startsWith(options[i], "--rom=")) {
                given.push_back(options[i].substr(6));
                options.erase(options.begin() + static_cast<long>(i));
            } else {
                ++i;
            }
        }
        if (given.size() > 1) {
            Str message = S("Give only one ROM: ");
            for (std::size_t i = 0; i < given.size(); ++i) message += (i ? S(", ") : Str()) + py::fromWord(given[i]);
            raise(message, manyRomsWindow(given));
        }
        if (given.empty()) return std::nullopt;
        return pure(given[0]);
    }

    bool shows(const char *name) const {
        auto value = context_.env(name);
        return value && !value->empty();
    }

    // A message window can open. With no display it could still find a desktop (SDL tries zenity), so then only the
    // console has the text.
    bool display() const { return WINDOWS || shows("DISPLAY") || shows("WAYLAND_DISPLAY"); }

    // A given file that is not the US ROM: the player sees why and chooses another one in the dialog, as after a wrong
    // file in the dialog. start.py leaves it to play, which knows no dialog. So does this in an automatic run, with no
    // display, for a file that does not exist (play says so) and for two files (they need another text). error: of
    // checkRom. A folder on the path that the player cannot open hides the kind of the file.
    bool asksAgain(const Word &rom, int error, const Words &args) const {
        std::error_code ignored;
        return display() && !automatic(args) && romWords(args).size() < 2 &&
               (error == EACCES || fs::is_regular_file(fs::path(rom), ignored));
    }

    // choose_rom: the ROM for this start and the other options.
    std::pair<Word, Words> chooseRom(const Words &args, const Word &folder) const {
        Words options = args;
        std::optional<Word> rom = givenRom(options);
        std::optional<Word> saved = savedRom();
        if (rom) {
            const RomCheck check = checkRom(*rom, context_);
            if (check.us) remember(*rom, saved);
            if (check.us || !asksAgain(*rom, check.error, args)) return {*rom, options};  // play checks it and gives the reason
            showBadRom(*rom, check);
        } else {
            if (saved && isUsRom(*saved, context_)) return {*saved, options};
            if (auto found = findRom(folder, context_)) return {*found, options};
        }
        Str missing = S(NO_ROM_1) + S(WINDOWS ? ", or drop it on the file of the program" : "") + S(NO_ROM_2) +
                      text(folder) + S(NO_ROM_3) + S(context_.usSha1) + S(".");
        if (automatic(options)) raise(missing);
        for (;;) {
            auto [status, chosen] = ask();
            if (status == 0) {
                const RomCheck check = checkRom(*chosen, context_);
                if (!check.us) {
                    showBadRom(*chosen, check);
                    continue;
                }
                remember(*chosen, saved, true);
                return {*chosen, options};
            }
            if (status == 3 && display()) showMessage(missing);
            throw PyError{missing, {}, true};  // the player cancelled, or the window gave the reason
        }
    }

    // Why a file is no good, before the dialog opens (again). A file that cannot be read may still be the US ROM.
    void showBadRom(const Word &rom, const RomCheck &check) const {
        if (check.error)
            showMessage(S("Sloprano 64 cannot read this file:\n  ") + text(rom) + S("\nThe reason: ") +
                        S(std::strerror(check.error)) +
                        S(".\n\nMake sure that you can open the file, or choose another copy of your ROM."));
        else
            showMessage(S(WRONG_ROM_1) + text(rom) + S(WRONG_ROM_2) + S(context_.usSha1) + S("."));
    }

    // The start goes on if the window fails.
    void showMessage(const Str &message) const {
        try {
            context_.hooks.showMessage(py::encode(message, py::Errors::Replace));
        } catch (...) {
        }
    }

    // last_movie: the newest SESSIONS/*/native-movie.json, by its time of change. Equal times keep the order of the
    // folder's listing, as Python's stable sort keeps the order of glob.
    Word lastMovie(const Word &base) const {
        struct Movie {
            Word path;
            double mtime;
        };
        std::vector<Movie> movies;
        std::vector<Word> found;
        // The first folder that cannot be read, for the window. The console has Python's text, which ignores it.
        Str unread;
        const auto note = [&unread](const Word &folder, const std::error_code &error) {
            if (error && error != std::errc::no_such_file_or_directory && unread.empty())
                unread = S("A folder of your sessions cannot be read (") + py::decodeReplace(error.message()) + S("):\n  ") +
                         text(folder);
        };
        std::error_code error;
        const std::vector<Word> names = listing(base, error);
        note(base, error);
        for (const Word &name : names) {
            Word folder = child(base, name);
            const bool isFolder = fs::is_directory(fs::path(folder), error);
            note(folder, error);
            if (!isFolder) continue;
            const std::vector<Word> files = listing(folder, error);
            note(folder, error);
            for (const Word &file : files)
                if (movieName(file)) found.push_back(child(folder, file));
        }
        for (const Word &path : found) movies.push_back({path, mtime(path)});
        if (movies.empty() && !unread.empty())
            raise(S("There is no finished session in ") + text(base), S(REPLAY_FAILED) + unread + S(NO_REPLAY));
        if (movies.empty())
            raise(S("There is no finished session in ") + text(base),
                  S("Sloprano 64 cannot play your last session again. There is no finished session in this folder:\n  ") +
                      text(base) +
                      S("\n\nTo record a session, turn on Record sessions on the Game page of the menu. Then connect a "
                        "controller and start Sloprano 64 without --replay-last. Keep the controller connected while you "
                        "play, and end the game with Quit. The game does not record a session that you play with the "
                        "keyboard alone."));
        std::stable_sort(movies.begin(), movies.end(), [](const Movie &a, const Movie &b) { return a.mtime < b.mtime; });
        return movies.back().path;
    }

    // os.scandir's names, in its order. Nothing after an error, as glob ignores it.
    static std::vector<Word> listing(const Word &folder, std::error_code &error) {
        std::vector<Word> names;
        fs::directory_iterator it(fs::path(folder), error), end;
        if (error) return {};
        for (; it != end; it.increment(error)) {
            if (error) return {};
            names.push_back(it->path().filename().native());
        }
        return names;
    }

    // The glob pattern native-movie.json: exact on Linux; on Windows re.IGNORECASE, where i also matches U+0130 and
    // U+0131, and s also matches U+017F.
    static bool movieName(const Word &name) {
        static const char pattern[] = "native-movie.json";
        Str text = py::fromWord(name);
        if (text.size() != sizeof(pattern) - 1) return false;
        for (std::size_t i = 0; i < text.size(); ++i) {
            char32_t c = text[i], p = static_cast<unsigned char>(pattern[i]);
            if (c == p) continue;
            if (!WINDOWS) return false;
            if (c < 0x80 && c >= 'A' && c <= 'Z' && c + 32 == p) continue;
            if (p == 'i' && (c == 0x130 || c == 0x131)) continue;
            if (p == 's' && c == 0x17f) continue;
            return false;
        }
        return true;
    }

    // Path.stat().st_mtime, or Python's OSError.
    static double mtime(const Word &path) {
#ifdef _WIN32
        HANDLE file = CreateFileW(path.c_str(), FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                  nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
        BY_HANDLE_FILE_INFORMATION info;
        if (file == INVALID_HANDLE_VALUE || !GetFileInformationByHandle(file, &info)) {
            DWORD code = GetLastError();
            if (file != INVALID_HANDLE_VALUE) CloseHandle(file);
            raise(S(winErrorText(code)) + S(": ") + py::repr(text(path)));
        }
        CloseHandle(file);
        // FILETIME: 100 ns since 1601. Python: seconds and nanoseconds since 1970, then sec + nsec * 1e-9.
        std::uint64_t ticks = (std::uint64_t(info.ftLastWriteTime.dwHighDateTime) << 32) | info.ftLastWriteTime.dwLowDateTime;
        long long seconds = static_cast<long long>(ticks / 10000000) - 11644473600LL;
        long long nanoseconds = static_cast<long long>(ticks % 10000000) * 100;
        return double(seconds) + double(nanoseconds) * 1e-9;
#else
        struct stat info;
        if (::stat(path.c_str(), &info) != 0) {
            raise(errnoText(errno, path));
        }
        return double(info.st_mtim.tv_sec) + double(info.st_mtim.tv_nsec) * 1e-9;
#endif
    }

#ifdef _WIN32
    // PyErr_SetFromWindowsErr: "[WinError N] TEXT".
    static std::string winErrorText(DWORD code) {
        return "[WinError " + std::to_string(code) + "] " + utf8(save::files::windowsText(code));
    }
#endif

    const Context &context_;
};

}  // namespace

// --- The log --------------------------------------------------------------------------------------------------------

struct Log::State {
    Context context;
    fs::path path;
    Str pathText;
    int fd = -1;
    double began = 0;
    std::vector<std::pair<double, long long>> times;
    std::string partial, drained;
    bool ended = false, finished = false;
    // The crash report's last lines: each with its time column, and without it.
    std::deque<std::pair<std::string, std::string>> tail;

    // The log is Python's path.open("wb"): a BufferedWriter over a FileIO. Its errors (a full disk, a file size
    // limit) come at the same writes as Python's, with the same text: OSError "[Errno N] TEXT".
    std::size_t bufferSize = 8192;  // io.DEFAULT_BUFFER_SIZE, or st_blksize where the system has one
    std::string buffer;             // the bytes of the buffer
    std::size_t written = 0;        // how many of them are already in the file

    bool open(const Word &name) {
#ifdef _WIN32
        fd = _wopen(name.c_str(), _O_WRONLY | _O_CREAT | _O_TRUNC | _O_BINARY | _O_NOINHERIT, _S_IREAD | _S_IWRITE);
#else
        fd = ::open(name.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0666);
        struct stat info {};
        if (fd >= 0 && ::fstat(fd, &info) == 0 && info.st_blksize > 1) bufferSize = std::size_t(info.st_blksize);
#endif
        return fd >= 0;
    }

    // FileIO.write: one write, again after EINTR. Returns how many bytes went.
    std::size_t rawWrite(const char *data, std::size_t size) {
        for (;;) {
#ifdef _WIN32
            int n = _write(fd, data, static_cast<unsigned>(std::min<std::size_t>(size, INT_MAX)));
#else
            ssize_t n = ::write(fd, data, size);
#endif
            if (n >= 0) return std::size_t(n);
            const int code = errno;
            if (code != EINTR) raise(plainErrnoText(code), logWindow(path.native(), code));
        }
    }

    // BufferedWriter.flush.
    void flush() {
        if (fd < 0) return;
        while (written < buffer.size()) written += rawWrite(buffer.data() + written, buffer.size() - written);
        buffer.clear();
        written = 0;
    }

    // BufferedWriter.write (bufferedio.c): into the buffer if it fits, else the buffer and then the bytes that do
    // not fit in a buffer go to the file.
    void write(const std::string &bytes) {
        if (fd < 0) return;
        if (bytes.size() <= bufferSize - buffer.size()) {
            buffer += bytes;
            return;
        }
        flush();
        std::size_t done = 0, remaining = bytes.size();
        while (remaining > bufferSize) {
            std::size_t n = rawWrite(bytes.data() + done, bytes.size() - done);
            done += n;
            remaining -= n;
        }
        buffer.assign(bytes, done, remaining);
        written = 0;
    }

    // BufferedWriter.close: flush, then close the file even if the flush failed, then raise its error.
    void close() {
        if (fd < 0) return;
        std::optional<PyError> error;
        try {
            flush();
        } catch (const PyError &failure) {
            error = failure;
        }
#ifdef _WIN32
        _close(fd);
#else
        ::close(fd);
#endif
        fd = -1;
        if (error) throw *error;
    }

    // The end of a `with` block after an error: the log closes, and an error of the close replaces the first.
    [[noreturn]] void leave(const PyError &failure) {
        close();
        throw failure;
    }

    // One line of play's output, with its "\n" if it has one.
    void line(const std::string &bytes) {
        double now = context.machine.monotonic() - began;
        std::string stripped = bytes;
        while (!stripped.empty() && (stripped.back() == '\r' || stripped.back() == '\n')) stripped.pop_back();
        std::string column = fixed(now, 3);
        if (column.size() < 10) column.insert(0, 10 - column.size(), ' ');
        try {
            write(column + " " + stripped + "\n");
        } catch (...) {
            // The log failed at this line (a full disk): the line is not on stdout, as with start.py, but the crash
            // report keeps it. It can be the fault line or a frame of the backtrace. end() comes here too.
            if (!pictureField(bytes)) keep(column, stripped);
            throw;
        }
        if (auto field = pictureField(bytes)) {
            times.emplace_back(now, *field);
        } else {
            context.hooks.out(bytes);
            keep(column, stripped);
        }
    }

    // A line for the crash report's last lines only.
    void keep(const std::string &column, std::string stripped) {
        if (stripped.size() > crash::TAIL_LINE_BYTES) {
            std::size_t cut = crash::TAIL_LINE_BYTES;
            while (cut > 0 && (static_cast<unsigned char>(stripped[cut]) & 0xC0) == 0x80) cut--;
            const std::size_t more = stripped.size() - cut;
            stripped.resize(cut);
            stripped += " ... (" + std::to_string(more) + " more bytes)";
        }
        tail.emplace_back(column + " " + stripped, stripped);
        if (tail.size() > crash::TAIL_LINES) tail.pop_front();
    }

    // After the log failed: the rest of the output (with the lines after the failed one in partial) goes into the
    // crash report's last lines, and nowhere else.
    void drain(const char *data, std::size_t size, bool end) {
        drained.insert(0, partial);
        partial.clear();
        drained.append(data, size);
        std::size_t start = 0;
        for (std::size_t newline; (newline = drained.find('\n', start)) != std::string::npos; start = newline + 1)
            drainLine(drained.substr(start, newline + 1 - start));
        drained.erase(0, start);
        if (end && !drained.empty()) {
            drainLine(drained);
            drained.clear();
        }
    }

    void drainLine(const std::string &bytes) {
        if (pictureField(bytes)) return;
        std::string stripped = bytes;
        while (!stripped.empty() && (stripped.back() == '\r' || stripped.back() == '\n')) stripped.pop_back();
        std::string column = fixed(context.machine.monotonic() - began, 3);
        if (column.size() < 10) column.insert(0, 10 - column.size(), ' ');
        keep(column, stripped);
    }

    // FIELD = re.compile(rb"(?:^Software VI |^)field=(\d+) "): one line for each picture, from --trace.
    static std::optional<long long> pictureField(const std::string &line) {
        static const std::string software = "Software VI ";
        std::size_t at = line.compare(0, software.size(), software) == 0 ? software.size() : 0;
        for (int attempt = 0; attempt < 2; ++attempt) {
            if (line.compare(at, 6, "field=") == 0) {
                std::size_t digits = at + 6, end = digits;
                while (end < line.size() && line[end] >= '0' && line[end] <= '9') ++end;
                if (end > digits && end < line.size() && line[end] == ' ') {
                    long long value = 0;
                    std::from_chars(line.data() + digits, line.data() + end, value);
                    return value;
                }
            }
            if (at == 0) break;
            at = 0;  // the second branch of the alternation
        }
        return std::nullopt;
    }

    // pacing: the picture rate of a --trace run, from the (seconds, field number) of each picture.
    std::optional<std::string> pacing() const {
        if (times.size() < 2) return std::nullopt;
        auto [start, first] = times.front();
        auto [end, last] = times.back();
        if (last <= first || end <= start) return std::nullopt;
        std::vector<double> late;
        for (std::size_t i = 0; i + 1 < times.size(); ++i)
            late.push_back((times[i + 1].first - times[i].first) - double(times[i + 1].second - times[i].second) / 60);
        long long over8 = 0, over33 = 0;
        for (double x : late) {
            over8 += x > .008;
            over33 += x > .033;
        }
        double worst = *std::max_element(late.begin(), late.end());
        long long fields = last - first;
        return "Pacing: " + std::to_string(fields) + " fields in " + fixed(end - start, 1) + " s = " +
               fixed(double(fields) / (end - start), 3) + " a second. Late by more than 8 ms: " +
               std::to_string(over8) + ", by more than 33 ms: " + std::to_string(over33) + ". Worst: " +
               fixed(worst * 1000, 1) + " ms.";
    }

    // for line in child.stdout: the last line, which has no "\n", comes when the pipe ends.
    void end() {
        if (ended) return;
        ended = true;
        if (!partial.empty()) {
            std::string last = std::move(partial);
            partial.clear();
            line(last);
        }
    }
};

namespace {
// A public entry of Log: an error of the log closes it and leaves as std::runtime_error with Python's text.
template <typename F>
void logged(Log::State &state, F &&work) {
    try {
        try {
            work();
        } catch (const PyError &failure) {
            state.leave(failure);
        }
    } catch (const PyError &failure) {
        throw std::runtime_error(py::encode(failure.message, py::Errors::SurrogateEscape));
    }
}
}  // namespace

Log::Log(std::unique_ptr<State> state) : state_(std::move(state)) {}
std::unique_ptr<Log> Prepared::open(std::unique_ptr<Log::State> state) {
    return std::unique_ptr<Log>(new Log(std::move(state)));
}
Log::~Log() {
    if (!state_) return;
    try {
        state_->close();
    } catch (const PyError &) {
    }
}

const fs::path &Log::path() const { return state_->path; }

void Log::begin() { state_->began = state_->context.machine.monotonic(); }

void Log::feed(const char *data, std::size_t size) {
    State &s = *state_;
    logged(s, [&] {
        s.partial.append(data, size);
        std::size_t start = 0;
        for (std::size_t newline; (newline = s.partial.find('\n', start)) != std::string::npos; start = newline + 1) {
            try {
                s.line(s.partial.substr(start, newline + 1 - start));
            } catch (...) {
                s.partial.erase(0, newline + 1);  // the lines after the failed one stay for drain()
                throw;
            }
        }
        s.partial.erase(0, start);
    });
}

void Log::end() {
    State &s = *state_;
    logged(s, [&] { s.end(); });
}

void Log::finish(long long status, const std::string &note) {
    State &s = *state_;
    if (s.finished) return;
    s.finished = true;
    logged(s, [&] {
        s.end();
        auto summary = s.pacing();
        if (summary) s.write(*summary + "\n");
        if (!note.empty()) s.write(note + "\n");
        s.write("Exit status " + std::to_string(status) + "\n");
        if (!note.empty()) s.context.hooks.out(textLine(note));
        if (summary) s.context.hooks.out(*summary + "\n");
        s.close();
    });
    Starter(s.context).print(S("Log: ") + s.pathText);
}

void Log::drain(const char *data, std::size_t size, bool end) { state_->drain(data, size, end); }

std::vector<std::string> Log::tail(bool timed) const {
    std::vector<std::string> lines;
    for (const auto &[withTime, plain] : state_->tail) lines.push_back(timed ? withTime : plain);
    return lines;
}

// --- The entries ----------------------------------------------------------------------------------------------------

Words arguments(int argc, char **argv) {
    Words words;
#ifdef _WIN32
    (void)argc;
    (void)argv;
    int count = 0;
    wchar_t **wide = CommandLineToArgvW(GetCommandLineW(), &count);
    for (int i = 1; wide && i < count; ++i) words.push_back(wide[i]);
    if (wide) LocalFree(wide);
#else
    for (int i = 1; i < argc; ++i) words.push_back(argv[i]);
#endif
    return words;
}

std::variant<Prepared, Failure> prepare(const Words &args, const Context &context) {
    Starter starter(context);
    std::unique_ptr<Log::State> state;
    bool known = false;  // the first error needs no window, so an error of the log after it needs none
#ifndef _WIN32
    // Python ignores these at its start: a closed console or a file size limit gives an OSError, not the end.
    std::signal(SIGPIPE, SIG_IGN);
    std::signal(SIGXFSZ, SIG_IGN);
#endif
    try {
        if (WINDOWS) {
            unsigned long build = context.machine.windowsBuild();
            if (build < WINDOWS_1903)
                raise(S("Sloprano 64 needs Windows 10 version 1903 or newer. This is an older version (build ") +
                      py::number(static_cast<long long>(build)) +
                      S("). Install the updates of Windows, then start again."));
        }
        fs::path folder;
        try {
            folder = paths::logs(context.env);
            save::files::makeFolders(folder, 0777, true, true);
        } catch (const OsError &error) {
            raise(errorText(error), logFolderWindow(folder.native(), error));
        } catch (const std::runtime_error &error) {
            raise(errorText(error), S("Sloprano 64 cannot start, because it does not know the folder for its logs. ") +
                                        errorText(error) + S(".") + S(START_AGAIN));
        }
        const std::string started = context.machine.stamp();
        const std::string tag = started + "-" + std::to_string(context.machine.pid());
        Word name = W((tag + ".txt").c_str());
        Word path = child(folder.native(), name);
        state = std::make_unique<Log::State>();
        state->context = context;
        state->path = path;
        state->pathText = text(path);
        if (!state->open(path)) {
            const int code = errno;
            raise(errnoText(code, path), logWindow(path, code));
        }
        // with path.open("wb") as log: an error from here closes the log, and an error of the close replaces it.
        Prepared prepared;
        try {
            Word version = child(pure(context.program.native()), W("version.txt"));
            std::string head;
            std::error_code error;
            if (fs::is_regular_file(fs::path(version), error)) {
                try {
                    head = movie::read_file(fs::path(version));
                } catch (const std::runtime_error &failure) {
                    raise(errorText(failure),
                          S("Sloprano 64 cannot start, because it cannot read its own file:\n  ") + text(version) +
                              S("\n\nGet a new copy of Sloprano 64.") + S(START_AGAIN));
                }
            } else {
                head = "no version.txt\n";
            }
            std::vector<Str> words;
            for (const Word &word : args) words.push_back(py::fromWord(word));
            const std::string system = context.machine.system();
            state->write(head + encoded(S(system) + S("\n") + py::repr(words) + S("\n")));
            prepared.version = head.substr(0, head.find('\n'));
            if (!prepared.version.empty() && prepared.version.back() == '\r') prepared.version.pop_back();
            prepared.system = system;
            prepared.started = started;
            prepared.tag = tag;
            prepared.logs = folder;
            prepared.facts = fs::path(child(folder.native(), W((tag + ".stop").c_str())));
            crash::removeStale(folder);
            try {
                auto [rom, options] = starter.chooseRom(args, packageRoot(context));
                state->write(encoded(S("ROM: ") + text(rom) + S("\n")));
                auto replay = std::find_if(options.begin(), options.end(),
                                           [](const Word &w) { return equals(w, "--replay-last"); });
                if (replay != options.end()) {
                    try {
                        fs::path base;
                        try {
                            base = paths::sessions(context.program, context.env);
                        } catch (const std::runtime_error &error) {
                            raise(errorText(error));
                        }
                        const Word movie = starter.lastMovie(pure(base.native()));
                        *replay = W("--replay=") + movie;
                        if (starter.display() && !automatic(withoutReplayLast(args))) prepared.replay = parent(movie);
                    } catch (PyError &failure) {
                        failure.replayLast = true;
                        if (failure.window.empty())
                            failure.window = S(REPLAY_FAILED) + failure.message + S(NO_REPLAY);
                        throw;
                    }
                }
                prepared.rom = fs::path(rom);
                prepared.root = fs::path(packageRoot(context));
                prepared.player = !automatic(options);
                prepared.arguments = {W("--rom"), rom, W("--message-window")};
                prepared.arguments.insert(prepared.arguments.end(), options.begin(), options.end());
            } catch (const PyError &failure) {
                known = failure.known;
                // An error of this write leaves at once, without the Log line.
                state->write(encoded(failure.message + S("\nExit status 1\n")));
                starter.print(S("Log: ") + state->pathText);
                throw;
            }
            state->flush();
        } catch (const PyError &failure) {
            state->leave(failure);
        }
        prepared.log = Prepared::open(std::move(state));
        return prepared;
    } catch (const PyError &failure) {
        Failure result{py::encode(failure.message, py::Errors::BackslashReplace), 1, {}};
        // In a run with --replay-last, only its own error gets a window.
        if (!known && !failure.known && starter.display() &&
            !automatic(failure.replayLast ? withoutReplayLast(args) : args))
            result.window = py::encode(failure.window.empty() ? failure.message : failure.window, py::Errors::Replace);
        return result;
    }
}

int fail(const Failure &failure, const Context &context) {
    context.hooks.err(textLine(failure.message));
    return failure.status;
}

namespace {
// start.py's signal.signal(SIGINT, lambda *_: None). The C runtime of Windows sets SIG_DFL again before it calls a
// handler, so the handler sets itself again, as CPython's does: every Ctrl+C is ignored, not only the first.
void noInterrupt(int) {
#ifdef _WIN32
    std::signal(SIGINT, noInterrupt);
#endif
}

// A word for proc::StartOptions: the bytes on Linux, UTF-8 on Windows. A lone surrogate of a Windows word cannot
// pass (Python passes it on); it becomes "?".
std::string commandWord(const Word &word) {
#ifdef _WIN32
    return py::encode(py::fromWide(word), py::Errors::Replace);
#else
    return word;
#endif
}
}  // namespace

namespace {
// The crash report (launcher/crash.h) after the launcher ended with status: a stop of the game that the launcher's
// facts name, or a crash of the launcher itself. note is the log's line, window the text of the one message window.
void report(Prepared &prepared, long long status, std::string &note, std::optional<std::string> &window) {
    std::optional<crash::Facts> facts = crash::read(prepared.facts);
    std::error_code ignored;
    fs::remove(prepared.facts, ignored);
    if (facts) crash::settle(*facts);
    const bool game = facts && facts->stopped;
    if (!game && !crash::crashStatus(status)) return;
    crash::Report report;
    report.version = prepared.version;
    report.started = prepared.started;
    report.system = prepared.system;
    if (game) {
        report.stop = facts->reason;
        report.exit =
            facts->status ? crash::statusText(*facts->status) : "The game did not end. The launcher stopped it.";
    } else {
        report.stop = "Sloprano 64 stopped unexpectedly (" + crash::shortStatus(status) + ").";
        report.exit = crash::statusText(status);
    }
    report.facts = facts;
    report.startLog = paths::text(prepared.log->path());
    report.tail = prepared.log->tail(true);
    const crash::Saved saved =
        crash::save(prepared.root, prepared.logs, crash::text(report, prepared.log->tail(false)), prepared.tag);
    note = saved.file ? "Crash report: " + paths::text(*saved.file) : "No crash report: " + saved.error;
    // Both texts come from the settled facts: the window never offers a --recover that the report refuses, and it
    // names the report's reason only if there is a report.
    const bool written = saved.file.has_value();
    const std::string first = game ? crash::stopWindow(*facts, written)
                                   : report.stop + "\n\n" + crash::recordingSentence(facts, written);
    window = first + "\n\n" + crash::windowText(saved);
}
}  // namespace

long long play(Prepared &prepared, const Words &program, const Context &context) {
    (void)context;  // the console of the log is the context's, kept by prepare()
    // The launcher handles Ctrl+C. This process must live on to write the last messages.
    std::signal(SIGINT, noInterrupt);
    proc::StartOptions options;
    for (const Word &word : program) options.command.push_back(commandWord(word));
    for (const Word &word : prepared.arguments) options.command.push_back(commandWord(word));
    options.captureStdout = true;
    options.stderrToStdout = true;
    std::error_code ignored;
    if (prepared.player) {
        fs::remove(prepared.facts, ignored);
        options.env.set(crash::FACTS_VARIABLE, commandWord(prepared.facts.native()));
    }
    proc::Child child;
    try {
        child = proc::Child::start(options);
    } catch (const std::system_error &error) {
        throw CannotStart(error.what());
    }
    Log &log = *prepared.log;
    log.begin();
    char buffer[65536];
    try {
        for (std::size_t n; (n = child.stdoutReader().recv(buffer, sizeof(buffer))) > 0;) log.feed(buffer, n);
        log.end();  // the last line without "\n" comes when the pipe ends, before the wait
    } catch (const std::runtime_error &) {
        // The log failed (and is closed). start.py's Popen.__exit__ closes the pipe and waits for the launcher. In a
        // run with a player this keeps reading to the end of the pipe first: the game keeps the default action of
        // SIGPIPE, so a closed pipe would end it before it writes the lines of its own stop. The lines go only into
        // the crash report's last lines.
        if (prepared.player) {
            try {
                for (std::size_t n; (n = child.stdoutReader().recv(buffer, sizeof(buffer))) > 0;)
                    log.drain(buffer, n, false);
                log.drain(buffer, 0, true);
            } catch (...) {
            }
        }
        child.stdoutReader().close();
        const long long status = child.wait();
        // A stop still gets its report and its one window (the report's line cannot go into the log), and its facts
        // file goes. Then the log's error, as start.py.
        if (prepared.player) {
            std::string note;
            std::optional<std::string> window;
            try {
                report(prepared, status, note, window);
                if (!note.empty()) context.hooks.out(textLine(note));
                if (window) context.hooks.showMessage(*window);
            } catch (...) {
            }
        }
        throw;
    }
    child.stdoutReader().close();
    long long status = child.wait();
    std::string note;
    std::optional<std::string> window;
    if (prepared.player) report(prepared, status, note, window);
    try {
        log.finish(status, note);
    } catch (...) {
        if (window) context.hooks.showMessage(*window);
        throw;
    }
    if (window) context.hooks.showMessage(*window);
    return status;
}

namespace {
// The one message window of a failed start, after the console has its text. The status never depends on it.
void show(const std::string &window, const Context &context) {
    if (window.empty()) return;
    try {
        context.hooks.showMessage(window);
    } catch (...) {
    }
}
}  // namespace

int main(const Words &args, const Words &program, const Context &context) {
    auto result = prepare(args, context);
    if (auto *failure = std::get_if<Failure>(&result)) {
        const int status = fail(*failure, context);
        show(failure->window, context);
        return status;
    }
    Prepared &prepared = std::get<Prepared>(result);
    const bool watched = prepared.player && Starter(context).display();
    try {
        long long status = play(prepared, program, context);
        if (watched)
            show(py::encode(usageWindow(status, prepared.log->tail(false), args), py::Errors::Replace), context);
        if (status != 0 && !prepared.replay.empty())
            show(py::encode(sessionWindow(prepared.replay, prepared.log->tail(false)), py::Errors::Replace), context);
        // sys.exit(status): Python 3.12 on Windows reads the status as a C long, 32 bits there, and exits with -1
        // when it does not fit, for example 3221225477 (0xC0000005) after a crash of the launcher.
        if (WINDOWS && (status > INT32_MAX || status < INT32_MIN)) return -1;
        return static_cast<int>(status);
    } catch (const PyError &error) {
        return fail(Failure{py::encode(error.message, py::Errors::BackslashReplace), 1, {}}, context);
    } catch (const std::runtime_error &error) {
        const Str message = py::decodeEscape(error.what());
        const int status = fail(Failure{py::encode(message, py::Errors::BackslashReplace), 1, {}}, context);
        // Only a launcher that did not start. An error of the log comes at the end of a session, which play has shown.
        if (watched && dynamic_cast<const CannotStart *>(&error))
            show(py::encode(S("Sloprano 64 cannot start its game program. The reason:\n  ") + message +
                                S("\n\nStart Sloprano 64 again. If this does not help, get a new copy of it."),
                            py::Errors::Replace),
                 context);
        return status;
    }
}

// --- The context of this process ------------------------------------------------------------------------------------

namespace {

void writeAll(int fd, const std::string &bytes) {
#ifdef _WIN32
    HANDLE handle = GetStdHandle(fd == 1 ? STD_OUTPUT_HANDLE : STD_ERROR_HANDLE);
    if (!handle || handle == INVALID_HANDLE_VALUE || bytes.empty()) return;
    DWORD mode;
    if (GetConsoleMode(handle, &mode)) {
        // A console takes UTF-16, as Python's _WindowsConsoleIO gives it.
        int size = MultiByteToWideChar(CP_UTF8, 0, bytes.data(), static_cast<int>(bytes.size()), nullptr, 0);
        std::wstring wide(static_cast<std::size_t>(size), L'\0');
        MultiByteToWideChar(CP_UTF8, 0, bytes.data(), static_cast<int>(bytes.size()), wide.data(), size);
        DWORD written;
        for (std::size_t at = 0; at < wide.size();) {
            DWORD chunk = static_cast<DWORD>(std::min<std::size_t>(wide.size() - at, 8192));
            if (!WriteConsoleW(handle, wide.data() + at, chunk, &written, nullptr) || !written) return;
            at += written;
        }
        return;
    }
    DWORD written;
    for (std::size_t at = 0; at < bytes.size();) {
        if (!WriteFile(handle, bytes.data() + at, static_cast<DWORD>(bytes.size() - at), &written, nullptr) || !written)
            return;
        at += written;
    }
#else
    for (std::size_t at = 0; at < bytes.size();) {
        ssize_t n = ::write(fd, bytes.data() + at, bytes.size() - at);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return;
        at += static_cast<std::size_t>(n);
    }
#endif
}

std::string localStamp() {
    std::time_t now = std::time(nullptr);
    std::tm local{};
#ifdef _WIN32
    localtime_s(&local, &now);
#else
    localtime_r(&now, &local);
#endif
    char buffer[32];
    std::strftime(buffer, sizeof(buffer), "%Y%m%d-%H%M%S", &local);
    return buffer;
}

#ifdef _WIN32
struct Version {
    DWORD major, minor, build, platform;
    std::wstring servicePack;
};
Version windowsVersion() {
    RTL_OSVERSIONINFOW info{};
    info.dwOSVersionInfoSize = sizeof(info);
    using Get = LONG(WINAPI *)(RTL_OSVERSIONINFOW *);
    auto get = reinterpret_cast<Get>(reinterpret_cast<void *>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlGetVersion")));
    if (!get || get(&info) != 0) GetVersionExW(reinterpret_cast<OSVERSIONINFOW *>(&info));
    return {info.dwMajorVersion, info.dwMinorVersion, info.dwBuildNumber, info.dwPlatformId, info.szCSDVersion};
}
#else
// platform._platform: the parts joined by "-", with the characters that a file name cannot hold made "-" or "_".
std::string platformText(std::vector<std::string> parts) {
    std::string out;
    bool any = false;
    for (const auto &part : parts) {
        if (part.empty()) continue;  // filter(len, args), before the strip
        std::string stripped = py::encode(py::strip(py::decodeEscape(part)), py::Errors::SurrogateEscape);
        out += (any ? "-" : "") + stripped;
        any = true;
    }
    for (char &c : out) {
        if (c == ' ') c = '_';
        else if (std::strchr("/\\:;\"()", c)) c = '-';
    }
    for (std::size_t at; (at = out.find("unknown")) != std::string::npos;) out.erase(at, 7);
    for (std::size_t at; (at = out.find("--")) != std::string::npos;) out.erase(at, 1);
    while (!out.empty() && out.back() == '-') out.pop_back();
    return out;
}

// platform.platform() of Python 3.12 on Linux: system-release-machine[-processor]-with-glibcVERSION. The processor
// is the answer of `uname -p`, left out if it is the machine or "unknown".
std::string linuxPlatform() {
    struct utsname name;
    if (::uname(&name) != 0) return "";
    std::string processor;
    try {
        proc::StartOptions options;
        options.command = {"uname", "-p"};
        options.captureStderr = true;
        proc::RunResult result = proc::run(options, 60);
        if (result.status == 0) processor = py::encode(py::strip(py::decodeEscape(result.out)), py::Errors::SurrogateEscape);
    } catch (const std::exception &) {
    }
    if (processor == "unknown" || processor == name.machine) processor.clear();
    std::string libc;
    std::size_t size = ::confstr(_CS_GNU_LIBC_VERSION, nullptr, 0);
    if (size > 0) {
        std::string value(size, '\0');
        ::confstr(_CS_GNU_LIBC_VERSION, value.data(), size);
        value.resize(size - 1);
        std::size_t space = value.find(' ');
        if (space != std::string::npos) {
            std::size_t rest = value.find_first_not_of(' ', space);
            libc = value.substr(0, space) + (rest == std::string::npos ? "" : value.substr(rest));
        }
    }
    return platformText({name.sysname, name.release, name.machine, processor, "with", libc});
}
#endif

}  // namespace

Context Context::process() {
    Context context;
#ifdef _WIN32
    std::wstring file(32768, L'\0');
    DWORD length = GetModuleFileNameW(nullptr, file.data(), static_cast<DWORD>(file.size()));
    file.resize(length);
    context.program = fs::path(file).parent_path();
#else
    std::error_code error;
    context.program = fs::canonical("/proc/self/exe", error).parent_path();
#endif
    context.env = paths::processEnv();
    context.usSha1 = movie::US_SHA1;
    context.machine.monotonic = [] { return proc::monotonic(); };
    context.machine.stamp = localStamp;
#ifdef _WIN32
    context.machine.pid = [] { return static_cast<long long>(GetCurrentProcessId()); };
    context.machine.windowsBuild = [] { return static_cast<unsigned long>(windowsVersion().build); };
    context.machine.system = [] {
        Version v = windowsVersion();
        return "sys.getwindowsversion(major=" + std::to_string(v.major) + ", minor=" + std::to_string(v.minor) +
               ", build=" + std::to_string(v.build) + ", platform=" + std::to_string(v.platform) +
               ", service_pack=" + py::encode(py::repr(py::fromWide(v.servicePack)), py::Errors::BackslashReplace) + ")";
    };
#else
    context.machine.pid = [] { return static_cast<long long>(::getpid()); };
    context.machine.windowsBuild = [] { return 0ul; };
    context.machine.system = linuxPlatform;
#endif
    context.hooks.chooseRom = [](std::string &path, std::string &reason) {
        // GTK sets the locale of the process. Python's dialog runs in the presenter, so start.py's own texts (the C
        // library's error texts and numbers) stay in the C locale: put it back.
        const char *current = std::setlocale(LC_ALL, nullptr);
        std::string saved = current ? current : "C";
        int status = ::chooseRom(path, reason);
        std::setlocale(LC_ALL, saved.c_str());
        return status;
    };
    context.hooks.showMessage = [](const std::string &) { return false; };
    context.hooks.out = [](const std::string &bytes) { writeAll(1, bytes); };
    context.hooks.err = [](const std::string &bytes) { writeAll(2, bytes); };
    return context;
}

}  // namespace launcher::start
