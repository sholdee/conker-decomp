// The parts of the process layer that are the same on Linux and Windows (proc.h).
#include "launcher/proc.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstring>
#include <thread>

namespace launcher::proc {

const char *const NOT_ENDED = "The launcher could not end the game, and a restart of the computer can be necessary";

const Graces &defaultGraces() {
    static const Graces graces;
    return graces;
}

double monotonic() {
    using namespace std::chrono;
    return duration<double>(steady_clock::now().time_since_epoch()).count();
}

std::string Channel::recv(std::size_t size) {
    std::string data(size, '\0');
    data.resize(recv(data.data(), size));
    return data;
}

// --- Environment ---

std::optional<std::string> Environment::get(const std::string &name) const {
    for (const auto &[key, value] : entries_)
#ifdef _WIN32
        if (_stricmp(key.c_str(), name.c_str()) == 0) return value;
#else
        if (key == name) return value;
#endif
    return std::nullopt;
}

void Environment::set(const std::string &name, const std::string &value) {
    for (auto &[key, old] : entries_)
#ifdef _WIN32
        if (_stricmp(key.c_str(), name.c_str()) == 0) {
#else
        if (key == name) {
#endif
            old = value;
            return;
        }
#ifdef _WIN32
    std::string upper = name;  // os.environ keeps upper case names on Windows
    for (char &c : upper)
        if (c >= 'a' && c <= 'z') c = char(c - 'a' + 'A');
    entries_.emplace_back(upper, value);
#else
    entries_.emplace_back(name, value);
#endif
}

void Environment::setDefault(const std::string &name, const std::string &value) {
    if (!contains(name)) set(name, value);
}

void Environment::erase(const std::string &name) {
    entries_.erase(std::remove_if(entries_.begin(), entries_.end(),
                                  [&](const auto &entry) {
#ifdef _WIN32
                                      return _stricmp(entry.first.c_str(), name.c_str()) == 0;
#else
                                      return entry.first == name;
#endif
                                  }),
                   entries_.end());
}

Environment baseEnvironment(const Environment &from) {
    Environment base;
    for (const auto &[key, value] : from.entries())
        if (key.compare(0, 5, "PORT_") != 0) base.set(key, value);
    base.erase("CONKER_RECORDING_FD");
    base.erase("CONKER_READY_FD");
    base.erase("CONKER_FRONT_FD");
    base.erase("CONKER_MONITOR_FILE");  // the launcher sets it itself, in ordinary play only
    base.erase("CONKER_AUDIO_MUTED");  // the launcher sets these two itself
    base.erase("CONKER_NEXT_START");
    base.erase("CONKER_RUNNING_VALUES");
    base.erase("CONKER_EVERY_REFRESH");  // the launcher sets it itself, for a modern control
    base.erase("CONKER_FAST_CAMERA");    // and this one
    base.erase("CONKER_TEXTURE_PACKS");  // the launcher sets these four for RT64 play only
    base.erase("CONKER_TEXTURE_PACK");
    base.erase("CONKER_TEXTURE_PACK_TEXT_ONLY");
    base.erase("CONKER_TEXTURE_PACK_CONVERT");
    base.erase("CONKER_SHARP_TEXT");  // and these two
    base.erase("CONKER_SHARP_TEXT_ROM");
    return base;
}

void applyGroup(StartOptions &options, bool recording) {
#ifdef _WIN32
    (void)recording;
    joinLauncherJob();
    options.newGroup = true;  // CREATE_NEW_PROCESS_GROUP
#else
    options.newGroup = recording;
#endif
}

// --- stop and statuses ---

bool stop(Child *child, Channel *quit, const Graces &graces) {
    if (!child || !child->valid() || child->poll()) return true;
    try {
        if (!quit || !quit->valid())
            child->terminate();
        else
            quit->sendAll("quit", 4);  // a broken channel is ignored
        child->wait(graces.stopWait);
    } catch (...) {  // Ctrl+C too: the child must not outlive the launcher.
        child->kill();
        bool ended = true;
        try {
            child->wait(graces.killWait);
        } catch (const TimeoutExpired &) {
            ended = false;
        }
        try {
            throw;
        } catch (const TimeoutExpired &) {
            return ended;
        }
    }
    return true;
}

Status gameStatus(Status status, bool windowClosed) {
#ifndef _WIN32
    if (windowClosed && status == -15) return 0;  // SIGTERM
#else
    (void)windowClosed;
#endif
    return status;
}

bool successful(Status status) {
#ifdef _WIN32
    return status == 0;
#else
    return status == 0 || status == -13;  // SIGPIPE
#endif
}

namespace {
RunResult collect(Child &child, const StartOptions &options, double timeout);
}  // namespace

RunResult run(StartOptions options, double timeout) {
    options.captureStdout = true;  // stderr as the caller chose: inherited (check_output), captured, or into stdout
    Child child = Child::start(options);
    // communicate() without input closes a piped stdin at once.
    if (child.stdinWriter().valid()) child.stdinWriter().close();
    try {
        return collect(child, options, timeout);
    } catch (...) {
        // Python's run: kill the child and wait for it, also after Ctrl+C, before the error goes on.
        child.kill();
        for (;;) {
            try {
                child.wait();
                break;
            } catch (const Interrupted &) {
            }
        }
        throw;
    }
}

namespace {

RunResult collect(Child &child, const StartOptions &options, double timeout) {
    RunResult result{};
    // Read both pipes while waiting, as communicate() does, so that a full pipe cannot stop the child.
    double end = monotonic() + timeout;
    char buffer[4096];
    Channel *pipes[2] = {&child.stdoutReader(), &child.stderrReader()};
    std::string *texts[2] = {&result.out, &result.err};
    for (;;) {
        bool open = false;
        for (int i = 0; i < 2; i++) {
            Channel &pipe = *pipes[i];
            if (!pipe.valid()) continue;
            open = true;
            while (pipe.readable(0)) {
                std::size_t n = pipe.recv(buffer, sizeof(buffer));
                if (!n) {
                    pipe.close();
                    break;
                }
                texts[i]->append(buffer, n);
            }
        }
        if (!open) break;
        double left = end - monotonic();
        if (left <= 0) {
            throw TimeoutExpired("Command '" + options.command.at(0) + "' timed out after " +
                                 std::to_string(timeout) + " seconds");
        }
        Interrupts::check();
        // Wait for either pipe, a short time each, so that both stay drained.
        for (auto *pipe : pipes)
            if (pipe->valid() && pipe->readable(std::min(left, 0.01))) break;
    }
    result.status = child.wait(std::max(end - monotonic(), 0.0));
    return result;
}

}  // namespace

// --- Ctrl+C ---

namespace {
std::atomic<bool> gRecording{false}, gStop{false}, gInterrupted{false};
std::atomic<std::thread::id> gOwner{std::thread::id()};  // the thread that gets Interrupted
}  // namespace

void Interrupts::deliver() {
    if (gRecording.load() && !gStop.load())
        gStop.store(true);
    else
        gInterrupted.store(true);
}
bool Interrupts::stopRequested() { return gStop.load(); }
bool Interrupts::interrupted() { return gInterrupted.load(); }
// Python raises KeyboardInterrupt once for each Ctrl+C, and only in the main thread. The cleanup after it (stop and its
// waits) runs undisturbed.
void Interrupts::check() {
    if (std::this_thread::get_id() != gOwner.load()) return;
    if (gInterrupted.exchange(false)) throw Interrupted();
}

void *installInterruptHandler(bool recording);  // posix.cpp, win32.cpp: returns what restoreInterruptHandler gives back
void restoreInterruptHandler(void *previous);

struct Interrupts::Saved {
    bool recording, stop;
    std::thread::id owner;
    void *handler;
};

Interrupts::Interrupts(bool recording)
    : saved_(new Saved{gRecording.load(), gStop.load(), gOwner.load(), nullptr}) {
    gRecording.store(recording);
    gStop.store(false);
    // Inside another Interrupts, a Ctrl+C that no wait has taken yet stays pending, and the first check() of this
    // one throws: in Python the KeyboardInterrupt comes before the with block (play's recording_interrupts). The
    // first Interrupts starts with clear flags.
    if (saved_->owner == std::thread::id()) gInterrupted.store(false);
    gOwner.store(std::this_thread::get_id());
    saved_->handler = installInterruptHandler(recording);
}

Interrupts::~Interrupts() {
    restoreInterruptHandler(saved_->handler);
    gRecording.store(saved_->recording);
    gStop.store(saved_->stop);
    // A Ctrl+C that interrupts and that no wait has taken yet stays pending for the outer owner, as Python's
    // KeyboardInterrupt goes on after an inner handler is given back. One Ctrl+C gives one Interrupted.
    gOwner.store(saved_->owner);
}

// --- Text ---

// Joins the arguments into one Windows command line. Microsoft's rule ("Parsing C command-line arguments")
// splits the text into the same list again: backslashes are special only directly before a double quote. The first
// argument, the program, has a simpler rule: there the text is the same only for a path without a double quote.
std::string list2cmdline(const std::vector<std::string> &arguments) {
    std::string text;
    for (std::size_t index = 0; index < arguments.size(); ++index) {
        const std::string &argument = arguments[index];
        const bool quoted = argument.empty() || argument.find_first_of(" \t") != std::string::npos;

        if (index > 0) {
            text += ' ';
        }
        if (quoted) {
            text += '"';
        }

        // Each step copies one run of backslashes (often empty) and the character after it.
        std::size_t position = 0;
        while (position < argument.size()) {
            const std::size_t run_start = position;
            while (position < argument.size() && argument[position] == '\\') {
                ++position;
            }
            const std::size_t run_length = position - run_start;
            const bool at_end = position == argument.size();
            const bool before_literal_quote = !at_end && argument[position] == '"';
            const bool before_closing_quote = at_end && quoted;

            text.append(run_length, '\\');
            if (before_literal_quote || before_closing_quote) {
                text.append(run_length, '\\');
            }
            if (before_literal_quote) {
                text += '\\';
            }
            if (!at_end) {
                text += argument[position];
                ++position;
            }
        }

        if (quoted) {
            text += '"';
        }
    }
    return text;
}

std::string decodeReplace(const std::string &bytes) {
    static const char replacement[] = "\xEF\xBF\xBD";
    std::string out;
    std::size_t i = 0, n = bytes.size();
    auto at = [&](std::size_t k) { return static_cast<unsigned char>(bytes[k]); };
    while (i < n) {
        unsigned char b = at(i);
        if (b < 0x80) {
            out += char(b);
            i++;
            continue;
        }
        int need;
        unsigned char low = 0x80, high = 0xBF;  // the range of the second byte
        if (b >= 0xC2 && b <= 0xDF) {
            need = 1;
        } else if (b >= 0xE0 && b <= 0xEF) {
            need = 2;
            if (b == 0xE0) low = 0xA0;
            if (b == 0xED) high = 0x9F;
        } else if (b >= 0xF0 && b <= 0xF4) {
            need = 3;
            if (b == 0xF0) low = 0x90;
            if (b == 0xF4) high = 0x8F;
        } else {
            out += replacement;
            i++;
            continue;
        }
        std::size_t j = i + 1;
        int got = 0;
        while (got < need && j < n) {
            unsigned char c = at(j);
            unsigned char lo = got == 0 ? low : 0x80, hi = got == 0 ? high : 0xBF;
            if (c < lo || c > hi) break;
            j++;
            got++;
        }
        if (got == need)
            out.append(bytes, i, j - i);
        else
            out += replacement;  // one for the whole invalid part (the rule at decodeReplace in proc.h)
        i = j;
    }
    return out;
}

// --- The RT64 game ---

std::string readReason(Channel &ready, const Graces &graces) {
    ready.setTimeout(graces.reason);
    std::string reason;
    try {
        while (reason.size() < MAX_REASON) {
            std::string part = ready.recv(MAX_REASON - reason.size());
            if (part.empty()) break;
            reason += part;
        }
    } catch (const ChannelTimeout &) {
    } catch (const ConnectionReset &) {
    }
    return decodeReplace(reason);
}

std::string failedStart(Child &game, const std::string &error, const Graces &graces) {
    return stop(&game, nullptr, graces) ? error : error + ". " + NOT_ENDED;
}

namespace {
std::string errorText(const std::exception &error) {
    if (dynamic_cast<const OsError *>(&error)) return error.what();
    if (auto *system = dynamic_cast<const std::system_error *>(&error))
        return osErrorText(system->code().value(), "");
    return error.what();
}
}  // namespace

Child startVulkan(StartOptions options, ChannelPair &ready, const Graces &graces) {
    options.env.set("CONKER_READY_FD", ready.b.number());
    options.inherit.push_back(ready.b.native());
    Child game = Child::start(options);
    ready.b.close();
    std::string error;
    try {
        ready.a.setTimeout(graces.ready);
        std::string first = ready.a.recv(1);
        if (first == "E")
            error = readReason(ready.a, graces);
        else if (first != "1")
            error = "the Vulkan presenter closed before it was ready";
        else
            return game;
    } catch (const ChannelTimeout &timeout) {
        error = timeout.what();
    } catch (const std::system_error &failure) {
        error = errorText(failure);
    } catch (...) {
        // Ctrl+C (Interrupted) or another error: the caller never gets the game, so it ends here.
        stop(&game, nullptr, graces);
        throw;
    }
    throw StartError(failedStart(game, error, graces));
}

std::pair<std::int32_t, std::int32_t> readView(Channel &ready, Child &game, const Graces &graces) {
    std::string error;
    try {
        std::string data;
        while (data.size() < 8) {
            std::string part = ready.recv(8 - data.size());
            if (part.empty()) throw StartError("the game closed before it reported its view");
            data += part;
        }
        auto word = [&](int k) {
            std::uint32_t v = 0;
            for (int i = 3; i >= 0; i--) v = v << 8 | static_cast<unsigned char>(data[k + i]);
            return static_cast<std::int32_t>(v);
        };
        return {word(0), word(4)};
    } catch (const StartError &failure) {
        error = failure.what();
    } catch (const ChannelTimeout &timeout) {
        error = timeout.what();
    } catch (const std::system_error &failure) {
        error = errorText(failure);
    }
    throw StartError(failedStart(game, error, graces));
}

PlayWindow::PlayWindow(Child &game, Channel &channel, const Graces &graces)
    : game_(game), channel_(channel), graces_(graces) {
    channel_.setTimeout(0.0);
}

void PlayWindow::listen() {
    try {
        for (;;) {
            std::size_t left = 2 + MAX_REASON - received_.size();
            if (!left) break;
            std::string part = channel_.recv(left);
            if (part.empty()) break;
            received_ += part;
        }
    } catch (const ChannelTimeout &) {
    } catch (const ConnectionReset &) {
    }
    std::size_t e = received_.find('E');
    std::string before = received_.substr(0, e);
    if (e != std::string::npos && !deadline_) deadline_ = monotonic() + graces_.error;
    closed_ = before.find('Q') != std::string::npos;
    reason_ = e == std::string::npos ? "" : decodeReplace(received_.substr(e + 1, MAX_REASON));
}

std::optional<Status> PlayWindow::poll() {
    if (auto status = game_.poll()) return status;
    if (!closed_) listen();
    if (closed_) return 0;
    if (deadline_ && monotonic() >= *deadline_) throw GameEnded("the game reported an error but did not end");
    return std::nullopt;
}

}  // namespace launcher::proc
