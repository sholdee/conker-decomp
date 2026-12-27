#include "picture.h"
#include "bc7.h"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace launcher {
namespace packs {

Picture resized(Picture from, uint32_t width, uint32_t height, Stop stop) {
    if (from.width == width && from.height == height) return from;
    Picture to{width, height, std::vector<uint8_t>(size_t(width) * height * 4)};
    auto axis = [](uint32_t n, uint32_t m, uint32_t i, uint32_t &a, uint32_t &b) {
        const float at = std::clamp((float(i) + 0.5f) * float(n) / float(m) - 0.5f, 0.0f, float(n - 1));
        a = uint32_t(at), b = std::min(a + 1, n - 1);
        return at - float(a);
    };
    for (uint32_t y = 0; y < height; y++) {
        stop.check();
        uint32_t y0, y1;
        const float fy = axis(from.height, height, y, y0, y1);
        for (uint32_t x = 0; x < width; x++) {
            uint32_t x0, x1;
            const float fx = axis(from.width, width, x, x0, x1);
            const uint32_t xs[] = {x0, x1, x0, x1}, ys[] = {y0, y0, y1, y1};
            const float ws[] = {(1 - fx) * (1 - fy), fx * (1 - fy), (1 - fx) * fy, fx * fy};
            float sum[4] = {}, plain[3] = {};
            for (int k = 0; k < 4; k++) {
                const uint8_t *p = &from.rgba[(size_t(ys[k]) * from.width + xs[k]) * 4];
                for (int c = 0; c < 3; c++) sum[c] += ws[k] * p[c] * p[3], plain[c] += ws[k] * p[c];
                sum[3] += ws[k] * p[3];
            }
            uint8_t *q = &to.rgba[(size_t(y) * width + x) * 4];
            for (int c = 0; c < 3; c++) q[c] = uint8_t((sum[3] > 0.5f ? sum[c] / sum[3] : plain[c]) + 0.5f);
            q[3] = uint8_t(sum[3] + 0.5f);
        }
    }
    return to;
}

void fillClear(Picture &p, Stop stop) {
    const uint32_t w = p.width, h = p.height;
    size_t clear = 0;
    for (size_t i = 0; i < size_t(w) * h; i++) clear += !p.rgba[4 * i + 3];
    if (!clear || clear == size_t(w) * h) return;
    // Smaller levels hold the mean color of the visible pixels, so every clear pixel finds a color in one of them. Their
    // alpha is the mean alpha, and it is 0 only without a visible pixel.
    std::vector<Picture> levels;
    for (const Picture *from = &p; from->width > 1 || from->height > 1; from = &levels.back()) {
        Picture to{(from->width + 1) / 2, (from->height + 1) / 2, {}};
        to.rgba.resize(size_t(to.width) * to.height * 4);
        for (uint32_t y = 0; y < to.height; y++) {
            stop.check();
            for (uint32_t x = 0; x < to.width; x++) {
                uint32_t sum[4] = {};
                for (uint32_t v = 2 * y; v < std::min(2 * y + 2, from->height); v++)
                    for (uint32_t u = 2 * x; u < std::min(2 * x + 2, from->width); u++) {
                        const uint8_t *q = &from->rgba[(size_t(v) * from->width + u) * 4];
                        for (int c = 0; c < 3; c++) sum[c] += q[c] * q[3];
                        sum[3] += q[3];
                    }
                if (!sum[3]) continue;
                uint8_t *q = &to.rgba[(size_t(y) * to.width + x) * 4];
                for (int c = 0; c < 3; c++) q[c] = uint8_t((sum[c] + sum[3] / 2) / sum[3]);
                q[3] = uint8_t((sum[3] + 3) / 4);
            }
        }
        levels.push_back(std::move(to));
    }
    // A clear pixel keeps its alpha of 0, so its new color counts nowhere.
    for (uint32_t y = 0; y < h; y++) {
        stop.check();
        for (uint32_t x = 0; x < w; x++) {
            uint8_t *q = &p.rgba[(size_t(y) * w + x) * 4];
            if (q[3]) continue;
            // Beside a visible pixel: the mean of the visible neighbors. A filter mixes exactly these.
            uint32_t sum[4] = {};
            for (uint32_t v = y ? y - 1 : 0; v <= std::min(y + 1, h - 1); v++)
                for (uint32_t u = x ? x - 1 : 0; u <= std::min(x + 1, w - 1); u++) {
                    const uint8_t *n = &p.rgba[(size_t(v) * w + u) * 4];
                    for (int c = 0; c < 3; c++) sum[c] += n[c] * n[3];
                    sum[3] += n[3];
                }
            if (sum[3]) { for (int c = 0; c < 3; c++) q[c] = uint8_t((sum[c] + sum[3] / 2) / sum[3]); continue; }
            for (size_t l = 0;; l++) {
                const uint8_t *n = &levels[l].rgba[(size_t(y >> (l + 1)) * levels[l].width + (x >> (l + 1))) * 4];
                if (n[3]) { std::copy_n(n, 3, q); break; }
            }
        }
    }
}

Picture half(const Picture &from, bool weighted, Stop stop) {
    Picture to{std::max(from.width / 2, 1u), std::max(from.height / 2, 1u), {}};
    to.rgba.resize(size_t(to.width) * to.height * 4);
    for (uint32_t y = 0; y < to.height; y++) {
        stop.check();
        for (uint32_t x = 0; x < to.width; x++) {
            uint32_t sum[4] = {}, plain[3] = {};
            // An odd side gives its last column or row to the last pixel only as a neighbour (2 of 3): fine for a small level.
            for (uint32_t v = 0; v < 2; v++)
                for (uint32_t u = 0; u < 2; u++) {
                    const uint8_t *p = &from.rgba[(size_t(std::min(2 * y + v, from.height - 1)) * from.width + std::min(2 * x + u, from.width - 1)) * 4];
                    for (int c = 0; c < 3; c++) sum[c] += p[c] * p[3], plain[c] += p[c];
                    sum[3] += p[3];
                }
            uint8_t *q = &to.rgba[(size_t(y) * to.width + x) * 4];
            for (int c = 0; c < 3; c++) q[c] = uint8_t(weighted && sum[3] ? (sum[c] + sum[3] / 2) / sum[3] : (plain[c] + 2) / 4);
            q[3] = uint8_t((sum[3] + 2) / 4);
        }
    }
    return to;
}

static uint32_t levelsOf(uint32_t w, uint32_t h, bool levels) { uint32_t n = 1; while (levels && std::max(w, h) >> n) n++; return n; }

uint64_t ddsBytes(uint32_t w, uint32_t h, bool levels, bool packed) {
    uint64_t n = 148;
    for (uint32_t i = 0; i < levelsOf(w, h, levels); i++) {
        const uint64_t x = std::max(w >> i, 1u), y = std::max(h >> i, 1u);
        n += packed ? (x + 3) / 4 * ((y + 3) / 4) * 16 : x * y * 4;
    }
    return n;
}

uint64_t workBytes(uint32_t width, uint32_t height, bool levels) {
    const uint32_t w = fours(width), h = fours(height);
    const uint64_t before = uint64_t(width) * height * 4, bytes = uint64_t(w) * h * 4;
    // The change of size has both pictures. The end has the picture, its half and a DDS file without BC7.
    return std::max(before + bytes, bytes + bytes / 4 + ddsBytes(w, h, levels, false));
}

// The blocks of one level. Returns the squared error.
static uint64_t blocks(const Picture &p, uint8_t *out, Stop stop) {
    uint64_t error = 0;
    for (uint32_t y = 0; y < p.height; y += 4) {
        stop.check();
        for (uint32_t x = 0; x < p.width; x += 4, out += 16) {
            uint8_t block[64];
            for (uint32_t v = 0; v < 4; v++)
                for (uint32_t u = 0; u < 4; u++)
                    std::memcpy(block + 16 * v + 4 * u, &p.rgba[(size_t(std::min(y + v, p.height - 1)) * p.width + std::min(x + u, p.width - 1)) * 4], 4);
            error += uint64_t(bc7Block(block, out));
        }
    }
    return error;
}

std::vector<uint8_t> dds(Picture p, bool levels, bool weighted, Stop stop) {
    const uint32_t count = levelsOf(p.width, p.height, levels), w = p.width, h = p.height;
    std::vector<uint8_t> out(ddsBytes(w, h, levels, true));
    size_t at = 148;
    const uint64_t first = blocks(p, &out[at], stop);
    // A picture that BC7 would change visibly stays as it is. In a tested pack these are small ones.
    const bool packed = 10 * std::log10(65025.0 * double(p.rgba.size()) / double(std::max<uint64_t>(first, 1))) >= LeastQuality;
    if (!packed) std::vector<uint8_t>().swap(out), out.resize(ddsBytes(w, h, levels, false)); // The first memory goes before the second comes.
    for (uint32_t i = 0; i < count; i++) {
        if (i) p = half(p, weighted, stop);
        if (!packed) std::copy(p.rgba.begin(), p.rgba.end(), out.begin() + long(at)), at += p.rgba.size();
        else { if (i) blocks(p, &out[at], stop); at += size_t((p.width + 3) / 4) * ((p.height + 3) / 4) * 16; }
    }
    uint32_t head[37] = {};
    head[0] = 0x20534444, head[1] = 124;
    head[2] = 0x1 | 0x2 | 0x4 | 0x1000 | (packed ? 0x80000 : 0x8) | (levels ? 0x20000 : 0); // caps, height, width, format, size, levels
    head[3] = h, head[4] = w, head[5] = packed ? ((w + 3) / 4) * ((h + 3) / 4) * 16 : w * 4, head[7] = count;
    head[19] = 32, head[20] = 4, head[21] = 0x30315844; // "DX10"
    head[27] = 0x1000 | (levels ? 0x400008 : 0);
    head[32] = packed ? 98 : 28, head[33] = 3, head[35] = 1; // BC7_UNORM or R8G8B8A8_UNORM, 2D, one picture
    std::memcpy(out.data(), head, 148);
    return out;
}

}  // namespace packs
}  // namespace launcher
