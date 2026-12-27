// CPU cases for "Sharper text": the methods that draw the letters, the speech bubbles and the painted
// menu pictures again (rt64_conker_letters.h, rt64_conker_bubbles.h, rt64_conker_painted.h) with made shapes, the font of the
// US ROM, and RT64's texture cache with the new pictures below a texture pack.
#pragma once
#include "../../screen_names.h"
#include "../../original_names.h"
#include "../../tile_joins.h"
#include "../rt64_conker_painted.h"
#include "made_font.h"
#include "pack_cases.h"

#include <numeric>
#include <set>

namespace RT64::Conker {
    inline void letterCheck(bool ok, const std::string &what) { if (!ok) throw std::runtime_error("sharper text: " + what); }

    // A letter from rows of text: a digit is a shade, 0 to 9 for nothing to all of the texel.
    inline Letter madeLetter(const std::vector<std::string> &rows) {
        Letter letter{8, int(rows.size()), {}};
        for (const std::string &row : rows)
            for (int x = 0; x < 8; ++x) letter.shades.push_back(uint8_t((row[size_t(x)] - '0') * LetterPeak / 9));
        return letter;
    }

    // A pack of the player: one plain picture for each of these names.
    inline std::unique_ptr<Pack> namedPack(const std::vector<uint64_t> &names) {
        auto files = std::make_unique<MemoryFiles>();
        std::string list;
        for (const uint64_t name : names) {
            char text[100];
            snprintf(text, sizeof text, "%s{\"path\":\"%016llx.dds\",\"hashes\":{\"rt64\":\"%016llx\"}}", list.empty() ? "" : ",",
                     (unsigned long long)name, (unsigned long long)name);
            list += text;
            files->add(std::string(strstr(text, "path") + 7, 20), plainDds(8, 8));
        }
        // Without the first part, RT64 moves these pictures by half a texel. Then a quick thread and a slow one differ below.
        files->add(ReplacementDatabaseFilename, packText("{\"configuration\":{\"defaultShift\":\"none\"},\"textures\":[" + list + "]}"));
        return std::make_unique<Pack>(std::move(files));
    }

    inline void probeLetterMethod() {
        const std::pair<const char *, std::vector<std::string>> shapes[] = {
            {"a bar", {"00000000", "00099000", "00099000", "00099000", "00099000", "00099000", "00000000"}},
            {"a thin line", {"00000000", "00090000", "00090000", "00090000", "00090000", "00090000", "00000000"}},
            {"a slanted line", {"00000000", "00000093", "00000393", "00003930", "00039300", "00393000", "00930000"}},
            {"a ring", {"00000000", "00289820", "00820280", "00900090", "00820280", "00289820", "00000000"}},
            {"a dot above a line", {"00000000", "00090000", "00000000", "00090000", "00090000", "00090000", "00090000"}},
            {"a grey sign", {"00000000", "00555000", "00555000", "00555000", "00000000", "00000000", "00000000"}},
        };
        for (const auto &[name, rows] : shapes) {
            const Letter from = madeLetter(rows), to = sharpLetter(from);
            const std::string what = name;
            letterCheck(to.width == from.width * LetterScale && to.height == from.height * LetterScale &&
                        to.shades.size() == size_t(to.width) * size_t(to.height), what + ": the size");
            letterCheck(*std::max_element(to.shades.begin(), to.shades.end()) == LetterPeak, what + ": the brightest shade");
            Shape before(from.width, from.height), after(to.width, to.height);
            double was = 0, is = 0;
            for (size_t i = 0; i < from.shades.size(); ++i) was += before.values[i] = float(from.shades[i]) / LetterPeak;
            for (size_t i = 0; i < to.shades.size(); ++i) is += after.values[i] = float(to.shades[i]) / LetterPeak;
            is /= LetterScale * LetterScale;
            letterCheck(is > 0.93 * was && is < 1.07 * was, what + ": the ink was " + std::to_string(was) + " and is " + std::to_string(is));
            letterCheck(partsOf(after, 0.5f) == partsOf(before, 0.25f), what + ": the number of parts");
            // Sharp: only a few pixels are neither letter nor background.
            const auto grey = std::count_if(to.shades.begin(), to.shades.end(), [](uint8_t shade) { return shade > 24 && shade < 216; });
            letterCheck(double(grey) < 0.12 * double(to.shades.size()), what + ": soft edges");
        }
        const Letter nothing = sharpLetter(madeLetter({"00000000", "00000000"}));
        letterCheck(std::all_of(nothing.shades.begin(), nothing.shades.end(), [](uint8_t shade) { return !shade; }), "an empty letter");
    }

    inline void probeFontReader() {
        const PackBytes good = madeFont();
        const std::vector<Letter> font = readFont(good);
        letterCheck(font.size() == FontLetters && font[0].width == 8 && font[0].height == 6, "a good font");
        letterCheck(font[2].shades[8] == 0 && font[2].shades[9] == 0x30 && font[2].shades[12] == 0x30 && font[2].shades[13] == 0 && font[2].shades[1] == 0,
                    "the runs of a letter");
        const auto bad = [&](const std::string &what, const std::function<void(PackBytes &)> &change) {
            PackBytes bytes = good;
            change(bytes);
            letterCheck(readFont(bytes).empty(), what);
        };
        bad("no bytes", [](PackBytes &b) { b.clear(); });
        bad("a cut font", [](PackBytes &b) { b.pop_back(); });
        bad("a cut head", [](PackBytes &b) { b.resize(b.size() - 9); });
        bad("a letter without a size", [](PackBytes &b) { b[7] = 0; });
        bad("a letter that goes on after the end", [](PackBytes &b) { b[4] = 0xFF; });
        bad("a wide letter", [](PackBytes &b) { b[0] = 64; });
        bad("a tall letter", [](PackBytes &b) { b[1] = 62; });
        uint32_t seed = 1; // Any bytes give a font or none, and never a read outside.
        for (int i = 0; i < 2000; ++i) {
            PackBytes bytes = good;
            for (int k = 0; k < 6; ++k) {
                seed = seed * 1103515245 + 12345;
                bytes[(seed >> 8) % (k < 3 ? 60 : bytes.size())] = uint8_t(seed >> 3);
            }
            readFont(bytes);
        }
    }

    inline bool bubbleName(uint64_t name) {
        return std::any_of(std::begin(BubbleKinds), std::end(BubbleKinds), [&](const BubbleKind &kind) { return kind.name == name; });
    }

    // A round bubble in the form of the game: grey from 10 to 15, transparency in steps of 3, and the words of odd rows
    // exchanged. The left half is darker.
    inline PackBytes madeBubble(int side) {
        PackBytes texels(size_t(side) * size_t(side));
        for (int y = 0; y < side; ++y)
            for (int x = 0; x < side; ++x) {
                const float middle = float(side) / 2 - 0.5f, away = std::hypot(float(x) - middle, float(y) - middle);
                const int cover = int(std::lround(std::clamp(float(side) * 0.45f - away + 0.5f, 0.0f, 1.0f) * 5)) * 3;
                texels[size_t(y * side + (y & 1 ? x ^ 4 : x))] = uint8_t((x < side / 2 ? 0xA0 : 0xF0) | cover);
            }
        return texels;
    }

    inline void probeBubbleMethod() {
        for (const BubbleKind &kind : BubbleKinds) {
            const PackBytes texels = madeBubble(kind.side);
            const Bubble bubble = sharpBubble(texels.data(), kind);
            const std::string what = "a bubble of " + std::to_string(kind.side) + " texels: ";
            const int side = bubble.side;
            letterCheck(side == kind.side * LetterScale && bubble.grey.size() == size_t(side) * size_t(side) && bubble.cover.size() == bubble.grey.size(), what + "the size");
            double was = 0, is = 0;
            for (const uint8_t texel : texels) was += (texel & 15) / 15.0;
            for (const uint8_t cover : bubble.cover) is += cover / 255.0 / (LetterScale * LetterScale);
            letterCheck(is > 0.96 * was && is < 1.04 * was, what + "the area was " + std::to_string(was) + " and is " + std::to_string(is));
            const auto at = [&](const std::vector<uint8_t> &from, int x, int y) { return int(from[size_t(y) * size_t(side) + size_t(x)]); };
            for (int y = 0; y < side; ++y)
                for (int x = 0; x < side / 2; ++x)
                    letterCheck(std::abs(at(bubble.cover, x, y) - at(bubble.cover, side - 1 - x, y)) <= 2, what + "a row is not in its place");
            letterCheck(!at(bubble.cover, 0, 0) && at(bubble.cover, side / 2, side / 2) == 255, what + "the corner or the middle");
            letterCheck(std::abs(at(bubble.grey, side / 4, side / 2) - 170) < 3 && at(bubble.grey, side * 3 / 4, side / 2) > 252, what + "the grey");
        }
    }

    // A painted picture from rows of text: '.' is nothing, each other sign a color.
    inline Painted madePainted(const std::vector<std::string> &rows, const std::function<std::array<uint8_t, 4>(char)> &color) {
        Painted picture{int(rows[0].size()), int(rows.size()), {}};
        for (const std::string &row : rows)
            for (const char sign : row)
                for (const uint8_t part : color(sign)) picture.texels.push_back(part);
        return picture;
    }

    inline void probePaintedMethod() {
        const auto color = [](char sign) -> std::array<uint8_t, 4> {
            if (sign == 'r') return {200, 30, 20, 255};
            if (sign == 'g') return {20, 160, 40, 255};
            return {0, 0, 255, 0}; // Hidden blue: it must never show.
        };
        const auto at = [](const Painted &picture, int x, int y, size_t part) {
            return int(picture.texels[(size_t(y) * size_t(picture.width) + size_t(x)) * 4 + part]);
        };
        const std::vector<std::string> plain(16, std::string(16, 'r'));
        const Painted same = sharpPainted(madePainted(plain, color));
        letterCheck(same.width == 16 * LetterScale && same.height == 16 * LetterScale, "painted: the size");
        for (size_t i = 0; i < same.texels.size(); ++i)
            letterCheck(std::abs(int(same.texels[i]) - color('r')[i % 4]) <= 1, "painted: a plain picture changes");
        // A thin bar through two pictures has no gap at the join. A closed shape that touches the side still gets its round end.
        std::vector<std::string> bar(32, std::string(32, '.')), disc = bar;
        for (int y = 14; y < 18; ++y) bar[size_t(y)] = std::string(32, 'r');
        disc[14] = disc[17] = std::string(24, '.') + "rrrrrrr.", disc[15] = disc[16] = std::string(24, '.') + "rrrrrrrr";
        const Painted through = sharpPainted(madePainted(bar, color)), whole = sharpPainted(madePainted(disc, color));
        for (const int x : {0, 1, 128, 254, 255}) letterCheck(at(through, x, 128, 3) == 255, "painted: a bar has a gap at the side");
        letterCheck(at(whole, 200, 128, 3) == 255 && at(whole, 255, 121, 3) < 128, "painted: a closed shape goes on at the side");
        // A slanted bar through two tiles: with the neighbor, both halves are as in one picture. Alone, the bar has a step.
        for (const bool below : {false, true}) {
            const auto part = [&](int from, int to) {
                Painted tile{below ? 32 : to - from, below ? to - from : 32, {}};
                for (int y = 0; y < tile.height; ++y)
                    for (int x = 0; x < tile.width; ++x) {
                        const float along = float(below ? y : x) + float(from), across = float(below ? x : y);
                        const float inside = std::clamp(5.5f - std::abs(across - 8 - along * 0.25f), 0.0f, 1.0f);
                        for (const int value : {200, int(along * 3), 40, int(std::lround(inside * 255))}) tile.texels.push_back(uint8_t(value));
                    }
                return tile;
            };
            const Painted one = part(0, 64), first = part(0, 32), second = part(32, 64), all = sharpPainted(one);
            Neighbors after, before;
            (below ? after.below : after.right) = &second, (below ? before.above : before.left) = &first;
            const Painted halves[] = {sharpPainted(first, after), sharpPainted(second, before)}, alone[] = {sharpPainted(first), sharpPainted(second)};
            // What the player sees: a color counts as much as its opacity.
            const auto seen = [&](const Painted &tile, int along, int across, size_t c) {
                const int x = below ? across : along, y = below ? along : across;
                return c == 3 ? at(tile, x, y, 3) : at(tile, x, y, c) * at(tile, x, y, 3) / 255;
            };
            int worst = 0, step = 0;
            for (int i = 0; i < 256; ++i)
                for (int k = 248; k < 264; ++k)
                    for (size_t c = 0; c < 4; ++c) {
                        const size_t half = size_t(k >= 256);
                        const int whole = seen(all, k, i, c);
                        worst = std::max(worst, std::abs(whole - seen(halves[half], k % 256, i, c)));
                        step = std::max(step, std::abs(whole - seen(alone[half], k % 256, i, c)));
                    }
            letterCheck(worst <= 3 && step > 60, "painted: two tiles differ by " + std::to_string(worst) + " from one picture, and alone by " + std::to_string(step));
        }
        // Two colors side by side: both stay, nothing goes past them, and the edge is two texels wide.
        // Without the step that moves the colors apart, it is two and a half.
        const Painted sides = sharpPainted(madePainted(std::vector<std::string>(16, "rrrrrrrrgggggggg"), color));
        int between = 0;
        for (int x = 0; x < sides.width; ++x) {
            const int red = at(sides, x, 60, 0);
            letterCheck(red >= 19 && red <= 201 && at(sides, x, 60, 3) == 255, "painted: a color that is not in the picture");
            between += red > 30 && red < 190;
        }
        letterCheck(at(sides, 20, 60, 0) > 198 && at(sides, 108, 60, 0) < 22 && between < 5 * LetterScale / 2, "painted: the edge has " + std::to_string(between) + " pixels");
        // A round red shape on nothing: its area stays, and the hidden blue stays hidden.
        std::vector<std::string> rows(24, std::string(24, '.'));
        for (int y = 0; y < 24; ++y)
            for (int x = 0; x < 24; ++x)
                if (std::hypot(float(x) - 11.5f, float(y) - 11.5f) < 8) rows[size_t(y)][size_t(x)] = 'r';
        const Painted from = madePainted(rows, color), round = sharpPainted(from);
        double was = 0, is = 0;
        for (size_t i = 3; i < from.texels.size(); i += 4) was += from.texels[i] / 255.0;
        for (size_t i = 0; i < round.texels.size(); i += 4) {
            is += round.texels[i + 3] / 255.0 / (LetterScale * LetterScale);
            letterCheck(round.texels[i + 3] < 8 || round.texels[i + 2] < 60, "painted: a hidden color shows");
        }
        letterCheck(is > 0.95 * was && is < 1.05 * was, "painted: the area was " + std::to_string(was) + " and is " + std::to_string(is));
        letterCheck(drawnFromTexels(from) && !drawnFromTexels(madePainted({"rg.", "..r"}, color)) && drawnFromTexels(madePainted(plain, color)),
                    "painted: the rule for drawings from texels");
    }

    // The letters of the ROM as RT64 gets them.
    inline void probeLetterPack(const char *rom) {
        const PackFolder made; // a new folder, which goes with this object
        const std::filesystem::path &folder = made.root;
        const auto file = [&](const char *called, size_t size) {
            PackBytes bytes(size);
            const PackBytes font = madeFont();
            for (size_t i = 0; i < font.size() && FontStart + i < size; ++i) bytes[FontStart + i] = font[i];
            std::ofstream(folder / called, std::ios::binary).write(reinterpret_cast<const char *>(bytes.data()), std::streamsize(size));
            return folder / called;
        };
        letterCheck(openLetters(folder / "gone")->failure == "the ROM cannot be read" && openLetters(folder)->failure == "the ROM cannot be read" &&
                    openLetters({})->failure == "the ROM cannot be read", "a file that is not there");
        letterCheck(openLetters(file("short", FontEnd - 1))->failure == "the ROM cannot be read", "a file that is too short");
        letterCheck(openLetters(file("made", FontEnd))->failure.empty(), "a made font");
        std::ofstream(folder / "other", std::ios::binary) << std::string(FontEnd, '\0');
        letterCheck(openLetters(folder / "other")->failure == "the ROM has no font at its place", "a file without the font");

        // Each letter of the ROM keeps its ink. The largest change is 4 percent.
        PackBytes romBytes(FontEnd - FontStart);
        std::ifstream in(rom, std::ios::binary);
        letterCheck(in.seekg(FontStart) && in.read(reinterpret_cast<char *>(romBytes.data()), std::streamsize(romBytes.size())), "no ROM");
        const std::vector<Letter> font = readFont(romBytes);
        letterCheck(font.size() == FontLetters, "the font of the ROM");
        const auto ink = [](const Letter &letter) { return std::accumulate(letter.shades.begin(), letter.shades.end(), 0.0) / LetterPeak; };
        for (size_t i = 0; i < font.size(); ++i) {
            const double was = ink(font[i]), is = ink(sharpLetter(font[i])) / (LetterScale * LetterScale);
            letterCheck(is >= 0.95 * was && is <= 1.05 * was,
                        "letter " + std::to_string(i) + ": the ink was " + std::to_string(was) + " and is " + std::to_string(is));
        }

        const auto start = std::chrono::steady_clock::now();
        const auto pack = openLetters(rom);
        const auto time = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count();
        letterCheck(pack->failure.empty(), pack->failure);
        // The font has 79 different letters. Two signs stay original, and each other one has two names. The four bubbles and
        // the painted pictures come after them: all other names of the table except the 62 of original_names.h. All names are
        // in the table that comes from the ROM by another way (port/tools/texnames), so the letters are the right ones.
        constexpr size_t letters = 2 * 77, painted = std::size(screenNames) - 2 * 79 - 4 - std::size(originalNames);
        letterCheck(pack->entries == letters + 4 + painted && !pack->png, std::to_string(pack->entries) + " pictures");
        size_t known = 0, waiting = 0;
        for (auto at = pack->begin(); at != pack->end(); ++at) {
            const std::string path = *at;
            if (path == ReplacementDatabaseFilename) continue;
            const uint64_t called = std::stoull(path.substr(path.size() - 20, 16), nullptr, 16);
            known += screenName(called);
            letterCheck(!originalName(called), "a picture that stays original has a new one");
            if (bubbleName(called)) continue; // The game did not load it yet.
            if (!pack->getSize(path)) { // Nor this painted picture.
                waiting++;
                continue;
            }
            std::vector<uint8_t> bytes(pack->getSize(path));
            letterCheck(pack->load(path, bytes.data(), bytes.size()), "a picture does not load");
            uint8_t most = 0;
            for (size_t i = 148; i + 4 <= bytes.size(); i += 4) {
                letterCheck(bytes[i] == bytes[i + 1] && bytes[i] == bytes[i + 2] && bytes[i] == bytes[i + 3], "a letter with a color");
                most = std::max(most, bytes[i]);
            }
            letterCheck(most > 200 && most <= LetterPeak, "a pale letter: " + std::to_string(most));
        }
        letterCheck(known == pack->entries, "only " + std::to_string(known) + " names are in the table");

        // A tile gets the edge of its neighbor, also if the game loads the neighbor a little later. Without it, the tile comes alone.
        const TileJoin join = tileJoins[std::size(tileJoins) - 1];
        const auto keep = [&](uint64_t name, int start) {
            PackBytes memory(4096);
            for (size_t i = 0; i < memory.size(); ++i) memory[i] = uint8_t(i % 4 == 3 ? 255 : start + int(i / 8 * 40));
            LoadTile tile{};
            tile.fmt = G_IM_FMT_RGBA, tile.siz = G_IM_SIZ_32b, tile.line = 8;
            pack->source().keep(name, memory, tile, 32, 32, 0);
        };
        const auto load = [&] {
            char path[40];
            snprintf(path, sizeof path, "sloprano64 letters/%016llx.dds", (unsigned long long)join.name);
            std::vector<uint8_t> bytes(pack->getSize(path));
            letterCheck(!bytes.empty() && pack->load(path, bytes.data(), bytes.size()), "a tile does not load");
            return bytes;
        };
        keep(join.name, 0);
        const auto alone = load();
        std::thread late([&] {
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
            keep(join.neighbor, 90);
        });
        const auto together = load();
        late.join();
        letterCheck(alone.size() == together.size() && alone != together && load() == together, "a tile does not get the edge of its neighbor");
        letterCheck(waiting == painted, std::to_string(waiting) + " painted pictures");
        printf("sharper text: %zu pictures, %.1f MiB on the card, %lld ms\n", pack->entries, double(pack->pictureBytes) / (1 << 20), (long long)time);
    }

    // 20 tiles without the tiles beside them: no two are the same, and none is beside another.
    inline std::vector<uint64_t> lonelyTiles() {
        std::vector<uint64_t> tiles;
        std::set<uint64_t> seen;
        for (const TileJoin &join : tileJoins) {
            if (tiles.size() == 20) break;
            if (seen.count(join.name) || seen.count(join.neighbor)) continue;
            tiles.push_back(join.name);
            seen.insert({join.name, join.neighbor});
        }
        letterCheck(tiles.size() == 20 && std::set<uint64_t>(tiles.begin(), tiles.end()).size() == 20, "20 different tiles");
        return tiles;
    }
    // While it lives, a picture waits 5 seconds for the tile beside it. So the time shows for sure if RT64 waits for that too.
    struct LongWait {
        const std::chrono::milliseconds before = NeighborWait::longest;
        LongWait() { NeighborWait::longest = std::chrono::seconds(5); }
        ~LongWait() { NeighborWait::longest = before; }
        LongWait(const LongWait &) = delete;
        void begun() const {
            const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(4);
            while (!NeighborWait::active) {
                letterCheck(std::chrono::steady_clock::now() < end, "no picture waits for the tile beside it");
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
        }
        void ended(std::chrono::steady_clock::time_point start, const std::string &what) const {
            const double time = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
            printf("sharper text: %s in %.1f ms while a picture waits\n", what.c_str(), time);
            letterCheck(time < 1000, what + " only after " + std::to_string(time) + " ms");
            letterCheck(!NeighborWait::active && !keptTextures(), what + ", but a picture still waits, or a texture stays in the memory");
        }
    };

    // The game ends while a picture waits for the tile beside it.
    inline void probeLetterEnd(const char *rom) {
        const Quiet quiet;
        struct Card { // It lives until the process ends, as in probePackCache. Only the cache goes.
            PackCard device;
            RenderWorker direct{&device, "test direct", RenderCommandListType::DIRECT}, copy{&device, "test copy", RenderCommandListType::COPY};
        };
        Card &card = *new Card;
        auto cache = std::make_unique<TextureCache>(&card.direct, &card.copy, 2, nullptr);
        cache->setReplacementPoolMaxSize(64 << 20);
        cache->conkerPacks.push_back(openLetters(rom));
        letterCheck(cache->loadReplacementDirectories({ReplacementDirectory("letters")}), "RT64 refuses the letters");
        const LongWait wait;
        LoadTile tile{};
        tile.fmt = G_IM_FMT_RGBA, tile.siz = G_IM_SIZ_32b, tile.line = 8;
        PackBytes memory(4096);
        for (size_t i = 0; i < memory.size(); ++i) memory[i] = uint8_t(i * 37 ^ i >> 3);
        for (const uint64_t name : lonelyTiles()) cache->queueGPUUploadTMEM(name, 1, memory.data(), int(memory.size()), 32, 32, 0, tile, false);
        wait.begun();
        const auto end = std::chrono::steady_clock::now();
        cache.reset();
        wait.ended(end, "the game ends");
    }

    // RT64's texture cache: a new letter is there at the first use, and a pack of the player wins.
    inline void probeLetterCache(const char *rom) {
        const Quiet quiet;
        struct Card { // It lives until the process ends, as in probePackCache.
            PackCard device;
            RenderWorker direct{&device, "test direct", RenderCommandListType::DIRECT}, copy{&device, "test copy", RenderCommandListType::COPY};
            TextureCache cache{&direct, &copy, 2, nullptr};
        };
        TextureCache &cache = (new Card)->cache;
        cache.setReplacementPoolMaxSize(64 << 20);
        std::vector<uint64_t> letters, painted;
        const auto all = openLetters(rom);
        bool after = false; // The letters come first, then the bubbles and the painted pictures.
        for (auto at = all->begin(); at != all->end(); ++at)
            if (const std::string path = *at; path != ReplacementDatabaseFilename) {
                const uint64_t called = std::stoull(path.substr(path.size() - 20, 16), nullptr, 16);
                if (bubbleName(called)) after = true;
                else (after ? painted : letters).push_back(called);
            }
        uint64_t frame = 1;
        std::vector<uint64_t> gone;
        // The game uploads a texture and draws it at once: no wait for the streaming threads. The scale tells the picture.
        const auto upload = [&](uint64_t hash, const PackBytes &bytes, const LoadTile &tile, int width, int height) {
            cache.queueGPUUploadTMEM(hash, frame, bytes.data(), int(bytes.size()), width, height, 0, tile, false);
            cache.waitForGPUUploads();
            uint32_t index;
            interop::float2 scale;
            interop::float3 size;
            bool on = false, mips, half;
            letterCheck(cache.useTexture(hash, frame, index, scale, size, on, mips, half) && !half, "a texture of the game is lost, or moved by half a texel");
            return on ? scale.x : 0.0f;
        };
        const auto first = [&](uint64_t hash, PackBytes bytes = {}, uint16_t place = 0) {
            LoadTile tile{};
            tile.tmem = place;
            tile.line = 1;
            bytes.resize(4096);
            return upload(hash, bytes, tile, 8, 8);
        };
        // keep: the textures of the game stay, as when the player closes the menu.
        const auto load = [&](bool sharp, const std::vector<uint64_t> &pack, bool keep = false) {
            if (!keep) {
                frame += 1000;
                cache.evict(frame, gone);
            }
            std::vector<ReplacementDirectory> places;
            if (sharp) cache.conkerPacks.push_back(openLetters(rom)), places.emplace_back("letters");
            if (!pack.empty()) cache.conkerPacks.push_back(namedPack(pack)), places.emplace_back("pack");
            letterCheck(cache.loadReplacementDirectories(places), "RT64 refuses the letters");
            cache.conkerPacks.clear();
        };
        const auto soon = [&](const std::string &what, const std::function<bool()> &done) {
            const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(20);
            while (!done()) {
                letterCheck(std::chrono::steady_clock::now() < end, what);
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
                cache.evict(frame, gone);
            }
        };
        const auto scaleOf = [&](uint64_t hash) {
            uint32_t index;
            interop::float2 scale;
            interop::float3 size;
            bool on = false, mips, half;
            return cache.useTexture(hash, frame, index, scale, size, on, mips, half) && on ? scale.x : 0.0f;
        };
        // The player turns the row on while a bubble and a letter are on the screen, and RT64 saw no bubble before. The menu waits
        // for the upload thread (live_pack.h), and then no original shows again.
        letterCheck(!first(BubbleKinds[0].name, madeBubble(BubbleKinds[0].side)) && !first(letters[1]), "a new picture before the row is on");
        load(true, {}, true);
        letterCheck(cache.conkerReady(std::chrono::seconds(20)), "the upload thread does not come to rest");
        letterCheck(scaleOf(letters[1]) >= 8 && scaleOf(BubbleKinds[0].name) == 64, "an original shows again after the menu");
        load(true, {});
        for (const uint64_t letter : letters) letterCheck(first(letter) >= 8, "an original letter shows first");
        letterCheck(!first(1), "a texture that is no letter changes");
        uint64_t used, cached, most;
        cache.getReplacementPoolStats(used, cached, most);
        letterCheck(used && used == cached && used <= all->pictureBytes * 2, "the memory of the letters: " + std::to_string(used));
        // A bubble comes from the bytes that the game loads, also from a later place in the texture memory.
        for (const BubbleKind &kind : BubbleKinds) {
            PackBytes memory(kind.side == 64 ? 0 : 256);
            const PackBytes texels = madeBubble(kind.side);
            memory.insert(memory.end(), texels.begin(), texels.end());
            letterCheck(first(kind.name, memory, uint16_t((memory.size() - texels.size()) / 8)) == float(kind.side), "an original bubble shows first");
        }
        // A painted picture comes a little later, from the texture in each form of the menus. Three kinds stay original: a word
        // with a painted background (64x22), a drawing with two colors, and a texture without a row length.
        const auto paint = [&](uint64_t name, int format, int size, int width, int height, int line, bool two = false) {
            PackBytes memory(4096);
            for (size_t i = 0; i < memory.size(); ++i) memory[i] = two ? (i / 4 % 2 ? 0xFF : 0) : uint8_t(i * 37 ^ i >> 3);
            LoadTile tile{};
            tile.fmt = uint8_t(format), tile.siz = uint8_t(size), tile.line = uint16_t(line);
            upload(name, memory, tile, width, height);
        };
        paint(painted[4], G_IM_FMT_RGBA, G_IM_SIZ_16b, 64, 22, 16);
        paint(painted[5], G_IM_FMT_RGBA, G_IM_SIZ_16b, 32, 32, 8, true);
        paint(painted[6], G_IM_FMT_RGBA, G_IM_SIZ_16b, 32, 32, 0);
        paint(painted[0], G_IM_FMT_RGBA, G_IM_SIZ_32b, 32, 32, 8);
        paint(painted[1], G_IM_FMT_RGBA, G_IM_SIZ_16b, 32, 64, 8);
        paint(painted[2], G_IM_FMT_IA, G_IM_SIZ_8b, 64, 64, 8);
        paint(painted[3], G_IM_FMT_I, G_IM_SIZ_8b, 32, 32, 4);
        soon("a painted picture does not come", [&] {
            return scaleOf(painted[0]) == 8 && scaleOf(painted[1]) == 8 && scaleOf(painted[2]) == 8 && scaleOf(painted[3]) == 8;
        });
        letterCheck(!scaleOf(painted[4]) && !scaleOf(painted[5]) && !scaleOf(painted[6]), "a picture that stays original changes");
        // A whole menu at once. The player turns the row off while the pictures are made, and on again.
        const auto menu = [&] {
            for (size_t i = 10; i < 30; ++i)
                if (scaleOf(painted[i]) != 8) return false;
            return true;
        };
        for (const bool wait : {false, true, false, true}) {
            load(true, {});
            for (size_t i = 10; i < 30; ++i) paint(painted[i], G_IM_FMT_RGBA, G_IM_SIZ_32b, 32, 32, 8);
            if (wait) soon("a picture of a menu does not come", menu);
            letterCheck(keptTextures() >= 20, "the pack does not keep the textures of a menu");
            load(false, {}, true);
            letterCheck(!keptTextures(), std::to_string(keptTextures()) + " textures stay in the memory after the row is off");
            load(true, {}, true);
            if (wait) soon("a picture of a menu does not come back", menu);
        }
        // The row goes off while a picture waits for a tile that the game does not load.
        {
            const LongWait wait;
            load(true, {});
            for (const uint64_t tile : lonelyTiles()) paint(tile, G_IM_FMT_RGBA, G_IM_SIZ_32b, 32, 32, 8);
            wait.begun();
            const auto off = std::chrono::steady_clock::now();
            load(false, {}, true);
            wait.ended(off, "the row goes off");
        }
        load(true, {letters[0], 1});
        letterCheck(first(letters[1]) >= 8, "the letters are gone beside a pack");
        first(letters[0]), first(1);
        soon("the pack does not win", [&] { return scaleOf(letters[0]) == 1 && scaleOf(1) == 1; });
        // A damaged picture of a pack does not stop a new picture with the same path.
        auto damaged = std::make_unique<MemoryFiles>();
        char path[40];
        snprintf(path, sizeof path, "sloprano64 letters/%016llx.dds", (unsigned long long)BubbleKinds[0].name);
        damaged->add(ReplacementDatabaseFilename, packText(packJson({path}))); // for the texture with the name 1
        damaged->add(path, packText("no picture at all, only a few words in a file of this name"));
        frame += 1000;
        cache.evict(frame, gone);
        cache.conkerPacks.push_back(openLetters(rom));
        cache.conkerPacks.push_back(std::make_unique<Pack>(std::move(damaged)));
        letterCheck(cache.loadReplacementDirectories({ReplacementDirectory("letters"), ReplacementDirectory("pack")}), "RT64 refuses a damaged pack");
        cache.conkerPacks.clear();
        letterCheck(!first(1), "a damaged picture shows");
        soon("the damaged picture is not noted", [&] {
            cache.waitForGPUUploads();
            std::scoped_lock lock(cache.streamDescStackMutex, cache.uploadQueueMutex);
            return !cache.streamDescStackActiveCount && cache.streamDescStack.empty() && !cache.conkerUploading && cache.streamResultQueue.empty() &&
                   cache.textureMap.replacementMap.conkerBroken.count({1, path});
        });
        letterCheck(first(BubbleKinds[0].name, madeBubble(BubbleKinds[0].side)) == 64, "a damaged picture of a pack stops a new bubble");
        load(false, {letters[0]});
        letterCheck(!first(letters[1]), "a new letter stays after the row is off");
        // The player turns the row on, and then off, while a letter and a bubble are on the screen.
        const PackBytes shown = madeBubble(BubbleKinds[0].side);
        letterCheck(!first(BubbleKinds[0].name, shown), "a new bubble stays after the row is off");
        load(true, {}, true);
        soon("the row does not change the letters on the screen", [&] { return scaleOf(letters[1]) >= 8 && scaleOf(BubbleKinds[0].name) == 64; });
        load(false, {}, true);
        letterCheck(!scaleOf(letters[1]) && !scaleOf(BubbleKinds[0].name), "the original letters do not come back at once");
        // Without room, the original letter stays and nothing stops. The new one comes when there is room.
        load(true, {});
        cache.setReplacementPoolMaxSize(100);
        letterCheck(!first(letters[2]), "a letter without room");
        cache.setReplacementPoolMaxSize(64 << 20);
        soon("a letter does not come when there is room", [&] { return scaleOf(letters[2]) >= 8; });
        // The card has no memory for it.
        const auto pause = std::exchange(TextureCache::conkerPauseTime, std::chrono::milliseconds(5));
        const auto step = std::exchange(TextureCache::conkerStepTime, std::chrono::milliseconds(5));
        const auto cardHas = [](uint64_t more) {
            std::lock_guard lock(PackCard::mutex);
            PackCard::room = more == UINT64_MAX ? more : PackCard::taken + more;
        };
        // Later it comes if the pool has exactly the bytes that the card needs for it, and not with one byte less.
        uint64_t exact = 0;
        for (auto at = all->begin(); at != all->end(); ++at)
            if (const std::string path = *at; path != ReplacementDatabaseFilename && std::stoull(path.substr(path.size() - 20, 16), nullptr, 16) == letters[3]) {
                std::vector<uint8_t> file(all->getSize(path));
                letterCheck(all->load(path, file.data(), file.size()), "a letter does not load");
                exact = pictureMemory(file);
            }
        cache.getReplacementPoolStats(used, cached, most);
        exact += used;
        cache.setReplacementPoolMaxSize(exact - 1);
        cardHas(1000);
        letterCheck(!first(letters[3]), "a letter on a full card");
        cardHas(UINT64_MAX);
        soon("the limit does not rise after the card was full", [&] {
            cache.getReplacementPoolStats(used, cached, most);
            return most == exact - 1;
        });
        for (int i = 0; i < 50; ++i) {
            letterCheck(!scaleOf(letters[3]), "a letter takes more than the limit");
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
            cache.evict(frame, gone);
        }
        cache.setReplacementPoolMaxSize(exact);
        soon("a letter does not come with exactly the room for it", [&] { return scaleOf(letters[3]) >= 8; });
        cache.getReplacementPoolStats(used, cached, most);
        letterCheck(used == exact, "a letter takes other bytes than the limit counts");
        cache.setReplacementPoolMaxSize(64 << 20);
        // The computer has no memory while the port makes a picture that RT64 needs at once. It comes later.
        {
            auto files = std::make_unique<MemoryFiles>();
            files->made = true;
            files->add(ReplacementDatabaseFilename, packText("{\"configuration\":{\"configurationVersion\":3,\"hashVersion\":5,\"defaultOperation\":\"stall\",\"defaultShift\":\"none\"},"
                                                             "\"textures\":[{\"path\":\"a.dds\",\"hashes\":{\"rt64\":\"0000000000000001\"}}]}"));
            files->add("a.dds", plainDds(16, 16));
            const auto fail = files->fail;
            const auto reads = files->reads;
            files->delay = std::chrono::milliseconds(50);
            *fail = true;
            TextureCache::conkerPauseTime = std::chrono::hours(1);
            frame += 1000;
            cache.evict(frame, gone);
            cache.conkerPacks.push_back(std::make_unique<Pack>(std::move(files)));
            letterCheck(cache.loadReplacementDirectories({ReplacementDirectory("memory")}), "RT64 refuses the pack");
            cache.conkerPacks.clear();
            letterCheck(!first(1) && *fail, "a picture without main memory");
            // One owner of a picture: while it waits, or while a thread loads it, the game can lose its texture and ask for it again,
            // and nothing loads the picture a second time.
            const auto again = [&] {
                frame += 1000;
                cache.evict(frame, gone);
                return first(1);
            };
            letterCheck(!again() && !again() && *reads == 1 && cache.conkerWaits.size() == 1, "a picture that waits is read again");
            {
                std::lock_guard lock(cache.textureMapMutex);
                TextureCache::conkerPauseTime = std::chrono::milliseconds(1);
                cache.conkerWaits.begin()->second.first = {};
            }
            *fail = false;
            soon("a picture does not try again", [&] { return *reads == 2; });
            again();
            soon("a picture does not come when the computer has memory again", [&] { return scaleOf(1) == 2; });
            cache.waitForAllStreamThreads(false);
            cache.waitForGPUUploads();
            cache.getReplacementPoolStats(used, cached, most);
            const uint64_t one = cached;
            letterCheck(*reads == 2 && used == one, "a picture is loaded twice, with " + std::to_string(*reads) + " reads");
            // It leaves the pool, and the next time it comes at once.
            const uint64_t limit = most;
            frame += 1000;
            cache.evict(frame, gone);
            cache.setReplacementPoolMaxSize(1);
            trimPack(cache);
            cache.getReplacementPoolStats(used, cached, most);
            letterCheck(!used && !cached && !scaleOf(1), "a picture stays in the pool");
            cache.setReplacementPoolMaxSize(limit);
            letterCheck(first(1) == 2 && *reads == 3, "a picture does not come back at once");
            cache.getReplacementPoolStats(used, cached, most);
            letterCheck(used == one && cached == one, "a picture takes the memory of two");
            // The same after a full card. While the thread waits for the card, only RT64's set of taken pictures knows of the picture.
            frame += 1000;
            cache.evict(frame, gone);
            cache.setReplacementPoolMaxSize(1);
            trimPack(cache);
            cache.setReplacementPoolMaxSize(limit);
            cardHas(100);
            letterCheck(!first(1) && *reads == 4, "a picture on a full card");
            cardHas(UINT64_MAX);
            PackCard::wait = 100;
            soon("a picture does not try again after a full card", [&] {
                std::lock_guard lock(cache.textureMapMutex);
                return *reads == 5 && cache.conkerGranted.empty() && cache.conkerPending > 0;
            });
            again();
            PackCard::wait = 0;
            soon("a picture does not come after a full card", [&] { return scaleOf(1) == 2; });
            cache.waitForAllStreamThreads(false);
            cache.waitForGPUUploads();
            cache.getReplacementPoolStats(used, cached, most);
            letterCheck(*reads == 5 && used == one && cached == one, "a picture is loaded twice after a full card, with " + std::to_string(*reads) + " reads");
        }
        struct Endless : Pack { // There is no buffer for this picture.
            using Pack::Pack;
            using Pack::load;
            size_t getSize(const std::string &) const override { return size_t(1) << (sizeof(size_t) * 8 - 10); }
        } endless{std::make_unique<MemoryFiles>()};
        PictureMemory memory;
        std::vector<uint8_t> bytes;
        letterCheck(!loadPictureNow(endless, "a.dds", bytes, memory) && memory.failed, "a buffer without main memory");
        TextureCache::conkerPauseTime = pause;
        TextureCache::conkerStepTime = step;
        load(false, {});
        letterCheck(!first(letters[3]), "off");
        cache.getReplacementPoolStats(used, cached, most);
        letterCheck(!used && !cached, "memory stays after the row is off");
    }

    inline void probeLetters(const char *rom) {
        probeLetterMethod();
        probeFontReader();
        probeBubbleMethod();
        probePaintedMethod();
        probeLetterPack(rom);
        probeLetterCache(rom);
        probeLetterEnd(rom);
        puts("sharper text passed");
    }
}
