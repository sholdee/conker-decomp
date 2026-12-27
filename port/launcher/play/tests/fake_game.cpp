// A fake game for the launcher's tests. It speaks the game's side of every channel that play gives it, as
// port/src/platform/cont.c, host.c and port/rt64/inproc.cpp do, and writes what it got into a log. Copies of it stand in for
// conker (N64 mode, PORT_PICTURE) and conker-play (RT64, CONKER_READY_FD) through CONKER_NATIVE and CONKER_PLAY.
//
// FAKEGAME holds its choices, separated by commas:
//     frames=N      free play: N pad requests, then exit. Movie: after N pads the window closes (RT64: "Q" on the
//                   ready channel; N64 mode: the video stream ends, so the presenter ends). Default 30, or
//                   PORT_ORACLE_FRAMES in free play.
//     ready=E       RT64: send "E" and a reason, then exit with status 2 (a failed RT64 start)
//     view=W:H      RT64 with --widescreen: the aspect to report (default 350:216)
//     wrongview=W:H RT64 with --widescreen=W:H: report this aspect in place of the one of the option
//     exit=S        the exit status at the end of play
//     saveevery=K   write a save block every K pads (PORT_LIVE_SAVE_FD)
//     motor=N:B;M:C with PORT_LIVE_PAKS: the motor byte before each pad is B from pad N on, C from pad M on (default
//                   0), as the game sends its Rumble Paks' motors (port/src/platform/cont.c)
//     turns=N:B;M:C with PORT_LIVE_CAMERA_TURNS: the cameras that turn before each pad, as motor= (default 15, all)
//     oldturns=1    a game program that does not know PORT_LIVE_CAMERA_TURNS
//     error=N       RT64: at pad N send "E" and a reason on the ready channel, then hang until stopped
//     die=N         at pad N end at once with the status of exit=
//     crash=N       at pad N write the real game's fault lines to stderr (host.c onFault, host_win32.c onFault), then
//                   end by a real fault, as the game does: a write to address 0 (no core file). On Linux the
//                   backtrace is real: backtrace_symbols_fd, as host.c writes it. The build is not PIE, as a
//                   release build of the game may be, so its frames have the form PROGRAM[0xADDRESS].
//     long=N:BYTES  at pad N write one line of BYTES characters to stderr (a start log that reaches a size limit)
//     pipe=default  Linux: keep the default action of SIGPIPE, as the real game does (the fake game ignores it
//                   otherwise): a write to a closed output pipe then ends the game
//     lastwords=N   at pad N write "conker: fake last words" with no end of line, end the launcher as killlauncher=
//                   does, and end at once: the output's last line has no "\n"
//     hidejournal=N  at pad N the journal of the newest session in CONKER_SESSIONS cannot be read any more: it moves
//                   to native-partial.jsonl.hidden (play goes on writing it there) and a folder takes its name
//     stop=N        at pad N write a named stop to stderr, then end as port_fatal does: abort() on Linux,
//                   TerminateProcess with status 3 on Windows (no core file)
//     killlauncher=N  at pad N end the launcher (the parent) as a crash of its own would: SIGSEGV on Linux, status
//                   0xC0000005 on Windows
//     drift=N       movie: the level of the state before pad N is one more (a replay that differs)
//     mousedrift=N  movie with PORT_LIVE_LOOK: the reported mouse movement before pad N is one count more, and the
//                   camera is as recorded
//     devicedrift=N movie version 6: the recorded device changes given with pad N come back one higher (a replay
//                   whose audio runs another way). In live play with the audio path (PORT_AUDIO_MIXER) the fake's
//                   device changes at pads 1, 4, 7 ... (ordinals 8, 29, 50 ...), and it reports each one with the
//                   next state, as port/src/platform/cont.c does.
//     devicesilent=1  the same changes without the audio path, which the real game never reports (port/src/platform/sp.c)
//     old=1         a game program from before version 6: it never sends device changes
//                   and takes only command 1, also when the launcher asks for version 6
//     mkdir=N:PATH  at pad N make a folder at PATH (the save's .tmp path: the save's later writes fail). If that
//                   fails, a line "mkdir failed: REASON" goes into FAKEGAME_LOG.
//     mkdir2=N:PATH  as mkdir, for a second folder
//     rmdir=N:PATH  at pad N remove the empty folder at PATH, with the same line "rmdir failed: REASON"
//     nap=N:MS      before pad N wait MS milliseconds (the launcher's threads get this time)
//     rest=N:MS     as nap, but before the folders of mkdir= and rmdir= at pad N
//     stalls=N      Linux: from pad N on write one line of 180 bytes for each pad into the recording's stalls.log
//                   (PORT_STALL_FD), as the real game does for each long wait
//     interrupt=N   Linux: at pad N send SIGINT to the launcher (Ctrl+C), then wait 500 ms for it to take it
//     term=N[:MS]   Linux: at pad N send SIGTERM to the launcher (the terminal closes or the desktop session ends),
//                   then wait MS milliseconds (500) for it to take it
//     close=N       Windows: at pad N the console closes for the start role, the launcher and this game, which ends
//     logoff=N      Windows: at pad N the launcher's window gets the messages of a logoff, then wait 500 ms
//     stray=N       Windows: at pad N another program asks the launcher's window to close (WM_CLOSE), then wait 200 ms
//     waits         movie: FAKEGAME_LOG.wait gets one line for each pad, "N MICROSECONDS": how long the game waited
//                   from sending the state before pad N (from 0) to the end of that pad's word. The real game's thread
//                   waits there for the launcher (port/src/platform/cont.c).
//     menu=N:M+M;K:M  RT64: the window's menu sends messages on CONKER_FRONT_FD before pad N (here M and M), and
//                   before pad K. A batch keeps the test free of timing: the launcher reads all of it at that pad.
//                   If the batch ends play after "open" (quit, stop, sigint, or "set =" with no name, an error), the
//                   rest goes after the launcher's "held" is in the log. The word "sigint" (Linux) sends SIGINT to the
//                   launcher at that point.
//     menu-stay=1   RT64: the window's menu stays open until an A press (tests/fake_menu.h)
// The messages that the launcher sends to the window's menu go into FAKEGAME_LOG.menu, one line each. A thread reads
// them, and it answers "back" with "open" and "close", as the window's menu opens and here closes at once (with
// menu-stay=1, as fake_menu.h says).
// On Windows "quit" on PORT_LIVE_QUIT_FD ends the fake game with status 0, as it ends the real game.
// FAKEGAME_LOG.pad gets each controller word that the launcher sends, in hex, one line each. It is there, empty, from the
// start of a game with a controller channel.
// FAKEGAME_LOG names a file that gets one line for each start: the role, the arguments and the PORT_, CONKER_ and SDL_
// variables, with the numbers of channels written as #.
#include "fake_menu.h"

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <chrono>
#include <map>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#include <tlhelp32.h>
#else
#include <csignal>
#include <execinfo.h>
#include <fcntl.h>
#include <sys/resource.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>
extern char **environ;
#endif

namespace {

#ifdef _WIN32
using Handle = HANDLE;
Handle handle_of(const std::string &text) { return reinterpret_cast<HANDLE>(std::strtoull(text.c_str(), nullptr, 10)); }
bool write_all(Handle h, const void *data, std::size_t size) {
    DWORD done = 0;
    return WriteFile(h, data, DWORD(size), &done, nullptr) && done == size;
}
bool read_all(Handle h, void *data, std::size_t size) {
    auto *p = static_cast<char *>(data);
    while (size) {
        DWORD done = 0;
        if (!ReadFile(h, p, DWORD(size), &done, nullptr) || !done) return false;
        p += done;
        size -= done;
    }
    return true;
}
#else
using Handle = int;
Handle handle_of(const std::string &text) { return int(std::strtol(text.c_str(), nullptr, 10)); }
bool write_all(Handle h, const void *data, std::size_t size) {
    auto *p = static_cast<const char *>(data);
    while (size) {
        const ssize_t done = ::write(h, p, size);
        if (done <= 0) return false;
        p += done;
        size -= std::size_t(done);
    }
    return true;
}
bool read_all(Handle h, void *data, std::size_t size) {
    auto *p = static_cast<char *>(data);
    while (size) {
        const ssize_t done = ::read(h, p, size);
        if (done <= 0) return false;
        p += done;
        size -= std::size_t(done);
    }
    return true;
}
#endif

std::string get(const char *name) {
    const char *value = std::getenv(name);
    return value ? value : "";
}

std::map<std::string, std::string> choices() {
    std::map<std::string, std::string> out;
    std::string text = get("FAKEGAME");
    std::size_t start = 0;
    while (start <= text.size() && !text.empty()) {
        std::size_t end = text.find(',', start);
        if (end == std::string::npos) end = text.size();
        const std::string item = text.substr(start, end - start);
        const std::size_t equal = item.find('=');
        if (!item.empty()) out[item.substr(0, equal)] = equal == std::string::npos ? "" : item.substr(equal + 1);
        start = end + 1;
    }
    return out;
}

// The digits of a channel number, as #.
std::string masked(const std::string &value) {
    std::string out;
    for (char c : value) {
        if (c >= '0' && c <= '9') {
            if (out.empty() || out.back() != '#') out += '#';
        } else {
            out += c;
        }
    }
    return out;
}

void log_start(const char *role, int argc, char **argv) {
    const std::string path = get("FAKEGAME_LOG");
    if (path.empty()) return;
    std::vector<std::string> names;
#ifdef _WIN32
    char **env = _environ;
#else
    char **env = environ;
#endif
    for (; *env; ++env) {
        std::string entry = *env;
        const std::string name = entry.substr(0, entry.find('='));
        std::string value = entry.substr(name.size() + 1);
        if (name.rfind("PORT_", 0) && name.rfind("CONKER_", 0) && name.rfind("SDL_", 0)) continue;
        // Only this launcher has texture packs and sharper text. The Python launcher, its twin in
        // compare_play.py, has none. packs_play.py asks for them (packs=1).
        if ((name.rfind("CONKER_TEXTURE_PACK", 0) == 0 || name.rfind("CONKER_SHARP_TEXT", 0) == 0) &&
            get("FAKEGAME").find("packs=1") == std::string::npos) continue;
        if (name.size() > 3 && name.compare(name.size() - 3, 3, "_FD") == 0) value = masked(value);
        if (name == "PORT_LIVE_EEPROM" && value.rfind("/proc/self/fd/", 0) == 0) value = masked(value);
        if (name == "CONKER_SESSIONS" || name == "CONKER_PLAY" || name == "CONKER_NATIVE") value = "<set>";
        names.push_back(name + "=" + value);
    }
    std::sort(names.begin(), names.end());
    std::string line = role;
    for (int i = 1; i < argc; i++) line += std::string(" [") + (i == 1 && std::strcmp(role, "presenter") ? "ROM" : argv[i]) + "]";
    for (const auto &item : names) line += " " + item;
    std::ofstream(path, std::ios::app) << line << "\n";
}

// The launcher closed a channel. A launcher that stops the game right after it (an error) stops it in this wait, so
// the text does not depend on which of the two programs is faster.
void lost(const char *what) {
    std::this_thread::sleep_for(std::chrono::seconds(1));
    std::fprintf(stderr, "fake game: %s\n", what);
}

#ifdef _WIN32
// One message of a message pipe, if one waits.
bool read_message(Handle h, std::string &out) {
    DWORD available = 0;
    if (!PeekNamedPipe(h, nullptr, 0, nullptr, &available, nullptr) || !available) return false;
    char buffer[512];
    DWORD done = 0;
    if (!ReadFile(h, buffer, sizeof buffer, &done, nullptr) && GetLastError() != ERROR_MORE_DATA) return false;
    out.assign(buffer, done);
    return true;
}
#else
bool read_message(Handle h, std::string &out) {
    char buffer[512];
    const ssize_t done = ::recv(h, buffer, sizeof buffer, MSG_DONTWAIT);
    if (done <= 0) return false;
    out.assign(buffer, std::size_t(done));
    return true;
}
#endif

// The thread that writes a channel's messages into a log counts here how often it found the channel empty. Each count
// comes after the lines before it are in the file.
using Empty = std::shared_ptr<std::atomic<unsigned>>;

// Waits until every message that waits now is in the log. A fixed time is not enough: each line opens the file again,
// and on a busy computer 113 lines took more than 200 ms (the end of children.log.menu was missing).
void settle(const Empty &empty, const char *what) {
    const auto limit = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    // The first of the two counts can belong to a look at the channel that started before this call.
    for (const unsigned before = *empty; *empty - before < 2;) {
        if (std::chrono::steady_clock::now() >= limit) {
            const std::string text = std::string("fake game: the ") + what + " log is not complete after 10 s\n";
            std::fputs(text.c_str(), stderr);
            std::ofstream(get("FAKEGAME_LOG"), std::ios::app) << text;  // compare_play.py fails the case
            return;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
}

// The window's menu: a thread writes the messages of the launcher into the log, one line each, and answers "back"
// (a Back press) as the window does: the menu opens, and here it closes at once. The scripted batches go out before
// their pads.
struct Menu {
    bool on = false;
    bool stay = false;  // menu-stay=1
    Handle channel{};
    std::string log;
    std::map<long, std::vector<std::string>> batches;
    std::shared_ptr<std::atomic<int>> logged = std::make_shared<std::atomic<int>>(0);
    std::shared_ptr<std::atomic<int>> held = std::make_shared<std::atomic<int>>(0);
    Empty empty = std::make_shared<std::atomic<unsigned>>(0);
    bool first = true;

    void start() {
        if (!on) return;
        std::thread([channel = channel, log = log, logged = logged, held = held, empty = empty,
                     stay = stay] {
            StayingMenu staying;
            for (;;) {
                std::string message;
                if (!read_message(channel, message)) {
                    if (stay && staying.timed_out()) {
                        std::ofstream(log, std::ios::app) << "timeout\n";
                        write_all(channel, "close", 5);
                    }
                    ++*empty;
                    std::this_thread::sleep_for(std::chrono::milliseconds(2));
                    continue;
                }
                std::ofstream(log, std::ios::app) << message << "\n";
                ++*logged;
                if (message == "held") ++*held;
                if (stay) {
                    const std::string answer = staying.answer(message);
                    if (!answer.empty()) write_all(channel, answer.data(), answer.size());
                } else if (message == "back") {
                    write_all(channel, "open", 4);
                    write_all(channel, "close", 5);
                }
            }
        }).detach();
    }
    void before_pad(long i) {
        if (on && first) {
            // The launcher's first messages (the settings) are in the log before the first pad: an early end of the
            // game (a replay that differs) must not race them.
            first = false;
            for (int wait = 0; wait < 500 && !*logged; wait++) std::this_thread::sleep_for(std::chrono::milliseconds(2));
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
            settle(empty, "menu");
        }
        auto batch = batches.find(i);
        if (!on || batch == batches.end()) return;
        // The thread logs the earlier messages first: a batch can end the game (stop, quit, a bad command).
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
        settle(empty, "menu");
        // The launcher reads the menu only when it waits for the game's next pad, and it answers "open" with "pad"
        // and "held". If the batch ends play after "open" (quit, stop, sigint, "set ="), the messages after "open" go
        // only after "held" is in the log, from another thread (this one goes on to that pad), so that the end does
        // not race the log. Other batches go at once: the launcher then reads them in one go, and a scripted controller
        // gets the same number of reads each time.
        std::vector<std::string> now, later;
        bool opened = false, ends = false;
        for (const auto &message : batch->second) {
            (opened ? later : now).push_back(message);
            opened = opened || message == "open";
            ends = ends || (opened && (message == "quit" || message == "stop" || message == "sigint" ||
                                       message.rfind("set =", 0) == 0));
        }
        if (!ends) {
            now.insert(now.end(), later.begin(), later.end());
            later.clear();
        }
        const int before = *held;
        for (const auto &message : now) send(channel, message);
        if (later.empty()) return;
        std::thread([channel = channel, held = held, before, later] {
            for (int wait = 0; wait < 1500 && *held == before; wait++)
                std::this_thread::sleep_for(std::chrono::milliseconds(2));
            for (const auto &message : later) send(channel, message);
        }).detach();
    }
    // "sigint" (Linux): a Ctrl+C to the launcher at this point of the batch. Any other word goes to the launcher.
    static void send(Handle channel, const std::string &message) {
#ifndef _WIN32
        if (message == "sigint") {
            ::kill(::getppid(), SIGINT);
            return;
        }
#endif
        write_all(channel, message.data(), message.size());
    }
    void drain() {
        // The launcher has time to send its last messages before the game ends, and the thread writes them all.
        if (!on) return;
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
        settle(empty, "menu");
    }
};

Menu menu_of(std::map<std::string, std::string> &c) {
    Menu menu;
    const std::string fd = get("CONKER_FRONT_FD");
    if (fd.empty() || get("CONKER_READY_FD").empty()) return menu;
    menu.on = true;
    menu.stay = c.count("menu-stay") && c["menu-stay"] == "1";
    menu.channel = handle_of(fd);
    menu.log = get("FAKEGAME_LOG") + ".menu";
    if (get("FAKEGAME_LOG").empty()) menu.log.clear();
    const std::string script = c.count("menu") ? c["menu"] : "";
    std::size_t start = 0;
    while (start < script.size()) {
        std::size_t end = script.find(';', start);
        if (end == std::string::npos) end = script.size();
        const std::string group = script.substr(start, end - start);
        const std::size_t colon = group.find(':');
        if (colon != std::string::npos) {
            const long pad = std::atol(group.substr(0, colon).c_str());
            std::size_t from = colon + 1;
            while (from <= group.size()) {
                std::size_t plus = group.find('+', from);
                if (plus == std::string::npos) plus = group.size();
                menu.batches[pad].push_back(group.substr(from, plus - from));
                from = plus + 1;
            }
        }
        start = end + 1;
    }
    if (menu.log.empty()) menu.on = false;
    menu.start();
    return menu;
}

// crash= and stop=: the real game's last words, then its end. No core file and no fault dialog, as the tests that
// crash on purpose and the game's own SetErrorMode.
void quiet_end() {
#ifdef _WIN32
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX);
#else
    struct rlimit none {};
    setrlimit(RLIMIT_CORE, &none);
#endif
}

[[noreturn]] void crash() {
#ifdef _WIN32
    // host_win32.c onFault: the address and the instruction, then the end with the exception's status.
    std::fputs("conker: segmentation fault (write) at 0xDEAD0010 (instruction 0x00000001400012AB)\n", stderr);
#else
    // host.c onFault: the address and the instruction, then backtrace_symbols_fd.
    std::fputs("conker: segmentation fault at 0xDEAD0010 (instruction 0x00005555DEADBEEF)\n", stderr);
    std::fflush(stderr);
    void *frames[32];
    backtrace_symbols_fd(frames, backtrace(frames, 32), 2);
#endif
    std::fflush(stderr);
    quiet_end();
    static volatile std::uintptr_t nowhere = 0;
    *reinterpret_cast<volatile int *>(nowhere) = 1;
    std::abort();
}

[[noreturn]] void named_stop() {
    std::fputs("conker: fake stop: the fake game stops by name\n", stderr);
    std::fflush(stderr);
    quiet_end();
#ifdef _WIN32
    TerminateProcess(GetCurrentProcess(), 3);  // host_win32.c terminate()
#endif
    std::abort();
}

#ifdef _WIN32
DWORD parent_of(DWORD process) {
    DWORD parent = 0;
    HANDLE all = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    PROCESSENTRY32W entry{};
    entry.dwSize = sizeof entry;
    for (BOOL more = Process32FirstW(all, &entry); more; more = Process32NextW(all, &entry))
        if (entry.th32ProcessID == process) parent = entry.th32ParentProcessID;
    CloseHandle(all);
    return parent;
}

// close=: Windows starts CtrlRoutine in a new thread of the process, and that calls the process's handlers.
void close_console(DWORD process) {
    HANDLE target = OpenProcess(PROCESS_ALL_ACCESS, FALSE, process);
    if (!target) return;
    const auto routine = GetProcAddress(GetModuleHandleW(L"kernelbase.dll"), "CtrlRoutine");
    const HANDLE thread = CreateRemoteThread(
        target, nullptr, 0, reinterpret_cast<LPTHREAD_START_ROUTINE>(reinterpret_cast<void *>(routine)),
        reinterpret_cast<void *>(static_cast<std::uintptr_t>(CTRL_CLOSE_EVENT)), 0, nullptr);
    if (thread) CloseHandle(thread);
    CloseHandle(target);
}

// logoff=: the messages of a logoff to the session's window (launcher/session_signals.h) of the process. stray=: only a
// WM_CLOSE to it.
void to_window(DWORD process, bool logoff) {
    for (HWND window = nullptr; (window = FindWindowExW(nullptr, window, L"Sloprano64Session", nullptr));) {
        DWORD owner = 0;
        GetWindowThreadProcessId(window, &owner);
        if (owner != process) continue;
        if (!logoff) {
            PostMessageW(window, WM_CLOSE, 0, 0);
            return;
        }
        DWORD_PTR agreed = 0;
        if (SendMessageTimeoutW(window, WM_QUERYENDSESSION, 0, ENDSESSION_LOGOFF, SMTO_NORMAL, 5000, &agreed) && agreed)
            SendNotifyMessageW(window, WM_ENDSESSION, TRUE, ENDSESSION_LOGOFF);
        return;
    }
    std::fputs("fake game: the launcher has no session window\n", stderr);
}
#endif

// N64 mode with FAKEPRESENTER_MENU: the presenter sends its messages when it starts, and the launcher reads them at the
// game's next pad request. The presenter and the game start at the same time, so a presenter that started later let the
// game play some pads first, or all of them (mix-n64-bad: 32 pads on one side and none on the other). So the first pad
// request comes after the messages.
void wait_for_presenter() {
    const std::string script = get("FAKEPRESENTER_MENU"), log = get("FAKEGAME_LOG");
    if (script.empty() || script == "stay" || log.empty()) return;
    for (int i = 0; i < 10000 && !std::filesystem::exists(log + ".sent"); i++)
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
}

// The complete lines in the journal of the newest session, or -1 without a journal. hidejournal= puts a folder there.
long journal_lines() {
    namespace fs = std::filesystem;
    std::error_code error;
    fs::path newest;
    for (const auto &entry : fs::directory_iterator(fs::u8path(get("CONKER_SESSIONS")), error))
        if (entry.is_directory() && (newest.empty() || entry.path().filename() > newest.filename()))
            newest = entry.path();
    const fs::path journal = newest / "native-partial.jsonl";
    std::ifstream in(journal, std::ios::binary);
    if (newest.empty() || !in || !fs::is_regular_file(journal, error)) return -1;
    return long(std::count(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>(), '\n'));
}

// killlauncher=: the launcher ends as by a fault of its own, before the request for pad i.
void kill_launcher(long i) {
    // A crash of the launcher loses the journal's rows that still wait (at most JOURNAL_QUEUE_ROWS, launcher/movie.h).
    // This game sends its pads much faster than a real frame, so it first waits for the journal's thread, as real play
    // does: the header and the rows of the confirmed pads are then in the file, as the tests of the report expect.
    // Before the first pad the file is empty.
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    const long want = i ? i + 1 : 0;
    const auto limit = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    for (long lines; (lines = journal_lines()) >= 0 && lines < want;) {
        if (std::chrono::steady_clock::now() >= limit) {
            std::fprintf(stderr, "fake game: the journal has %ld of %ld lines after 10 s\n", lines, want);
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
#ifdef _WIN32
    if (HANDLE launcher = OpenProcess(PROCESS_TERMINATE, FALSE, parent_of(GetCurrentProcessId()))) {
        TerminateProcess(launcher, 0xC0000005);
        CloseHandle(launcher);
    }
#else
    ::kill(::getppid(), SIGSEGV);
#endif
    std::this_thread::sleep_for(std::chrono::milliseconds(500));
}

struct State {
    std::int32_t level, spawn, frontend, cutscene;
    float x, y, z;
};

}  // namespace

int main(int argc, char **argv) {
    auto c = choices();
#ifndef _WIN32
    if (!c.count("pipe") || c["pipe"] != "default") std::signal(SIGPIPE, SIG_IGN);
#endif
    const std::string ready_fd = get("CONKER_READY_FD");
    const bool rt64 = !ready_fd.empty();
    const std::string pad_fd = get("PORT_LIVE_PAD_FD");
    const bool movie = !get("PORT_LIVE_MOVIE").empty();
    // The logs of the reads open before the launcher hears anything from this program. It can end the game as soon as it
    // has the ready byte or the view (a recording with another view). A log that opens later than that is there in one
    // run and missing in the next.
    // Each controller word that the launcher sends goes into FAKEGAME_LOG.pad, one line each, so that the comparison
    // sees the channel's bytes.
    const auto open_log = [&](const char *name, bool wanted) -> std::FILE * {
        const std::string log = get("FAKEGAME_LOG");
        return wanted && !pad_fd.empty() && !log.empty() ? std::fopen((log + name).c_str(), "ab") : nullptr;
    };
    std::FILE *pad_log = open_log(".pad", true);
    std::FILE *wait_log = open_log(".wait", movie && c.count("waits"));
    std::FILE *look_log = open_log(".look", !get("PORT_LIVE_LOOK").empty());
    log_start(rt64 ? "rt64" : "n64", argc, argv);
    const int status = c.count("exit") ? std::atoi(c["exit"].c_str()) : 0;
    Handle ready{};
    if (rt64) {
        ready = handle_of(ready_fd);
        if (c.count("ready") && c["ready"] == "E") {
            const char reason[] = "Efake: no Vulkan device";
            write_all(ready, reason, sizeof reason - 1);
            return 2;
        }
        write_all(ready, "1", 1);
        for (int i = 2; i < argc; i++) {
            if (std::strncmp(argv[i], "--widescreen", 12)) continue;
            int w = 350, h = 216;
            const std::string view = c.count("wrongview") ? c["wrongview"]
                                     : argv[i][12] == '=' ? argv[i] + 13 : c.count("view") ? c["view"] : "";
            if (!view.empty()) std::sscanf(view.c_str(), "%d:%d", &w, &h);
            const std::int32_t words[2] = {w, h};
            write_all(ready, words, sizeof words);
        }
    }
    if (pad_fd.empty()) return status;
    const Handle pad = handle_of(pad_fd);
    long frames = c.count("frames") ? std::atol(c["frames"].c_str()) : 30;
    if (!movie && !get("PORT_ORACLE_FRAMES").empty()) frames = std::atol(get("PORT_ORACLE_FRAMES").c_str());
    const long saveevery = c.count("saveevery") ? std::atol(c["saveevery"].c_str()) : 0;
    const long error_at = c.count("error") ? std::atol(c["error"].c_str()) : -1;
    const long die_at = c.count("die") ? std::atol(c["die"].c_str()) : -1;
    const long crash_at = c.count("crash") ? std::atol(c["crash"].c_str()) : -1;
    const long stop_at = c.count("stop") ? std::atol(c["stop"].c_str()) : -1;
    const long kill_at = c.count("killlauncher") ? std::atol(c["killlauncher"].c_str()) : -1;
    const std::string long_choice = c.count("long") ? c["long"] : "";
    const long long_at = long_choice.empty() ? -1 : std::atol(long_choice.c_str());
    const std::size_t long_bytes =
        long_choice.find(':') == std::string::npos ? 0 : std::strtoul(long_choice.c_str() + long_choice.find(':') + 1,
                                                                      nullptr, 10);
    const long drift = c.count("drift") ? std::atol(c["drift"].c_str()) : -1;
    const long devicedrift = c.count("devicedrift") ? std::atol(c["devicedrift"].c_str()) : -1;
    const bool device = movie && std::atol(get("PORT_LIVE_MOVIE_VERSION").c_str()) >= 6 && !c.count("old");
    const bool device_live = device && (get("PORT_AUDIO_MIXER") == "1" || c.count("devicesilent"));
    std::vector<std::uint32_t> changes;
    long stalls_from = c.count("stalls") ? std::atol(c["stalls"].c_str()) : -1;
    const long interrupt_at = c.count("interrupt") ? std::atol(c["interrupt"].c_str()) : -1;
    const std::string term_choice = c.count("term") ? c["term"] : "-1";
    const long term_at = std::atol(term_choice.c_str());
#ifdef _WIN32
    const long close_at = c.count("close") ? std::atol(c["close"].c_str()) : -1;
    const long logoff_at = c.count("logoff") ? std::atol(c["logoff"].c_str()) : -1;
    const long stray_at = c.count("stray") ? std::atol(c["stray"].c_str()) : -1;
#endif
    // The motor byte and the cameras that turn from each pad on: (pad, byte), in order.
    std::vector<std::pair<long, int>> motor_steps, turn_steps;
    const bool oldturns = c.count("oldturns") != 0;
    for (const auto &[name, steps] : {std::pair("motor", &motor_steps), std::pair("turns", &turn_steps)}) {
        if (!c.count(name)) continue;
        const std::string list = c[name];
        for (std::size_t at = 0; at < list.size();) {
            const std::size_t end = std::min(list.find(';', at), list.size());
            const std::string step = list.substr(at, end - at);
            const std::size_t colon = step.find(':');
            steps->emplace_back(std::atol(step.substr(0, colon).c_str()),
                                int(std::strtol(step.substr(colon + 1).c_str(), nullptr, 0)));
            at = end + 1;
        }
    }
    // mkdir=N:PATH: at pad N make a folder at PATH. With the save's .tmp path, every later write of the save fails.
    std::vector<std::pair<long, std::string>> mkdirs;
    for (const char *name : {"mkdir", "mkdir2"})
        if (const std::string choice = c.count(name) ? c[name] : ""; !choice.empty())
            mkdirs.emplace_back(std::atol(choice.c_str()), choice.substr(choice.find(':') + 1));
    // rmdir=N:PATH, for a full disk that gets free space again (tests/disk_full.py).
    const std::string rmdir_choice = c.count("rmdir") ? c["rmdir"] : "";
    const long rmdir_at = rmdir_choice.empty() ? -1 : std::atol(rmdir_choice.c_str());
    const std::string nap_choice = c.count("nap") ? c["nap"] : "";
    const long nap_at = nap_choice.empty() ? -1 : std::atol(nap_choice.c_str());
    const std::string rest_choice = c.count("rest") ? c["rest"] : "";
    const long rest_at = rest_choice.empty() ? -1 : std::atol(rest_choice.c_str());
    const long hide_at = c.count("hidejournal") ? std::atol(c["hidejournal"].c_str()) : -1;
    const long lastwords_at = c.count("lastwords") ? std::atol(c["lastwords"].c_str()) : -1;

#ifdef _WIN32
    // The quit channel of the real game (host_win32.c waitForQuit): "quit" ends the game with status 0.
    const std::string quit_fd = get("PORT_LIVE_QUIT_FD");
    if (!quit_fd.empty())
        std::thread([quit = handle_of(quit_fd)] {
            char command[4];
            if (read_all(quit, command, sizeof command) && !std::memcmp(command, "quit", 4))
                TerminateProcess(GetCurrentProcess(), 0);
        }).detach();
#endif

    std::vector<unsigned char> eeprom(2048, 0xFF);
    const std::string eeprom_path = get("PORT_LIVE_EEPROM");
    if (!eeprom_path.empty()) {
        std::ifstream file(eeprom_path, std::ios::binary);
        file.read(reinterpret_cast<char *>(eeprom.data()), 2048);
        if (file.gcount() != 2048) {
            std::fprintf(stderr, "fake game: invalid 2,048-byte EEPROM image\n");
            return 3;
        }
    }
    const std::string video_fd = get("PORT_LIVE_VIDEO_FD");
    bool video_open = !video_fd.empty();
    const Handle video = video_open ? handle_of(video_fd) : Handle{};
    const std::string save_fd = get("PORT_LIVE_SAVE_FD");

    std::uint32_t word = 0;
    // PORT_LIVE_PADS (a movie of version 7): four words in each read, port 1's first (port/src/platform/cont.c).
    const int ports = get("PORT_LIVE_PADS").empty() ? 1 : 4;
    std::uint32_t words[4] = {};
#ifndef _WIN32
    // The title "Recording" of the game's window: FAKEGAME_LOG.title gets the read at which the launcher ends it.
    pollfd title{rt64 && !get("CONKER_RECORDING_FD").empty() ? handle_of(get("CONKER_RECORDING_FD")) : -1, POLLIN, 0};
#endif
    // PORT_LIVE_LOOK (the modern controls, port/src/play/play_look.c): 32 bytes after the words of each read, and in a
    // movie 28 bytes before the motors and the state of each read: the mouse movement that the read before used, and the
    // camera. The window of the fake game moves the mouse by 10 more counts right and 1 more up at each read.
    const bool looks = !get("PORT_LIVE_LOOK").empty();
    std::int16_t look_record[16] = {}, look_mouse[2] = {};
    const long mouse_drift = c.count("mousedrift") ? std::atol(c["mousedrift"].c_str()) : -1;
    Menu menu = menu_of(c);
    // The volume channel of the shadow mix (ordinary play only): each message goes into FAKEGAME_LOG.mix, one line each.
    const std::string mix_fd = get("PORT_LIVE_MIX_FD");
    if (!mix_fd.empty() && !get("FAKEGAME_LOG").empty()) {
        // At the end the thread has time for the last messages, on every way out of main.
        static const Empty empty = std::make_shared<std::atomic<unsigned>>(0);
        std::atexit([] {
            std::this_thread::sleep_for(std::chrono::milliseconds(200));
            settle(empty, "volume");
        });
        std::thread([channel = handle_of(mix_fd), log = get("FAKEGAME_LOG") + ".mix", count = empty] {
            for (;;) {
                std::string message;
                if (!read_message(channel, message)) {
                    ++*count;
                    std::this_thread::sleep_for(std::chrono::milliseconds(2));
                    continue;
                }
                std::ofstream(log, std::ios::app) << message << "\n";
            }
        }).detach();
    }
    if (!rt64) wait_for_presenter();
    auto sent = std::chrono::steady_clock::now();
    for (long i = 0;; i++) {
        menu.before_pad(i);
#ifndef _WIN32
        if (title.fd >= 0 && ::poll(&title, 1, 0) > 0) {
            std::ofstream(get("FAKEGAME_LOG") + ".title") << i << "\n";
            title.fd = -1;
        }
#endif
        if (!movie && i >= frames) break;
        if (movie && i == frames) {
            // The player closes the window.
            if (rt64) {
                write_all(ready, "Q", 1);
            } else if (video_open) {
#ifdef _WIN32
                CloseHandle(video);
#else
                ::close(video);
#endif
                video_open = false;
            }
            // Time for the launcher to see the close before the next state, as a person is slower than a frame.
            // Without it the number of pads in the movie would depend on the speed of the launcher.
            std::this_thread::sleep_for(std::chrono::milliseconds(500));
        }
        if (i == hide_at) {
            namespace fs = std::filesystem;
            std::error_code error;
            fs::path newest;
            for (const auto &entry : fs::directory_iterator(fs::u8path(get("CONKER_SESSIONS")), error))
                if (entry.is_directory() && (newest.empty() || entry.path().filename() > newest.filename()))
                    newest = entry.path();
            const fs::path journal = newest / "native-partial.jsonl";
            fs::rename(journal, newest / "native-partial.jsonl.hidden", error);
            if (!error) fs::create_directory(journal, error);
            if ((newest.empty() || error) && !get("FAKEGAME_LOG").empty())
                std::ofstream(get("FAKEGAME_LOG"), std::ios::app) << "hidejournal failed: " << error.message() << "\n";
        }
        if (i == rest_at)
            std::this_thread::sleep_for(
                std::chrono::milliseconds(std::atol(rest_choice.c_str() + rest_choice.find(':') + 1)));
        for (const auto &[at, path] : mkdirs) {
            if (i != at) continue;
            // Never by an exception: a folder that cannot be made goes into FAKEGAME_LOG, and compare_play.py fails
            // the case, which would then test nothing.
            std::error_code error;
            std::filesystem::create_directory(std::filesystem::u8path(path), error);
            if (error && !get("FAKEGAME_LOG").empty())
                std::ofstream(get("FAKEGAME_LOG"), std::ios::app) << "mkdir failed: " << error.message() << "\n";
        }
        if (i == rmdir_at) {
            std::error_code error;
            std::filesystem::remove(std::filesystem::u8path(rmdir_choice.substr(rmdir_choice.find(':') + 1)), error);
            if (error && !get("FAKEGAME_LOG").empty())
                std::ofstream(get("FAKEGAME_LOG"), std::ios::app) << "rmdir failed: " << error.message() << "\n";
        }
        if (i == nap_at)
            std::this_thread::sleep_for(
                std::chrono::milliseconds(std::atol(nap_choice.c_str() + nap_choice.find(':') + 1)));
#ifndef _WIN32
        if (stalls_from >= 0 && i >= stalls_from && !get("PORT_STALL_FD").empty()) {
            const std::string line = std::string(179, 's') + "\n";
            if (::write(std::atoi(get("PORT_STALL_FD").c_str()), line.data(), line.size()) < 0) stalls_from = -1;
        }
        if (i == interrupt_at) {
            ::kill(::getppid(), SIGINT);
            std::this_thread::sleep_for(std::chrono::milliseconds(500));
        }
        if (i == term_at) {
            // The time of this file is the time of the signal (disk_full.py).
            if (!get("FAKEGAME_LOG").empty()) std::ofstream(get("FAKEGAME_LOG") + ".term") << "term\n";
            ::kill(::getppid(), SIGTERM);
            const auto wait = term_choice.find(':');
            std::this_thread::sleep_for(std::chrono::milliseconds(
                wait == std::string::npos ? 500 : std::atol(term_choice.c_str() + wait + 1)));
        }
#else
        (void)interrupt_at;
        (void)stalls_from;
        (void)term_at;
        if (i == close_at) {
            const DWORD launcher = parent_of(GetCurrentProcessId());
            close_console(parent_of(launcher));
            close_console(launcher);
            TerminateProcess(GetCurrentProcess(), 0xC000013A);  // the default handler's end
        }
        if (i == logoff_at) {
            to_window(parent_of(GetCurrentProcessId()), true);
            Sleep(500);
        }
        if (i == stray_at) {
            to_window(parent_of(GetCurrentProcessId()), false);
            Sleep(200);
        }
#endif
        if (i == long_at) {
            const std::string line = "fake game: " + std::string(long_bytes, 'x') + "\n";
            std::fwrite(line.data(), 1, line.size(), stderr);
            std::fflush(stderr);
        }
        if (menu.on && (i == lastwords_at || i == crash_at || i == stop_at)) settle(menu.empty, "menu");
        if (i == lastwords_at) {
            std::fputs("conker: fake last words", stderr);
            std::fflush(stderr);
            kill_launcher(i);
            std::_Exit(0);
        }
        if (i == crash_at) crash();
        if (i == stop_at) named_stop();
        if (i == kill_at) kill_launcher(i);
        if (i == die_at) {  // a crash: the channels close without a word
            menu.drain();
            return status;
        }
        if (rt64 && i == error_at) {
            const char reason[] = "Efake: the graphics card stopped";
            write_all(ready, reason, sizeof reason - 1);
            for (;;) std::this_thread::sleep_for(std::chrono::seconds(1));
        }
        if (video_open) {
            unsigned char picture[64];
            std::memset(picture, int(i & 0xff), sizeof picture);
            if (!write_all(video, picture, sizeof picture)) video_open = false;
        }
        if (saveevery && i % saveevery == saveevery - 1 && !save_fd.empty()) {
            unsigned char message[9];
            message[0] = static_cast<unsigned char>(i / saveevery % 256);
            for (int k = 0; k < 8; k++) message[1 + k] = static_cast<unsigned char>(i + k);
            std::memcpy(&eeprom[std::size_t(message[0]) * 8], message + 1, 8);
            if (!write_all(handle_of(save_fd), message, 9)) {
                lost("the launcher does not take the save");
                return 3;
            }
        }
        unsigned char request = 1;
        if (looks && movie) {
            char report[28];
            const float view[6] = {float(i) * .5f, 100, look_mouse[0] * .1f, 0, 0, look_mouse[1] * .25f};
            const std::int16_t moved[2] = {std::int16_t(look_mouse[0] + (i == mouse_drift)), look_mouse[1]};
            std::memcpy(report, moved, 4);
            std::memcpy(report + 4, view, 24);
            if (!write_all(pad, report, sizeof report)) {
                lost("movie look disconnected");
                return 3;
            }
        }
        if (!get("PORT_LIVE_CAMERA_TURNS").empty() && !oldturns) {
            unsigned char turns = 0xCF;
            for (const auto &[from, value] : turn_steps)
                if (from <= i) turns = static_cast<unsigned char>(0xC0 | value);
            if (!write_all(pad, &turns, 1)) {
                lost("live controller disconnected");
                return 3;
            }
        }
        if (!get("PORT_LIVE_PAKS").empty()) {
            unsigned char motors = 0;
            for (const auto &[from, value] : motor_steps)
                if (from <= i) motors = static_cast<unsigned char>(value);
            if (!write_all(pad, &motors, 1)) {
                lost("live controller disconnected");
                return 3;
            }
        }
        if (movie) {
            const auto b = static_cast<std::int8_t>(word >> 8 & 0xff), y = static_cast<std::int8_t>(word & 0xff);
            // Values inside native_movie.check_state's limits: level 0 to 68, frontend 0 to 11, cutscene 0 to 2.
            const State state{std::int32_t((i / 7 + (i == drift)) % 69), std::int32_t(i % 3),
                              std::int32_t((word >> 24) % 12),
                              std::int32_t(i % 5 == 0), float(i) * 0.1f, float(b) / 3.0f,
                              float(y) * -1e-5f + float(i)};
            sent = std::chrono::steady_clock::now();
            std::string message(reinterpret_cast<const char *>(&state), sizeof state);
            if (device) {
                const std::uint16_t count = std::uint16_t(changes.size());
                message.append(reinterpret_cast<const char *>(&count), 2);
                message.append(reinterpret_cast<const char *>(changes.data()), 4 * changes.size());
            }
            if (!write_all(pad, message.data(), message.size()) || !read_all(pad, &request, 1)) {
                lost("movie state disconnected");
                return 3;
            }
            if (request == 0) {
                write_all(pad, eeprom.data(), eeprom.size());
                menu.drain();
                return status;
            }
            if (request == 3 && device) {
                std::uint16_t count = 0;
                if (!read_all(pad, &count, 2)) {
                    lost("movie device changes disconnected");
                    return 3;
                }
                changes.assign(count, 0);
                if (count && !read_all(pad, changes.data(), 4 * std::size_t(count))) {
                    lost("movie device changes disconnected");
                    return 3;
                }
                if (i == devicedrift)
                    for (auto &ordinal : changes) ordinal++;
            } else if (request == 1) {
                changes.clear();
                if (device_live && i % 3 == 1) changes.push_back(std::uint32_t(7 * i + 1));
            } else {
                lost("invalid movie command");
                return 3;
            }
        } else if (!write_all(pad, &request, 1)) {
            lost("live controller disconnected");
            return 3;
        }
        if (!read_all(pad, words, std::size_t(4 * ports))) {
            lost("live controller disconnected");
            return 3;
        }
        word = words[0];
        if (looks) {
            if (!read_all(pad, look_record, sizeof look_record)) {
                lost("live look disconnected");
                return 3;
            }
            // The last two halves: 1 takes the window's own movement, else the record has it.
            look_mouse[0] = look_record[15] ? std::int16_t(10 * i) : look_record[8];
            look_mouse[1] = look_record[15] ? std::int16_t(-i) : look_record[9];
            if (look_log) {
                for (const unsigned char *b = reinterpret_cast<const unsigned char *>(look_record), *e = b + 32; b < e; b++)
                    std::fprintf(look_log, "%02x", *b);
                std::fputc('\n', look_log);
                std::fflush(look_log);
            }
        }
        if (wait_log) {
            const auto waited = std::chrono::steady_clock::now() - sent;
            std::fprintf(wait_log, "%ld %lld\n", i,
                         static_cast<long long>(std::chrono::duration_cast<std::chrono::microseconds>(waited).count()));
            std::fflush(wait_log);
        }
        if (pad_log) {
            std::fprintf(pad_log, "%08x", unsigned(word));
            for (int p = 1; p < ports; p++) std::fprintf(pad_log, " %08x", unsigned(words[p]));
            std::fputc('\n', pad_log);
            std::fflush(pad_log);
        }
    }
    menu.drain();
    return status;
}
