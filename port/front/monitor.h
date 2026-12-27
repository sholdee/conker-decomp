// The monitor of the last play: the game opens again on the monitor on which it was last. N64 mode
// (window.cpp) and RT64 play (port/rt64/inproc.cpp) share this file.
//
// The launcher names a small state file in CONKER_MONITOR_FILE, in ordinary play only. Without the variable, nothing
// here reads or writes, and a window opens as SDL places it, in the center of the first monitor. The file is no
// setting: the player does not choose it, and it is of this computer only. It holds one line, "X Y WIDTH HEIGHT NAME",
// with the place, the size and the name that SDL gives the monitor, and nothing else.
//
// SDL's names: the connector through X11 and Xwayland if there is no EDID ("DP-1 27\""), else the model. So two equal
// monitors can have one name, and then the place decides. The number of a monitor is no name: the main monitor is
// always number 0.
#pragma once
#include <SDL.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <optional>
#include <string>
#include <system_error>
#include <thread>
#include <vector>
#include <fcntl.h>
#ifdef _WIN32
#include <io.h>
#include <process.h>
#include <sys/stat.h>
#else
#include <unistd.h>
#endif

struct Monitor {
    std::string name;
    int x = 0, y = 0, width = 0, height = 0;
    bool operator==(const Monitor &o) const {
        return name == o.name && x == o.x && y == o.y && width == o.width && height == o.height;
    }
    bool operator!=(const Monitor &o) const { return !(*this == o); }
};

inline constexpr std::size_t maxMonitorBytes = 512;

// The line of the state file, or empty for a monitor that a line cannot hold.
inline std::string monitorLine(const Monitor &monitor) {
    if (monitor.name.empty() || monitor.name[0] == ' ' ||
        monitor.name.find_first_of(std::string("\r\n\0", 3)) != std::string::npos)
        return {};
    std::string line;
    for (const int number : {monitor.x, monitor.y, monitor.width, monitor.height}) line += std::to_string(number) + " ";
    line += monitor.name + "\n";
    return line.size() <= maxMonitorBytes ? line : std::string();
}

// The monitor of a state file's text, or nothing if the text is not exactly one such line.
inline std::optional<Monitor> parseMonitor(const std::string &text) {
    Monitor monitor;
    int at = 0;
    if (text.empty() || text.back() != '\n') return std::nullopt;
    // At most 9 digits, so that no number is too large for an int.
    const int numbers = std::sscanf(text.c_str(), "%9d %9d %9d %9d %n", &monitor.x, &monitor.y, &monitor.width,
                                    &monitor.height, &at);
    if (numbers != 4 || at <= 0) return std::nullopt;
    monitor.name = text.substr(std::size_t(at), text.size() - 1 - std::size_t(at));
    if (monitor.width <= 0 || monitor.height <= 0 || monitorLine(monitor) != text) return std::nullopt;
    return monitor;
}

// The number of the monitor `last` among those of now, or -1. The name counts first, because the number, the place and
// the size can all change. Of two monitors with this name, the one nearest to the old place.
inline int findMonitor(const std::vector<Monitor> &monitors, const Monitor &last) {
    int found = -1;
    double nearest = 0;
    for (std::size_t i = 0; i < monitors.size(); ++i) {
        if (monitors[i].name != last.name) continue;
        const double dx = double(monitors[i].x) - last.x, dy = double(monitors[i].y) - last.y, away = dx * dx + dy * dy;
        if (found >= 0 && away >= nearest) continue;
        found = int(i);
        nearest = away;
    }
    return found;
}

// Follows the window. It says when the player moved the window to another monitor, so that not each event writes.
class MonitorWatch {
public:
    using Time = std::chrono::steady_clock::time_point;
    static constexpr std::chrono::milliseconds stays{2000};   // Passing over a monitor is no move to it.

    // now: all monitors of the moment, none if all are off. at: the number of the window's monitor, -1 if SDL does not
    // know it. ending: the window closes, so a move counts also if it is new. The result: the monitor of a move, once.
    std::optional<Monitor> look(Time time, const std::vector<Monitor> &now, int at, bool ending = false) {
        // The desktop moves the window only if its own monitor goes away or changes, and that can come a moment later.
        // So the watch then only follows the window, for a time that begins when SDL knows its place. It keeps nothing,
        // because the player moved nothing. Changes of other monitors do not count. The start has no such time.
        // Of two monitors with one name, the other one can get the place of the one that went away. So at each change
        // of the list, such a name counts as gone too.
        auto named = [](const std::vector<Monitor> &all, const Monitor &monitor) {
            return std::count_if(all.begin(), all.end(), [&](const Monitor &m) { return m.name == monitor.name; });
        };
        auto gone = [&](const std::optional<Monitor> &monitor) {
            return monitor && now != last && (named(last, *monitor) > 1 || named(now, *monitor) != 1);
        };
        if (gone(home) || gone(next) || (home && std::find(now.begin(), now.end(), *home) == now.end())) {
            home.reset();
            next.reset();
            lost = true;
        }
        last = now;
        if (at < 0 || std::size_t(at) >= now.size()) return std::nullopt;
        const Monitor &here = now[std::size_t(at)];
        if (!home && lost) settled = time + stays;
        if (!home || time < settled || here == *home) {
            home = here;
            next.reset();
            return std::nullopt;
        }
        if (!next || here != *next) {
            next = here;
            since = time;
        }
        if (!ending && time - since < stays) return std::nullopt;
        home = next;
        next.reset();
        return home;
    }

private:
    std::optional<Monitor> home, next; // where the window is, and where it went if that is not a move yet
    std::vector<Monitor> last; // the list of the last look
    bool lost = false; // its monitor went away or changed, at least once
    Time since{}, settled{};
};

// The state file. All faults together cost one line in the log, never a window, and the game opens as without a file.
class MonitorFile {
public:
    explicit MonitorFile(std::filesystem::path path) : path(std::move(path)) {}

    std::optional<Monitor> read() const {
        std::error_code error;
        const auto kind = std::filesystem::symlink_status(path, error).type();
        if (kind == std::filesystem::file_type::not_found) return std::nullopt;
        std::string text;
        if (kind == std::filesystem::file_type::regular) { // Never open a pipe or a device: that can wait forever.
            std::ifstream file(path, std::ios::binary);
            text.resize(maxMonitorBytes + 1);
            file.read(&text[0], std::streamsize(text.size()));
            text.resize(std::size_t(file.gcount()));
        }
        auto monitor = parseMonitor(text);
        if (!monitor)
            say("The file with the monitor of the last play is not usable. The game opens on the first monitor.");
        return monitor;
    }

    // A new temporary file takes the place of the old file. So the file is always complete, and of two games that write
    // at the same time the last one wins. Its name has the number of this process and the time: an old one of a crash
    // does not matter. False: the file is as before, and the caller tries again. For example, Windows refuses while a
    // second game or a virus scanner has the file open.
    bool write(const Monitor &monitor,
               long long stamp = std::chrono::system_clock::now().time_since_epoch().count()) const {
        const std::string line = monitorLine(monitor);
        if (line.empty()) return false;
        std::error_code error;
        std::filesystem::create_directories(path.parent_path(), error);
        std::filesystem::path part = path;
        // Only a new file: whatever has this name already, also a link or a pipe, is not opened and not removed.
#ifdef _WIN32
        part += "." + std::to_string(_getpid()) + "." + std::to_string(stamp) + ".tmp";
        const int file = _wopen(part.c_str(), _O_WRONLY | _O_CREAT | _O_EXCL | _O_BINARY | _O_NOINHERIT,
                                _S_IREAD | _S_IWRITE);
        if (file >= 0) {
            const bool full = _write(file, line.data(), unsigned(line.size())) == int(line.size());
            const bool good = _close(file) == 0 && full;
#else
        part += "." + std::to_string(getpid()) + "." + std::to_string(stamp) + ".tmp";
        const int file = open(part.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0666);
        if (file >= 0) {
            const bool full = ::write(file, line.data(), line.size()) == ssize_t(line.size());
            const bool good = ::close(file) == 0 && full;
#endif
            if (good) {
                std::filesystem::rename(part, path, error);
                if (!error) return true;
            }
            std::filesystem::remove(part, error);
        }
        say("Cannot write the file with the monitor of this play. The game tries again until it ends.");
        return false;
    }

private:
    void say(const char *text) const {
        if (!said) std::fprintf(stderr, "%s\n", text);
        said = true;
    }
    std::filesystem::path path;
    mutable bool said = false;
};

// The monitor of the game's window. The thread that owns the window calls all of it.
class WindowMonitor {
public:
    WindowMonitor() {
#ifdef _WIN32
        const wchar_t *value = _wgetenv(L"CONKER_MONITOR_FILE");
#else
        const char *value = std::getenv("CONKER_MONITOR_FILE");
#endif
        if (value && *value) file.emplace(std::filesystem::path(value));
    }

    // The place for SDL_CreateWindow, for x and y.
    int place() const {
        if (!file) return SDL_WINDOWPOS_CENTERED;
        const auto last = file->read();
        const auto all = monitors();
        const int at = last && all ? findMonitor(*all, *last) : -1;
        return at < 0 ? SDL_WINDOWPOS_CENTERED : int(SDL_WINDOWPOS_CENTERED_DISPLAY(at));
    }

    // Right after SDL_CreateWindow, and then once for each pass of the window's loop. The first call knows where the
    // window opened, so also a move that comes before the first picture counts. It never waits.
    void pass(SDL_Window *window, MonitorWatch::Time now = std::chrono::steady_clock::now()) {
        if (!file || now < again) return;
        again = now + std::chrono::milliseconds(250);
        look(window, now, false);
        if (unsaved && now >= retry) save(now);
    }

    // A move counts now. Call it before the window closes, and before each message after which the launcher can stop
    // this program at any moment. The game does not run then, so a few short tries do not disturb it.
    void keep(SDL_Window *window, MonitorWatch::Time now = std::chrono::steady_clock::now()) {
        if (!file) return;
        look(window, now, true);
        for (int tries = 0; unsaved && tries < 5; ++tries) {
            if (tries) std::this_thread::sleep_for(std::chrono::milliseconds(10));
            save(now);
        }
    }

private:
    void look(SDL_Window *window, MonitorWatch::Time now, bool ending) {
        const auto all = monitors();
        if (!all) return;
        if (const auto moved = watch.look(now, *all, SDL_GetWindowDisplayIndex(window), ending)) {
            unsaved = moved;
            retry = now;
        }
    }

    // A move is done only when it is in the file.
    void save(MonitorWatch::Time now) {
        if (file->write(*unsaved)) unsaved.reset();
        else retry = now + std::chrono::seconds(5);
    }

    // All monitors, also zero of them. Nothing if SDL does not know one completely: that is no answer.
    static std::optional<std::vector<Monitor>> monitors() {
        std::vector<Monitor> all;
        const int count = SDL_GetNumVideoDisplays();
        if (count < 0) return std::nullopt;
        for (int i = 0; i < count; ++i) {
            const char *name = SDL_GetDisplayName(i);
            SDL_Rect r{};
            if (!name || !*name || SDL_GetDisplayBounds(i, &r) != 0 || r.w <= 0 || r.h <= 0) return std::nullopt;
            all.push_back({name, r.x, r.y, r.w, r.h});
        }
        return all;
    }

    std::optional<MonitorFile> file;
    MonitorWatch watch;
    std::optional<Monitor> unsaved; // the last move, until it is in the file
    MonitorWatch::Time again{}, retry{};
};
