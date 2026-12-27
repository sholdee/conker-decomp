// The start role of the native launcher: port/package/start.py in C++. It finds
// the player's ROM, keeps its path for the next start, writes the start log
// and runs the launcher with its output in one pipe, as start.py runs play.
//
// What it does, in start.py's order:
//   1. Windows: refuse a build before 18362 (Windows 10 version 1903).
//   2. Make the log folder (oschannel.logs) and open LOGS/YYYYMMDD-HHMMSS-PID.txt. The log holds version.txt (or
//      "no version.txt"), the system line, Python's repr() of the arguments and "ROM: PATH".
//   3. Choose the ROM: one that the player gave (the first word, --rom FILE, --rom=FILE, or a last word with a ROM
//      extension), then the saved rom.path of settings.ini, then the first US ROM in the package root, then the file
//      dialog of port/front (front_rom), in a loop with the "wrong file" message. A run without a player (the
//      AUTOMATIC options) never opens the dialog. The US ROM is a file of 64 MiB with the US SHA-1.
//   4. Keep the path of a ROM that the player gave or chose in settings.ini (port/front front_settings, the same
//      file and the same checks as `presenter --set rom.path=PATH`).
//   5. --replay-last becomes --replay=MOVIE, the newest SESSIONS/*/native-movie.json.
//   6. Run the launcher with [--rom ROM --message-window OPTIONS...], stdout and stderr in one pipe. Each line goes to
//      the log after the seconds since the start (`{:10.3f} `). A picture line of --trace (field=N) goes only to the
//      log; every other line also goes to stdout. Ctrl+C does not end this process: the launcher handles it.
//   7. The pacing summary of --trace, "Exit status N" and "Log: PATH".
// An error of steps 3 and 5 goes to the log with "Exit status 1", then "Log: PATH" goes to stdout and the error to
// stderr. An error of steps 1 and 2 goes to stderr only. The status is then 1.
//
// Texts. Every text that start.py writes is the same here, byte for byte: Python's str of a path (pathlib's form),
// repr() of the argument list, and the handling of a name that is not text. On Linux a name is bytes, and Python keeps
// a byte that is not UTF-8 as a lone surrogate (surrogateescape). On Windows a name is UTF-16, and Python keeps a lone
// surrogate as it is. The C library's error texts stay English: the GTK file dialog sets the locale of the process,
// and the dialog call puts the old locale back.
//
// Known differences from start.py, all in cases that a player does not meet:
//   - Windows: a launcher argument with a lone surrogate reaches the launcher with "?" in its place.
//   - Windows: the words come from CommandLineToArgvW, and Python's from the C runtime. The two parse a few rare
//     forms of quotes differently. os.path.abspath is GetFullPathNameW, without Python's normpath first.
//   - repr() prints a code point that Unicode 15.0 does not assign as it is (Python escapes it), and lower() has no
//     final sigma rule (only Windows uses lower(), to compare and sort paths).
//   - Ctrl+C before the launcher runs ends the process at once. Python ends it with a KeyboardInterrupt traceback.
//   - A field number of --trace above 2^63 - 1 counts as 0. Python's int has no limit.
//   - The system line of the log follows platform.platform() for glibc only.
//   - Windows: Context::process() takes the folder of GetModuleFileNameW as it is. Python's HERE resolves links and
//     junctions (Path.resolve()), so a package reached through one gives another HERE.
//   - A write to a closed stdout or stderr is dropped (prepare() ignores SIGPIPE on Linux, as Python does). Python
//     ends with an OSError text and status 1.
//   - settings.ini is written in this process, where start.py runs the presenter. Under a file size limit that it
//     passes, the presenter ends by SIGXFSZ and start.py says "Cannot keep the path of the ROM: " with no reason;
//     here the reason is the error text.
//   - The crash report (launcher/crash.h), which start.py does not have: in a run with a player
//     (none of the AUTOMATIC options) the launcher gets SLOPRANO64_STOP_FACTS, and after a stop of the game or a crash
//     of the launcher this writes sloprano64-crash.txt, the line "Crash report: PATH" in the log (before "Exit
//     status N") and on stdout, and shows one message window. The status stays the launcher's.
//   - The windows of a failed start. A player who double-clicks the program sees no console, so main()
//     also shows the reason in one message window, in plain words (Failure::window). stderr, the log and the status
//     stay start.py's. This covers the errors of steps 1 to 5, a play role that cannot start, and options that the
//     play role refuses (its status 2 and usage text). There is no window in a run with one of the AUTOMATIC options, on
//     Linux with no display, after the player cancels the ROM dialog, or when a window already gave the reason.
//     --replay-last is AUTOMATIC, but its own errors have a window: no finished session, a folder of sessions that
//     cannot be read, or a session that cannot be read or is damaged (play refuses it, then main() reads it again and
//     shows the reason only if play's output ends with the same text). An error of the log during play
//     has none: it comes after the session, and play shows the windows of a session.
//   - A given file that is not the US ROM: in a run with a player and a display, the "wrong file" message names it and
//     the ROM dialog opens, as after a wrong file in the dialog. start.py gives the file to play, which refuses it.
//   - A given or chosen file that cannot be read: a message gives the system's reason, then the dialog opens. start.py
//     calls it a wrong file.
// start.py does not rotate or delete old logs, so neither does this. It only removes a facts file (STAMP-PID.stop)
// that an earlier start left behind: older than one day, its process gone (crash::removeStale).
#pragma once

#include "launcher/paths.h"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <variant>
#include <vector>

namespace launcher::start {

namespace fs = std::filesystem;

// One word of a command line in the system's own form: bytes on Linux, UTF-16 on Windows.
using Word = fs::path::string_type;
using Words = std::vector<Word>;

constexpr unsigned long WINDOWS_1903 = 18362;  // the first build that reads the UTF-8 setting of a manifest
constexpr std::uint64_t ROM_SIZE = 64ull << 20;

// start.py's sys.argv[1:]: the words after the program. On Windows they come from the wide command line
// (CommandLineToArgvW), as Python reads them, and argc and argv are not used.
Words arguments(int argc, char **argv);

// What start.py asks Python and the system for. Context::process() fills each one; a test replaces any of them.
struct Machine {
    std::function<double()> monotonic;            // time.monotonic(), in seconds
    std::function<std::string()> stamp;           // datetime.now() as %Y%m%d-%H%M%S (local time)
    std::function<long long()> pid;               // os.getpid()
    std::function<std::string()> system;          // Windows: str(sys.getwindowsversion()); else platform.platform()
    std::function<unsigned long()> windowsBuild;  // sys.getwindowsversion().build. Only Windows asks.
};

struct Hooks {
    // presenter --choose-rom: 0 with the path (UTF-8 on Windows, the file system's bytes on Linux), 1 if the player
    // cancelled, 3 if there is no dialog (reason says why). Default: chooseRom of port/front/rom_dialog.h, with the
    // locale of the process put back after the dialog.
    std::function<int(std::string &path, std::string &reason)> chooseRom;
    // oschannel.show_message: show the text in a window with one button and wait for it. The text is UTF-8, with
    // each lone surrogate already turned into "?" (Python's text.encode(errors="replace")). False if no window can
    // show it; start.py ignores the answer. Default: nothing is shown, false. The launcher passes
    // SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_WARNING, "Sloprano 64", text, nullptr) == 0.
    std::function<bool(const std::string &text)> showMessage;
    // The console: the bytes that start.py writes to sys.stdout and sys.stderr. Default: this process's stdout and
    // stderr, unbuffered. On Windows a console gets the UTF-8 bytes as UTF-16 (WriteConsoleW), as Python writes to a
    // console; a pipe or a file gets the bytes.
    std::function<void(const std::string &bytes)> out, err;
};

struct Context {
    // start.py's HERE: the folder of the launcher program. It holds version.txt, decides the folder of the sessions
    // (oschannel.sessions) and, without SLOPRANO64_FOLDER, its parent is the package root that is searched for a ROM.
    fs::path program;
    // The environment that start.py reads: SLOPRANO64_FOLDER, DISPLAY, WAYLAND_DISPLAY, and the folders of
    // oschannel (LOCALAPPDATA, XDG_STATE_HOME, XDG_DATA_HOME, HOME, CONKER_SESSIONS). settings.ini is found by
    // port/front Settings::path() in the process environment, as the presenter finds it.
    paths::Env env;
    std::string usSha1;  // route.US_SHA1. A test can name another file's SHA-1.
    Machine machine;
    Hooks hooks;

    // This process: program is the resolved folder of this program's file, env the process environment, and the
    // default machine and hooks.
    static Context process();
};

// The start log, open from step 2 until finish().
class Log {
public:
    ~Log();
    Log(const Log &) = delete;
    Log &operator=(const Log &) = delete;

    const fs::path &path() const;

    // The start of play(): the seconds of the time column count from here.
    void begin();
    // The launcher's output (stdout and stderr in one stream, with the output of its children), in pieces of any
    // size. Each line ends at "\n". It goes to the log as `{:10.3f} ` and the line without its "\r" and "\n" at the
    // end; a picture line also gives a time to the pacing summary, and any other line goes to stdout as it came.
    void feed(const char *data, std::size_t size);
    // The end of the pipe: a last line without "\n" goes to the log now, before the wait for the launcher (start.py's
    // `for line in child.stdout` gives it at the end of the pipe). finish() does it if this was not called.
    void end();
    // The end of play(): a last line without "\n", then the pacing summary and "Exit status N" in the log, the
    // summary on stdout, the log closed, and "Log: PATH" on stdout. status is the launcher's status as Python's
    // Popen.returncode gives it (minus the signal number on Linux). A note (the crash report's line) goes into the log
    // before "Exit status N" and to stdout before the summary.
    void finish(long long status, const std::string &note = "");
    // The last lines of the output (crash::TAIL_LINES at most, without the picture lines of --trace): with their time
    // column as in the log, or without it.
    std::vector<std::string> tail(bool timed) const;
    // After an error of the log, in a run with a player: the rest of the output goes only into tail(). end: the pipe
    // ended, so a last line without "\n" counts too.
    void drain(const char *data, std::size_t size, bool end);
    // The log is written as Python's BufferedWriter writes it, so an error (a full disk, a file size limit) comes at
    // the same point. Then feed, end and finish close the log and throw std::runtime_error with Python's text
    // ("[Errno 27] File too large"); main() reports it as start.py does, with status 1.

    struct State;  // the file, the clock and the pacing times (start.cpp)

private:
    friend struct Prepared;
    explicit Log(std::unique_ptr<State> state);
    std::unique_ptr<State> state_;
};

// The result of steps 1 to 5.
struct Prepared {
    fs::path rom;     // the ROM as start.py passes it on (pathlib's form; relative if the player gave it so)
    Words arguments;  // the words after play in start.py's command: --rom ROM --message-window OPTIONS...
    std::unique_ptr<Log> log;

    // --replay-last by a player at the screen: the folder of the session, for the window if play refuses it. Else empty.
    fs::path replay;

    // The crash report (launcher/crash.h). player: none of the AUTOMATIC options, so a player is at the screen.
    bool player = false;
    fs::path facts;        // the facts file of the launcher: the log's name with .stop
    fs::path root;         // the package root (the report's first folder)
    fs::path logs;         // the folder of the logs (its second folder)
    std::string version;   // the first line of version.txt, or "no version.txt"
    std::string system;    // the system line of the log
    std::string started;   // the stamp of the log's name
    std::string tag;       // the stamp and the process id

    static std::unique_ptr<Log> open(std::unique_ptr<Log::State> state);  // prepare() opens the log
};
// An error that ends the start. When the log exists, prepare() has already written the error and "Exit status 1"
// to it and "Log: PATH" to stdout.
struct Failure {
    // str(error) as sys.exit prints it to stderr, without the "\n": UTF-8, and a lone surrogate as \udcxx (Python's
    // backslashreplace of sys.stderr).
    std::string message;
    int status = 1;
    // The text of the message window that main() shows after stderr, as UTF-8. Empty: no window. prepare() decides it.
    std::string window;
};

std::variant<Prepared, Failure> prepare(const Words &args, const Context &context);

// sys.exit(str(error)): the message and "\n" on stderr. On Windows each "\n" is "\r\n", as Python's text stream
// writes it. Returns failure.status.
int fail(const Failure &failure, const Context &context);

// start.py play(): start `program` followed by prepared.arguments with stdin inherited and stdout and stderr in one
// pipe, feed the log until the pipe ends, wait, and finish the log. program is the launcher role of this program,
// for example {path of this program, "--launcher"}; the role's marker is the caller's choice. While it runs,
// Ctrl+C does not end this process (start.py's signal.signal(SIGINT, lambda *_: None)), and the child gets the
// default handling of Ctrl+C. Returns the launcher's status (Popen.returncode). A launcher that cannot start throws
// std::runtime_error with Python's OSError text.
long long play(Prepared &prepared, const Words &program, const Context &context);

// start.py's main and its `if __name__ == "__main__"` block: prepare, then play or fail. Returns the process's exit
// code: the launcher's status, or 1 after an error.
int main(const Words &args, const Words &program, const Context &context);

}  // namespace launcher::start
