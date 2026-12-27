// The crash report of a run with a player: when the game stops by a fault, by name or by an
// error of its window, or the launcher itself crashes, the player gets the file sloprano64-crash.txt and one message
// window that names the file and its folder.
//
// The two roles share the work:
//   - The start role decides that a player is at the screen (none of its AUTOMATIC options) and gives the play role
//     the path of a facts file in SLOPRANO64_STOP_FACTS. Without that variable the play role behaves as Python play.
//   - The play role writes the facts: the folder of the session's recording as soon as it exists, and at the end the
//     stop with the text of its message window, which it then does not show.
//   - After the play role has ended, the start role writes the report from the facts, the exit status, version.txt
//     and the last lines of the output (the launcher's and the game's, which it already reads for the start log),
//     and shows the one window: the play role's text and the place of the report. A play role that ends by a crash
//     of its own leaves only the folder of the session; the start role then writes its own text.
//
// The report goes beside the package: the folder of the file that the player started (SLOPRANO64_FOLDER, which the
// single .exe and the AppImage set), else the folder above the program folder. If that folder cannot be written (an
// AppImage in a read-only folder, Program Files), it goes into the folder of the start logs. The previous report of
// the same folder stays as sloprano64-crash-old.txt; only a new report moves it.
#pragma once

#include <cstddef>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace launcher::crash {

namespace fs = std::filesystem;

#ifdef _WIN32
constexpr bool NATIVE_WINDOWS = true;
#else
constexpr bool NATIVE_WINDOWS = false;
#endif

constexpr const char *REPORT_NAME = "sloprano64-crash.txt";
constexpr const char *OLD_NAME = "sloprano64-crash-old.txt";
// The start role's handoff to the play role: the path of the facts file.
constexpr const char *FACTS_VARIABLE = "SLOPRANO64_STOP_FACTS";
// How many lines of the output the report keeps, and how many bytes of each: a longer line is cut there (at the
// start of a UTF-8 character) and ends with " ... (N more bytes)".
constexpr std::size_t TAIL_LINES = 200;
constexpr std::size_t TAIL_LINE_BYTES = 2000;

// What the play role tells the start role.
struct Facts {
    std::string session;    // the folder of the session's recording (absolute, UTF-8), or empty
    std::string recording;  // "open" while play runs, then "saved", "incomplete" or "none"; settle(): "empty" or
                            // "unreadable"
    std::string recover;    // the options that recover an incomplete recording: --recover 'FOLDER' --out NEW_FOLDER
    std::string replay;     // the option that replays a saved one: --replay 'FOLDER/native-movie.json'
    bool stopped = false;   // the game stopped: the start role shows window
    std::string reason;     // the first paragraph of window, the stop's sentence
    std::string window;     // the whole text of the play role's message window
    std::string body;       // window without its last paragraph about the recording
    bool recorded = false;  // window ends with a paragraph about the recording (play's ending.recording)
    bool recordingOff = false;  // Record sessions is off: the sentence about the recording says how to turn it on
    std::string journalError;  // settle(): why the journal cannot be read (not in the file)
    std::optional<long long> status;  // the game's exit status (Popen.returncode), or none: the launcher stopped it
};
// The file's text: one "key value" line for each field, with "\" and the end of a line escaped.
std::string encode(const Facts &facts);
Facts decode(const std::string &text);
// Write the whole file: a temporary file beside it, renamed over it. False if it cannot be written; the file before
// stays as it was.
bool write(const fs::path &path, const Facts &facts);
// The start role, before it writes: an "open" or "incomplete" recording whose journal --recover cannot read offers
// no --recover. It becomes "empty" if the journal holds no confirmed pad (no complete header, or no pad; or no file
// while play was still "open": a crash of the launcher at the start), else "unreadable", with the reason in
// journalError (also no file after play said "incomplete": it had confirmed pads).
void settle(Facts &facts);
// The text of the one window for a stop of the game: the play role's paragraphs, then the recording's sentence of
// the settled facts in place of the play role's. reported: a crash report was saved (recordingSentence).
std::string stopWindow(const Facts &facts, bool reported = true);
// The facts of the file, or nothing if there is no file.
std::optional<Facts> read(const fs::path &path);
// The process of this number still runs (or cannot be asked: then it counts as running).
bool processAlive(long long pid);
// The start role, at each start: remove the facts files that earlier starts left in the logs folder (the start role
// removes its own after the run, but not after a crash of its own or a power cut). A file goes only if its name is
// STAMP-PID.stop (YYYYMMDD-HHMMSS-PID.stop), it is a regular file older than one day, and alive(PID) is false.
// Errors are ignored. The paths that were removed.
std::vector<fs::path> removeStale(const fs::path &logs, const std::function<bool(long long)> &alive = processAlive);

// The status of a process as text, short: "signal 11", "exception 0xC0000005" or "status 3".
std::string shortStatus(long long status, bool windows = NATIVE_WINDOWS);
// With the name of the signal or the exception where it has one: "signal 11 (SIGSEGV)",
// "exception 0xC0000005 (access violation)".
std::string statusText(long long status, bool windows = NATIVE_WINDOWS);
// A status that only a crash gives: a fault signal on Linux (SIGSEGV, SIGBUS, SIGABRT, SIGILL, SIGFPE, SIGTRAP,
// SIGSYS), an exception status on Windows (0xC0000000 and above, and a breakpoint). A stop by the player or by
// another program (SIGINT, SIGTERM, SIGKILL; on Windows 0xC000013A, Ctrl+C or a closed console window) is none.
bool crashStatus(long long status, bool windows = NATIVE_WINDOWS);

// What the last lines of the output say about the stop (port/src/platform/host.c and host_win32.c write them).
struct Output {
    std::string lastMessage;             // the last line of the game that starts with "conker: "
    std::string faultAddress;            // "0x..." of the last fault line (segmentation fault, bus error, trap stub)
    std::vector<std::string> backtrace;  // the frames of backtrace_symbols_fd after that line (Linux)
};
Output readOutput(const std::vector<std::string> &lines);

// The contents of a report.
struct Report {
    std::string version;   // the first line of version.txt, or "no version.txt"
    std::string started;   // the start's time, YYYYMMDD-HHMMSS
    std::string system;    // the system line of the start log
    std::string stop;      // the stop's sentence
    std::string exit;      // the exit status as text
    std::optional<Facts> facts;
    std::string startLog;  // the path of the start log
    std::vector<std::string> tail;  // the last lines of the start log, with their time column
};
// The text of the file. outputLines are the same lines without the time column, for readOutput.
std::string text(const Report &report, const std::vector<std::string> &outputLines);

// How to record, after a session that did not because Record sessions is off.
constexpr const char *RECORD_NEXT =
    "To record the next ones, turn on Record sessions on the Game page of the menu.";
// The recording's sentence of the message window, as play's report() writes it. reported: a crash report was saved,
// so the sentence of an unreadable journal can send the player to it.
std::string recordingSentence(const std::optional<Facts> &facts, bool reported = true);

// The result of save(): the file, or the reason that no folder took it.
struct Saved {
    std::optional<fs::path> file;
    std::string error;
};
// Write the report as REPORT_NAME into folder, or into fallback if folder cannot take it. The previous report of
// that folder becomes OLD_NAME. tag makes the name of the file that is written first, before its rename.
Saved save(const fs::path &folder, const fs::path &fallback, const std::string &text, const std::string &tag);

// The last paragraph of the message window: the name and the folder of the report.
std::string windowText(const Saved &saved);

}  // namespace launcher::crash
