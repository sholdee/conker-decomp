// See launcher/play_script.h.
#include "launcher/play_script.h"

#include "launcher/audio.h"  // python_int
#include "launcher/session_signals.h"

#include <algorithm>
#include <csignal>
#include <cstdlib>
#include <fstream>
#include <sstream>

namespace launcher::play {

namespace {

long long number(const std::string &word, const std::string &line) {
    long long value = 0;
    if (!audio::python_int(word, value)) throw ValueError("SLOPRANO64_TEST: bad number in line: " + line);
    return value;
}

}  // namespace

TestScript parseTestScript(const std::string &text) {
    TestScript script;
    std::istringstream lines(text);
    std::string line;
    while (std::getline(lines, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        const std::string content = line.substr(0, line.find('#'));
        std::istringstream in(content);
        std::vector<std::string> words;
        for (std::string word; in >> word;) words.push_back(word);
        if (words.empty()) continue;
        const std::string &kind = words[0];
        // The rest of the line after the first word, for names and paths with blanks.
        auto rest = [&] {
            const std::size_t at = content.find(kind) + kind.size();
            const std::size_t first = content.find_first_not_of(" \t", at);
            const std::size_t last = content.find_last_not_of(" \t");
            return first == std::string::npos ? std::string() : content.substr(first, last - first + 1);
        };
        // The lines of a controller before any "controller" line describe the first one, as with one controller.
        auto current = [&]() -> TestScript::Controller & {
            if (script.controllers.empty()) script.controllers.emplace_back();
            return script.controllers.back();
        };
        if (kind == "controller" && words.size() >= 2) {
            // The first "controller" line names the controller that earlier lines described.
            if (script.controllers.empty() || !script.controllers.back().name.empty()) script.controllers.emplace_back();
            if (script.controllers.size() > 4) throw ValueError("SLOPRANO64_TEST: more than four controllers: " + line);
            script.controllers.back().name = rest();
        } else if (kind == "guid" && words.size() == 2 && words[1].size() == 32) {
            current().guid = words[1];
        } else if (kind == "button" && words.size() == 4) {
            current().inputs.push_back({false, int(number(words[1], line)), 1, number(words[2], line), number(words[3], line)});
        } else if (kind == "axis" && words.size() == 5) {
            current().inputs.push_back(
                {true, int(number(words[1], line)), int(number(words[2], line)), number(words[3], line), number(words[4], line)});
        } else if ((kind == "detach" || kind == "attach") && words.size() == 2) {
            current().attached.emplace_back(number(words[1], line), kind == "attach");
        } else if (kind == "xinput-slot" && words.size() == 2) {
            current().slot = int(number(words[1], line));
        } else if (kind == "rumble" && words.size() == 1) {
            current().rumble = true;
        } else if (kind == "rumble-log" && words.size() >= 2) {
            script.rumbleLog = fs::u8path(rest());
        } else if (kind == "messages" && words.size() >= 2) {
            script.messages = fs::u8path(rest());
        } else if (kind == "sdl-virtual" && words.size() == 1) {
            script.sdlVirtual = true;
        } else if (kind == "interrupt-at-message" && words.size() == 1) {
            script.interruptAtMessage = true;
        } else if (kind == "monitor" && words.size() == 1) {
            script.monitor = true;
        } else if (kind == "journal-delay" && words.size() == 2 && number(words[1], line) >= 0) {
            script.journalDelayMs = number(words[1], line);
        } else if (kind == "journal-hold" && words.size() == 1) {
            script.journalHold = true;
        } else if (kind == "signal-at" && words.size() == 4 && number(words[3], line) >= 0 &&
#ifdef _WIN32
                   (words[2] == "CLOSE" || words[2] == "LOGOFF")) {
            script.signalStep = words[1];
            script.signalNumber = words[2] == "CLOSE" ? signals::TEST_CONSOLE_CLOSE : signals::TEST_LOGOFF;
#else
                   (words[2] == "SIGINT" || words[2] == "SIGTERM" || words[2] == "SIGHUP")) {
            script.signalStep = words[1];
            script.signalNumber = words[2] == "SIGINT" ? SIGINT : words[2] == "SIGTERM" ? SIGTERM : SIGHUP;
#endif
            script.signalWaitMs = number(words[3], line);
        } else if (kind == "save-stall" && words.size() == 2 && number(words[1], line) >= 0) {
            script.saveStallMs = number(words[1], line);
        } else {
            throw ValueError("SLOPRANO64_TEST: unknown line: " + line);
        }
    }
    // Lines of a controller without a "controller" line describe no controller (as before: no controller).
    if (!script.controllers.empty() && script.controllers.back().name.empty()) script.controllers.pop_back();
    return script;
}

std::optional<TestScript> loadTestScript() {
#ifdef _WIN32
    const wchar_t *name = _wgetenv(L"SLOPRANO64_TEST");
    if (!name) return std::nullopt;
    std::ifstream file(fs::path(name), std::ios::binary);
#else
    const char *name = std::getenv("SLOPRANO64_TEST");
    if (!name) return std::nullopt;
    std::ifstream file(name, std::ios::binary);
#endif
    if (!file) throw ValueError("SLOPRANO64_TEST: cannot read the script");
    std::ostringstream text;
    text << file.rdbuf();
    return parseTestScript(text.str());
}

bool ScriptPadApi::present(std::size_t c) const {
    bool on = true;
    for (const auto &[from, attached] : script_.controllers[c].attached)
        if (from <= read()) on = attached;
    return on;
}

long long ScriptPadApi::connection(std::size_t c) const {
    long long count = 0;
    bool on = true;
    for (const auto &[from, attached] : script_.controllers[c].attached)
        if (from <= read()) {
            count += attached && !on;
            on = attached;
        }
    return count;
}

int ScriptPadApi::controller(int index) const {
    for (std::size_t c = 0; c < script_.controllers.size(); c++)
        if (present(c) && index-- == 0) return int(c);
    return -1;
}

void ScriptPadApi::update() {
    reads_++;
    // A script without a controller reports one removal at its first update, as test_sdl.py does (it starts with a
    // controller that is not present).
    was_present_.resize(std::max<std::size_t>(script_.controllers.size(), 1), true);
    if (script_.controllers.empty() && was_present_[0]) {
        events_.push_back(true);
        was_present_[0] = false;
    }
    for (std::size_t c = 0; c < script_.controllers.size(); c++) {
        const bool now = present(c);
        if (was_present_[c] && !now) events_.push_back(true);
        was_present_[c] = now;
    }
}

int ScriptPadApi::count() {
    int n = 0;
    for (std::size_t c = 0; c < script_.controllers.size(); c++) n += present(c);
    return n;
}
bool ScriptPadApi::is_controller(int index) { return controller(index) >= 0; }
std::string ScriptPadApi::name(int index) {
    const int c = controller(index);
    return c >= 0 ? script_.controllers[std::size_t(c)].name : "";
}
std::string ScriptPadApi::guid(int index) {
    const int c = controller(index);
    return c >= 0 ? script_.controllers[std::size_t(c)].guid : "";
}

// SDL numbers each connection: a controller that attaches again is a new instance. Controller c's connections are
// numbered c * 1000 + n, so the order of the lines is the order of connection.
int ScriptPadApi::instance(int index) {
    const int c = controller(index);
    return c >= 0 ? int(c * 1000 + connection(std::size_t(c))) : -1;
}

int ScriptPadApi::slot(int index) {
    const int c = controller(index);
    return c >= 0 ? script_.controllers[std::size_t(c)].slot : -1;
}

int ScriptPadApi::handle_instance(void *handle) {
    if (!handle) return -1;
    const std::size_t c = std::size_t(static_cast<TestScript::Controller *>(handle) - script_.controllers.data());
    return int(c * 1000 + connection(c));
}

void *ScriptPadApi::open(int index) {
    // The controller's own record serves as the handle.
    const int c = controller(index);
    return c >= 0 ? static_cast<void *>(&script_.controllers[std::size_t(c)]) : nullptr;
}

bool ScriptPadApi::attached(void *handle) {
    return handle && present(std::size_t(static_cast<TestScript::Controller *>(handle) - script_.controllers.data()));
}

bool ScriptPadApi::button(void *handle, int button) {
    if (!attached(handle)) return false;
    for (const auto &input : static_cast<TestScript::Controller *>(handle)->inputs)
        if (!input.axis && input.index == button && input.from <= read() && read() < input.from + input.count)
            return true;
    return false;
}

int ScriptPadApi::axis(void *handle, int axis) {
    int value = 0;
    if (!attached(handle)) return 0;
    for (const auto &input : static_cast<TestScript::Controller *>(handle)->inputs)
        if (input.axis && input.index == axis && input.from <= read() && read() < input.from + input.count)
            value = input.value;
    return value;
}

bool ScriptPadApi::can_rumble(void *handle) {
    return attached(handle) && static_cast<TestScript::Controller *>(handle)->rumble;
}

void ScriptPadApi::rumble(void *handle, std::uint16_t low, std::uint16_t high, std::uint32_t ms) {
    if (!script_.rumbleLog || !handle) return;
    std::ofstream(*script_.rumbleLog, std::ios::app | std::ios::binary)
        << static_cast<TestScript::Controller *>(handle)->name << " " << low << " " << high << " " << ms << "\n";
}

void ScriptPadApi::close(void *) {}
std::string ScriptPadApi::error() { return ""; }

bool ScriptPadApi::removed() {
    if (events_.empty()) return false;
    events_.pop_front();
    return true;
}

}  // namespace launcher::play
