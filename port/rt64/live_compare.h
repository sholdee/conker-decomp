// RT64 frame comparison (port/tools/rt64compare.py, ADR 0020 oracle plan step 1).
// The game sends each shown software frame with its VI packet. This file compares it with RT64's 1x colour target
// in tiles and writes the results to CONKER_LIVE_COMPARE (a folder):
//   frames.tsv  one row for each shown frame
//   grids.bin   the tile scores of each frame whose largest score reaches the floor
//   saved/      the software and RT64 images (PPM) of the worst frame of each of the worst episodes
// A tile score is the largest difference of the mean red, green or blue of one tile, 0 to 255. A mean hides
// edge and filtering differences of single pixels, but it shows a missing, extra or wrongly coloured object.
// A frame is over when its largest region (4-connected tiles at or over the threshold) has at least
// CONKER_COMPARE_MIN_TILES tiles, or when one tile reaches twice the threshold. A hard frame is a black one with a
// tile at the threshold, or a missing one after the first task. rt64compare.py (mark) uses the same rules, so the
// saved images are those of the report's worst frames.
#pragma once

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>
#include "common/rt64_tmem_hasher.h"

namespace {
    // The extra words of a compare packet after its six-word header.
    struct CompareInfo {
        uint32_t field, address, width, height, viBlack;
        uint32_t state, task, flags, level, frontend, fields;
    };

    class FrameCompare {
        struct Episode {
            uint32_t first = 0, last = 0, frames = 0, worst = 0, worstState = 0, score = 0, maxTile = 0;
            bool hard = false;
            std::vector<uint8_t> ref, rt64;
        };

        std::filesystem::path dir;
        unsigned tile, threshold, floor, keep, gap, minTiles;
        uint32_t frame = 0, columns = 0, rows = 0, width = 0, height = 0;
        std::ofstream rowsOut, grids, tasks;
        std::vector<uint8_t> scores, refRGB, gpuRGB;
        std::vector<uint32_t> stack;
        std::vector<bool> seen;
        Episode open;
        std::vector<Episode> kept; // Saved episodes, without their images.
        std::vector<std::pair<unsigned, unsigned>> ranges;
        bool active = false;

        static unsigned option(const char *name, unsigned fallback) {
            const char *value = getenv(name);
            return value && *value ? unsigned(strtoul(value, nullptr, 0)) : fallback;
        }

        std::filesystem::path image(uint32_t at, const char *kind) const {
            char name[48];
            snprintf(name, sizeof name, "%07u-%s.ppm", at, kind);
            return dir / "saved" / name;
        }

        void writePPM(const std::filesystem::path &path, const std::vector<uint8_t> &rgb) const {
            std::ofstream out(path, std::ios::binary);
            out << "P6\n" << width << " " << height << "\n255\n";
            out.write(reinterpret_cast<const char *>(rgb.data()), std::streamsize(rgb.size()));
            if (!out) throw std::runtime_error("writing " + path.string());
        }

        // Keep the worst episodes by area over the threshold, and every hard episode (black or missing frames),
        // up to the limit each. An episode that leaves the list loses its images.
        void close() {
            if (!active) return;
            active = false;
            if (!keep) return;
            auto worse = [](const Episode &a, const Episode &b) {
                return a.score != b.score ? a.score > b.score : a.maxTile > b.maxTile;
            };
            size_t hardCount = std::count_if(kept.begin(), kept.end(), [](const Episode &e) { return e.hard; });
            if (open.hard && hardCount >= keep) return;
            if (!open.hard) {
                std::vector<Episode *> soft;
                for (auto &e : kept) if (!e.hard) soft.push_back(&e);
                if (soft.size() >= keep) {
                    auto least = std::min_element(soft.begin(), soft.end(),
                        [&](const Episode *a, const Episode *b) { return worse(*b, *a); });
                    if (!worse(open, **least)) return;
                    std::filesystem::remove(image((*least)->worst, "ref"));
                    std::filesystem::remove(image((*least)->worst, "rt64"));
                    kept.erase(kept.begin() + (*least - kept.data()));
                }
            }
            writePPM(image(open.worst, "ref"), open.ref);
            writePPM(image(open.worst, "rt64"), open.rt64);
            open.ref.clear();
            open.rt64.clear();
            kept.push_back(open);
            writeIndex();
        }

        void writeIndex() const {
            std::ofstream out(dir / "saved" / "index.tsv");
            out << "worst\tstate\tfirst\tlast\tframes\tscore\tmax\thard\n";
            for (const auto &e : kept)
                out << e.worst << "\t" << e.worstState << "\t" << e.first << "\t" << e.last << "\t" << e.frames << "\t"
                    << e.score << "\t" << e.maxTile << "\t" << e.hard << "\n";
        }

        unsigned largestRegion() {
            unsigned best = 0;
            seen.assign(scores.size(), false);
            for (uint32_t start = 0; start < scores.size(); start++) {
                if (seen[start] || scores[start] < threshold) continue;
                unsigned size = 0;
                stack.assign(1, start);
                seen[start] = true;
                while (!stack.empty()) {
                    const uint32_t i = stack.back(), x = i % columns, y = i / columns;
                    stack.pop_back();
                    size++;
                    const uint32_t next[4] = {x > 0 ? i - 1 : i, x + 1 < columns ? i + 1 : i,
                        y > 0 ? i - columns : i, y + 1 < rows ? i + columns : i};
                    for (uint32_t j : next) {
                        if (j != i && !seen[j] && scores[j] >= threshold) {
                            seen[j] = true;
                            stack.push_back(j);
                        }
                    }
                }
                best = std::max(best, size);
            }
            return best;
        }

    public:
        explicit FrameCompare(const char *folder) : dir(folder) {
            tile = std::clamp(option("CONKER_COMPARE_TILE", 8), 2u, 64u);
            threshold = std::clamp(option("CONKER_COMPARE_THRESHOLD", 32), 1u, 255u);
            floor = std::min(option("CONKER_COMPARE_FLOOR", 12), threshold);
            keep = option("CONKER_COMPARE_KEEP", 40);
            gap = option("CONKER_COMPARE_GAP", 30);
            minTiles = std::max(option("CONKER_COMPARE_MIN_TILES", 3), 1u);
            std::filesystem::create_directories(dir / "saved");
            if (const char *states = getenv("CONKER_COMPARE_STATES")) {
                std::istringstream list(states);
                unsigned first, last;
                while (list >> first >> last) ranges.emplace_back(first, last);
                if (!ranges.empty()) std::filesystem::create_directories(dir / "states");
            }
            rowsOut.open(dir / "frames.tsv");
            grids.open(dir / "grids.bin", std::ios::binary);
            tasks.open(dir / "tasks.tsv");
            if (!rowsOut || !grids || !tasks) throw std::runtime_error("opening the compare folder");
            rowsOut << "frame\tfield\tfields\tstate\ttask\taddress\tvi_black\tflags\tlevel\tfrontend\tmissing\tblack"
                       "\tmax\tover\tregion\tmean\tref_lit\trt64_lit\tref_hash\trt64_hash\n";
            rowsOut.flush();
        }

        void task(const uint32_t *h, const uint32_t *words, const uint8_t *payload) {
            tasks << h[1] << "\t" << XXH3_64bits(h, 24) << "\t" << XXH3_64bits(words, h[2] * 4)
                  << "\t" << XXH3_64bits(payload, h[3]) << "\n";
        }

        // ref: the software frame, host-order RGBA5551. rt64: RT64's target as RGBA8, black where it has none.
        void compare(const CompareInfo &info, const uint16_t *ref, const std::vector<uint8_t> &rt64, bool missing) {
            const uint32_t at = frame++;
            if (info.viBlack) {
                rowsOut << at << "\t" << info.field << "\t" << info.fields << "\t" << info.state << "\t" << info.task
                        << "\t" << std::hex << info.address << std::dec << "\t1\t" << info.flags << "\t"
                        << int32_t(info.level) << "\t" << info.frontend << "\t0\t0\t0\t0\t0\t0\t0\t0\t0\t0\n";
                rowsOut.flush();
                return;
            }
            if (info.width != width || info.height != height) {
                width = info.width;
                height = info.height;
                columns = (width + tile - 1) / tile;
                rows = (height + tile - 1) / tile;
                uint32_t header[] = {0x31444947, width, height, tile, columns, rows};
                grids.write(reinterpret_cast<const char *>(header), sizeof header);
            }
            const size_t pixels = size_t(width) * height;
            refRGB.resize(pixels * 3);
            gpuRGB.resize(pixels * 3);
            std::vector<uint64_t> sums(size_t(columns) * rows * 6, 0);
            uint64_t total = 0;
            uint32_t refLit = 0, rtLit = 0;
            for (uint32_t y = 0; y < height; y++) {
                for (uint32_t x = 0; x < width; x++) {
                    const size_t i = size_t(y) * width + x;
                    const uint16_t v = ref[i];
                    const unsigned c[3] = {(v >> 11) & 31u, (v >> 6) & 31u, (v >> 1) & 31u};
                    uint64_t *s = &sums[(size_t(y / tile) * columns + x / tile) * 6];
                    unsigned worst = 0;
                    bool litA = false, litB = false;
                    for (int k = 0; k < 3; k++) {
                        const unsigned a = (c[k] << 3) | (c[k] >> 2), b = rt64[i * 4 + k];
                        refRGB[i * 3 + k] = uint8_t(a);
                        gpuRGB[i * 3 + k] = uint8_t(b);
                        s[k] += a;
                        s[3 + k] += b;
                        worst = std::max(worst, a > b ? a - b : b - a);
                        litA |= a > 16;
                        litB |= b > 16;
                    }
                    total += worst;
                    refLit += litA;
                    rtLit += litB;
                }
            }
            scores.assign(size_t(columns) * rows, 0);
            for (auto [first, last] : ranges) {
                if (info.state < first || info.state > last) continue;
                const auto base = dir / "states" / (std::to_string(info.state) + "-" + std::to_string(at));
                writePPM(base.string() + "-ref.ppm", refRGB);
                writePPM(base.string() + "-rt64.ppm", gpuRGB);
                break;
            }
            unsigned maxTile = 0, over = 0;
            for (uint32_t ty = 0; ty < rows; ty++) {
                for (uint32_t tx = 0; tx < columns; tx++) {
                    const uint64_t n = uint64_t(std::min(tile, width - tx * tile)) * std::min(tile, height - ty * tile);
                    const uint64_t *s = &sums[(size_t(ty) * columns + tx) * 6];
                    unsigned score = 0;
                    for (int k = 0; k < 3; k++) {
                        const uint64_t a = s[k], b = s[3 + k];
                        score = std::max(score, unsigned(((a > b ? a - b : b - a) + n / 2) / n));
                    }
                    scores[size_t(ty) * columns + tx] = uint8_t(std::min(score, 255u));
                    maxTile = std::max(maxTile, score);
                    over += score >= threshold;
                }
            }
            const unsigned region = largestRegion();
            // Black: RT64 lit under 0.1% of the frame where the software frame lit over 1%.
            const bool black = uint64_t(rtLit) * 1000 < pixels && uint64_t(refLit) * 100 > pixels;
            char mean[32];
            snprintf(mean, sizeof mean, "%.2f", double(total) / double(pixels));
            rowsOut << at << "\t" << info.field << "\t" << info.fields << "\t" << info.state << "\t" << info.task
                    << "\t" << std::hex << info.address << std::dec << "\t0\t" << info.flags << "\t"
                    << int32_t(info.level)
                    << "\t" << info.frontend << "\t" << missing << "\t" << black << "\t" << maxTile << "\t" << over
                    << "\t" << region << "\t" << mean << "\t" << refLit << "\t" << rtLit
                    << "\t" << XXH3_64bits(ref, pixels * 2) << "\t" << XXH3_64bits(gpuRGB.data(), gpuRGB.size()) << "\n";
            rowsOut.flush();
            if (maxTile >= floor) {
                grids.write(reinterpret_cast<const char *>(&at), 4);
                grids.write(reinterpret_cast<const char *>(scores.data()), std::streamsize(scores.size()));
                grids.flush();
            }
            // A missing frame before the first task is the boot screen that the CPU filled: not a finding. A black
            // frame with no tile at the threshold is a fade to near black: not a finding either.
            const bool hard = (black && maxTile >= threshold) || (missing && info.task != 0);
            if (!hard && region < minTiles && maxTile < 2 * threshold) {
                if (active && at - open.last > gap) close();
                return;
            }
            if (active && at - open.last > gap) close();
            if (!active) {
                open = Episode{};
                open.first = at;
                active = true;
            }
            // The worst frame of an episode is a hard one if it has one.
            const bool worse = open.ref.empty() || hard > open.hard;
            open.hard |= hard;
            open.last = at;
            open.frames++;
            const unsigned score = hard ? unsigned(columns * rows) : region;
            if (worse || (hard == open.hard && (score > open.score ||
                (score == open.score && maxTile > open.maxTile)))) {
                open.score = score;
                open.maxTile = maxTile;
                open.worst = at;
                open.worstState = info.state;
                open.ref = refRGB;
                open.rt64 = gpuRGB;
            }
        }

        void finish() {
            tasks.flush();
            close();
            writeIndex();
            rowsOut.flush();
            grids.flush();
        }
    };
}
