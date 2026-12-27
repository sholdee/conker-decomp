#include "launcher/player_save.h"

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <ctime>
#include <exception>
#include <random>

#include "files.h"

#ifdef _WIN32
#include <windows.h>
#else
#include <csignal>
#include <fcntl.h>
#include <pthread.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

namespace launcher {
namespace save {

namespace fs = std::filesystem;

std::recursive_mutex &stderrLock() {
    static std::recursive_mutex lock;
    return lock;
}
using Clock = std::chrono::steady_clock;
using String = fs::path::string_type;

namespace {

// The blocks of the game settings and of the multiplayer settings. The game has one copy of each, writes it in order and
// resets it to the defaults if its checksum fails. It writes a story save to a free place and keeps the one before it.
struct Blocks {
    int start, stop;
};
constexpr Blocks SETTINGS[] = {{0, 4}, {0x44, 0x52}};

std::string text(const fs::path &path) { return paths::text(path); }
std::string name(const fs::path &path) { return paths::text(path.filename()); }
fs::path withName(const fs::path &path, const String &name) { return path.parent_path() / name; }

String operator+(const String &left, const char *right) {
    String out = left;
    for (; *right; ++right) out.push_back(static_cast<String::value_type>(*right));
    return out;
}

std::string bytes(const Image &image) { return std::string(image.begin(), image.end()); }

// Python's str() of a number of seconds: 5 for 5, 0.25 for 0.25.
std::string seconds(double value) {
    char buffer[32];
    std::snprintf(buffer, sizeof buffer, "%g", value);
    return buffer;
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
    std::strftime(buffer, sizeof buffer, "%Y%m%d-%H%M%S", &local);
    return buffer;
}

void stderrReport(const std::string &line) {
    std::lock_guard<std::recursive_mutex> hold(stderrLock());
    // A closed terminal must not stop the save. Python ignores SIGPIPE and catches the error. Here the signal is held
    // back for this write only, so that the process keeps its own setting (the game inherits it).
#ifndef _WIN32
    sigset_t pipe, old;
    sigemptyset(&pipe);
    sigaddset(&pipe, SIGPIPE);
    pthread_sigmask(SIG_BLOCK, &pipe, &old);
#endif
    std::fputs((line + "\n").c_str(), stderr);
    std::fflush(stderr);
#ifndef _WIN32
    sigset_t pending;
    if (!sigismember(&old, SIGPIPE) && sigpending(&pending) == 0 && sigismember(&pending, SIGPIPE)) {
        int number;
        sigwait(&pipe, &number);
    }
    pthread_sigmask(SIG_SETMASK, &old, nullptr);
#endif
}

bool lowerEndsWith(const String &name, const char *end) {
    size_t size = std::char_traits<char>::length(end);
    if (name.size() < size) return false;
    for (size_t i = 0; i < size; ++i) {
        auto c = name[name.size() - size + i];
        if (c >= 'A' && c <= 'Z') c = c - 'A' + 'a';
        if (c != static_cast<String::value_type>(end[i])) return false;
    }
    return true;
}

bool samePath(const fs::path &a, const fs::path &b) {
#ifdef _WIN32
    // pathlib compares Windows paths without case.
    std::wstring x = a.native(), y = b.native();
    if (x.size() != y.size()) return false;
    for (size_t i = 0; i < x.size(); ++i)
        if (towlower(x[i]) != towlower(y[i])) return false;
    return true;
#else
    return a.native() == b.native();
#endif
}

// The lexical parents of a path, as Path.parents.
std::vector<fs::path> parents(const fs::path &path) {
    std::vector<fs::path> out;
    fs::path at = path;
    while (true) {
        fs::path up = at.parent_path();
        if (up.empty()) {
            if (at != fs::path(".")) out.push_back(".");
            break;
        }
        if (up == at) break;
        out.push_back(up);
        at = up;
    }
    return out;
}

#ifndef _WIN32
// The SIGINT handler of finish() and the SIGTERM and SIGHUP handler of the thread that waits for them.
std::atomic<bool> offeredFlag{false}, givenUpFlag{false};
void interrupt(int) { givenUpFlag = givenUpFlag || offeredFlag; }
int signalWrite = -1;
void caught(int number) {
    int saved = errno;
    unsigned char byte = static_cast<unsigned char>(number);
    if (signalWrite >= 0 && ::write(signalWrite, &byte, 1) < 0) {
    }
    errno = saved;
}
#else
std::atomic<bool> offeredFlag{false}, givenUpFlag{false}, finishingFlag{false};
// Set once, by connect(). finish() must not call SetConsoleCtrlHandler: while the console closes, Windows can hold its
// lock of the handler list until the session's handler returns, and that one waits for finish()
// (launcher/session_signals.h).
BOOL WINAPI interrupt(DWORD event) {
    if (event != CTRL_C_EVENT || !finishingFlag) return FALSE;
    givenUpFlag = givenUpFlag || offeredFlag;
    return TRUE;
}
#endif

}  // namespace

Image blank() {
    Image image;
    image.fill(0xff);
    return image;
}

std::string reason(const std::exception &error) {
    if (auto os = dynamic_cast<const OsError *>(&error)) {
#ifdef EDQUOT
        if (os->errnum == EDQUOT) return "the disk is full. Free some space";
#endif
        if (os->errnum == ENOSPC) return "the disk is full. Free some space";
    }
    return error.what();
}

std::optional<Image> readImage(const fs::path &path) {
    auto read = files::read(path, SIZE + 1);
    if (!read) return std::nullopt;
    if (read->data.size() != SIZE)
        throw SaveError("it has " + std::to_string(read->size) + " bytes, not " + std::to_string(SIZE));
    if (std::all_of(read->data.begin(), read->data.end(), [](char c) { return c == 0; }))
        throw SaveError("it has only zeros");  // A power loss can leave this on some file systems. No save looks so.
    Image image;
    std::copy(read->data.begin(), read->data.end(), image.begin());
    return image;
}

fs::path resolve(const fs::path &path) { return files::resolve(path); }

bool ownCopy(const fs::path &path, const paths::Env &env) {
    if (lowerEndsWith(path.filename().native(), ".sloprano64.bak") ||
        lowerEndsWith(path.filename().native(), ".sloprano64.tmp"))
        return true;
    fs::path save;
    try {
        save = paths::playerSave(env);
    } catch (const PathError &) {
        return false;  // no default place
    }
    for (const char *end : {".bak", ".tmp"}) {
        fs::path own = withName(save, save.filename().native() + end);
        if (samePath(path, files::resolve(own)) || files::samefile(path, own)) return true;
    }
    return false;
}

// ChildEnd and the launcher's end of the channel.

#ifdef _WIN32
ChildEnd &ChildEnd::operator=(ChildEnd &&other) noexcept {
    if (this != &other) {
        close();
        handle_ = other.handle_;
        other.handle_ = -1;
    }
    return *this;
}

void ChildEnd::close() {
    if (handle_ != -1) CloseHandle(reinterpret_cast<HANDLE>(handle_));
    handle_ = -1;
}

bool ChildEnd::send(const void *data, std::size_t size) {
    DWORD done = 0;
    return WriteFile(reinterpret_cast<HANDLE>(handle_), data, static_cast<DWORD>(size), &done, nullptr) &&
           done == size;
}
#else
ChildEnd &ChildEnd::operator=(ChildEnd &&other) noexcept {
    if (this != &other) {
        close();
        handle_ = other.handle_;
        other.handle_ = -1;
    }
    return *this;
}

void ChildEnd::close() {
    if (handle_ >= 0) ::close(static_cast<int>(handle_));
    handle_ = -1;
}

bool ChildEnd::send(const void *data, std::size_t size) {
    const char *at = static_cast<const char *>(data);
    while (size) {
        ssize_t n = ::send(static_cast<int>(handle_), at, size, MSG_NOSIGNAL);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return false;
        at += n;
        size -= n;
    }
    return true;
}
#endif

namespace {

// The launcher's end: a stream socket on Linux and the Mac, a named pipe in byte mode on Windows (oschannel.socket_pair).
class Channel {
public:
    enum Result { Data, Timeout, End };

    // Returns the game's end.
    ChildEnd open() {
#ifdef _WIN32
        std::random_device random;
        wchar_t name[80];
        swprintf(name, 80, L"\\\\.\\pipe\\sloprano64-%08x%08x%08x%08x", random(), random(), random(), random());
        HANDLE server = CreateNamedPipeW(name, PIPE_ACCESS_DUPLEX | FILE_FLAG_FIRST_PIPE_INSTANCE,
                                         PIPE_REJECT_REMOTE_CLIENTS, 1, 65536, 65536, 0, nullptr);
        if (server == INVALID_HANDLE_VALUE)
            throw OsError("[WinError " + std::to_string(GetLastError()) + "] cannot make the save channel", EINVAL,
                          static_cast<int>(GetLastError()));
        HANDLE client = CreateFileW(name, GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
        if (client == INVALID_HANDLE_VALUE) {
            DWORD error = GetLastError();
            CloseHandle(server);
            throw OsError("[WinError " + std::to_string(error) + "] cannot open the save channel", EINVAL,
                          static_cast<int>(error));
        }
        handle_ = server;
        return ChildEnd(reinterpret_cast<std::intptr_t>(client));
#else
        int pair[2];
        if (::socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, pair) != 0) files::raiseErrno(errno);
        fd_ = pair[0];
        return ChildEnd(pair[1]);
#endif
    }

    ~Channel() { close(); }

    void close() {
#ifdef _WIN32
        if (handle_ != INVALID_HANDLE_VALUE) CloseHandle(handle_);
        handle_ = INVALID_HANDLE_VALUE;
#else
        if (fd_ >= 0) ::close(fd_);
        fd_ = -1;
#endif
    }

    // recv(4096) after settimeout(timeout): Data with the bytes, Timeout if nothing came, End if the game's end closed.
    Result recv(std::string &out, double timeout) {
        out.clear();
#ifdef _WIN32
        auto end = Clock::now() + std::chrono::duration<double>(timeout);
        while (true) {
            DWORD available = 0;
            if (!PeekNamedPipe(handle_, nullptr, 0, nullptr, &available, nullptr)) return End;
            if (available) break;
            if (Clock::now() >= end) return Timeout;
            Sleep(1);
        }
        char buffer[4096];
        DWORD got = 0;
        if (!ReadFile(handle_, buffer, sizeof buffer, &got, nullptr) || got == 0) return End;
        out.assign(buffer, got);
        return Data;
#else
        pollfd wait{fd_, POLLIN, 0};
        int ready;
        do {
            ready = ::poll(&wait, 1, static_cast<int>(timeout * 1000));
        } while (ready < 0 && errno == EINTR);
        if (ready == 0) return Timeout;
        char buffer[4096];
        ssize_t got;
        do {
            got = ::recv(fd_, buffer, sizeof buffer, MSG_DONTWAIT);
        } while (got < 0 && errno == EINTR);
        if (got < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) return Timeout;
        if (got <= 0) return End;  // ConnectionResetError counts as the end
        out.assign(buffer, got);
        return Data;
#endif
    }

private:
#ifdef _WIN32
    HANDLE handle_ = INVALID_HANDLE_VALUE;
#else
    int fd_ = -1;
#endif
};

}  // namespace

struct PlayerSave::State : std::enable_shared_from_this<State> {
    Options options;
    fs::path given, path, older, fresh;
    std::optional<fs::path> link;
    std::unique_ptr<files::Lock> lock;
    std::string notice;

    mutable std::mutex mutex;  // the fields below, between the thread and the caller
    Image image{}, written{};
    std::optional<Image> start;
    std::optional<int> last;
    std::optional<std::string> failure;  // reason() of the error of the last try
    bool olderFailed = false;
    std::string loss;

    Channel channel;
    std::thread thread;
    // The session's signal thread (launcher/session_signals.h) reads it in finish() while play connects the save.
    std::atomic<bool> connected{false};
    bool closed = false;
    std::atomic<bool> ending{false};
    bool done = false;  // the thread ended (under mutex)
    std::condition_variable doneSignal;
    bool givenUp = false;
    std::mutex finishing;
    // After Ctrl+C ended the wait, the thread is left alone and may still write. Python releases the lock then, and
    // its thread can later replace the save of the next game. Here the thread keeps the lock until it stops, and each
    // rename checks abandoned first. A rename that passed this check before Ctrl+C still ends; no later one starts.
    std::atomic<bool> abandoned{false};
    bool leftAlone = false;  // closeAll left the thread, which then releases the lock (under mutex)

    std::vector<int> signals;  // the signals that this save catches
    std::thread watcher;
    int signalRead = -1;

    void report(const std::string &line) const {
        try {
            if (options.report)
                options.report(line);
            else
                stderrReport(line);
        } catch (...) {
        }
    }

    // The file rules.

    std::string copyWords() const {
        if (link) {
            // The second one is from the time before the link.
            for (const fs::path &copy : {older, withName(*link, link->filename().native() + ".bak")}) {
                try {
                    if (readImage(copy)) return ". An older copy is " + text(copy);
                } catch (const OsError &) {
                } catch (const SaveError &) {
                }
            }
        }
        return "";
    }

    void checkLinks() {
        std::vector<std::pair<fs::path, fs::path>> missing;
        for (const fs::path &up : parents(given))
            if (files::isSymlink(up) && !files::exists(up)) missing.emplace_back(up, files::resolve(up));
        if (link && !files::isDir(path.parent_path())) missing.emplace_back(given, path.parent_path());
        if (!missing.empty())
            throw SaveError("the link " + text(missing[0].first) + " needs the folder " + text(missing[0].second) +
                            ", which does not exist" + copyWords());
    }

    // Make the folder and its parents, and make their names survive a power loss.
    static void makeFolder(const fs::path &folder) {
        if (!files::isDir(folder)) {
            fs::path parent = folder.parent_path();
            if (parent != folder && !parent.empty()) makeFolder(parent);
            files::makeFolder(folder);
            files::flushFolder(parent.empty() ? fs::path(".") : parent);
        }
    }

    std::string stamp() const { return options.stamp ? options.stamp() : localStamp(); }

    std::string moveAside(const fs::path &file, const std::string &why) {
        String base = file.filename().native() + ".damaged-";
        for (char c : stamp()) base.push_back(static_cast<String::value_type>(c));
        fs::path aside = withName(file, base);
        for (int n = 2; files::lexists(aside); ++n)  // two starts in one second: a rename would delete the first file
            aside = withName(file, base + ("-" + std::to_string(n)).c_str());
        files::rename(file, aside);
        report(why + ". The launcher moved it to " + name(aside) + ".");
        return name(aside);
    }

    // Read the default file. Never start blank without a message if a copy or a damaged file says that a save
    // existed, also if an earlier start stopped at any step of this repair.
    std::optional<Image> load() {
        std::optional<Image> current, copy;
        std::optional<std::string> damage;
        try {
            current = readImage(path);
        } catch (const SaveError &error) {
            if (link) throw SaveError(text(path) + ": " + error.what() + copyWords());
            damage = error.what();
        }
        try {
            copy = readImage(older);
        } catch (const OsError &error) {
            moveAside(older, "The older copy " + text(older) + " is damaged: " + error.what());
        } catch (const SaveError &error) {
            moveAside(older, "The older copy " + text(older) + " is damaged: " + error.what());
        }
        if (current) return current;
        if (copy) files::writeNew(fresh, bytes(*copy), older, options.fault);  // A full disk keeps the damaged file.
        std::string rest;
        const std::string folder = text(path.parent_path());
        if (damage) {
            std::string aside = moveAside(path, "The save " + text(path) + " is damaged: " + *damage);
            notice = "Your save was damaged";
            rest = " The damaged file is now " + aside + " in " + folder + ".";
        } else if (copy || link || damagedBeside()) {
            report("The save " + text(path) + " is missing.");
            notice = "Your save was missing";
            if (copy)
                rest = " To start again with an empty save, close the game, then move or delete both " + name(path) +
                       " and " + name(older) + " in " + folder + ".";
            else if (link)
                rest = " " + text(*link) + " is a link to " + text(path) + ".";
            else
                rest = " A damaged file is still in " + folder + ".";
        } else {
            return std::nullopt;  // the first start
        }
        if (!copy) {
            std::string words = copyWords();
            words = words.rfind(". ", 0) == 0 ? words.substr(2) : words;
            if (words.empty()) words = "There is no older copy";
            report(words + ". The game starts with a blank save.");
            notice += !copyWords().empty() ? ". " + words : ", and there is no older copy";
            notice += ". The game starts with an empty save." + rest;
        } else {
            files::replace(fresh, path);
            report("The game starts with the older copy, " + name(older) + ".");
            std::string progress = damage ? " You can lose the progress of the last session." : "";
            notice += ". The game starts with the older copy." + progress + rest;
        }
        return copy;
    }

    bool damagedBeside() const {
        String start = path.filename().native() + ".";
        String mark = String() + ".damaged-";
        for (const String &entry : files::listdir(path.parent_path()))
            if (entry.rfind(start, 0) == 0 && entry.find(mark) != String::npos) return true;
        return false;
    }

    // The writer.

    void failed(const std::exception &error) {
        if (abandoned) return;  // The loss is told already, and nobody waits for this text.
        std::string why = reason(error);
        bool first;
        {
            std::lock_guard<std::mutex> hold(mutex);
            first = !failure;
            failure = why;
        }
        if (first)
            report("Cannot write the save " + text(path) + ": " + why + ". The launcher tries again every " +
                   seconds(options.retry) + " seconds and when the game ends.");
    }

    // The image to write. Settings that the game did not finish writing keep their old bytes.
    Image whole() const {
        std::lock_guard<std::mutex> hold(mutex);
        Image out = image;
        for (const Blocks &blocks : SETTINGS) {
            if (last && *last >= blocks.start && *last < blocks.stop - 1)
                std::copy(written.begin() + blocks.start * 8, written.begin() + blocks.stop * 8,
                          out.begin() + blocks.start * 8);
        }
        return out;
    }

    // Rename the new file to its place, unless Ctrl+C ended the wait. False then: the new file goes, and nothing changes.
    bool publish(const fs::path &place) {
        if (abandoned) {
            try {
                files::unlinkMissingOk(fresh);
            } catch (const std::exception &) {
            }
            return false;
        }
        if (options.fault) options.fault("rename");  // tests: a rename that passed the check while Ctrl+C comes
        files::replace(fresh, place);
        return true;
    }

    // Write the image if it changed. False after an error: the old file is still whole.
    bool write() {
        if (abandoned) return false;
        Image next = whole();
        if (next != written) {
            std::optional<Image> first;
            {
                std::lock_guard<std::mutex> hold(mutex);
                first = start;
            }
            if (first) {
                // The older copy is the save as this game found it, so it stays useful through a long session.
                try {
                    files::writeNew(fresh, bytes(*first), path, options.fault);
                    if (!publish(older)) return false;
                    std::lock_guard<std::mutex> hold(mutex);
                    start.reset();
                } catch (const OsError &error) {  // The newest save matters more. The next write tries the copy again.
                    if (abandoned) return false;
                    if (!olderFailed)
                        report("Cannot write the older copy " + text(older) + ": " + reason(error) +
                               ". The launcher still writes the save.");
                    olderFailed = true;
                }
            }
            try {
                files::writeNew(fresh, bytes(next), path, options.fault);
                if (!publish(path)) return false;
            } catch (const OsError &error) {
                failed(error);
                return false;
            }
            written = next;
        }
        bool hadFailure;
        {
            std::lock_guard<std::mutex> hold(mutex);
            // A rename that passed its check before Ctrl+C ended the wait still ends. Then close() told the loss
            // already, and lost() must keep telling it: the reset below would clear it.
            if (abandoned) return false;
            hadFailure = failure.has_value();
            failure.reset();
        }
        // After a give-up close() told the loss already, and no report runs after close() returns.
        if (hadFailure && !abandoned) report("The save " + text(path) + " is written.");
        return true;
    }

    // Write, and turn any error into a failed try.
    bool attempt() {
        try {
            return write();
        } catch (const std::exception &error) {
            failed(error);
            return false;
        }
    }

    // Read until the game's end closes. No error of the file stops this loop, because the game would then wait.
    void follow() {
        std::string data, part;
        std::optional<Clock::time_point> due;  // the time of the next write
        while (true) {
            bool end = ending;
            Channel::Result got = channel.recv(part, end ? 0 : options.quiet);
            if (got == Channel::Timeout) {
                if (end) break;
                if (due && Clock::now() >= *due)
                    due = attempt() ? std::nullopt
                                    : std::optional<Clock::time_point>(
                                          Clock::now() + std::chrono::duration_cast<Clock::duration>(
                                                             std::chrono::duration<double>(options.retry)));
                continue;
            }
            if (got == Channel::End) break;
            data += part;
            size_t at = 0;
            {
                std::lock_guard<std::mutex> hold(mutex);
                for (; data.size() - at >= MESSAGE; at += MESSAGE) {
                    last = static_cast<unsigned char>(data[at]);
                    std::copy(data.begin() + at + 1, data.begin() + at + MESSAGE, image.begin() + *last * 8);
                }
            }
            data.erase(0, at);
            due = Clock::time_point::min();
        }
        if (!data.empty() && !abandoned)  // no report after close() returned
            report("The game ended in the middle of a block. The save does not have it (" +
                   std::to_string(data.size()) + " of " + std::to_string(MESSAGE) + " bytes arrived).");
        attempt();
        bool release;
        {
            std::lock_guard<std::mutex> hold(mutex);
            done = true;
            release = leftAlone;
            doneSignal.notify_all();
        }
        if (release) lock.reset();  // The next game can now use the save.
    }

    // Wait for the last write. Ctrl+C does not stop it. But if the disk does not answer, the player can give up.
    void finish() {
        if (!connected) return;
        std::lock_guard<std::mutex> one(finishing);
        offeredFlag = false;
        givenUpFlag = givenUp;
#ifdef _WIN32
        finishingFlag = true;
#else
        struct sigaction mine {}, previous{};
        mine.sa_handler = interrupt;
        sigemptyset(&mine.sa_mask);
        sigaction(SIGINT, &mine, &previous);
#endif
        ending = true;  // All blocks of the ended game are in the channel already.
        auto limit = Clock::now() + std::chrono::duration_cast<Clock::duration>(
                                        std::chrono::duration<double>(options.lastWait));
        auto step = std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(options.quiet));
        std::unique_lock<std::mutex> hold(mutex);
        while (!done && !givenUpFlag) {
            doneSignal.wait_for(hold, step);
            if (!offeredFlag && Clock::now() >= limit && !done) {
                // Python sets the flag after the text, so a Ctrl+C in between is lost there. Here it counts.
                offeredFlag = true;
                hold.unlock();
                report("The disk does not answer. The last save is not written to " + text(path) +
                       " yet. To end without this save, press Ctrl+C.");
                hold.lock();
            }
        }
        givenUp = givenUpFlag;
        if (!done) {
            failure = "the disk does not answer, and Ctrl+C ended the wait";
            abandoned = true;  // The thread renames nothing more.
        }
        hold.unlock();
#ifdef _WIN32
        finishingFlag = false;
#else
        sigaction(SIGINT, &previous, nullptr);
#endif
    }

    std::string lost(const fs::path *recording) const {
        std::string text;
        Image now;
        {
            std::lock_guard<std::mutex> hold(mutex);
            if (!failure) return "";
            text = "The last save is lost. Cannot write " + paths::text(path) + ": " + *failure;
            now = image;
        }
        try {
            if (recording && readImage(*recording) == std::optional<Image>(now))
                text += ". The recording still has this save. Copy " + paths::text(*recording) + " to " +
                        paths::text(path);
        } catch (const std::exception &) {
        }
        return text;
    }

    // Before SIGTERM or SIGHUP ends the launcher: the last write of the blocks that arrived, and the text of a loss.
    void finishForSignal() {
        finish();
        std::string text = lost(nullptr);
        if (!text.empty()) report(text);
    }

    // The end by SIGTERM or SIGHUP: the last blocks first, then the default end of the signal.
    void endBySignal(int number) {
#ifndef _WIN32
        finishForSignal();
        std::signal(number, SIG_DFL);
        ::kill(::getpid(), number);
#else
        (void)number;
#endif
    }

    // Closing the terminal or ending the desktop session stops the launcher. First let the thread read the blocks that
    // already arrived and write the save.
    void catchSignals() {
#ifndef _WIN32
        for (int number : {SIGTERM, SIGHUP}) {
            struct sigaction current {};
            if (sigaction(number, nullptr, &current) == 0 && !(current.sa_flags & SA_SIGINFO) &&
                current.sa_handler == SIG_DFL)
                signals.push_back(number);
        }
        if (signals.empty()) return;
        int pipe[2];
        if (::pipe(pipe) != 0) {
            signals.clear();
            return;
        }
        for (int fd : pipe) ::fcntl(fd, F_SETFD, FD_CLOEXEC);
        signalRead = pipe[0];
        signalWrite = pipe[1];
        auto self = shared_from_this();
        watcher = std::thread([self] {
            unsigned char number;
            ssize_t got;
            do {
                got = ::read(self->signalRead, &number, 1);
            } while (got < 0 && errno == EINTR);
            if (got != 1) return;
            self->endBySignal(number);
        });
        struct sigaction handler {};
        handler.sa_handler = caught;
        sigemptyset(&handler.sa_mask);
        for (int number : signals) sigaction(number, &handler, nullptr);
#endif
    }

    void releaseSignals() {
#ifndef _WIN32
        for (int number : signals) std::signal(number, SIG_DFL);
        signals.clear();
        if (signalWrite >= 0) {
            ::close(signalWrite);
            signalWrite = -1;
        }
        if (watcher.joinable()) watcher.join();
        if (signalRead >= 0) ::close(signalRead);
        signalRead = -1;
#endif
    }

    void closeAll(const fs::path *recording) {
        finish();  // If Ctrl+C stops this before it catches Ctrl+C, the destructor still closes.
        if (!closed) {
            closed = true;
            bool left;
            {
                std::lock_guard<std::mutex> hold(mutex);
                left = !done && thread.joinable();
                if (left) {
                    // The disk does not answer: leave the thread. It owns the lock and the channel from now on.
                    leftAlone = true;
                    thread.detach();
                }
            }
            if (thread.joinable()) thread.join();
            if (!left) channel.close();
            releaseSignals();
            if (!left) lock.reset();
        }
        std::string text = lost(recording);
        {
            std::lock_guard<std::mutex> hold(mutex);
            loss = text;
        }
        if (!text.empty()) {
            if (std::uncaught_exceptions() == 0) throw SaveError(text);
            report(text);  // Another error is on its way out.
        }
    }
};

PlayerSave::PlayerSave(const fs::path &where, bool repair, Options options) : state_(std::make_shared<State>()) {
    State &s = *state_;
    s.options = std::move(options);
    s.given = paths::pure(where.native());
    if (repair && files::isSymlink(s.given)) s.link = s.given;
    std::string advice = "Choose";
    std::optional<Image> found;
    try {
        s.path = files::resolve(s.given);  // A link keeps its place. The file behind it changes.
        if (!repair && ownCopy(s.path, s.options.env))
            throw SaveError("the launcher itself writes this file. Copy this file to another name first");
        // Beside a file of the player, FILE.bak and FILE.tmp can be the player's own files.
        const char *mark = s.link || !repair ? ".sloprano64" : "";
        String file = s.path.filename().native();
        s.older = withName(s.path, file + mark + ".bak");
        s.fresh = withName(s.path, file + mark + ".tmp");
        if (repair) {
            s.checkLinks();
            State::makeFolder(s.path.parent_path());
        }
        s.lock = std::make_unique<files::Lock>(withName(s.path, file + ".lock"));
        if (!s.lock->take()) {
            advice = "Close the other game, choose";
            throw SaveError("another game uses it");
        }
        // The lock file of an earlier game can open in a folder that takes no new file, or on a full disk.
        files::writeNew(s.fresh, bytes(blank()), s.path, s.options.fault);
        files::unlink(s.fresh);
        found = repair ? s.load() : readImage(s.path);
        if (found && !files::writable(s.path)) throw OsError("the file is read-only", 0);
    } catch (const std::exception &error) {
        s.lock.reset();
        throw SaveError("Cannot use the save " + text(s.given) + ": " + reason(error) + ". " + advice +
                        " another file with --save FILE, or use --no-save --no-record to start with a blank save and keep "
                        "nothing.");
    }
    s.start = found;  // nothing before the first save, and after the older copy has it
    s.image = found ? *found : blank();
    s.written = s.image;
}

PlayerSave::~PlayerSave() {
    // For an end without close(), for example by an exception: the last save still gets written.
    if (!state_->connected || state_->closed) {
        if (!state_->connected) state_->lock.reset();
        return;
    }
    try {
        state_->closeAll(nullptr);
    } catch (const SaveError &error) {
        state_->report(error.what());
    } catch (...) {
    }
}

const fs::path &PlayerSave::path() const { return state_->path; }

Image PlayerSave::image() const {
    std::lock_guard<std::mutex> hold(state_->mutex);
    return state_->image;
}

bool PlayerSave::hasStart() const {
    std::lock_guard<std::mutex> hold(state_->mutex);
    return state_->start.has_value();
}

const std::string &PlayerSave::notice() const { return state_->notice; }

std::string PlayerSave::loss() const {
    std::lock_guard<std::mutex> hold(state_->mutex);
    return state_->loss;
}

ChildEnd PlayerSave::connect(std::map<std::string, std::string> &env) {
    State &s = *state_;
    ChildEnd child = s.channel.open();
    env["PORT_LIVE_SAVE_FD"] = std::to_string(child.number());
    // A movie already has its own copy, start.eep. The first change of this file comes after the game read it.
    if (hasStart()) env.emplace("PORT_LIVE_EEPROM", text(s.path));
    auto self = state_;
    s.thread = std::thread([self] { self->follow(); });  // close() waits for it
    s.connected = true;
#ifdef _WIN32
    static const BOOL taken = SetConsoleCtrlHandler(interrupt, TRUE);
    (void)taken;
#endif
    if (s.options.catchSignals) s.catchSignals();
    return child;
}

std::string PlayerSave::lost(const fs::path *recording) const { return state_->lost(recording); }

void PlayerSave::close(const fs::path *recording) { state_->closeAll(recording); }

void PlayerSave::finishForSignal() { state_->finishForSignal(); }

}  // namespace save
}  // namespace launcher
