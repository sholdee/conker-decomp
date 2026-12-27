// See rt64_conker_pack.h. The formats come from public descriptions: the DDS header from Microsoft's documentation, the
// ZIP directory from PKWARE's APPNOTE, the deflate data of a ZIP file through stb_image, which RT64 has for PNG files.
#include "rt64_conker_pack.h"
#include "rt64_conker_zstd.h"
#include "../../front/pack_name.h"
#include "common/rt64_replacement_database.h"
#include "stb/stb_image.h"

#include <algorithm>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <unordered_map>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <io.h>
#else
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace RT64::Conker {
    namespace fs = std::filesystem;

    namespace {
        std::string lower(std::string text) {
            for (char &c : text)
                if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
            return text;
        }

        bool endsWith(const std::string &text, const char *end) {
            const size_t size = strlen(end);
            return text.size() >= size && text.compare(text.size() - size, size, end) == 0;
        }

        bool picture(const std::string &path) {
            const std::string name = lower(path);
            return endsWith(name, ".dds") || endsWith(name, ".png");
        }

        bool wanted(const std::string &path) { return path == ReplacementDatabaseFilename || picture(path); }

        // A path inside a pack: relative, no empty part, no "." or "..", no drive, no control character.
        bool safePath(const std::string &path) {
            if (path.empty() || path.size() > 1024 || !cleanText(path)) return false;
            size_t start = 0;
            for (size_t i = 0; i <= path.size(); ++i) {
                if (i < path.size() && path[i] != '/') {
                    if (path[i] == ':' || path[i] == '\\') return false;
                    continue;
                }
                const std::string part = path.substr(start, i - start);
                if (part.empty() || part == "." || part == "..") return false;
                start = i + 1;
            }
            return true;
        }

        uint16_t u16(const uint8_t *p) { return uint16_t(p[0] | p[1] << 8); }
        uint32_t u32(const uint8_t *p) { return uint32_t(p[0]) | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 | uint32_t(p[3]) << 24; }
        uint64_t u64(const uint8_t *p) { return u32(p) | uint64_t(u32(p + 4)) << 32; }
        void put32(uint8_t *p, uint32_t value) { for (int i = 0; i < 4; ++i) p[i] = uint8_t(value >> (8 * i)); }

        bool inside(const fs::path &root, const fs::path &path) {
            return std::mismatch(root.begin(), root.end(), path.begin(), path.end()).first == root.end();
        }

#ifdef _WIN32
        // The real path of an open file or folder.
        fs::path finalPath(HANDLE handle) {
            std::wstring text(32768, L'\0');
            const DWORD size = GetFinalPathNameByHandleW(handle, text.data(), DWORD(text.size()), 0);
            return size && size < text.size() ? fs::path(text.substr(0, size)) : fs::path();
        }
#endif
        // The real path of a folder, in the form that PlainFile compares. Empty: it cannot be read.
        fs::path realFolder(const fs::path &path) {
#ifdef _WIN32
            const HANDLE handle = CreateFileW(path.c_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                                              FILE_FLAG_BACKUP_SEMANTICS, nullptr);
            if (handle == INVALID_HANDLE_VALUE) return {};
            const fs::path real = finalPath(handle);
            CloseHandle(handle);
            return real;
#else
            std::error_code error;
            const fs::path real = fs::canonical(path, error);
            return error ? fs::path() : real;
#endif
        }

        // A plain file, open for reading. The look at what it is and where it is comes after the opening, because a file can
        // become a link or a pipe after the folder was listed. With root (from realFolder), the real place of the file must be in root.
        struct PlainFile {
            FILE *file = nullptr;
            explicit PlainFile(const fs::path &path, const fs::path &root = {}) {
                std::error_code error;
#ifdef _WIN32
                file = _wfopen(path.c_str(), L"rb");
                if (!file) return;
                const HANDLE handle = reinterpret_cast<HANDLE>(_get_osfhandle(_fileno(file)));
                BY_HANDLE_FILE_INFORMATION status;
                const bool plain = GetFileType(handle) == FILE_TYPE_DISK && GetFileInformationByHandle(handle, &status) &&
                                   !(status.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY);
                const fs::path real = root.empty() ? fs::path() : finalPath(handle);
#else
                const int number = ::open(path.c_str(), O_RDONLY | O_CLOEXEC | O_NONBLOCK | O_NOCTTY);
                if (number < 0) return;
                struct stat status;
                const bool plain = !fstat(number, &status) && S_ISREG(status.st_mode);
                const fs::path real = root.empty() ? fs::path() : fs::read_symlink("/proc/self/fd/" + std::to_string(number), error);
                file = fdopen(number, "rb");
                if (!file) ::close(number);
#endif
                if (file && plain && !error && (root.empty() || inside(root, real))) return;
                if (file) fclose(file);
                file = nullptr;
            }
            ~PlainFile() { if (file) fclose(file); }
            PlainFile(const PlainFile &) = delete;

            bool seek(uint64_t offset, int from) const {
#ifdef _WIN32
                return file && !_fseeki64(file, int64_t(offset), from);
#else
                return file && !fseeko(file, off_t(offset), from);
#endif
            }
            bool read(uint64_t offset, uint8_t *to, size_t count) const { return seek(offset, SEEK_SET) && fread(to, 1, count, file) == count; }
            bool size(uint64_t &bytes) const {
                if (!seek(0, SEEK_END)) return false;
#ifdef _WIN32
                const int64_t end = _ftelli64(file);
#else
                const int64_t end = ftello(file);
#endif
                bytes = uint64_t(end);
                return end >= 0;
            }
        };

        // The CRC-32 of a ZIP file. The table is computed at the first use: a stored one is a table that the game
        // could have too.
        uint32_t crc32(const uint8_t *bytes, size_t size) {
            static uint32_t table[256];
            static std::once_flag once;
            std::call_once(once, [] {
                for (uint32_t i = 0; i < 256; ++i) {
                    uint32_t value = i;
                    for (int bit = 0; bit < 8; ++bit) value = value >> 1 ^ (value & 1 ? 0xEDB88320u : 0);
                    table[i] = value;
                }
            });
            uint32_t crc = ~0u;
            for (size_t i = 0; i < size; ++i) crc = crc >> 8 ^ table[(crc ^ bytes[i]) & 255];
            return ~crc;
        }

        struct FolderFiles : PackFiles {
            fs::path root, real; // real: the form of realFolder
            bool read(size_t index, uint8_t *to) const override {
                return PlainFile(root / fs::u8path(files[index].path), real).read(0, to, size_t(files[index].size));
            }
        };

        struct ArchiveFiles : PackFiles {
            struct Entry { uint64_t offset, packed; uint32_t crc; uint16_t method; };
            fs::path path;
            uint64_t size = 0;
            std::vector<Entry> entries;

            bool read(size_t index, uint8_t *to) const override {
                const Entry &entry = entries[index];
                const size_t whole = size_t(files[index].size);
                const PlainFile in(path);
                uint8_t head[30];
                if (entry.offset > size || size - entry.offset < sizeof head || !in.read(entry.offset, head, sizeof head) ||
                    u32(head) != 0x04034B50) return false;
                const uint64_t start = entry.offset + sizeof head + u16(head + 26) + u16(head + 28);
                if (start > size || entry.packed > size - start) return false;
                if (entry.method == 0) return in.read(start, to, whole) && crc32(to, whole) == entry.crc;
                std::vector<uint8_t> packed(size_t(entry.packed));
                if (!in.read(start, packed.data(), packed.size())) return false;
                const bool good = entry.method == 8 ?
                    stbi_zlib_decode_noheader_buffer(reinterpret_cast<char *>(to), int(whole), reinterpret_cast<const char *>(packed.data()),
                                                     int(packed.size())) == int(whole) :
                    Zstd::unpack(packed.data(), packed.size(), to, whole);
                return good && crc32(to, whole) == entry.crc;
            }
        };

        // The bytes of rt64.json for the json reader. Each 64 KiB it asks if the opening must end. (The reader's own
        // callback is no way: with it, a long list takes the square of its length.)
        struct Stopped {};
        struct Asking {
            using iterator_category = std::input_iterator_tag;
            using value_type = uint8_t;
            using difference_type = std::ptrdiff_t;
            using pointer = const uint8_t *;
            using reference = const uint8_t &;
            const uint8_t *at;
            const PackEnd *limit;
            reference operator*() const { return *at; }
            Asking &operator++() {
                if (!(reinterpret_cast<uintptr_t>(++at) & 0xFFFF) && limit->reason()) throw Stopped();
                return *this;
            }
            Asking operator++(int) { Asking old = *this; ++*this; return old; }
            bool operator==(const Asking &other) const { return at == other.at; }
            bool operator!=(const Asking &other) const { return at != other.at; }
        };

        const char *const NoDatabase = "rt64.json is missing", *const Damaged = "the file is damaged";
    }

    const char *PackEnd::reason() const {
        const auto now = Clock::now();
        if (stop && !stopped && now >= next) {
            stopped = stop();
            next = Clock::now() + std::chrono::milliseconds(20);
        }
        return stopped ? "the opening was stopped" : now >= last ? "it takes too long to read" : nullptr;
    }

    std::vector<std::string> listPacks(const fs::path &folder) {
        std::vector<std::string> names;
        try {
            std::error_code error;
            for (fs::directory_iterator at(folder, fs::directory_options::skip_permission_denied, error), end;
                 !error && at != end && names.size() < 1000; at.increment(error)) {
                const std::string name = at->path().filename().u8string();
                if (!packName(name)) continue;
                std::error_code status;
                const bool pack = at->is_directory(status) ? fs::is_regular_file(at->path() / ReplacementDatabaseFilename, status) :
                                  at->is_regular_file(status) && endsWith(lower(name), ".rtz");
                if (pack) names.push_back(name);
            }
        } catch (const std::exception &) {} // A name that is no text: the packs before it stay.
        std::sort(names.begin(), names.end(), [](const std::string &a, const std::string &b) {
            const std::string x = lower(a), y = lower(b);
            return x != y ? x < y : a < b;
        });
        return names;
    }

    std::unique_ptr<PackFiles> openPackFolder(const fs::path &path, const PackEnd &limit) {
        auto pack = std::make_unique<FolderFiles>();
        std::error_code error;
        pack->root = fs::canonical(path, error);
        pack->real = realFolder(path);
        if (error) {
            pack->failure = "the folder cannot be read";
            return pack;
        }
        if (pack->real.empty()) { // Some network drives on Windows.
            pack->failure = "the real place of the folder is not known. Copy the pack to a drive of this computer";
            return pack;
        }
        for (fs::recursive_directory_iterator at(pack->root, fs::directory_options::skip_permission_denied, error), end;
             !error && at != end; at.increment(error)) {
            std::error_code status;
            if (const char *reason = limit.reason()) { // The wrong folder, or a very slow disk: the game waits here.
                pack->failure = reason;
                return pack;
            }
            if (at.depth() > 15) at.disable_recursion_pending();
            if (!at->is_regular_file(status)) continue;
            // The iterator follows no link to a folder. A link to a file must stay inside the pack.
            if (at->is_symlink(status)) {
                const fs::path target = fs::canonical(at->path(), status);
                if (status || !inside(pack->root, target)) continue;
            }
            const std::string name = at->path().lexically_relative(pack->root).generic_u8string();
            const uint64_t size = at->file_size(status);
            if (status || !wanted(name) || !safePath(name)) continue;
            if (pack->files.size() == PackFilesMax) {
                pack->failure = "it has too many files";
                return pack;
            }
            pack->files.push_back({name, size});
        }
        if (error) pack->failure = "the folder cannot be read";
        return pack;
    }

    std::unique_ptr<PackFiles> openPackArchive(const fs::path &path, const PackEnd &limit) {
        auto pack = std::make_unique<ArchiveFiles>();
        pack->path = path;
        auto fail = [&](const char *reason) {
            pack->failure = reason;
            pack->files.clear();
            return std::move(pack);
        };
        const PlainFile in(path);
        if (!in.size(pack->size)) return fail("the file cannot be read");
        const uint64_t size = pack->size;
        // The end record stands at the end, before a comment of at most 65,535 bytes.
        std::vector<uint8_t> tail(size_t(std::min<uint64_t>(size, 22 + 65535 + 20)));
        if (tail.size() < 22 || !in.read(size - tail.size(), tail.data(), tail.size())) return fail(Damaged);
        size_t at = tail.size() - 22;
        while (u32(&tail[at]) != 0x06054B50 || at + 22 + u16(&tail[at + 20]) != tail.size())
            if (at-- == 0) return fail(Damaged);
        uint64_t count = u16(&tail[at + 10]), bytes = u32(&tail[at + 12]), start = u32(&tail[at + 16]);
        if ((count == 0xFFFF || bytes == ~0u || start == ~0u) && at >= 20 && u32(&tail[at - 20]) == 0x07064B50) { // ZIP64
            const uint64_t record = u64(&tail[at - 12]);
            uint8_t head[56];
            if (record > size || size - record < sizeof head || !in.read(record, head, sizeof head) ||
                u32(head) != 0x06064B50) return fail(Damaged);
            count = u64(head + 32), bytes = u64(head + 40), start = u64(head + 48);
        }
        if (start > size || bytes > size - start || bytes > (256u << 20) || count > bytes / 46) return fail(Damaged);
        std::vector<uint8_t> list(size_t(bytes) + 1); // One more byte: &list[...] at the end stays valid.
        if (!in.read(start, list.data(), size_t(bytes))) return fail(Damaged);
        size_t entry = 0;
        for (uint64_t i = 0; i < count; ++i) {
            if (const char *reason = i % 1000 ? nullptr : limit.reason()) return fail(reason);
            if (bytes - entry < 46 || u32(&list[entry]) != 0x02014B50) return fail(Damaged);
            const uint8_t *head = &list[entry];
            const size_t name = u16(head + 28), extra = u16(head + 30), comment = u16(head + 32);
            if (bytes - entry - 46 < name + extra + comment) return fail(Damaged);
            entry += 46 + name + extra + comment;
            ArchiveFiles::Entry file{u32(head + 42), u32(head + 20), u32(head + 16), u16(head + 10)};
            uint64_t whole = u32(head + 24);
            // ZIP64: the fields that do not fit 32 bits follow in this order.
            for (size_t x = 0; x + 4 <= extra;) {
                const uint8_t *field = head + 46 + name + x;
                const size_t length = u16(field + 2);
                if (length > extra - x - 4) break;
                if (u16(field) == 1) {
                    size_t used = 0;
                    for (uint64_t *value : {&whole, &file.packed, &file.offset})
                        if (*value == ~0u && used + 8 <= length) *value = u64(field + 4 + used), used += 8;
                }
                x += 4 + length;
            }
            const std::string text = FileSystem::toForwardSlashes(std::string(reinterpret_cast<const char *>(head + 46), name));
            if (!wanted(text) || !safePath(text)) continue;
            if (u16(head + 8) & 1) return fail("it is encrypted");
            if (file.method != 0 && file.method != 8 && file.method != 93) return fail("its compression is unknown");
            if (file.packed > PackPictureMax || pack->files.size() == PackFilesMax) return fail("it is too large");
            // A size that its packed bytes cannot give is a lie: RT64 makes a buffer of that size before it reads. The most
            // is 258 bytes from 2 bits for deflate, and 128 KiB from 4 bytes for zstd.
            const uint64_t most = file.method == 0 ? file.packed : file.packed * (file.method == 8 ? 1032 : 32768);
            if (whole > most || file.packed > whole + whole / 16 + 1024) continue;
            pack->files.push_back({text, whole});
            pack->entries.push_back(file);
        }
        return pack;
    }

    namespace {
        struct {
            std::mutex mutex;
            std::condition_variable changed;
            uint64_t used = 0, next = 0, turn = 0;
        } mainMemory;
        thread_local PictureMemory *ofThread = nullptr;
    }

    PictureMemory::PictureMemory() { ofThread = this; }
    PictureMemory::~PictureMemory() {
        ofThread = nullptr;
        std::lock_guard lock(mainMemory.mutex);
        mainMemory.used -= held;
        mainMemory.changed.notify_all();
    }
    PictureMemory *PictureMemory::current() { return ofThread; }
    uint64_t PictureMemory::used() {
        std::lock_guard lock(mainMemory.mutex);
        return mainMemory.used;
    }

    bool PictureMemory::has(uint64_t bytes) {
        wanted = bytes > held ? bytes : 0;
        return !wanted;
    }

    bool loadPicture(FileSystem &files, const std::string &path, std::vector<uint8_t> &bytes, PictureMemory &memory) {
        // The file, its packed form, and the copy for the card.
        uint64_t needed = 3 * uint64_t(files.getSize(path));
        try {
            for (int i = 0; needed && i < 3; ++i) { // A file that changes all the time could ask again and again.
                std::vector<uint8_t>().swap(bytes);
                memory.wanted = 0;
                memory.failed = false;
                memory.need(needed);
                if (files.load(path, bytes)) {
                    if (const auto *pack = dynamic_cast<const Pack *>(&files))
                        if (auto *size = pack->cardSize(path)) *size = pictureMemory(bytes);
                    return true;
                }
                needed = memory.wanted;
            }
        } catch (const std::bad_alloc &) {
            memory.failed = true;
        }
        return false;
    }

    bool loadPictureNow(FileSystem &files, const std::string &path, std::vector<uint8_t> &bytes, PictureMemory &memory) {
        try {
            return files.load(path, bytes);
        } catch (const std::bad_alloc &) {
            memory.failed = true;
            return false;
        }
    }

    uint64_t knownPictureMemory(const FileSystem &files, const std::string &path) {
        const auto *pack = dynamic_cast<const Pack *>(&files);
        const auto *size = pack ? pack->cardSize(path) : nullptr;
        return size ? size->load() : 0;
    }

    void keepTexture(const FileSystem &files, uint64_t hash, const std::vector<uint8_t> &memory, const LoadTile &tile, uint32_t width,
                     uint32_t height, uint32_t palette) {
        if (const auto *pack = dynamic_cast<const Pack *>(&files)) pack->source().keep(hash, memory, tile, width, height, palette);
    }

    void startPicture(const FileSystem &files, const std::string &path) {
        if (const auto *pack = dynamic_cast<const Pack *>(&files)) pack->source().start(path);
    }

    void stopPictures(const FileSystem &files) {
        if (const auto *pack = dynamic_cast<const Pack *>(&files)) pack->source().stop();
    }

    bool cardFull(const std::exception &error) { return strstr(error.what(), "the graphics card has no free memory ("); }

    bool computerFull(const std::exception &error) {
        return dynamic_cast<const std::bad_alloc *>(&error) || strstr(error.what(), "the computer has no free memory (");
    }

    void *pictureAlloc(void *old, size_t size) {
        void *const now = realloc(old, size);
        if (auto *memory = PictureMemory::current(); memory && !now && size) memory->failed = true;
        return now;
    }

    // In the order of the calls, so that a large picture does not wait for ever. A thread that waits here holds
    // nothing: loadPicture frees its buffer first.
    void PictureMemory::need(uint64_t bytes) {
        std::unique_lock lock(mainMemory.mutex);
        mainMemory.used -= held;
        held = 0;
        mainMemory.changed.notify_all();
        const uint64_t ticket = mainMemory.next++;
        mainMemory.changed.wait(lock, [&] {
            return mainMemory.turn == ticket && (!mainMemory.used || mainMemory.used + bytes <= limit);
        });
        mainMemory.turn++;
        mainMemory.used += held = bytes;
        mainMemory.changed.notify_all();
    }

    // RT64 gives a PNG file to stb_image, which unpacks the pixel data before it compares it with the sides. So the data
    // is unpacked here first, into a buffer of the size that the sides give.
    static std::string checkPng(const uint8_t *bytes, size_t size) {
        const char *const damaged = "its header is damaged";
        const auto number = [&](size_t at) { return uint32_t(bytes[at]) << 24 | uint32_t(bytes[at + 1]) << 16 | uint32_t(bytes[at + 2]) << 8 | bytes[at + 3]; };
        const auto named = [&](size_t at, const char *name) { return !memcmp(bytes + at, name, 4); };
        if (size < 33 || number(8) != 13 || !named(12, "IHDR")) return damaged;
        const uint32_t width = number(16), height = number(20), depth = bytes[24], type = bytes[25];
        if (!width || !height || width > PackPngSideMax || height > PackPngSideMax) return "its size is not allowed";
        const uint32_t colors = type == 0 || type == 3 ? 1 : type == 2 ? 3 : type == 4 ? 2 : type == 6 ? 4 : 0;
        if (!colors || bytes[28] > 1 || !(depth == 8 || (depth == 16 && type != 3) || (colors == 1 && (depth == 1 || depth == 2 || depth == 4))))
            return damaged;
        const auto rows = [&](uint64_t w, uint64_t h) { return w ? h * (1 + (w * colors * depth + 7) / 8) : 0; };
        const auto each = [](uint64_t side, uint32_t first, uint32_t step) { return side > first ? (side - first + step - 1) / step : 0; };
        uint64_t whole = bytes[28] ? rows(each(width, 0, 8), each(height, 0, 8)) : rows(width, height);
        // An interlaced picture has seven parts: each 8th pixel, and then two times three steps between them.
        for (uint32_t step = bytes[28] ? 8 : 1; step > 1; step /= 2)
            whole += rows(each(width, step / 2, step), each(height, 0, step)) + rows(each(width, 0, step / 2), each(height, step / 2, step));
        // Text and other parts can be in a PNG file, but not so much of them.
        if (size > 2 * whole + (1u << 20)) return "its file is too large for its pixels";
        size_t total = 0, one = 0; // the bytes of the pixel data, and the place of its last part
        for (size_t at = 8;;) {
            if (size - at < 12 || number(at) > size - at - 12) return "the file is cut";
            const size_t length = number(at), data = at + 8;
            if (named(at + 4, "IEND")) break;
            if (named(at + 4, "CgBI") || (at > 8 && named(at + 4, "IHDR"))) return damaged; // CgBI: Apple's own form
            if (named(at + 4, "IDAT")) total += length, one = data;
            at = data + length + 4;
        }
        // The file twice, the pixel data here and in stb_image, which doubles its buffer, and the picture for the card.
        auto *const memory = PictureMemory::current();
        if (memory && !memory->has(2 * size + 3 * whole + uint64_t(width) * height * 12)) return "it needs more main memory";
        std::vector<uint8_t> packed; // empty if the pixel data is in one part
        if (total != (one ? number(one - 8) : 0)) {
            packed.reserve(total);
            for (size_t at = 8; !named(at + 4, "IEND"); at += number(at) + 12)
                if (named(at + 4, "IDAT")) packed.insert(packed.end(), bytes + at + 8, bytes + at + 8 + number(at));
        }
        const uint8_t *const from = packed.empty() ? bytes + one : packed.data();
        const std::unique_ptr<char[]> raw(new char[size_t(whole)]);
        if (stbi_zlib_decode_buffer(raw.get(), int(whole), reinterpret_cast<const char *>(from), int(total)) != int(whole))
            return "its pixel data is damaged";
        return {};
    }

    std::string checkPicture(uint8_t *bytes, size_t &size, size_t room) {
        constexpr size_t Head = 128, Dx10 = 20;
        static const uint8_t png[8] = {0x89, 'P', 'N', 'G', 13, 10, 26, 10};
        if (size >= sizeof png && !memcmp(bytes, png, sizeof png)) return checkPng(bytes, size);
        if (size < Head || memcmp(bytes, "DDS ", 4)) return "it is no DDS or PNG picture";
        const uint8_t *head = bytes;
        uint32_t height = u32(head + 12), width = u32(head + 16), mips = std::max(u32(head + 28), 1u);
        if (u32(head + 4) != 124 || u32(head + 76) != 32) return "its header is damaged";
        if (u32(head + 112) & 0x20FE00) return "it is not one flat picture"; // a cube or a volume
        const uint32_t flags = u32(head + 80), code = u32(head + 84);
        size_t start = Head;
        uint32_t format = 0, unit = 0, side = 4; // the DXGI format, the bytes of a block, the side of a block
        bool opaque = false;
        auto fourCC = [](const char (&text)[5]) { return u32(reinterpret_cast<const uint8_t *>(text)); };
        if ((flags & 4) && code == fourCC("DX10")) {
            if (size < Head + Dx10) return "the file is cut";
            start = Head + Dx10;
            if (u32(head + 132) != 3 || (u32(head + 136) & 4) || u32(head + 140) != 1) return "it is not one flat picture";
            // The game's colors are not linear, so RT64 gets the plain form of an sRGB format.
            switch (u32(head + 128)) {
                case 71: case 72: format = 71, unit = 8; break;  // BC1
                case 74: case 75: format = 74, unit = 16; break; // BC2
                case 77: case 78: format = 77, unit = 16; break; // BC3
                case 98: case 99: format = 98, unit = 16; break; // BC7
                case 28: case 29: format = 28, unit = 4, side = 1; break; // R8G8B8A8
                case 87: case 91: format = 87, unit = 4, side = 1; break; // B8G8R8A8
                default: return "its format is not supported";
            }
        }
        else if (flags & 4) {
            if (code == fourCC("DXT1")) format = 71, unit = 8;
            else if (code == fourCC("DXT3")) format = 74, unit = 16;
            else if (code == fourCC("DXT5")) format = 77, unit = 16;
            else return "its format is not supported";
        }
        else if ((flags & 0x40) && u32(head + 88) == 32 && u32(head + 96) == 0xFF00) {
            const uint32_t red = u32(head + 92), blue = u32(head + 100);
            if (red == 0xFF && blue == 0xFF0000) format = 28;
            else if (red == 0xFF0000 && blue == 0xFF) format = 87;
            else return "its format is not supported";
            unit = 4, side = 1;
            opaque = !(flags & 1) || u32(head + 104) != 0xFF000000;
        }
        else return "its format is not supported";
        if (!width || !height || width > PackDdsSideMax || height > PackDdsSideMax) return "its size is not allowed";
        // RT64 rounds the sides up to whole blocks and then takes every smaller size from the rounded sides. The file
        // has them from its own sides, so only the full size is right there.
        const uint32_t roundWidth = (width + side - 1) / side * side, roundHeight = (height + side - 1) / side * side;
        if (roundWidth != width || roundHeight != height) mips = 1;
        width = roundWidth, height = roundHeight;
        if (mips > uint32_t(Zstd::highBit(std::max(width, height))) + 1) return "its header is damaged";
        uint64_t pixels = 0;
        for (uint32_t m = 0; m < mips; ++m)
            pixels += uint64_t((std::max(width >> m, 1u) + side - 1) / side) * ((std::max(height >> m, 1u) + side - 1) / side) * unit;
        if (size - start < pixels || room < Head + Dx10 + pixels) return "the file is cut";

        // The form for RT64: one header, always the same way.
        uint8_t *to = bytes;
        size = Head + Dx10 + size_t(pixels);
        memmove(to + Head + Dx10, to + start, size_t(pixels));
        memset(to, 0, Head + Dx10);
        if (opaque)
            for (size_t i = Head + Dx10 + 3; i < size; i += 4) to[i] = 255;
        memcpy(to, "DDS ", 4);
        put32(to + 4, 124);
        put32(to + 8, 0x1 | 0x2 | 0x4 | 0x1000 | 0x20000);
        put32(to + 12, height);
        put32(to + 16, width);
        put32(to + 24, 1);
        put32(to + 28, mips);
        put32(to + 76, 32);
        put32(to + 80, 4);
        put32(to + 84, fourCC("DX10"));
        put32(to + 108, mips > 1 ? 0x401008 : 0x1000);
        put32(to + 128, format);
        put32(to + 132, 3);
        put32(to + 140, 1);
        return {};
    }

    // As RT64 counts it: each row of pixels or blocks takes a multiple of 256 bytes, and each size starts at a multiple of 512.
    uint64_t pictureMemory(const std::vector<uint8_t> &bytes) {
        const auto up = [](uint64_t value, uint64_t step) { return (value + step - 1) / step * step; };
        if (bytes.size() >= 148 && !memcmp(bytes.data(), "DDS ", 4)) { // the form that checkPicture gives
            const uint32_t height = u32(&bytes[12]), width = u32(&bytes[16]), format = u32(&bytes[128]);
            const uint32_t side = format == 28 || format == 87 ? 1 : 4, unit = side == 1 ? 4 : format == 71 ? 8 : 16;
            uint64_t size = 0;
            for (uint32_t m = 0; m < u32(&bytes[28]); ++m)
                size = up(size, 512) + up(uint64_t((std::max(width >> m, 1u) + side - 1) / side) * unit, 256) *
                                           ((std::max(height >> m, 1u) + side - 1) / side);
            return size;
        }
        if (bytes.size() < 24) return bytes.size();
        uint64_t sides[2] = {};
        for (int i = 0; i < 8; ++i) sides[i / 4] = sides[i / 4] << 8 | bytes[size_t(16 + i)];
        return up(sides[0] * 4, 256) * sides[1];
    }

    void noteTexture(uint64_t hash, int width, int height, bool decoded) {
        static FILE *const list = [] {
            const char *path = getenv("CONKER_TEXTURE_LIST");
            return path && *path ? fopen(path, "a") : nullptr;
        }();
        if (!list) return;
        fprintf(list, "%016llx %d %d %d\n", (unsigned long long)hash, width, height, int(decoded));
        fflush(list);
    }

    std::string cleanDatabase(const std::vector<uint8_t> &bytes, std::string &reason, size_t &entries, size_t &dropped,
                              size_t longest, const PackEnd &limit, PackKeep keep) {
        entries = dropped = 0;
        bool left = false;
        const auto fail = [&](const char *why) { reason = why; return std::string(); };
        // A copy of a json value calls itself for each level, so a deep file could fill the stack.
        int depth = 0;
        bool quoted = false;
        for (size_t i = 0; i < bytes.size(); ++i) {
            const uint8_t c = bytes[i];
            if (c == '"') quoted = !quoted;
            else if (quoted) i += c == '\\';
            else if (c == '[' || c == '{') {
                if (++depth > PackDepthMax) return fail("rt64.json is damaged");
            }
            else if (c == ']' || c == '}') depth--;
        }
        size_t values = 0;
        json in;
        try {
            in = json::parse(Asking{bytes.data(), &limit}, Asking{bytes.data() + bytes.size(), &limit}, nullptr, false);
        } catch (const Stopped &) {
            return fail(limit.reason());
        }
        if (!in.is_object()) return fail("rt64.json is damaged");
        const auto text = [](const json &from, const char *key) {
            const auto at = from.find(key);
            return at != from.end() && at->is_string() ? at->get<std::string>() : std::string();
        };
        const auto number = [](const json &from, const char *key) -> int64_t { // 1 without the key, as RT64 has it
            const auto at = from.find(key);
            if (at == from.end()) return 1;
            return at->is_number_unsigned() && at->get<uint64_t>() < 1000 ? int64_t(at->get<uint64_t>()) : -1;
        };
        // Without the object, RT64 takes its newest defaults. A key that is missing in it means the first version.
        const json newest = {{"configurationVersion", ReplacementConfiguration{}.configurationVersion},
                             {"hashVersion", ReplacementConfiguration{}.hashVersion}};
        const auto own = in.find("configuration");
        const json &config = own == in.end() ? newest : *own;
        if (!config.is_object()) return fail("rt64.json is damaged");
        const int64_t version = number(config, "configurationVersion"), hash = number(config, "hashVersion");
        if (version < 1 || hash < 1) return fail("rt64.json is damaged");
        if (version > ReplacementConfiguration{}.configurationVersion || hash > PackHashVersion)
            return fail("it is made for a newer version of RT64");
        // The names for keep are names of the newest version.
        if (keep && hash != PackHashVersion)
            return fail("it is made for an older version of RT64, so Text and menus only does not work");
        const auto shiftOf = [&](const json &from, const char *key) {
            const std::string shift = text(from, key);
            return shift == "none" || shift == "half" ? shift : std::string();
        };
        json out;
        std::string shift = shiftOf(config, "defaultShift");
        if (shift.empty()) shift = version < 3 ? "none" : "half"; // RT64's own defaults
        // "stream" for every picture: a picture that RT64 loads before the game goes on can stop the game.
        out["configuration"] = {{"configurationVersion", 3}, {"hashVersion", hash}, {"defaultOperation", "stream"},
                                {"autoPath", text(config, "autoPath") == "rice" ? "rice" : "rt64"}, {"defaultShift", shift}};
        out["shiftFilters"] = json::array();
        uint64_t patterns = 0, paths = 0; // characters
        if (const auto at = in.find("shiftFilters"); at != in.end() && at->is_array()) {
            for (const auto &filter : *at) {
                if (!filter.is_object()) continue;
                std::string value = shiftOf(filter, "shift");
                if (value.empty()) value = shiftOf(filter, "operation"); // RT64 itself saves the key under this name.
                const std::string wildcard = text(filter, "wildcard");
                if (value.empty() || wildcard.empty() || wildcard.size() > 1024) continue;
                if (out["shiftFilters"].size() == PackFiltersMax) return fail("it has too many filters");
                patterns += wildcard.size() + 1;
                out["shiftFilters"].push_back({{"wildcard", wildcard}, {"shift", value}});
            }
        }
        json textures = json::array();
        if (const auto at = in.find("textures"); at != in.end()) {
            if (!at->is_array()) return fail("rt64.json is damaged");
            for (const auto &texture : *at) {
                if (const char *why = ++values % 1000 ? nullptr : limit.reason()) return fail(why);
                const auto hashes = texture.is_object() ? texture.find("hashes") : texture.end();
                std::string rt64, path, rice;
                if (texture.is_object() && hashes != texture.end() && hashes->is_object()) {
                    rt64 = lower(text(*hashes, "rt64"));
                    if (rt64.empty()) rt64 = lower(text(*hashes, "rt64v1"));
                    rice = lower(text(*hashes, "rice"));
                    path = FileSystem::toForwardSlashes(text(texture, "path"));
                }
                const bool good = !rt64.empty() && rt64.size() <= 16 && rice.size() <= 256 &&
                                  rt64.find_first_not_of("0123456789abcdef") == rt64.npos &&
                                  rt64.find_first_not_of('0') != rt64.npos && (path.empty() || safePath(path));
                if (!good) {
                    dropped++;
                    continue;
                }
                if (keep && !keep(std::stoull(rt64, nullptr, 16))) {
                    left = true;
                    continue;
                }
                json entry{{"path", path}, {"hashes", {{"rt64", rt64}, {"rice", rice}}}};
                const std::string given = shiftOf(texture, "shift");
                if (!given.empty()) entry["shift"] = given;
                else paths += path.empty() ? longest : path.size() + 4;
                textures.push_back(std::move(entry));
            }
        }
        entries = textures.size();
        if (!entries) return fail(left ? "it has no pictures for text and menus" : "rt64.json names no texture");
        // RT64 compares each filter with each path and starts again at each character that does not fit.
        if (patterns && paths > PackFilterWork / patterns) return fail("it has too many filters");
        out["textures"] = std::move(textures);
        // A path with bad UTF-8 cannot come from a JSON file that parsed. replace keeps dump from throwing anyway.
        return out.dump(-1, ' ', false, json::error_handler_t::replace);
    }

    struct Pack::Data {
        std::unique_ptr<PackFiles> files;
        std::string database;
        std::unordered_map<std::string, size_t> index, folded; // the exact path, and the path in small letters
        mutable std::mutex mutex;
        mutable size_t broken = 0;
        std::unique_ptr<std::atomic<uint64_t>[]> cardSizes;

        const size_t *find(const std::string &path) const {
            if (const auto at = index.find(path); at != index.end()) return &at->second;
            const auto at = folded.find(lower(path));
            return at == folded.end() ? nullptr : &at->second;
        }

        struct Walk : FileSystemIteratorImplementation {
            const std::vector<PackFiles::File> &files;
            size_t at;
            Walk(const std::vector<PackFiles::File> &files, size_t at) : files(files), at(at) {}
            const std::string &value() override { return files[at].path; }
            void increment() override { at++; }
            bool compare(const FileSystemIteratorImplementation *other) const override {
                return at == static_cast<const Walk *>(other)->at;
            }
        };
    };

    Pack::Pack(std::unique_ptr<PackFiles> files, const PackEnd &limit, PackKeep keep) : data(std::make_unique<Data>()) {
        data->files = std::move(files);
        failure = data->files->failure;
        if (!failure.empty()) return;
        const auto &list = data->files->files;
        data->cardSizes = std::make_unique<std::atomic<uint64_t>[]>(list.size());
        size_t longest = 0;
        for (size_t i = 0; i < list.size(); ++i) {
            longest = std::max(longest, list[i].path.size());
            data->index.emplace(list[i].path, i);
            data->folded.emplace(lower(list[i].path), i);
        }
        const auto database = data->index.find(ReplacementDatabaseFilename);
        std::vector<uint8_t> bytes;
        if (database == data->index.end()) failure = NoDatabase;
        else if (list[database->second].size > PackDatabaseMax) failure = "rt64.json is too large";
        else {
            bytes.resize(size_t(list[database->second].size));
            if (!data->files->read(database->second, bytes.data())) failure = "rt64.json cannot be read";
            else if (data->files->made) {
                data->database.assign(bytes.begin(), bytes.end());
                entries = list.size() - 1;
            }
            else data->database = cleanDatabase(bytes, failure, entries, dropped, longest, limit, keep);
        }
        if (!failure.empty()) return;
        // Only the pictures that the kept textures name. An entry without a path can have any picture, so all count then.
        std::vector<bool> counts(list.size(), !keep);
        if (keep) {
            const auto *from = reinterpret_cast<const uint8_t *>(data->database.data());
            json clean;
            try {
                clean = json::parse(Asking{from, &limit}, Asking{from + data->database.size(), &limit});
            } catch (const Stopped &) {
                failure = limit.reason();
                return;
            }
            for (const auto &texture : clean["textures"]) {
                std::string path = lower(texture["path"].get<std::string>());
                if (path.empty()) {
                    counts.assign(list.size(), true);
                    break;
                }
                if (picture(path)) path.resize(path.size() - 4);
                const size_t *at = data->find(path + ".dds"); // RT64 looks for a DDS file first.
                if (!at) at = data->find(path + ".png");
                if (at) counts[*at] = true;
            }
        }
        for (size_t i = 0; i < list.size(); ++i) {
            if (!counts[i] || !picture(list[i].path)) continue;
            if (endsWith(lower(list[i].path), ".png")) png = true;
            else pictureBytes += std::min<uint64_t>(list[i].size, PackPictureMax);
        }
    }

    Pack::~Pack() = default;
    FileSystem::Iterator Pack::begin() const { return {std::make_shared<Data::Walk>(data->files->files, 0)}; }
    FileSystem::Iterator Pack::end() const {
        return {std::make_shared<Data::Walk>(data->files->files, data->files->files.size())};
    }

    // RT64 asks for the size, makes a buffer of it, and then loads. The clean form of a DDS file can be 20 bytes longer.
    size_t Pack::getSize(const std::string &path) const {
        if (path == ReplacementDatabaseFilename) return data->database.size();
        const size_t *at = data->find(path);
        if (!at || !picture(path)) return 0;
        const uint64_t size = data->files->size(*at);
        return size && size <= PackPictureMax ? size_t(size) + 20 : 0;
    }

    bool Pack::load(const std::string &path, uint8_t *to, size_t count) const {
        if (path == ReplacementDatabaseFilename) {
            if (count < data->database.size() || data->database.empty()) return false;
            memcpy(to, data->database.data(), data->database.size());
            return true;
        }
        const size_t size = getSize(path);
        if (!size || count < size) return false;
        std::string reason;
        try {
            size_t bytes = size - 20; // RT64's own buffer holds the file, and it changes to its clean form there.
            if (!data->files->read(*data->find(path), to)) reason = "it cannot be read";
            else reason = checkPicture(to, bytes, count);
            if (reason.empty()) {
                memset(to + bytes, 0, count - bytes);
                return true;
            }
        } catch (const std::exception &) {
            reason = "the computer has no free memory";
            if (auto *memory = PictureMemory::current()) memory->failed = true;
        }
        if (const auto *memory = PictureMemory::current(); memory && (memory->wanted || memory->failed)) return false; // This picture gets another try.
        if (data->files->made) return false; // The port decided that this picture stays original.
        std::lock_guard lock(data->mutex);
        if (++data->broken <= 10)
            fprintf(stderr, "RT64 texture pack: the picture %s stays original: %s.\n", path.c_str(), reason.c_str());
        else if (data->broken == 11) fprintf(stderr, "RT64 texture pack: more pictures stay original.\n");
        return false;
    }

    PackFiles &Pack::source() const { return *data->files; }

    std::atomic<uint64_t> *Pack::cardSize(const std::string &path) const {
        const size_t *at = data->find(path);
        return at && picture(path) ? &data->cardSizes[*at] : nullptr;
    }

    bool Pack::exists(const std::string &path) const { return path == ReplacementDatabaseFilename || data->find(path); }

    std::string Pack::makeCanonical(const std::string &path) const {
        const size_t *at = data->find(path);
        return at ? data->files->files[*at].path : std::string();
    }

    std::unique_ptr<Pack> openPack(const fs::path &path, PackStop stop, int seconds, PackKeep keep) {
        struct None : PackFiles {
            explicit None(std::string reason) { failure = std::move(reason); }
            bool read(size_t, uint8_t *) const override { return false; }
        };
        PackEnd limit;
        limit.stop = std::move(stop);
        limit.last = PackEnd::Clock::now() + std::chrono::seconds(seconds);
        try {
            std::error_code error;
            const auto status = fs::status(path, error);
            if (fs::is_directory(status)) return std::make_unique<Pack>(openPackFolder(path, limit), limit, keep);
            if (fs::is_regular_file(status)) return std::make_unique<Pack>(openPackArchive(path, limit), limit, keep);
            return std::make_unique<Pack>(std::make_unique<None>("it is missing"));
        } catch (const std::exception &error) {
            return std::make_unique<Pack>(std::make_unique<None>(std::string("it cannot be read (") + error.what() + ")"));
        }
    }
}
