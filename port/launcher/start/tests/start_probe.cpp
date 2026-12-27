// The native side of compare_start.py: start::main with the test's ROM SHA-1, clock, dialog script and message file,
// in place of start.py run by python_start.py. Its arguments are start.py's arguments. The settings come from the
// environment:
//   START_TEST_PROGRAM   the program folder (start.py's HERE)
//   START_TEST_PLAY      the launcher's command (the stub play), its words joined by U+001F
//   START_TEST_SHA1      the SHA-1 of the US ROM for this case (default: the real one)
//   START_TEST_CLOCK     a file of monotonic times, one a line; after the last, each call adds 0.25 s
//   START_TEST_JUMP      a file: once it exists, the clock gives 1000 s more (the stub launcher makes it as it ends)
//   START_TEST_DIALOG    the dialog script of start_presenter.cpp (default: front_rom's real dialog)
//   START_TEST_MESSAGES  the file that receives each message window's text, each followed by U+001E
//   START_TEST_WINBUILD  the Windows build to report (Windows only)
//   START_TEST_SET       NAME=VALUE pairs joined by U+001F, set in this process's environment first (Wine: APPDATA,
//                        LOCALAPPDATA and the others that Wine would set itself)
//   START_TEST_STAMP     the "Ymd-HMS" text of the log's name (the default is the local time)
//   START_TEST_PID       the process id in the log's name (the default is the real one)
//   START_TEST_TABLES    "1": print the SHA-256 of the Unicode table facts and stop
#include "launcher/sha.h"
#include "launcher/start.h"
#include "pystr.h"

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>
#ifdef _WIN32
#include <windows.h>
#endif

using namespace launcher::start;

namespace {

Word env(const char *name) {
#ifdef _WIN32
    std::wstring wide;
    for (const char *c = name; *c; ++c) wide.push_back(static_cast<wchar_t>(*c));
    const wchar_t *value = _wgetenv(wide.c_str());
    return value ? Word(value) : Word();
#else
    const char *value = std::getenv(name);
    return value ? Word(value) : Word();
#endif
}

std::vector<Word> split(const Word &text, Word::value_type separator) {
    std::vector<Word> out;
    if (text.empty()) return out;
    std::size_t start = 0;
    for (;;) {
        std::size_t at = text.find(separator, start);
        out.push_back(text.substr(start, at == Word::npos ? Word::npos : at - start));
        if (at == Word::npos) break;
        start = at + 1;
    }
    return out;
}

std::string narrow(const Word &word) { return py::encode(py::fromWord(word), py::Errors::SurrogateEscape); }

}  // namespace

int main(int argc, char **argv) {
    if (narrow(env("START_TEST_TABLES")) == "1") {
        std::printf("%s\n", launcher::sha256_hex(py::tableFacts()).c_str());
        return 0;
    }
    for (const Word &pair : split(env("START_TEST_SET"), 0x1f)) {
        std::size_t equal = pair.find('=');
        if (equal == Word::npos) continue;
#ifdef _WIN32
        _wputenv_s(pair.substr(0, equal).c_str(), pair.substr(equal + 1).c_str());
#else
        setenv(pair.substr(0, equal).c_str(), pair.substr(equal + 1).c_str(), 1);
#endif
    }
    Context context = Context::process();
    context.program = fs::path(env("START_TEST_PROGRAM"));
    if (!env("START_TEST_SHA1").empty()) context.usSha1 = narrow(env("START_TEST_SHA1"));

    auto clock = std::make_shared<std::vector<double>>();
    auto tick = std::make_shared<std::size_t>(0);
    if (!env("START_TEST_CLOCK").empty()) {
        std::ifstream in(fs::path(env("START_TEST_CLOCK")));
        for (double value; in >> value;) clock->push_back(value);
        fs::path jump = env("START_TEST_JUMP");
        context.machine.monotonic = [clock, tick, jump] {
            std::size_t at = (*tick)++;
            std::error_code error;
            double extra = !jump.empty() && fs::exists(jump, error) ? 1000.0 : 0.0;
            if (at < clock->size()) return (*clock)[at] + extra;
            double last = clock->empty() ? 0 : clock->back();
            return last + 0.25 * double(at - clock->size() + 1) + extra;
        };
    }
    if (!env("START_TEST_STAMP").empty()) {
        std::string stamp = narrow(env("START_TEST_STAMP"));
        context.machine.stamp = [stamp] { return stamp; };
    }
    if (!env("START_TEST_PID").empty()) {
        long long pid = std::stoll(narrow(env("START_TEST_PID")));
        context.machine.pid = [pid] { return pid; };
    }
    if (!env("START_TEST_WINBUILD").empty()) {
        unsigned long build = std::stoul(narrow(env("START_TEST_WINBUILD")));
        context.machine.windowsBuild = [build] { return build; };
    }
    Word script = env("START_TEST_DIALOG");
    if (!script.empty()) {
        auto done = std::make_shared<int>(0);
        context.hooks.chooseRom = [script, done](std::string &path, std::string &reason) {
            std::ifstream file{fs::path(script), std::ios::binary};
            std::string line;
            int index = 0;
            bool found = false;
            while (std::getline(file, line))
                if (index++ == *done) {
                    found = true;
                    break;
                }
            ++*done;
            std::ofstream(fs::path(script + Word{'.', 'n'}), std::ios::binary) << *done;
            if (!found) return 1;
            int status = line.empty() ? 1 : line[0] - '0';
            std::string rest = line.size() > 2 ? line.substr(2) : std::string();
            if (status == 0) path = rest;
            if (status == 3) reason = rest;
            return status;
        };
    }
    Word messages = env("START_TEST_MESSAGES");
    context.hooks.showMessage = [messages](const std::string &text) {
        if (!messages.empty()) std::ofstream(fs::path(messages), std::ios::binary | std::ios::app) << text << '\x1e';
        return true;
    };
    Words play = split(env("START_TEST_PLAY"), 0x1f);
    return launcher::start::main(arguments(argc, argv), play, context);
}
