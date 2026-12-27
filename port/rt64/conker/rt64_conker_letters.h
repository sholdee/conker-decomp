// Sharper text: the letters of the game, drawn again at 8 times their size. The player's own ROM gives the
// letters at the start, so the program holds no picture and no byte of the font. This file is the method alone, without RT64.
//
// A letter of the game is a small picture with 16 shades. A shade says how much of its texel the letter covers. The method
// makes a smooth picture of the shades and draws the outline where that picture crosses a level. The level changes slowly from
// place to place, so that each part of the letter keeps its ink: thin strokes stay as strong as the thick ones.
// An outline cannot show an even grey area that covers less than half of its texels. Such an area becomes full or empty.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

namespace RT64::Conker {
    constexpr size_t FontStart = 0x40F10, FontEnd = 0x42450; // the text font in the US ROM
    constexpr size_t FontLetters = 95;
    constexpr int LetterScale = 8;
    constexpr int LetterPeak = 240; // the brightest shade of the font, and so of the new letters
    // "$" and "#": the font shows the bar and the foot of these signs only as a grey tone, and an outline loses it. They stay
    // original.
    constexpr size_t LettersLeftOut[] = {41, 47};

    // One letter as the game unpacks it: width is a multiple of 8, the first row and the first column are empty.
    struct Letter {
        int width = 0, height = 0;
        std::vector<uint8_t> shades; // 0 to 240, height rows
    };

    // The font from its bytes in the ROM. Empty if they are not the font.
    inline std::vector<Letter> readFont(const std::vector<uint8_t> &bytes) {
        std::vector<Letter> font;
        for (size_t at = 0; font.size() < FontLetters;) {
            if (bytes.size() < 8 || at > bytes.size() - 8) return {};
            const int w = bytes[at] + 1, h = bytes[at + 1] + 1;
            const size_t size = size_t(bytes[at + 4]) << 24 | size_t(bytes[at + 5]) << 16 | size_t(bytes[at + 6]) << 8 | bytes[at + 7];
            if (size < 8 || size > bytes.size() - at || w > 64 || h > 62) return {};
            Letter letter{(w + 7) & ~7, h + 1, {}};
            letter.shades.resize(size_t(letter.width) * size_t(letter.height));
            size_t run = at + 8;
            for (int y = 1; y <= h; ++y) {
                for (int x = 1; x < w;) { // Each byte is a run: a shade and its length.
                    if (run == bytes.size()) return {}; // The game itself reads a few bytes of the next letter.
                    for (int i = bytes[run] & 15; i >= 0; --i, ++x)
                        if (x < letter.width) letter.shades[size_t(y) * size_t(letter.width) + size_t(x)] = bytes[run] & 0xF0;
                    run++;
                }
            }
            font.push_back(std::move(letter));
            at += size;
        }
        return font;
    }

    // A picture of one value for each pixel, 0 to 1.
    struct Shape {
        int width = 0, height = 0;
        std::vector<float> values;
        Shape(int width, int height, float value = 0) : width(width), height(height), values(size_t(width) * size_t(height), value) {}
        float &at(int x, int y) { return values[size_t(y) * size_t(width) + size_t(x)]; }
        float at(int x, int y) const { return values[size_t(y) * size_t(width) + size_t(x)]; }
    };

    // Both curves reach 2 texels far. catmull goes through the texels, and spline only near them, but it never overshoots.
    inline float catmull(float t) {
        t = std::fabs(t);
        return t < 1 ? (1.5f * t - 2.5f) * t * t + 1 : t < 2 ? ((-0.5f * t + 2.5f) * t - 4) * t + 2 : 0;
    }
    inline float spline(float t) {
        t = std::fabs(t);
        return t < 1 ? (4 + (3 * t - 6) * t * t) / 6 : t < 2 ? (2 - t) * (2 - t) * (2 - t) / 6 : 0;
    }

    // The picture at scale times its size. Outside, the texel of the border goes on.
    inline Shape enlarge(const Shape &from, int scale, float (*curve)(float)) {
        const auto place = [&](int i, int &first, float (&part)[4]) {
            const float x = (float(i) + 0.5f) / float(scale) - 0.5f;
            first = int(std::floor(x)) - 1;
            for (int k = 0; k < 4; ++k) part[k] = curve(x - float(first + k));
        };
        Shape rows(from.width * scale, from.height), to(from.width * scale, from.height * scale);
        int first;
        float part[4];
        struct Mix { int column[4]; float part[4]; };
        std::vector<Mix> columns(size_t(rows.width));
        for (int x = 0; x < rows.width; ++x) {
            Mix &mix = columns[size_t(x)];
            place(x, first, mix.part);
            for (int k = 0; k < 4; ++k) mix.column[k] = std::clamp(first + k, 0, from.width - 1);
        }
        for (int y = 0; y < rows.height; ++y)
            for (int x = 0; x < rows.width; ++x) {
                const Mix &mix = columns[size_t(x)];
                float sum = 0;
                for (int k = 0; k < 4; ++k) sum += mix.part[k] * from.at(mix.column[k], y);
                rows.at(x, y) = sum;
            }
        for (int y = 0; y < to.height; ++y) {
            place(y, first, part);
            for (int k = 0; k < 4; ++k) {
                const int row = std::clamp(first + k, 0, from.height - 1);
                for (int x = 0; x < to.width; ++x) to.at(x, y) += part[k] * rows.at(x, row);
            }
        }
        return to;
    }

    // The mean of each block of scale times scale pixels.
    inline Shape shrink(const Shape &from, int scale) {
        Shape to(from.width / scale, from.height / scale);
        for (int y = 0; y < to.height * scale; ++y)
            for (int x = 0; x < to.width * scale; ++x) to.at(x / scale, y / scale) += from.at(x, y);
        for (float &value : to.values) value /= float(scale * scale);
        return to;
    }

    // Blur, about width pixels to each side.
    inline Shape blur(const Shape &from, float width) {
        const int reach = int(3 * width + 1);
        std::vector<float> part(size_t(2 * reach + 1));
        float sum = 0;
        for (int i = -reach; i <= reach; ++i) sum += part[size_t(i + reach)] = std::exp(-float(i * i) / (2 * width * width));
        for (float &value : part) value /= sum;
        Shape rows(from.width, from.height), to(from.width, from.height);
        std::vector<float> line(size_t(from.width + 2 * reach)); // one row with its border
        for (int y = 0; y < from.height; ++y) {
            for (int x = 0; x < from.width + 2 * reach; ++x) line[size_t(x)] = from.at(std::clamp(x - reach, 0, from.width - 1), y);
            for (int i = 0; i <= 2 * reach; ++i)
                for (int x = 0; x < from.width; ++x) rows.at(x, y) += part[size_t(i)] * line[size_t(x + i)];
        }
        for (int y = 0; y < from.height; ++y)
            for (int i = -reach; i <= reach; ++i) {
                const int row = std::clamp(y + i, 0, from.height - 1);
                for (int x = 0; x < from.width; ++x) to.at(x, y) += part[size_t(i + reach)] * rows.at(x, row);
            }
        return to;
    }

    // The outline of a small picture at scale times its size: 1 inside, 0 outside, and about 2 grey pixels between them.
    // spread, in texels: how slowly the level changes. least: the lowest level.
    inline Shape outline(const Shape &coarse, int scale, float spread, float least) {
        constexpr float most = 0.7f;
        const Shape smooth = blur(enlarge(coarse, scale, catmull), 0.12f * float(scale));
        Shape edge(smooth.width, smooth.height); // how much the smooth picture changes over the grey pixels
        for (int y = 0; y < smooth.height; ++y)
            for (int x = 0; x < smooth.width; ++x) {
                const int left = std::max(x - 1, 0), right = std::min(x + 1, smooth.width - 1);
                const int above = std::max(y - 1, 0), below = std::min(y + 1, smooth.height - 1);
                const float dx = (smooth.at(right, y) - smooth.at(left, y)) / float(right - left);
                const float dy = (smooth.at(x, below) - smooth.at(x, above)) / float(below - above);
                edge.at(x, y) = 2 * std::max(std::sqrt(dx * dx + dy * dy), 0.35f / float(scale));
            }
        Shape level(coarse.width, coarse.height, 0.5f), out(smooth.width, smooth.height);
        for (int step = 0;; ++step) {
            const Shape levels = enlarge(level, scale, spline);
            for (size_t i = 0; i < out.values.size(); ++i)
                out.values[i] = std::clamp((smooth.values[i] - std::clamp(levels.values[i], least, most)) / edge.values[i] + 0.5f, 0.0f, 1.0f);
            if (step == 11) return out;
            // Too much ink here gives a higher level here, and too little a lower one.
            Shape ink = shrink(out, scale);
            for (size_t i = 0; i < ink.values.size(); ++i) ink.values[i] -= coarse.values[i];
            ink = blur(ink, spread);
            for (size_t i = 0; i < ink.values.size(); ++i)
                level.values[i] = std::clamp(level.values[i] + 0.8f * ink.values[i], least, most);
        }
    }

    // The number of separate parts with at least this value. Pixels that touch at a corner are one part.
    inline int partsOf(const Shape &shape, float value) {
        std::vector<bool> open(shape.values.size());
        for (size_t i = 0; i < open.size(); ++i) open[i] = shape.values[i] >= value;
        std::vector<std::pair<int, int>> next;
        int parts = 0;
        const auto take = [&](int x, int y) {
            if (x < 0 || y < 0 || x >= shape.width || y >= shape.height) return false;
            const size_t i = size_t(y) * size_t(shape.width) + size_t(x);
            if (!open[i]) return false;
            open[i] = false;
            next.emplace_back(x, y);
            return true;
        };
        for (int y = 0; y < shape.height; ++y)
            for (int x = 0; x < shape.width; ++x) {
                if (!take(x, y)) continue;
                for (parts++; !next.empty();) {
                    const auto [cx, cy] = next.back();
                    next.pop_back();
                    for (int i = 0; i < 9; ++i) take(cx + i % 3 - 1, cy + i / 3 - 1);
                }
            }
        return parts;
    }

    // The letter at LetterScale times its size: shades 0 to 240 in the same order.
    inline Letter sharpLetter(const Letter &letter) {
        constexpr int border = 2, scale = LetterScale;
        Shape coarse(letter.width + 2 * border, letter.height + 2 * border);
        for (int y = 0; y < letter.height; ++y)
            for (int x = 0; x < letter.width; ++x)
                coarse.at(x + border, y + border) = float(letter.shades[size_t(y) * size_t(letter.width) + size_t(x)]) / LetterPeak;
        // An outline can break a thin sign into parts. A level that changes faster can hold it together. The first outline
        // with the parts of the original is the one, or else the one that comes nearest.
        const int parts = partsOf(coarse, 0.25f);
        Shape best(0, 0);
        int least = -1;
        for (const float spread : {1.0f, 0.8f, 0.6f}) {
            Shape next = outline(coarse, scale, spread, spread == 1.0f ? 0.1f : 0.05f);
            const int off = std::abs(partsOf(next, 0.5f) - parts);
            if (least >= 0 && off >= least) continue;
            least = off;
            best = std::move(next);
            if (!off) break;
        }
        Letter out{letter.width * scale, letter.height * scale, {}};
        out.shades.reserve(size_t(out.width) * size_t(out.height));
        for (int y = 0; y < out.height; ++y)
            for (int x = 0; x < out.width; ++x)
                out.shades.push_back(uint8_t(std::lround(best.at(x + border * scale, y + border * scale) * LetterPeak)));
        return out;
    }
}
