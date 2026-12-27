#include "launcher/packs.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <deque>
#include <fstream>
#include <iterator>
#include <map>
#include <mutex>
#include <optional>
#include <set>
#include <sstream>
#include <thread>
#include <unordered_map>
#include <vector>
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/resource.h>
#endif

#include "gzip_reader.h"
#include "picture.h"
#include "work.h"
#include "../../save/files.h"  // the lock file

namespace fs = std::filesystem;

namespace launcher {
namespace packs {
namespace {

constexpr int Version = 2;  // of the converted files. Another number converts a stopped pack again from the start.
constexpr uint32_t Side = 8192;
constexpr uint32_t Rgba8 = 0x8058;

struct Name { std::string_view rt64; uint64_t old; bool flat; };
struct File { std::string path; bool flat; };

// port/tools/texnames/texnames.py explains the columns.
std::vector<Name> readNames(std::string_view text) {
    std::vector<Name> names;
    while (!text.empty()) {
        std::string_view line = text.substr(0, text.find('\n'));
        text.remove_prefix(std::min(line.size() + 1, text.size()));
        if (line.empty() || line[0] == '#') continue;
        std::vector<std::string_view> words;
        for (size_t at; !line.empty(); line.remove_prefix(at)) {
            at = std::min(line.find(' '), line.size());
            words.push_back(line.substr(0, at));
            at += at < line.size();
        }
        if (words.size() < 5 || words[0].size() != 16) throw PackError("The table of texture names is damaged.");
        const uint64_t old = std::strtoull(std::string(words[0]).c_str(), nullptr, 16);
        bool flat = words[2] != "3d";  // Drawn as a flat rectangle: 2d or flat.
        for (size_t i = 4; i < words.size(); i++) {
            if (words[i] == "+") flat = false;  // The smaller sizes of a texture are for the scene.
            else names.push_back({words[i], old, flat});
        }
    }
    return names;
}

void lowPriority() {
#if defined(_WIN32)
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_LOWEST);
#elif defined(__linux__)
    setpriority(PRIO_PROCESS, 0, 19);  // Linux: only this thread, and the threads that it starts.
#endif
}

// Two different 64-bit sums over the words of a picture, to find equal pictures.
using Sums = std::pair<uint64_t, uint64_t>;
Sums sums(const Picture &p) {
    uint64_t a = 0x9e3779b97f4a7c15u ^ (uint64_t(p.width) << 32 | p.height), b = a;
    for (size_t i = 0; i + 4 <= p.rgba.size(); i += 4) {
        uint32_t v;
        std::memcpy(&v, &p.rgba[i], 4);
        a = (a ^ v) * 0x100000001b3u;
        b = (b + v) * 0xff51afd7ed558ccdu;
        b ^= b >> 32;
    }
    return {a, b};
}

void writeWhole(const fs::path &path, const void *data, size_t bytes) {
    fs::path part = path;
    part += ".part";
    std::ofstream out(part, std::ios::binary);
    out.write(static_cast<const char *>(data), std::streamsize(bytes));
    out.close();
    std::error_code error;
    if (out) fs::rename(part, path, error);
    if (!out || error) {
        fs::remove(part, error);
        throw PackError("The converted pack cannot be written. Is the disk full?");
    }
}

std::string hex(uint64_t v) {
    char s[17];
    std::snprintf(s, sizeof(s), "%016llx", static_cast<unsigned long long>(v));
    return s;
}

// The progress in bytes of finished pictures, because the last ones still wait for a thread when the file is read.
struct Meter {
    Progress &progress;
    const uint64_t all;
    std::atomic<uint64_t> done{0};
    void add(uint64_t bytes) { progress.percent = int(std::min<uint64_t>((done += bytes) * 100 / all, 99)); }
};

// The threads that compress. The first error ends the conversion. A stop ends the work on the pictures too.
class Workers {
public:
    struct Job { Picture picture; File file; bool cover; uint64_t cost; };

    Workers(const fs::path &folder, unsigned count, Meter &meter, uint64_t memory, Stop stop)
        : folder(folder), meter(meter), memory(memory), stop(stop) {
        try {
            for (unsigned i = 0; i < count; i++) pool.emplace_back([this] { run(); });
        } catch (...) {
            finish(true);
            throw;
        }
    }
    ~Workers() { finish(true); }

    // Waits until there is room for this many bytes. Call it before the memory is taken. Then the bytes go to add() as
    // the cost of the job, or back with free().
    void reserve(uint64_t cost) {
        std::unique_lock<std::mutex> lock(mutex);
        while (failure.empty() && used && used + cost > memory) {
            changed.wait_for(lock, std::chrono::milliseconds(20));  // Nobody wakes this thread for a stop.
            stop.check();
        }
        if (!failure.empty()) throw PackError(failure);
        used += cost;
        most = std::max(most, used);
    }
    void free(uint64_t cost) {
        std::lock_guard<std::mutex> lock(mutex);
        used -= cost;
    }
    void add(Job job) {
        {
            std::lock_guard<std::mutex> lock(mutex);
            jobs.push_back(std::move(job));
        }
        changed.notify_all();
    }
    // Waits for the threads. drop: the pictures that no thread has begun are left out.
    void finish(bool drop) {
        {
            std::lock_guard<std::mutex> lock(mutex);
            done = true;
            if (drop) jobs.clear();
        }
        changed.notify_all();
        for (auto &t : pool) t.join();
        pool.clear();
    }
    void check() const { if (!failure.empty()) throw PackError(failure); }
    size_t written = 0;
    uint64_t most = 0;

private:
    void run() {
        lowPriority();
        for (;;) {
            Job job;
            {
                std::unique_lock<std::mutex> lock(mutex);
                changed.wait(lock, [&] { return done || !jobs.empty(); });
                if (jobs.empty()) return;
                job = std::move(jobs.front());
                jobs.pop_front();
            }
            const size_t bytes = job.picture.rgba.size();
            std::string error;
            bool done = false;
            try {
                stop.check();
                const uint32_t w = fours(job.picture.width), h = fours(job.picture.height);
                Picture p = resized(std::move(job.picture), w, h, stop);
                if (job.cover) fillClear(p, stop);
                const auto data = dds(std::move(p), !job.file.flat, job.cover, stop);
                writeWhole(folder / job.file.path, data.data(), data.size());
                done = true;
            } catch (const Stopped &) {  // The next pictures end here too, until none waits.
            } catch (const std::bad_alloc &) {
                error = "There is not enough memory to convert the pack.";
            } catch (const std::exception &e) {
                error = e.what();
            }
            {
                std::lock_guard<std::mutex> lock(mutex);
                used -= job.cost;
                if (done) written++;
                else if (failure.empty()) failure = error;
            }
            if (done) meter.add(bytes);
            changed.notify_all();
        }
    }

    const fs::path folder;
    Meter &meter;
    const uint64_t memory;
    const Stop stop;
    std::mutex mutex;
    std::condition_variable changed;
    std::deque<Job> jobs;
    uint64_t used = 0;
    bool done = false;
    std::string failure;
    std::vector<std::thread> pool;
};

// Prepares the work folder. Pictures of another pack, or of another version, go. The state file also names the pack,
// because clearUnfinished asks if it is still there.
void prepare(const fs::path &work, const std::string &stamp, const fs::path &file) {
    const Work old = look(work);
    const bool same = old.ours && old.state.rfind(stamp, 0) == 0;
    if (old.there && (same ? old.links : !deleteWork(work)))
        throw PackError("An unfinished conversion is in the way. Give " + work.filename().u8string()
                        + " in the folder of the packs another name, then try again.");
    const std::string state = stamp + "file " + fs::absolute(file).u8string() + "\n";
    fs::create_directories(work);
    writeWhole(work / "state", state.data(), state.size());
    for (const char *kind : Kinds) fs::create_directories(work / kind);
}

// The pack that a state file names, or empty.
fs::path packOf(const std::string &state) {
    const size_t at = state.find("\nfile ");
    return at == state.npos || state.back() != '\n' ? fs::path() : fs::u8path(state.substr(at + 6, state.size() - at - 7));
}

uint64_t folderBytes(const fs::path &work) {
    uint64_t bytes = 0;
    for (const char *kind : Kinds)
        for (const auto &e : fs::directory_iterator(work / kind)) if (e.is_regular_file()) bytes += e.file_size();
    return bytes;
}

const char *const There = "A pack with this name is already there.";

// False if another process converts a pack in this folder.
bool take(std::optional<save::files::Lock> &lock, const fs::path &folder) {
    try {
        return lock.emplace(folder / ".lock").take();
    } catch (const std::exception &) {
        throw PackError("The file .lock in the folder of the packs cannot be opened. Can you write to this folder?");
    }
}

Result convert(const fs::path &file, const fs::path &target, const fs::path &work, unsigned threads, Progress &progress,
               std::string_view table, const Limits &limits) {
    const Stop stop(progress.stop);
    const auto names = readNames(table);
    std::unordered_map<uint32_t, std::vector<const Name *>> byTexture;
    for (const auto &n : names) byTexture[uint32_t(n.old)].push_back(&n);

    std::ifstream input(file, std::ios::binary);
    const uint64_t packBytes = fs::file_size(file);
    uint8_t last[4] = {};  // of a gzip file: the unpacked size
    if (packBytes >= 4) input.seekg(-4, std::ios::end), input.read(reinterpret_cast<char *>(last), 4), input.seekg(0);
    if (!input) throw PackError("The pack cannot be read.");
    const uint64_t unpacked = last[0] | last[1] << 8 | last[2] << 16 | uint32_t(last[3]) << 24;
    GzipReader in([&](uint8_t *to, size_t size) {
        stop.check();  // Here too, because a damaged file can go on for long without a picture.
        input.read(reinterpret_cast<char *>(to), std::streamsize(size));
        if (input.bad()) throw PackError("The pack cannot be read.");
        return size_t(input.gcount());
    }, limits.unpacked);
    uint32_t head[2];
    if (!in.read(head, 8) || head[0] != 0x08000000) throw BadPack("This is not a texture pack of the .htc kind.");

    std::ostringstream stamp;
    stamp << "converter " << Version << "\nnames " << crc32Of(0, table.data(), table.size()) << "\npack " << packBytes << " "
          << static_cast<long long>(fs::last_write_time(file).time_since_epoch().count()) << "\n";
    prepare(work, stamp.str(), file);
    // BC7 has a quarter of the bytes, and the smaller levels add a third.
    const uint64_t need = std::max(unpacked, packBytes) / 3 + (64u << 20), have = folderBytes(work);
    const uint64_t room = std::min<uint64_t>(fs::space(work).available, limits.disk);
    if (room + have < need)
        throw PackError("There is not enough free disk space. The pack needs " + std::to_string((need - have) >> 20) + " MB, and "
                        + std::to_string(room >> 20) + " MB are free.");

    Result result;
    std::unordered_map<uint64_t, File> files;  // old name -> file
    std::map<Sums, File> known;
    Meter meter{progress, std::max(unpacked, packBytes)};
    Workers workers(work, std::max(threads, 1u), meter, limits.memory, stop);
    const char *const Early = "The pack ends too early. The download is not complete.";
    bool stopped = false;
    try {
        uint8_t record[31];
        std::vector<uint8_t> unused(1 << 16);
        while (in.read(record, sizeof(record))) {
            stop.check();
            const auto u32 = [&](int at) { uint32_t v; std::memcpy(&v, record + at, 4); return v; };
            const uint32_t texture = u32(0), palette = u32(4), w = u32(8), h = u32(12), format = u32(16), bytes = u32(27);
            const unsigned kind = record[25], size = record[26];
            result.pictures++;
            if (!w || !h || w > Side || h > Side || bytes > Side * Side * 4u || kind > 4 || size > 3 || (format == Rgba8 && bytes != w * h * 4))
                throw BadPack("The pack is damaged: picture " + std::to_string(result.pictures) + " has a wrong size.");
            // A picture without a palette checksum stands for every palette.
            bool any = false, flat = true;
            if (const auto it = byTexture.find(texture); it != byTexture.end())
                for (const Name *n : it->second)
                    if (!palette || n->old >> 32 == palette) any = true, flat = flat && n->flat;
            const uint64_t old = uint64_t(palette) << 32 | texture;
            // The table has no format, so of two pictures with one name the first in the file counts.
            size_t *const skip = format != Rgba8 ? &result.otherKind : !any ? &result.noTexture : files.count(old) ? &result.twice : nullptr;
            if (skip) {
                ++*skip;
                for (uint32_t left = bytes; left;) {
                    const uint32_t n = std::min<uint32_t>(left, uint32_t(unused.size()));
                    if (!in.read(unused.data(), n)) throw BadPack(Early);
                    left -= n;
                }
                meter.add(bytes);
                continue;
            }
            Workers::Job job;
            job.cost = workBytes(w, h, !flat);
            workers.reserve(job.cost);
            job.picture = {w, h, std::vector<uint8_t>(bytes)};
            if (!in.read(job.picture.rgba.data(), bytes)) throw BadPack(Early);
            const auto [same, first] = known.try_emplace(sums(job.picture));
            job.file = {std::string(Kinds[!flat]) + "/" + hex(old) + ".dds", flat};
            job.cover = kind != 4;  // Intensity: color and alpha are one value, so alpha is no cover.
            const bool equal = !first && same->second.flat == flat;
            files[old] = equal ? same->second : job.file;
            if (first) same->second = job.file;
            std::error_code none;
            const uint64_t there = equal ? 0 : fs::file_size(work / job.file.path, none);
            const bool kept = !equal && !none && (there == ddsBytes(fours(w), fours(h), !flat, true) || there == ddsBytes(fours(w), fours(h), !flat, false));
            if (!equal && !kept) { workers.add(std::move(job)); continue; }
            result.equal += equal, result.kept += kept;
            job.picture = {};
            workers.free(job.cost);
            meter.add(bytes);
        }
    } catch (const Stopped &) {
        stopped = true;
    }
    workers.finish(false);
    workers.check();
    result.written = workers.written, result.memory = workers.most;
    // A stop can also come after the last picture is read. Then the threads left out what waited.
    if (stopped || progress.stop) return result;

    std::ostringstream json;
    json << "{\n  \"configuration\": {\"autoPath\": \"rt64\", \"configurationVersion\": 3, \"hashVersion\": 5, "
            "\"defaultOperation\": \"stream\", \"defaultShift\": \"half\"},\n  \"textures\": [";
    std::set<std::string> used;
    std::map<std::string_view, bool> given;
    for (const auto &n : names) {
        auto it = files.find(n.old);
        if (it == files.end()) it = files.find(uint32_t(n.old));
        if (it == files.end() || !given.emplace(n.rt64, true).second) continue;
        json << (result.names++ ? "," : "") << "\n    {\"hashes\": {\"rt64\": \"" << n.rt64 << "\"}, \"path\": \"" << it->second.path << "\""
             << (n.flat ? ", \"shift\": \"none\"}" : "}");  // Half a texel is right for the filter of the scene only.
        used.insert(it->second.path);
    }
    json << "\n  ]\n}\n";
    if (!result.names) throw BadPack("No picture of this pack belongs to this game.");
    for (const char *kind : Kinds)  // What an unfinished write or a picture without a name left.
        for (const auto &e : fs::directory_iterator(work / kind))
            if (pictureName(e.path().filename()) && !used.count(std::string(kind) + "/" + e.path().filename().string()))
                fs::remove(e.path());
    writeWhole(work / "rt64.json", json.str().data(), json.str().size());
    if (fs::exists(fs::symlink_status(target))) throw PackError(There);
    fs::rename(work, target);  // First, because without its state the work of all threads would start again.
    std::error_code left;
    fs::remove(target / "state", left);
    progress.percent = 100;
    result.finished = true;
    return result;
}

}  // namespace

Result convertHtc(const fs::path &file, const fs::path &folder, unsigned threads, Progress &progress, std::string_view names, const Limits &limits) {
    lowPriority();
    const fs::path target = folder / file.stem(), work = workFolder(folder, file.stem());
    try {
        if (fs::exists(fs::symlink_status(target))) throw PackError(There);
        fs::create_directories(folder);
        std::optional<save::files::Lock> lock;
        if (!take(lock, folder)) throw PackError("Another Sloprano 64 converts a texture pack now. Try again when it is done.");
        if (fs::exists(fs::symlink_status(target))) throw PackError(There);  // The other one made it.
        try {
            return convert(file, target, work, threads, progress, names, limits);
        } catch (const Stopped &) {  // before the first picture
            return {};
        } catch (const BadPack &) {
            deleteWork(work);
            throw;
        }
    } catch (const PackError &) {
        throw;
    } catch (const fs::filesystem_error &e) {
        throw PackError("The pack cannot be converted: " + e.code().message() + ".");
    } catch (const std::bad_alloc &) {
        throw PackError("There is not enough memory to convert the pack.");
    } catch (const std::system_error &e) {  // no thread
        throw PackError("The pack cannot be converted: " + e.code().message() + ".");
    } catch (const std::exception &e) {
        throw PackError(std::string("The pack cannot be converted: ") + e.what() + ".");
    }
}

void clearUnfinished(const fs::path &folder, const std::optional<std::string> &keep) {
    try {
        std::vector<fs::path> old;
        for (const auto &e : fs::directory_iterator(folder)) {
            const fs::path name = e.path().filename().stem();  // .NAME
            if (e.path().extension() != ".part" || name.native().size() < 2 || name.native()[0] != '.') continue;
            const Work work = look(e.path());
            const bool other = keep && name != fs::u8path("." + *keep);
            if (work.pure && (other || fs::exists(folder / name.native().substr(1)) || !fs::exists(packOf(work.state)))) old.push_back(e.path());
        }
        std::optional<save::files::Lock> lock;
        if (old.empty() || !take(lock, folder)) return;
        for (const auto &work : old) deleteWork(work);
    } catch (const std::exception &) {
    }
}

}  // namespace packs
}  // namespace launcher
