//
// RT64: local changes for Conker. MIT license: see port/rt64/LICENSE.rt64.
//

#include "rt64_conker_ucode.h"

#include <climits>
#include <cstring>

namespace RT64::Conker {
    namespace {
        constexpr uint32_t GeometryLighting = 0x00020000;
        constexpr uint32_t GeometryTextureGen = 0x00040000;
        constexpr uint32_t GeometryTextureGenLinear = 0x00080000;
        // Rare: point lights get an N.L factor (rule 4).
        constexpr uint32_t GeometryPointNL = 0x00400000;
        constexpr unsigned LightRecord = 48;

        uint16_t half(const uint8_t *p, Layout layout) {
            if (layout == Layout::Console) {
                return uint16_t((p[0] << 8) | p[1]);
            }
            uint16_t value;
            memcpy(&value, p, sizeof(value));
            return value;
        }

        uint32_t word(const uint8_t *p, Layout layout) {
            if (layout == Layout::Console) {
                return (uint32_t(half(p, layout)) << 16) | half(p + 2, layout);
            }
            uint32_t value;
            memcpy(&value, p, sizeof(value));
            return value;
        }

        int32_t sat32(int64_t a) {
            return a > INT32_MAX ? INT32_MAX : a < INT32_MIN ? INT32_MIN : int32_t(a);
        }

        int16_t sat16(int32_t a) {
            return a > INT16_MAX ? INT16_MAX : a < INT16_MIN ? INT16_MIN : int16_t(a);
        }

        // Signed Q16 multiplication. The low halves multiply and truncate before the signed high halves
        // accumulate, as in the matrix pipeline (port/src/picture/geometry.c).
        int32_t mulAccum(int32_t a, int32_t b, int64_t acc) {
            const int64_t full = acc + ((int64_t(a) * b) >> 16);
            const int64_t partial = full - int64_t(a >> 16) * (b >> 16) * 65536;
            return int32_t((uint32_t(sat32(full)) & 0xffff0000u) | uint16_t(sat32(partial)));
        }

        int32_t mul(int32_t a, int32_t b) {
            return mulAccum(a, b, 0);
        }

        // The RSP divider: a leading-one exponent and nine mantissa bits address its table (formula: THIRD_PARTY.md, ares).
        int32_t reciprocal(int32_t value) {
            if (value == 0) {
                return INT32_MAX;
            }
            if (value == -32768) {
                return -65536;
            }
            const uint32_t sign = value < 0 ? UINT32_MAX : 0;
            uint32_t mag = uint32_t(value) ^ sign;
            if (value < 0 && value > -32768) {
                mag++;
            }
            const unsigned shift = unsigned(__builtin_clz(mag));
            const unsigned bin = ((mag << shift) >> 22) & 511;
            const uint32_t mantissa = bin ? uint32_t((((uint64_t(1) << 34) / (512 + bin)) + 1) >> 8) : 131071;
            return int32_t(((mantissa << 14) >> (31 - shift)) ^ sign);
        }

        void matrixProduct(int32_t out[16], const int32_t a[16], const int32_t b[16]) {
            int32_t result[16];
            for (unsigned r = 0; r < 4; r++) {
                for (unsigned c = 0; c < 4; c++) {
                    int64_t sum = 0;
                    for (unsigned k = 0; k < 4; k++) {
                        sum += (int64_t(a[r * 4 + k]) * b[k * 4 + c]) >> 16;
                    }
                    result[r * 4 + c] = sat32(sum);
                }
            }
            memcpy(out, result, sizeof(result));
        }

        // The reciprocal square root that normalises a rotated light direction.
        int32_t inverseSqrt(uint32_t length) {
            if (!length) {
                return INT32_MAX;
            }
            const unsigned exponent = 31 - unsigned(__builtin_clz(length));
            const unsigned bin = unsigned((uint64_t(length) * 256) >> exponent) << (exponent & 1);
            const uint64_t squared = (uint64_t(1) << 42) / bin;
            unsigned root = 0;
            for (unsigned bit = 65536; bit; bit >>= 1) {
                const unsigned trial = root | bit;
                if (uint64_t(trial) * trial <= squared) {
                    root = trial;
                }
            }
            return int32_t((root << 14) >> (exponent / 2));
        }

        int normalDot(const int normal[3], const int dir[3]) {
            return normal[0] * dir[0] + normal[1] * dir[1] + normal[2] * dir[2];
        }
    }

    Vtx readVertex(const uint8_t *p, Layout layout) {
        Vtx v;
        for (unsigned k = 0; k < 3; k++) {
            v.ob[k] = int16_t(half(p + 2 * k, layout));
        }
        v.flag = half(p + 6, layout);
        v.tc[0] = int16_t(half(p + 8, layout));
        v.tc[1] = int16_t(half(p + 10, layout));
        memcpy(v.cn, p + 12, 4);
        return v;
    }

    Vp readViewport(const uint8_t *p, Layout layout) {
        Vp vp;
        for (unsigned k = 0; k < 4; k++) {
            vp.scale[k] = int16_t(half(p + 2 * k, layout));
            vp.translate[k] = int16_t(half(p + 8 + 2 * k, layout));
        }
        return vp;
    }

    void readMatrix(const uint8_t *p, Layout layout, int32_t m[16]) {
        // Each word holds two halfwords, the even element in its high half.
        for (unsigned i = 0; i < 16; i++) {
            const unsigned off = (i / 2) * 4;
            const unsigned shift = (i % 2) ? 0 : 16;
            m[i] = int32_t(((word(p + off, layout) >> shift) << 16) | ((word(p + 32 + off, layout) >> shift) & 65535));
        }
    }

    void tri4(uint32_t w0, uint32_t w1, uint8_t index[4][3]) {
        const uint32_t packed[4] = { w1 >> 15, w1, w0, ((w0 >> 15) << 2) | (w1 >> 30) };
        for (unsigned i = 0; i < 4; i++) {
            index[i][0] = (packed[i] >> 10) & 31;
            index[i][1] = (packed[i] >> 5) & 31;
            index[i][2] = packed[i] & 31;
        }
    }

    void VertexUnit::reset(uint32_t build, const uint8_t *image, size_t size) {
        // The boot copies the data from DMEM 0. The data's matrices are zero, as here.
        *this = VertexUnit();
        loadUcode(build, image, size);
    }

    void VertexUnit::loadUcode(uint32_t build, const uint8_t *image, size_t size) {
        ucode = build;
        // The DMEM addresses of docs/formats/gfx-ucode.md, "Layout". A field that the load does not reach
        // keeps its value.
        const auto loaded = [&](size_t at, size_t bytes) { return image && at + bytes <= size; };
        if (loaded(0x1d0, sizeof(lightScale))) {
            for (unsigned i = 0; i < 3; i++) {
                for (unsigned k = 0; k < 8; k++) {
                    lightScale[i][k] = half(image + 0x1d0 + 16 * i + 2 * k, Layout::Console);
                }
            }
        }
        if (loaded(0x23e, 2)) {
            lights = half(image + 0x23e, Layout::Console) / LightRecord;
        }
        // A short load can replace just the high byte (port_geometryLoadUcode).
        const auto loadHalf = [&](size_t at, uint16_t &value) {
            if (loaded(at, 2)) {
                value = half(image + at, Layout::Console);
            }
            else if (loaded(at, 1)) {
                value = uint16_t((image[at] << 8) | (value & 0xff));
            }
        };
        loadHalf(0x24e, texSelection);
        loadHalf(0x250, texScale[0]);
        loadHalf(0x252, texScale[1]);
        if (loaded(0x254, 4)) {
            mode = word(image + 0x254, Layout::Console);
        }
        if (loaded(0x260, sizeof(light))) {
            memcpy(light, image + 0x260, sizeof(light));
        }
        if (loaded(0x510, sizeof(normals))) {
            memcpy(normals, image + 0x510, sizeof(normals));
        }
    }

    const char *VertexUnit::matrix(uint32_t w0, const int32_t m[16]) {
        // Parameter bit 0 is G_MTX_PUSH inverted. Bit 1 is load, bit 2 is projection.
        if (!(w0 & 5)) {
            if (depth >= 10) {
                return "model matrix stack overflow";
            }
            memcpy(model[depth + 1], model[depth], sizeof(model[0]));
            depth++;
        }
        int32_t *dst = (w0 & 4) ? proj : model[depth];
        if (w0 & 2) {
            memcpy(dst, m, sizeof(proj));
        }
        else {
            matrixProduct(dst, m, dst);
        }
        return nullptr;
    }

    const char *VertexUnit::popMatrix(uint32_t w1) {
        if ((w1 & 63) || w1 / 64 > depth) {
            return "model matrix stack underflow";
        }
        depth -= w1 / 64;
        return nullptr;
    }

    const char *VertexUnit::moveMem(uint32_t w0, const uint8_t *p, Layout layout) {
        const unsigned offset = ((w0 >> 8) & 255) * 8;
        const unsigned bytes = (((w0 >> 19) & 31) + 1) * 8;
        switch (w0 & 255) {
        case 8:
            if (offset || bytes != 16) return "viewport extent";
            viewport = readViewport(p, layout);
            return nullptr;
        case 10: {
            if (offset + bytes > sizeof(light)) {
                return "light extent";
            }
            // A record has bytes before offset 0x20 and the s16 view-space position from 0x20.
            uint8_t *dest = &light[0][0] + offset;
            for (unsigned off = 0; off < bytes; off++) {
                const unsigned at = (offset + off) % LightRecord;
                if (layout == Layout::Port && at >= 32) {
                    const uint16_t value = half(p + (off & ~1u), layout);
                    dest[off] = (off & 1) ? uint8_t(value) : uint8_t(value >> 8);
                }
                else {
                    dest[off] = p[off];
                }
            }
            return nullptr;
        }
        case 14:
            if (offset + bytes > sizeof(normals)) {
                return "normal extent";
            }
            memcpy(normals + offset, p, bytes);
            return nullptr;
        default:
            return nullptr;
        }
    }

    const char *VertexUnit::moveWord(uint32_t w0, uint32_t w1) {
        switch ((w0 >> 16) & 255) {
        case 2:
            lights = w1 / LightRecord;
            return nullptr;
        case 14:
            persp = uint16_t(w1);
            return nullptr;
        case 16: {
            const unsigned off = w0 & 65535;
            if (off >= 48 || (off & 3)) {
                return "light scale offset";
            }
            lightScale[off / 16][(off % 16) / 2] = uint16_t(w1 >> 16);
            lightScale[off / 16][(off % 16) / 2 + 1] = uint16_t(w1);
            return nullptr;
        }
        default:
            return nullptr;
        }
    }

    // Keep both Q16 multiplies on each side of the division (geometry.c, project).
    // Rounding a floating-point projection to quarter pixels misses these steps.
    void VertexUnit::project(Position &v) const {
        const int32_t w = v.clip[3];
        const int32_t x = mul(w, persp);
        const int32_t r = reciprocal(x);
        int32_t inv = mul(r, sat32(4 * (int64_t(65536) - mul(x, r))));
        if (w < 0) inv = int32_t(0x7fff0000u | uint16_t(inv));
        for (int k = 0; k < 3; k++) {
            const int scale = k == 1 ? -viewport.scale[k] : viewport.scale[k];
            const int32_t ndc = mul(mul(v.clip[k], inv), persp);
            const int32_t screen = sat32(int64_t(ndc) * scale + int64_t(viewport.translate[k]) * 65536);
            if (k < 2) {
                v.xy[k] = int16_t(screen >> 16);
                v.fraction[k] = uint16_t(screen);
            }
            else v.z = screen < 0 ? uint16_t(screen) : screen;
        }
    }

    // The NoN plane order and fixed-point edge cuts of geometry.c, distance and cut.
    int32_t distance(const Position &v, int plane, int ratio) {
        const int32_t w = v.clip[3];
        if (plane == 5) return w;
        if (plane == 4) return sat32(int64_t(v.clip[2]) - w);
        return sat32(int64_t(v.clip[plane & 1]) + int64_t(w) * ratio);
    }

    void cut(Position &v, Shade &shade, const Position &a, const Shade &sa, const Position &b, const Shade &sb,
             int32_t inside, int32_t outside) {
        const int32_t den = sat32(int64_t(inside) - outside);
        int32_t scale = sat32(int64_t(reciprocal(den)) * (den < 0 ? -2 : 2));
        if (uint32_t(scale) > 65535) scale = 65535;
        const int32_t x = mul(den, scale);
        const int32_t r = reciprocal(x);
        const int32_t inv = mul(r, sat32(4 * (int64_t(65536) - mul(x, r))));
        int32_t t = mul(mul(inside, inv), scale);
        if (t < 1) t = 1;
        if (t > 65535) t = 65535;
        const int64_t keep = 65536 - t;
        for (int i = 0; i < 4; i++) {
            v.clip[i] = sat32(((int64_t(b.clip[i]) * t) >> 16) + ((a.clip[i] * keep) >> 16));
            shade.rgba[i] = uint8_t((sb.rgba[i] * t + sa.rgba[i] * keep) >> 16);
        }
        for (int i = 0; i < 2; i++)
            shade.st[i] = int16_t((sb.st[i] * t + sa.st[i] * keep) >> 16);
    }

    // The major edge in geometry.c, slope(). Its rounding affects the depth along the edge.
    static int32_t majorSlope(int dx, int dy) {
        const int32_t result = mul(dx * 4096, mul(reciprocal(dy), 32));
        int integer = result >> 16;
        if (integer < -257) integer = sat16(2 * integer + 257);
        if (integer > 256) integer = 256;
        return integer * 65536 + uint16_t(result);
    }

    // geometry.c, setup(), lane 7. Setup discards the low 16 bits of the numerators
    // before multiplying by the inverse area. On small overlapping faces this can
    // change which one is visible, even when no draw uses the decal depth test.
    TriangleDepth triangleDepth(const Position &a, const Position &b, const Position &c, bool fine) {
        const Position *lo = a.xy[1] < b.xy[1] ? &a : &b;
        const Position *hi = lo == &a ? &b : &a;
        const Position &top = lo->xy[1] >= c.xy[1] ? c : *lo;
        if (&top != &c) lo = &c;
        const Position &mid = lo->xy[1] < hi->xy[1] ? *lo : *hi;
        const Position &bottom = &mid == lo ? *hi : *lo;
        const int xm = sat16(mid.xy[0] - top.xy[0]), ym = sat16(mid.xy[1] - top.xy[1]);
        const int xb = sat16(bottom.xy[0] - top.xy[0]), yb = sat16(bottom.xy[1] - top.xy[1]);
        const int32_t area = sat32(int64_t(ym) * xb - int64_t(yb) * xm);
        const int32_t r = reciprocal(area);
        const int32_t inv = mul(r, sat32(16 * (int64_t(65536) - mul(area, r))));
        const int64_t zm = sat32(int64_t(mid.z) - top.z);
        const int64_t zb = sat32(int64_t(bottom.z) - top.z);
        const int32_t dx = mul(int32_t((zb * ym - zm * yb) >> 16), inv);
        const int32_t ny = int32_t((zm * xb - zb * xm) >> 16);
        const int32_t dy = mul(ny, inv);
        const int32_t major = majorSlope(xb, yb);
        const int32_t de = mulAccum(dx, major, (int64_t(ny) * inv) >> 16);
        const int32_t fraction = -(top.xy[1] & 3) * 16384;
        const int32_t start = mulAccum(de, fraction, top.z);
        const uint32_t extra = ((uint32_t(de) * uint16_t(fraction)) >> 11) & 31;
        constexpr int scale = 32 * 65536;
        const auto magnitude = [](int32_t slope) {
            const uint16_t dz = uint16_t(mul(slope, scale) >> 16);
            return (dz & 0x8000) ? (dz ^ 0xffff) : int(dz);
        };
        int sum = magnitude(dx) + magnitude(dy);
        uint8_t code = 0;
        while (sum && code < 15) {
            sum >>= 1;
            code++;
        }
        // Evaluate the packed plane at the same quarter-pixel corners as decodeTriangles.
        // Keep the screen position unit used by RSPModifyCS (one depth unit is 1/32 here).
        const float base = mulAccum(start, scale, extra) / 32.0f;
        const float across = mul(dx, scale) / 32.0f;
        const float along = mul(de, scale) / 32.0f;
        const float slope = major / 65536.0f;
        const int64_t offsetX = int64_t((major & ~7) / 4) * (top.xy[1] & 3);
        const float xh = int32_t(top.xy[0] * 16384 - offsetX) / 65536.0f;
        const int yFloor = top.xy[1] >> 2;
        const float intercept = xh - slope * yFloor;
        const auto at = [&](const Position &p) {
            const float y = (p.xy[1] + (fine ? p.fraction[1] / 65536.0f : 0.0f)) * 0.25f;
            const float offset = (p.xy[0] + (fine ? p.fraction[0] / 65536.0f : 0.0f)) * 0.25f - (slope * y + intercept);
            return sat32(int64_t(base + along * (y - yFloor) + across * offset));
        };
        return {{at(a), at(b), at(c)}, code};
    }

    void VertexUnit::geometryMode(uint32_t w0, uint32_t w1) {
        mode = (mode & (w0 & 0xffffff)) | w1;
    }

    void VertexUnit::texture(uint32_t w0, uint32_t w1) {
        texSelection = uint16_t(w0);
        texScale[0] = uint16_t(w1 >> 16);
        texScale[1] = uint16_t(w1);
    }

    // Rule 1: the microcode rotates each light direction into model space, normalises it and keeps three
    // signed bytes.
    void VertexUnit::lightDirection(unsigned record, int dir[3]) const {
        int32_t rotated[3];
        uint32_t length = 0;
        for (unsigned i = 0; i < 3; i++) {
            int64_t sum = 0;
            for (unsigned j = 0; j < 3; j++) {
                sum += int64_t(model[depth][4 * i + j]) * int8_t(light[record][8 + j]) * 256;
            }
            rotated[i] = int32_t(sum >> 16);
            length += uint32_t(mul(rotated[i], rotated[i]));
        }
        const int32_t inv = inverseSqrt(length);
        for (unsigned i = 0; i < 3; i++) {
            dir[i] = sat16(sat32(int64_t(mul(rotated[i], inv)) * 256) >> 16) >> 8;
        }
    }

    // Rule 5: strength = min(1, radius * 2048 / d^2), with the vertex taken back to view space through
    // the light-space scale and only its integer part kept. 16.16, before the clamp.
    // lightView is the part that all lights of a vertex share.
    void VertexUnit::lightView(const int32_t clip[4], int view[3]) const {
        for (unsigned k = 0; k < 3; k++) {
            const int32_t scale = int32_t((uint32_t(lightScale[0][k]) << 16) | lightScale[1][k]);
            const int integer = sat16((clip[k] >> 16) + int16_t(lightScale[2][k]));
            const int32_t shifted = int32_t((uint32_t(integer) << 16) | uint16_t(clip[k]));
            view[k] = mul(shifted, scale) >> 16;
        }
    }

    int VertexUnit::pointStrength(const int view[3], unsigned record) const {
        int64_t distance = 0;
        for (unsigned k = 0; k < 3; k++) {
            const int position = int16_t((light[record][32 + 2 * k] << 8) | light[record][33 + 2 * k]);
            const int delta = sat16(view[k] - position);
            distance += delta * delta;
        }
        return mul(reciprocal(sat32(distance)), light[record][12] * 4096);
    }

    static void transform(int32_t clip[4], const int32_t matrix[16], const Vtx &v) {
        for (unsigned c = 0; c < 4; c++) {
            int64_t sum = matrix[12 + c];
            for (unsigned k = 0; k < 3; k++) {
                sum += int64_t(v.ob[k]) * matrix[4 * k + c];
            }
            const int64_t partial = sum - int64_t(v.ob[2]) * (matrix[8 + c] >> 16) * 65536;
            clip[c] = int32_t((uint32_t(sat32(sum)) & 0xffff0000u) | uint16_t(sat32(partial)));
        }
    }

    // The same product for a corner with a fraction. An in-between picture alone uses it.
    static void transformPoint(int32_t clip[4], const int32_t matrix[16], const int32_t point[3]) {
        for (unsigned c = 0; c < 4; c++) {
            int64_t sum = matrix[12 + c];
            for (unsigned k = 0; k < 3; k++) sum += (int64_t(point[k]) * matrix[4 * k + c]) >> 16;
            clip[c] = sat32(sum);
        }
    }

    const char *VertexUnit::vertices(uint32_t w0, const uint8_t *p, Layout layout, Shade *out, VertexPose pose) {
        const unsigned end = (w0 >> 1) & 127;
        const unsigned count = (w0 >> 12) & 255;
        if (!count || end > 32 || end < count) {
            return "vertex cache range";
        }
        const bool moving = pose.world || pose.projection || pose.points;
        int32_t sample[16];
        if (moving) matrixProduct(sample, pose.world ? pose.world : model[depth],
                                  pose.projection ? pose.projection : proj);
        if (pose.known) {
            // An earlier walk of this task made the shades and passed the tests below.
            memcpy(out, pose.known, count * sizeof(Shade));
            if (!moving) matrixProduct(sample, model[depth], proj);
            for (unsigned i = 0; i < count; i++) {
                Position &v = position[end - count + i];
                if (pose.points) transformPoint(v.clip, sample, pose.points + 3 * i);
                else transform(v.clip, sample, readVertex(p + 16 * i, layout));
                project(v);
            }
            return nullptr;
        }
        const bool lit = (mode & GeometryLighting) != 0;
        const bool textureGen = lit && (mode & GeometryTextureGen);
        const bool actor = (ucode & 4) == 0;
        const bool pointNL = actor && (mode & GeometryPointNL);
        // Rule 7: the BS builds add the lights to colour times ambient. The actor build does so only
        // without bit 0x400000.
        const bool additive = (ucode & 1) && !pointNL;
        if (lit && (!lights || lights > MaxLights || !(lights & 1))) {
            return "light count";
        }
        if (textureGen && (mode & GeometryTextureGenLinear)) {
            return "generated coordinate mode";
        }

        int dir[MaxLights + 3][3] = {};
        if (lit && (actor || textureGen)) {
            const unsigned directions = actor ? lights + 2 : 2;
            for (unsigned i = 0; i < directions; i++) {
                lightDirection(i, dir[i]);
            }
        }

        matrixProduct(combined, model[depth], proj);
        for (unsigned i = end - count; i < end; i++, p += 16) {
            const Vtx v = readVertex(p, layout);
            Shade &shade = out[i - (end - count)];
            memcpy(shade.rgba, v.cn, 4);
            // Rule 2: the normal's x and y come from the normals block by cache slot, its z from the low
            // byte of Vtx.flag.
            int normal[3] = { normals[2 * i], normals[2 * i + 1], int8_t(v.flag & 0xff) };
            auto &clip = position[i].clip;
            // Point lighting uses the real pose even on a moving sample.
            transform(clip, combined, v);
            if (!moving) project(position[i]);
            // Rule 3: bit 7 of the high byte of Vtx.flag keeps the vertex colour.
            if (lit && !(v.flag & 0x8000)) {
                const unsigned directional = lights + 1;
                const unsigned ambient = lights + 2;
                // Rule 6: the BG builds have no directional term.
                const int dot = actor ? normalDot(normal, dir[directional]) : 0;
                // The unsigned dot product saturates to 0xFFFF. The colour multiply reads that lane as -1.
                const int diffuse = dot < 0 ? 0 : dot >= 16384 ? -1 : 2 * dot;
                int intensity[3];
                for (unsigned k = 0; k < 3; k++) {
                    int base = light[ambient][k] * 128;
                    if (additive) {
                        // Rule 7: VMULU of the ambient and the vertex colour, both bytes << 7
                        // (build 1 0x1418, build 5 0x13E8).
                        base = int((int64_t(v.cn[k]) * 128 * base * 2 + 32768) >> 16);
                    }
                    // The actor builds scale by 0x7FFF and add the directional light (VMULF, VMACF).
                    intensity[k] = actor ? sat16(int32_t((int64_t(base) * 65534 + 32768 +
                        int64_t(light[directional][k]) * 256 * diffuse) >> 16)) : base;
                }

                // Rule 5: point lights, two at a time, below the directional light.
                int view[3];
                if (directional > 2) lightView(clip, view);
                for (unsigned record = directional; record > 2;) {
                    int contribution[3] = {};
                    for (unsigned pair = 0; pair < 2; pair++) {
                        record--;
                        const int strength = pointStrength(view, record);
                        int nl = 32768;
                        // Rule 4: bit 0x400000 gives a point light an N.L factor with its own direction.
                        if (pointNL) {
                            const int pointDot = normalDot(normal, dir[record]) * 2;
                            nl = pointDot < 0 ? 0 : pointDot > 32767 ? 32767 : pointDot;
                        }
                        for (unsigned k = 0; k < 3; k++) {
                            const int max = light[record][k] * 128;
                            int amount = int((int64_t(max) * strength) >> 16);
                            if (amount > max) {
                                amount = max;
                            }
                            contribution[k] += amount * nl;
                        }
                    }
                    for (unsigned k = 0; k < 3; k++) {
                        intensity[k] = pointNL ?
                            sat16(int32_t((int64_t(intensity[k]) * 32767 + contribution[k] + 16384) >> 15)) :
                            sat16(intensity[k] + ((contribution[k] + 16384) >> 15));
                    }
                }

                // Rule 1: shade = colour times light, alpha the vertex alpha. Rule 7 skips the multiply.
                for (unsigned k = 0; k < 3; k++) {
                    // SUV keeps the low byte of each lane >> 7, also of a negative lane.
                    if (additive) {
                        shade.rgba[k] = uint8_t(intensity[k] >> 7);
                    }
                    else {
                        shade.rgba[k] = uint8_t((v.cn[k] * intensity[k] + 128) >> 15);
                    }
                }
            }

            // Rule 6: the BG builds take the texture generation normal from Vtx.cn.
            if (textureGen && !actor) {
                for (unsigned c = 0; c < 3; c++) {
                    normal[c] = int8_t(v.cn[c]);
                }
            }

            // Rule 8: s from look-at x, t from look-at y, with no flip.
            for (unsigned k = 0; k < 2; k++) {
                int raw = v.tc[k];
                if (textureGen) {
                    raw = 16384 + (sat16(normalDot(normal, dir[k]) * 2) >> 1);
                }
                shade.st[k] = int16_t((raw * int32_t(texScale[k])) >> 16);
            }
            if (moving) {
                if (pose.points) transformPoint(clip, sample, pose.points + 3 * (i - (end - count)));
                else transform(clip, sample, v);
                project(position[i]);
            }
        }

        if (pose.keep) memcpy(pose.keep, out, count * sizeof(Shade));
        return nullptr;
    }
}
