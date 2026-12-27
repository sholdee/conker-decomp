// Tests of the process layer (launcher/proc.h) with the fake child proc_fake (its path is the first argument):
// start, the channels and their kinds, stop, the timeouts, a crash, the handle and descriptor leaks, the RT64
// handshake and window, the movie's starting image, the cleanup after a crash of the launcher, and Ctrl+C.
// Expected texts of Python's own functions were taken from CPython 3.12 (list2cmdline, the "replace" decoder,
// str(OSError)).
#include "launcher/proc.h"

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <set>
#include <sstream>
#include <thread>

#ifdef _WIN32
#include <windows.h>
#else
#include <csignal>
#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <pthread.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace proc = launcher::proc;
using proc::Channel;
using proc::ChannelKind;
using proc::Child;
using proc::StartOptions;

namespace {

std::string fake;
int failures = 0;
std::string current;

#define CHECK(condition)                                                                                       \
    do {                                                                                                       \
        if (!(condition)) {                                                                                    \
            std::fprintf(stderr, "FAIL %s:%d [%s] %s\n", __FILE__, __LINE__, current.c_str(), #condition);     \
            failures++;                                                                                        \
        }                                                                                                      \
    } while (0)

#define CHECK_EQ(got, want)                                                                                    \
    do {                                                                                                       \
        auto got_ = (got);                                                                                     \
        auto want_ = (want);                                                                                   \
        if (!(got_ == want_)) {                                                                                \
            std::ostringstream text;                                                                           \
            text << "got [" << got_ << "] want [" << want_ << "]";                                             \
            std::fprintf(stderr, "FAIL %s:%d [%s] %s: %s\n", __FILE__, __LINE__, current.c_str(), #got,        \
                         text.str().c_str());                                                                  \
            failures++;                                                                                        \
        }                                                                                                      \
    } while (0)

proc::Graces quick() {
    proc::Graces graces;
    graces.stopWait = 0.5;
    graces.killWait = 5;
    graces.ready = 1.0;
    graces.error = 0.5;
    return graces;
}

StartOptions options(std::vector<std::string> words) {
    StartOptions start;
    start.command = {fake};
    start.command.insert(start.command.end(), words.begin(), words.end());
    return start;
}

std::string readLine(Channel &channel) {
    std::string line;
    channel.setTimeout(30);
    for (;;) {
        std::string c = channel.recv(1);
        if (c.empty() || c == "\n") return line;
        if (c != "\r") line += c;
    }
}

std::string output(std::vector<std::string> words) {
    proc::RunResult result = proc::run(options(std::move(words)), 60);
    std::string out = result.out;
    out.erase(std::remove(out.begin(), out.end(), '\r'), out.end());
    return out;
}

std::string errorOf(const std::function<void()> &action) {
    try {
        action();
    } catch (const std::exception &error) {
        return error.what();
    }
    return "<no error>";
}

proc::Status terminated() {
#ifdef _WIN32
    return 1;  // TerminateProcess(handle, 1)
#else
    return -15;
#endif
}

proc::Status killed() {
#ifdef _WIN32
    return 1;
#else
    return -9;
#endif
}

// The launcher's own open descriptors or handles.
long ownHandles() {
#ifdef _WIN32
    DWORD count = 0;
    GetProcessHandleCount(GetCurrentProcess(), &count);
    return static_cast<long>(count);
#else
    long count = 0;
    DIR *dir = opendir("/proc/self/fd");
    while (dirent *entry = readdir(dir))
        if (entry->d_name[0] != '.') count++;
    closedir(dir);
    return count - 1;
#endif
}

bool processGone(long long pid, double seconds) {
#ifdef _WIN32
    HANDLE process = OpenProcess(SYNCHRONIZE, FALSE, static_cast<DWORD>(pid));
    if (!process) return true;
    bool gone = WaitForSingleObject(process, static_cast<DWORD>(seconds * 1000)) == WAIT_OBJECT_0;
    CloseHandle(process);
    return gone;
#else
    double end = proc::monotonic() + seconds;
    do {
        std::ifstream stat("/proc/" + std::to_string(pid) + "/stat");
        std::string text;
        if (!std::getline(stat, text)) return true;
        std::size_t close = text.rfind(')');
        if (close != std::string::npos && close + 2 < text.size() && text[close + 2] == 'Z') return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    } while (proc::monotonic() < end);
    return false;
#endif
}

// --- The cases ---

void pythonValues() {
    const proc::Graces &graces = proc::defaultGraces();
    CHECK_EQ(graces.movieClose, 5.0);
    CHECK_EQ(graces.gameEnd, 5.0);
    CHECK_EQ(graces.error, 5.0);
    CHECK_EQ(graces.presenterEnd, 30.0);
    CHECK_EQ(graces.stopWait, 5.0);
    CHECK_EQ(graces.killWait, 5.0);
    CHECK_EQ(graces.ready, 30.0);
    CHECK_EQ(graces.reason, 1.0);
    CHECK_EQ(graces.helper, 5.0);
    CHECK_EQ(graces.audioEnd, 2.0);
    CHECK_EQ(graces.poll, 0.25);
    CHECK_EQ(proc::AUDIO_MESSAGE, std::size_t(0x40004));
    CHECK_EQ(proc::MAX_REASON, std::size_t(511));

    CHECK_EQ(proc::list2cmdline({"a b", "c"}), std::string("\"a b\" c"));
    CHECK_EQ(proc::list2cmdline({""}), std::string("\"\""));
    CHECK_EQ(proc::list2cmdline({"a\\\\b"}), std::string("a\\\\b"));
    CHECK_EQ(proc::list2cmdline({"a\"b"}), std::string("a\\\"b"));
    CHECK_EQ(proc::list2cmdline({"a\\\"b"}), std::string("a\\\\\\\"b"));
    // Each backslash directly before a quote doubles, and one more is for the quote.
    CHECK_EQ(proc::list2cmdline({R"(a\\"b)"}), std::string(R"(a\\\\\"b)"));
    CHECK_EQ(proc::list2cmdline({R"(a\\\"b)"}), std::string(R"(a\\\\\\\"b)"));
    CHECK_EQ(proc::list2cmdline({R"(a b\\)"}), std::string(R"("a b\\\\")"));
    // A line break separates no arguments, so it needs no quotes.
    CHECK_EQ(proc::list2cmdline({"a\nb", "c\r\nd"}), std::string("a\nb c\r\nd"));
    CHECK_EQ(proc::list2cmdline({"a b\n"}), std::string("\"a b\n\""));
    CHECK_EQ(proc::list2cmdline({"c:\\dir with space\\"}), std::string("\"c:\\dir with space\\\\\""));
    CHECK_EQ(proc::list2cmdline({"tab\there"}), std::string("\"tab\there\""));
    CHECK_EQ(proc::list2cmdline({"x", "", "y"}), std::string("x \"\" y"));
    CHECK_EQ(proc::list2cmdline({"\\\\server\\share\\"}), std::string("\\\\server\\share\\"));
    CHECK_EQ(proc::list2cmdline({"J\xC3\xB6rg \xE6\x97\xA5\xE6\x9C\xAC"}),
             std::string("\"J\xC3\xB6rg \xE6\x97\xA5\xE6\x9C\xAC\""));

    const std::string r = "\xEF\xBF\xBD";
    CHECK_EQ(proc::decodeReplace("ab\xFF" "c"), "ab" + r + "c");
    CHECK_EQ(proc::decodeReplace("\xE2\x82x"), r + "x");
    CHECK_EQ(proc::decodeReplace("\xF0\x9F\x98"), r);
    CHECK_EQ(proc::decodeReplace("\xED\xA0\x80"), r + r + r);
    CHECK_EQ(proc::decodeReplace("\xC0\xAF"), r + r);
    CHECK_EQ(proc::decodeReplace("\xF4\x90\x80\x80"), r + r + r + r);
    CHECK_EQ(proc::decodeReplace("ok \xE2\x82\xAC"), std::string("ok \xE2\x82\xAC"));
    CHECK_EQ(proc::decodeReplace("\xE0\x80\x80z"), r + r + r + "z");
    CHECK_EQ(proc::decodeReplace("\xF0\x9F\x98\x80!"), std::string("\xF0\x9F\x98\x80!"));

#ifndef _WIN32
    CHECK_EQ(proc::osErrorText(2, "/nonexistent/x"), std::string("[Errno 2] No such file or directory: '/nonexistent/x'"));
    CHECK_EQ(proc::osErrorText(2, "it's"), std::string("[Errno 2] No such file or directory: \"it's\""));
    CHECK_EQ(proc::gameStatus(-15, true), proc::Status(0));
    CHECK_EQ(proc::gameStatus(-15, false), proc::Status(-15));
    CHECK(proc::successful(-13));
#else
    CHECK_EQ(proc::gameStatus(1, true), proc::Status(1));
    CHECK(!proc::successful(-13));
#endif
    CHECK(proc::successful(0));
    CHECK(!proc::successful(1));
}

void startAndStatus() {
    CHECK_EQ(Child::start(options({"exit", "0"})).wait(30), proc::Status(0));
    CHECK_EQ(Child::start(options({"exit", "3"})).wait(30), proc::Status(3));
    StartOptions missing = options({});
    missing.command[0] = fake + "-missing";
    std::string error = errorOf([&] { Child::start(missing); });
#ifdef _WIN32
    CHECK(error.rfind("[WinError 2] ", 0) == 0);
#else
    CHECK_EQ(error, "[Errno 2] No such file or directory: '" + missing.command[0] + "'");
#endif
    std::vector<std::string> words = {"plain", "with space", "", "quote\"in", "back\\slash\\", "end\\",
                                      "J\xC3\xB6rg \xE6\x97\xA5\xE6\x9C\xAC", "tab\tx", "trail "};
    std::vector<std::string> command = {"args"};
    command.insert(command.end(), words.begin(), words.end());
    std::string want;
    for (const std::string &word : words) want += "[" + word + "]\n";
    CHECK_EQ(output(command), want);
}

bool sdlWasSet = false;  // before prepareEnvironment

void environment() {
    proc::Environment env = proc::Environment::current();
    env.set("PORT_LIVE_PAD_FD", "5");
    env.set("PORT_NP3", "1");
    env.set("CONKER_READY_FD", "6");
    env.set("CONKER_FRONT_FD", "7");
    env.set("CONKER_RECORDING_FD", "8");
    env.set("CONKER_PLAY_MODE", "Replay");
    env.set("NP3_KEEP", "yes");
    proc::Environment base = proc::baseEnvironment(env);
    CHECK(!base.contains("PORT_NP3"));
    CHECK(base.contains("NP3_KEEP"));
    StartOptions start = options({"env", "PORT_LIVE_PAD_FD", "PORT_NP3", "CONKER_READY_FD", "CONKER_FRONT_FD",
                                  "CONKER_RECORDING_FD", "CONKER_PLAY_MODE", "NP3_KEEP",
                                  "SDL_JOYSTICK_ALLOW_BACKGROUND_EVENTS"});
    start.env = base;
    proc::RunResult result = proc::run(start, 60);
    std::string out = result.out;
    out.erase(std::remove(out.begin(), out.end(), '\r'), out.end());
    // prepareEnvironment sets the SDL variable only where it was unset, so a value from outside stays.
    std::optional<std::string> sdl = env.get("SDL_JOYSTICK_ALLOW_BACKGROUND_EVENTS");
    CHECK(sdl.has_value());
    if (!sdlWasSet) CHECK_EQ(sdl.value_or(""), std::string("1"));
    CHECK_EQ(out, std::string("PORT_LIVE_PAD_FD unset\nPORT_NP3 unset\nCONKER_READY_FD unset\nCONKER_FRONT_FD unset\n"
                              "CONKER_RECORDING_FD unset\nCONKER_PLAY_MODE=Replay\nNP3_KEEP=yes\n"
                              "SDL_JOYSTICK_ALLOW_BACKGROUND_EVENTS=") +
                      sdl.value_or("") + "\n");
#ifdef _WIN32
    env.set("np3_lower", "x");
    bool upper = false;
    for (const auto &entry : env.entries()) upper = upper || entry.first == "NP3_LOWER";
    CHECK(upper);  // os.environ keeps upper case names on Windows
    CHECK_EQ(env.get("Np3_Lower").value_or(""), std::string("x"));
#endif
}

void channels() {
    // Stream: the pad channel. 200,000 bytes through the child and back.
    {
        proc::ChannelPair pad = proc::socketPair();
        StartOptions start = options({"echo", "PORT_LIVE_PAD_FD"});
        start.env.set("PORT_LIVE_PAD_FD", pad.b.number());
        start.inherit = {pad.b.native()};
        Child child = Child::start(start);
        pad.b.close();
        std::string sent;
        for (int i = 0; i < 200000; i++) sent += char('a' + i % 26);
        pad.a.setTimeout(30);
        std::thread writer([&] { CHECK(pad.a.sendAll(sent)); });
        std::string back;
        while (back.size() < sent.size()) {
            std::string part = pad.a.recv(65536);
            if (part.empty()) break;
            back += part;
        }
        writer.join();
        CHECK(back == sent);
        pad.a.close();
        CHECK_EQ(child.wait(30), proc::Status(0));
    }
    // Messages: the menu channel keeps each message whole.
    {
        proc::ChannelPair menu = proc::socketPair(ChannelKind::Messages);
        StartOptions start = options({"echo", "CONKER_FRONT_FD"});
        start.env.set("CONKER_FRONT_FD", menu.b.number());
        start.inherit = {menu.b.native()};
        Child child = Child::start(start);
        menu.b.close();
        std::vector<std::string> messages = {"open", "set video.fullscreen=false", "volume 80"};
        for (const std::string &message : messages) CHECK(menu.a.sendAll(message));
        menu.a.setTimeout(30);
        for (const std::string &message : messages) CHECK_EQ(menu.a.recv(65536), message);
        menu.a.close();
        CHECK_EQ(child.wait(30), proc::Status(0));
    }
    // The kinds, as the game and the presenter check them.
    for (auto [kind, name] : {std::pair{ChannelKind::Stream, "stream"}, std::pair{ChannelKind::Messages, "messages"},
                              std::pair{ChannelKind::Audio, "audio"}}) {
        proc::ChannelPair pair = proc::socketPair(kind);
        StartOptions start = options({"info", "NP3_FD", name});
        start.env.set("NP3_FD", pair.b.number());
        start.inherit = {pair.b.native()};
        proc::RunResult result = proc::run(start, 60);
        std::string line = result.out.substr(0, result.out.find_first_of("\r\n"));
#ifdef _WIN32
        if (kind == ChannelKind::Stream) CHECK(line.rfind("type=stream", 0) == 0);
        if (kind == ChannelKind::Messages) CHECK(line.rfind("type=messages", 0) == 0);
        if (kind == ChannelKind::Audio) {
            CHECK(line.rfind("type=messages", 0) == 0);
            CHECK(line.find("audio=whole") != std::string::npos);
            pair.a.setTimeout(5);
            CHECK_EQ(pair.a.recv(proc::AUDIO_MESSAGE).size(), proc::AUDIO_MESSAGE);
        }
#else
        if (kind == ChannelKind::Stream) CHECK(line.rfind("type=stream", 0) == 0);
        if (kind == ChannelKind::Messages) CHECK(line.rfind("type=messages", 0) == 0);
        if (kind == ChannelKind::Audio) CHECK_EQ(line, std::string("type=messages sndbuf=32768"));  // the kernel doubles it
#endif
        CHECK_EQ(result.status, proc::Status(0));
    }
    // A timeout and the end of a channel.
    {
        proc::ChannelPair pair = proc::socketPair();
        pair.a.setTimeout(0.2);
        double start = proc::monotonic();
        CHECK_EQ(errorOf([&] { pair.a.recv(1); }), std::string(proc::ChannelTimeout().what()));
        CHECK(proc::monotonic() - start >= 0.19);
        pair.b.close();
        CHECK_EQ(pair.a.recv(1), std::string());
        CHECK(!pair.a.sendAll("x"));
    }
    // A timeout of 0 is setblocking(False), as front_control.py sets on the menu and audio channels: a send to a full
    // channel fails at once with Python's text, and the channel still works after it.
    for (ChannelKind kind : {ChannelKind::Stream, ChannelKind::Messages}) {
        proc::ChannelPair pair = proc::socketPair(kind);
        pair.a.setTimeout(0);
        std::string error;
        int sent = 0;
        double start = proc::monotonic();
        while (sent < 100000 && error.empty()) {
            error = errorOf([&] { pair.a.sendAll(std::string(1000, 'f')); });
            if (error == "<no error>") {
                error.clear();
                sent++;
            }
        }
        CHECK(proc::monotonic() - start < 5);
#ifdef _WIN32
        CHECK_EQ(error, std::string("short pipe write"));
#else
        CHECK_EQ(error, std::string("[Errno 11] Resource temporarily unavailable"));
#endif
        CHECK(sent > 0);
        pair.b.setTimeout(5);
        CHECK(!pair.b.recv(1000).empty());
        pair.a.setTimeout(std::nullopt);
        pair.b.close();
        CHECK(!pair.a.sendAll("x"));
    }
    // Sends that do not wait, in both directions: several messages while the other end reads nothing, as at the start
    // of the menu. Real Windows refuses some pipe calls while a message is unread, and Wine does not. Each message
    // arrives whole, and a full channel has room again after one read.
    for (bool back : {false, true}) {
        proc::ChannelPair pair = proc::socketPair(ChannelKind::Messages);
        proc::Channel &writer = back ? pair.b : pair.a, &reader = back ? pair.a : pair.b;
        writer.setTimeout(0);
        reader.setTimeout(5);
        const auto send = [&](const std::string &message) { return errorOf([&] { CHECK(writer.sendAll(message)); }); };
        const std::vector<std::string> messages = {"set video.fullscreen=false", "pad 0", "held"};
        for (const std::string &message : messages) CHECK_EQ(send(message), std::string("<no error>"));
        CHECK(reader.sendAll("open"));  // the other end can send too while these are unread
        CHECK_EQ(writer.recv(256), std::string("open"));
        for (const std::string &message : messages) CHECK_EQ(reader.recv(256), message);
        const std::string large(1000, 'f');
        int sent = 0;
        while (sent < 100000 && send(large) == "<no error>") sent++;
        CHECK(sent > 1 && sent < 100000);
        CHECK_EQ(reader.recv(large.size()), large);
        CHECK_EQ(send(large), std::string("<no error>"));
    }
    // One send larger than the room in the channel does not wait either. Linux sends what fits, then fails.
    // Windows sends nothing.
    {
        proc::ChannelPair pair = proc::socketPair();
        pair.a.setTimeout(0);
        double start = proc::monotonic();
#ifdef _WIN32
        CHECK_EQ(errorOf([&] { pair.a.sendAll(std::string(1 << 22, 'g')); }), std::string("short pipe write"));
#else
        CHECK_EQ(errorOf([&] { pair.a.sendAll(std::string(1 << 22, 'g')); }),
                 std::string("[Errno 11] Resource temporarily unavailable"));
        // With a timeout, Python's socket sendall waits for room until the deadline (a Windows pipe waits as long as
        // it needs, as oschannel's _Pipe.sendall does).
        pair.a.setTimeout(0.3);
        double timed = proc::monotonic();
        CHECK_EQ(errorOf([&] { pair.a.sendAll(std::string(1 << 22, 'h')); }), std::string(proc::ChannelTimeout().what()));
        CHECK(proc::monotonic() - timed >= 0.29);
#endif
        CHECK(proc::monotonic() - start < 5);
    }
}

void stdinAndVideo() {
    StartOptions start = options({"stdin"});
    start.stdinMode = StartOptions::Stdin::Pipe;
    start.captureStdout = true;
    Child child = Child::start(start);
    CHECK(child.stdinWriter().sendAll(std::string(200000, 'v')));
    child.stdinWriter().close();
    CHECK_EQ(readLine(child.stdoutReader()), std::string("stdin=200000"));
    CHECK_EQ(child.wait(30), proc::Status(0));

    std::optional<proc::ChannelPair> video = proc::videoPipe(true);
    CHECK(video.has_value());
    if (!video) return;
    StartOptions presenter = options({"stdin"});
    presenter.stdinMode = StartOptions::Stdin::Handle;
    presenter.stdinHandle = video->a.native();
    presenter.captureStdout = true;
    Child reader = Child::start(presenter);
    CHECK(video->b.sendAll(std::string(300000, 'p')));
    video->b.close();
    CHECK_EQ(readLine(reader.stdoutReader()), std::string("stdin=300000"));
    CHECK_EQ(reader.wait(30), proc::Status(0));
#ifndef _WIN32
    CHECK(!proc::videoPipe(false).has_value());  // free play on Linux: the presenter's stdin pipe
    // A send timeout on a pipe: a stalled reader cannot hold the launcher past it.
    {
        std::optional<proc::ChannelPair> stalled = proc::videoPipe(true);
        stalled->b.setTimeout(0.05);
        double start = proc::monotonic();
        CHECK_EQ(errorOf([&] { stalled->b.sendAll(std::string(4 << 20, 'v')); }), std::string(proc::ChannelTimeout().what()));
        double took = proc::monotonic() - start;
        CHECK(took >= 0.04 && took < 2);
        stalled->b.setTimeout(0);
        CHECK_EQ(errorOf([&] { stalled->b.sendAll(std::string(4 << 20, 'w')); }),
                 std::string("[Errno 11] Resource temporarily unavailable"));
        CHECK(!(fcntl(stalled->b.native(), F_GETFL) & O_NONBLOCK));  // the pipe blocks again after the call
    }
#endif
    // run() closes a piped stdin at once, as communicate() without input does.
    {
        StartOptions start = options({"stdin"});
        start.stdinMode = StartOptions::Stdin::Pipe;
        proc::RunResult result = proc::run(start, 20);
        std::string out = result.out;
        out.erase(std::remove(out.begin(), out.end(), '\r'), out.end());
        CHECK_EQ(out, std::string("stdin=0\n"));
    }
}

void stopping() {
    proc::Graces graces = quick();
    // terminate
    {
        Child child = Child::start(options({"sleep", "60"}));
        double start = proc::monotonic();
        CHECK(proc::stop(&child, nullptr, graces));
        CHECK(proc::monotonic() - start < 4);
        CHECK_EQ(child.returncode().value_or(-1000), terminated());
    }
    // the quit channel of Windows free play
    {
        proc::ChannelPair quit = proc::socketPair();
        StartOptions start = options({"quit", "PORT_LIVE_QUIT_FD"});
        start.env.set("PORT_LIVE_QUIT_FD", quit.b.number());
        start.inherit = {quit.b.native()};
        start.captureStdout = true;
        Child child = Child::start(start);
        quit.b.close();
        CHECK_EQ(readLine(child.stdoutReader()), std::string("ready"));
        CHECK(proc::stop(&child, &quit.a, graces));
        CHECK_EQ(child.returncode().value_or(-1000), proc::Status(0));
    }
    // a quit channel that nobody reads: wait, then kill
    {
        proc::ChannelPair quit = proc::socketPair();
        quit.b.close();
        Child child = Child::start(options({"sleep", "60"}));
        double start = proc::monotonic();
        CHECK(proc::stop(&child, &quit.a, graces));
        CHECK(proc::monotonic() - start >= 0.45);
        CHECK_EQ(child.returncode().value_or(-1000), killed());
    }
    // a child that has ended
    {
        Child child = Child::start(options({"exit", "4"}));
        child.wait(30);
        CHECK(proc::stop(&child, nullptr, graces));
        CHECK(proc::stop(nullptr));
        CHECK_EQ(child.returncode().value_or(-1000), proc::Status(4));
    }
#ifndef _WIN32
    // a child that ignores SIGTERM is killed after the grace
    {
        StartOptions start = options({"ignoreterm", "60"});
        start.captureStdout = true;
        Child child = Child::start(start);
        CHECK_EQ(readLine(child.stdoutReader()), std::string("ready"));
        double begin = proc::monotonic();
        CHECK(proc::stop(&child, nullptr, graces));
        CHECK(proc::monotonic() - begin >= 0.45);
        CHECK_EQ(child.returncode().value_or(-1000), proc::Status(-9));
    }
#endif
}

void timeouts() {
    Child child = Child::start(options({"sleep", "60"}));
    double start = proc::monotonic();
    CHECK(!child.poll().has_value());
    bool expired = false;
    try {
        child.wait(0.3);
    } catch (const proc::TimeoutExpired &) {
        expired = true;
    }
    CHECK(expired);
    double took = proc::monotonic() - start;
    CHECK(took >= 0.29 && took < 3);
    CHECK(proc::stop(&child));

    start = proc::monotonic();
    std::string error = errorOf([] { proc::run(options({"sleep", "60"}), 0.3); });
    CHECK(error.find("timed out") != std::string::npos);
    CHECK(proc::monotonic() - start < 5);
}

void crashes() {
    proc::Status status = Child::start(options({"crash"})).wait(60);
#ifdef _WIN32
    CHECK_EQ(status, proc::Status(0xC0000005));
#else
    CHECK_EQ(status, proc::Status(-11));
#endif
    CHECK(!proc::successful(status));
#ifndef _WIN32
    // The launcher ignores SIGPIPE; the child gets the default back and ends with it, which play counts as success.
    proc::ChannelPair pair = proc::socketPair();
    StartOptions start = options({"sigpipe", "NP3_FD"});
    start.env.set("NP3_FD", pair.b.number());
    start.inherit = {pair.b.native()};
    Child child = Child::start(start);
    pair.b.close();
    pair.a.close();
    status = child.wait(30);
    CHECK_EQ(status, proc::Status(-13));
    CHECK(proc::successful(status));
#endif
}

void leaks() {
    // An inheritable channel that is not in the list must not reach the child: the parent sees the end of the pipe
    // while the child still runs.
    {
#ifdef _WIN32
        SECURITY_ATTRIBUTES inherit{sizeof(inherit), nullptr, TRUE};
        HANDLE readEnd, writeEnd;
        CHECK(CreatePipe(&readEnd, &writeEnd, &inherit, 0));
        Channel reader(readEnd), writer(writeEnd);
#else
        int fds[2];
        CHECK(pipe(fds) == 0);  // without close-on-exec
        Channel reader(fds[0]), writer(fds[1]);
#endif
        proc::ChannelPair passed = proc::socketPair();
        StartOptions start = options({"sleep", "3"});
        start.inherit = {passed.b.native()};
        Child child = Child::start(start);
        writer.close();
        CHECK(reader.readable(2.0));
        CHECK_EQ(reader.recv(1), std::string());
        CHECK(!child.poll().has_value());
        proc::stop(&child);
    }
#ifndef _WIN32
    // Only the standard streams and the passed fds stay open in the child.
    {
        proc::ChannelPair pair = proc::socketPair();
        StartOptions start = options({"fds"});
        start.inherit = {pair.b.native()};
        std::set<int> want = {1, pair.b.native()};  // run() captures stdout; stdin and stderr are the test's
        for (int fd : {0, 2})
            if (fcntl(fd, F_GETFD) >= 0) want.insert(fd);
        proc::RunResult result = proc::run(start, 60);
        std::set<int> got;
        std::istringstream words(result.out);
        int fd;
        while (words >> fd) got.insert(fd);
        CHECK(got == want);
        if (got != want) std::fprintf(stderr, "child fds: %s\n", result.out.c_str());
    }
#endif
    // The launcher keeps no handle of a finished start.
    long before = ownHandles();
    for (int i = 0; i < 20; i++) {
        proc::ChannelPair pad = proc::socketPair();
        proc::ChannelPair menu = proc::socketPair(ChannelKind::Messages);
        proc::ChannelPair audio = proc::socketPair(ChannelKind::Audio);
        StartOptions start = options({"echo", "PORT_LIVE_PAD_FD"});
        start.env.set("PORT_LIVE_PAD_FD", pad.b.number());
        start.inherit = {pad.b.native(), menu.b.native(), audio.b.native()};
        start.stdinMode = StartOptions::Stdin::Pipe;
        Child child = Child::start(start);
        pad.b.close();
        CHECK(pad.a.sendAll("\x01", 1));
        pad.a.setTimeout(30);
        CHECK_EQ(pad.a.recv(1), std::string("\x01"));
        CHECK(proc::stop(&child));
        proc::run(options({"exit", "0"}), 60);
        std::optional<proc::ChannelPair> video = proc::videoPipe(true);
    }
    long after = ownHandles();
    CHECK_EQ(after, before);
#ifndef _WIN32
    // With stdin and stderr closed, a socket pair gets descriptors 0 and 2. The child keeps a passed 2, as pass_fds
    // does, and only a passed descriptor: a was not passed.
    {
        int savedIn = fcntl(0, F_DUPFD_CLOEXEC, 10), savedErr = fcntl(2, F_DUPFD_CLOEXEC, 10);
        ::close(0);
        ::close(2);
        proc::ChannelPair pad = proc::socketPair();
        int a = pad.a.native(), b = pad.b.native();
        std::optional<Child> child;
        std::string error;
        try {
            StartOptions start = options({"echo", "PORT_LIVE_PAD_FD"});
            start.env.set("PORT_LIVE_PAD_FD", pad.b.number());
            start.inherit = {pad.b.native()};
            child = Child::start(start);
        } catch (const std::exception &failure) {
            error = failure.what();
        }
        // Move a above 2, and give the test its stdin and stderr back.
        Channel launcherEnd(fcntl(a, F_DUPFD_CLOEXEC, 10), false, true);
        pad.a.close();
        pad.b.close();
        dup2(savedIn, 0);
        dup2(savedErr, 2);
        ::close(savedIn);
        ::close(savedErr);
        CHECK_EQ(error, std::string());
        CHECK_EQ(a, 0);
        CHECK_EQ(b, 2);
        if (child) {
            CHECK(launcherEnd.sendAll("low"));
            launcherEnd.setTimeout(30);
            CHECK_EQ(launcherEnd.recv(3), std::string("low"));
            launcherEnd.close();
            CHECK_EQ(child->wait(30), proc::Status(0));
        }
    }
#endif
}

void readyHandshake() {
    proc::Graces graces = quick();
    {
        proc::ChannelPair ready = proc::socketPair();
        Child game = proc::startVulkan(options({"ready", "one"}), ready, graces);
        CHECK(!ready.b.valid());  // the child's end is closed in the launcher
        CHECK(!game.poll().has_value());
        CHECK(proc::stop(&game, nullptr, graces));
    }
    {
        proc::ChannelPair ready = proc::socketPair();
        CHECK_EQ(errorOf([&] { proc::startVulkan(options({"ready", "error", "no Vulkan device"}), ready, graces); }),
                 std::string("no Vulkan device"));
    }
    {
        proc::ChannelPair ready = proc::socketPair();
        CHECK_EQ(errorOf([&] { proc::startVulkan(options({"ready", "close"}), ready, graces); }),
                 std::string("the Vulkan presenter closed before it was ready"));
    }
    {
        proc::ChannelPair ready = proc::socketPair();
        double start = proc::monotonic();
        CHECK_EQ(errorOf([&] { proc::startVulkan(options({"ready", "silent"}), ready, graces); }),
                 std::string(proc::ChannelTimeout().what()));
        CHECK(proc::monotonic() - start < 5);
    }
    {
        proc::ChannelPair ready = proc::socketPair();
        Child game = proc::startVulkan(options({"ready", "view", "16", "9"}), ready, graces);
        auto view = proc::readView(ready.a, game, graces);
        CHECK_EQ(view.first, 16);
        CHECK_EQ(view.second, 9);
        CHECK(proc::stop(&game, nullptr, graces));
    }
    {
        proc::ChannelPair ready = proc::socketPair();
        Child game = proc::startVulkan(options({"ready", "one"}), ready, graces);
        ready.a.setTimeout(0.3);
        CHECK_EQ(errorOf([&] { proc::readView(ready.a, game, graces); }), std::string(proc::ChannelTimeout().what()));
        CHECK(game.poll().has_value());  // failed_start stopped it
    }
}

void playWindow() {
    proc::Graces graces = quick();
    {
        proc::ChannelPair ready = proc::socketPair();
        Child game = proc::startVulkan(options({"ready", "closewindow"}), ready, graces);
        proc::PlayWindow window(game, ready.a, graces);
        std::optional<proc::Status> status;
        double end = proc::monotonic() + 10;
        while (!(status = window.poll()) && proc::monotonic() < end)
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
        CHECK_EQ(status.value_or(-1000), proc::Status(0));
        CHECK(window.closed());
        CHECK(!game.poll().has_value());
        CHECK(proc::stop(&game, nullptr, graces));
    }
    {
        proc::ChannelPair ready = proc::socketPair();
        Child game = proc::startVulkan(options({"ready", "errorstay", "the device was lost"}), ready, graces);
        proc::PlayWindow window(game, ready.a, graces);
        std::string error;
        double end = proc::monotonic() + 10;
        try {
            while (!window.poll() && proc::monotonic() < end)
                std::this_thread::sleep_for(std::chrono::milliseconds(20));
        } catch (const proc::GameEnded &ended) {
            error = ended.what();
        }
        CHECK_EQ(error, std::string("the game reported an error but did not end"));
        CHECK_EQ(window.reason(), std::string("the device was lost"));
        CHECK(!window.closed());
        CHECK(proc::stop(&game, nullptr, graces));
    }
}

void startingImage() {
    std::string seed(2048, '\0');
    for (std::size_t i = 0; i < seed.size(); i++) seed[i] = char(i * 7 + 3);
    unsigned sum = 0;
    for (unsigned char c : seed) sum = sum * 31 + c;
    std::string directory = (std::filesystem::current_path() / "np3-image").string();
#ifdef _WIN32
    std::filesystem::create_directories(directory);
    {
        std::ofstream file(directory + "\\start.eep", std::ios::binary);
        file.write(seed.data(), static_cast<std::streamsize>(seed.size()));
    }
#endif
    std::vector<proc::Native> handles;
    proc::StartingImage image = proc::startingImage(directory, seed, handles);
    StartOptions start = options({"image"});
    start.env.set("PORT_LIVE_EEPROM", image.path);
    start.inherit = handles;
    start.captureStdout = true;
    proc::RunResult result = proc::run(start, 60);
    std::string line = result.out.substr(0, result.out.find_first_of("\r\n"));
    CHECK_EQ(line, "size=2048 sum=" + std::to_string(sum) + " write=refused");
#ifdef _WIN32
    image.keep.close();
    std::vector<proc::Native> none;
    std::string other = seed;
    other[5] ^= 1;
    CHECK_EQ(errorOf([&] { proc::startingImage(directory, other, none); }),
             std::string("start.eep differs from the native movie"));
    std::filesystem::remove_all(directory);
#else
    CHECK(image.path.rfind("/proc/self/fd/", 0) == 0);
    CHECK_EQ(handles.size(), std::size_t(1));
#endif
}

void groups() {
#ifndef _WIN32
    StartOptions start = options({"group"});
    proc::applyGroup(start, true);
    proc::RunResult own = proc::run(start, 60);
    long pgrp = 0, pid = 0;
    std::sscanf(own.out.c_str(), "pgrp=%ld pid=%ld", &pgrp, &pid);
    CHECK(pgrp == pid && pid > 0);
    start = options({"group"});
    proc::applyGroup(start, false);
    proc::RunResult shared = proc::run(start, 60);
    std::sscanf(shared.out.c_str(), "pgrp=%ld pid=%ld", &pgrp, &pid);
    CHECK_EQ(pgrp, static_cast<long>(getpgrp()));
#endif
}

void inheritedStderr() {
    // The grandchild writes to the stderr that it inherits from the child, which the test captures.
    StartOptions start = options({"spawn-stderr", fake, "np3 hello"});
    start.captureStderr = true;
    proc::RunResult result = proc::run(start, 60);
    CHECK_EQ(result.status, proc::Status(0));
    CHECK(result.err.find("np3 hello") != std::string::npos);
}

void launcherCrash() {
    // The fake launcher starts a child and crashes. Linux: the child sees the end of its pad channel and ends.
    // Windows: the Job object ends the child, which waits 60 s otherwise.
    StartOptions start = options({"orphan", fake});
    start.captureStdout = true;
    Child launcher = Child::start(start);
    std::string line = readLine(launcher.stdoutReader());
    long long pid = 0;
    std::sscanf(line.c_str(), "child=%lld", &pid);
    CHECK(pid > 0);
    proc::Status status = launcher.wait(60);
    CHECK(!proc::successful(status));
    CHECK(pid > 0 && processGone(pid, 10));
}

void interrupts() {
    {
        proc::Interrupts recording(true);
        CHECK(!proc::Interrupts::stopRequested());
#ifndef _WIN32
        raise(SIGINT);
#else
        proc::Interrupts::deliver();
#endif
        CHECK(proc::Interrupts::stopRequested());
        CHECK(!proc::Interrupts::interrupted());
        proc::Interrupts::deliver();
        CHECK(proc::Interrupts::interrupted());
        CHECK_EQ(errorOf([] { proc::Interrupts::check(); }), std::string("interrupted"));
        CHECK_EQ(errorOf([] { proc::Interrupts::check(); }), std::string("<no error>"));  // once
    }
    {
        // Nested on one thread (play: main's handler, then the recording's): a second Ctrl+C that no wait took
        // inside stays pending for the outer owner, as KeyboardInterrupt goes on in Python.
        proc::Interrupts outer(false);
        {
            proc::Interrupts recording(true);
            proc::Interrupts::deliver();
            proc::Interrupts::deliver();
            CHECK(proc::Interrupts::interrupted());
        }
        CHECK(!proc::Interrupts::stopRequested());
        CHECK(proc::Interrupts::interrupted());
        CHECK_EQ(errorOf([] { proc::Interrupts::check(); }), std::string("interrupted"));
        {
            // A taken Ctrl+C does not come back after the inner handler ends.
            proc::Interrupts recording(true);
            proc::Interrupts::deliver();
            proc::Interrupts::deliver();
            CHECK_EQ(errorOf([] { proc::Interrupts::check(); }), std::string("interrupted"));
        }
        CHECK(!proc::Interrupts::interrupted());
        // The outer handler is back: a Ctrl+C interrupts at once.
        proc::Interrupts::deliver();
        CHECK(proc::Interrupts::interrupted());
        CHECK_EQ(errorOf([] { proc::Interrupts::check(); }), std::string("interrupted"));
        // A Ctrl+C that is pending when the inner one starts (play: during the ROM check, before the recording's
        // handler) is not lost: the inner check() throws once, and the outer has nothing left after it.
        proc::Interrupts::deliver();
        {
            proc::Interrupts recording(true);
            CHECK(proc::Interrupts::interrupted());
            CHECK_EQ(errorOf([] { proc::Interrupts::check(); }), std::string("interrupted"));
        }
        CHECK(!proc::Interrupts::interrupted());
        // Not taken inside: it stays pending for the outer owner.
        proc::Interrupts::deliver();
        { proc::Interrupts recording(true); }
        CHECK_EQ(errorOf([] { proc::Interrupts::check(); }), std::string("interrupted"));
        CHECK(!proc::Interrupts::interrupted());
    }
    {
        proc::Interrupts plain(false);
        Child child = Child::start(options({"sleep", "60"}));
        std::thread press([] {
            std::this_thread::sleep_for(std::chrono::milliseconds(300));
            proc::Interrupts::deliver();
        });
        double start = proc::monotonic();
        CHECK_EQ(errorOf([&] { child.wait(); }), std::string("interrupted"));
        CHECK(proc::monotonic() - start < 3);
        press.join();
        CHECK(!proc::Interrupts::stopRequested());
        CHECK(proc::stop(&child));  // the stop after Ctrl+C
    }
    {
        proc::Interrupts plain(false);  // a new run starts with clear flags
        CHECK(!proc::Interrupts::interrupted());
    }
    // A timed wait sees a pending Ctrl+C before it returns: the second Ctrl+C of a recording, delivered on another
    // thread, ends the wait for pad input at once, not after the timeout and not never.
    {
        proc::Interrupts recording(true);
        proc::Interrupts::deliver();  // the stop request
        proc::Interrupts::deliver();  // the interrupt
        proc::ChannelPair pad = proc::socketPair();
        pad.a.setTimeout(0.25);
        CHECK_EQ(errorOf([&] { pad.a.recv(1); }), std::string("interrupted"));
        CHECK(!pad.a.readable(0));  // once
        std::thread press([] {
            std::this_thread::sleep_for(std::chrono::milliseconds(150));
            proc::Interrupts::deliver();
        });
        double start = proc::monotonic();
        std::string error;
        for (int i = 0; i < 20 && error.empty(); i++) {
            try {
                pad.a.recv(1);
            } catch (const proc::ChannelTimeout &) {
            } catch (const proc::Interrupted &) {
                error = "interrupted";
            }
        }
        press.join();
        CHECK_EQ(error, std::string("interrupted"));
        CHECK(proc::monotonic() - start < 1);
    }
    // Only the owning thread gets the Ctrl+C. A worker in Child::wait (play's drain thread) leaves it for the main
    // thread, which waits for pad input.
    for (int round = 0; round < 5; round++) {
        proc::Interrupts plain(false);
        Child child = Child::start(options({"sleep", "2"}));
        std::atomic<bool> workerGot{false};
        std::thread drain([&] {
            try {
                child.wait();
            } catch (const proc::Interrupted &) {
                workerGot = true;
            }
        });
        proc::ChannelPair pad = proc::socketPair();
        pad.a.setTimeout(0.25);
        std::this_thread::sleep_for(std::chrono::milliseconds(120));
        proc::Interrupts::deliver();
        bool mainGot = false;
        for (int i = 0; i < 6 && !mainGot; i++) {
            try {
                pad.a.recv(1);
            } catch (const proc::ChannelTimeout &) {
            } catch (const proc::Interrupted &) {
                mainGot = true;
            }
        }
        child.kill();
        drain.join();
        CHECK(mainGot);
        CHECK(!workerGot.load());
    }
    // An inner Interrupts gives back the outer one's state: the outer recording still asks for a stop first.
    {
        proc::Interrupts outer(true);
        { proc::Interrupts inner(false); }
        proc::Interrupts::deliver();
        CHECK(proc::Interrupts::stopRequested());
        CHECK(!proc::Interrupts::interrupted());
    }
#ifndef _WIN32
    // ... and its SIGINT handler: a Ctrl+C after the inner one ended reaches the outer one, and does not end the
    // launcher. In a child process, which the old handler would end.
    {
        pid_t pid = fork();
        if (pid == 0) {
            proc::Interrupts outer(false);
            { proc::Interrupts inner(true); }
            raise(SIGINT);
            _exit(proc::Interrupts::interrupted() ? 0 : 1);
        }
        int status = 0;
        while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {
        }
        CHECK(WIFEXITED(status) && WEXITSTATUS(status) == 0);
    }
    // A blocking send looks at Ctrl+C after each partial write, as CPython's sendall does.
    {
        proc::Interrupts plain(false);
        proc::ChannelPair pair = proc::socketPair();
        pthread_t self = pthread_self();
        std::thread reader([&] {
            std::this_thread::sleep_for(std::chrono::milliseconds(300));
            pthread_kill(self, SIGINT);  // the send returns what it wrote so far
            std::this_thread::sleep_for(std::chrono::milliseconds(200));
            char buffer[65536];
            int fd = pair.b.native();  // raw reads, so that the 4 MiB can go through
            while (::read(fd, buffer, sizeof(buffer)) > 0) {
            }
        });
        CHECK_EQ(errorOf([&] { pair.a.sendAll(std::string(4 << 20, 'x')); }), std::string("interrupted"));
        pair.a.close();
        reader.join();
    }
#endif
    // Ctrl+C in run() and in startVulkan(): the child, in a group of its own, does not get the signal, so the launcher
    // stops it and waits for it before Interrupted goes on.
    {
        proc::Interrupts plain(false);
        proc::ChannelPair held = proc::socketPair();  // the child holds b while it lives
        StartOptions start = options({"sleep", "60"});
        start.inherit = {held.b.native()};
        proc::applyGroup(start, true);
        start.newGroup = true;
        std::thread press([] {
            std::this_thread::sleep_for(std::chrono::milliseconds(300));
            proc::Interrupts::deliver();
        });
        double begin = proc::monotonic();
        CHECK_EQ(errorOf([&] { proc::run(start, 60); }), std::string("interrupted"));
        press.join();
        CHECK(proc::monotonic() - begin < 5);
        held.b.close();
        held.a.setTimeout(0.5);  // the child already ended: run killed it and waited for it
        CHECK_EQ(errorOf([&] { CHECK_EQ(held.a.recv(1), std::string()); }), std::string("<no error>"));
    }
    {
        proc::Interrupts plain(false);
        proc::ChannelPair ready = proc::socketPair();
        StartOptions start = options({"ready", "silent"});
        proc::applyGroup(start, true);
        start.newGroup = true;
        std::thread press([] {
            std::this_thread::sleep_for(std::chrono::milliseconds(300));
            proc::Interrupts::deliver();
        });
        double begin = proc::monotonic();
        std::string error;
        try {
            proc::startVulkan(start, ready);
            error = "<no error>";
        } catch (const proc::Interrupted &) {
            error = "interrupted";
        }
        press.join();
        CHECK_EQ(error, std::string("interrupted"));
        CHECK(proc::monotonic() - begin < 10);
        // The game held b of the ready channel. It ended, so the channel ends.
        ready.a.setTimeout(0.5);
        CHECK_EQ(errorOf([&] { CHECK_EQ(ready.a.recv(1), std::string()); }), std::string("<no error>"));
    }
}

}  // namespace

int main(int argc, char **argv) {
    if (argc != 2 && argc != 3) {
        std::fprintf(stderr, "usage: proc_test PROC_FAKE [CASE]\n");
        return 2;
    }
    std::setvbuf(stderr, nullptr, _IONBF, 0);
    fake = argv[1];
    sdlWasSet = std::getenv("SDL_JOYSTICK_ALLOW_BACKGROUND_EVENTS") != nullptr;
    proc::prepareEnvironment();
    const std::pair<const char *, void (*)()> cases[] = {
        {"launcher crash", launcherCrash},  // first: the test process joins no Job
        {"python values", pythonValues},
        {"start and status", startAndStatus},
        {"environment", environment},
        {"channels", channels},
        {"stdin and video", stdinAndVideo},
        {"stop", stopping},
        {"timeouts", timeouts},
        {"crashes", crashes},
        {"leaks", leaks},
        {"ready handshake", readyHandshake},
        {"play window", playWindow},
        {"starting image", startingImage},
        {"groups", groups},
        {"inherited stderr", inheritedStderr},
        {"interrupts", interrupts},
    };
    for (const auto &[name, run] : cases) {
        if (argc == 3 && std::string(argv[2]) != name) continue;
        current = name;
        int before = failures;
        double start = proc::monotonic();
        try {
            run();
        } catch (const std::exception &error) {
            std::fprintf(stderr, "FAIL [%s] exception: %s\n", name, error.what());
            failures++;
        }
        std::fprintf(stderr, "%s %s (%.2f s)\n", failures == before ? "ok  " : "FAIL", name,
                     proc::monotonic() - start);
    }
    std::fprintf(stderr, "%d failure(s)\n", failures);
    return failures ? 1 : 0;
}
