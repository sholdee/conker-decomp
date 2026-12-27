// Sharper text: the painted words, numbers and icons of the menus, drawn again at 8 times their size from the
// texture that the game loads. The program holds no picture. This file is the method alone, without RT64.
//
// The colors follow the direction of the edges: each new pixel is a mean of the texels around it, with more weight along an
// edge than across it. Then the colors on both sides of an edge move apart, but never past the colors around them. The
// transparency gets the outline of the letters (rt64_conker_letters.h) where it has a hard edge, and stays soft elsewhere.
#pragma once

#include "rt64_conker_bubbles.h"
#include <array>
#include <atomic>
#include <set>

namespace RT64::Conker {
    // A small picture: 4 bytes for each texel (red, green, blue, opacity).
    struct Painted {
        int width = 0, height = 0;
        std::vector<uint8_t> texels;
    };

    // The rules for pictures that stay original beside the list in original_names.h: a picture with at most two different
    // colors is a drawing from single texels, and a round outline makes it worse.
    inline bool drawnFromTexels(const Painted &picture) {
        std::set<std::array<int, 4>> colors;
        for (size_t i = 0; i < picture.texels.size() && colors.size() < 3; i += 4) {
            const float opacity = float(picture.texels[i + 3]) / 255;
            std::array<int, 4> color{};
            for (size_t c = 0; c < 3; ++c) color[c] = int(std::lround(float(picture.texels[i + c]) / 255 * opacity * 15));
            color[3] = int(std::lround(opacity * 15));
            colors.insert(color);
        }
        return colors.size() < 3;
    }

    // Whether the values have at most 8 steps.
    inline bool fewSteps(const Shape &shape) {
        std::set<long> steps;
        for (const float value : shape.values)
            if (steps.insert(std::lround(value * 255)).second && steps.size() > 8) return false;
        return true;
    }
    // Whether the shape is large: much more area than edge.
    inline bool thick(const Shape &cover) {
        Shape in = cover;
        size_t area = 0, edge = 0;
        for (float &value : in.values) value = value > 0.5f;
        const Shape beside = around(in, true);
        for (size_t i = 0; i < in.values.size(); ++i) {
            area += in.values[i] > 0;
            edge += beside.values[i] > 0 && !(in.values[i] > 0);
        }
        return double(area) > 3.5 * double(std::max(edge, size_t(1)));
    }

    inline Shape paintedCover(const Shape &from, int scale) {
        const auto [least, most] = std::minmax_element(from.values.begin(), from.values.end());
        if (*most - *least < 1e-6f) return Shape(from.width * scale, from.height * scale, *most);
        if (fewSteps(from) && thick(from)) { // A large shape with a rough edge: a line through the middle of the edge.
            Shape out = middleLine(from, scale, 1.1f);
            for (float &value : out.values) value *= *most;
            return out;
        }
        Shape step = around(from, true);
        const Shape low = around(from, false);
        size_t between = 0, hard = 0;
        for (size_t i = 0; i < step.values.size(); ++i) {
            step.values[i] -= low.values[i];
            hard += step.values[i] > 0.5f;
            between += from.values[i] > 0.06f && from.values[i] < 0.94f;
        }
        if (double(between) < 0.12 * double(hard)) return outline(blur(from, 0.6f), scale, 1.0f, 0.1f); // Only on or off.
        const Shape where = enlarge(step, scale, spline), line = outline(from, scale, 1.0f, 0.1f);
        Shape out = enlarge(from, scale, catmull);
        for (size_t i = 0; i < out.values.size(); ++i) {
            const float share = std::clamp((where.values[i] - 0.62f) / 0.25f, 0.0f, 1.0f);
            out.values[i] = std::clamp(out.values[i], 0.0f, 1.0f) * (1 - share) + line.values[i] * share;
        }
        return out;
    }

    // The parts of from at scale times their size, with more weight along the edges of guide. The border stays empty.
    inline std::vector<Shape> alongEdges(const std::vector<Shape> &from, const std::vector<Shape> &guide, int scale, int border,
                                         const std::atomic<bool> *stop) {
        const int width = from[0].width, height = from[0].height;
        Shape xx(width, height), xy(width, height), yy(width, height);
        for (const Shape &part : guide)
            for (int y = 0; y < height; ++y)
                for (int x = 0; x < width; ++x) {
                    const float dx = (part.at(std::min(x + 1, width - 1), y) - part.at(std::max(x - 1, 0), y)) / 2;
                    const float dy = (part.at(x, std::min(y + 1, height - 1)) - part.at(x, std::max(y - 1, 0))) / 2;
                    xx.at(x, y) += dx * dx, xy.at(x, y) += dx * dy, yy.at(x, y) += dy * dy;
                }
        xx = enlarge(blur(xx, 0.8f), scale, spline), xy = enlarge(blur(xy, 0.8f), scale, spline), yy = enlarge(blur(yy, 0.8f), scale, spline);
        std::vector<Shape> to(from.size(), Shape(width * scale, height * scale));
        for (int y = border * scale; y < (height - border) * scale && !(stop && *stop); ++y)
            for (int x = border * scale; x < (width - border) * scale; ++x) {
                const float a = xx.at(x, y), b = xy.at(x, y), c = yy.at(x, y), apart = std::sqrt((a - c) * (a - c) + 4 * b * b);
                const float strength = apart / (a + c + 2e-3f), cosine = apart > 0 ? (a - c) / apart : 1, sine = apart > 0 ? 2 * b / apart : 0;
                // The weight of a texel falls with exp(-(p * dx * dx + q * dy * dy + r * dx * dy)). cosine and sine are those of
                // twice the angle, so p, q and r need no angle.
                const float across = (1 + 0.8f * strength) * (1 + 0.8f * strength), along = (1 - 0.6f * strength) * (1 - 0.6f * strength);
                const float p = across + along + cosine * (across - along), q = across + along - cosine * (across - along), r = 2 * sine * (across - along);
                const float px = (float(x) + 0.5f) / float(scale) - 0.5f, py = (float(y) + 0.5f) / float(scale) - 0.5f;
                const int cx = int(std::lround(px)), cy = int(std::lround(py));
                float sum = 0, parts[4] = {}, column[5];
                for (int i = 0; i < 5; ++i) {
                    const float dx = float(cx + i - 2) - px;
                    column[i] = std::exp(-p * dx * dx);
                }
                for (int j = 0; j < 5; ++j) {
                    const float dy = float(cy + j - 2) - py, first = float(cx - 2) - px;
                    // From one column to the next, the mixed part changes by the same factor.
                    float mixed = std::exp(-dy * (q * dy + r * first));
                    const float factor = std::exp(-r * dy);
                    const size_t row = size_t(std::clamp(cy + j - 2, 0, height - 1)) * size_t(width);
                    for (int i = 0; i < 5; ++i, mixed *= factor) {
                        const float weight = column[i] * mixed;
                        const size_t at = row + size_t(std::clamp(cx + i - 2, 0, width - 1));
                        for (size_t k = 0; k < from.size(); ++k) parts[k] += weight * from[k].values[at];
                        sum += weight;
                    }
                }
                for (size_t k = 0; k < from.size(); ++k) to[k].at(x, y) = parts[k] / sum;
            }
        return to;
    }

    // The tiles around a tile of a larger picture. null: none, or not known.
    struct Neighbors {
        const Painted *right = nullptr, *left = nullptr, *below = nullptr, *above = nullptr;
    };

    // The picture at LetterScale times its size. If stop becomes true, it ends early with a picture without texels.
    inline Painted sharpPainted(const Painted &picture, Neighbors beside = {}, const std::atomic<bool> *stop = nullptr) {
        if (stop && *stop) return {};
        constexpr int border = 4, scale = LetterScale;
        const int width = picture.width, height = picture.height, right = width + border, below = height + border;
        if (beside.right && beside.right->height != height) beside.right = nullptr;
        if (beside.left && beside.left->height != height) beside.left = nullptr;
        if (beside.below && beside.below->width != width) beside.below = nullptr;
        if (beside.above && beside.above->width != width) beside.above = nullptr;
        // A border around it: the edge of the neighbor. Without one, the drawing goes on, but a closed shape that only touches the border ends there.
        const auto texel = [&](int x, int y, size_t c) { return picture.texels[(size_t(y) * size_t(width) + size_t(x)) * 4 + c]; };
        // opacity(i, k): the texel i of the line that is k texels inside. A bar that goes on in the next picture is as strong there
        // as at the border. A closed shape gets smaller at the border.
        const auto closed = [&](int length, int depth, auto &&opacity) {
            int drawn = 0;
            float strength[3] = {};
            for (int i = -border; i < length + border; ++i) drawn += opacity(std::clamp(i, 0, length - 1), 0) > 0;
            for (int k = 0; k < 3; ++k)
                for (int i = 0; i < length; ++i) strength[k] += float(opacity(i, std::min(k, depth - 1)));
            return drawn > 0 && float(drawn) < 0.3f * float(length + 2 * border) && strength[0] < 0.75f * std::max(strength[1], strength[2]);
        };
        const bool ends[] = {!beside.right && closed(height, width, [&](int i, int k) { return texel(width - 1 - k, i, 3); }),
                             !beside.left && closed(height, width, [&](int i, int k) { return texel(k, i, 3); }),
                             !beside.below && closed(width, height, [&](int i, int k) { return texel(i, height - 1 - k, 3); }),
                             !beside.above && closed(width, height, [&](int i, int k) { return texel(i, k, 3); })};
        std::vector<Shape> color(3, Shape(width + 2 * border, height + 2 * border));
        Shape opacity(width + 2 * border, height + 2 * border);
        bool grey = true, shade = true; // grey: no color. shade: the opacity is the same number too.
        for (int y = 0; y < opacity.height; ++y)
            for (int x = 0; x < opacity.width; ++x) {
                if ((ends[0] && x >= right) || (ends[1] && x < border) || (ends[2] && y >= below) || (ends[3] && y < border)) continue;
                const bool column = x >= border && x < right, row = y >= border && y < below;
                const Painted *from = &picture;
                int sx = x - border, sy = y - border;
                if (row && x >= right && beside.right) from = beside.right, sx -= width;
                else if (row && x < border && beside.left) from = beside.left, sx += from->width;
                else if (column && y >= below && beside.below) from = beside.below, sy -= height;
                else if (column && y < border && beside.above) from = beside.above, sy += from->height;
                sx = std::clamp(sx, 0, from->width - 1), sy = std::clamp(sy, 0, from->height - 1);
                const uint8_t *at = from->texels.data() + (size_t(sy) * size_t(from->width) + size_t(sx)) * 4;
                for (size_t c = 0; c < 3; ++c) color[c].at(x, y) = float(at[c]) / 255;
                opacity.at(x, y) = float(at[3]) / 255;
                grey = grey && at[0] == at[1] && at[0] == at[2];
                shade = shade && at[0] == at[3];
            }
        Painted out{width * scale, height * scale, std::vector<uint8_t>(size_t(width * scale) * size_t(height * scale) * 4)};
        const auto put = [&](const Shape &from, size_t c) {
            for (int y = 0; y < out.height; ++y)
                for (int x = 0; x < out.width; ++x)
                    out.texels[(size_t(y) * size_t(out.width) + size_t(x)) * 4 + c] =
                        uint8_t(std::lround(std::clamp(from.at(x + border * scale, y + border * scale), 0.0f, 1.0f) * 255));
        };
        const Shape cover = paintedCover(opacity, scale);
        put(cover, 3);
        if (grey && shade) { // One number for all four parts, as in the letters.
            for (size_t c = 0; c < 3; ++c) put(cover, c);
            return out;
        }

        const size_t count = opacity.values.size();
        // The blur of the colors, weighted with the opacity: the color of hidden texels stays out.
        const auto spread = [&](float width, float least) {
            std::vector<Shape> to;
            Shape weight = opacity;
            for (float &value : weight.values) value = std::max(value, least);
            const Shape sum = blur(weight, width);
            for (Shape part : color) {
                for (size_t i = 0; i < count; ++i) part.values[i] *= weight.values[i];
                part = blur(part, width);
                for (size_t i = 0; i < count; ++i) part.values[i] /= std::max(sum.values[i], least > 0 ? 1e-6f : 1e-3f);
                to.push_back(std::move(part));
            }
            return to;
        };
        // Grey shades with few steps in a large shape: the blur makes one shade of them.
        if (const auto [low, high] = std::minmax_element(color[0].values.begin(), color[0].values.end());
            *low != *high && fewSteps(opacity) && fewSteps(color[0]) && thick(opacity)) {
            color = spread(0.9f, 0);
            for (Shape &part : color)
                for (float &value : part.values) value = std::clamp(value, 0.0f, 1.0f);
        }
        std::vector<Shape> weighted = color, guide = color;
        weighted.push_back(opacity), guide.push_back(opacity);
        for (size_t i = 0; i < count; ++i) {
            const float weight = weighted[3].values[i] = std::max(opacity.values[i], 1e-3f);
            for (size_t c = 0; c < 3; ++c) weighted[c].values[i] *= weight, guide[c].values[i] *= opacity.values[i];
        }
        const std::vector<Shape> flat = alongEdges(weighted, guide, scale, border, stop);
        std::vector<Shape> full = spread(0.7f, 1e-3f); // The colors, also of hidden texels.
        for (size_t c = 0; c < 3; ++c) {
            if (stop && *stop) return {};
            for (size_t i = 0; i < count; ++i)
                if (opacity.values[i] > 0.02f) full[c].values[i] = color[c].values[i];
            const Shape high = enlarge(around(full[c], true), scale, spline), low = enlarge(around(full[c], false), scale, spline);
            Shape sharp = high;
            for (size_t i = 0; i < sharp.values.size(); ++i) {
                const float value = flat[c].values[i] / std::max(flat[3].values[i], 1e-6f), middle = (high.values[i] + low.values[i]) / 2;
                sharp.values[i] = std::clamp(middle + (value - middle) * 1.45f, std::min(low.values[i], value), std::max(high.values[i], value));
            }
            put(sharp, c);
        }
        return out;
    }
}
