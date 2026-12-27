// htc_tool FILE FOLDER THREADS [NAMES|- [OPTION=NUMBER...]]: converts a pack as the launcher does. NAMES is a table in
// place of the one in the program. Options: stop (at this percent of the pack), late (stop after this many
// milliseconds), and the limits unpacked, memory and disk (bytes).
// htc_tool clear FOLDER [NAME]: deletes the unfinished folders that no conversion goes on with. With NAME, also those of
// every other pack.
// htc_tool choose FOLDER NAMES PACK [OTHER]: chooses a pack as play does and shows each new state until it ends. OTHER:
// chooses this one (- for none, + for the end of play without a choice) as soon as the first conversion runs. Then a
// failure ends it only if no new state comes for 300 milliseconds.
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <map>
#include <string>
#include <thread>
#include <vector>
#ifdef __linux__
#include <csignal>
#include <unistd.h>
#endif

#include "launcher/packs.h"

namespace packs = launcher::packs;

static int run(const std::filesystem::path &file, const std::filesystem::path &folder, unsigned threads, const std::filesystem::path &table,
               std::map<std::string, long long> options) {
    std::string names(packs::textureNames());
    if (table != "-") {
        std::ifstream in(table, std::ios::binary);
        names.assign(std::istreambuf_iterator<char>(in), {});
    }
    packs::Limits limits;
    if (options.count("unpacked")) limits.unpacked = uint64_t(options["unpacked"]);
    if (options.count("memory")) limits.memory = uint64_t(options["memory"]);
    if (options.count("disk")) limits.disk = uint64_t(options["disk"]);
    const long long stop = options.count("stop") ? options["stop"] : 1000, late = options.count("late") ? options["late"] : 1LL << 40;
    const auto start = std::chrono::steady_clock::now();
    packs::Progress progress;
    std::atomic<bool> over{false};
    std::thread watch([&] {
        for (int last = -1; !over; std::this_thread::sleep_for(std::chrono::milliseconds(1))) {
            const int now = progress.percent;
            if (now >= stop || std::chrono::steady_clock::now() - start >= std::chrono::milliseconds(late)) progress.stop = true;
            if (now / 10 != last / 10 || last < 0) std::fprintf(stderr, "%d%%\n", last = now);
        }
    });
    int status = 0;
    try {
        const auto r = packs::convertHtc(file, folder, threads, progress, names, limits);
        std::printf("%s: %zu pictures, %zu written, %zu kept, %zu equal, %zu twice, %zu without a texture, %zu of another kind, %zu names, %llu bytes\n",
                    r.finished ? "finished" : "stopped", r.pictures, r.written, r.kept, r.equal, r.twice, r.noTexture, r.otherKind, r.names,
                    static_cast<unsigned long long>(r.memory));
    } catch (const packs::PackError &e) {
        std::printf("error: %s\n", e.what());
        status = 1;
    }
    over = true;
    watch.join();
    return status;
}

static std::string content(const std::filesystem::path &path) {
    std::ifstream in(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), {}};
}

// Whether each thread but this one leaves SIGTERM to the others. Linux only: other systems do not show it.
static bool withoutSignals() {
#ifdef __linux__
    int count = 0;
    for (const auto &task : std::filesystem::directory_iterator("/proc/self/task")) {
        if (task.path().filename() == std::to_string(getpid())) continue;
        std::ifstream in(task.path() / "status");
        for (std::string line; std::getline(in, line);)
            if (line.rfind("SigBlk:", 0) == 0) {
                if (!(std::strtoull(line.c_str() + 7, nullptr, 16) >> (SIGTERM - 1) & 1)) return false;
                count++;
            }
    }
    return count > 0;
#else
    return true;
#endif
}

static int choose(const std::filesystem::path &folder, const std::filesystem::path &table, std::filesystem::path pack, const std::filesystem::path *other) {
    const std::string names = content(table);
    std::string last;
    {
        packs::Converter converter(folder, 1, names);
        converter.choose(pack.u8string());
        const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(200);
        auto failed = end;
        const bool again = other;
        std::filesystem::file_time_type shown{};
        for (bool seen = false; std::chrono::steady_clock::now() < end; std::this_thread::sleep_for(std::chrono::milliseconds(1))) {
            const auto state = folder / ".converting";
            // A state that is written again shows a new conversion, also if the text is the same.
            std::error_code none;
            const auto time = std::filesystem::last_write_time(state, none);
            const std::string all = content(state), first = "Sloprano 64 converts\n" + pack.u8string() + "\n";
            const std::string text = all.rfind(first, 0) == 0 ? all.substr(first.size()) : "";
            if (time != std::filesystem::last_write_time(state, none)) continue;
            if (!text.empty() && (text != last || time != shown)) std::printf("%s\n", (last = text).c_str()), shown = time;
            if (!text.empty()) seen = true;
            if (seen && other) {
                if (!withoutSignals()) return std::fprintf(stderr, "a thread takes signals\n"), 1;
                if (*other == "+") break;
                const bool none = *other == "-";
                converter.choose(none ? "" : other->u8string());
                if (none) break;
                pack = *other, other = nullptr;
                continue;
            }
            if (!last.empty() && last[0] == '!') {
                if (!again) break;
                if (failed == end) failed = std::chrono::steady_clock::now();
                if (std::chrono::steady_clock::now() - failed > std::chrono::milliseconds(300)) break;
            } else failed = end;
            if (std::filesystem::exists(folder / pack) && text.empty()) break;
        }
        std::printf("end\n");
    }
    return 0;
}

// The arguments as text: numbers and names of options are ASCII.
static int start(int argc, const std::filesystem::path *argv) {
    if ((argc == 3 || argc == 4) && argv[1] == "clear")
        return packs::clearUnfinished(argv[2], argc == 4 ? std::optional<std::string>(argv[3].u8string()) : std::nullopt), 0;
    if (argc > 4 && argv[1] == "choose") return choose(argv[2], argv[3], argv[4], argc > 5 ? &argv[5] : nullptr);
    if (argc < 4) return std::fprintf(stderr, "htc_tool FILE FOLDER THREADS [NAMES|- [OPTION=NUMBER...]]\nhtc_tool clear FOLDER [NAME]\nhtc_tool choose FOLDER NAMES PACK [OTHER]\n"), 2;
    std::map<std::string, long long> options;
    for (int i = 5; i < argc; i++) {
        const std::string s = argv[i].string();
        options[s.substr(0, s.find('='))] = std::atoll(s.c_str() + s.find('=') + 1);
    }
    return run(argv[1], argv[2], unsigned(std::atoi(argv[3].string().c_str())), argc > 4 ? argv[4] : "-", options);
}

#ifdef _WIN32
int wmain(int argc, wchar_t **argv) {
#else
int main(int argc, char **argv) {
#endif
    const std::vector<std::filesystem::path> list(argv, argv + argc);
    return start(argc, list.data());
}
