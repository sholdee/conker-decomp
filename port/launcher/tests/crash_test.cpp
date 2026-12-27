// The crash report's parts (launcher/crash.h): the status texts, what the game's last lines say, the facts file, and
// the place of the report with its one older copy. start_play.py tests the whole chain with real stops.
#include "launcher/crash.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#ifndef _WIN32
#include <csignal>
#include <execinfo.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace crash = launcher::crash;
namespace fs = std::filesystem;

namespace {

int failures = 0;

void expect(bool ok, const std::string &what) {
    if (!ok) {
        std::fprintf(stderr, "FAIL %s\n", what.c_str());
        failures++;
    }
}

void same(const std::string &got, const std::string &want, const std::string &what) {
    expect(got == want, what + ": got '" + got + "', want '" + want + "'");
}

std::string slurp(const fs::path &path) {
    std::ifstream file(path, std::ios::binary);
    std::ostringstream data;
    data << file.rdbuf();
    return data.str();
}

void statuses() {
    same(crash::shortStatus(-11, false), "signal 11", "short signal");
    same(crash::shortStatus(3221225477LL, true), "exception 0xC0000005", "short exception");
    same(crash::shortStatus(3, true), "status 3", "short Windows status");
    same(crash::shortStatus(1, false), "status 1", "short Linux status");
    same(crash::statusText(3221225477LL, true), "exception 0xC0000005 (access violation)", "access violation");
    same(crash::statusText(0xC00000FDLL, true), "exception 0xC00000FD (stack overflow)", "stack overflow");
    same(crash::statusText(0xC0001234LL, true), "exception 0xC0001234", "an exception without a name");
    same(crash::statusText(3, true), "status 3", "port_fatal on Windows");
    expect(crash::crashStatus(3221225477LL, true), "0xC0000005 is a crash");
    expect(crash::crashStatus(0x80000003LL, true), "a breakpoint is a crash");
    expect(!crash::crashStatus(3, true), "status 3 is not a crash of the launcher");
    expect(!crash::crashStatus(1, true), "status 1 is no crash");
    expect(!crash::crashStatus(0xC000013ALL, true), "0xC000013A (Ctrl+C, a closed console window) is no crash");
    expect(!crash::crashStatus(0, false), "status 0 is no crash");
#ifndef _WIN32
    same(crash::statusText(-11, false), "signal 11 (SIGSEGV)", "SIGSEGV");
    same(crash::statusText(-6, false), "signal 6 (SIGABRT)", "SIGABRT");
    same(crash::statusText(-7, false), "signal 7 (SIGBUS)", "SIGBUS");
    for (int signal : {11, 7, 6, 4, 8, 5, 31}) expect(crash::crashStatus(-signal, false), "a fault signal is a crash");
    for (int signal : {2, 15, 9, 1, 13}) expect(!crash::crashStatus(-signal, false), "a stop signal is no crash");
#endif
}

void output() {
    const crash::Output linux = crash::readOutput({
        "conker: controller 1 ready",
        "conker: segmentation fault at 0x0000DEAD (in RDRAM) (instruction 0x00005555DEADBEEF)",
        "conker-play(+0x1234)[0x5555deadbeef]",
        "Native controller polls=4 nonneutral=0",  // a line of the launcher between the frames
        "conker-play(main+0x42)[0x5555deadc0de]",
        "conker: stale picture memory released",
    });
    same(linux.lastMessage, "conker: stale picture memory released", "the last message");
    same(linux.faultAddress, "0x0000DEAD", "the fault address");
    expect(linux.backtrace.size() == 2 && linux.backtrace[1] == "conker-play(main+0x42)[0x5555deadc0de]",
           "the frames of the backtrace");
    const crash::Output windows = crash::readOutput({
        "conker: segmentation fault (write) at 0x0000000112345678 (instruction 0x00000001400012AB)",
    });
    same(windows.faultAddress, "0x0000000112345678", "a 64-bit fault address");
    expect(windows.backtrace.empty(), "Windows writes no backtrace");
    // The forms of backtrace_symbols_fd that real programs wrote: a program that is not PIE, under
    // the toolchain's glibc and under an older one, and frames with and without a symbol.
    const std::vector<std::string> real = {
        "/opt/game/conker-play[0x40115c]",
        "/opt/game/conker-play() [0x40115c]",
        "/opt/game/conker-play(main+0x42) [0x401200]",
        "/lib/x86_64-linux-gnu/libc.so.6(+0x2a1ca)[0x7f45e91821ca]",
        "/lib/x86_64-linux-gnu/libc.so.6(__libc_start_main+0x8b)[0x7f45e918228b]",
        "/home/a b/Sloprano 64/conker-play[0x403505]",
        "/home/a: b/Sloprano 64/conker-play(main+0x10)[0x403515]",  // ": " in a folder's name
    };
    std::vector<std::string> lines = {"conker: segmentation fault at 0x00000010 (instruction 0x000000000040115C)"};
    lines.insert(lines.end(), real.begin(), real.end());
    lines.push_back("Incomplete native movie: /s/native-partial.jsonl (3 confirmed pads). Replay the confirmed pads "
                    "with --recover /s --out NEW_DIRECTORY");
    lines.push_back("conker: a message of the game [0x10]");
    const crash::Output forms = crash::readOutput(lines);
    expect(forms.backtrace == real, "every real form of a frame, and no other line");
    const crash::Output trap = crash::readOutput({"conker: trap stub (data): gThing at 0x7F000040"});
    same(trap.faultAddress, "0x7F000040", "a data trap stub");
    const crash::Output named = crash::readOutput({"conker: out of memory (64 bytes)", "something else"});
    same(named.lastMessage, "conker: out of memory (64 bytes)", "a stop by name");
    expect(named.faultAddress.empty() && named.backtrace.empty(), "a stop by name has no fault");
    expect(crash::readOutput({}).lastMessage.empty(), "no output");
}

#ifndef _WIN32
// A real backtrace of this program (PIE or not, as it was built), written as host.c writes it: every frame stays.
void realTrace(const fs::path &work) {
    fs::create_directories(work);
    const fs::path file = work / "trace.txt";
    FILE *out = std::fopen(file.c_str(), "w");
    expect(out != nullptr, "the trace file");
    if (!out) return;
    std::fputs("conker: segmentation fault at 0xDEAD0010 (instruction 0x000000000040115C)\n", out);
    std::fflush(out);
    void *frames[32];
    const int count = backtrace(frames, 32);
    backtrace_symbols_fd(frames, count, fileno(out));
    std::fclose(out);
    std::vector<std::string> lines;
    std::ifstream in(file);
    for (std::string line; std::getline(in, line);) lines.push_back(line);
    const crash::Output output = crash::readOutput(lines);
    expect(count >= 3 && output.backtrace.size() == static_cast<std::size_t>(count) &&
               std::equal(output.backtrace.begin(), output.backtrace.end(), lines.begin() + 1),
           "a real backtrace of " + std::to_string(count) + " frames keeps them all, it kept " +
               std::to_string(output.backtrace.size()));
}

// A write of the facts that fails part way (a file size limit) leaves the facts that were there before, never a stop
// that looks whole. In a child process, because the limit stays.
void shortWrite(const fs::path &work) {
    fs::create_directories(work);
    const fs::path path = work / "short.stop";
    crash::Facts before;
    before.session = "/s";
    before.recording = "open";
    expect(crash::write(path, before), "the first facts");
    const pid_t child = fork();
    if (child == 0) {
        std::signal(SIGXFSZ, SIG_IGN);
        struct rlimit limit {};
        getrlimit(RLIMIT_FSIZE, &limit);
        limit.rlim_cur = 200;
        setrlimit(RLIMIT_FSIZE, &limit);
        crash::Facts stop = before;
        stop.stopped = true;
        stop.reason = "The game stopped unexpectedly (signal 11).";
        stop.window = std::string(4000, 'w');
        _exit(crash::write(path, stop) ? 1 : 0);
    }
    int status = 0;
    waitpid(child, &status, 0);
    expect(WIFEXITED(status) && WEXITSTATUS(status) == 0, "the write over the limit fails");
    const std::optional<crash::Facts> after = crash::read(path);
    expect(after && !after->stopped && after->window.empty() && after->session == "/s",
           "a failed write keeps the facts before it");
    std::size_t files = 0;
    for (const auto &entry : fs::directory_iterator(work)) files += entry.path().filename().native().find("short") == 0;
    expect(files == 1, "no temporary file of the facts stays");
}
#endif

// settle(): the recording that the start role describes, from the journal itself.
void settled(const fs::path &work) {
    const fs::path session = work / "session";
    fs::create_directories(session);
    crash::Facts facts;
    facts.session = session.u8string();
    facts.recording = "incomplete";
    facts.recover = "--recover S --out NEW_FOLDER";
    crash::Facts none = facts;
    none.recording = "open";  // the play role ended before it knew more: the journal may not be made yet
    crash::settle(none);
    same(none.recording, "empty", "no journal while play was open: empty");
    crash::Facts gone = facts;  // play had confirmed pads: a journal that is gone cannot be read
    crash::settle(gone);
    same(gone.recording, "unreadable", "no journal after play said incomplete: unreadable");
    std::ofstream(session / "native-partial.jsonl", std::ios::binary) << "{\"identity\":";
    crash::Facts half = facts;
    crash::settle(half);
    same(half.recording, "empty", "half a header: empty");
    same(crash::recordingSentence(half), "Your recording holds no game input yet, so it cannot be recovered.",
         "the empty sentence");
    fs::remove(session / "native-partial.jsonl");
    fs::create_directories(session / "native-partial.jsonl");
    crash::Facts folder = facts;
    crash::settle(folder);
    same(folder.recording, "unreadable", "a folder in the journal's place: unreadable");
    crash::Report report;
    report.facts = folder;
    const std::string described = crash::text(report, {});
    expect(described.find("\n    Its journal cannot be read (") != std::string::npos &&
               described.find("), so it cannot be recovered.\n") != std::string::npos &&
               described.find("--recover") == std::string::npos,
           "the report gives the reason and no --recover: " + described);
    same(crash::recordingSentence(folder),
         "Your recording cannot be read, so it cannot be recovered. The crash report names the reason.",
         "the unreadable sentence");
    same(crash::recordingSentence(folder, false), "Your recording cannot be read, so it cannot be recovered.",
         "the unreadable sentence when no report could be saved");
    crash::Facts saved = facts;
    saved.recording = "saved";
    crash::settle(saved);
    same(saved.recording, "saved", "a saved recording stays saved");
}

void facts() {
    crash::Facts facts;
    facts.session = "C:\\Users\\Ann\\AppData\\Local\\Sloprano64\\play-sessions\\20261221-101010";
    facts.recording = "incomplete";
    facts.recover = "--recover \"C:\\a b\" --out NEW_FOLDER";
    facts.stopped = true;
    facts.reason = "The game stopped unexpectedly (status 3).";
    facts.window = "The game stopped.\n\nYour recording is saved.\r\nback\\slash";
    facts.status = 3221225477LL;
    const crash::Facts back = crash::decode(crash::encode(facts));
    same(back.session, facts.session, "session");
    same(back.recover, facts.recover, "recover");
    same(back.window, facts.window, "window");
    expect(back.stopped && back.status == facts.status, "stopped and status");
    crash::Facts open;
    open.session = "/s";
    const crash::Facts again = crash::decode(crash::encode(open));
    expect(!again.stopped && !again.status, "no stop, no status");

    same(crash::recordingSentence(std::nullopt), "This session has no recording.", "no facts");
    same(crash::recordingSentence(back),
         "Your recording is not complete. To get it back, start the game again with these options:\n" + facts.recover,
         "incomplete");
    crash::Facts saved = facts;
    saved.recording = "saved";
    same(crash::recordingSentence(saved), "Your recording is saved.", "saved");
    crash::Facts off;
    off.recordingOff = true;
    same(crash::recordingSentence(crash::decode(crash::encode(off))),
         std::string("This session has no recording. ") + crash::RECORD_NEXT, "Record sessions is off");
    same(crash::recordingSentence(crash::Facts{}), "This session has no recording.", "no recording, another cause");
}

void places(const fs::path &work) {
    std::error_code ignored;
    fs::remove_all(work, ignored);
    const fs::path package = work / "package", logs = work / "logs";
    fs::create_directories(package);
    fs::create_directories(logs);
    crash::Saved first = crash::save(package, logs, "first\n", "a");
    expect(first.file == package / crash::REPORT_NAME, "the first report beside the package");
    crash::Saved second = crash::save(package, logs, "second\n", "b");
    crash::Saved third = crash::save(package, logs, "third\n", "c");
    expect(third.file == package / crash::REPORT_NAME, "the third report beside the package");
    same(slurp(package / crash::REPORT_NAME), "third\n", "the newest report");
    same(slurp(package / crash::OLD_NAME), "second\n", "exactly one older copy");
    std::size_t files = 0;
    for (const auto &entry : fs::directory_iterator(package)) files += entry.is_regular_file();
    expect(files == 2, "no other file beside the package");
    same(crash::windowText(third),
         std::string("A crash report is saved as sloprano64-crash.txt in this folder:\n") +
             (package / crash::REPORT_NAME).parent_path().u8string(),
         "the window's paragraph");

    // A folder with the report's name, or with the older copy's name: it stays as it is, and the log folder takes the
    // report.
    for (const char *name : {crash::REPORT_NAME, crash::OLD_NAME}) {
        const fs::path taken = work / (std::string("taken-") + name), other = work / (std::string("logs-") + name);
        fs::create_directories(taken / name / "inside");
        fs::create_directories(other);
        crash::Saved moved = crash::save(taken, other, "aside\n", "t");
        expect(moved.file == other / crash::REPORT_NAME, std::string("a folder named ") + name + ": the log folder");
        expect(fs::is_directory(taken / name / "inside"), std::string("the folder named ") + name + " stays");
        std::size_t entries = 0;
        for (auto it = fs::directory_iterator(taken); it != fs::directory_iterator(); ++it) entries++;
        expect(entries == 1, std::string("nothing else beside the folder named ") + name);
    }

    // A folder that does not exist cannot take it: the log folder does.
    crash::Saved missing = crash::save(work / "gone", logs, "fallback\n", "d");
    expect(missing.file == logs / crash::REPORT_NAME, "the log folder takes the report");
    same(slurp(logs / crash::REPORT_NAME), "fallback\n", "the report in the log folder");
    crash::Saved nowhere = crash::save(work / "gone", work / "also-gone", "lost\n", "e");
    expect(!nowhere.file && !nowhere.error.empty(), "no folder: an error");
    expect(crash::windowText(nowhere).rfind("A crash report could not be saved (", 0) == 0, "the error's paragraph");
#ifndef _WIN32
    if (::geteuid() != 0) {
        const fs::path locked = work / "locked";
        fs::create_directories(locked);
        ::chmod(locked.c_str(), 0555);
        crash::Saved readOnly = crash::save(locked, logs, "read-only\n", "f");
        ::chmod(locked.c_str(), 0755);
        expect(readOnly.file == logs / crash::REPORT_NAME, "a read-only folder: the log folder");
        same(slurp(logs / crash::OLD_NAME), "fallback\n", "the log folder keeps its older copy");
        expect(fs::is_empty(locked), "nothing left in the read-only folder");
    }
#endif
    // The facts file.
    crash::Facts facts;
    facts.session = "/x";
    expect(crash::write(work / "facts", facts) && crash::read(work / "facts")->session == "/x", "the facts file");
    expect(!crash::read(work / "no-facts"), "no facts file");
    fs::remove_all(work, ignored);
}

}  // namespace

// The facts files that earlier starts left: only an old STAMP-PID.stop file of a process that is gone goes.
void stale(const fs::path &work) {
    std::error_code ignored;
    fs::remove_all(work, ignored);
    fs::create_directories(work);
    const auto old = fs::file_time_type::clock::now() - std::chrono::hours(25);
    const auto make = [&](const std::string &name, bool aged) {
        std::ofstream(work / name) << "recording none\n";
        if (aged) fs::last_write_time(work / name, old);
    };
    make("20261201-101010-111.stop", true);   // gone, old: removed
    make("20261201-101010-222.stop", true);   // still runs
    make("20261201-101010-333.stop", false);  // new
    make("20261201-101010-111.txt", true);    // a start log
    make("notes-111.stop", true);             // another name
    make("20261201-101010-0111.stop", true);  // not a PID
    fs::create_directory(work / "20261201-101010-444.stop");
    fs::last_write_time(work / "20261201-101010-444.stop", old, ignored);  // a folder: Windows may refuse
    const std::vector<fs::path> removed = crash::removeStale(work, [](long long pid) { return pid == 222; });
    expect(removed.size() == 1 && removed[0].filename() == "20261201-101010-111.stop", "one stale facts file goes");
    std::size_t left = 0;
    for (auto it = fs::directory_iterator(work); it != fs::directory_iterator(); ++it) left++;
    expect(left == 6, "the other files stay");
    expect(crash::removeStale(work / "missing").empty(), "no logs folder");
#ifndef _WIN32
    expect(crash::processAlive(getpid()), "this process runs");
    const pid_t child = fork();
    if (child == 0) _exit(0);
    waitpid(child, nullptr, 0);
    expect(!crash::processAlive(child), "a process that ended is gone");
#endif
}

int main(int argc, char **argv) {
    statuses();
    output();
    facts();
    const fs::path work = argc > 1 ? fs::path(argv[1]) : fs::temp_directory_path() / "crash_test";
    places(work);
    settled(work / "settle");
    stale(work / "stale");
#ifndef _WIN32
    realTrace(work / "trace");
    shortWrite(work / "short");
    std::error_code ignored;
    fs::remove_all(work, ignored);
#endif
    if (failures) {
        std::fprintf(stderr, "crash_test: %d failures\n", failures);
        return 1;
    }
    std::puts("crash_test: all passed");
    return 0;
}
