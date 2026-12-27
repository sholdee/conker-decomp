// Fixed answers of Python 3.12 for the texts of the start role, and one start through the public entry with a
// scripted clock: the log's time column, the picture lines, the pacing summary and the console. Then the starts that
// differ from start.py (launcher/start.h): the windows of a failed start, and a given file that is not the US ROM.
#include "launcher/sha.h"
#include "launcher/start.h"
#include "pystr.h"

#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <map>
#include <sstream>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>
#ifdef _WIN32
#include <windows.h>
#include <process.h>
#include <io.h>
#else
#include <fcntl.h>
#include <sys/resource.h>
#include <unistd.h>
#endif

using namespace launcher::start;
using py::Str;

namespace {

#ifdef _WIN32
constexpr bool WINDOWS_TEST = true;  // print() of Python writes "\r\n" there
#else
constexpr bool WINDOWS_TEST = false;
#endif

int failures = 0;

std::string show(const std::string &bytes) {
    std::string out;
    for (unsigned char c : bytes) {
        if (c >= 0x20 && c < 0x7f && c != '\\') {
            out.push_back(static_cast<char>(c));
        } else {
            char buffer[8];
            std::snprintf(buffer, sizeof(buffer), "\\x%02x", c);
            out += buffer;
        }
    }
    return out;
}

void check(const std::string &what, const std::string &got, const std::string &want) {
    if (got == want) return;
    ++failures;
    std::printf("FAIL %s\n  got:  %s\n  want: %s\n", what.c_str(), show(got).c_str(), show(want).c_str());
}

// A literal that may hold U+0000.
template <std::size_t N>
Str L(const char32_t (&text)[N]) {
    return Str(text, N - 1);
}

std::string u8(const Str &text) { return py::encode(text, py::Errors::SurrogateEscape); }

std::string points(const Str &text) {
    std::string out;
    for (char32_t c : text) {
        char buffer[16];
        std::snprintf(buffer, sizeof(buffer), "%s%x", out.empty() ? "" : " ", static_cast<unsigned>(c));
        out += buffer;
    }
    return out;
}

void texts() {
    check("repr quote", u8(py::repr(U"a'b")), "\"a'b\"");
    check("repr dquote", u8(py::repr(U"a\"b")), "'a\"b'");
    check("repr both", u8(py::repr(U"a'\"b")), "'a\\'\"b'");
    check("repr escapes",
          u8(py::repr(L(U"\t\n\r\x00\x7f\x80\xa0\u200b\U0001f600 \u00e9\u65e5\u672c\U000e0001\\"))),
          "'\\t\\n\\r\\x00\\x7f\\x80\\xa0\\u200b\xf0\x9f\x98\x80 \xc3\xa9\xe6\x97\xa5\xe6\x9c\xac\\U000e0001\\\\'");
    check("repr surrogate", u8(py::repr(Str(1, char32_t(0xdcff)))), "'\\udcff'");
    check("repr list", u8(py::repr(std::vector<Str>{U"--rom", U"a b", Str(1, char32_t(0xdcff)), U"J\u00f6rg"})),
          "['--rom', 'a b', '\\udcff', 'J\xc3\xb6rg']");

    std::string bytes = "\xff\xe2\x82" "A\xed\xa0\x80\xf0\x9f\x98\x80\xf4\x90\x80\x80\xe2\x82";
    check("surrogateescape", points(py::decodeEscape(bytes)),
          "dcff dce2 dc82 41 dced dca0 dc80 1f600 dcf4 dc90 dc80 dc80 dce2 dc82");
    check("surrogateescape back", py::encode(py::decodeEscape(bytes), py::Errors::SurrogateEscape), bytes);
    check("replace", points(py::decodeReplace(bytes)), "fffd fffd 41 fffd fffd fffd 1f600 fffd fffd fffd fffd fffd");

    auto error = [](const Str &text, py::Errors errors) {
        try {
            py::encode(text, errors);
        } catch (const py::EncodeError &e) {
            return std::string(e.what());
        }
        return std::string("no error");
    };
    Str ab = U"a";
    ab += char32_t(0xdcff);
    ab += char32_t(0xdc80);
    ab += U"b";
    check("strict run", error(ab, py::Errors::Strict),
          "'utf-8' codec can't encode characters in position 1-2: surrogates not allowed");
    Str one = U"a";
    one += char32_t(0xdcff);
    one += U"b";
    check("strict one", error(one, py::Errors::Strict),
          "'utf-8' codec can't encode character '\\udcff' in position 1: surrogates not allowed");
    Str high = U"x";
    high += char32_t(0xd800);
    check("escape high", error(high, py::Errors::SurrogateEscape),
          "'utf-8' codec can't encode character '\\ud800' in position 1: surrogates not allowed");
    Str mixed = U"x";
    mixed += char32_t(0xdcff);
    mixed += char32_t(0xd800);
    mixed += char32_t(0xdc80);
    check("escape mixed", error(mixed, py::Errors::SurrogateEscape),
          "'utf-8' codec can't encode characters in position 2-3: surrogates not allowed");
    Str both = U"a";
    both += char32_t(0xdcff);
    both += char32_t(0xd800);
    both += U"b";
    check("backslashreplace", py::encode(both, py::Errors::BackslashReplace), "a\\udcff\\ud800b");
    check("replace ?", py::encode(both, py::Errors::Replace), "a??b");

    check("lower", points(py::lower(U"\u0130STANBUL K\u017f \u03a3\u0391 \u216b \u0100\u0101\u01c5\U00010400")),
          "69 307 73 74 61 6e 62 75 6c 20 6b 17f 20 3c3 3b1 20 217b 20 101 101 1c6 10428");
    check("strip", u8(py::strip(U" \u00a0\u2000x y\u3000\x1c\x85")), "x y");
}

#ifdef _WIN32
const wchar_t *const SEP = L"\\";
#else
const char *const SEP = "/";
#endif

std::string readFile(const std::filesystem::path &path) {
    std::ifstream in(path, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), {});
}

// One start with a ROM that is not the US ROM (so no dialog), a scripted clock and the --trace picture lines.
void oneStart() {
    namespace fs = std::filesystem;
    fs::path work = fs::temp_directory_path() / ("launcher-start-test-" + std::to_string(getpid()));
    fs::remove_all(work);
    fs::create_directories(work / "program");
    fs::create_directories(work / "config");
    std::ofstream(work / "program" / "version.txt", std::ios::binary) << "1.2.3\n";
#ifdef _WIN32
    _wputenv_s(L"APPDATA", (work / "config").c_str());
#else
    setenv("XDG_CONFIG_HOME", (work / "config").c_str(), 1);
#endif
    Context context = Context::process();
    context.program = work / "program";
    std::map<std::string, Word> env = {{"LOCALAPPDATA", (work / "local").native()},
                                       {"XDG_STATE_HOME", (work / "state").native()},
                                       {"HOME", work.native()},
                                       {"SLOPRANO64_FOLDER", (work / "package").native()}};
    context.env = launcher::paths::mapEnv(env);
    std::vector<double> clock = {100.0, 100.5, 101.0, 101.0 + 1 / 60.0, 101.05, 103.0, 104.25};
    std::size_t tick = 0;
    context.machine.monotonic = [&] { return clock.at(tick++); };
    context.machine.stamp = [] { return std::string("20261220-120000"); };
    context.machine.pid = [] { return 42LL; };
    context.machine.system = [] { return std::string("System-1"); };
    context.machine.windowsBuild = [] { return 19045ul; };
    std::string out, err;
    context.hooks.out = [&](const std::string &bytes) { out += bytes; };
    context.hooks.err = [&](const std::string &bytes) { err += bytes; };
    context.hooks.chooseRom = [](std::string &, std::string &) { return 3; };
    context.hooks.showMessage = [](const std::string &) { return false; };

    Words args;
    for (const char *word : {"--window", "--rom=missing.z64", "--trace"}) {
        Word w;
        for (const char *c = word; *c; ++c) w.push_back(static_cast<Word::value_type>(*c));
        args.push_back(w);
    }
    auto result = prepare(args, context);
    auto *prepared = std::get_if<Prepared>(&result);
    if (!prepared) {
        ++failures;
        std::printf("FAIL prepare: %s\n", std::get<Failure>(result).message.c_str());
        return;
    }
    std::string words;
    for (const Word &w : prepared->arguments) words += py::encode(py::fromWord(w), py::Errors::Replace) + "|";
    check("arguments", words, "--rom|missing.z64|--message-window|--window|--trace|");
    prepared->log->begin();  // 100.0
    std::string output = "hello\r\nfield=10 a\nSoftware VI field=11 b\r\nfield=x \nfield=72 c\ntail";
    // The pieces split lines in the middle.
    prepared->log->feed(output.data(), 3);
    prepared->log->feed(output.data() + 3, 20);
    prepared->log->feed(output.data() + 23, output.size() - 23);
    prepared->log->finish(-15);
    std::string logText = readFile(prepared->log->path());
#ifdef _WIN32
    std::string place = py::encode(py::fromWord((work / "local").native()), py::Errors::Replace) +
                        "\\Sloprano64\\logs\\20261220-120000-42.txt";
#else
    std::string place = (work / "state").native() + "/sloprano64/logs/20261220-120000-42.txt";
#endif
    (void)SEP;
    check("log", logText,
          "1.2.3\nSystem-1\n['--window', '--rom=missing.z64', '--trace']\nROM: missing.z64\n"
          "     0.500 hello\n     1.000 field=10 a\n     1.017 Software VI field=11 b\n     1.050 field=x \n"
          "     3.000 field=72 c\n     4.250 tail\n"
          "Pacing: 62 fields in 2.0 s = 31.000 a second. Late by more than 8 ms: 1, by more than 33 ms: 1. "
          "Worst: 966.7 ms.\nExit status -15\n");
    check("console", out,
          "hello\r\nfield=x \ntailPacing: 62 fields in 2.0 s = 31.000 a second. Late by more than 8 ms: 1, by more "
          "than 33 ms: 1. Worst: 966.7 ms.\nLog: " + place + (WINDOWS_TEST ? "\r\n" : "\n"));
    check("stderr", err, "");
    fs::remove_all(work);
}

// play() ignores Ctrl+C, as start.py does, every time: on Windows the C runtime resets a handler when it calls it.
// play() installs the handler before it starts the launcher, so a launcher that cannot start is enough.
void interrupts() {
    namespace fs = std::filesystem;
    fs::path work = fs::temp_directory_path() / ("launcher-start-sigint-" + std::to_string(getpid()));
    fs::remove_all(work);
#ifdef _WIN32
    _wputenv_s(L"APPDATA", (work / "config").c_str());
#else
    setenv("XDG_CONFIG_HOME", (work / "config").c_str(), 1);
#endif
    Context context = Context::process();
    context.program = work / "program";
    std::map<std::string, Word> env = {{"LOCALAPPDATA", (work / "local").native()},
                                       {"XDG_STATE_HOME", (work / "state").native()},
                                       {"HOME", work.native()}};
    context.env = launcher::paths::mapEnv(env);
    std::string out, err;
    context.hooks.out = [&](const std::string &bytes) { out += bytes; };
    context.hooks.err = [&](const std::string &bytes) { err += bytes; };
    context.hooks.chooseRom = [](std::string &, std::string &) { return 3; };
    Words args = {(work / "missing.z64").native()};
    auto result = prepare(args, context);
    auto *prepared = std::get_if<Prepared>(&result);
    if (!prepared) {
        ++failures;
        std::printf("FAIL prepare for Ctrl+C: %s\n", std::get<Failure>(result).message.c_str());
        return;
    }
    bool threw = false;
    try {
        play(*prepared, {(work / "no-such-launcher").native()}, context);
    } catch (const std::runtime_error &) {
        threw = true;
    }
    check("launcher that cannot start", threw ? "threw" : "ran", "threw");
    std::raise(SIGINT);
    std::raise(SIGINT);  // the old code ended here on Windows (status 3)
    std::raise(SIGINT);
    check("alive after three Ctrl+C", "alive", "alive");
    prepared->log.reset();
    fs::remove_all(work);
}

// One failed or repaired start with scripted windows and a scripted ROM dialog. No window opens.
struct Scene {
    std::filesystem::path work;
    std::map<std::string, Word> env;
    std::vector<std::pair<int, std::string>> dialog;  // the answers of the ROM dialog, in order
    std::function<bool()> window = [] { return true; };  // what the message window does after it has the text
    std::function<void()> logOpen = [] {};               // runs after the log is open and before the ROM is chosen
    std::string us;                                      // the SHA-1 of us.z64

    std::string out, err;
    std::vector<std::string> windows;
    std::size_t asked = 0;

    explicit Scene(const char *name) {
        namespace fs = std::filesystem;
        work = fs::temp_directory_path() / ("startmsg-" + std::string(name) + "-" + std::to_string(getpid()));
        fs::remove_all(work);
        for (const char *folder : {"program", "package", "config", "roms"}) fs::create_directories(work / folder);
        std::ofstream(work / "program" / "version.txt", std::ios::binary) << "1.2.3\n";
        env = {{"LOCALAPPDATA", (work / "local").native()},
               {"XDG_STATE_HOME", (work / "state").native()},
               {"HOME", work.native()},
               {"SLOPRANO64_FOLDER", (work / "package").native()},
               {"DISPLAY", fs::path(":startmsg-no-such-display").native()}};
    }
    ~Scene() {
        std::error_code error;
        std::filesystem::remove_all(work, error);
    }

    // A file of the size of a ROM, with no game data. The US one gives the SHA-1 of this scene.
    Word rom(const char *name, bool isUs) {
        const std::filesystem::path path = work / "roms" / std::filesystem::u8path(name);
        std::string data(ROM_SIZE, '\0');
        data.replace(0x40, 8, isUs ? "test us " : "test bad");
        std::ofstream(path, std::ios::binary) << data;
        if (isUs) us = launcher::sha1_hex(data);
        return path.native();
    }
    std::string text(const Word &path) const { return py::encode(py::fromWord(path), py::Errors::Replace); }
    std::filesystem::path logs() const {
#ifdef _WIN32
        return work / "local" / "Sloprano64" / "logs";
#else
        return work / "state" / "sloprano64" / "logs";
#endif
    }
    std::string wrong(const Word &rom) const {
        return "This file is not the ROM of the US version of the game:\n  " + text(rom) +
               "\nChoose the US ROM in the big-endian format (.z64). Its SHA-1 is " + us + ".";
    }

    Context context() {
#ifdef _WIN32
        _wputenv_s(L"APPDATA", (work / "config").c_str());
#else
        setenv("XDG_CONFIG_HOME", (work / "config").c_str(), 1);
#endif
        Context c = Context::process();
        c.program = work / "program";
        c.env = launcher::paths::mapEnv(env);
        if (!us.empty()) c.usSha1 = us;
        c.machine.stamp = [] { return std::string("20261222-120000"); };
        c.machine.pid = [] { return 42LL; };
        c.machine.system = [this] {
            logOpen();
            return std::string("System-1");
        };
        c.machine.windowsBuild = [] { return 19045ul; };
        c.hooks.out = [this](const std::string &bytes) { out += bytes; };
        c.hooks.err = [this](const std::string &bytes) { err += bytes; };
        c.hooks.chooseRom = [this](std::string &path, std::string &) {
            if (asked >= dialog.size()) return 1;
            const auto &[status, answer] = dialog[asked++];
            if (status == 0) path = answer;
            return status;
        };
        c.hooks.showMessage = [this](const std::string &message) {
            windows.push_back(message);
            return window();
        };
        return c;
    }

    // start::main with a launcher that does not exist: every start that reaches it ends there.
    int run(const Words &args) { return launcher::start::main(args, {(work / "no-such-launcher").native()}, context()); }
    // prepare: the words that the play role would get, or "failed".
    std::string arguments(const Words &args) {
        auto result = prepare(args, context());
        auto *prepared = std::get_if<Prepared>(&result);
        if (!prepared) return "failed";
        std::string words;
        for (const Word &w : prepared->arguments) words += text(w) + "|";
        return words;
    }
};

Word W(const char *ascii) { return std::filesystem::path(ascii).native(); }

std::string joined(const std::vector<std::string> &windows) {
    std::string out;
    for (const auto &window : windows) out += "[" + window + "]";
    return out;
}

// While it lives, nobody can open the file: no permission on Linux, another program's lock on Windows.
struct Unreadable {
    std::filesystem::path path;
    bool works = false;
#ifdef _WIN32
    HANDLE handle;
    explicit Unreadable(const Word &file) : path(file) {
        handle = CreateFileW(file.c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        works = handle != INVALID_HANDLE_VALUE;
    }
    ~Unreadable() {
        if (works) CloseHandle(handle);
    }
#else
    explicit Unreadable(const Word &file) : path(file) {
        std::filesystem::permissions(path, std::filesystem::perms::none);
        works = !std::ifstream(path).is_open();  // root can read every file
    }
    ~Unreadable() { std::filesystem::permissions(path, std::filesystem::perms::owner_all); }
#endif
};

// A given file that is not the US ROM (dropped on the program, or --rom).
void wrongRom() {
    Scene s("wrong");
    const Word bad = s.rom("J\xc3\xb6rg's bad.v64", false), good = s.rom("us.z64", true);
    auto reset = [&](std::vector<std::pair<int, std::string>> answers) {
        s.dialog = std::move(answers);
        s.asked = 0;
        s.out.clear(), s.err.clear(), s.windows.clear();
    };
    const std::string passed = "--rom|" + s.text(bad) + "|--message-window|";

    reset({{0, s.text(good)}});
    check("wrong ROM, then the US ROM", s.arguments({bad, W("--window")}),
          "--rom|" + s.text(good) + "|--message-window|--window|");
    check("wrong ROM: the window", joined(s.windows), "[" + s.wrong(bad) + "]");
    check("wrong ROM: the dialog", std::to_string(s.asked), "1");
    // The next start without a word knows the chosen ROM, not the wrong one.
    reset({});
    check("wrong ROM: the next start", s.arguments({}), "--rom|" + s.text(good) + "|--message-window|");
    check("wrong ROM: the next start is silent", joined(s.windows) + std::to_string(s.asked), "0");
    // The same start without a stderr, as for a program with a window on Windows.
    {
        std::fflush(stderr);
        const int kept = dup(2);
        close(2);
        check("no stderr: the next start", s.arguments({}), "--rom|" + s.text(good) + "|--message-window|");
        const int free = dup(1);
        check("no stderr: no file stays open", std::to_string(free), "2");
        close(free);
        dup2(kept, 2);
        close(kept);
    }
    // The saved ROM does not hide that the given file is wrong.
    reset({{0, s.text(bad)}, {0, s.text(good)}});
    check("--rom=wrong twice", s.arguments({W("--rom=") + bad}), "--rom|" + s.text(good) + "|--message-window|");
    check("--rom=wrong twice: the windows", joined(s.windows), "[" + s.wrong(bad) + "][" + s.wrong(bad) + "]");

    reset({{1, ""}});
    check("wrong ROM, then cancel: the status", std::to_string(s.run({bad})), "1");
    check("wrong ROM, then cancel: one window", joined(s.windows), "[" + s.wrong(bad) + "]");
    check("wrong ROM, then cancel: stderr", s.err.substr(0, 39), "Sloprano 64 needs your own ROM of the U");
    reset({{3, ""}});
    s.run({bad});
    check("wrong ROM, no dialog: two windows", std::to_string(s.windows.size()), "2");
    check("wrong ROM, no dialog: the second window", (s.windows.empty() ? std::string() : s.windows.back()).substr(0, 39),
          "Sloprano 64 needs your own ROM of the U");

    // A file that cannot be read may be the US ROM: the window gives the system's reason. The given file first, then
    // the same file in the dialog.
    {
        Unreadable locked(good);
        if (locked.works) {
            const std::string window = "[Sloprano 64 cannot read this file:\n  " + s.text(good) +
                                       "\nThe reason: Permission denied.\n\nMake sure that you can open the file, or choose "
                                       "another copy of your ROM.]";
            reset({{0, s.text(good)}, {1, ""}});
            check("unreadable ROM: status", std::to_string(s.run({good})), "1");
            check("unreadable ROM: the windows", joined(s.windows), window + window);
            reset({});
            check("unreadable ROM, automatic run", s.arguments({good, W("--fast")}),
                  "--rom|" + s.text(good) + "|--message-window|--fast|");
            check("unreadable ROM, automatic run: silent", joined(s.windows), "");
        } else {
            std::printf("SKIP the unreadable ROM: this user can read every file\n");
        }
    }

#ifndef _WIN32
    // A link to the ROM in a folder that the player cannot open: the same window and dialog.
    {
        const auto closed = s.work / "closed";
        std::filesystem::create_directory(closed);
        std::filesystem::create_hard_link(good, closed / "us.z64");
        const Word link = (s.work / "link.z64").native();
        std::filesystem::create_symlink(closed / "us.z64", link);
        Unreadable locked(closed.native());
        std::error_code error;
        const bool found = std::filesystem::exists(closed / "us.z64", error);
        if (!found && error) {  // root can search every folder
            reset({{0, s.text(good)}});
            check("ROM in a closed folder", s.arguments({link}), "--rom|" + s.text(good) + "|--message-window|");
            check("ROM in a closed folder: the window", joined(s.windows),
                  "[Sloprano 64 cannot read this file:\n  " + s.text(link) + "\nThe reason: Permission denied.\n\nMake sure "
                  "that you can open the file, or choose another copy of your ROM.]");
        }
    }
#endif
    // The message window fails: the dialog still opens.
    s.window = []() -> bool { throw std::runtime_error("no window"); };
    reset({{0, s.text(good)}});
    check("wrong ROM, no window", s.arguments({bad}), "--rom|" + s.text(good) + "|--message-window|");
    s.window = [] { return true; };

    // The cases that go to play as before: no window and no dialog.
    auto silent = [&](const char *what, const Words &args, const std::string &want) {
        reset({{0, s.text(good)}});
        check(what, s.arguments(args), want);
        check(std::string(what) + ": silent", joined(s.windows) + std::to_string(s.asked), "0");
    };
    silent("wrong ROM, automatic run", {bad, W("--frames"), W("5")}, passed + "--frames|5|");
    silent("missing ROM", {(s.work / "none.z64").native()},
           "--rom|" + s.text((s.work / "none.z64").native()) + "|--message-window|");
    silent("two files, the first wrong", {bad, good}, passed + s.text(good) + "|");
#ifndef _WIN32
    s.env.erase("DISPLAY");
    silent("wrong ROM, no display", {bad}, passed);
    s.env["WAYLAND_DISPLAY"] = "startmsg-no-such-display";
    reset({{0, s.text(good)}});
    s.arguments({bad});
    check("wrong ROM, Wayland: the window", joined(s.windows), "[" + s.wrong(bad) + "]");
#endif
}

#ifdef _WIN32
// TEMP names no usable folder: the start still knows the ROM of the last start.
void noTemp() {
    Scene s("notemp");
    const Word good = s.rom("us.z64", true);
    const std::wstring before[] = {_wgetenv(L"TMP") ? _wgetenv(L"TMP") : L"", _wgetenv(L"TEMP") ? _wgetenv(L"TEMP") : L""};
    for (const wchar_t *name : {L"TMP", L"TEMP"}) _wputenv_s(name, L"C:\\no-such-folder");
    s.dialog = {{0, s.text(good)}};
    const std::string words = "--rom|" + s.text(good) + "|--message-window|";
    check("no TEMP: the first start", s.arguments({}), words);
    check("no TEMP: the first start keeps the ROM", s.err, "");
    check("no TEMP: the next start", s.arguments({}), words);
    check("no TEMP: one dialog", std::to_string(s.asked), "1");
    _wputenv_s(L"TMP", before[0].c_str());
    _wputenv_s(L"TEMP", before[1].c_str());
}
#endif

#ifndef _WIN32
// The highest number that this many new files get. It is higher if a file stayed open.
int highest(int files) {
    std::vector<int> open;
    for (int i = 0; i < files; ++i) open.push_back(dup(1));
    for (int file : open) close(file);
    return open.back();
}

// The capture of stderr without a stderr, and when the system refuses a file or the thread for it. Then the start asks
// for the ROM again. stderr stays as it was, and no file stays open.
void capture() {
    Scene s("capture");
    const Word good = s.rom("us.z64", true);
    const std::string words = "--rom|" + s.text(good) + "|--message-window|";
    s.dialog = {{0, s.text(good)}};
    check("capture: the first start", s.arguments({}), words);

    // The log is open before stderr closes, so the pipe of the capture gets the number 2.
    auto start = [&](const std::string &what, bool noStderr, const std::function<void()> &refuse, const char *reason) {
        const int kept = dup(2), before = highest(3);
        rlimit files, threads;
        getrlimit(RLIMIT_NOFILE, &files), getrlimit(RLIMIT_NPROC, &threads);
        s.asked = 0, s.err.clear();
        s.logOpen = [&] {
            if (noStderr) close(2);
            refuse();
        };
        const std::string got = s.arguments({});
        setrlimit(RLIMIT_NOFILE, &files), setrlimit(RLIMIT_NPROC, &threads);
        check(what + ": stderr", fcntl(2, F_GETFD) < 0 ? "closed" : "open", noStderr ? "closed" : "open");
        dup2(kept, 2);
        check(what + ": no file stays open", std::to_string(highest(3)), std::to_string(before));
        close(kept);
        check(what, got, words);
        check(what + ": the dialog", std::to_string(s.asked), *reason ? "1" : "0");
        check(what + ": the reason", s.err,
              *reason ? "Cannot keep the path of the ROM (" + std::string(reason) + ")\n" : std::string());
    };
    const auto limit = [](auto kind, rlim_t count) {
        rlimit value;
        getrlimit(kind, &value);
        value.rlim_cur = count;
        setrlimit(kind, &value);
    };
    const auto twoFiles = [&] { limit(RLIMIT_NOFILE, static_cast<rlim_t>(highest(2)) + 1); };
    const char *full = "[Errno 24] Too many open files";
    start("no stderr", true, [] {}, "");
    start("room for the pipe only", false, twoFiles, full);
    start("no stderr, room for the pipe only", true, twoFiles, full);
    bool refused = false;
    rlimit threads;
    getrlimit(RLIMIT_NPROC, &threads);
    limit(RLIMIT_NPROC, 0);
    try {
        std::thread([] {}).join();
    } catch (const std::system_error &) {
        refused = true;
    }
    setrlimit(RLIMIT_NPROC, &threads);
    if (refused)
        start("no thread", false, [&] { limit(RLIMIT_NPROC, 0); }, "[Errno 11] Resource temporarily unavailable");
    else
        std::printf("SKIP no thread: this user has no limit\n");
}
#endif

// The window of a failed start never changes stderr or the status, also if it cannot open.
void windowThatFails() {
    std::string first;
    for (int kind = 0; kind < 3; ++kind) {
        Scene s("fails");
        s.window = [kind]() -> bool {
            if (kind == 2) throw std::runtime_error("no window");
            return kind == 0;
        };
        const int status = s.run({W("a.z64"), W("--rom"), W("b.z64")});
        check("two ROMs: status", std::to_string(status), "1");
        check("two ROMs: stderr", s.err, std::string("Give only one ROM: a.z64, b.z64") + (WINDOWS_TEST ? "\r\n" : "\n"));
        check("two ROMs: one window", joined(s.windows),
              "[Sloprano 64 can use only one ROM, but it got more than one:\n  a.z64\n  b.z64\n\nStart Sloprano 64 again "
              "with only one of them.]");
    }
}

// The play role's program cannot start.
void noLauncher() {
    Scene s("launcher");
    const Word missing = (s.work / "none.z64").native();
    check("no launcher: status", std::to_string(s.run({missing})), "1");
    const std::string reason = s.err.substr(0, s.err.find_last_not_of("\r\n") + 1);
    check("no launcher: the window", joined(s.windows),
          "[Sloprano 64 cannot start its game program. The reason:\n  " + reason +
              "\n\nStart Sloprano 64 again. If this does not help, get a new copy of it.]");
    s.windows.clear();
    check("no launcher, automatic: status", std::to_string(s.run({missing, W("--fast")})), "1");
    check("no launcher, automatic: silent", joined(s.windows), "");
}

#ifndef _WIN32
// The log is /dev/full: it opens, and each write fails as on a full disk.
void fullDisk() {
    namespace fs = std::filesystem;
    Scene s("full");
    fs::create_directories(s.logs());
    fs::create_symlink("/dev/full", s.logs() / "20261222-120000-42.txt");
    const Word missing = (s.work / "none.z64").native();
    check("full disk: status", std::to_string(s.run({missing})), "1");
    check("full disk: stderr", s.err, "[Errno 28] No space left on device\n");
    check("full disk: the window", joined(s.windows),
          "[Sloprano 64 cannot start, because the disk is full. It cannot write its log in this folder:\n  " +
              s.logs().native() + "\n\nFree some space on this disk. Then start Sloprano 64 again.]");
    // The player cancels the dialog: also the full disk after it stays silent.
    s.windows.clear(), s.err.clear();
    s.dialog = {{1, ""}};
    check("full disk, cancel: status", std::to_string(s.run({})), "1");
    check("full disk, cancel: stderr", s.err, "[Errno 28] No space left on device\n");
    check("full disk, cancel: silent", joined(s.windows), "");
    s.env.erase("DISPLAY");
    s.run({missing});
    check("full disk, no display: silent", joined(s.windows), "");
    // Another error of the log: it names the file and the reason.
    s.env["DISPLAY"] = ":startmsg-no-such-display";
    fs::remove(s.logs() / "20261222-120000-42.txt");
    fs::create_directory(s.logs() / "20261222-120000-42.txt");
    s.run({missing});
    check("log is a folder: the window", joined(s.windows),
          "[Sloprano 64 cannot start, because it cannot write its log:\n  " + s.logs().native() +
              "/20261222-120000-42.txt\nThe reason: Is a directory.\n\nMake sure that you can write in this folder. Then "
              "start Sloprano 64 again.]");
}
#endif

}  // namespace

int main() {
    texts();
    oneStart();
    interrupts();
    wrongRom();
#ifdef _WIN32
    noTemp();
#else
    capture();
#endif
    windowThatFails();
    noLauncher();
#ifndef _WIN32
    fullDisk();
#endif
    std::printf("start_test: %s\n", failures ? "FAIL" : "ok");
    return failures ? 1 : 0;
}
