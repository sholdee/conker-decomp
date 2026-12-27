#include "bc7.h"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace launcher {
namespace packs {

namespace {
constexpr float Far = 1e30f;

struct Bits {
    uint64_t w[2] = {};
    unsigned at = 0;
    void put(unsigned v, unsigned n) {
        if (!n) return;
        w[at >> 6] |= uint64_t(v) << (at & 63);
        if ((at & 63) + n > 64) w[1] |= uint64_t(v) >> (64 - (at & 63));
        at += n;
    }
};

// The shapes of the format: bit i is set if pixel i belongs to the second part. Then the pixel of the second part whose
// index has no top bit in the block.
constexpr uint16_t Shapes[64] = {
    0xcccc, 0x8888, 0xeeee, 0xecc8, 0xc880, 0xfeec, 0xfec8, 0xec80, 0xc800, 0xffec, 0xfe80, 0xe800, 0xffe8, 0xff00, 0xfff0, 0xf000,
    0xf710, 0x008e, 0x7100, 0x08ce, 0x008c, 0x7310, 0x3100, 0x8cce, 0x088c, 0x3110, 0x6666, 0x366c, 0x17e8, 0x0ff0, 0x718e, 0x399c,
    0xaaaa, 0xf0f0, 0x5a5a, 0x33cc, 0x3c3c, 0x55aa, 0x9696, 0xa55a, 0x73ce, 0x13c8, 0x324c, 0x3bdc, 0x6996, 0xc33c, 0x9966, 0x0660,
    0x0272, 0x04e4, 0x4e40, 0x2720, 0xc936, 0x936c, 0x39c6, 0x639c, 0x9336, 0x9cc6, 0x817e, 0xe718, 0xccf0, 0x0fcc, 0x7744, 0xee22};
constexpr uint8_t Anchors[64] = {
    15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 2, 8, 2, 2, 8, 8, 15, 2, 8, 2, 2, 8, 8, 2, 2,
    15, 15, 6, 8, 2, 8, 15, 15, 2, 8, 2, 2, 2, 15, 15, 6, 6, 2, 6, 8, 15, 15, 2, 2, 15, 15, 15, 15, 15, 2, 2, 15};

// The weights of the format, of 64: 0 21 43 64 for 2 bits, 0 9 18 ... 64 for 3 bits, 0 4 9 13 ... 64 for 4 bits.
constexpr int weight(int i, int last) { return (i * 64 + last / 2) / last; }

struct Pixels { float c[4][16]; };
struct Line { int e0[4] = {}, e1[4] = {}; uint8_t index[16] = {}; float error = Far; };

// The best indexes for the endpoints of 8 bits, and the squared error. use: 1 for the pixels of the part, else 0.
template <int N, int C> void fit(const Pixels &px, const float *use, Line &l) {
    float best[16], chosen[16];
    for (int i = 0; i < 16; i++) best[i] = Far, chosen[i] = 0;
    for (int k = 0; k < N; k++) {
        const int w = weight(k, N - 1);
        float e[16] = {};
        for (int c = 0; c < C; c++) {
            const float v = float((l.e0[c] * (64 - w) + l.e1[c] * w + 32) >> 6);
            for (int i = 0; i < 16; i++) { const float q = px.c[c][i] - v; e[i] += q * q; }
        }
        for (int i = 0; i < 16; i++) { const bool b = e[i] < best[i]; best[i] = b ? e[i] : best[i]; chosen[i] = b ? float(k) : chosen[i]; }
    }
    float sum = 0;
    for (int i = 0; i < 16; i++) sum += best[i] * use[i], l.index[i] = uint8_t(chosen[i]);
    l.error = sum;
}

// Ends of the longest direction through the pixels of the part.
template <int C> void ends(const Pixels &px, const float *use, float *a, float *b) {
    float n = 0, mean[4] = {}, v[4][16], cov[4][4] = {}, axis[4] = {};
    for (int i = 0; i < 16; i++) n += use[i];
    for (int c = 0; c < C; c++) {
        for (int i = 0; i < 16; i++) mean[c] += px.c[c][i] * use[i];
        mean[c] /= n;
        for (int i = 0; i < 16; i++) v[c][i] = (px.c[c][i] - mean[c]) * use[i];
    }
    int big = 0;
    for (int c = 0; c < C; c++) {
        for (int k = c; k < C; k++) {
            float s = 0;
            for (int i = 0; i < 16; i++) s += v[c][i] * v[k][i];
            cov[c][k] = cov[k][c] = s;
        }
        if (cov[c][c] > cov[big][big]) big = c;
    }
    for (int c = 0; c < C; c++) axis[c] = cov[big][c];
    for (int r = 0; r < 5; r++) {
        float next[4] = {}, m = 0;
        for (int c = 0; c < C; c++) {
            for (int k = 0; k < C; k++) next[c] += cov[c][k] * axis[k];
            m = std::max(m, std::fabs(next[c]));
        }
        if (m <= 1e-6f) break;
        for (int c = 0; c < C; c++) axis[c] = next[c] / m;
    }
    float len = 0, lo = 0, hi = 0;
    for (int c = 0; c < C; c++) len += axis[c] * axis[c];
    if (len > 1e-12f) {
        for (int i = 0; i < 16; i++) {
            float t = 0;
            for (int c = 0; c < C; c++) t += v[c][i] * axis[c];
            lo = std::min(lo, t), hi = std::max(hi, t);
        }
        lo /= len, hi /= len;
    }
    for (int c = 0; c < C; c++) a[c] = mean[c] + axis[c] * lo, b[c] = mean[c] + axis[c] * hi;
}

// The best endpoints for fixed indexes (least squares).
template <int N, int C> bool solve(const Pixels &px, const float *use, const uint8_t *index, float *a, float *b) {
    float aa = 0, ab = 0, bb = 0, s[16], t[16];
    for (int i = 0; i < 16; i++) {
        const float w = float(weight(index[i], N - 1)) / 64;
        s[i] = (1 - w) * use[i], t[i] = w * use[i];
        aa += s[i] * s[i], ab += s[i] * t[i], bb += t[i] * t[i];
    }
    const float det = aa * bb - ab * ab;
    if (std::fabs(det) < 1e-3f) return false;
    for (int c = 0; c < C; c++) {
        float x = 0, y = 0;
        for (int i = 0; i < 16; i++) x += s[i] * px.c[c][i], y += t[i] * px.c[c][i];
        a[c] = (x * bb - y * ab) / det, b[c] = (y * aa - x * ab) / det;
    }
    return true;
}

// An endpoint value of n bits (its lowest bit is p, if p is not negative) as 8 bits.
constexpr int widen(int v, int n) { return n == 8 ? v : v << (8 - n) | v >> (2 * n - 8); }
int nearest(float v, int n, int p) {
    const float x = std::clamp(v, 0.0f, 255.0f) * float((1 << n) - 1) / 255;
    if (p < 0) return widen(int(x + 0.5f), n);
    return widen(std::clamp(int((x - float(p)) / 2 + 0.5f), 0, (1 << (n - 1)) - 1) * 2 + p, n);
}
template <int C> float quantize(const float *v, int n, int p, int *e) {
    float s = 0;
    for (int c = 0; c < C; c++) { e[c] = nearest(v[c], n, p); const float d = std::clamp(v[c], 0.0f, 255.0f) - float(e[c]); s += d * d; }
    return s;
}

enum Low { None, Shared, Each }; // The lowest bit of the endpoints: a normal one, one for both ends, one for each end.
template <int N, int C, int Width, Low Kind> void line(const Pixels &px, const float *use, Line &best, int rounds) {
    float a[4], b[4];
    ends<C>(px, use, a, b);
    for (int r = 0; r < rounds; r++) {
        Line now;
        if constexpr (Kind == Each) {
            int e[4];
            if (quantize<C>(a, Width, 1, e) < quantize<C>(a, Width, 0, now.e0)) std::copy(e, e + C, now.e0);
            if (quantize<C>(b, Width, 1, e) < quantize<C>(b, Width, 0, now.e1)) std::copy(e, e + C, now.e1);
            fit<N, C>(px, use, now);
        } else if constexpr (Kind == Shared) {
            for (int p = 0; p < 2; p++) {
                Line l;
                quantize<C>(a, Width, p, l.e0), quantize<C>(b, Width, p, l.e1);
                fit<N, C>(px, use, l);
                if (l.error < now.error) now = l;
            }
        } else {
            quantize<C>(a, Width, -1, now.e0), quantize<C>(b, Width, -1, now.e1);
            fit<N, C>(px, use, now);
        }
        if (now.error >= best.error) break;
        best = now;
        if (best.error <= 0 || !solve<N, C>(px, use, best.index, a, b)) break;
    }
}

// Moves one endpoint value at a time by one step, as long as that helps.
template <int N, int C, int Width, Low Kind> void polish(const Pixels &px, const float *use, Line &best) {
    constexpr int step = Kind == None ? 1 : 2;
    for (int round = 0; round < 2; round++) {
        const float before = best.error;
        for (int c = 0; c < C; c++)
            for (int end = 0; end < 2; end++)
                for (int way = -step; way <= step; way += 2 * step) {
                    Line l = best;
                    int &v = end ? l.e1[c] : l.e0[c];
                    const int q = (v >> (8 - Width)) + way;
                    if (q < 0 || q >= 1 << Width) continue;
                    v = widen(q, Width);
                    fit<N, C>(px, use, l);
                    if (l.error < best.error) best = l;
                }
        if (best.error >= before) break;
    }
}

// An index at an anchor has no top bit in the block, so it must be in the lower half.
void turn(Line &l, int at, int last) {
    if (l.index[at] <= last / 2) return;
    std::swap(l.e0, l.e1);
    for (auto &i : l.index) i = uint8_t(last - i);
}

// What stays of the block after one line in each part of each shape: a sum without the rounding of a real block.
void rankShapes(const Pixels &px, int channels, float *left) {
    static const auto part = [] {
        struct { float use[16][64]; } p;
        for (int s = 0; s < 64; s++) for (int i = 0; i < 16; i++) p.use[i][s] = float(Shapes[s] >> i & 1);
        return p;
    }();
    // Moments of the block and of the second part: count, sums, products.
    float mean[4] = {}, v[4][16], all[10] = {}, count[64] = {}, sum[4][64] = {}, product[10][64] = {};
    int pair = 0, first[10], second[10];
    for (int c = 0; c < channels; c++) {
        for (int i = 0; i < 16; i++) mean[c] += px.c[c][i] / 16;
        for (int i = 0; i < 16; i++) v[c][i] = px.c[c][i] - mean[c]; // So the sums of the first part are the negative ones.
    }
    for (int c = 0; c < channels; c++) for (int k = c; k < channels; k++) first[pair] = c, second[pair++] = k;
    for (int i = 0; i < 16; i++) {
        const float *use = part.use[i];
        for (int s = 0; s < 64; s++) count[s] += use[s];
        for (int c = 0; c < channels; c++) for (int s = 0; s < 64; s++) sum[c][s] += use[s] * v[c][i];
        for (int p = 0; p < pair; p++) {
            const float q = v[first[p]][i] * v[second[p]][i];
            all[p] += q;
            for (int s = 0; s < 64; s++) product[p][s] += use[s] * q;
        }
    }
    for (int s = 0; s < 64; s++) left[s] = 0;
    for (int half = 0; half < 2; half++) {
        float cov[10][64], axis[4][64], trace[64] = {};
        for (int p = 0; p < pair; p++)
            for (int s = 0; s < 64; s++) {
                const float n = half ? count[s] : 16 - count[s], t = half ? product[p][s] : all[p] - product[p][s];
                cov[p][s] = t - sum[first[p]][s] * sum[second[p]][s] / n;
            }
        for (int p = 0; p < pair; p++) if (first[p] == second[p]) for (int s = 0; s < 64; s++) trace[s] += cov[p][s];
        // The start is the sum of the rows with the signs of the first one, then two steps to the longest direction.
        for (int c = 0; c < channels; c++) for (int s = 0; s < 64; s++) axis[c][s] = 0;
        for (int p = 0; p < pair; p++)
            for (int s = 0; s < 64; s++) {
                axis[first[p]][s] += cov[p][s] * (second[p] == 0 || cov[second[p]][s] >= 0 ? 1.0f : -1.0f);
                if (first[p] != second[p]) axis[second[p]][s] += cov[p][s] * (first[p] == 0 || cov[first[p]][s] >= 0 ? 1.0f : -1.0f);
            }
        float value[64] = {};
        for (int step = 0; step < 3; step++) {
            float next[4][64] = {}, len[64] = {}, dot[64] = {};
            for (int p = 0; p < pair; p++)
                for (int s = 0; s < 64; s++) {
                    next[first[p]][s] += cov[p][s] * axis[second[p]][s];
                    if (first[p] != second[p]) next[second[p]][s] += cov[p][s] * axis[first[p]][s];
                }
            for (int c = 0; c < channels; c++)
                for (int s = 0; s < 64; s++) len[s] += axis[c][s] * axis[c][s], dot[s] += axis[c][s] * next[c][s];
            for (int s = 0; s < 64; s++) value[s] = len[s] > 1e-9f ? dot[s] / len[s] : 0;
            for (int s = 0; s < 64; s++) len[s] = 1 / (trace[s] + 1e-6f);
            for (int c = 0; c < channels; c++) for (int s = 0; s < 64; s++) axis[c][s] = next[c][s] * len[s]; // Its length stays about the same.
        }
        for (int s = 0; s < 64; s++) left[s] += trace[s] - value[s];
    }
}

struct Pair { Line part[2]; int shape = 0; float error = Far; };
template <int N, int C, int Width, Low Kind> void two(const Pixels &px, int shape, Pair &best, int rounds) {
    float use[2][16];
    for (int i = 0; i < 16; i++) use[1][i] = float(Shapes[shape] >> i & 1), use[0][i] = 1 - use[1][i];
    Pair now;
    now.shape = shape;
    line<N, C, Width, Kind>(px, use[0], now.part[0], rounds);
    if (now.part[0].error >= best.error) return;
    line<N, C, Width, Kind>(px, use[1], now.part[1], rounds);
    now.error = now.part[0].error + now.part[1].error;
    if (now.error < best.error) best = now;
}
template <int N, int C, int Width, Low Kind> void polishTwo(const Pixels &px, Pair &p) {
    float use[2][16];
    for (int i = 0; i < 16; i++) use[1][i] = float(Shapes[p.shape] >> i & 1), use[0][i] = 1 - use[1][i];
    for (int k = 0; k < 2; k++) polish<N, C, Width, Kind>(px, use[k], p.part[k]);
    p.error = p.part[0].error + p.part[1].error;
}

void writeTwo(Bits &b, Pair &p, int mode, int channels, int width, Low kind, int indexBits) {
    const int last = (1 << indexBits) - 1, anchor = Anchors[p.shape], stored = kind == None ? width : width - 1;
    turn(p.part[0], 0, last), turn(p.part[1], anchor, last);
    b.put(1u << mode, unsigned(mode) + 1), b.put(unsigned(p.shape), 6);
    for (int c = 0; c < channels; c++)
        for (const Line &l : p.part) for (const int v : {l.e0[c], l.e1[c]}) b.put(unsigned(v >> (8 - stored)), unsigned(stored));
    for (const Line &l : p.part) {
        b.put(unsigned(l.e0[0] >> (8 - width) & 1), 1);
        if (kind == Each) b.put(unsigned(l.e1[0] >> (8 - width) & 1), 1);
    }
    for (int i = 0; i < 16; i++) b.put(p.part[Shapes[p.shape] >> i & 1].index[i], unsigned(!i || i == anchor ? indexBits - 1 : indexBits));
}
} // namespace

int bc7Block(const uint8_t rgba[64], uint8_t out[16], int effort) {
    static constexpr float whole[16] = {1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1};
    Pixels px;
    bool opaque = true;
    for (int i = 0; i < 16; i++) {
        for (int c = 0; c < 4; c++) px.c[c][i] = rgba[4 * i + c];
        opaque = opaque && rgba[4 * i + 3] == 255;
    }
    Line one;
    line<16, 4, 8, Each>(px, whole, one, 4);
    float best = one.error;

    // One channel apart: alpha, or a color channel that changes place with it.
    int apart = -1;
    Line rgb, single;
    if (best > 8) {
        for (int r = 0; r < 4; r++) {
            Pixels q = px;
            if (r) std::swap(q.c[3], q.c[r - 1]);
            Line three, own;
            line<4, 3, 7, None>(q, whole, three, 3);
            if (three.error >= best) continue;
            Pixels s;
            std::copy(q.c[3], q.c[3] + 16, s.c[0]);
            line<4, 1, 8, None>(s, whole, own, 3);
            if (three.error + own.error < best) best = three.error + own.error, apart = r, rgb = three, single = own;
        }
    }

    // Two parts.
    int mode = 0;
    Pair p1, p3, p7;
    if (effort > 0 && best > 64) {
        float left[64];
        rankShapes(px, opaque ? 3 : 4, left);
        for (int n = 0; n < effort; n++) {
            const int s = int(std::min_element(left, left + 64) - left);
            if (left[s] >= best) break; // The line without rounding is already worse.
            left[s] = Far;
            if (opaque) two<8, 3, 7, Shared>(px, s, p1, 2), two<4, 3, 8, Each>(px, s, p3, 2);
            else two<4, 4, 6, Each>(px, s, p7, 3);
        }
        if (opaque && p1.error < Far) {
            if (p1.error < 1.3f * p3.error) polishTwo<8, 3, 7, Shared>(px, p1);
            if (p3.error < 1.3f * p1.error) polishTwo<4, 3, 8, Each>(px, p3);
        } else if (p7.error < Far) {
            polishTwo<4, 4, 6, Each>(px, p7);
        }
        if (p1.error < best) best = p1.error, mode = 1;
        if (p3.error < best) best = p3.error, mode = 3;
        if (p7.error < best) best = p7.error, mode = 7;
    }
    if (!mode && apart < 0 && best > 8) polish<16, 4, 8, Each>(px, whole, one), best = one.error;

    Bits b;
    if (mode == 1) writeTwo(b, p1, 1, 3, 7, Shared, 3);
    else if (mode == 3) writeTwo(b, p3, 3, 3, 8, Each, 2);
    else if (mode == 7) writeTwo(b, p7, 7, 4, 6, Each, 2);
    else if (apart >= 0) {
        turn(rgb, 0, 3), turn(single, 0, 3);
        b.put(1 << 5, 6), b.put(unsigned(apart), 2);
        for (int c = 0; c < 3; c++) b.put(unsigned(rgb.e0[c] >> 1), 7), b.put(unsigned(rgb.e1[c] >> 1), 7);
        b.put(unsigned(single.e0[0]), 8), b.put(unsigned(single.e1[0]), 8);
        for (int i = 0; i < 16; i++) b.put(rgb.index[i], i ? 2 : 1);
        for (int i = 0; i < 16; i++) b.put(single.index[i], i ? 2 : 1);
    } else {
        turn(one, 0, 15);
        b.put(1 << 6, 7);
        for (int c = 0; c < 4; c++) b.put(unsigned(one.e0[c] >> 1), 7), b.put(unsigned(one.e1[c] >> 1), 7);
        b.put(unsigned(one.e0[0] & 1), 1), b.put(unsigned(one.e1[0] & 1), 1);
        for (int i = 0; i < 16; i++) b.put(one.index[i], i ? 4 : 3);
    }
    std::memcpy(out, b.w, 16);
    return int(best);
}

}  // namespace packs
}  // namespace launcher
