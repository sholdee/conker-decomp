// Sharper text: the speech bubbles behind the letters, drawn again at 8 times their size. RT64 gives the game's own
// texture when the game first draws it, so the program holds only the names of the four textures. This file has no RT64.
#pragma once

#include "rt64_conker_letters.h"

namespace RT64::Conker {
    // The RT64 names of the four textures (tex/4167 to 4170 in port/textures/names.txt): one byte for each texel, 4 bits of grey
    // and 4 bits of transparency.
    struct BubbleKind { uint64_t name; int side; float round; }; // round: the blur of the outline in texels. 0: see bubbleCover.
    constexpr BubbleKind BubbleKinds[] = {
        {0x43d1b0bbf7ad137a, 64, 2.3f}, {0xf640e67d9facecfc, 64, 1.7f}, // the round bubble and the one with many bows
        {0x167db41ce8f2ed9b, 16, 0}, {0x44cde6a6690f5808, 16, 1.1f}, // the tip, which fades into the bubble, and the small cloud
    };

    struct Bubble {
        int side = 0;
        std::vector<uint8_t> grey, cover; // 0 to 255
    };

    // The largest value around each texel, or the smallest one.
    inline Shape around(const Shape &from, bool largest) {
        Shape to = from;
        for (int y = 0; y < from.height; ++y)
            for (int x = 0; x < from.width; ++x)
                for (int i = 0; i < 9; ++i) {
                    const float next = from.at(std::clamp(x + i % 3 - 1, 0, from.width - 1), std::clamp(y + i / 3 - 1, 0, from.height - 1));
                    to.at(x, y) = largest ? std::max(to.at(x, y), next) : std::min(to.at(x, y), next);
                }
        return to;
    }

    // A shape at scale times its size, with a clean line through the middle of its blurred edge. round: the blur in texels.
    inline Shape middleLine(const Shape &from, int scale, float round) {
        const Shape smooth = blur(enlarge(from, scale, catmull), round * float(scale));
        Shape out(smooth.width, smooth.height);
        for (int y = 0; y < out.height; ++y)
            for (int x = 0; x < out.width; ++x) {
                const int left = std::max(x - 1, 0), right = std::min(x + 1, out.width - 1);
                const int above = std::max(y - 1, 0), below = std::min(y + 1, out.height - 1);
                const float dx = (smooth.at(right, y) - smooth.at(left, y)) / float(right - left);
                const float dy = (smooth.at(x, below) - smooth.at(x, above)) / float(below - above);
                const float edge = 2 * std::max(std::sqrt(dx * dx + dy * dy), 0.2f / float(scale));
                out.at(x, y) = std::clamp((smooth.at(x, y) - 0.5f) / edge + 0.5f, 0.0f, 1.0f);
            }
        return out;
    }

    // The transparency. A bubble has one line around it. The transparency has only 6 steps, so with less blur a large bubble
    // has short straight pieces. The tip has a side that fades out: where the texture has no hard edge, the smooth picture stays.
    inline Shape bubbleCover(const Shape &from, int scale, float round) {
        if (round > 0) return middleLine(from, scale, round);
        Shape step = around(from, true);
        const Shape least = around(from, false);
        for (size_t i = 0; i < step.values.size(); ++i) step.values[i] -= least.values[i];
        const Shape hard = enlarge(step, scale, spline), line = outline(from, scale, 1.0f, 0.1f);
        Shape out = enlarge(from, scale, catmull);
        for (size_t i = 0; i < out.values.size(); ++i) {
            const float share = std::clamp((hard.values[i] - 0.62f) / 0.25f, 0.0f, 1.0f);
            out.values[i] = std::clamp(out.values[i], 0.0f, 1.0f) * (1 - share) + line.values[i] * share;
        }
        return out;
    }

    // texels: side times side bytes in the texture memory, where odd rows have the two words of each 8 bytes exchanged.
    inline Bubble sharpBubble(const uint8_t *texels, const BubbleKind &kind) {
        constexpr int border = 4, scale = LetterScale;
        const int side = kind.side, whole = side + 2 * border;
        Shape cover(whole, whole), grey(whole, whole);
        for (int y = 0; y < side; ++y)
            for (int x = 0; x < side; ++x) {
                const uint8_t texel = texels[y * side + (y & 1 ? x ^ 4 : x)];
                cover.at(x + border, y + border) = float(texel & 15) / 15;
                grey.at(x + border, y + border) = float(texel >> 4) / 15 * float(texel & 15) / 15;
            }
        // The grey has only 6 steps. The blur makes one shade of them. The weight keeps the grey of hidden texels out.
        const Shape weight = blur(cover, 0.9f);
        grey = blur(grey, 0.9f);
        for (size_t i = 0; i < grey.values.size(); ++i) grey.values[i] = std::min(grey.values[i] / std::max(weight.values[i], 1e-3f), 1.0f);
        const Shape shades = enlarge(grey, scale, spline), edge = bubbleCover(cover, scale, kind.round);
        Bubble out{side * scale, {}, {}};
        for (int y = border * scale; y < (side + border) * scale; ++y)
            for (int x = border * scale; x < (side + border) * scale; ++x) {
                out.grey.push_back(uint8_t(std::lround(shades.at(x, y) * 255)));
                out.cover.push_back(uint8_t(std::lround(edge.at(x, y) * 255)));
            }
        return out;
    }
}
