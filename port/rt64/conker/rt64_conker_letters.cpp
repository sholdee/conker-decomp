// The new letters, speech bubbles and painted pictures as a texture pack in memory (rt64_conker_letters.h, rt64_conker_bubbles.h,
// rt64_conker_painted.h).
#include "xxHash/xxh3.h"
#include "gbi/rt64_f3d.h"
#include "common/rt64_load_types.h"
#include "common/rt64_tmem_hasher.h"
#include "common/rt64_tmem_decoder.h"
#include "rt64_conker_pack.h"
#include "rt64_conker_painted.h"
#include "../original_names.h"
#include "../tile_joins.h"
#include "../screen_names.h"
#include <cstdio>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <deque>
#include <fstream>
#include <functional>
#include <mutex>
#include <optional>
#include <set>
#include <thread>
#include <unordered_map>

namespace RT64::Conker {
    namespace {
        // The folder of the made pictures.
        const std::string Folder = "sloprano64 letters/";

        // The textures of the game from which the port makes pictures. RT64 brings one before it asks for the picture. The
        // names say what the bytes are, so they never change.
        struct Kept {
            std::vector<uint8_t> memory;
            LoadTile tile;
            uint32_t width, height, palette;
        };
        std::atomic<size_t> keptCount = 0; // of all packs
        // They belong to one pack and go with it. When the row goes on again, RT64 brings the textures that it still has.
        class KeptTextures {
            mutable std::mutex mutex;
            mutable std::condition_variable changed;
            std::unordered_map<uint64_t, Kept> kept;

        public:
            std::atomic<bool> stopped = false; // The pack goes: no waits, and no picture is finished.
            KeptTextures() = default;
            KeptTextures(const KeptTextures &) = delete;
            ~KeptTextures() { keptCount -= kept.size(); }
            void keep(uint64_t name, Kept &&texture) {
                {
                    std::lock_guard lock(mutex);
                    if (kept.emplace(name, std::move(texture)).second) ++keptCount;
                }
                changed.notify_all();
            }
            void stop() {
                {
                    std::lock_guard lock(mutex);
                    stopped = true;
                }
                changed.notify_all();
            }
            // The texture. If it is not there, this waits for it until end.
            std::optional<Kept> find(uint64_t name, std::chrono::steady_clock::time_point end = {}) const {
                std::unique_lock lock(mutex);
                const auto ready = [&] { return stopped || kept.count(name) > 0; };
                if (end > std::chrono::steady_clock::now() && !ready()) {
                    ++NeighborWait::active;
                    changed.wait_until(lock, end, ready);
                    --NeighborWait::active;
                }
                const auto at = kept.find(name);
                return at == kept.end() ? std::nullopt : std::optional<Kept>(at->second);
            }
        };

        Painted decode(const Kept &texture) {
            std::vector<uint32_t> texels;
            TMEMDecoder::decodeToRGBA32(texture.memory.data(), texture.tile, texture.width, texture.height, texture.palette, texels);
            Painted picture{int(texture.width), int(texture.height), std::vector<uint8_t>(texels.size() * 4)};
            memcpy(picture.texels.data(), texels.data(), picture.texels.size());
            return picture;
        }
        // The tiles around this one. The game loads all tiles of a word together, so they are there, or come very soon.
        struct Around {
            std::optional<Painted> right, left, below, above;
            Around(const KeptTextures &textures, uint64_t name) {
                const auto end = std::chrono::steady_clock::now() + NeighborWait::longest;
                const auto find = [&](uint64_t neighbor) -> std::optional<Painted> {
                    const auto texture = textures.find(neighbor, end);
                    return texture ? std::optional<Painted>(decode(*texture)) : std::nullopt;
                };
                for (const TileJoin &join : tileJoins) {
                    if (join.name == name) (join.side == TileJoin::ToRight ? right : below) = find(join.neighbor);
                    if (join.neighbor == name) (join.side == TileJoin::ToRight ? left : above) = find(join.name);
                }
            }
            Neighbors all() const {
                const auto at = [](const std::optional<Painted> &tile) { return tile ? &*tile : nullptr; };
                return {at(right), at(left), at(below), at(above)};
            }
        };

        // Makes painted pictures ahead on its own threads. RT64 has one thread that loads pictures, and a menu needs about 20
        // of them at once.
        class Makers {
            using Make = std::function<std::vector<uint8_t>(uint64_t)>; // Empty: the picture stays original.
            struct Work { bool begun = false, done = false; std::vector<uint8_t> bytes; };
            const Make make;
            std::mutex mutex;
            std::condition_variable changed;
            std::deque<uint64_t> line;
            std::unordered_map<uint64_t, Work> works;
            std::vector<std::thread> threads;
            bool stopped = false;

            void run() {
                std::unique_lock lock(mutex);
                for (;;) {
                    changed.wait(lock, [&] { return stopped || !line.empty(); });
                    if (stopped) return;
                    const uint64_t name = line.front();
                    line.pop_front();
                    works[name].begun = true;
                    lock.unlock();
                    std::vector<uint8_t> bytes;
                    bool failed = false;
                    try { bytes = make(name); } catch (const std::exception &) { failed = true; }
                    lock.lock();
                    if (failed) works.erase(name); // take() makes it, and tells RT64 if there is no memory.
                    else works[name].bytes = std::move(bytes), works[name].done = true;
                    changed.notify_all();
                }
            }

        public:
            explicit Makers(Make make) : make(std::move(make)) {}
            // From here on, there is no picture any more, and nothing waits.
            void stop() {
                {
                    std::lock_guard lock(mutex);
                    stopped = true;
                }
                changed.notify_all();
            }
            ~Makers() {
                stop();
                for (std::thread &thread : threads) thread.join();
            }
            void start(uint64_t name) {
                std::lock_guard lock(mutex);
                if (stopped || works.count(name)) return;
                try {
                    if (threads.empty())
                        for (unsigned i = 0; i < std::clamp(std::thread::hardware_concurrency() / 4, 1u, 4u); ++i) threads.emplace_back([this] { run(); });
                } catch (const std::exception &) {} // Fewer threads. With none, take() makes each picture.
                if (threads.empty()) return;
                line.push_back(name);
                works[name];
                changed.notify_all();
            }
            // The picture, made ahead or now.
            std::vector<uint8_t> take(uint64_t name) {
                {
                    std::unique_lock lock(mutex);
                    if (const auto at = works.find(name); at != works.end() && !at->second.begun) {
                        line.erase(std::find(line.begin(), line.end(), name));
                        works.erase(at);
                    }
                    changed.wait(lock, [&] { return stopped || !works.count(name) || works[name].done; });
                    if (stopped) return {};
                    if (const auto at = works.find(name); at != works.end()) {
                        std::vector<uint8_t> bytes = std::move(at->second.bytes);
                        works.erase(at);
                        return bytes;
                    }
                }
                return make(name);
            }
        };

        struct LetterFiles : PackFiles {
            void keep(uint64_t name, const std::vector<uint8_t> &memory, const LoadTile &tile, uint32_t width, uint32_t height,
                      uint32_t palette) override {
                const auto bubble = [&](const BubbleKind &kind) { return kind.name == name; };
                if (!std::binary_search(painted.begin(), painted.end(), name) && std::none_of(std::begin(BubbleKinds), std::end(BubbleKinds), bubble)) return;
                // The decoder reads the whole texture memory, and RT64 always gives all of it. It also divides by the length of a row.
                if (memory.size() < 4096 || !tile.line || !width || !height || width > 256 || height > 256) return;
                textures.keep(name, Kept{memory, tile, width, height, palette});
            }
            void start(const std::string &path) const override {
                const uint64_t name = strtoull(path.c_str() + Folder.size(), nullptr, 16);
                if (std::binary_search(painted.begin(), painted.end(), name)) makers.start(name);
            }
            void stop() const override { textures.stop(), makers.stop(); }
            mutable KeptTextures textures;
            mutable Makers makers{[this](uint64_t name) { return makePainted(name); }}; // Its threads end before the textures go.

            // One name of RT64 for a new letter. The game can read a letter with or without the empty row above it.
            struct Picture { size_t letter; int skip; };
            std::vector<Letter> letters;
            std::vector<Picture> pictures; // files[i + 1]. After them, the bubbles and the painted pictures.
            std::vector<uint64_t> painted; // The names of the painted pictures.
            std::string database;          // files[0]

            static void head(uint8_t *to, int width, int height) {
                memset(to, 0, DdsHead);
                const auto put = [&](size_t at, uint32_t value) { memcpy(to + at, &value, 4); };
                memcpy(to, "DDS ", 4);
                put(4, 124), put(8, 0x100F), put(12, uint32_t(height)), put(16, uint32_t(width));
                put(20, uint32_t(width) * 4), put(28, 1), put(76, 32), put(80, 0x41), put(88, 32);
                put(92, 0xFF), put(96, 0xFF00), put(100, 0xFF0000), put(104, 0xFF000000), put(108, 0x1000);
            }

            // It takes about 5 milliseconds.
            bool readBubble(const BubbleKind &kind, uint8_t *to) const {
                const auto texture = textures.find(kind.name);
                const size_t start = texture ? size_t(texture->tile.tmem) * 8 : 0, count = size_t(kind.side) * size_t(kind.side);
                if (!texture || start + count > texture->memory.size()) return false;
                const Bubble bubble = sharpBubble(texture->memory.data() + start, kind);
                head(to, bubble.side, bubble.side);
                for (size_t i = 0; i < bubble.grey.size(); ++i) {
                    memset(to + DdsHead + i * 4, bubble.grey[i], 3);
                    to[DdsHead + i * 4 + 3] = bubble.cover[i];
                }
                return true;
            }

            // It takes about 10 milliseconds, while the game goes on.
            std::vector<uint8_t> makePainted(uint64_t name) const {
                const auto texture = textures.find(name);
                if (!texture || paintedOriginal(texture->tile.fmt, texture->tile.siz, texture->width, texture->height)) return {};
                const Painted picture = decode(*texture);
                if (drawnFromTexels(picture)) return {};
                const Painted sharp = sharpPainted(picture, Around(textures, name).all(), &textures.stopped);
                if (sharp.texels.empty()) return {};
                std::vector<uint8_t> file(DdsHead + sharp.texels.size());
                head(file.data(), sharp.width, sharp.height);
                memcpy(file.data() + DdsHead, sharp.texels.data(), sharp.texels.size());
                return file;
            }
            bool readPainted(uint64_t name, uint8_t *to) const {
                const std::vector<uint8_t> file = makers.take(name);
                if (file.empty()) return false;
                memcpy(to, file.data(), file.size());
                return true;
            }

            // The words of the menus with a painted background: 16-bit colors, 64x22.
            static bool paintedOriginal(uint8_t format, uint8_t size, uint32_t width, uint32_t height) {
                return format == G_IM_FMT_RGBA && size == G_IM_SIZ_16b && width == 64 && height == 22;
            }

            uint64_t size(size_t index) const override {
                const size_t first = pictures.size() + std::size(BubbleKinds) + 1;
                if (index < first) return files[index].size;
                const auto texture = textures.find(painted[index - first]);
                return texture ? DdsHead + uint64_t(texture->width) * texture->height * LetterScale * LetterScale * 4 : 0;
            }

            bool read(size_t index, uint8_t *to) const override {
                if (!index) {
                    memcpy(to, database.data(), database.size());
                    return true;
                }
                if (index > pictures.size()) {
                    index -= pictures.size() + 1;
                    return index < std::size(BubbleKinds) ? readBubble(BubbleKinds[index], to) : readPainted(painted[index - std::size(BubbleKinds)], to);
                }
                const Picture &picture = pictures[index - 1];
                const Letter &letter = letters[picture.letter];
                const size_t start = size_t(picture.skip) * size_t(letter.width);
                head(to, letter.width, letter.height - picture.skip);
                // The game takes its color from elsewhere: the letter is the same number in all four parts, as in the font.
                for (size_t i = start; i < letter.shades.size(); ++i) memset(to + DdsHead + (i - start) * 4, letter.shades[i], 4);
                return true;
            }

            static constexpr size_t DdsHead = 128;
        };

        // The name that RT64 gives to this letter in the texture memory. The game loads it as one block, which exchanges
        // the two words of each 8 bytes in odd rows.
        uint64_t letterName(const Letter &letter, int skip) {
            std::vector<uint8_t> memory(8192);
            const size_t width = size_t(letter.width), from = size_t(skip) * width;
            for (size_t i = from; i < letter.shades.size(); ++i) memory[(i / width & 1 ? i ^ 4 : i) - from] = letter.shades[i];
            LoadTile tile{};
            tile.fmt = G_IM_FMT_I;
            tile.siz = G_IM_SIZ_8b;
            tile.line = uint16_t(width / 8);
            return TMEMHasher::hash(memory.data(), tile, uint16_t(width), uint16_t(letter.height - skip), 0, PackHashVersion);
        }
    }

    size_t keptTextures() { return keptCount; }

    std::unique_ptr<Pack> openLetters(const std::filesystem::path &rom) {
        auto files = std::make_unique<LetterFiles>();
        files->made = true;
        try {
            std::error_code error;
            std::vector<uint8_t> bytes(FontEnd - FontStart);
            // A pipe would wait for its writer.
            std::ifstream in;
            if (std::filesystem::is_regular_file(rom, error)) in.open(rom, std::ios::binary);
            std::vector<Letter> font;
            if (!in.is_open() || !in.seekg(FontStart) || !in.read(reinterpret_cast<char *>(bytes.data()), std::streamsize(bytes.size())))
                files->failure = "the ROM cannot be read";
            else if (font = readFont(bytes); font.empty()) files->failure = "the ROM has no font at its place";
            std::set<uint64_t> names; // The font has some letters twice.
            std::string textures;
            files->files.push_back({"rt64.json", 0});
            // pixels: 0 if only the game's texture tells the size. Then RT64 makes the picture while the game goes on.
            const auto add = [&](uint64_t name, size_t pixels) {
                char hash[17];
                snprintf(hash, sizeof(hash), "%016llx", (unsigned long long)name);
                const std::string path = Folder + hash + ".dds";
                files->files.push_back({path, pixels ? LetterFiles::DdsHead + pixels * 4 : 0});
                textures += std::string(textures.empty() ? "" : ",") + "{\"path\":\"" + path + "\",\"hashes\":{\"rt64\":\"" + hash + "\"}" +
                            (pixels ? "}" : ",\"operation\":\"stream\"}");
            };
            for (size_t i = 0; i < font.size(); ++i) {
                if (std::find(std::begin(LettersLeftOut), std::end(LettersLeftOut), i) != std::end(LettersLeftOut)) {
                    for (const int skip : {0, 1}) names.insert(letterName(font[i], skip));
                    continue;
                }
                bool drawn = false;
                for (const int skip : {0, 1}) {
                    const uint64_t name = letterName(font[i], skip);
                    if (!names.insert(name).second) continue;
                    if (!drawn) files->letters.push_back(sharpLetter(font[i]));
                    drawn = true;
                    const Letter &letter = files->letters.back();
                    files->pictures.push_back({files->letters.size() - 1, skip * LetterScale});
                    add(name, letter.shades.size() - size_t(skip * LetterScale) * size_t(letter.width));
                }
            }
            for (const BubbleKind &kind : BubbleKinds) names.insert(kind.name), add(kind.name, size_t(kind.side * LetterScale) * size_t(kind.side * LetterScale));
            for (const uint64_t name : screenNames)
                if (!originalName(name) && names.insert(name).second) files->painted.push_back(name), add(name, 0);
            // "stall": RT64 waits for the picture before it draws the letter, so no original shows first. The pictures are
            // small and already in the memory. The painted pictures take longer and come as those of a player's pack.
            files->database = "{\"configuration\":{\"configurationVersion\":3,\"hashVersion\":" + std::to_string(PackHashVersion) +
                              ",\"defaultOperation\":\"stall\",\"autoPath\":\"rt64\",\"defaultShift\":\"none\"},\"textures\":[" + textures + "]}";
            files->files[0].size = files->database.size();
        } catch (const std::exception &) {
            files->failure = "the computer has no free memory";
        }
        return std::make_unique<Pack>(std::move(files));
    }
}
