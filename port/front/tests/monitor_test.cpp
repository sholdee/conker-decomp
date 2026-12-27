// The monitor of the last play (monitor.h): the choice among the monitors of now, what counts as a move, and the faults
// of the state file. No window and no SDL video: a stand-in answers for the monitors.
#include <SDL.h>
#include <vector>

namespace FakeSDL {
struct Display {
    const char *name;
    SDL_Rect place;
    int status = 0; // of SDL_GetDisplayBounds
};
static std::vector<Display> displays;
static int count = -2, window = 0; // count: -2 is the number of displays. window: the number of its monitor.
static int number() { return count == -2 ? int(displays.size()) : count; }
static const char *name(int i) { return displays[std::size_t(i)].name; }
static int bounds(int i, SDL_Rect *r) {
    const Display &display = displays[std::size_t(i)];
    if (!display.status) *r = display.place;
    return display.status;
}
static int at(SDL_Window *) { return window; }
}
#define SDL_GetNumVideoDisplays FakeSDL::number
#define SDL_GetDisplayName FakeSDL::name
#define SDL_GetDisplayBounds FakeSDL::bounds
#define SDL_GetWindowDisplayIndex FakeSDL::at
#include "monitor.h"

#include <atomic>
#include <functional>
#include <iterator>
#include <stdexcept>
#include <thread>
#ifndef _WIN32
#include <sys/stat.h>
#endif

#define REQUIRE(x) \
    do { if (!(x)) throw std::runtime_error("line " + std::to_string(__LINE__) + ": " #x); } while (false)

namespace fs = std::filesystem;
using std::chrono::milliseconds;

static const Monitor east{"DP-2 32\"", 2560, 0, 2560, 1440}, west{"DP-1 24\"", 0, 0, 2560, 1440};

static void choice() {
    // The number is not kept: the main monitor is number 0, and it changes.
    REQUIRE(findMonitor({east, west}, west) == 1);
    REQUIRE(findMonitor({west, east}, west) == 0);
    // Not connected: no monitor, also with another monitor at the same place.
    REQUIRE(findMonitor({east}, west) == -1);
    REQUIRE(findMonitor({{"DP-3 27\"", 0, 0, 2560, 1440}}, west) == -1);
    REQUIRE(findMonitor({}, west) == -1);
    // Another resolution, or a scale of 1.25 or 2, also changes the places of the others.
    REQUIRE(findMonitor({east, {west.name, 0, 0, 1920, 1080}}, west) == 1);
    REQUIRE(findMonitor({{west.name, 0, 0, 2048, 1152}, {east.name, 2048, 0, 2560, 1440}}, east) == 1);
    REQUIRE(findMonitor({{west.name, 0, 0, 1280, 720}, {east.name, 1280, 0, 2560, 1440}}, east) == 1);
    // Two monitors with one name: the place decides, in each order, also left of the main monitor.
    const Monitor left{"ACME 27 QHD", -2560, 0, 2560, 1440}, right{"ACME 27 QHD", 0, 0, 2560, 1440};
    REQUIRE(findMonitor({right, left}, left) == 1 && findMonitor({left, right}, left) == 0);
    REQUIRE(findMonitor({right, left}, right) == 0 && findMonitor({left, right}, right) == 1);
    REQUIRE(findMonitor({right, {left.name, -1920, 0, 1920, 1080}}, left) == 1); // nearest
    REQUIRE(findMonitor({right}, left) == 0); // The one that is left is the only monitor with this name.
}

static void text() {
    for (const Monitor &monitor : {east, west, Monitor{"ACME 27 QHD", -2560, -300, 2560, 1440},
                                   Monitor{"Jörg 日本", 0, 0, 1, 1}}) {
        const std::string line = monitorLine(monitor);
        const auto back = parseMonitor(line);
        REQUIRE(back && *back == monitor);
        // Nothing but the place, the size and the name is in the file.
        char want[200];
        std::snprintf(want, sizeof(want), "%d %d %d %d %s\n", monitor.x, monitor.y, monitor.width, monitor.height,
                      monitor.name.c_str());
        REQUIRE(line == want);
        for (std::size_t n = 0; n < line.size(); ++n) REQUIRE(!parseMonitor(line.substr(0, n))); // cut off
    }
    for (const char *bad : {"", "\n", "x", "0 0 2560 1440\n", "0 0 2560 1440 \n", "0 0 0 1440 A\n",
                            "0 0 2560 -1 A\n", "0 0 2560 A\n", "99999999999 0 1 1 A\n", "+0 0 1 1 A\n", "0 0 1 1 A\nB\n",
                            " 0 0 1 1 A\n", "0 0 1 1 A\r\n", "[video]\nfullscreen = true\n"})
        REQUIRE(!parseMonitor(bad));
    REQUIRE(!parseMonitor(std::string("0 0 1 1 A\0B\n", 12)));
    REQUIRE(!parseMonitor("0 0 1 1 " + std::string(maxMonitorBytes, 'A') + "\n"));
    REQUIRE(monitorLine({std::string(maxMonitorBytes, 'A'), 0, 0, 1, 1}).empty());
    REQUIRE(monitorLine({"A\nB", 0, 0, 1, 1}).empty() && monitorLine({"", 0, 0, 1, 1}).empty());
}

static void moves() {
    const MonitorWatch::Time t{};
    auto ms = [&](int n) { return t + milliseconds(n); };
    const std::vector<Monitor> both{east, west};
    { // The start is no move. A window that stays 2 seconds on another monitor is one, once.
        MonitorWatch watch;
        for (int n = 0; n <= 60000; n += 250) REQUIRE(!watch.look(ms(n), both, 0));
        REQUIRE(!watch.look(ms(60250), both, 1) && !watch.look(ms(62249), both, 1));
        const auto kept = watch.look(ms(62250), both, 1);
        REQUIRE(kept && *kept == west);
        REQUIRE(!watch.look(ms(90000), both, 1) && !watch.look(ms(90001), both, 1, true));
    }
    { // Right after the start: the first look has the place where the window opened. The close does not wait.
        MonitorWatch watch;
        REQUIRE(!watch.look(t, both, 0) && !watch.look(ms(1), both, 1));
        const auto kept = watch.look(ms(2), both, 1, true);
        REQUIRE(kept && *kept == west && !watch.look(ms(3), both, 1, true));
    }
    { // The close alone sees the move.
        MonitorWatch watch;
        REQUIRE(!watch.look(t, both, 0));
        const auto kept = watch.look(ms(1), both, 1, true);
        REQUIRE(kept && *kept == west);
    }
    { // Over a monitor and back is no move, and the time starts again at each visit.
        MonitorWatch watch;
        watch.look(t, both, 0);
        for (int n = 1000; n < 20000; n += 1000) REQUIRE(!watch.look(ms(n), both, n / 1000 % 2));
        REQUIRE(!watch.look(ms(20000), both, 0) && !watch.look(ms(20001), both, 0, true));
    }
    const std::vector<Monitor> three{east, west, {"HDMI-A-1 24\"", 5120, 0, 1920, 1080}};
    { // Across a third monitor: the last one counts, and its 2 seconds are its own.
        MonitorWatch watch;
        watch.look(t, three, 0);
        REQUIRE(!watch.look(ms(1000), three, 1) && !watch.look(ms(2900), three, 2));
        REQUIRE(!watch.look(ms(3100), three, 2));
        const auto kept = watch.look(ms(4900), three, 2);
        REQUIRE(kept && *kept == three[2]);
    }
    { // The monitor is switched off, so the desktop moves the window. The player chose nothing, also when it is back.
        MonitorWatch watch;
        watch.look(t, both, 1);
        REQUIRE(!watch.look(ms(5000), {east}, 0) && !watch.look(ms(9000), {east}, 0));
        REQUIRE(!watch.look(ms(10000), both, 0) && !watch.look(ms(20000), both, 0));
        REQUIRE(!watch.look(ms(20001), both, 0, true));
        // After that, a move of the player counts again.
        REQUIRE(!watch.look(ms(21000), both, 1));
        const auto kept = watch.look(ms(23000), both, 1);
        REQUIRE(kept && *kept == west);
    }
    // Two monitors with one name.
    const std::vector<Monitor> twins{{"ACME", 0, 0, 2560, 1440}, {"ACME", -2560, 0, 2560, 1440}};
    { // The one with the window sleeps and comes back. The window stays on the other one.
        MonitorWatch watch;
        watch.look(t, twins, 0);
        REQUIRE(!watch.look(ms(5000), {twins[1]}, 0) && !watch.look(ms(9000), {twins[1]}, 0));
        REQUIRE(!watch.look(ms(10000), twins, 1) && !watch.look(ms(20000), twins, 1));
        REQUIRE(!watch.look(ms(20001), twins, 1, true));
    }
    { // A move between them.
        MonitorWatch watch;
        watch.look(t, twins, 0);
        watch.look(ms(1000), twins, 1);
        const auto kept = watch.look(ms(3000), twins, 1);
        REQUIRE(kept && *kept == twins[1]);
    }
    { // SDL moves the window before it knows that the monitor is gone. The waiting move is over.
        MonitorWatch watch;
        watch.look(t, both, 1);
        REQUIRE(!watch.look(ms(5000), both, 0) && !watch.look(ms(5250), {east}, 0));
        REQUIRE(!watch.look(ms(9000), {east}, 0) && !watch.look(ms(9001), {east}, 0, true));
    }
    { // The other way: the monitor is gone, and the desktop moves the window a moment later, once or twice.
        const std::vector<Monitor> two{three[0], three[2]};
        MonitorWatch watch;
        watch.look(t, three, 1);
        REQUIRE(!watch.look(ms(5000), two, 1) && !watch.look(ms(5250), two, 0) && !watch.look(ms(5500), two, 1));
        REQUIRE(!watch.look(ms(5750), two, 0) && !watch.look(ms(9000), two, 0) && !watch.look(ms(9001), two, 0, true));
    }
    { // The player moves the window to a monitor that goes away before the 2 seconds end.
        MonitorWatch watch;
        watch.look(t, both, 0);
        REQUIRE(!watch.look(ms(5000), both, 1) && !watch.look(ms(6000), {east}, 0, true));
    }
    { // Another resolution or another main monitor moves nothing.
        MonitorWatch watch;
        watch.look(t, both, 1);
        const std::vector<Monitor> changed{{west.name, 0, 0, 1920, 1080}, {east.name, 1920, 0, 2560, 1440}};
        REQUIRE(!watch.look(ms(1000), changed, 0));
        REQUIRE(!watch.look(ms(9000), changed, 0) && !watch.look(ms(9001), changed, 0, true));
    }
    { // SDL does not know the monitor of the window: no first look and no move, and the time goes on.
        MonitorWatch watch;
        REQUIRE(!watch.look(t, both, -1) && !watch.look(t, {}, 0) && !watch.look(t, both, 2));
        REQUIRE(!watch.look(t, {}, -1, true));
        watch.look(t, both, 0);
        REQUIRE(!watch.look(ms(1000), both, 1) && !watch.look(ms(1600), both, -1, true));
        const auto kept = watch.look(ms(3000), both, 1);
        REQUIRE(kept && *kept == west);
    }
    { // Another monitor comes during play. A move to it at once counts.
        MonitorWatch watch;
        REQUIRE(!watch.look(t, {east}, 0) && !watch.look(ms(250), both, 0) && !watch.look(ms(1000), both, 1));
        const auto kept = watch.look(ms(3000), both, 1);
        REQUIRE(kept && *kept == west);
    }
    { // A monitor without the window goes away while a move waits.
        MonitorWatch watch;
        watch.look(t, three, 0);
        REQUIRE(!watch.look(ms(5000), three, 1) && !watch.look(ms(5250), both, 1));
        const auto kept = watch.look(ms(7000), both, 1);
        REQUIRE(kept && *kept == west);
    }
    { // The monitor of the window goes away while SDL does not know the place of the window. Then it is back.
        MonitorWatch watch;
        watch.look(t, both, 1);
        REQUIRE(!watch.look(ms(5000), {east}, -1) && !watch.look(ms(6000), both, 0));
        REQUIRE(!watch.look(ms(9000), both, 0));
        REQUIRE(!watch.look(ms(9001), both, 0, true));
    }
    { // The same, and SDL does not know the place for longer than the 2 seconds.
        MonitorWatch watch;
        watch.look(t, both, 1);
        REQUIRE(!watch.look(ms(5000), {east}, -1) && !watch.look(ms(9000), both, -1));
        REQUIRE(!watch.look(ms(20000), both, 0));
        REQUIRE(!watch.look(ms(30000), both, 0) && !watch.look(ms(30001), both, 0, true));
    }
    { // A move waits, and its monitor changes. The window is still there, so the move counts, 2 seconds later.
        const std::vector<Monitor> smaller{east, {west.name, west.x, west.y, 1920, 1080}};
        MonitorWatch watch;
        watch.look(t, both, 0);
        REQUIRE(!watch.look(ms(5000), both, 1) && !watch.look(ms(6000), smaller, 1));
        const auto kept = watch.look(ms(8000), smaller, 1);
        REQUIRE(kept && *kept == smaller[1]);
    }
    { // The desktop moves the window once more, after SDL knows its place again.
        MonitorWatch watch;
        watch.look(t, both, 1);
        REQUIRE(!watch.look(ms(5000), {east}, -1) && !watch.look(ms(60000), both, 1));
        REQUIRE(!watch.look(ms(61000), both, 0) && !watch.look(ms(70000), both, 0));
        REQUIRE(!watch.look(ms(70001), both, 0, true));
    }
    { // All monitors sleep for hours and come back together. The desktop moves the window a moment later.
        MonitorWatch watch;
        watch.look(t, both, 1);
        REQUIRE(!watch.look(ms(5000), {}, -1) && !watch.look(ms(9000), {}, 0) && !watch.look(ms(36000000), both, 1));
        REQUIRE(!watch.look(ms(36001000), both, 0) && !watch.look(ms(36010000), both, 0));
        REQUIRE(!watch.look(ms(36010001), both, 0, true));
        // After that, a move of the player counts again.
        REQUIRE(!watch.look(ms(36020000), both, 1));
        const auto kept = watch.look(ms(36022000), both, 1);
        REQUIRE(kept && *kept == west);
    }
    // Two equal monitors, also with a third one. The one with the window sleeps, and the other one gets its place. Then
    // it wakes, and the desktop leaves the window on the other one.
    const std::vector<Monitor> equal{{"ACME", 0, 0, 1920, 1080}, {"ACME", 1920, 0, 1920, 1080}};
    for (const char *third : {"", "HDMI-A-1", "ACME"})
        for (const int pause : {5000, 60000, 600000}) {
            auto all = equal, rest = equal;
            rest.pop_back();
            if (*third) {
                all.push_back({third, 3840, 0, 1920, 1080});
                rest.push_back({third, 1920, 0, 1920, 1080});
            }
            MonitorWatch watch;
            for (int n = 0; n < 5000; n += 250) REQUIRE(!watch.look(ms(n), all, 0));
            for (int n = 5000; n < 5000 + pause; n += 250) REQUIRE(!watch.look(ms(n), rest, 0));
            for (int n = 5000 + pause; n < 15000 + pause; n += 250) REQUIRE(!watch.look(ms(n), all, 1));
            REQUIRE(!watch.look(ms(15000 + pause), all, 1, true));
            // The list is quiet. A move by the player between the two counts.
            REQUIRE(!watch.look(ms(20000 + pause), all, 0));
            const auto kept = watch.look(ms(22000 + pause), all, 0);
            REQUIRE(kept && *kept == all[0]);
        }
    { // A third monitor comes and stays. The list is quiet again, so a move between the two equal ones counts.
        auto all = equal;
        all.push_back(west);
        MonitorWatch watch;
        REQUIRE(!watch.look(t, equal, 0) && !watch.look(ms(5000), all, 0) && !watch.look(ms(20000), all, 1));
        const auto kept = watch.look(ms(22000), all, 1);
        REQUIRE(kept && *kept == all[1]);
    }
    { // A move waits, and its monitor goes away. The desktop moves the window to a third one, not the player.
        const std::vector<Monitor> two{three[0], three[2]};
        MonitorWatch watch;
        watch.look(t, three, 0);
        REQUIRE(!watch.look(ms(5000), three, 1) && !watch.look(ms(5500), two, 1) && !watch.look(ms(9000), two, 1));
        REQUIRE(!watch.look(ms(9001), two, 1, true));
    }
    { // The same with two equal monitors, and the desktop moves the window to the equal one.
        const std::vector<Monitor> all{east, {"ACME", 2560, 0, 1920, 1080}, {"ACME", 4480, 0, 1920, 1080}};
        MonitorWatch watch;
        watch.look(t, all, 0);
        REQUIRE(!watch.look(ms(5000), all, 1) && !watch.look(ms(5500), {all[0], all[1]}, 1));
        REQUIRE(!watch.look(ms(9000), {all[0], all[1]}, 1) && !watch.look(ms(9001), {all[0], all[1]}, 1, true));
    }
    { // They sleep while a move waits: the move is dropped, also at the close.
        MonitorWatch watch;
        watch.look(t, both, 0);
        REQUIRE(!watch.look(ms(1000), both, 1) && !watch.look(ms(1500), {}, -1) && !watch.look(ms(3500), {}, -1, true));
        REQUIRE(!watch.look(ms(9000), both, 1) && !watch.look(ms(20000), both, 1, true));
    }
}

static void put(const fs::path &path, const std::string &text) { std::ofstream(path, std::ios::binary) << text; }

static std::size_t entries(const fs::path &folder) {
    return std::size_t(std::distance(fs::directory_iterator(folder), fs::directory_iterator()));
}

static void files() {
    const fs::path root = "monitor_test.dir", path = root / fs::u8path("Jörg") / "monitor";
    fs::remove_all(root);
    const MonitorFile file(path);
    REQUIRE(!file.read()); // no file, and no folder
    file.write(west);       // It makes the folder.
    REQUIRE(file.read() && *file.read() == west);
    file.write(east);
    REQUIRE(*file.read() == east);
    REQUIRE(entries(path.parent_path()) == 1); // no temporary file
    for (const std::string &bad : {std::string(), std::string("\0\0\0\0", 4), std::string(1 << 20, 'A'),
                                   std::string("0 0 2560 14")}) {
        put(path, bad);
        REQUIRE(!file.read());
        file.write(west); // A damaged file is replaced.
        REQUIRE(*file.read() == west);
    }
    // A folder in the place of the file: nothing is read, and nothing is deleted.
    fs::remove(path);
    fs::create_directories(path / "keep");
    REQUIRE(!file.read());
    file.write(west);
    REQUIRE(!file.read() && fs::is_directory(path / "keep"));
    REQUIRE(entries(path.parent_path()) == 1);
    fs::remove_all(path);
#ifdef _WIN32
    { // Another program has the file open.
        file.write(west);
        std::ifstream other(path);
        REQUIRE(!file.write(east) && entries(path.parent_path()) == 1);
        other.close();
        REQUIRE(*file.read() == west && file.write(east) && *file.read() == east);
    }
#else
    REQUIRE(mkfifo(path.c_str(), 0600) == 0); // It must not wait for a writer.
    REQUIRE(!file.read());
    fs::remove(path);
    if (geteuid() != 0) { // root can read each file
        put(path, monitorLine(west));
        REQUIRE(chmod(path.c_str(), 0) == 0);
        REQUIRE(!file.read());
        file.write(west);
        REQUIRE(*file.read() == west);
        REQUIRE(chmod(path.parent_path().c_str(), 0500) == 0);
        file.write(east); // a folder that takes no file
        REQUIRE(*file.read() == west);
        REQUIRE(chmod(path.parent_path().c_str(), 0700) == 0);
    } else {
        std::puts("monitor: root reads each file, so the cases without the right to read or write do not run");
    }
#endif
    fs::remove_all(root);
}

// The name of the temporary file is taken: nothing opens, changes or removes what is there.
static void taken() {
    const fs::path root = "monitor_test.tmp", path = root / "monitor", other = root / "other";
    fs::path part = path;
    const long long stamp = 7;
#ifdef _WIN32
    part += "." + std::to_string(_getpid()) + ".7.tmp";
#else
    part += "." + std::to_string(getpid()) + ".7.tmp";
#endif
    fs::remove_all(root);
    const MonitorFile file(path);
    REQUIRE(file.write(west));
    auto refused = [&] { return !file.write(east, stamp) && file.read() && *file.read() == west; };
    put(part, "mine");
    REQUIRE(refused() && fs::file_size(part) == 4);
    // An old file of a crash, with the number of this process: another name, so the file is written.
    REQUIRE(file.write(east) && *file.read() == east && fs::file_size(part) == 4 && file.write(west));
    fs::remove(part);
    fs::create_directory(part);
    REQUIRE(refused() && fs::is_directory(part));
    fs::remove(part);
#ifndef _WIN32
    put(other, "other");
    fs::create_symlink("other", part);
    REQUIRE(refused() && fs::is_symlink(fs::symlink_status(part)) && fs::file_size(other) == 5);
    fs::remove(part);
    fs::remove(other);
    fs::create_symlink("other", part); // to nothing
    REQUIRE(refused() && fs::is_symlink(fs::symlink_status(part)) && !fs::exists(other));
    fs::remove(part);
    REQUIRE(mkfifo(part.c_str(), 0600) == 0); // It must not wait for a reader.
    REQUIRE(refused() && fs::is_fifo(part));
    fs::remove(part);
#endif
    REQUIRE(file.write(east, stamp) && *file.read() == east && entries(root) == 1);
    fs::remove_all(root);
}

// Both writers run now. stop: a writer that does not come. False: they did not both come in 20 seconds.
static bool bothStarted(const std::string &path, const std::function<bool()> &stop) {
    for (int i = 0; i < 20000 && !stop(); ++i) {
        if (fs::exists(path + ".ready.0") && fs::exists(path + ".ready.1")) return true;
        std::this_thread::sleep_for(milliseconds(1));
    }
    return false;
}

// "write PATH N": one of two games that write at the same time. PATH.done.N gets the number of its replacements.
#ifdef _WIN32
static constexpr int rounds = 200;
#else
static constexpr int rounds = 2000;
#endif
static int writer(const std::string &path, int number) {
    const MonitorFile file{fs::path(path)};
    std::ofstream(path + ".ready." + std::to_string(number)).close();
    if (!bothStarted(path, [] { return false; })) return 1;
    int written = 0;
    for (int i = 0; i < rounds; ++i) {
        bool done = file.write(number ? west : east);
#ifdef _WIN32
        for (int tries = 1; !done && tries < 10; ++tries) { // The other two programs open the file too.
            std::this_thread::sleep_for(milliseconds(5));
            done = file.write(number ? west : east);
        }
#endif
        written += done;
    }
    std::ofstream(path + ".done." + std::to_string(number)) << written;
    return 0;
}

static void together(const std::string &self) {
    const fs::path root = "monitor_test.two", path = root / "monitor";
    const Monitor before{"before", 0, 0, 1, 1};
    fs::remove_all(root);
    fs::create_directories(root);
    const MonitorFile file(path);
    REQUIRE(file.write(before));
    std::vector<std::thread> games;
    std::atomic<int> left{2}, failed{0};
    for (int i = 0; i < 2; ++i)
        games.emplace_back([&, i] {
            if (std::system((self + " write " + path.string() + " " + std::to_string(i)).c_str())) ++failed;
            --left;
        });
    // Read only after both started: on Windows a new program inherits each file that is open here, and then it holds the
    // file open itself.
    const bool started = bothStarted(path.string(), [&] { return left < 2; });
    int reads = 0, bad = 0;
    while (left > 0) {
        const auto monitor = file.read();
        ++reads;
#ifdef _WIN32
        // Windows refuses a replacement while the file is open, and a read at the moment of the replacement.
        std::this_thread::sleep_for(milliseconds(1));
        if (!monitor) continue;
#endif
        if (!monitor || (*monitor != west && *monitor != east && *monitor != before)) ++bad;
    }
    for (auto &game : games) game.join();
    REQUIRE(started && failed == 0 && reads > 0 && bad == 0);
    for (int i = 0; i < 2; ++i) {
        fs::remove(path.string() + ".ready." + std::to_string(i));
        int written = 0;
        const std::string done = path.string() + ".done." + std::to_string(i);
        std::ifstream(done) >> written;
#ifdef _WIN32
        REQUIRE(written > rounds / 2); // Ten tries can fail on a loaded machine.
#else
        REQUIRE(written == rounds);
#endif
        fs::remove(done);
    }
    const auto last = file.read();
    REQUIRE(last && (*last == west || *last == east) && entries(root) == 1);
    fs::remove_all(root);
}

static void variable(const std::string &value) {
#ifdef _WIN32
    _putenv_s("CONKER_MONITOR_FILE", value.c_str());
#else
    setenv("CONKER_MONITOR_FILE", value.c_str(), 1);
#endif
}

// WindowMonitor with SDL's answers, also the failed ones.
static void window() {
    const fs::path root = "monitor_test.sdl", path = root / "monitor";
    fs::remove_all(root);
    const MonitorFile file(path);
    const int center = int(SDL_WINDOWPOS_CENTERED);
    using FakeSDL::displays;
    const std::vector<FakeSDL::Display> good{{east.name.c_str(), {east.x, east.y, east.width, east.height}},
                                             {west.name.c_str(), {west.x, west.y, west.width, west.height}}};
    auto set = [&](std::vector<FakeSDL::Display> now, int at, int count = -2) {
        displays = std::move(now);
        FakeSDL::window = at;
        FakeSDL::count = count;
    };
    auto broken = [&](int which) { // The monitor of the window has no name, an empty one, no place or no size.
        auto now = good;
        if (which == 0) now[1].name = nullptr;
        if (which == 1) now[1].name = "";
        if (which == 2) now[1].status = -1;
        if (which == 3) now[1].place.w = 0;
        return now;
    };
    variable(path.string());
    set(good, 0);
    WindowMonitor monitor;
    REQUIRE(monitor.place() == center);
    monitor.pass(nullptr);
    set(good, -1);
    monitor.keep(nullptr);
    set({}, 0, -1);
    monitor.keep(nullptr);
    for (int which = 0; which < 4; ++which) {
        set(broken(which), 1);
        monitor.keep(nullptr);
    }
    REQUIRE(!fs::exists(root));
    set(good, 1);
    monitor.keep(nullptr);
    REQUIRE(file.read() && *file.read() == west);
    REQUIRE(WindowMonitor().place() == int(SDL_WINDOWPOS_CENTERED_DISPLAY(1)));
    for (int which = 0; which < 4; ++which) {
        set(broken(which), 1);
        REQUIRE(WindowMonitor().place() == center);
    }
    set({good[0]}, 0);
    REQUIRE(WindowMonitor().place() == center);
    { // With the time: a failed write waits for the next try, and the window opens where it was last.
        const MonitorWatch::Time t{};
        auto ms = [&](int n) { return t + milliseconds(n); };
        fs::remove_all(root);
        put(root, "no folder"); // so no write works
        set(good, 0);
        WindowMonitor late;
        late.pass(nullptr, ms(1000));
        FakeSDL::window = 1;
        late.pass(nullptr, ms(2000));
        late.pass(nullptr, ms(4000)); // It fails.
        fs::remove(root);
        for (int n = 4250; n < 9000; n += 250) late.pass(nullptr, ms(n));
        REQUIRE(!fs::exists(root)); // not at each pass
        late.pass(nullptr, ms(9000));
        REQUIRE(file.read() && *file.read() == west);
        // Back again, and the write fails until the close, a minute later. All monitors are off then.
        fs::remove_all(root);
        put(root, "no folder");
        FakeSDL::window = 0;
        for (int n = 10000; n < 70000; n += 250) late.pass(nullptr, ms(n));
        fs::remove(root);
        set({}, -1);
        late.keep(nullptr, ms(70000));
        REQUIRE(file.read() && *file.read() == east);
        fs::remove_all(root);
        set(good, 0);
        late.keep(nullptr, ms(80000)); // It is done, so nothing is written again.
        REQUIRE(!fs::exists(root));
        // All monitors go off while a move waits. The close writes nothing.
        WindowMonitor dark;
        dark.pass(nullptr, ms(1000));
        FakeSDL::window = 1;
        dark.pass(nullptr, ms(2000));
        set({}, -1);
        dark.keep(nullptr, ms(3000));
        REQUIRE(!fs::exists(root));
        set(good, 0);
        // A short time without an answer changes nothing.
        FakeSDL::window = 1;
        late.pass(nullptr, ms(90000));
        for (int which = 0; which < 4; ++which) {
            set(broken(which), 1);
            late.pass(nullptr, ms(90250 + 250 * which));
        }
        set(good, 1);
        late.pass(nullptr, ms(92000));
        REQUIRE(file.read() && *file.read() == west);
        // The monitor goes off, and SDL does not know the place of the window. The desktop puts it on the other one.
        set({good[0]}, -1);
        late.pass(nullptr, ms(100000));
        set(good, 0);
        for (int n = 110000; n < 120000; n += 250) late.pass(nullptr, ms(n));
        late.keep(nullptr, ms(120000));
        REQUIRE(*file.read() == west);
    }
#ifdef _WIN32
    { // Another program has the file open at the first of the two messages that can end the game.
        file.write(west);
        set(good, 1);
        WindowMonitor last;
        last.pass(nullptr);
        FakeSDL::window = 0;
        std::ifstream other(path);
        last.keep(nullptr);
        other.close();
        REQUIRE(*file.read() == west);
        last.keep(nullptr);
        REQUIRE(*file.read() == east);
    }
#endif
    // Without the variable, a window opens as before, and nothing is written.
    variable("");
    fs::remove_all(root);
    set(good, 0);
    WindowMonitor none;
    REQUIRE(none.place() == center);
    none.pass(nullptr);
    FakeSDL::window = 1;
    none.keep(nullptr);
    REQUIRE(!fs::exists(root));
}

int main(int argc, char **argv) try {
    if (argc == 4) return writer(argv[2], std::atoi(argv[3]));
    choice();
    text();
    moves();
    files();
    taken();
    together(argv[0]);
    window();
    std::puts("monitor: ok");
    return 0;
} catch (const std::exception &error) {
    std::fprintf(stderr, "monitor_test: %s\n", error.what());
    return 1;
}
