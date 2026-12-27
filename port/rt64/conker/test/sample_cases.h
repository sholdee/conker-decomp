// Included by the GPU-free GBI probe.
#pragma once
#include "../rt64_conker_sample.h"
#include "../rt64_conker_decal.h"
#include "gbi/rt64_gbi_conker.h"
#include <cmath>
#include <array>
#include <string>
#include <limits>
#include <random>
#include <thread>
#include <vector>

namespace {
    using namespace RT64;

    // Use the real GBI1 memory layout. Only the test process sees these bytes.
    struct Packet {
        std::vector<uint32_t> words;
        std::vector<uint8_t> bytes;
        std::vector<ConkerMatrix> matrices;
        std::vector<ConkerGroup> groups;
        std::vector<ConkerSprite> sprites;
        std::vector<ConkerAnchor> anchors;
        ConkerSpriteView spriteViews[4]{};
        std::vector<ConkerPoints> points;
        std::vector<ConkerPointStrip> strips;
        std::vector<ConkerSlide> slides;
        uint32_t data = 0;

        void emit(uint32_t w0, uint32_t w1) {
            words.push_back(w0);
            words.push_back(w1);
        }

        uint32_t address() const { return 0x500000 + uint32_t(bytes.size()); }

        void half(int x) {
            bytes.push_back(uint8_t(x >> 8));
            bytes.push_back(uint8_t(x));
        }

        void matrix(uint32_t flags, uint32_t id, std::array<int32_t, 16> m) {
            ConkerMatrix tag{};
            tag.command.index = uint32_t(words.size()/2);
            matrices.push_back(tag);
            ConkerGroup g{};
            g.id = id;
            groups.push_back(g);
            emit(0xda380000 | flags, address());
            for (int v : m) half(v >> 16);
            for (int v : m) half(v);
        }

        void setInteger(size_t index, unsigned element, int value) {
            const size_t command = matrices.at(index).command.index;
            const size_t offset = words.at(2*command+1) - 0x500000 + element*2;
            bytes.at(offset) = uint8_t(value >> 8);
            bytes.at(offset+1) = uint8_t(value);
        }

        void vertex(int x, int y, int z, int s = 32, int t = 64) {
            half(x); half(y); half(z); half(0);
            half(s); half(t);
            bytes.insert(bytes.end(), {20, 30, 40, 255});
        }

        void begin(const char *path) {
            std::ifstream rom(path, std::ios::binary);
            auto copy = [&](unsigned offset, unsigned size) {
                rom.seekg(0x2d4b0 + offset);
                for (unsigned i = 0; i < size; i++) bytes.push_back(uint8_t(rom.get()));
                require(bool(rom), "US microcode read");
            };
            copy(0x4560, 0x1510);
            data = address();
            copy(0x10460, 0x800);
            emit(0xff10013f, 0x100000);
            emit(0xfe000000, 0x300000);
            emit(0xed000000, (1280 << 12) | 960);
            emit(0xef000000, 0x30);
            emit(0xd9000000, 1);
            emit(0xdb0e0000, 65535);
            emit(0xdc080008, address());
            for (int i : {640,480,511,0,640,480,511,0}) half(i);
        }

        static constexpr int one = 65536;
        static std::array<int32_t,16> translate(int x, int z) {
            return {one,0,0,0, 0,one,0,0, 0,0,one,0, x*one,0,z*one,one};
        }

        void perspective(int camera, int parent) {
            matrix(7, 10, {one,0,0,0, 0,one,0,0, 0,0,-one,-one, 0,0,-2*one,0});
            matrices.back().source = SIDE_PROJECTION;
            matrix(5, 10, translate(camera, -16));
            matrices.back().source = SIDE_VIEW;
            matrix(3, 11, translate(parent, 0));
            matrices.back().source = SIDE_ACTOR;
            parentTriangle();
        }

        // The silhouette of a shadow: the light has no group, and the bone has its own.
        void silhouette(int light, int parent, ConkerSource source = SIDE_SHADOW) {
            matrix(7, 0, {one,0,0,0, 0,one,0,0, 0,0,-one,-one, light*one,0,14*one,16*one});
            matrices.back().source = source;
            matrix(3, 12, translate(parent, 0));
            matrices.back().source = SIDE_ACTOR;
            parentTriangle();
        }

        // Lighting with two point lights, 50 units left and right of the camera's axis, a directional light and an
        // ambient light. Without normals, only the ambient and the point lights count.
        void lights() {
            emit(0xd9ffffff, 0x20000);
            emit(0xdb020000, 3 * 48);
            emit(0xdb100000, 0x00010001); // a light-space scale of one
            emit(0xdb100004, 0x00010000);
            for (uint32_t at : {0x10, 0x14, 0x20, 0x24}) emit(0xdb100000 | at, 0); // no fraction and no offset
            const uint32_t table = address();
            for (int record = 0; record < 6; record++) {
                const bool point = record == 2 || record == 3;
                uint8_t bytesOf[48] = {uint8_t(point ? 250 : 40), uint8_t(record == 3 ? 200 : 40), uint8_t(record == 2 ? 200 : 40)};
                if (point) {
                    bytesOf[12] = 1; // the reach: strength 2048 / distance^2
                    bytesOf[32] = record == 2 ? 0 : 0xff; // x, 50 or -50
                    bytesOf[33] = record == 2 ? 50 : 206;
                    bytesOf[37] = 14; // z
                }
                bytes.insert(bytes.end(), bytesOf, bytesOf + 48);
            }
            emit(0xdc88000a, table); // 144 bytes at 0, then 144 at 144
            emit(0xdc88120a, table + 144);
        }

        void parentTriangle() {
            emit(0x01003006, address());
            vertex(0,0,0); vertex(3,1,0,160,96); vertex(1,3,0,64,224);
            emit(0x05000204, 0);
        }

        void otherTriangle() {
            emit(0x01003006, address());
            vertex(-4,0,0); vertex(-3,1,3); vertex(-1,3,5);
            emit(0x05000204, 0);
        }

        // Fill one 64x64 I8 image, as the game draws a shadow map.
        void image(uint32_t address) {
            emit(0xff88003f, address);
            emit(0xed000000, (256 << 12) | 256);
            emit(0xef300000, 0);
            emit(0xf7000000, 0xffffffff);
            emit(0xf60fc0fc, 0);
            emit(0xe7000000, 0);
        }

        void screen() {
            emit(0xff10013f, 0x100000);
            emit(0xed000000, (1280 << 12) | 960);
            emit(0xef000000, 0x30);
            emit(0xfcffffff, 0xfffcf279); // the texture alone
        }

        // Load the image and sample it with a tile that starts at s.
        void sample(uint32_t address, uint32_t s) {
            emit(0xfd88003f, address);
            emit(0xf5881000, 0x07000000);
            emit(0xe6000000, 0);
            emit(0xf4000000, 0x070fc0fc);
            emit(0xf5881000, 0x00018060);
            emit(0xf2000000 | s << 14, (s + 63) << 14 | 0xfc);
            emit(0xd7000002, 0xffffffff);
        }

        // The game's softening copy of a 64x64 I8 image onto the color image (shadow_renderSilhouette): the
        // average filter and a rectangle that starts half a texel away.
        void soften(uint32_t address) {
            emit(0xef003c3f, 0x0f0a4000);
            emit(0xfcffffff, 0xfffcf279);
            sample(address, 0);
            emit(0xe40fc0fc, 0);
            emit(0xe1000000, 0x00100010);
            emit(0xf1000000, 0x04000400);
        }

        // A 63x63 rectangle with tile 0, from the start of the tile.
        void rectangle() {
            emit(0xe40fc0fc, 0);
            emit(0xe1000000, 0);
            emit(0xf1000000, 0x04000400);
        }

        // The late look: a face of the world and the same face of the sky, both far away, in a steep view from the
        // side of the player. The game turns the world by the yaw offset about the axis of the eye (viewmatrix.c), but the sky
        // about the axis of the world (sky.c), so the two views are not equal. Degrees. Without a pair, the sky has no group.
        // With a HUD, a third face has a level view without a place, which is also the direction of the player at yaw 0.
        void steepSky(double yaw, double pitch, double offset, bool paired = true, bool hud = false) {
            using Turn = std::array<double, 9>;
            const auto about = [](int axis, double degrees) {
                const double a = degrees * 3.14159265358979323846 / 180, c = std::cos(a), s = std::sin(a);
                return axis ? Turn{c,0,-s, 0,1,0, s,0,c} : Turn{1,0,0, 0,c,s, 0,-s,c};
            };
            const auto times = [](const Turn &x, const Turn &y) {
                Turn m{};
                for (int k = 0; k < 27; k++) m[k/9*3 + k%3] += x[k/9*3 + k/3%3] * y[k/3%3*3 + k%3];
                return m;
            };
            const auto fixed = [](double x) { return int32_t(std::lround(x * one)); };
            const Turn world = times(times(about(1, yaw), about(0, pitch)), about(1, offset));
            const Turn sky = times(about(1, yaw + offset), about(0, pitch));
            const auto face = [&] {
                emit(0x01003006, address());
                vertex(0,-3000,-6000); vertex(1000,-3000,-6000); vertex(0,-4000,-6000);
                emit(0x05000204, 0);
            };
            matrix(7, 10, {one,0,0,0, 0,one,0,0, 0,0,-one,-one, 0,0,-2*one,0});
            matrices.back().source = SIDE_PROJECTION;
            std::array<int32_t,16> m{};
            for (int k = 0; k < 9; k++) m[k/3*4 + k%3] = fixed(world[k]);
            m[15] = one;
            matrix(5, 10, m);
            matrices.back().source = SIDE_VIEW;
            matrix(3, 11, translate(0, 0));
            matrices.back().source = SIDE_ACTOR;
            face();
            for (int i = 0; i < 3; i++) m[4*i + 2] = m[4*i + 3] = -fixed(sky[3*i + 2]);
            for (int i = 0; i < 3; i++) for (int j = 0; j < 2; j++) m[4*i + j] = fixed(sky[3*i + j]);
            m[14] = -2*one;
            m[15] = 0;
            matrix(7, paired ? 12 : 0, m);
            matrices.back().source = SIDE_SKY;
            for (int k = 0; k < 9; k++) groups.back().rotation[k] = float(sky[k]);
            matrix(3, 0, translate(0, 0));
            face();
            if (hud) {
                matrix(7, 30, {8,0,0,0, 0,8,0,0, 0,0,8,0, 0,0,0,one});
                matrix(3, 0, translate(0, 0));
                face();
            }
            end();
        }

        void end() {
            emit(0xe9000000, 0);
            emit(0xdf000000, 0);
        }

        // Two faces of less than a quarter pixel each, through a projection of 1/65536. On the console's quarter
        // pixels the first has no area: its corners lie on one diagonal, at different depths. The second has area
        // there, but its corners with their fractions wind the other way. Its corners also have different depths.
        // A cull above zero (0x200 front, 0x400 back) is added to the geometry mode before the faces. With mirror,
        // the second face's last two corners are exchanged, so it faces the other way.
        // With neighbours, each face has a large face on two of its edges, one on either side, so that the faces fill
        // a crack.
        // Shift moves the second face right by that many model units (1024 is ten quarter pixels, the fractions stay).
        void tiny(const char *path, uint32_t cull = 0, bool mirror = false, bool neighbours = false, int shift = 0) {
            begin(path);
            if (cull) emit(0xd9ffffff, cull);
            matrix(7, 10, {1,0,0,0, 0,1,0,0, 0,0,4096,0, 0,0,0,one});
            matrix(3, 11, translate(0, 0));
            emit(neighbours ? 0x0100a014 : 0x0100600c, address());
            vertex(1055,1434,0); vertex(1198,1570,8); vertex(1280,1748,-8);
            vertex(1116 + shift,1242,0); vertex(1132 + shift,1358,8); vertex(1029 + shift,1222,-8);
            if (neighbours) { vertex(4000,0,0); vertex(-2000,3000,0); vertex(4000,1300,0); vertex(-2000,1300,0); }
            emit(0x05000204, 0);
            emit(mirror ? 0x05060a08 : 0x0506080a, 0);
            if (neighbours) {
                emit(0x0500020c, 0);
                emit(0x0502040e, 0);
                emit(0x05060810, 0);
                emit(0x05080a12, 0);
            }
            end();
        }

        // Through the same projection (a quarter pixel is about 102 model units across and 137 down): a long quad
        // whose four corners lie in one row of quarter pixels, as an object seen exactly edge-on at camera height.
        void sheet(const char *path) {
            begin(path);
            matrix(7, 10, {1,0,0,0, 0,1,0,0, 0,0,4096,0, 0,0,0,one});
            matrix(3, 11, translate(0, 0));
            emit(0x01004008, address());
            vertex(-30000,-10,0); vertex(30000,-40,0); vertex(30000,-70,0); vertex(-30000,-60,0);
            emit(0x05000204, 0);
            emit(0x05000406, 0);
            end();
        }

        // The sheet with a large face on one long side only (BELOW), or on both (BOTH): the last face or faces.
        // XY gives other corners: the four of the sheet, the one below, the one above.
        enum Sides { BELOW, BOTH };
        using SheetCorners = std::array<std::array<int, 2>, 6>;
        static constexpr SheetCorners sheetCorners = {{{-30000,-10}, {30000,-40}, {30000,-70}, {-30000,-60}, {0,-20000}, {0,20000}}};
        void sheetBy(const char *path, Sides sides, const SheetCorners &xy = sheetCorners) {
            begin(path);
            matrix(7, 10, {1,0,0,0, 0,1,0,0, 0,0,4096,0, 0,0,0,one});
            matrix(3, 11, translate(0, 0));
            emit(sides == BOTH ? 0x0100600c : 0x0100500a, address());
            for (unsigned k = 0; k < (sides == BOTH ? 6u : 5u); k++) vertex(xy[k][0], xy[k][1], 0);
            emit(0x05000204, 0);
            emit(0x05000406, 0);
            emit(0x05060408, 0);
            if (sides == BOTH) emit(0x0500020a, 0);
            end();
        }

        // A sliver of the same kind between two large faces: it shares one long edge with each. With the console's
        // quarter-pixel corners all three faces meet without a gap. Drawn first or last.
        // Faces from a corner list and a triangle list, through the projection of the sheet. Corner k is vertex k (at
        // most 32), and a triangle (a, b, c) is one G_TRI1.
        // A grid of w x h cells through the projection of the sheet. Each cell loads its four corners (quarter pixels
        // from at(i, j), the cell's corners (i, j), (i + 1, j), (i + 1, j + 1) and (i, j + 1)) and draws two faces.
        template <class At>
        void cells(const char *path, unsigned w, unsigned h, At at) {
            begin(path);
            matrix(7, 10, {1,0,0,0, 0,1,0,0, 0,0,4096,0, 0,0,0,one});
            matrix(3, 11, translate(0, 0));
            for (unsigned j = 0; j < h; j++) {
                for (unsigned i = 0; i < w; i++) {
                    emit(0x01004008, address());
                    for (const auto &[a, b] : std::array<std::array<unsigned, 2>, 4>{{{{i, j}}, {{i + 1, j}}, {{i + 1, j + 1}}, {{i, j + 1}}}}) {
                        const std::array<double, 2> q = at(a, b);
                        vertex(int(std::lround((q[0] - 640) * 102.4)), int(std::lround((480 - q[1]) * 136.533)), 0);
                    }
                    emit(0x05000204, 0);
                    emit(0x05000406, 0);
                }
            }
            end();
        }

        // With cull, the triangles from firstCulled on are drawn with that cull mode. With scale, x and y are scaled
        // (the sheet's projection times scale: corners reach past the screen, so the RSP clips them).
        void mesh(const char *path, const std::vector<std::array<int, 2>> &xy, const std::vector<std::array<unsigned, 3>> &tris,
                  uint32_t cull = 0, size_t firstCulled = 0, int32_t scale = 1) {
            begin(path);
            matrix(7, 10, {scale,0,0,0, 0,scale,0,0, 0,0,4096,0, 0,0,0,one});
            matrix(3, 11, translate(0, 0));
            const unsigned n = unsigned(xy.size());
            emit(0x01000000u | n << 12 | 2 * n, address());
            for (const auto &c : xy) vertex(c[0], c[1], 0);
            for (size_t i = 0; i < tris.size(); i++) {
                if (cull && i == firstCulled) emit(0xd9ffffff, cull);
                const auto &t = tris[i];
                emit(0x05000000u | (2 * t[0]) << 16 | (2 * t[1]) << 8 | 2 * t[2], 0);
            }
            end();
        }

        void crack(const char *path, bool sliverLast) {
            begin(path);
            matrix(7, 10, {1,0,0,0, 0,1,0,0, 0,0,4096,0, 0,0,0,one});
            matrix(3, 11, translate(0, 0));
            emit(0x0100500a, address());
            vertex(-30000,-10,0); vertex(30000,-40,0); vertex(30000,-70,0); vertex(0,20000,0); vertex(0,-20000,0);
            if (!sliverLast) emit(0x05000204, 0);
            emit(0x05000206, 0);
            emit(0x05000408, 0);
            if (sliverLast) emit(0x05000204, 0);
            end();
        }

        // Faces that write depth: a base, a neighbour, and the base again with the other winding (the second draw of
        // a culled face). Then decal faces: the twin of the base with its corners turned, a face that no earlier face
        // matches, and a second twin of the base.
        // With inFront, the fourth corner lies on the second, nearer: the second face has the base's screen corners at
        // another depth.
        // With level, the second corner is at the height of the first, (3,0,3).
        void twins(const char *path, uint32_t decalMode = 0xc10, bool inFront = false, bool level = false) {
            begin(path);
            matrix(7, 10, {4096,0,0,0, 0,4096,0,0, 0,0,4096,0, 0,0,0,one});
            matrix(3, 11, translate(0, 0));
            emit(0x01004008, address());
            vertex(0,0,0); vertex(3,level ? 0 : 1,3); vertex(1,3,5);
            if (inFront) vertex(3,1,1);
            else vertex(-1,-2,1);
            emit(0x05000204, 0);
            emit(0x05000406, 0);
            emit(0x05020004, 0);
            emit(0xef000000, decalMode); // compare with decal depth (0xc14: with the primitive depth)
            emit(0x05020400, 0);
            emit(0x05000206, 0);
            emit(0x05000204, 0);
            end();
        }

        // Flat faces 45 pixels long, from a third of a pixel to 5 pixels high, far apart, on steep depth planes. The
        // last one has a base with the same corners before it. The upper corner of each face has a matrix of its own,
        // which moves it up by rise. With turned, the faces have the other winding.
        static constexpr int thinHeights[] = {200, 240, 280, 320, 400, 800, 3000, 240};
        void thinDecals(const char *path, uint32_t mode, int rise = 0, bool turned = false) {
            begin(path);
            matrix(7, 10, {1,0,0,0, 0,1,0,0, 0,0,4096,0, 0,0,0,one});
            matrices.back().source = SIDE_PROJECTION;
            matrix(3, 11, translate(0, 0));
            matrices.back().source = SIDE_ACTOR;
            emit(0x01000000 | (16 << 12) | (16 << 1), address());
            for (int i = 0; i < 8; i++) {
                vertex(-10000, 7000 * i - 28000, 0);
                vertex(10000, 7000 * i - 28000, 0);
            }
            matrix(3, 12, {one,0,0,0, 0,one,0,0, 0,0,one,0, 0,rise*one,0,one});
            matrices.back().source = SIDE_ACTOR;
            emit(0x01000000 | (8 << 12) | (24 << 1), address());
            for (int i = 0; i < 8; i++) vertex(300, 7000 * i - 28000 + thinHeights[i], 6);
            const auto face = [&](uint32_t i) {
                const uint32_t a = 4 * i + (turned ? 2 : 0), b = 4 * i + (turned ? 0 : 2);
                emit(0x05000000 | a << 16 | b << 8 | (32 + 2 * i), 0);
            };
            face(7);
            emit(0xef000000, mode);
            for (uint32_t i = 0; i < 8; i++) face(i);
            end();
        }

        // Three flat faces: one exactly half a pixel high and one of 0.39 pixels, both on steep depth planes, and one
        // of 0.39 pixels with one depth. With over, two faces instead: the second one again, and a wide one with one
        // depth that lies over it. With quarter, one face of exactly a quarter pixel and one a little lower. The
        // viewport has 128 pixels on each side of its centre, so 256 units are exactly half a pixel. The division makes
        // 1 to 0 and 257 to 256.
        void thinMarks(const char *path, uint32_t mode, bool over = false, bool quarter = false) {
            begin(path);
            emit(0xdc080008, address());
            for (int i : {640,512,511,0, 640,480,511,0}) half(i);
            matrix(7, 10, {1,0,0,0, 0,1,0,0, 0,0,4096,0, 0,0,0,one});
            matrix(3, 11, translate(0, 0));
            emit(0x0100c018, address());
            const auto corners = [&](int y, int height, int z) {
                vertex(-10000, y, 0); vertex(10000, y, 0); vertex(300, y + height, z);
            };
            corners(1, quarter ? 128 : 256, 6);
            corners(8000, quarter ? 127 : 200, 6);
            corners(-8000, 200, 0);
            corners(7000, 3000, 0);
            emit(0xef000000, mode);
            if (!over) emit(0x05000204, 0);
            emit(0x0506080a, 0);
            if (!quarter) emit(over ? 0x05121416 : 0x050c0e10, 0);
            end();
        }

        // Two narrow faces at an angle, 3 pixels long, on steep depth planes: a small object, so edgeOn keeps them.
        // With line, a narrow face 60 pixels long on their common edge instead. All three together are a line, and
        // edgeOn leaves them out.
        void thinCorner(const char *path, uint32_t mode, bool line = false) {
            begin(path);
            matrix(7, 10, {1,0,0,0, 0,1,0,0, 0,0,4096,0, 0,0,0,one});
            matrix(3, 11, translate(0, 0));
            emit(0x0100500a, address());
            vertex(-1350, 0, 0); vertex(0, 0, 0); vertex(70, 85, 6); vertex(0, 1640, 0); vertex(0, 32000, 0);
            emit(0xef000000, mode);
            if (!line) emit(0x05000204, 0);
            emit(line ? 0x05020408 : 0x05020406, 0);
            end();
        }

        // The edge-on sheet as two bases, then the same two faces as decals. Above 1x edgeOn leaves all four out.
        void edgeOnTwins(const char *path) {
            begin(path);
            matrix(7, 10, {1,0,0,0, 0,1,0,0, 0,0,4096,0, 0,0,0,one});
            matrix(3, 11, translate(0, 0));
            emit(0x01004008, address());
            vertex(-30000,-10,0); vertex(30000,-40,0); vertex(30000,-70,0); vertex(-30000,-60,0);
            emit(0x05000204, 0);
            emit(0x05000406, 0);
            emit(0xef000000, 0xc10);
            emit(0x05000204, 0);
            emit(0x05000406, 0);
            end();
        }

        // The second face of the tiny packet (its corners with their fractions wind the other way) with a cull,
        // as a base, then as a decal. Above 1x each is drawn in both windings. Without based, only the decal.
        void tinyTwins(const char *path, uint32_t cull, bool based = true) {
            begin(path);
            emit(0xd9ffffff, cull);
            matrix(7, 10, {1,0,0,0, 0,1,0,0, 0,0,4096,0, 0,0,0,one});
            matrix(3, 11, translate(0, 0));
            emit(0x0100600c, address());
            vertex(1055,1434,0); vertex(1198,1570,8); vertex(1280,1748,-8);
            vertex(1116,1242,0); vertex(1132,1358,8); vertex(1029,1222,-8);
            if (based) emit(0x0506080a, 0);
            emit(0xef000000, 0xc10);
            emit(0x0506080a, 0);
            end();
        }

        // The strip between two drawn faces of sheetBy(BOTH): its two faces are left out first, and come back when the
        // drawn faces follow. Then the two strip faces again as decals.
        // With twice, the strip is drawn again as bases after the drawn faces, before the decals.
        // With decalsFirst, the decals follow the strip at once, and the drawn faces come last: the faces that give
        // the strip its two sides come after its decals.
        void restoredTwins(const char *path, bool twice = false, bool decalsFirst = false) {
            begin(path);
            matrix(7, 10, {1,0,0,0, 0,1,0,0, 0,0,4096,0, 0,0,0,one});
            matrix(3, 11, translate(0, 0));
            emit(0x0100600c, address());
            for (const auto &c : sheetCorners) vertex(c[0], c[1], 0);
            emit(0x05000204, 0);
            emit(0x05000406, 0);
            const auto decals = [&]() {
                emit(0xef000000, 0xc10);
                emit(0x05000204, 0);
                emit(0x05000406, 0);
            };
            if (decalsFirst) decals();
            emit(0x05060408, 0);
            emit(0x0500020a, 0);
            if (twice) {
                emit(0x05000204, 0);
                emit(0x05000406, 0);
            }
            if (!decalsFirst) decals();
            end();
        }

        // Corners (x, y, depth) through the projection of the twin packet, the base faces, then the decal faces. With
        // baseCull, the bases are drawn with that cull mode, and the decals without a cull.
        void twinMesh(const char *path, const std::vector<std::array<int, 3>> &corners,
                      const std::vector<std::array<unsigned, 3>> &bases, const std::vector<std::array<unsigned, 3>> &decals,
                      uint32_t baseCull = 0, int32_t scale = 4096) {
            begin(path);
            matrix(7, 10, {scale,0,0,0, 0,scale,0,0, 0,0,4096,0, 0,0,0,one});
            matrix(3, 11, translate(0, 0));
            const unsigned n = unsigned(corners.size());
            emit(0x01000000u | n << 12 | 2 * n, address());
            for (const auto &c : corners) vertex(c[0], c[1], c[2]);
            const auto tri = [&](const std::array<unsigned, 3> &t) { emit(0x05000000u | (2 * t[0]) << 16 | (2 * t[1]) << 8 | 2 * t[2], 0); };
            if (baseCull) emit(0xd9ffffff, baseCull);
            for (const auto &t : bases) tri(t);
            if (baseCull) emit(0xd9000000 | (~baseCull & 0xffffff), 0);
            emit(0xef000000, 0xc10);
            for (const auto &t : decals) tri(t);
            end();
        }

        // Sixteen bases, each with a decal over it. Base 16 overlaps base 1 on screen. The other bases lie apart. Two
        // vertex loads of 8 groups: the bases, then the decals, then the normal mode again. With stacked, each base
        // lies 64 units right of the one before, so that all sixteen overlap.
        void manyTwins(const char *path, bool stacked = false) {
            begin(path);
            matrix(7, 10, {1,0,0,0, 0,1,0,0, 0,0,4096,0, 0,0,0,one});
            matrix(3, 11, translate(0, 0));
            for (int load = 0; load < 2; load++) {
                emit(0x01018030, address());
                for (int k = 0; k < 8; k++) {
                    const int g = load * 8 + k;
                    const int x = stacked ? -32000 + g * 64 : g == 15 ? -31700 : -32000 + g * 4000;
                    const int y = !stacked && g == 15 ? 300 : 0;
                    vertex(x, y, 0); vertex(x + 1500, y, 0); vertex(x, y + 1500, 0);
                }
                for (int k = 0; k < 8; k++) emit(0x05000000 | (6 * k) << 16 | (6 * k + 2) << 8 | (6 * k + 4), 0);
                emit(0xef000000, 0xc10);
                for (int k = 0; k < 8; k++) emit(0x05000000 | (6 * k) << 16 | (6 * k + 2) << 8 | (6 * k + 4), 0);
                emit(0xef000000, 0x30);
            }
            end();
        }

        // Sixteen bases in a half fan around one corner, each with a decal over it. Neighbours share an edge and all
        // share the centre, but no two overlap.
        void fanTwins(const char *path) {
            begin(path);
            matrix(7, 10, {1,0,0,0, 0,1,0,0, 0,0,4096,0, 0,0,0,one});
            matrix(3, 11, translate(0, 0));
            emit(0x01012024, address());
            vertex(0, 0, 0);
            for (int k = 0; k <= 16; k++) {
                const double a = k * 3.14159265358979323846 / 16;
                vertex(int(std::lround(20000 * std::cos(a))), int(std::lround(20000 * std::sin(a))), 0);
            }
            for (int k = 0; k < 16; k++) emit(0x05000000 | (2 * (k + 1)) << 8 | (2 * (k + 2)), 0);
            emit(0xef000000, 0xc10);
            for (int k = 0; k < 16; k++) emit(0x05000000 | (2 * (k + 1)) << 8 | (2 * (k + 2)), 0);
            emit(0xef000000, 0x30);
            end();
        }

        void synthetic(const char *path, bool current) {
            begin(path);
            const int direction = current ? 1 : -1;
            const int lens = current ? 4096 : 8192;
            matrix(7, 10, {lens,0,0,0, 0,4096,0,0, 0,0,4096,0, 0,0,0,one});
            matrices.back().source = SIDE_PROJECTION;
            matrix(5, 10, translate(direction, 0));
            matrix(3, 11, translate(2*direction, 0));
            emit(0x01004008, address());
            vertex(0,0,0); vertex(3,1,3); vertex(1,3,5); vertex(-1,-2,1);
            emit(0x05000204, 0);
            emit(0xef000000, 0xc10); // compare with decal depth
            emit(0x05000406, 0);
            emit(0x02180000, (400 << 16) | 360);
            emit(0x021c0000, 0x01230000);
            emit(0x02140000, (96 << 16) | 128);
            emit(0x02100000, 0xaabbccdd);
            emit(0xd9000000, 0); // retain the explicit depth
            emit(0x05000204, 0);
            // A sky load contains the product of the rotation and lens.
            const int c = current ? 1 : 0, s = 1-c;
            matrix(7, 12, {c*lens,s*4096,0,0, -s*lens,c*4096,0,0, 0,0,4096,0, 0,0,0,one});
            matrices.back().source = SIDE_SKY;
            float *r = groups.back().rotation;
            r[0] = r[4] = float(c);
            r[1] = float(s);
            r[3] = float(-s);
            r[8] = 1;
            matrix(3, 0, translate(0, 0));
            emit(0x01003006, address());
            vertex(0,0,0); vertex(3,1,3); vertex(1,3,5);
            emit(0x05000204, 0);
            // NoN clips at W = 0. All three W are negative at the
            // destination. At half weight only the last one is negative.
            emit(0xef000000, 0x30);
            emit(0xd9000000, 1);
            matrix(7, 20, {16384,0,0,0, 0,16384,0,0, 0,0,0,one, 0,0,-one,0});
            matrix(3, 21, translate(0, current ? -4 : 8));
            emit(0x01003006, address());
            vertex(-2,1,1); vertex(2,1,2); vertex(0,-2,-3);
            emit(0x05000204, 0);
            end();
        }

        // This control uses the existing screen path and never calls SamplePair.
        // A scale above zero sets RT64's resolution multiplier, with the manual resolution unless manual is false.
        // An image above zero is the color image (address, width and size) that the draw goes to.
        // A target with a height is the picture of wide play (UserConfiguration::conkerTarget).
        struct Image { uint32_t address, width; uint8_t siz; };
        // With more, the list adds its faces to the picture that is already in the workload.
        void draw(Conker::SampleTask *task, WorkloadQueue &queue, std::vector<uint8_t> &ram,
                  bool wide = false, uint32_t index = 0, double scale = 0, Image image = {}, bool manual = true,
                  WideAspect target = {}, bool more = false) const {
            auto &work = queue.workloads[index];
            queue.writeCursor = index;
            if (!more) work.begin(index);
            uint32_t mi = 0;
            State state(ram.data(), &mi, []{});
            Interpreter interpreter;
            EmulatorConfiguration config{};
            UserConfiguration user{};
            if (scale > 0) {
                user.resolution = manual ? UserConfiguration::Resolution::Manual : UserConfiguration::Resolution::WindowIntegerScale;
                user.resolutionMultiplier = scale;
            }
            if (target.height) {
                user.aspectRatio = UserConfiguration::AspectRatio::Expand;
                user.conkerTarget = target;
            }
            EnhancementConfiguration enhancements{};
            state.ext = {};
            state.ext.interpreter = &interpreter;
            state.ext.emulatorConfig = &config;
            state.ext.userConfig = &user;
            state.ext.enhancementConfig = &enhancements;
            state.ext.workloadQueue = &queue;
            state.rdramCheckPending = false;
            interpreter.setup(&state);
            state.rdp->setGBI();
            auto &rsp = *state.rsp;
            rsp.conkerScreen = true;
            auto &active = rsp.conkerGroups;
            active = {};
            auto *list = reinterpret_cast<DisplayList *>(ram.data() + 0x450000);
            const uint32_t h[] = {0x31494247, 1, uint32_t(words.size()), uint32_t(bytes.size()), 0x450000, data};
            ConkerSideList side{};
            side.matrixCount = uint32_t(matrices.size());
            side.matrices = matrices.data();
            side.groups = groups.data();
            side.sprites = sprites.data();
            side.spriteCount = uint32_t(sprites.size());
            std::copy(std::begin(spriteViews), std::end(spriteViews), side.spriteViews);
            side.anchors = anchors.data();
            side.anchorCount = uint32_t(anchors.size());
            side.points = points.data();
            side.pointCount = uint32_t(points.size());
            side.pointStrips = strips.data();
            side.pointStripCount = uint32_t(strips.size());
            side.slides = slides.data();
            side.slideCount = uint32_t(slides.size());
            side.submission.swap = 1;
            side.submission.layout = 3;
            if (task) {
                active.list = list;
                active.side = &side;
                active.wide = wide;
                task->capture(active, h, words.data(), bytes.data(), side);
            }
            for (size_t i = 0; i < bytes.size(); i++) ram[0x500000 + (i ^ 3)] = bytes[i];
            memcpy(list, words.data(), words.size()*4);
            for (size_t i = 0; image.address && i < words.size()/2; i++) {
                if ((list[i].w0 >> 24) != 0xff) continue; // G_SETCIMG: this image instead
                list[i].w0 = 0xff000000u | (uint32_t(image.siz) << 19) | (image.width - 1);
                list[i].w1 = image.address;
            }
            list[words.size()/2-2].w0 = 0xdf000000;
            interpreter.loadUCodeGBI(0x500000, data, true);
            require(buildOf(interpreter.hleGBI) >= 0, "sample microcode");
            interpreter.processDisplayLists(0x450000, list);
            state.flush();
            if (task) {
                task->finish(active);
                require(!task->failure, task->failure);
            }
            active = {};
        }
    };

    void sameMesh(const Workload &a, const Workload &b) {
        const auto &x = a.drawData, &y = b.drawData;
        require(x.faceIndices == y.faceIndices && x.worldIndices == y.worldIndices &&
                x.viewProjIndices == y.viewProjIndices && x.posFloats == y.posFloats &&
                x.modifyPosUints == y.modifyPosUints && x.tcFloats == y.tcFloats &&
                x.normColBytes == y.normColBytes && x.fogIndices == y.fogIndices &&
                x.triPosFloats == y.triPosFloats && x.triTcFloats == y.triTcFloats &&
                x.triColorFloats == y.triColorFloats && x.indexedDeltaCodes == y.indexedDeltaCodes,
                "different endpoint mesh");
        require(a.fbPairCount == b.fbPairCount && a.gameCallCount == b.gameCallCount, "draw counts");
        for (unsigned f = 0; f < a.fbPairCount; f++) {
            auto &u = a.fbPairs[f], &v = b.fbPairs[f];
            require(u.projectionCount == v.projectionCount, "projection count");
            for (unsigned i = 0; i < u.projectionCount; i++) {
                auto &p = u.projections[i], &q = v.projections[i];
                require(p.gameCallCount == q.gameCallCount, "call count");
                for (unsigned j = 0; j < p.gameCallCount; j++) {
                    const auto &l = p.gameCalls[j].callDesc, &r = q.gameCalls[j].callDesc;
                    require(l.triangleCount == r.triangleCount && l.otherMode.L == r.otherMode.L &&
                            l.otherMode.H == r.otherMode.H && l.geometryMode == r.geometryMode &&
                            l.tileIndex == r.tileIndex && l.callIndex == r.callIndex, "draw state");
                }
            }
        }
    }

    // The pose trace of a camera logs it when its eye moves or its view turns
    // by at least PoseMinimum, and gives the eye and how far the view turned.
    void probeCameraPose() {
        // A view at eye e, turned by a degrees about y. Row 3 is the eye turned by the view.
        auto view = [](float x, float y, float z, double a) {
            const float c = float(std::cos(a * 3.14159265358979323846 / 180)), s = float(std::sin(a * 3.14159265358979323846 / 180));
            const float r[3][3] = {{c, 0, -s}, {0, 1, 0}, {s, 0, c}}, e[3] = {x, y, z};
            float t[3];
            for (int k = 0; k < 3; k++) t[k] = -(e[0] * r[0][k] + e[1] * r[1][k] + e[2] * r[2][k]);
            return hlslpp::float4x4(r[0][0], r[0][1], r[0][2], 0, r[1][0], r[1][1], r[1][2], 0,
                                    r[2][0], r[2][1], r[2][2], 0, t[0], t[1], t[2], 1);
        };
        auto within = [](double a, double b, double limit) { return std::abs(a - b) <= limit; };
        const auto turning = Conker::cameraPose(view(5, 2, -3, 0), view(5, 2, -3, 1), view(5, 2, -3, 2));
        require(turning.logged, "a camera that turns about a still eye is logged");
        require(within(turning.fraction, 0.5, 0.01) && within(turning.degrees, 2, 0.01), "turn of a camera about a still eye");
        for (int k = 0; k < 3; k++) require(within(turning.eye[1][k], turning.eye[0][k], 1e-3), "still eye");
        require(within(turning.eye[0][0], 5, 1e-3) && within(turning.eye[0][1], 2, 1e-3) && within(turning.eye[0][2], -3, 1e-3), "eye");
        const auto moving = Conker::cameraPose(view(0, 0, 0, 0), view(0.5f, 0, 0, 0), view(1, 0, 0, 0));
        require(moving.logged && moving.axis == 0 && within(moving.eye[1][0], 0.5, 1e-4) && moving.degrees == 0,
                "a camera whose eye moves is logged");
        const auto small = Conker::cameraPose(view(0, 0, 0, 0), view(0, 0, 0.0025f, 0.0025), view(0, 0, 0.005f, 0.005));
        require(!small.logged, "a camera that moves and turns less than PoseMinimum is not logged");
        // A quarter of the turn gives a fraction of a quarter, not three quarters.
        const auto quarter = Conker::cameraPose(view(5, 2, -3, 0), view(5, 2, -3, 0.5), view(5, 2, -3, 2));
        require(within(quarter.fraction, 0.25, 0.01), "fraction of a quarter turn");
        const auto deep = Conker::cameraPose(view(0, 0, 0, 0), view(0, 0, 0.5f, 0), view(0, 0, 1, 0));
        require(deep.logged && deep.axis == 2 && within(deep.eye[1][2], 0.5, 1e-4), "a camera whose eye moves on z is logged on z");
        // Twice PoseMinimum is logged, as a move and as a turn.
        require(Conker::cameraPose(view(0, 0, 0, 0), view(0, 0, 0.01f, 0), view(0, 0, 0.02f, 0)).logged &&
                    Conker::cameraPose(view(5, 2, -3, 0), view(5, 2, -3, 0.01), view(5, 2, -3, 0.02)).logged,
                "a camera that moves or turns by twice PoseMinimum is logged");
        // A view with a nonfinite end is logged, so that the check sees it.
        const float nan = std::numeric_limits<float>::quiet_NaN();
        const hlslpp::float4x4 bad(nan, nan, nan, nan, nan, nan, nan, nan, nan, nan, nan, nan, nan, nan, nan, nan);
        require(Conker::cameraPose(view(0, 0, 0, 0), view(0, 0, 0, 1), bad).logged, "a camera with a nonfinite end is logged");
    }

    // The edge-on rule, a random search (fixed seed): thin strips of 2 to 4 faces along a random line,
    // with large drawn faces on each edge of one long side or of both. Each strip is drawn with each
    // rotation of the corners of every face, strip first or neighbours first, and its faces in either
    // order, at 7x and 28x. Between drawn faces on both sides no strip face is left out (a crack), and
    // which strip faces are left out does not depend on the order. Every fifth strip of each kind adds:
    // - culled faces: large faces on the other side and a copy of a strip face, all wound so that RT64 culls them
    //   under a back cull. The strip faces left out are those without them;
    // - drawn faces on the two end edges of the strip;
    // - the same, with the first end edge near 45 degrees to the strip;
    // - a strip across the edge of the screen, drawn through a projection that is 4 times larger, so that the RSP
    //   clips the strip and its neighbours. Its pieces are not counted by face: between drawn faces on both sides no
    //   piece is left out, and the number of pieces left out does not depend on the order.
    // CONKER_EDGEON_SEARCH sets the number of strips (default 150).
    void edgeOnSearch(const char *path, WorkloadQueue &queue, std::vector<uint8_t> &ram) {
        const char *env = getenv("CONKER_EDGEON_SEARCH");
        const unsigned strips = env ? unsigned(atoi(env)) : 150u;
        std::mt19937 random(1222);
        const auto uniform = [&](double a, double b) { return std::uniform_real_distribution<double>(a, b)(random); };
        const Packet::Image screenImage{0x100000, 292, G_IM_SIZ_16b};
        unsigned stripsBoth = 0, collapsedOneSide = 0, kinds[5] = {};
        for (unsigned n = 0; n < strips; n++) {
            const unsigned faces = 2 + n % 3;
            const bool both = (n / 3) % 2 == 0;
            const unsigned kind = (n / 6) % 5; // 0 plain, 1 culled faces, 2 end faces, 3 an end near 45 degrees, 4 clipped
            kinds[kind]++;
            const int32_t projection = kind == 4 ? 4 : 1;
            const double angle = uniform(0, 3.14159265358979323846), length = uniform(8, 200), width = uniform(0.05, 0.95);
            double cx = 640 + uniform(-80, 80), cy = 480 + uniform(-60, 60);
            if (kind == 4) {
                // Across one of the four screen edges (0 and 1280, or 0 and 960, in quarter pixels).
                const unsigned edge = unsigned(uniform(0, 4)) & 3;
                cx = edge == 0 ? uniform(-30, 30) : edge == 1 ? 1280 + uniform(-30, 30) : 640 + uniform(-300, 300);
                cy = edge == 2 ? uniform(-30, 30) : edge == 3 ? 960 + uniform(-30, 30) : 480 + uniform(-200, 200);
            }
            const double ux = std::cos(angle), uy = std::sin(angle), nx = -uy, ny = ux;
            // Zigzag corners along the line: even ones below, odd ones above, at increasing distances, at least 2 quarter
            // pixels apart (closer corners share quarter-pixel points, and the strip is no longer a strip).
            std::vector<double> along(faces + 2), off(faces + 2);
            for (unsigned k = 0; k < faces + 2; k++) off[k] = (k % 2 ? 0.5 : -0.5) * width * uniform(0.7, 1.0);
            along[0] = -length / 2;
            for (unsigned k = 1; k < faces + 2; k++) along[k] = along[k - 1] + uniform(2, 2 + length / (faces + 1));
            // An end edge near 45 degrees: the first step along the line about as long as the step across it.
            if (kind == 3) along[1] = along[0] + std::fabs(off[1] - off[0]) * uniform(0.9, 1.1);
            std::vector<std::array<double, 2>> q; // quarter pixels
            for (unsigned k = 0; k < faces + 2; k++) q.push_back({{cx + ux * along[k] + nx * off[k], cy + uy * along[k] + ny * off[k]}});
            std::vector<std::array<unsigned, 3>> strip, others, culled;
            for (unsigned k = 0; k < faces; k++) strip.push_back({{k, k + 1, k + 2}});
            // A large face on each edge of the long sides (corners k and k + 2), with its far corner 60 quarter pixels out.
            // All corners stay within the 16-bit vertex range of the projection (102.4 and 136.533 units a quarter pixel).
            const auto farther = [&](unsigned a, unsigned b, double out, double ahead) {
                const double mx = (q[a][0] + q[b][0]) / 2, my = (q[a][1] + q[b][1]) / 2;
                q.push_back({{mx + nx * out + ux * ahead, my + ny * out + uy * ahead}});
                return unsigned(q.size() - 1);
            };
            for (unsigned k = 0; k + 2 < faces + 2; k++) {
                const bool above = k % 2 == 1;
                if (!both && above) continue;
                others.push_back({{k, k + 2, farther(k, k + 2, above ? 60 : -60, 0)}});
            }
            if (kind == 2 || kind == 3) {
                others.push_back({{0, 1, farther(0, 1, 0, -60)}});
                others.push_back({{faces, faces + 1, farther(faces, faces + 1, 0, 60)}});
            }
            // RT64 culls a face under a back cull when cross(V, U) < 0 at its corners on the screen (y down).
            const auto cross = [&](const std::array<unsigned, 3> &t) {
                const double ux2 = q[t[1]][0] - q[t[0]][0], uy2 = q[t[1]][1] - q[t[0]][1];
                const double vx2 = q[t[2]][0] - q[t[0]][0], vy2 = q[t[2]][1] - q[t[0]][1];
                return vx2 * uy2 - vy2 * ux2;
            };
            if (kind == 1) {
                for (unsigned k = 0; k + 2 < faces + 2; k++) {
                    const bool above = k % 2 == 1;
                    if (both || !above) continue;
                    std::array<unsigned, 3> t{{k, k + 2, farther(k, k + 2, 60, 0)}};
                    if (cross(t) >= 0) std::swap(t[1], t[2]);
                    culled.push_back(t);
                }
                std::array<unsigned, 3> copy = strip[0];
                if (cross(copy) >= 0) std::swap(copy[1], copy[2]);
                culled.push_back(copy);
            }
            std::vector<std::array<int, 2>> xy;
            for (const auto &c : q) {
                xy.push_back({{int(std::lround((c[0] - 640) * 102.4 / projection)), int(std::lround((480 - c[1]) * 136.533 / projection))}});
            }
            for (const auto &c : xy) require(std::abs(c[0]) <= 32767 && std::abs(c[1]) <= 32767, "searched corners within the vertex range");
            for (const double scale : {7.0, 28.0}) {
                int reference = -1;
                for (unsigned order = 0; order < 12; order++) {
                    const unsigned rotation = order % 3;
                    const bool neighboursFirst = (order / 3) % 2, reversed = order / 6;
                    std::vector<std::array<unsigned, 3>> tris;
                    std::vector<unsigned> stripAt(faces);
                    const auto rotate = [&](const std::array<unsigned, 3> &t) {
                        return std::array<unsigned, 3>{{t[rotation], t[(rotation + 1) % 3], t[(rotation + 2) % 3]}};
                    };
                    const auto addStrip = [&]() {
                        for (unsigned j = 0; j < faces; j++) {
                            const unsigned f = reversed ? faces - 1 - j : j;
                            stripAt[f] = unsigned(tris.size());
                            tris.push_back(rotate(strip[f]));
                        }
                    };
                    if (!neighboursFirst) addStrip();
                    for (const auto &t : others) tris.push_back(rotate(t));
                    if (neighboursFirst) addStrip();
                    const size_t firstCulled = tris.size();
                    for (const auto &t : culled) tris.push_back(rotate(t));
                    // The left-out strip faces (by face), or the left-out pieces (by count) of a clipped strip.
                    const auto leftOut = [&](const std::vector<std::array<unsigned, 3>> &drawn, size_t culledFrom) {
                        Packet p;
                        p.mesh(path, xy, drawn, culledFrom < drawn.size() ? 0x400 : 0, culledFrom, projection);
                        p.draw(nullptr, queue, ram, false, 0, scale, screenImage);
                        const DrawData &d = queue.workloads[0].drawData;
                        int left = 0;
                        if (kind == 4) {
                            for (size_t f = 0; f < d.faceIndices.size() / 3; f++) {
                                left += d.faceIndices[f * 3 + 1] == d.faceIndices[f * 3] && d.faceIndices[f * 3 + 2] == d.faceIndices[f * 3];
                            }
                            return left;
                        }
                        // A culled draw can add its other winding too; the strip comes before them.
                        const size_t culledDraws = drawn.size() - std::min(culledFrom, drawn.size());
                        require(d.faceIndices.size() >= drawn.size() * 3 && d.faceIndices.size() <= (drawn.size() + culledDraws) * 3,
                                "faces of a searched strip");
                        for (unsigned f = 0; f < faces; f++) {
                            const size_t i = size_t(stripAt[f]) * 3;
                            if (d.faceIndices[i + 1] == d.faceIndices[i] && d.faceIndices[i + 2] == d.faceIndices[i]) left |= 1 << f;
                        }
                        return left;
                    };
                    const int left = leftOut(tris, firstCulled);
                    if (both && left) {
                        fprintf(stderr, "edge-on search: strip %u (kind %u) at %gx, order %u: faces left out between drawn faces, mask %d\n",
                                n, kind, scale, order, left);
                        require(false, "no searched strip between drawn faces is left out");
                    }
                    if (reference >= 0 && left != reference) {
                        fprintf(stderr, "edge-on search: strip %u (kind %u) at %gx, order %u: mask %d, order 0 mask %d\n",
                                n, kind, scale, order, left, reference);
                        require(false, "the faces left out of a searched strip do not depend on the order");
                    }
                    if (!culled.empty() && order == 0) {
                        const std::vector<std::array<unsigned, 3>> plain(tris.begin(), tris.begin() + long(firstCulled));
                        if (leftOut(plain, plain.size()) != left) {
                            fprintf(stderr, "edge-on search: strip %u at %gx: culled faces change the faces left out\n", n, scale);
                            require(false, "culled faces do not change which faces of a searched strip are left out");
                        }
                    }
                    reference = left;
                }
                stripsBoth += both;
                collapsedOneSide += !both && reference > 0;
            }
        }
        printf("edge-on search: %u strips at 7x and 28x (%u runs between drawn faces), one-sided runs with faces left out %u;"
               " %u plain, %u with culled faces, %u with end faces, %u with an end near 45 degrees, %u clipped\n",
               strips, stripsBoth, collapsedOneSide, kinds[0], kinds[1], kinds[2], kinds[3], kinds[4]);
    }

#ifdef RT64_PRIMITIVE_DEPTH_DELTA
    // The decal twins, a random search (fixed seed): random faces through the twin packet's projection, every second
    // one with two corners at one height. Each is drawn as a base in one order of its corners, again as a base in
    // another order and the other winding, then as a decal in one of the 6 orders (3 rotations, 2 windings): all 36
    // combinations, at 7x and 28x. Both base draws and the decal get one tag, not 0. CONKER_TWIN_SEARCH sets the
    // number of faces (default 40). Then a quarter as many faces with a corner far enough out that the projection
    // clips them: every piece of both base draws and of the decal shares one tag, not 0 (before the repair, the two
    // draws of a base were cut along different diagonals, and the pieces of the second draw got another tag).
    void twinSearch(const char *path, WorkloadQueue &queue, std::vector<uint8_t> &ram) {
        const char *env = getenv("CONKER_TWIN_SEARCH");
        const unsigned count = env ? unsigned(atoi(env)) : 40u;
        std::mt19937 random(1222);
        const auto pick = [&](int a, int b) { return std::uniform_int_distribution<int>(a, b)(random); };
        const Packet::Image screenImage{0x100000, 292, G_IM_SIZ_16b};
        const auto order = [](unsigned rotation, bool reverse) {
            std::array<unsigned, 3> t{{rotation, (rotation + 1) % 3, (rotation + 2) % 3}};
            if (reverse) std::swap(t[1], t[2]);
            return t;
        };
        // All pieces of a draw share one tag, not 0. Returns the number of pieces.
        const auto oneTag = [&](const char *what) {
            const auto &codes = queue.workloads[0].drawData.indexedDeltaCodes;
            require(!codes.empty(), what);
            for (uint8_t code : codes) require((code >> 4) != 0 && (code >> 4) == (codes[0] >> 4), what);
            return codes.size();
        };
        // A case that failed once: A (0,0,0), B (40,1,0) and C (1,3,0). Bases ABC and BCA, then the
        // decal BCA. The clipper cuts the same quadrilateral from both bases, along different diagonals.
        for (const double scale : {7.0, 28.0}) {
            Packet clipped;
            clipped.twinMesh(path, {{{0, 0, 0}}, {{40, 1, 0}}, {{1, 3, 0}}}, {{{0, 1, 2}}, {{1, 2, 0}}}, {{{1, 2, 0}}});
            clipped.draw(nullptr, queue, ram, false, 0, scale, screenImage);
            require(oneTag("the clipped pieces of a base drawn twice and of its decal share one tag") > 3,
                    "the clipper cuts the face into pieces");
        }
        // A base that RT64 culls draws nothing, so it is no base for a decal drawn without a cull.
        // In one of the two windings the back cull culls the base: there the decal keeps the
        // console's test (tag 0). In the other the base is drawn, and it and the decal share a tag.
        for (const double scale : {7.0, 28.0}) {
            unsigned untagged = 0, tagged = 0;
            for (const bool swapped : {false, true}) {
                const std::array<unsigned, 3> t = swapped ? std::array<unsigned, 3>{{0, 2, 1}} : std::array<unsigned, 3>{{0, 1, 2}};
                Packet culled;
                culled.twinMesh(path, {{{0, 0, 0}}, {{3, 0, 0}}, {{0, 3, 0}}}, {t}, {t}, 0x400);
                culled.draw(nullptr, queue, ram, false, 0, scale, screenImage);
                const auto &cd = queue.workloads[0].drawData;
                require(cd.indexedDeltaCodes.size() == 2, "faces of the culled base and its decal");
                const unsigned decalTag = cd.indexedDeltaCodes[1] >> 4;
                untagged += decalTag == 0;
                tagged += decalTag != 0 && (cd.indexedDeltaCodes[0] >> 4) == decalTag;
            }
            require(untagged == 1 && tagged == 1,
                    "a decal over a base that RT64 culls keeps the console's test, and over the drawn base it shares a tag");
        }
        unsigned tried = 0;
        for (unsigned n = 0; n < count; n++) {
            std::vector<std::array<int, 3>> c(3);
            for (auto &v : c) v = {{pick(-4, 4), pick(-4, 4), pick(0, 6)}};
            if (n % 2) c[1][1] = c[0][1]; // a level edge
            if ((c[1][0] - c[0][0]) * (c[2][1] - c[0][1]) == (c[2][0] - c[0][0]) * (c[1][1] - c[0][1])) continue; // no area
            tried++;
            for (const double scale : {7.0, 28.0}) {
                for (unsigned b = 0; b < 6; b++) {
                    for (unsigned v = 0; v < 6; v++) {
                        Packet p;
                        p.twinMesh(path, c, {order(b % 3, b / 3), order((b + 1) % 3, b / 3 == 0)}, {order(v % 3, v / 3)});
                        p.draw(nullptr, queue, ram, false, 0, scale, screenImage);
                        const auto &codes = queue.workloads[0].drawData.indexedDeltaCodes;
                        require(codes.size() == 3, "faces of a searched twin");
                        const unsigned tag = codes[0] >> 4;
                        if (tag == 0 || (codes[1] >> 4) != tag || (codes[2] >> 4) != tag) {
                            fprintf(stderr, "twin search: face %u (%d,%d,%d) (%d,%d,%d) (%d,%d,%d) at %gx, base order %u, decal order %u: tags %u %u %u\n",
                                    n, c[0][0], c[0][1], c[0][2], c[1][0], c[1][1], c[1][2], c[2][0], c[2][1], c[2][2], scale, b, v,
                                    tag, codes[1] >> 4, codes[2] >> 4);
                            require(false, "a searched base in two orders and its decal in each order share one tag");
                        }
                    }
                }
            }
        }
        std::mt19937 farRandom(2212);
        const auto pickFar = [&](int a, int b) { return std::uniform_int_distribution<int>(a, b)(farRandom); };
        unsigned clipped = 0, pieces = 0;
        for (unsigned n = 0; n < (count + 3) / 4; n++) {
            std::vector<std::array<int, 3>> c(3);
            for (auto &v : c) v = {{pickFar(-4, 4), pickFar(-4, 4), pickFar(0, 6)}};
            c[n % 3][n % 2] = (n % 4 < 2 ? 1 : -1) * pickFar(20, 60); // one corner far out
            if (n % 5 == 4) c[(n + 1) % 3][1] = c[n % 3][1]; // a level edge to the far corner
            if ((c[1][0] - c[0][0]) * (c[2][1] - c[0][1]) == (c[2][0] - c[0][0]) * (c[1][1] - c[0][1])) continue; // no area
            for (const double scale : {7.0, 28.0}) {
                for (unsigned b = 0; b < 6; b++) {
                    for (unsigned v = 0; v < 6; v++) {
                        Packet p;
                        p.twinMesh(path, c, {order(b % 3, b / 3), order((b + 1) % 3, b / 3 == 0)}, {order(v % 3, v / 3)});
                        p.draw(nullptr, queue, ram, false, 0, scale, screenImage);
                        if (queue.workloads[0].drawData.indexedDeltaCodes.empty()) continue; // clipped away
                        const size_t drawn = oneTag("the pieces of a clipped base in two orders and of its decal in each order share one tag");
                        if (drawn > 3) {
                            clipped++;
                            pieces += unsigned(drawn);
                        }
                    }
                }
            }
        }
        printf("twin search: %u faces, 36 orders each at 7x and 28x; %u clipped draws with %u pieces\n", tried, clipped, pieces);
    }
#endif

    // The edge-on rule for objects and for the end of a picture:
    // - a small dense far object (450 faces in 2 x 2 console pixels, no drawn face beside it) is not a line, and it
    //   keeps all its faces above 1x;
    // - a ground mesh exactly at camera height (450 faces, its rows on nearly one line) is still left out;
    // - a picture that a worker walks into its own workload and that then moves into the slot of the last live picture
    //   (as swapWalk does), with the same face count, keeps the worker's decision when the video thread decides at its
    //   full sync: the video thread's book of the earlier picture does not belong to it.
    void edgeOnObjects(const char *path, WorkloadQueue &queue, std::vector<uint8_t> &ram) {
        const Packet::Image screenImage{0x100000, 292, G_IM_SIZ_16b};
        const auto farther = [](unsigned i, unsigned j) {
            const double a = 6.28318530718 * i / 15, b = 3.14159265359 * j / 15;
            return std::array<double, 2>{{600.3 + 4 * std::sin(a) * std::sin(b), 400.7 + 4 * std::cos(b)}};
        };
        const auto ground = [](unsigned i, unsigned j) {
            return std::array<double, 2>{{584 + (double(i) - 7.5) * (1100.0 / 15) / (1 + j * 0.15), 431.3 + 0.02 * j}};
        };
        const auto collapsed = [](const DrawData &d) {
            size_t n = 0;
            for (size_t f = 0; f < d.faceIndices.size() / 3; f++) {
                n += d.faceIndices[f * 3 + 1] == d.faceIndices[f * 3] && d.faceIndices[f * 3 + 2] == d.faceIndices[f * 3];
            }
            return n;
        };
        Packet object, mesh;
        object.cells(path, 15, 15, farther);
        mesh.cells(path, 15, 15, ground);
        for (const double scale : {7.0, 28.0}) {
            object.draw(nullptr, queue, ram, false, 0, scale, screenImage);
            const DrawData &o = queue.workloads[0].drawData;
            require(o.faceIndices.size() == 450 * 3, "faces of the far object");
            require(collapsed(o) == 0, "a small dense far object keeps all its faces above 1x");
            mesh.draw(nullptr, queue, ram, false, 0, scale, screenImage);
            const DrawData &g = queue.workloads[0].drawData;
            require(g.faceIndices.size() == 450 * 3, "faces of the ground mesh");
            require(collapsed(g) == 450, "a ground mesh at camera height is left out above 1x");
        }
        // Two thin faces that share their short edge and meet at a right angle, with no drawn face
        // on their edges. As a group they are not long and thin, but they are a line of the kind that the rule
        // removes when they are long: 15 console pixels each here. Within 4 console pixels they are a small object
        // and stay. In quarter pixels: one face runs along x at y 400.4 to 400.9, the other along y at x 600.3 to
        // 600.9, so neither covers a pixel centre.
        const auto pair = [](double length) {
            const auto model = [](double x, double y) {
                return std::array<int, 2>{{int(std::lround((x - 640) * 102.4)), int(std::lround((480 - y) * 136.533))}};
            };
            return std::vector<std::array<int, 2>>{
                model(600.3, 400.4), model(600.3, 400.9), model(600.3 + length, 400.4), model(600.9, 400.4 + length)};
        };
        for (const double scale : {7.0, 28.0}) {
            Packet large, small;
            large.mesh(path, pair(60), {{{0, 1, 2}}, {{0, 1, 3}}});
            large.draw(nullptr, queue, ram, false, 0, scale, screenImage);
            const DrawData &l = queue.workloads[0].drawData;
            require(l.faceIndices.size() == 2 * 3, "faces of the large pair");
            require(collapsed(l) == 2, "two long thin faces at a right angle are left out above 1x");
            small.mesh(path, pair(12), {{{0, 1, 2}}, {{0, 1, 3}}});
            small.draw(nullptr, queue, ram, false, 0, scale, screenImage);
            const DrawData &s = queue.workloads[0].drawData;
            require(s.faceIndices.size() == 2 * 3, "faces of the small pair");
            require(collapsed(s) == 0, "two thin faces at a right angle within 4 console pixels stay above 1x");
        }
        // A filled far body larger than 4 console pixels, with no drawn face on its edges, is not a
        // line either: an ellipsoid 4.2 console pixels tall (16.8 quarter pixels) and 0.6 times as wide, of 23 x 22
        // cells (1012 faces, each under a quarter pixel wide).
        const auto ellipsoid = [](unsigned i, unsigned j) {
            const double a = 6.28318530718 * (i % 23) / 23, b = 3.14159265359 * j / 22;
            return std::array<double, 2>{{600.3 + 5.04 * std::sin(a) * std::sin(b), 400.7 + 8.4 * std::cos(b)}};
        };
        Packet body;
        body.cells(path, 23, 22, ellipsoid);
        for (const double scale : {7.0, 28.0}) {
            body.draw(nullptr, queue, ram, false, 0, scale, screenImage);
            const DrawData &b = queue.workloads[0].drawData;
            require(b.faceIndices.size() == 1012 * 3, "faces of the far body");
            require(collapsed(b) == 0, "a filled far body over 4 console pixels keeps all its faces above 1x");
        }
        // The live picture: the ground mesh, decided at the end of its list on this thread. The worker: the far object
        // in its own queue, on its own thread. Its workload then moves into the live slot.
        mesh.draw(nullptr, queue, ram, false, 0, 7.0, screenImage);
        auto worker = std::make_unique<WorkloadQueue>();
        std::vector<uint8_t> workerRam(ram.size());
        std::thread([&] { object.draw(nullptr, *worker, workerRam, false, 0, 7.0, screenImage); }).join();
        const std::vector<uint32_t> walked = worker->workloads[0].drawData.faceIndices;
        require(walked.size() == queue.workloads[0].drawData.faceIndices.size(), "the worker's picture has the live picture's face count");
        std::swap(queue.workloads[0].drawData, worker->workloads[0].drawData);
        uint32_t mi = 0;
        State state(ram.data(), &mi, []{});
        state.ext = {};
        state.ext.workloadQueue = &queue;
        queue.writeCursor = 0;
        GBI_CONKER::endFaces(state);
        require(queue.workloads[0].drawData.faceIndices == walked,
                "a worker's picture in the slot of the last live picture keeps the worker's decision");
    }

    void probeSamples(const char *path, WorkloadQueue &queue, std::vector<uint8_t> &ram) {
        probeCameraPose();
        Conker::SampleTask previous, current;
        Packet a, b;
        a.synthetic(path, false);
        b.synthetic(path, true);
        a.draw(&previous, queue, ram);
        b.draw(&current, queue, ram);
        b.draw(nullptr, queue, ram);
        const auto &control = queue.workloads[0];
        Conker::SamplePair pair;
        if (!pair.prepare(previous, current)) throw std::runtime_error(pair.failure);
        auto build = [&](float weight) -> const Workload & {
            const auto *w = pair.build(weight);
            if (!w) throw std::runtime_error(pair.failure);
            return *w;
        };
        sameMesh(control, build(1));
        const Workload &half = build(0.5f);
        const DrawData &d = half.drawData;
        require(control.drawData.faceIndices.size() == 12 && d.faceIndices.size() > 12, "W crossing");
        const auto sky = d.posScreen[d.faceIndices[10]];
        require(sky.x > 180 && sky.x < 182 && sky.y > 97 && sky.y < 100, "sky rotation and lens");
        require(d.posScreen[0].x == 160 && d.posScreen[0].y == 120 &&
                control.drawData.posScreen[0].x > 160, "moving triangle");
        require(d.posScreen[1].x > 204 && d.posScreen[1].x < 206, "separate camera lens");
        const unsigned edited = d.faceIndices[6];
        require(edited != 0 && d.posScreen[edited].x == 100 && d.posScreen[edited].y == 90 &&
                d.posScreen[edited].z == float(0x01230000) / 67108864 &&
                d.tcFloats[2*edited] == 3 && d.normColBytes[4*edited] == 0xaa &&
                d.normColBytes[0] == 20, "ordered vertex edits");
        require(d.indexedDeltaCodes.size()*3 == d.faceIndices.size() && d.indexedDeltaCodes[1] != 0,
                "decal depth delta");
        const auto &decal = half.fbPairs[0].projections[0].gameCalls[1];
        require(decal.callDesc.otherMode.zMode() == 0xc00 && decal.callDesc.otherMode.zCmp() &&
                decal.meshDesc.faceIndicesStart == 3, "decal draw range");
        auto split = [&](unsigned i, unsigned j) {
            const auto &p = d.posScreen[d.faceIndices[i]], &q = d.posScreen[d.faceIndices[j]];
            return p.x == q.x && p.y == q.y && p.z != q.z;
        };
        require(split(0, 3) || split(2, 4), "shared corner with different depths");
        sameMesh(control, pair.endpoint());
        sameMesh(control, build(1));
        require(!pair.build(NAN) && pair.failure, "invalid sample weight");

        // Above 1x each corner keeps the projection's part of a quarter pixel (a T-junction stays closed).
        // At 1x the corners stay on the console's quarter pixels. An XY edit has no fraction. Only the screen
        // images get it: the shadow map keeps the console's corners.
        {
            // The unit's projection keeps each axis's own fraction. With clip x or y at zero, that axis lands on
            // the viewport's translation, a whole quarter pixel.
            Conker::VertexUnit unit;
            const uint8_t vp[16] = {2,128, 1,224, 1,255, 0,0, 2,128, 1,224, 1,255, 0,0}; // 640 480 511 0, twice
            unit.moveWord(0xdb0e0000, 65535);
            require(!unit.moveMem(0xdc080008, vp, Conker::Layout::Console), "projection viewport");
            for (unsigned k = 0; k < 2; k++) {
                Conker::Position v{};
                v.clip[k] = 12345;
                v.clip[3] = 65536;
                unit.project(v);
                const double exact = 12345.0 / 65536 * (k ? -480 : 640) + (k ? 480 : 640);
                const double at = v.xy[k] + v.fraction[k] / 65536.0;
                require(v.fraction[k] != 0 && std::fabs(at - exact) < 0.01 && v.fraction[1 - k] == 0 &&
                        v.xy[1 - k] == (k ? 640 : 480), "projection fraction of each axis");
            }
        }
        bool moved[2] = {}, tilted = false, limited = false;
        const Packet::Image screenImage{0x100000, 292, G_IM_SIZ_16b}, shadowImage{LIVE_SHADOW, 64, G_IM_SIZ_8b},
                            wideImage{0x100000, 320, G_IM_SIZ_16b};
        for (const Packet *packet : {&a, &b}) {
            packet->draw(nullptr, queue, ram, false, 0, 7.0, shadowImage);
            const DrawData shadow = queue.workloads[0].drawData;
            packet->draw(nullptr, queue, ram, false, 0, 7.0, wideImage);
            const DrawData wider = queue.workloads[0].drawData;
            packet->draw(nullptr, queue, ram, false, 0, 7.0, screenImage, false);
            const DrawData automatic = queue.workloads[0].drawData;
            packet->draw(nullptr, queue, ram, false, 0, 1.0, screenImage);
            const DrawData one = queue.workloads[0].drawData;
            require(shadow.modifyPosUints == one.modifyPosUints, "shadow map corners on quarter pixels at 7x");
            require(wider.modifyPosUints == one.modifyPosUints, "corners on quarter pixels in a 320 wide image at 7x");
            require(automatic.modifyPosUints == one.modifyPosUints, "corners on quarter pixels without the manual resolution");
            packet->draw(nullptr, queue, ram, false, 0, 7.0, screenImage);
            const DrawData &fine = queue.workloads[0].drawData;
            require(one.faceIndices == fine.faceIndices && one.modifyPosUints.size() == fine.modifyPosUints.size() &&
                    one.posScreen.size() == fine.posScreen.size(), "same mesh at 1x and 7x");
            for (size_t i = 0; i + 8 <= one.modifyPosUints.size(); i += 2) {
                const uint32_t tag = one.modifyPosUints[i];
                if (tag == UINT32_MAX || !(tag & 0x80000000u)) continue;
                const uint32_t id = tag & 0x7fffffffu, fraction = fine.modifyPosUints[i + 7];
                require(one.modifyPosUints[i + 7] == 0 && fine.modifyPosUints[i + 6] == UINT32_MAX &&
                        fine.modifyPosUints[i + 1] == one.modifyPosUints[i + 1], "console corner below the fraction");
                const auto &p = one.posScreen[id], &q = fine.posScreen[id];
                require(p.x * 4 == std::floor(p.x * 4) && p.y * 4 == std::floor(p.y * 4), "quarter pixels at 1x");
                // Depth is the face's depth plane at the moved corner, so it moves only with the fraction. The depth
                // limit can also change a corner without a fraction, but no corner of these packets is such a case.
                // Up to float rounding, a corner moves by less than a quarter pixel.
                const uint32_t xy = one.modifyPosUints[i + 1];
                require(q.x >= p.x && q.x <= p.x + 0.25f && q.y >= p.y && q.y <= p.y + 0.25f && (fraction || q.z == p.z) &&
                        q.x == (int16_t(xy >> 16) + (fraction >> 16) / 65536.0f) * 0.25f &&
                        q.y == (int16_t(xy) + (fraction & 0xffff) / 65536.0f) * 0.25f,
                        "fraction of a quarter pixel above 1x");
                moved[0] |= (fraction >> 16) != 0;
                moved[1] |= (fraction & 0xffff) != 0;
            }
            // A z-buffered face keeps the depth plane of its corners at 1x: each moved corner lies on that plane, up to
            // the depth limit.
            // The plane's x and y terms at the corner must each show, and differ, to tell the axes apart.
            const double tolerance = 1e-6;
            const Workload &work = queue.workloads[0];
            std::vector<const GameCall *> calls;
            for (unsigned n = 0; n < work.fbPairCount; n++) {
                for (unsigned r = 0; r < work.fbPairs[n].projectionCount; r++) {
                    const auto &projection = work.fbPairs[n].projections[r];
                    for (unsigned c = 0; c < projection.gameCallCount; c++) calls.push_back(&projection.gameCalls[c]);
                }
            }
            // In draw order, each call's faces follow the faces of the calls before it.
            std::sort(calls.begin(), calls.end(), [](const GameCall *l, const GameCall *r) {
                return l->callDesc.callIndex < r->callDesc.callIndex;
            });
            size_t next = 0;
            for (const GameCall *drawn : calls) {
                const auto &call = *drawn;
                const size_t start = next;
                next += 3 * size_t(call.callDesc.triangleCount);
                require(next <= one.faceIndices.size(), "draw call faces");
                if (!(call.callDesc.geometryMode & 1)) continue; // G_ZBUFFER
                for (uint32_t f = 0; f < call.callDesc.triangleCount; f++) {
                    const uint32_t *ids = &one.faceIndices[start + 3 * f];
                    const auto &p0 = one.posScreen[ids[0]], &p1 = one.posScreen[ids[1]], &p2 = one.posScreen[ids[2]];
                    const double ux = p1.x - p0.x, uy = p1.y - p0.y, uz = p1.z - p0.z;
                    const double vx = p2.x - p0.x, vy = p2.y - p0.y, vz = p2.z - p0.z;
                    const double nx = uy * vz - uz * vy, ny = uz * vx - ux * vz, nz = ux * vy - uy * vx;
                    if (nz == 0) continue;
                    const double ax = -nx / nz, ay = -ny / nz;
                    for (unsigned j = 0; j < 3; j++) {
                        const auto &p = one.posScreen[ids[j]], &q = fine.posScreen[ids[j]];
                        const double dx = q.x - p.x, dy = q.y - p.y, tx = ax * dx, ty = ay * dy;
                        const double off = double(q.z) - (double(p0.z) + ax * (q.x - p0.x) + ay * (q.y - p0.y));
                        // Where the plane leaves the 1x depth by more than 1/100 of what is left to 1, limitDepth holds the
                        // corner there, on the plane's side (up to the rounding of the 1x depth).
                        const double step = double(q.z) - p.z, plane = step - off, limit = (1 - double(p.z)) / 100;
                        const bool held = std::fabs(plane) > limit && plane * step > 0 && std::fabs(std::fabs(step) - limit) < 2e-5;
                        require(std::fabs(off) <= tolerance || held,
                                "moved corner on the face's depth plane, or at the depth limit");
                        limited |= held && std::fabs(off) > tolerance;
                        tilted |= std::fabs(tx) > 4 * tolerance && std::fabs(ty) > 4 * tolerance &&
                                  std::fabs(tx + ty) > 4 * tolerance && std::fabs(ax * dy + ay * dx - tx - ty) > 4 * tolerance;
                    }
                }
            }
            if (packet == &b) {
                const unsigned edited = fine.faceIndices[6];
                require(fine.posScreen[edited].x == 100 && fine.posScreen[edited].y == 90, "XY edit without fraction");
            }
            require(next == one.faceIndices.size(), "faces of the draw calls");
        }
        require(moved[0] && moved[1], "corners with a fraction in x and in y");
        require(tilted, "a moved corner on a tilted depth plane");
        require(limited, "a moved corner at the depth limit");

        // Above 1x the faces of the tiny packet keep their fractions. The second one's corners with their fractions
        // wind the other way. A face of a draw above 1x covers it when its corners, in some order, keep the depths of
        // the 1x picture and lie within a quarter pixel of the 1x corners.
        const auto covers = [](const DrawData &one, const DrawData &fine, size_t f, bool &fraction) {
            static const unsigned orders[6][3] = {{0, 1, 2}, {1, 2, 0}, {2, 0, 1}, {0, 2, 1}, {2, 1, 0}, {1, 0, 2}};
            for (const auto &o : orders) {
                bool all = true, moved = false;
                for (unsigned j = 0; j < 3; j++) {
                    const auto &p = one.posScreen[one.faceIndices[3 + o[j]]], &q = fine.posScreen[fine.faceIndices[f + j]];
                    all = all && float(q.z) == float(p.z) && std::fabs(float(q.x) - float(p.x)) < 0.25f &&
                          std::fabs(float(q.y) - float(p.y)) < 0.25f;
                    moved = moved || float(q.x) != float(p.x) || float(q.y) != float(p.y);
                }
                if (all) {
                    fraction = moved;
                    return true;
                }
            }
            return false;
        };
        // RT64's cull (visibleTri in RSP::drawIndexedTri; a front cull reverses the order first) keeps a face whose
        // cross(V, U).z is not negative.
        const auto kept = [](const DrawData &d, size_t f) {
            const auto &a = d.posScreen[d.faceIndices[f]], &b = d.posScreen[d.faceIndices[f + 1]], &c = d.posScreen[d.faceIndices[f + 2]];
            const double ux = float(b.x) - float(a.x), uy = float(b.y) - float(a.y);
            const double vx = float(c.x) - float(a.x), vy = float(c.y) - float(a.y);
            return vx * uy - vy * ux >= 0.0;
        };

        // With a cull, the face of the other winding is drawn in both windings, so RT64's cull keeps one of them.
        // The console keeps the face for one cull and drops it for the other. Above 1x the face fills its place for
        // both: where the console drops it, this thin face covers the crack between its neighbours' fractions (the
        // lava pit walls, seen in play). Drawn only in the console's winding, it left that crack open.
        // The second submission is the kept one for the front cull with one orientation and for the back cull with
        // the other. It starts with the same corner as RT64's 1x face (after RT64's swap of the first and last corner
        // for a front cull), so that a flat-shaded face takes its colour from the same corner at every scale.
        const auto same = [](const DrawData &one, const DrawData &fine, size_t f) {
            const auto &p = one.posScreen[one.faceIndices[3]], &q = fine.posScreen[fine.faceIndices[f]];
            return float(q.z) == float(p.z) && std::fabs(float(q.x) - float(p.x)) < 0.25f &&
                   std::fabs(float(q.y) - float(p.y)) < 0.25f;
        };
        unsigned secondKept[2] = {0, 0};
        for (const bool mirror : {false, true}) {
            unsigned keptAt1x = 0;
            for (const uint32_t cull : {0x200u, 0x400u}) {
                Packet small;
                small.tiny(path, cull, mirror);
                small.draw(nullptr, queue, ram, false, 0, 1.0, screenImage);
                const DrawData one = queue.workloads[0].drawData;
                small.draw(nullptr, queue, ram, false, 0, 7.0, screenImage);
                const DrawData &fine = queue.workloads[0].drawData;
                require(one.faceIndices.size() == 6, "faces of the tiny packet with a cull at 1x");
                keptAt1x += kept(one, 3);
                bool covered = false, fraction = false, first = true;
                for (size_t f = 3; f + 3 <= fine.faceIndices.size(); f += 3) {
                    bool moved = false;
                    if (covers(one, fine, f, moved) && kept(fine, f)) {
                        covered = true;
                        fraction = fraction || moved;
                        first = first && same(one, fine, f);
                        secondKept[cull == 0x400u] += f == 6;
                    }
                }
                require(covered, "face of the other winding kept by RT64's cull above 1x");
                require(fraction, "face of the other winding keeps its fractions with a cull");
                require(first, "kept winding starts with the first corner of the 1x face after RT64's swap");
#ifdef RT64_PRIMITIVE_DEPTH_DELTA
                // Both windings take the depth code of the 1x plane, as the face does at 1x.
                require(fine.indexedDeltaCodes.size() == fine.faceIndices.size() / 3, "a depth code for each face");
                require(one.indexedDeltaCodes.size() == 2 && one.indexedDeltaCodes[1] != 0,
                        "depth code of the tiny face at 1x");
                for (size_t f = 1; f < fine.indexedDeltaCodes.size(); f++)
                    require(fine.indexedDeltaCodes[f] == one.indexedDeltaCodes[1],
                            "both windings keep the 1x depth code");
#endif
            }
            require(keptAt1x == 1, "the console keeps the face of the other winding for one cull only");
        }
        require(secondKept[0] == 1 && secondKept[1] == 1, "second winding kept once for each cull");

        // One without area on the quarter pixels is drawn with its fractions, and its corners take the depths of the
        // 1x picture (the plane at the quarter-pixel corners). One whose corners with their fractions wind the other
        // way keeps its fractions and the depths of the 1x picture. Without a cull it is drawn once.
        // The first face covers no pixel centre, so it is drawn only where it fills a crack (below):
        // here between its neighbours.
        {
            Packet small;
            small.tiny(path, 0, false, true);
            small.draw(nullptr, queue, ram, false, 0, 1.0, screenImage);
            const DrawData one = queue.workloads[0].drawData;
            small.draw(nullptr, queue, ram, false, 0, 7.0, screenImage);
            const DrawData &fine = queue.workloads[0].drawData;
            require(one.faceIndices.size() == 18 && fine.faceIndices.size() == 18, "faces of the tiny packet");
            bool fraction = false;
            for (unsigned j = 0; j < 3; j++) {
                const auto &p = one.posScreen[one.faceIndices[j]], &q = fine.posScreen[fine.faceIndices[j]];
                require(q.z == p.z, "face without quarter-pixel area keeps its 1x depths");
                fraction = fraction || q.x != p.x || q.y != p.y;
            }
            require(fraction, "face without quarter-pixel area keeps its fractions");
            bool otherFraction = false;
            require(covers(one, fine, 3, otherFraction), "face of the other winding keeps its 1x depths within a quarter pixel");
            require(otherFraction, "face of the other winding keeps its fractions");
            // Without the neighbours the first face is left out above 1x: its three corners are one corner. The
            // second covers the pixel centre at its first quarter-pixel corner (650, 470), so it stays, as on the
            // console.
            Packet alone;
            alone.tiny(path);
            alone.draw(nullptr, queue, ram, false, 0, 7.0, screenImage);
            const DrawData &lone = queue.workloads[0].drawData;
            require(lone.faceIndices.size() == 6, "faces of the tiny packet alone");
            require(lone.faceIndices[1] == lone.faceIndices[0] && lone.faceIndices[2] == lone.faceIndices[0],
                "a tiny face alone is left out above 1x");
            require(lone.faceIndices[4] != lone.faceIndices[3] && lone.faceIndices[5] != lone.faceIndices[3],
                "a tiny face on a pixel centre stays");
            // With both windings: ten quarter pixels to the right the second face covers no pixel centre, so with a
            // cull both of its draws (the console's winding and the other one) are left out, not only the first.
            for (const bool mirror : {false, true}) {
                for (const uint32_t cull : {0x200u, 0x400u}) {
                    Packet off;
                    off.tiny(path, cull, mirror, false, 1024);
                    off.draw(nullptr, queue, ram, false, 0, 7.0, screenImage);
                    const DrawData &o = queue.workloads[0].drawData;
                    require(o.faceIndices.size() >= 6, "faces of the shifted tiny packet");
                    for (size_t f = 0; f < o.faceIndices.size() / 3; f++) {
                        // A face that RT64 culls (cross(V, U) < 0 at its stored corners) draws nothing, and edgeOn does
                        // not collect it; the culled winding of a drawn face follows it.
                        const auto &p0 = o.posScreen[o.faceIndices[f * 3]], &p1 = o.posScreen[o.faceIndices[f * 3 + 1]];
                        const auto &p2 = o.posScreen[o.faceIndices[f * 3 + 2]];
                        const double rt64Cross = (double(p2.x) - p0.x) * (double(p1.y) - p0.y) - (double(p2.y) - p0.y) * (double(p1.x) - p0.x);
                        if (rt64Cross < 0) continue;
                        require(o.faceIndices[f * 3 + 1] == o.faceIndices[f * 3] && o.faceIndices[f * 3 + 2] == o.faceIndices[f * 3],
                                "both windings of a tiny face alone are left out above 1x");
                    }
                }
            }
        }
        // Above 1x, a face that covers no pixel centre of the console's picture and is thinner than a
        // quarter pixel is left out (the console draws nothing for it), unless it fills a crack: drawn faces share its
        // edges on both sides of it. An edge-on object then disappears, as at
        // 1x, and the gap between two faces that keep their fractions stays closed (the wall top of b1 frame 5780).
        {
            auto area = [](const DrawData &d, size_t face) {
                const auto &a = d.posScreen[d.faceIndices[face * 3]], &b = d.posScreen[d.faceIndices[face * 3 + 1]],
                           &c = d.posScreen[d.faceIndices[face * 3 + 2]];
                return std::fabs(double(b.x - a.x) * (c.y - a.y) - double(c.x - a.x) * (b.y - a.y));
            };
            for (double scale : {7.0, 28.0}) {
                Packet edgeOn;
                edgeOn.sheet(path);
                edgeOn.draw(nullptr, queue, ram, false, 0, scale, screenImage);
                const DrawData &d = queue.workloads[0].drawData;
                require(d.faceIndices.size() == 6, "faces of the sheet");
                require(area(d, 0) == 0 && area(d, 1) == 0, "an edge-on sheet covers nothing above 1x");
                // An edge-on top with a drawn side below it only (the Uga Buga horizontals): left out. The same top
                // between drawn faces above and below (a strip of two thin faces, b1 frame 5210): drawn.
                Packet top;
                top.sheetBy(path, Packet::BELOW);
                top.draw(nullptr, queue, ram, false, 0, scale, screenImage);
                const DrawData &t = queue.workloads[0].drawData;
                require(t.faceIndices.size() == 9, "faces of the sheet with one side");
                require(area(t, 0) == 0 && area(t, 1) == 0 && area(t, 2) > 0, "an edge-on top with one drawn side is left out");
                Packet strip;
                strip.sheetBy(path, Packet::BOTH);
                strip.draw(nullptr, queue, ram, false, 0, scale, screenImage);
                const DrawData &u = queue.workloads[0].drawData;
                require(u.faceIndices.size() == 12, "faces of the strip");
                for (size_t f = 0; f < 4; f++) require(area(u, f) > 0, "a strip between drawn faces stays");
                // A nearly vertical strip: the longest edges of its two faces point up and down. The sides of its
                // neighbours count in one direction for the whole group.
                Packet upright;
                upright.sheetBy(path, Packet::BOTH, {{{50,30000}, {-25,-30000}, {50,-30000}, {90,29700}, {20000,0}, {-20000,0}}});
                upright.draw(nullptr, queue, ram, false, 0, scale, screenImage);
                const DrawData &v = queue.workloads[0].drawData;
                require(v.faceIndices.size() == 12, "faces of the upright strip");
                for (size_t f = 0; f < 4; f++) require(area(v, f) > 0, "an upright strip between drawn faces stays");
                // A top whose first face is 0.996 quarter pixels wide with its fractions, but 1.006 over the edge
                // length of the quarter-pixel corners: the width uses the length with fractions.
                Packet narrow;
                narrow.sheetBy(path, Packet::BELOW, {{{3,-10}, {10239,-10}, {10239,-146}, {3,-60}, {0,-20000}, {0,0}}});
                narrow.draw(nullptr, queue, ram, false, 0, scale, screenImage);
                const DrawData &w = queue.workloads[0].drawData;
                require(w.faceIndices.size() == 9, "faces of the narrow top");
                require(area(w, 0) == 0, "a top just under a quarter pixel wide with one drawn side is left out");
                // A slanted strip: on the quarter pixels its diagonal is steeper than its long edges,
                // and the corner of the drawn face below lies far to the right, above the line of the
                // diagonal. The side of a drawn face is taken from the edge that it shares.
                Packet slant;
                slant.sheetBy(path, Packet::BOTH, {{{-10000,5}, {0,-10}, {0,-140}, {-10000,-125}, {20000,-655}, {-5000,20000}}});
                slant.draw(nullptr, queue, ram, false, 0, scale, screenImage);
                const DrawData &x = queue.workloads[0].drawData;
                require(x.faceIndices.size() == 12, "faces of the slanted strip");
                for (size_t f = 0; f < 4; f++) require(area(x, f) > 0, "a slanted strip between drawn faces stays");
                // A strip whose first and fourth corners fall on one quarter pixel: the edge that the drawn face below
                // shares is an edge of both strip faces, with different longest edges. One drawn face gives one side.
                Packet pinch;
                pinch.sheetBy(path, Packet::BELOW, {{{0,105}, {10000,-125}, {8900,-230}, {0,95}, {-26000,450}, {0,20000}}});
                pinch.draw(nullptr, queue, ram, false, 0, scale, screenImage);
                const DrawData &y = queue.workloads[0].drawData;
                require(y.faceIndices.size() == 9, "faces of the pinched strip");
                require(area(y, 0) == 0 && area(y, 1) == 0 && area(y, 2) > 0,
                        "a strip with one drawn face on an edge of both its faces is left out");
                // A strip whose second face covers a pixel centre: that thin drawn face is part of
                // the edge-on surface, and its drawn neighbour below gives the strip its second side.
                Packet centred;
                centred.sheetBy(path, Packet::BOTH, {{{-30100,-165}, {30000,-145}, {30000,-260}, {-30100,-290}, {0,-20000}, {0,20000}}});
                centred.draw(nullptr, queue, ram, false, 0, scale, screenImage);
                const DrawData &z = queue.workloads[0].drawData;
                require(z.faceIndices.size() == 12, "faces of the strip with a centred face");
                for (size_t f = 0; f < 4; f++) require(area(z, f) > 0, "a strip with a thin drawn face between drawn faces stays");
                // A small strip whose faces each have two longest edges of one length on the quarter pixels: their
                // direction cannot be told, so the strip stays, whichever corner its second face starts with.
                for (const unsigned first : {0u, 1u, 2u}) {
                    const std::array<unsigned, 3> second{{0, 2, 3}};
                    Packet tie;
                    tie.mesh(path, {{{34,-17}, {-230,15}, {180,168}, {253,64}, {20000,20000}, {0,-25000}}},
                             {{{0, 1, 2}}, {{second[first], second[(first + 1) % 3], second[(first + 2) % 3]}}, {{3, 2, 4}}, {{0, 1, 5}}});
                    tie.draw(nullptr, queue, ram, false, 0, scale, screenImage);
                    const DrawData &t2 = queue.workloads[0].drawData;
                    require(t2.faceIndices.size() == 12, "faces of the strip with tied edges");
                    for (size_t f = 0; f < 2; f++) require(area(t2, f) > 0, "a strip with tied longest edges between drawn faces stays");
                }
                // The upper shared edge is nearly level, but on the quarter pixels it points 46.6
                // degrees away from the axis of the strip: it is not clearly an end, so the strip stays.
                Packet turned;
                turned.sheetBy(path, Packet::BOTH, {{{5,-145}, {200,-132}, {590,-250}, {5,-250}, {300,-20000}, {100,20000}}});
                turned.draw(nullptr, queue, ram, false, 0, scale, screenImage);
                const DrawData &t3 = queue.workloads[0].drawData;
                require(t3.faceIndices.size() == 12, "faces of the strip with a turned edge");
                for (size_t f = 0; f < 4; f++) require(area(t3, f) > 0, "a strip whose shared edge turns past 45 degrees on quarter pixels stays");
                // A culled edge-on face (the first, with a back cull) shares edges with the second face and with the
                // drawn face below. RT64 does not draw it, so it connects nothing: the second face has a drawn face on
                // one side only, and is left out.
                Packet culled;
                culled.mesh(path, {{{-30000,-10}, {30000,-10}, {29000,-125}, {-29000,-125}, {0,-20000}, {0,20000}}},
                            {{{0, 1, 2}}, {{0, 3, 2}}, {{3, 4, 2}}, {{0, 1, 5}}}, 0x400);
                culled.draw(nullptr, queue, ram, false, 0, scale, screenImage);
                const DrawData &t4 = queue.workloads[0].drawData;
                require(t4.faceIndices.size() == 12, "faces of the strip beside a culled face");
                require(area(t4, 1) == 0 && area(t4, 2) > 0 && area(t4, 3) > 0, "a culled edge-on face connects no group");
                for (bool sliverLast : {false, true}) {
                    Packet gap;
                    gap.crack(path, sliverLast);
                    gap.draw(nullptr, queue, ram, false, 0, 1.0, screenImage);
                    const DrawData one = queue.workloads[0].drawData;
                    gap.draw(nullptr, queue, ram, false, 0, scale, screenImage);
                    const DrawData &fine = queue.workloads[0].drawData;
                    require(fine.faceIndices.size() == 9, "faces of the crack");
                    const size_t sliver = sliverLast ? 2 : 0;
                    require(area(one, sliver) == 0 && area(fine, sliver) > 0, "the sliver between two faces stays");
                    for (unsigned j = 0; j < 3; j++) {
                        const auto &p = one.posScreen[one.faceIndices[sliver * 3 + j]];
                        const auto &q = fine.posScreen[fine.faceIndices[sliver * 3 + j]];
                        require(q.z == p.z, "the sliver keeps its 1x depths");
                    }
                    for (size_t f = 0; f < 3; f++) require(area(fine, f) > 0, "faces of the crack drawn");
                }
            }
        }
#ifdef RT64_PRIMITIVE_DEPTH_DELTA
        // Above 1x, a decal face without a base that is less than half a console pixel wide counts with depth delta
        // code 4 at most. A wider one, one with a base, and all faces at 1x or in an offscreen image keep
        // the plane's code. own has the codes of the same faces without the decal mode. Returns a bit for each lowered
        // face.
        const auto thinWidth = [](const DrawData &d, size_t f) {
            const uint32_t *ix = &d.faceIndices[f * 3];
            double length = 0;
            for (unsigned k = 0; k < 3; k++) {
                const auto &p = d.posScreen[ix[k]], &q = d.posScreen[ix[(k + 1) % 3]];
                length = std::max(length, double(std::hypot(double(q.x) - p.x, double(q.y) - p.y)));
            }
            const auto &p = d.posScreen[ix[0]], &q = d.posScreen[ix[1]], &t = d.posScreen[ix[2]];
            const double ux = double(q.x) - p.x, uy = double(q.y) - p.y, vx = double(t.x) - p.x, vy = double(t.y) - p.y;
            return std::fabs(ux * vy - uy * vx) / length;
        };
        const auto thinCodes = [&](const std::vector<uint8_t> &own, const DrawData &d, bool fine) {
            const size_t count = std::size(Packet::thinHeights);
            require(own.size() == count + 1 && d.indexedDeltaCodes.size() == count + 1, "faces of the thin decals");
            unsigned capped = 0;
            for (size_t f = 1; f <= count; f++) {
                const double width = thinWidth(d, f);
                const bool based = f == count;
                const unsigned plane = own[f] & 15, code = d.indexedDeltaCodes[f] & 15;
                require(plane > 4, "a steep depth plane");
                const bool cap = fine && !based && width < 0.5;
                require(code == (cap ? 4 : plane), "the depth delta code of a thin decal");
                require((d.indexedDeltaCodes[f] >> 4 != 0) == (based && fine),
                        "of the thin decals, only the one with a base has a tag");
                capped |= unsigned(cap) << f;
            }
            return capped;
        };
        for (double scale : {1.0, 2.0, 7.0, 28.0}) {
            for (const Packet::Image &image : {screenImage, shadowImage}) {
                Packet opaque, decal;
                opaque.thinDecals(path, 0x30, 0, true);
                opaque.draw(nullptr, queue, ram, false, 0, scale, image);
                const std::vector<uint8_t> turned = queue.workloads[0].drawData.indexedDeltaCodes;
                decal.thinDecals(path, 0xc10, 0, true);
                decal.draw(nullptr, queue, ram, false, 0, scale, image);
                const unsigned cappedTurned =
                    thinCodes(turned, queue.workloads[0].drawData, scale > 1 && image.address == screenImage.address);
                opaque = decal = {};
                opaque.thinDecals(path, 0x30);
                opaque.draw(nullptr, queue, ram, false, 0, scale, image);
                const std::vector<uint8_t> own = queue.workloads[0].drawData.indexedDeltaCodes;
                decal.thinDecals(path, 0xc10);
                decal.draw(nullptr, queue, ram, false, 0, scale, image);
                const bool fine = scale > 1 && image.address == screenImage.address;
                const unsigned capped = thinCodes(own, queue.workloads[0].drawData, fine);
                // The two lowest faces are thin, and the two highest without a base are not.
                require(fine ? (capped & 0x6) == 0x6 && !(capped & 0xc0) : !capped, "thin and wide decals");
                require(cappedTurned == capped, "the other winding of thin and wide decals");
                if (!fine) continue;
                // The decision runs again at the full sync, and for a second list of the picture. Each run gives the
                // same codes to the faces that were there. The second list has a base for each decal, so its decals
                // share a tag and keep the plane's code. The decals before those bases stay thin decals without a
                // base.
                uint32_t mi = 0;
                State state(ram.data(), &mi, []{});
                state.ext = {};
                state.ext.workloadQueue = &queue;
                const auto &codes = queue.workloads[0].drawData.indexedDeltaCodes;
                const std::vector<uint8_t> first = codes;
                GBI_CONKER::endFaces(state);
                require(codes == first, "a second decision of the thin decals");
                opaque.draw(nullptr, queue, ram, false, 0, scale, image, true, {}, true);
                decal.draw(nullptr, queue, ram, false, 0, scale, image, true, {}, true);
                const size_t n = first.size();
                require(codes.size() == 3 * n, "faces of three lists in one picture");
                for (size_t f = 1; f + 1 < n; f++) {
                    require(codes[f] == first[f], "a thin decal before a later base");
                    require((codes[2 * n + f] & 15) == (own[f] & 15) && codes[2 * n + f] >> 4 &&
                                codes[2 * n + f] >> 4 == codes[n + f] >> 4,
                            "a thin decal after its base");
                }
                const std::vector<uint8_t> all = codes;
                GBI_CONKER::endFaces(state);
                require(codes == all, "a second decision of three lists");
            }
        }
        // Exactly half a pixel is not thin. A thin decal with a smaller code than 4 keeps it. A thin decal that writes
        // depth also writes its smaller code to the stencil, so the console's test of a later decal over it allows less
        // depth. It is no base: a later decal with its corners gets no tag.
        for (double scale : {1.0, 2.0, 7.0, 28.0}) {
            for (uint32_t mode : {0xc10u, 0xc30u}) {
                const bool fine = scale > 1;
                Packet opaque, decal, over;
                opaque.thinMarks(path, 0x30);
                opaque.draw(nullptr, queue, ram, false, 0, scale, screenImage);
                const DrawData &d = queue.workloads[0].drawData;
                const std::vector<uint8_t> own = d.indexedDeltaCodes;
                require(own.size() == 3 && own[0] > 4 && own[1] > 4 && own[2] < 4,
                        "two steep depth planes and a shallow one");
                if (fine) {
                    require(thinWidth(d, 0) == 0.5 && thinWidth(d, 1) < 0.5 && thinWidth(d, 2) < 0.5,
                            "a face of exactly half a pixel and two thin ones");
                }
                const uint8_t thin = fine ? 4 : own[1];
                decal.thinMarks(path, mode);
                decal.draw(nullptr, queue, ram, false, 0, scale, screenImage);
                require(d.indexedDeltaCodes.size() == 3, "faces of the thin marks");
                require(d.indexedDeltaCodes[0] == own[0], "a decal of exactly half a pixel keeps its code");
                require(d.indexedDeltaCodes[1] == thin, "the code of a thin mark");
                require(d.indexedDeltaCodes[2] == own[2], "a thin decal on a shallow depth plane keeps its code");
                over.thinMarks(path, 0xc10, true);
                over.draw(nullptr, queue, ram, false, 0, scale, screenImage, true, {}, true);
                require(d.indexedDeltaCodes.size() == 5, "faces of the thin marks and of the later decals");
                const uint8_t *stored = RT64::Conker::faceCodes(interop::OtherMode{mode, 0}, d.indexedDeltaCodes, 1, 1);
                require(stored && *stored == thin, "the code that a thin decal writes with its depth");
                require(d.indexedDeltaCodes[3] == thin, "a later decal with the corners of a thin decal");
                require(thinWidth(d, 4) > 0.5 && d.indexedDeltaCodes[4] < 4, "a later wide decal over a thin decal");
            }
        }
        // The first list ends with two decals under a quarter pixel that edgeOn keeps, so they get the smaller code.
        // With the face of the second list, edgeOn leaves all three out. Then the second decision gives back the
        // planes' own codes. A face that is left out draws nothing, so no picture depends on this, only the rule that a
        // decision starts anew.
        for (double scale : {2.0, 7.0, 28.0}) {
            Packet corner, line;
            const DrawData &d = queue.workloads[0].drawData;
            const auto drawn = [&](size_t f) { return d.faceIndices[f * 3] != d.faceIndices[f * 3 + 1]; };
            corner.thinCorner(path, 0x30);
            corner.draw(nullptr, queue, ram, false, 0, scale, screenImage);
            const std::vector<uint8_t> own = d.indexedDeltaCodes;
            require(own.size() == 2 && own[0] > 4 && own[1] > 4, "two narrow faces on steep depth planes");
            corner = {};
            corner.thinCorner(path, 0xc10);
            corner.draw(nullptr, queue, ram, false, 0, scale, screenImage);
            require(drawn(0) && drawn(1) && thinWidth(d, 0) < 0.25 && thinWidth(d, 1) < 0.25,
                    "two decals under a quarter pixel that edgeOn keeps");
            require(d.indexedDeltaCodes == std::vector<uint8_t>{4, 4}, "the codes of two narrow decals");
            line.thinCorner(path, 0xc10, true);
            line.draw(nullptr, queue, ram, false, 0, scale, screenImage, true, {}, true);
            require(d.indexedDeltaCodes.size() == 3 && !drawn(0) && !drawn(1) && !drawn(2),
                    "a line that edgeOn leaves out");
            require(d.indexedDeltaCodes[0] == own[0] && d.indexedDeltaCodes[1] == own[1],
                    "a second decision starts from the planes' own codes");
            // A face of exactly a quarter pixel is not edge-on. A lower one is, and it is left out.
            line = {};
            line.thinMarks(path, 0x30, false, true);
            line.draw(nullptr, queue, ram, false, 0, scale, screenImage);
            require(d.indexedDeltaCodes.size() == 2 && drawn(0) && !drawn(1), "the limit of the edge-on faces");
            require(thinWidth(d, 0) == 0.25, "a face of exactly a quarter pixel");
        }
        // A thin decal over a base that RT64 culls has no drawn base, so it gets the smaller code. In the other winding
        // the base is drawn: the two share a tag, and the decal keeps its code.
        for (double scale : {2.0, 7.0, 28.0}) {
            const DrawData &d = queue.workloads[0].drawData;
            unsigned culled = 0, based = 0;
            for (const unsigned second : {1u, 2u}) {
                const std::array<unsigned, 3> t = {{0, second, 3 - second}};
                Packet p;
                p.twinMesh(path, {{{-10000, 0, 0}}, {{10000, 0, 0}}, {{300, 200, 6}}}, {t}, {t}, 0x400, 1);
                p.draw(nullptr, queue, ram, false, 0, scale, screenImage);
                require(d.indexedDeltaCodes.size() == 2 && thinWidth(d, 1) < 0.5, "a thin decal and its base");
                const unsigned own = d.indexedDeltaCodes[0] & 15, tag = d.indexedDeltaCodes[1] >> 4;
                require(own > 4, "a base on a steep depth plane");
                culled += d.indexedDeltaCodes[1] == 4;
                based += tag && d.indexedDeltaCodes[0] >> 4 == tag && (d.indexedDeltaCodes[1] & 15) == own;
            }
            require(culled == 1 && based == 1, "a thin decal over a culled base and over a drawn one");
            // Sixteen bases that all overlap. The last one is thin and has a drawn base, but no tag is free. Its decal
            // keeps the console's test alone, with its own code.
            std::vector<std::array<int, 3>> corners = {{{-10000, 0, 0}}, {{10000, 0, 0}},
                                                       {{-5000, 1000, 0}}, {{5000, 1000, 0}}, {{300, 1200, 6}}};
            std::vector<std::array<unsigned, 3>> faces;
            for (unsigned i = 0; i < 15; i++) {
                corners.push_back({{int(i) * 100, 20000, 0}});
                faces.push_back({{0, 1, 5 + i}});
            }
            faces.push_back({{2, 3, 4}});
            const unsigned usedUp = RT64::Conker::twinTagsUsedUp();
            Packet stack;
            stack.twinMesh(path, corners, faces, faces, 0, 1);
            stack.draw(nullptr, queue, ram, false, 0, scale, screenImage);
            require(d.indexedDeltaCodes.size() == 32 && RT64::Conker::twinTagsUsedUp() == usedUp + 1, "all tags taken");
            require(thinWidth(d, 31) < 0.5 && d.indexedDeltaCodes[15] > 4 && d.indexedDeltaCodes[15] < 16,
                    "a thin base without a tag");
            require(d.indexedDeltaCodes[31] == d.indexedDeltaCodes[15],
                    "a thin decal without a free tag keeps its code");
            // A thin decal whose fractions wind the other way is drawn in both windings, with one code.
            for (uint32_t cull : {0x200u, 0x400u}) {
                Packet twins, tiny;
                twins.tinyTwins(path, cull);
                twins.draw(nullptr, queue, ram, false, 0, scale, screenImage);
                require(d.indexedDeltaCodes.size() == 4, "a tiny base and its decal in both windings");
                const unsigned own = d.indexedDeltaCodes[0] & 15;
                tiny.tinyTwins(path, cull, false);
                tiny.draw(nullptr, queue, ram, false, 0, scale, screenImage);
                require(d.indexedDeltaCodes.size() == 2 && thinWidth(d, 0) < 0.5, "a tiny decal in both windings");
                require(own > 4 && d.indexedDeltaCodes == std::vector<uint8_t>{4, 4}, "both windings of a tiny decal");
            }
        }
        // An in-between picture is a walk of its own. It decides by the width that a decal has in it, not by the width
        // in the game's picture. While the faces grow at an even rate, the rule for thin decals nearly always starts or
        // ends once at most for each decal. The plane's own code can change more often.
        {
            const auto walkCodes = [&](uint32_t mode, bool fine) {
                auto x = std::make_shared<Conker::SampleTask>(), y = std::make_shared<Conker::SampleTask>();
                Packet low, high;
                low.thinDecals(path, mode);
                high.thinDecals(path, mode, 200);
                low.draw(x.get(), queue, ram, false, 0, fine ? 7.0 : 1.0, screenImage);
                high.draw(y.get(), queue, ram, false, 0, fine ? 7.0 : 1.0, screenImage);
                // The tasks keep the color image of the packet. It must be a screen of the game.
                for (auto *t : {x.get(), y.get()}) {
                    for (size_t i = 0; i < t->words.size(); i += 2) {
                        if (t->words[i] >> 24 != 0xff) continue;
                        t->words[i] = 0xff000000u | (uint32_t(screenImage.siz) << 19) | (screenImage.width - 1);
                        t->words[i + 1] = screenImage.address;
                    }
                }
                uint32_t mi = 0;
                State live(ram.data(), &mi, []{});
                EmulatorConfiguration emulator{};
                UserConfiguration user{};
                EnhancementConfiguration enhancements{};
                user.resolution = UserConfiguration::Resolution::Manual;
                user.resolutionMultiplier = fine ? 7.0 : 1.0;
                live.ext.emulatorConfig = &emulator;
                live.ext.userConfig = &user;
                live.ext.enhancementConfig = &enhancements;
                Conker::SamplePair pair;
                pair.start(2);
                require(pair.prepare(*x, *y), "pair of the thin decals");
                pair.schedule(y, 0, 1200, live);
                std::vector<DrawData> walks;
                for (unsigned tick = 0; tick < 1200; tick += 60) {
                    const auto *w = pair.walkedAt(tick, true);
                    require(w, "an in-between picture of the thin decals");
                    walks.push_back(w->drawData);
                }
                pair.drop();
                return walks;
            };
            for (bool fine : {false, true}) {
                const auto own = walkCodes(0x30, fine), decals = walkCodes(0xc10, fine);
                unsigned last = 0, changes = 0, between = 0;
                for (size_t i = 0; i < decals.size(); i++) {
                    const unsigned capped = thinCodes(own[i].indexedDeltaCodes, decals[i], fine);
                    if (i) {
                        require(!(capped & ~last), "a growing decal does not become thin again");
                        changes += capped != last;
                    }
                    between += capped != 0;
                    last = capped;
                }
                require(fine ? changes >= 2 && between >= 2 : !changes && !between, "in-between pictures of the thin decals");
            }
        }
        puts("thin decals passed");
        // Above 1x, a decal face and its base face (the earlier depth-writing face with the same screen corners)
        // share a tag in the high half of their delta code bytes. Other faces, and all faces at 1x or
        // in an offscreen image, keep tag 0. A second draw into the same workload starts a new book.
        {
            Packet pair4;
            pair4.twins(path);
            for (double scale : {1.0, 7.0, 28.0}) {
                for (const Packet::Image &image : {screenImage, shadowImage}) {
                    for (int again = 0; again < 2; again++) {
                        pair4.draw(nullptr, queue, ram, false, 0, scale, image);
                        const auto &codes = queue.workloads[0].drawData.indexedDeltaCodes;
                        require(codes.size() == 6, "faces of the twin packet");
                        const bool tagged = scale > 1 && image.address == screenImage.address;
                        const unsigned tag = codes[0] >> 4;
                        require(tagged ? tag == 1 : tag == 0, "base face tag");
                        require((codes[2] >> 4) == tag, "both draws of the base share its tag");
                        require((codes[1] >> 4) == 0 && (codes[4] >> 4) == 0, "faces without a twin keep tag 0");
                        require((codes[3] >> 4) == tag && (codes[5] >> 4) == tag, "decal twins share the base's tag");
                        // A face nearer than the base over its screen corners is another surface: it keeps tag 0,
                        // and the decals still share the tag of the base and of its draw in the other winding.
                        Packet front;
                        front.twins(path, 0xc10, true);
                        front.draw(nullptr, queue, ram, false, 0, scale, image);
                        const auto &frontCodes = queue.workloads[0].drawData.indexedDeltaCodes;
                        require(frontCodes.size() == 6, "faces of the twin packet with a nearer face");
                        require((frontCodes[1] >> 4) == 0, "a nearer face over the base's corners is not its twin");
                        require((frontCodes[0] >> 4) == tag && (frontCodes[2] >> 4) == tag && (frontCodes[3] >> 4) == tag &&
                                    (frontCodes[5] >> 4) == tag,
                                "the base in both windings and its decals keep their tag beside a nearer face");
                        // A level edge (the first two corners at one height): the plane depths of the corners then
                        // depend on the order of the corners, but the twin key does not.
                        Packet level;
                        level.twins(path, 0xc10, false, true);
                        level.draw(nullptr, queue, ram, false, 0, scale, image);
                        const auto &levelCodes = queue.workloads[0].drawData.indexedDeltaCodes;
                        require(levelCodes.size() == 6, "faces of the twin packet with a level edge");
                        const unsigned levelTag = levelCodes[0] >> 4;
                        require(tagged ? levelTag != 0 : levelTag == 0, "base face tag with a level edge");
                        require((levelCodes[2] >> 4) == levelTag && (levelCodes[3] >> 4) == levelTag && (levelCodes[5] >> 4) == levelTag,
                                "a base with a level edge and its decals share one tag in every order of their corners");
                        require((levelCodes[1] >> 4) == 0 && (levelCodes[4] >> 4) == 0, "faces without a twin keep tag 0 beside a level edge");
                        pair4.draw(nullptr, queue, ram, false, 0, scale, image);
                        if (tagged && again == 0) {
                            // The same decals with the primitive depth keep the tag, and the renderer hands the code
                            // bytes of such a decal to the shader (with tag 0 the shader accepts every sample).
                            Packet prim;
                            prim.twins(path, 0xc14);
                            prim.draw(nullptr, queue, ram, false, 0, scale, image);
                            const auto &primCodes = queue.workloads[0].drawData.indexedDeltaCodes;
                            require(primCodes.size() == 6 && (primCodes[3] >> 4) == 1 && (primCodes[0] >> 4) == 1,
                                    "a primitive-depth decal shares its base's tag");
                            require(RT64::Conker::facesCarryCodes(interop::OtherMode{0xc14, 0}),
                                    "the renderer passes the code of a primitive-depth decal");
                            // A raw call can end past the codes: rectangles share the raw position stream but get
                            // codes only when a later raw triangle pads them. Such a call passes no codes. Reading past
                            // the end gives a primitive-depth decal rectangle a random tag, also at 1x.
                            const std::vector<uint8_t> four(4, 3);
                            require(RT64::Conker::faceCodes(interop::OtherMode{0xc14, 0}, four, 2, 2) == four.data() + 2,
                                    "a call within the codes passes them");
                            require(RT64::Conker::faceCodes(interop::OtherMode{0xc14, 0}, four, 3, 2) == nullptr &&
                                    RT64::Conker::faceCodes(interop::OtherMode{0xc14, 0}, four, 4, 1) == nullptr,
                                    "a call past the end of the codes passes none");
                            require(RT64::Conker::facesCarryCodes(interop::OtherMode{0xc10, 0}) &&
                                    RT64::Conker::facesCarryCodes(interop::OtherMode{0x30, 0}) &&
                                    !RT64::Conker::facesCarryCodes(interop::OtherMode{0x34, 0}),
                                    "the renderer passes the codes of depth writers and decals only");
                            // Tags of overlapping bases differ: after 15 groups the next tag is one that no base
                            // under the new one carries (base 16 over base 1).
                            Packet many;
                            many.manyTwins(path);
                            many.draw(nullptr, queue, ram, false, 0, scale, image);
                            const auto &manyCodes = queue.workloads[0].drawData.indexedDeltaCodes;
                            require(manyCodes.size() == 32, "faces of the sixteen twins");
                            const auto tagOf = [&](int g) { return manyCodes[(g / 8) * 16 + g % 8] >> 4; };
                            for (int g = 0; g < 16; g++) {
                                require(tagOf(g) != 0 && (manyCodes[(g / 8) * 16 + 8 + g % 8] >> 4) == tagOf(g),
                                        "each of the sixteen decals shares its base's tag");
                            }
                            require(tagOf(15) != tagOf(0), "overlapping bases get different tags");
                            const unsigned usedUp = RT64::Conker::twinTagsUsedUp();
                            // Sixteen bases that all overlap: the sixteenth decal finds no free tag. It keeps the
                            // console's test alone (tag 0), and the book counts it.
                            Packet stack;
                            stack.manyTwins(path, true);
                            stack.draw(nullptr, queue, ram, false, 0, scale, image);
                            const auto &stackCodes = queue.workloads[0].drawData.indexedDeltaCodes;
                            require(stackCodes.size() == 32, "faces of the sixteen stacked twins");
                            for (int g = 0; g < 15; g++) {
                                require((stackCodes[(g / 8) * 16 + g % 8] >> 4) == unsigned(g + 1) &&
                                        (stackCodes[(g / 8) * 16 + 8 + g % 8] >> 4) == unsigned(g + 1),
                                        "fifteen stacked decals share their bases' tags");
                            }
                            require((stackCodes[23] >> 4) == 0 && (stackCodes[31] >> 4) == 0,
                                    "the sixteenth stacked decal keeps the console's test");
                            require(RT64::Conker::twinTagsUsedUp() == usedUp + 1, "a decal without a free tag is counted");
                            // A face that edgeOn leaves out is collapsed onto its first
                            // corner. Collapsed bases and decals with the same first corner
                            // would share that one-point key; none of them takes a tag.
                            Packet flat;
                            flat.edgeOnTwins(path);
                            flat.draw(nullptr, queue, ram, false, 0, scale, image);
                            const auto &flatData = queue.workloads[0].drawData;
                            require(flatData.indexedDeltaCodes.size() == 4, "faces of the edge-on twins");
                            for (size_t f = 0; f < 4; f++) {
                                require(flatData.faceIndices[f * 3 + 1] == flatData.faceIndices[f * 3] &&
                                            flatData.faceIndices[f * 3 + 2] == flatData.faceIndices[f * 3],
                                        "edge-on twins are left out above 1x");
                                require((flatData.indexedDeltaCodes[f] >> 4) == 0, "a face that edgeOn leaves out takes no twin tag");
                            }
                            // The strip's group is decided at the end of the picture, when the drawn faces on both
                            // sides are there: it stays, and the tags come from that final state. Each strip face is
                            // a base, and its decal shares its tag (tags given at each face left a
                            // restored base with tag 0).
                            Packet restored;
                            restored.restoredTwins(path);
                            restored.draw(nullptr, queue, ram, false, 0, scale, image);
                            const auto &restoredData = queue.workloads[0].drawData;
                            require(restoredData.indexedDeltaCodes.size() == 6, "faces of the restored twins");
                            for (size_t f : {0u, 1u, 4u, 5u}) {
                                require(restoredData.faceIndices[f * 3 + 1] != restoredData.faceIndices[f * 3] ||
                                            restoredData.faceIndices[f * 3 + 2] != restoredData.faceIndices[f * 3],
                                        "the strip and its decals are drawn");
                            }
                            for (size_t f : {0u, 1u}) {
                                const unsigned tag = restoredData.indexedDeltaCodes[f] >> 4;
                                require(tag != 0 && (restoredData.indexedDeltaCodes[f + 4] >> 4) == tag,
                                        "a strip base whose group stays and its decal share one tag");
                            }
                            for (size_t f : {2u, 3u}) {
                                require((restoredData.indexedDeltaCodes[f] >> 4) == 0, "the drawn faces without decals take no tag");
                            }
                            // The strip drawn again after its drawn faces: both draws of its corners are bases, and
                            // they and the decal share one tag, so the decal passes on either draw (a tag
                            // on the second draw only let the decal pass nowhere on the first).
                            Packet restoredTwice;
                            restoredTwice.restoredTwins(path, true);
                            restoredTwice.draw(nullptr, queue, ram, false, 0, scale, image);
                            const auto &twiceData = queue.workloads[0].drawData;
                            require(twiceData.indexedDeltaCodes.size() == 8, "faces of the restored twins drawn twice");
                            for (size_t f = 0; f < 8; f++) {
                                require(twiceData.faceIndices[f * 3 + 1] != twiceData.faceIndices[f * 3] ||
                                            twiceData.faceIndices[f * 3 + 2] != twiceData.faceIndices[f * 3],
                                        "the strip drawn twice, its drawn faces and its decals are drawn");
                            }
                            for (size_t f : {0u, 1u}) {
                                const unsigned tag = twiceData.indexedDeltaCodes[f] >> 4;
                                require(tag != 0 && (twiceData.indexedDeltaCodes[f + 4] >> 4) == tag &&
                                            (twiceData.indexedDeltaCodes[f + 6] >> 4) == tag,
                                        "both draws of a strip base and its decal share one tag");
                            }
                            // The decals right after the strip, and the drawn faces last: when the decals come, the
                            // strip has a drawn face on no side, but its group stays at the end of the picture, and
                            // the decals share the tags of their bases.
                            Packet decalsFirst;
                            decalsFirst.restoredTwins(path, false, true);
                            decalsFirst.draw(nullptr, queue, ram, false, 0, scale, image);
                            const auto &firstData = queue.workloads[0].drawData;
                            require(firstData.indexedDeltaCodes.size() == 6, "faces of the twins before the drawn faces");
                            for (size_t f : {0u, 1u}) {
                                const unsigned tag = firstData.indexedDeltaCodes[f] >> 4;
                                require(firstData.faceIndices[f * 3 + 1] != firstData.faceIndices[f * 3] &&
                                            tag != 0 && (firstData.indexedDeltaCodes[f + 2] >> 4) == tag,
                                        "a decal drawn before its base's group is decided shares its base's tag");
                            }
                            // A face drawn in both windings adds two faces. twins runs for
                            // each of them after the codes are resized, so both draws of the base and both draws of
                            // its decal share one tag.
                            for (const uint32_t cull : {0x200u, 0x400u}) {
                                Packet both;
                                both.tinyTwins(path, cull);
                                both.draw(nullptr, queue, ram, false, 0, scale, image);
                                const auto &bothData = queue.workloads[0].drawData;
                                require(bothData.faceIndices.size() == 12 && bothData.indexedDeltaCodes.size() == 4,
                                        "faces of the tiny twins in both windings");
                                for (size_t f = 0; f < 4; f++) {
                                    require((bothData.indexedDeltaCodes[f] >> 4) == 1,
                                            "both windings of a base and of its decal share a tag");
                                }
                            }
                            // Bases that only touch can share a tag: a decal has its base's corners, so it covers no
                            // sample of a face that shares only an edge or a corner with the base.
                            Packet fan;
                            fan.fanTwins(path);
                            fan.draw(nullptr, queue, ram, false, 0, scale, image);
                            const auto &fanCodes = queue.workloads[0].drawData.indexedDeltaCodes;
                            require(fanCodes.size() == 32, "faces of the fan of twins");
                            for (int g = 0; g < 16; g++) {
                                require((fanCodes[g] >> 4) != 0 && (fanCodes[16 + g] >> 4) == (fanCodes[g] >> 4),
                                        "each decal of a fan of sixteen touching bases gets its base's tag");
                            }
                        }
                    }
                }
            }
        }
        twinSearch(path, queue, ram);
#endif
        edgeOnSearch(path, queue, ram);
        edgeOnObjects(path, queue, ram);
        require(!pair.prepare({}, current) && !pair.build(0.5f), "missing previous task");

        // A texture in either screen slot can read an earlier picture.
        // Reject it before the private interpreter touches the new packet.
        for (uint32_t address : {0x1000u, 0x100000u, 0x200000u}) {
            Conker::SampleTask feedback;
            Conker::Groups active;
            ConkerSideList side{};
            side.submission.swap = 1;
            side.matrixCount = uint32_t(b.matrices.size());
            side.matrices = b.matrices.data();
            side.groups = b.groups.data();
            const uint32_t list[] = {0xfd100000, address, 0xe9000000, 0, 0xdf000000, 0};
            const uint32_t h[] = {0x31494247, 1, 6, uint32_t(b.bytes.size()), 0x450000, b.data};
            feedback.capture(active, h, list, b.bytes.data(), side);
            require(feedback.failure && !active.record && !pair.prepare(current, feedback), "screen feedback");
        }

        // A cut, singular pose or handedness change holds just this model.
        // The camera and the lens continue to move.
        for (int scale : {1, 0, -1}) {
            Packet bad = a;
            if (scale == 1) bad.groups[2].id++;
            else bad.setInteger(2, 0, scale);
            bad.draw(&previous, queue, ram);
            if (!pair.prepare(previous, current)) throw std::runtime_error(pair.failure);
            const float x = build(0.5f).drawData.posScreen[0].x;
            require(x > 189 && x < 191, "held model");
        }

        // A new detail level draws a bone with no command partner. The game
        // thread gives the old pose of the same bone, and the bone moves
        // as if it were matched. Without the pose it is held.
        {
            Packet old = a, posed = b;
            old.groups[2].id += 50;
            const size_t offset = a.words.at(2*a.matrices.at(2).command.index+1) - 0x500000;
            posed.groups[2].posed = 1;
            std::memcpy(posed.groups[2].pose, a.bytes.data() + offset, 64);
            old.draw(&previous, queue, ram);
            posed.draw(&current, queue, ram);
            if (!pair.prepare(previous, current)) throw std::runtime_error(pair.failure);
            require(build(0.5f).drawData.posScreen[0].x == 160, "posed bone after a level change");
            posed.groups[2].posed = 0;
            posed.draw(&current, queue, ram);
            if (!pair.prepare(previous, current)) throw std::runtime_error(pair.failure);
            const float x = build(0.5f).drawData.posScreen[0].x;
            require(x > 189 && x < 191, "held bone without a pose");
            b.draw(&current, queue, ram);
        }

        // Rotate by 90 degrees at the first endpoint. At the midpoint
        // (3, 1) rotates to (sqrt(2), 2*sqrt(2)), with unit scale.
        a.setInteger(2, 0, 0);
        a.setInteger(2, 1, 1);
        a.setInteger(2, 4, -1);
        a.setInteger(2, 5, 0);
        a.draw(&previous, queue, ram);
        if (!pair.prepare(previous, current)) throw std::runtime_error(pair.failure);
        const auto p = build(0.5f).drawData.posScreen[1];
        require(p.x > 180 && p.x < 182 && p.y > 97 && p.y < 100, "rotation arc");
        const float early = build(0.25f).drawData.posScreen[1].x;
        const float late = build(0.75f).drawData.posScreen[1].x;
        require(early < p.x && late > p.x, "rotation direction");

        auto midpoint = [&](Packet &from, Packet &to) -> const DrawData & {
            from.draw(&previous, queue, ram);
            to.draw(&current, queue, ram);
            to.draw(nullptr, queue, ram);
            if (!pair.prepare(previous, current)) throw std::runtime_error(pair.failure);
            sameMesh(control, pair.endpoint());
            sameMesh(control, build(1));
            return build(0.5f).drawData;
        };

        Packet setup;
        setup.begin(path);
        // A bone that is hidden in both pictures moves with its position. Hidden in one picture, or flat, it holds. The
        // camera moves 40 pixels and the bone 80. All this also holds when the game thread gives the previous pose after
        // a change of the detail level.
        for (int n = 0; n < 8; n++) {
            Packet from = setup, to = setup;
            from.perspective(-2, -4);
            to.perspective(2, 4);
            for (int k : {0, 1, 2, 4, 5, 6, 8, 9, 10}) {
                if (n % 4 != 1) from.setInteger(2, k, n % 4 == 3 && k == 5);
                if (n % 4 != 2) to.setInteger(2, k, n % 4 == 3 && k == 5);
            }
            if (n >= 4) {
                const size_t offset = from.words.at(2*from.matrices.at(2).command.index+1) - 0x500000;
                to.groups[2].posed = 1;
                std::memcpy(to.groups[2].pose, from.bytes.data() + offset, 64);
                from.groups[2].id += 50;
            }
            from.end();
            to.end();
            midpoint(from, to);
            for (float weight : {0.25f, 0.5f, 0.75f}) {
                const auto &corners = build(weight).drawData.posScreen;
                const float x = n % 4 ? 180 + 40 * weight : 100 + 120 * weight;
                require(std::abs(float(corners.at(0).x) - x) < 0.5f, "the position of a hidden bone");
                if (n % 4 == 0) require(corners.at(1).x == corners.at(0).x && corners.at(1).y == corners.at(0).y, "a hidden bone is one point");
            }
        }
        puts("hidden bones passed");
        for (bool expanded : {false, true}) {
            Packet from = setup, to = setup;
            from.perspective(-2, -4);
            to.perspective(2, 4);
            from.end();
            to.end();
            from.draw(&previous, queue, ram, expanded);
            to.draw(&current, queue, ram, expanded);
            require(pair.prepare(previous, current), "moving camera and actor");
            Conker::DisplayClock clock;
            clock.latch(1, 120, 876, 648, {});
            auto interval = clock.latch(3, 120, 876, 648, {});
            unsigned count = 0;
            for (unsigned i = interval.first; i <= interval.span; i += 60) {
                const auto &mesh = build(float(i) / interval.span).drawData;
                const auto &v = mesh.posScreen.at(mesh.faceIndices.at(0));
                require(std::isfinite(float(v.y)) && std::isfinite(float(v.z)) &&
                        std::abs(float(v.x) - (100 + 30 * ++count)) < 0.5f, "ordered sample");
            }
            require(count == 4, "two-field 120 Hz cadence");
            for (auto &g : to.groups) g.id += 100;
            to.draw(&current, queue, ram, expanded);
            require(pair.prepare(previous, current), "camera cut");
            sameMesh(queue.workloads[0], build(0.25f));
        }
        puts("ordered camera and actor poses and cuts passed at both aspects");
        // The bones of a silhouette move under the light of the current picture. Under another projection without a
        // group they hold. The view after it moves as before.
        for (ConkerSource source : {SIDE_SHADOW, SIDE_UNKNOWN}) {
            Packet from = setup, to = setup;
            from.silhouette(-2, -4, source);
            to.silhouette(2, 4, source);
            from.perspective(-2, -4);
            to.perspective(2, 4);
            from.end();
            to.end();
            from.draw(&previous, queue, ram);
            to.draw(&current, queue, ram);
            to.draw(nullptr, queue, ram);
            require(pair.prepare(previous, current), "silhouette pair");
            sameMesh(queue.workloads[0], build(1));
            for (float weight : {0.25f, 0.5f, 0.75f}) {
                const auto &mesh = build(weight).drawData;
                const auto x = [&](unsigned face) { return float(mesh.posScreen.at(mesh.faceIndices.at(3 * face)).x); };
                const float shadow = source == SIDE_SHADOW ? 180 + 80 * (weight - 0.5f) : 220;
                require(std::abs(x(0) - shadow) < 0.5f, "the bones of a silhouette");
                require(std::abs(x(1) - (100 + 120 * weight)) < 0.5f, "the actor after a silhouette");
            }
        }
        puts("silhouette of a shadow passed");
        // The late look: the world and the sky of the player take the same late turn, or neither takes it.
        bool together = true;
        for (double offset : {0.0, 0.3, 4.0, 6.0}) {
            for (bool paired : {true, false}) {
                Packet from = setup, to = setup;
                from.steepSky(-3, 30, offset, paired);
                to.steepSky(0, 30, offset, paired);
                from.draw(&previous, queue, ram);
                to.draw(&current, queue, ram);
                Conker::SamplePair looked;
                require(looked.prepare(previous, current), "a steep view with a sky");
                const auto place = [&](double yaw, unsigned face) {
                    looked.late = [yaw](float, bool) { Conker::LateTurn t; t.on = yaw != 0; t.yaw = yaw; return t; };
                    const auto *w = looked.build(0.5f);
                    require(w, "a late picture of a steep view");
                    return float(w->drawData.posScreen.at(w->drawData.faceIndices.at(3 * face)).x);
                };
                const float world = place(12, 0) - place(0, 0), sky = place(12, 1) - place(0, 1);
                if (paired ? std::abs(world) < 20 || std::abs(world - sky) > 0.1f * std::abs(world) : world != 0 || sky != 0) {
                    fprintf(stderr, "yaw offset %g, sky %s group: the late turn moves the world by %.2f and the sky by %.2f pixels\n",
                            offset, paired ? "with a" : "without", world, sky);
                    together = false;
                }
            }
        }
        require(together, "the world and the sky take the same late turn, or neither");
        // A cut gives the views new groups. Each picture then shows the new view, and the late turn must know it.
        for (bool cut : {false, true}) {
            Packet from = setup, to = setup;
            from.steepSky(-3, 30, 0);
            to.steepSky(0, 30, 0);
            for (auto &g : to.groups) if (g.id && cut) g.id += 100;
            from.draw(&previous, queue, ram);
            to.draw(&current, queue, ram);
            Conker::SamplePair looked;
            require(looked.prepare(previous, current), "a cut of the view with a late turn");
            unsigned asked = 0, held = 0;
            looked.late = [&](float, bool whole) { asked++; held += whole; return Conker::LateTurn{}; };
            require(looked.build(0.5f) && asked == 1 && held == unsigned(cut), "the late turn after a cut counts from the new view");
            const auto place = [&](double yaw) {
                looked.late = [yaw](float, bool) { Conker::LateTurn t; t.on = true; t.yaw = yaw; return t; };
                const auto *w = looked.build(0.5f);
                return float(w->drawData.posScreen.at(w->drawData.faceIndices.at(0)).x);
            };
            require(std::abs(place(12) - place(0)) > 20, "a late turn also after a cut");
        }
        {
            // The HUD never turns, also when the player looks exactly into its direction.
            Packet from = setup, to = setup;
            from.steepSky(0, 0, 0, true, true);
            to.steepSky(0, 0, 0, true, true);
            from.draw(&previous, queue, ram);
            to.draw(&current, queue, ram);
            Conker::SamplePair looked;
            require(looked.prepare(previous, current), "a level view with a HUD");
            const auto place = [&](double yaw, unsigned face) {
                looked.late = [yaw](float, bool) { Conker::LateTurn t; t.on = true; t.yaw = yaw; return t; };
                const auto *w = looked.build(0.5f);
                return float(w->drawData.posScreen.at(w->drawData.faceIndices.at(3 * face)).x);
            };
            const float world = place(5, 0) - place(0, 0), sky = place(5, 1) - place(0, 1), hud = place(5, 2) - place(0, 2);
            if (std::abs(world) < 10 || std::abs(sky) < 10 || hud != 0) fprintf(stderr, "world %.2f, sky %.2f, HUD %.2f pixels\n", world, sky, hud);
            require(std::abs(world) >= 10 && std::abs(sky) >= 10 && hud == 0, "the HUD has no late turn");
        }
        puts("the world and the sky took the same late turn in a steep view");
        // The first projection disappears at +36. Only the unrelated
        // orthographic draw survives. At +12 both triangles are visible.
        Packet left = setup, right = setup;
        left.perspective(-12, 0);
        right.perspective(36, 0);
        Packet repeatedLeft = left, repeatedRight = right;
        for (Packet *packet : {&left, &right}) {
            packet->matrix(7, 0, {4096,0,0,0, 0,4096,0,0, 0,0,4096,0, 0,0,0,65536});
            packet->matrix(3, 0, Packet::translate(0, 0));
            packet->otherTriangle();
            packet->end();
        }
        const auto &camera = midpoint(left, right);
        require(control.drawData.faceIndices.size() == 3 && camera.faceIndices.size() == 6 &&
                camera.posScreen[camera.faceIndices[0]].x == 279.75f, "clipped camera at half weight");
        const auto &reverse = midpoint(right, left);
        require(reverse.faceIndices.size() == 6 && reverse.posScreen[reverse.faceIndices[0]].x == 279.75f,
                "clipped previous camera");

        // A second setup of the same camera can survive in both pictures.
        // It must not take the only match away from the clipped first use.
        repeatedLeft.perspective(-12, 12);
        repeatedRight.perspective(36, -24);
        for (Packet *packet : {&repeatedLeft, &repeatedRight}) {
            packet->groups.back().id = 0;
            packet->end();
        }
        const auto &repeated = midpoint(repeatedLeft, repeatedRight);
        require(repeated.faceIndices.size() == 6 && repeated.posScreen[repeated.faceIndices[0]].x == 279.75f &&
                repeated.posScreen[repeated.faceIndices[3]].x == 40, "repeated camera after clipping");

        Packet outsideLeft = setup, outsideRight = setup;
        outsideLeft.perspective(-36, 0);
        outsideRight.perspective(36, 0);
        outsideLeft.end();
        outsideRight.end();
        const auto &crossing = midpoint(outsideLeft, outsideRight);
        require(control.drawData.faceIndices.empty() && crossing.faceIndices.size() == 3 &&
                crossing.posScreen[crossing.faceIndices[0]].x == 160, "both endpoints clipped");

        // A pair takes the walk of its previous task from the last pair.
        // Its samples must equal those of a pair that walks both tasks.
        {
            Packet first = setup, second = setup, third = setup;
            first.perspective(-2, -4);
            second.perspective(2, 4);
            third.perspective(6, 12);
            for (Packet *packet : {&first, &second, &third}) packet->end();
            Conker::SampleTask x, y, z;
            first.draw(&x, queue, ram);
            second.draw(&y, queue, ram);
            third.draw(&z, queue, ram);
            Conker::SamplePair chained, fresh;
            require(chained.prepare(x, y) && chained.walks == 2, "first pair walks both tasks");
            require(chained.build(0.5f) && chained.walks == 3, "a sample walks once");
            require(chained.prepare(y, z) && chained.walks == 4, "chained pair walks only its new task");
            require(fresh.prepare(y, z) && fresh.walks == 2, "fresh pair");
            for (float weight : {0.25f, 0.5f, 0.75f, 1.0f}) {
                const auto *a = chained.build(weight), *b = fresh.build(weight);
                require(a && b, "chained and fresh samples");
                sameMesh(*a, *b);
            }
            require(chained.prepare(x, y) && chained.walks == 10, "a new previous task is walked again");

            // A failed walk leaves nothing to reuse. A task whose vertex loads
            // do not match fails in decode, as the previous or the current task.
            Conker::SampleTask bad;
            second.draw(&bad, queue, ram);
            require(!bad.failure && !bad.loads.empty(), "a task to break");
            bad.loads[0].world ^= 1;
            Conker::SamplePair broken, again;
            require(broken.prepare(x, y) && !broken.prepare(bad, z) && broken.failure, "a failed previous walk");
            const unsigned before = broken.walks;
            require(broken.prepare(z, x) && broken.walks == before + 2, "a pair after a failed walk walks both tasks");
            require(again.prepare(z, x), "fresh pair after the failure");
            for (float weight : {0.25f, 0.75f}) {
                const auto *a = broken.build(weight), *b = again.build(weight);
                require(a && b, "samples after a failed walk");
                sameMesh(*a, *b);
            }
            require(broken.prepare(x, y) && !broken.prepare(y, bad) && broken.failure, "a failed current walk");
            require(!broken.prepare(bad, z) && broken.failure, "a failed walk is walked again");
            // After a failed current walk, the next pair walks its previous task again.
            // The failed task has the shape of x, so a stale walk would show.
            Conker::SampleTask other;
            first.draw(&other, queue, ram);
            require(!other.failure && !other.loads.empty(), "another task to break");
            other.loads[0].world ^= 1;
            Conker::SamplePair after;
            require(broken.prepare(x, y) && !broken.prepare(y, other) && broken.failure, "a failed current walk again");
            const unsigned failed = broken.walks;
            require(broken.prepare(y, z) && broken.walks == failed + 2 && after.prepare(y, z),
                    "a pair after a failed current walk walks both tasks");
            sameMesh(broken.endpoint(), after.endpoint());
            for (float weight : {0.25f, 0.75f}) {
                const auto *a = broken.build(weight), *b = after.build(weight);
                require(a && b, "samples after a failed current walk");
                sameMesh(*a, *b);
            }
        }

        // Walks on worker threads equal walks on the caller, for every count of
        // workers. The early walk of the current task replaces the walk of prepare.
        // A late or failed walk leaves its tick to the caller.
        {
            Packet first = setup, second = setup, third = setup;
            first.perspective(-2, -4);
            second.perspective(2, 4);
            third.perspective(6, 12);
            for (Packet *packet : {&first, &second, &third}) packet->end();
            auto x = std::make_shared<Conker::SampleTask>(), y = std::make_shared<Conker::SampleTask>(),
                 z = std::make_shared<Conker::SampleTask>();
            first.draw(x.get(), queue, ram);
            second.draw(y.get(), queue, ram);
            third.draw(z.get(), queue, ram);
            constexpr unsigned span = 300;
            Conker::SamplePair caller;
            require(caller.workers() == 0 && caller.prepare(*x, *y), "caller pair");
            std::vector<uint64_t> want;
            for (unsigned tick = 0; tick < span; tick += 60) {
                const auto *w = caller.build(float(tick) / span);
                require(w, "caller sample");
                want.push_back(Conker::drawDigest(*w));
            }
            require(want.front() != want.back(), "the samples move");
            const uint64_t endpoint = Conker::drawDigest(caller.endpoint());
            uint32_t mi = 0;
            State live(ram.data(), &mi, []{});
            EmulatorConfiguration emulator{};
            UserConfiguration user{};
            EnhancementConfiguration enhancements{};
            live.ext.emulatorConfig = &emulator;
            live.ext.userConfig = &user;
            live.ext.enhancementConfig = &enhancements;
            for (unsigned count : {1u, 2u, 4u, 8u}) {
                Conker::SamplePair pair;
                pair.start(count);
                require(pair.workers() == count, "worker count");
                require(pair.prepare(*x, *y), "pair of the workers");
                pair.schedule(y, 0, span, live);
                for (unsigned tick = 0, k = 0; tick < span; tick += 60, k++) {
                    const auto *w = pair.walkedAt(tick, true);
                    require(w && Conker::drawDigest(*w) == want[k], "worker sample");
                }
                pair.drop();
                pair.early(z);
                pair.settle(); // as at a capture, long before the next prepare
                const unsigned walks = pair.walks;
                const bool prepared = pair.prepare(*y, *z);
                require(prepared && pair.earlyWalks == 1 && pair.walks == walks, "early walk");
                Conker::SamplePair fresh;
                require(fresh.prepare(*y, *z), "fresh pair");
                require(Conker::drawDigest(pair.endpoint()) == Conker::drawDigest(fresh.endpoint()), "early endpoint");
                require(Conker::drawDigest(*pair.build(0.5f)) == Conker::drawDigest(*fresh.build(0.5f)), "early sample");
            }
            require(endpoint == Conker::drawDigest(caller.endpoint()), "caller endpoint unchanged");

            // A frame rate of every 2nd display tick: the workers walk those ticks alone.
            {
                Conker::SamplePair pair;
                pair.start(2);
                require(pair.prepare(*x, *y), "pair of every 2nd tick");
                pair.schedule(y, 60, span, live, 120);
                for (unsigned tick = 60; tick < span; tick += 60) {
                    const auto *w = pair.walkedAt(tick, true);
                    require(tick % 120 == 60 ? w && Conker::drawDigest(*w) == want[tick / 60] : !w,
                            "a walk of every 2nd tick");
                }
                pair.drop();
            }

            // The late look: no more walks run ahead of their pictures than its lead says, also with a free worker.
            for (unsigned lead = 0; lead <= 4; lead++) {
                Conker::SamplePair pair;
                unsigned asked = 0;
                pair.start(4);
                pair.lead = lead;
                pair.late = [&](float, bool) { asked++; return Conker::LateTurn{}; };
                require(pair.prepare(*x, *y), "pair of the late look");
                pair.schedule(y, 0, span, live);
                if (asked != lead) fprintf(stderr, "%u walks ahead with a lead of %u\n", asked, lead);
                require(asked == lead, "the walks ahead of the late look");
                pair.drop();
            }

            // A late early walk: prepare waits a short time, then walks the
            // current task here. The late walk ends on its own.
            {
                Conker::SamplePair pair, fresh;
                pair.start(2);
                require(pair.prepare(*x, *y), "pair before a late early walk");
                pair.plant.lateMs = 300;
                pair.early(z);
                pair.settle(true);
                const unsigned walks = pair.walks;
                const auto start = std::chrono::steady_clock::now();
                require(pair.prepare(*y, *z) && pair.earlyWalks == 0 && pair.walks == walks + 1,
                        "a late early walk leaves the walk to prepare");
                // The wait is bounded at 20 ms; the rest is the walk of prepare.
                require(std::chrono::steady_clock::now() - start < std::chrono::milliseconds(150),
                        "prepare does not wait for a late early walk");
                require(fresh.prepare(*y, *z) &&
                        Conker::drawDigest(pair.endpoint()) == Conker::drawDigest(fresh.endpoint()),
                        "endpoint after a late early walk");
                pair.settle();
                pair.plant.lateMs = 0;
                pair.drop();
            }

            // A planted failure gives no walk, so each tick walks on the caller.
            Conker::SamplePair failed;
            failed.start(2);
            failed.plant.fail = true;
            require(failed.prepare(*x, *y), "failed pair");
            failed.schedule(y, 0, span, live);
            for (unsigned tick = 0; tick < span; tick += 60) require(!failed.walkedAt(tick, true), "failed walk");
            failed.drop();

            // A late walk: its tick passes before it ends, and the next pair
            // starts. The walk ends on its own copy of the task, and its
            // result is never used.
            Conker::SamplePair late;
            late.start(2);
            late.plant.lateMs = 300;
            auto task = std::make_shared<Conker::SampleTask>(*y);
            require(late.prepare(*x, *task), "late pair");
            late.schedule(task, 240, span, live);
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
            require(!late.walkedAt(240, false), "late walk not ready");
            late.drop();
            late.plant.lateMs = 0;
            task.reset();
            require(late.prepare(*y, *z), "pair after a late walk");
            late.schedule(z, 0, span, live);
            Conker::SamplePair check;
            require(check.prepare(*y, *z), "check pair");
            for (unsigned tick = 0; tick < span; tick += 60) {
                const auto *w = late.walkedAt(tick, true);
                require(w && Conker::drawDigest(*w) == Conker::drawDigest(*check.build(float(tick) / span)),
                        "walk after a late walk");
            }
            late.drop();

            // The end of a pair waits for a walk that still runs: it reads objects that end after the pair.
            {
                auto pair = std::make_unique<Conker::SamplePair>();
                pair->start(2);
                pair->plant.lateMs = 200;
                require(pair->prepare(*x, *y), "pair that ends early");
                const auto start = std::chrono::steady_clock::now();
                pair->schedule(y, 0, span, live);
                pair->settle(true);
                pair.reset();
                // The planted sleep of 200 ms can end a little early under Wine.
                require(std::chrono::steady_clock::now() - start >= std::chrono::milliseconds(150), "the end waits for a walk");
            }

            Packet fourth = setup;
            fourth.perspective(-6, -12);
            fourth.end();
            auto v = std::make_shared<Conker::SampleTask>();
            fourth.draw(v.get(), queue, ram);

            // The early walk of another task is not the walk of the current one.
            {
                Conker::SamplePair pair, fresh;
                pair.start(2);
                require(pair.prepare(*x, *y), "pair before a stale early walk");
                pair.early(z);
                pair.settle();
                const unsigned walks = pair.walks;
                require(pair.prepare(*y, *v) && pair.earlyWalks == 0 && pair.walks == walks + 1,
                        "a stale early walk leaves the walk to prepare");
                require(fresh.prepare(*y, *v) &&
                        Conker::drawDigest(pair.endpoint()) == Conker::drawDigest(fresh.endpoint()),
                        "endpoint after a stale early walk");
                pair.drop();
            }

            // An early walk of a task with other draw calls replaces the walk of
            // prepare whole: its draw data and its framebuffer pairs. The early
            // task draws one more triangle than the tasks before it.
            {
                auto triangles = [](const Workload &w) {
                    unsigned n = 0;
                    for (unsigned f = 0; f < w.fbPairCount; f++)
                        for (unsigned i = 0; i < w.fbPairs[f].projectionCount; i++)
                            for (unsigned j = 0; j < w.fbPairs[f].projections[i].gameCallCount; j++)
                                n += w.fbPairs[f].projections[i].gameCalls[j].callDesc.triangleCount;
                    return n;
                };
                Packet more = setup;
                more.perspective(6, 12);
                more.otherTriangle();
                more.end();
                auto w = std::make_shared<Conker::SampleTask>();
                more.draw(w.get(), queue, ram);
                Conker::SamplePair pair, fresh;
                pair.start(2);
                require(pair.prepare(*x, *y), "pair before an early walk of other draw calls");
                const unsigned before = triangles(pair.endpoint());
                pair.early(w);
                pair.settle();
                const unsigned walks = pair.walks;
                require(pair.prepare(*y, *w) && pair.earlyWalks == 1 && pair.walks == walks,
                        "an early walk of other draw calls replaces the walk of prepare");
                require(fresh.prepare(*y, *w) && triangles(fresh.endpoint()) != before, "the early task has other draw calls");
                sameMesh(pair.endpoint(), fresh.endpoint());
                require(Conker::drawDigest(pair.endpoint()) == Conker::drawDigest(fresh.endpoint()),
                        "endpoint after an early walk of other draw calls");
                require(Conker::drawDigest(*pair.build(0.5f)) == Conker::drawDigest(*fresh.build(0.5f)),
                        "sample after an early walk of other draw calls");
                pair.drop();
            }

            // A walk of an older schedule at the same tick is never shown. The
            // one worker still walks tick 60 of the old pair when the new pair
            // asks for tick 60.
            {
                Conker::SamplePair stale, check;
                stale.start(1);
                auto old = std::make_shared<Conker::SampleTask>(*y);
                require(stale.prepare(*x, *old), "pair before an older schedule");
                stale.plant.lateMs = 100;
                stale.schedule(old, 60, span, live);
                stale.settle(true);
                stale.drop();
                stale.plant.lateMs = 0;
                old.reset();
                require(stale.prepare(*y, *v) && check.prepare(*y, *v), "pair after an older schedule");
                stale.schedule(v, 60, span, live);
                const auto *w = stale.walkedAt(60, true);
                require(!w || Conker::drawDigest(*w) == Conker::drawDigest(*check.build(60.0f / span)),
                        "a walk of an older schedule is not shown");
                stale.settle();
                stale.drop();
            }

            // The light of a task uses its real pose, also on a moving sample. So an in-between takes the shades that
            // the first walk of the task made. It equals an in-between that works out its own light, on the caller, on
            // the workers and after an early walk. One wrong shade shows. The same holds for a silhouette, whose bones move
            // under a light that stays: it keeps the colors and the texture coordinates of its corners.
            for (bool silhouette : {false, true}) {
                Packet from = setup, to = setup;
                from.lights();
                to.lights();
                from.emit(0xd7000002, 0xffffffff); // without texture mapping every texture place is 0
                to.emit(0xd7000002, 0xffffffff);
                if (silhouette) {
                    from.silhouette(-2, -4);
                    to.silhouette(2, 4);
                }
                from.perspective(-2, -4);
                to.perspective(2, 4);
                from.end();
                to.end();
                auto a = std::make_shared<Conker::SampleTask>(), b = std::make_shared<Conker::SampleTask>();
                from.draw(a.get(), queue, ram);
                to.draw(b.get(), queue, ram);
                Conker::SamplePair kept, own, wrong;
                own.plant.noShades = true;
                wrong.plant.wrongShade = true;
                require(kept.prepare(*a, *b) && own.prepare(*a, *b) && wrong.prepare(*a, *b), "lit pairs");
                const auto &mesh = kept.endpoint().drawData;
                require(mesh.faceIndices.size() == (silhouette ? 6 : 3), "a lit face");
                struct Corner { uint8_t color[4]; float s, t, x; };
                const auto corners = [](const DrawData &d) {
                    std::array<Corner, 3> out;
                    for (int k = 0; k < 3; k++) {
                        const uint32_t v = d.faceIndices.at(k);
                        memcpy(out[k].color, &d.normColBytes.at(4 * v), 4);
                        out[k].s = d.tcFloats.at(2 * v);
                        out[k].t = d.tcFloats.at(2 * v + 1);
                        out[k].x = d.posScreen.at(v).x;
                    }
                    return out;
                };
                const auto real = corners(mesh);
                for (int k = 0; k < 3; k++)
                    require(real[k].s != real[(k + 1) % 3].s && real[k].t != real[(k + 1) % 3].t, "each corner has its own texture place");
                const uint8_t *corner[2];
                for (int k = 0; k < 2; k++) corner[k] = &mesh.normColBytes.at(4 * mesh.faceIndices[k]);
                require(corner[0][1] != 30, "the corners are lit");
                if (std::equal(corner[0], corner[0] + 4, corner[1]))
                    throw std::runtime_error("the point lights do not differ by corner: green " + std::to_string(corner[0][1]));
                std::vector<uint64_t> lit;
                for (unsigned tick = 0; tick < span; tick += 60) {
                    const float weight = float(tick) / span;
                    lit.push_back(Conker::drawDigest(*own.build(weight)));
                    require(Conker::drawDigest(*kept.build(weight)) == lit.back(), "an in-between with kept shades");
                    require(Conker::drawDigest(*wrong.build(weight)) != lit.back(), "a wrong kept shade shows");
                    const auto moved = corners(kept.build(weight)->drawData);
                    for (int k = 0; k < 3; k++)
                        require(!memcmp(moved[k].color, real[k].color, 4) && moved[k].s == real[k].s && moved[k].t == real[k].t &&
                                moved[k].x < real[k].x - 1, "a moved corner keeps its color and its texture place");
                }
                require(lit.front() != lit.back(), "the lit samples move");
                Conker::SamplePair pair;
                pair.start(2);
                require(pair.prepare(*b, *a), "pair before an early lit walk");
                pair.early(b);
                pair.settle();
                require(pair.prepare(*a, *b) && pair.earlyWalks == 1, "early lit walk");
                pair.schedule(b, 0, span, live);
                for (unsigned tick = 0; tick < span; tick += 60) {
                    const auto *w = pair.walkedAt(tick, true);
                    require(w && Conker::drawDigest(*w) == lit[tick / 60], "a worker's in-between with kept shades");
                }
                pair.drop();
            }

            // CONKER_SAMPLE_WORKERS sets the count from 0 to 8. Other values
            // give the automatic count, 1 to 4.
            {
                const char *name = "CONKER_SAMPLE_WORKERS";
                const char *was = getenv(name);
                const std::string saved = was ? was : "";
                auto set = [name](const char *value) {
#ifdef _WIN32
                    _putenv_s(name, value ? value : "");
#else
                    if (value) setenv(name, value, 1);
                    else unsetenv(name);
#endif
                };
                set(nullptr);
                const unsigned automatic = Conker::SamplePair::defaultWorkers();
                require(automatic == unsigned(std::clamp(int(std::thread::hardware_concurrency()) - 2, 1, 4)), "automatic worker count");
                for (unsigned count : {0u, 3u, 8u}) {
                    set(std::to_string(count).c_str());
                    require(Conker::SamplePair::defaultWorkers() == count, "forced worker count");
                }
                for (const char *wrong : {"9", "x", "-1"}) {
                    set(wrong);
                    require(Conker::SamplePair::defaultWorkers() == automatic, "a wrong worker count");
                }
                set(was ? saved.c_str() : nullptr);
            }
        }

        // The camera turns by 90 degrees about a fixed eye at (0, 0, 16).
        // A straight line between the translation rows would move the eye
        // to (0, 0, 11.3). The sample must keep the eye and draw the picture
        // of the middle view.
        {
            constexpr int one = Packet::one, c = 46341, s = 46341, t = 741455;
            auto turned = [&](int sign) {
                Packet p = setup;
                p.matrix(7, 10, {one,0,0,0, 0,one,0,0, 0,0,-one,-one, 0,0,-2*one,0});
                p.matrices.back().source = SIDE_PROJECTION;
                p.matrix(5, 10, {c,0,-sign*s,0, 0,one,0,0, sign*s,0,c,0, -sign*t,0,-t,one});
                p.matrices.back().source = SIDE_VIEW;
                p.matrix(3, 11, Packet::translate(0, 0));
                p.matrices.back().source = SIDE_ACTOR;
                p.parentTriangle();
                p.end();
                return p;
            };
            Packet from = turned(1), to = turned(-1), middle = setup;
            middle.perspective(0, 0);
            middle.end();
            const DrawData turn = midpoint(from, to);
            middle.draw(nullptr, queue, ram);
            const auto &still = queue.workloads[0].drawData;
            require(turn.faceIndices.size() == 3 && still.faceIndices.size() == 3, "turning camera draws");
            for (unsigned i = 0; i < 3; i++) {
                const auto &p = turn.posScreen[turn.faceIndices[i]], &q = still.posScreen[still.faceIndices[i]];
                require(std::abs(float(p.x - q.x)) < 0.05f && std::abs(float(p.y - q.y)) < 0.05f,
                        "camera turns about its eye");
            }
        }

        // Only the current picture pushes a child between parent draws.
        Packet before = setup, after = setup;
        before.perspective(0, -2);
        after.perspective(0, 2);
        after.matrix(2, 12, Packet::translate(0, 0));
        after.otherTriangle();
        after.emit(0xd8380002, 64);
        for (Packet *packet : {&before, &after}) {
            packet->parentTriangle();
            packet->end();
        }
        const auto &parent = midpoint(before, after);
        require(parent.faceIndices.size() == 9 && parent.posScreen[parent.faceIndices[0]].x == 160 &&
                parent.posScreen[parent.faceIndices[3]].x == 120, "moving parent and held child");
        for (unsigned i = 0; i < 3; i++) {
            const auto &first = parent.posScreen[parent.faceIndices[i]];
            const auto &restored = parent.posScreen[parent.faceIndices[i+6]];
            require(first.x == restored.x && first.y == restored.y && first.z == restored.z,
                    "restored parent at half weight");
        }
        puts("clipped cameras and restored parent passed");

        // Replay the fourth view with both options on. The sample needs
        // the original layout to recognize this projection as expanded.
        for (Packet *packet : {&before, &after})
            for (auto &m : packet->matrices) m.command.view = 3;
        before.draw(&previous, queue, ram, true);
        after.draw(&current, queue, ram, true);
        if (!pair.prepare(previous, current)) throw std::runtime_error(pair.failure);
        const auto &wide = build(0.5f).drawData;
        const auto v = wide.faceIndices.at(0);
        const auto &cameraGroup = wide.transformGroups.at(wide.viewProjTransformGroups.at(wide.viewProjIndices.at(v)));
        const auto &modelGroup = wide.transformGroups.at(wide.worldTransformGroups.at(wide.worldIndices.at(v)));
        require(cameraGroup.matrixId == 10 && cameraGroup.aspectMode == G_EX_ASPECT_STRETCH &&
                modelGroup.matrixId == 11 && modelGroup.aspectMode == G_EX_ASPECT_AUTO &&
                wide.posScreen[v].x == 160, "expanded view at half weight");
        puts("sample controls, motion, edits, shared depth, decal, W crossing, holds, sky and rotation passed");
    }

    // The images that the perspective draws of a task sample, in draw order.
    struct Sampled {
        uint64_t id;
        uint32_t address;
    };

    std::vector<Sampled> sampledImages(const Workload &work) {
        std::vector<Sampled> result;
        for (unsigned f = 0; f < work.fbPairCount; f++) {
            const auto &fb = work.fbPairs[f];
            for (unsigned p = 0; p < fb.projectionCount; p++) {
                const auto &proj = fb.projections[p];
                if (proj.type != Projection::Type::Perspective) continue;
                for (unsigned c = 0; c < proj.gameCallCount; c++) {
                    const auto &call = proj.gameCalls[c].callDesc;
                    require(call.tileCount == 1, "one tile for each draw");
                    const auto &tile = work.drawData.callTiles.at(call.tileIndex);
                    require(tile.valid && tile.tileCopyUsed, "the draw does not sample a tile copy");
                    require(call.loadCount == 1, "one load for each draw");
                    const auto address = work.drawData.loadOperations.at(call.loadIndex).texture.address;
                    result.push_back({tile.tmemHashOrID, address});
                }
            }
        }
        return result;
    }

    // Above 1x RT64 softens the shadow map again (wide_present.h, softensShadow). Only the game's softening copy
    // may carry the mark: the map read with the average filter into the map. At 1x the game's own copy runs.
    void probeShadowSoftening(const char *path, WorkloadQueue &queue, std::vector<uint8_t> &ram) {
        constexpr uint32_t Rows = 0x410000;
        Packet p;
        p.begin(path);
        p.image(Rows);
        p.image(LIVE_SHADOW);
        p.soften(LIVE_SHADOW); // the game's copy
        p.soften(Rows);        // another image into the map
        p.emit(0xef002c3f, 0x0f0a4000);
        p.sample(LIVE_SHADOW, 0);
        p.rectangle();         // the map into the map with the bilinear filter
        p.image(Rows);
        p.soften(LIVE_SHADOW); // the map into another image
        p.screen();
        p.emit(0xef082c3f, 0x005049d8);
        p.sample(LIVE_SHADOW, 0);
        p.perspective(0, 0);   // the ground draw of shadow_drawRealTime
        p.end();
        p.draw(nullptr, queue, ram);
        const Workload &work = queue.workloads[0];
        struct Read { uint32_t target, source; bool average; const DrawCallTile *tile; uint32_t index; };
        std::vector<Read> reads;
        for (unsigned f = 0; f < work.fbPairCount; f++) {
            const auto &fb = work.fbPairs[f];
            for (unsigned r = 0; r < fb.projectionCount; r++) {
                for (unsigned c = 0; c < fb.projections[r].gameCallCount; c++) {
                    const auto &call = fb.projections[r].gameCalls[c].callDesc;
                    if (!call.tileCount) continue;
                    require(call.tileCount == 1 && call.loadCount == 1, "one tile and one load for each draw");
                    const auto &tile = work.drawData.callTiles.at(call.tileIndex);
                    require(tile.valid && tile.tileCopyUsed, "a draw does not sample a tile copy");
                    reads.push_back({fb.colorImage.address, work.drawData.loadOperations.at(call.loadIndex).texture.address,
                                     call.otherMode.textFilt() == G_TF_AVERAGE, &tile, call.tileIndex});
                }
            }
        }
        require(reads.size() == 5, "the draws of the case");
        for (const Read &read : reads)
            require(read.tile->softensShadow == (read.average && read.source == LIVE_SHADOW && read.target == LIVE_SHADOW),
                    "a draw other than the softening copy is marked, or that copy is not");
        require(reads[0].tile->softensShadow && reads[4].target == 0x100000 && !reads[4].average, "the order of the draws");

        // The mark reaches the texture shader only for a copy that is larger than the image, with the width.
        struct Texture final : RenderTexture {
            std::unique_ptr<RenderTextureView> createTextureView(const RenderTextureViewDesc &) const override { return {}; }
            void setName(const std::string &) override {}
        };
        struct Free { void operator()(void *p) const { free(p); } };
        const std::unique_ptr<void, Free> rendererBytes(calloc(1, sizeof(FramebufferRenderer)));
        auto *renderer = static_cast<FramebufferRenderer *>(rendererBytes.get());
        // A tile that is not a copy reads the texture cache. As in probeTileWithoutLine, these calls use only the
        // map and its lock, which are valid when all bytes are zero.
        const std::unique_ptr<void, Free> cacheBytes(calloc(1, sizeof(TextureCache)));
        auto *cache = static_cast<TextureCache *>(cacheBytes.get());
        auto *map = new (&cache->textureMap) TextureMap;
        for (uint32_t scale : {1u, 2u, 3u, 7u, 10u, 14u}) {
            // Each copy has the scale of its own image: the shadow map stops at 7x (wide_present.h, targetScale).
            const float play = float(scale);
            FramebufferManager copies;
            std::vector<DrawCallTile> tiles;
            for (const Read &read : reads) {
                auto &copy = copies.tileCopies[read.tile->tmemHashOrID];
                copy.texture = std::make_unique<Texture>();
                copy.address = read.source;
                const float own = float(RT64::Conker::targetScale(hlslpp::float2(play, play), read.source, 64)[1]);
                copy.usedWidth = copy.usedHeight = uint32_t(64.0f * own);
                tiles.push_back(*read.tile);
            }
            std::vector<interop::GPUTile> gpu(tiles.size());
            for (auto &g : gpu) g.flags.value = 0xffffffffu; // a stale tile
            renderer->createGPUTiles(tiles.data(), uint32_t(tiles.size()), gpu.data(), &copies, nullptr, 0);
            for (size_t i = 0; i < gpu.size(); i++) {
                const bool soft = scale > 1 && i == 0;
                require(gpu[i].flags.softensShadow == soft,
                        soft ? "the softening copy above 1x has no mark" : "a tile has the softening mark");
                require(gpu[i].flags.softenWidth == (soft ? 32u : 0u),
                        soft ? "the softening copy above 1x has a wrong width" : "a tile has a softening width");
                // The shader reads the raw bits (gpuTileFlagSoftensShadow and gpuTileSoftenWidth in rt64_gpu_tile.h),
                // so the bit layout of each compiler must match them.
                const uint32_t raw = gpu[i].flags.value;
                require(bool(raw & 0x40u) == soft && ((raw >> 8) & 0xFFu) == (soft ? 32u : 0u),
                        "the softening bits are not where the shader reads them");
                // The width counts in N64 texels, so it does not change with the scale. The 6 points of the box are
                // tcScale * 2 * width / 6 texels of the large map apart: at most 7/6, because the map stops at 7x.
                if (soft) {
                    const float own = scale < 7u ? play : 7.0f;
                    require(gpu[i].tcScale.x == own && gpu[i].tcScale.y == own,
                            "the softening copy does not have the scale of the shadow map");
                    require(gpu[i].tcScale.x * 2.0f * (gpu[i].flags.softenWidth / 64.0f) / 6.0f <= 7.0f / 6.0f + 1e-6f,
                            "the points of the softening box are more than 7/6 texels apart");
                }
            }
            // A draw that samples no copy reuses the GPU tile of the marked copy. Its mark and width must go, also
            // when its own tile says that it softens (only a copy may carry the mark).
            DrawCallTile plain = tiles[0];
            plain.tileCopyUsed = false;
            renderer->createGPUTiles(&plain, 1, gpu.data(), &copies, cache, 0);
            const uint32_t raw = gpu[0].flags.value;
            require(!gpu[0].flags.softensShadow && gpu[0].flags.softenWidth == 0u && !(raw & 0x40u) && !((raw >> 8) & 0xFFu),
                    "a tile that is not a copy keeps the softening mark of the copy before it");
        }
        map->~TextureMap();
        // The renderer's lists of texture views own memory, and calloc gives it no destructor.
        renderer->dynamicTextureViewVector = {};
        renderer->dynamicTextureBarrierVector = {};
        puts("the softening mark reaches only the softening copy of the shadow map above 1x");
    }

    // The red and green views (screen_drawTintEffect, tint.c) read the picture back into texture memory in strips:
    // 8 rows of up to 256 columns, then 54 rows of the columns past 256. Each strip is drawn again 1:1, with the point
    // filter, onto the picture that it reads. The game's tile is one column and one row larger than its load. Only the
    // loaded texels are sampled, so every strip must use RT64's copy of the picture, at 4:3 as in wide play. A
    // strip that takes texture memory instead shows the 16-bit dither of the original resolution.
    // The decision is checked twice: when the draw loads its state (loadDrawState), and after RT64's check of
    // fullSync, which withdraws a copy that the texture coordinates of the draw reach past (checkTileCopyTexcoords).
    void probeTintStrips(const char *path, WorkloadQueue &queue, std::vector<uint8_t> &ram) {
        constexpr uint32_t Screen = 0x100000, Other = 0x200000, Height = 216;
        // The game's scissor while it draws the tint at 4:3, in pixels, measured on the card with a local log of RT64:
        // (2, 0) to (290, 216). With RT64's fixRectLR, the right view of three players draws 143
        // columns, not 144 (its edge at 291 moves to the scissor at 290), and the edge of the 2-row strip at the
        // bottom of a bottom view moves from 215 to the scissor at 216.
        constexpr int ScissorLeft = 2, ScissorTop = 0, ScissorRight = 290, ScissorBottom = 216;
        enum Kind { Game, LoadSize, WiderRectangle, Bilinear, OtherImage, Flipped, Triangle };
        struct View { int left, top, width, height; };
        struct Decision { bool loaded, final; int top, bottom, firstRow, endRow; }; // Rows of the picture and of the tile.
        // The views of tint.c at 4:3 (port/tests/widescreen_hud_cases.c, function tints): one player; two players,
        // top and bottom; three players, top left, top right and bottom; four players, all four.
        const View views[] = {{2, 0, 292, 216}, {30, 1, 232, 106}, {30, 109, 232, 106}, {2, 1, 144, 106},
                              {147, 1, 144, 106}, {74, 109, 144, 106}, {2, 109, 144, 106}, {147, 109, 144, 106}};
        // The game's picture is 292 columns wide, so the last strip of one player (columns 258 to 293) reaches 2
        // columns past it and its copy has 34 columns. A picture of 320 columns gives the copy all 36 columns.
        const uint32_t widths[] = {292, 320};
        auto fill = [](Packet &p, uint32_t image, uint32_t width) {
            p.emit(0xff100000 | (width - 1), image);
            p.emit(0xef300000, 0);
            p.emit(0xf7000000, 0x00010001);
            p.emit(0xf6000000 | (width - 1) << 14 | (Height - 1) << 2, 0);
            p.emit(0xe7000000, 0);
        };
        // The words of one strip as tint.c makes them, with the changes of each control.
        auto strip = [](Packet &p, uint32_t source, uint32_t width, int left, int y, int columns, int rows, Kind kind,
                        bool rectangle = true) {
            const uint32_t line = uint32_t(columns * 2 + 7) >> 3;
            const int tileColumns = kind == LoadSize ? columns - 1 : columns, tileRows = kind == LoadSize ? rows - 1 : rows;
            const int rectColumns = kind == WiderRectangle ? columns + 1 : columns;
            p.emit(0xe7000000, 0);
            p.emit(0xfd100000 | (width - 1), source);
            p.emit(0xf5100000 | line << 9, 0x07080200);
            p.emit(0xf4000000 | uint32_t(left * 4) << 12 | uint32_t(y * 4), 0x07000000 | uint32_t((left + columns - 1) * 4) << 12 | uint32_t((y + rows - 1) * 4));
            p.emit(0xf5100000 | line << 9, 0x00080200);
            p.emit(0xf2000000, uint32_t(tileColumns * 4) << 12 | uint32_t(tileRows * 4));
            if (!rectangle) return;
            p.emit((kind == Flipped ? 0xe5000000 : 0xe4000000) | uint32_t((left + rectColumns) * 4) << 12 | uint32_t((y + rows) * 4), uint32_t(left * 4) << 12 | uint32_t(y * 4));
            p.emit(0xe1000000, 0);
            p.emit(0xf1000000, 0x04000400);
        };
        // RT64's fixRectLR (on by default) moves a rectangle edge that lies within one pixel of the scissor onto the
        // scissor. The last strip of a bottom view ends at row 215, one row above the scissor, so RT64 draws it one
        // row lower and it samples 3 rows of a load of 2. At 1x that strip keeps texture memory. Above 1x RT64 draws
        // the game's rows and the added row apart (Conker::addedRow): the game's rows take the copy.
        auto stretched = [](int y, int rows) { return y + rows < ScissorBottom && ScissorBottom - (y + rows) <= 1; };
        auto run = [&](const View &v, Kind kind, uint32_t width, std::vector<bool> *gaps = nullptr,
                       int scissorRight = ScissorRight, double scale = 0, WideAspect target = {}) {
            Packet p;
            p.begin(path);
            fill(p, Other, width);
            fill(p, Screen, width);
            p.emit(0xed000000 | uint32_t(ScissorLeft * 4) << 12 | uint32_t(ScissorTop * 4), uint32_t(scissorRight * 4) << 12 | uint32_t(ScissorBottom * 4));
            p.emit(0xe7000000, 0);
            p.emit(0xfc119623, 0xff2fffff);
            p.emit(0xfa000100, 0xff0000ff);
            p.emit(0xef000c0f | (kind == Bilinear ? 0x2000u : 0u), 0x0f0a4004);
            const uint32_t source = kind == OtherImage ? Other : Screen;
            int last[4] = {};
            for (int pass = 0, rows = 8; pass < 2 && (pass == 0 || v.width > 256); pass++, rows = 54) {
                const int left = pass ? v.left + 256 : v.left, columns = pass ? v.width - 256 : std::min(v.width, 256);
                for (int y = v.top; y < v.top + v.height; y += rows) {
                    rows = std::min(rows, v.top + v.height - y);
                    strip(p, source, width, left, y, columns, rows, kind);
                    if (gaps) gaps->push_back(stretched(y, rows));
                    last[0] = left, last[1] = y, last[2] = columns, last[3] = rows;
                }
            }
            // A triangle after the strips loads the last strip again (so RT64 loads its draw state) and samples it
            // with the same tile. It is not a rectangle, so it keeps RT64's own rule.
            if (kind == Triangle) {
                strip(p, source, width, last[0], last[1], last[2], last[3], kind, false);
                p.emit(0xd7000002, 0xffffffff);
                p.perspective(0, 0);
            }
            p.end();
            p.draw(nullptr, queue, ram, false, 0, scale, {}, true, target);
            std::vector<Decision> decisions;
            const Workload &work = queue.workloads[0];
            uint32_t image = 0;
            for (unsigned f = 0; f < work.fbPairCount; f++) {
                const auto &fb = work.fbPairs[f];
                for (unsigned r = 0; r < fb.projectionCount; r++) {
                    for (unsigned c = 0; c < fb.projections[r].gameCallCount; c++) {
                        const auto &call = fb.projections[r].gameCalls[c].callDesc;
                        if (!call.tileCount) continue;
                        require(fb.colorImage.address == Screen, "a strip is drawn onto another image");
                        // The added row has no load of its own: it reads the load of the strip before it.
                        if (call.loadCount) image = work.drawData.loadOperations.at(call.loadIndex).texture.address;
                        require(image == source, "a strip reads another image");
                        DrawCallTile tile = work.drawData.callTiles.at(call.tileIndex);
                        const bool loaded = tile.tileCopyUsed;
                        const int first = tile.minTexcoord.y, end = tile.maxTexcoord.y;
                        State::checkTileCopyTexcoords(tile);
                        decisions.push_back({loaded, tile.tileCopyUsed, call.rect.top(true), call.rect.bottom(true), first, end});
                    }
                }
            }
            const size_t strips = size_t((v.height + 7) / 8 + (v.width > 256 ? (v.height + 53) / 54 : 0));
            const bool added = scale > 1 && !target.height && kind != Bilinear && kind != OtherImage && kind != Flipped && stretched(last[1], last[3]);
            require(decisions.size() == strips + added + (kind == Triangle), "the strips of the view");
            return decisions;
        };
        unsigned pinned = 0, repaired = 0;
        for (uint32_t width : widths) for (const View &v : views) {
            std::vector<bool> gaps;
            const auto game = run(v, Game, width, &gaps);
            for (size_t i = 0; i < game.size(); i++) {
                if (gaps[i]) {
                    require(!game[i].loaded, "at 1x the stretched last strip of a bottom view takes the copy");
                    require(game[i].bottom == ScissorBottom, "at 1x the last strip of a bottom view does not end at the scissor");
                    pinned++;
                    continue;
                }
                if (!game[i].loaded || !game[i].final)
                    fprintf(stderr, "picture %u, view %d x %d at %d,%d: strip %zu of %zu takes texture memory (%s)\n", width, v.width,
                            v.height, v.left, v.top, i, game.size(), game[i].loaded ? "after fullSync" : "at loadDrawState");
                require(game[i].loaded, "a strip of the tint takes texture memory, not the copy of the picture");
                require(game[i].final, "RT64's check of fullSync withdraws the copy of a strip of the tint");
            }
            // The player's resolution 1x (game has RT64's default, the scale of the window), and wide play above 1x: RT64
            // adds no draw, and each strip stays as it is at 1x.
            for (const auto &same : {run(v, Game, width, nullptr, ScissorRight, 1),
                                     run(v, Game, width, nullptr, ScissorRight, 3, wide_target(1920, 1080))}) {
                require(same.size() == game.size(), "at the resolution 1x or in wide play the added row is drawn apart");
                for (size_t i = 0; i < game.size(); i++)
                    require(same[i].loaded == game[i].loaded && same[i].final == game[i].final && same[i].top == game[i].top &&
                            same[i].bottom == game[i].bottom && same[i].firstRow == game[i].firstRow && same[i].endRow == game[i].endRow,
                            "at the resolution 1x or in wide play a strip changes");
            }
            // At 3x every row of the game takes the copy, also in the last strip of a bottom view. The row that RT64
            // adds below it is drawn apart, and it keeps texture memory and the texels that it has at 1x.
            const auto large = run(v, Game, width, nullptr, ScissorRight, 3);
            for (size_t i = 0; i < game.size(); i++) {
                require(large[i].loaded && large[i].final, "above 1x a strip of the tint takes texture memory");
                require(large[i].top == game[i].top, "above 1x a strip starts at another row");
                if (!gaps[i]) {
                    require(large[i].bottom == game[i].bottom, "above 1x a strip ends at another row");
                    continue;
                }
                require(i + 1 == game.size() && large.size() == game.size() + 1, "above 1x the added row is not drawn once");
                const Decision &row = large[i + 1];
                require(large[i].bottom == ScissorBottom - 1 && row.top == ScissorBottom - 1 && row.bottom == ScissorBottom,
                        "above 1x the last strip and the added row do not cover the rows of the last strip at 1x");
                require(!row.loaded, "above 1x the added row takes the copy, which does not hold it");
                require(large[i].firstRow == game[i].firstRow && large[i].endRow == row.firstRow && row.endRow == game[i].endRow,
                        "above 1x the last strip and the added row read other texels than the last strip at 1x");
                repaired++;
            }
            const auto load = run(v, LoadSize, width);
            for (size_t i = 0; i < load.size(); i++)
                require(gaps[i] || (load[i].loaded && load[i].final), "a strip whose tile has the size of its load takes texture memory");
            // A rectangle that reaches past the load, the bilinear filter (it mixes in the next texel), a read of
            // another image and a flipped rectangle keep RT64's own rule: no copy for a tile that ends past its load.
            // Only the 256-column strips of one player find the copy by that rule (their range covers all of
            // texture memory, which their load fills).
            const size_t first = v.width > 256 ? size_t((v.height + 7) / 8) : 0;
            for (double scale : {0.0, 3.0}) {
                for (Kind kind : {WiderRectangle, Bilinear, OtherImage, Flipped}) {
                    const auto controls = run(v, kind, width, nullptr, ScissorRight, scale);
                    for (size_t i = first; i < controls.size(); i++)
                        require(!controls[i].loaded, "a control strip takes the copy of the picture");
                }
                require(!run(v, Triangle, width, nullptr, ScissorRight, scale).back().loaded,
                        "a triangle after the strips takes the copy of the picture");
            }
        }
        // The control of the check after fullSync. With the scissor at 320, nothing clips the strips of one player
        // past column 256 (strips 27 to 30), so they reach columns 292 and 293 of the 292-column picture, past their
        // copy of 34 columns. The check must withdraw those copies, and only those. A check that never withdraws a
        // copy passes every case above.
        const auto past = run(views[0], Game, 292, nullptr, 320);
        for (size_t i = 0; i < past.size(); i++) {
            require(past[i].loaded, "a strip of one player takes texture memory with the scissor at 320");
            require(past[i].final == (i < 27), i < 27 ? "RT64's check of fullSync withdraws a copy that the strip covers"
                                                      : "RT64's check of fullSync keeps a copy that the strip reaches past");
        }
        // The last strip of each bottom view (2, 3 and 4 players), in both pictures.
        require(pinned == 8 && repaired == 8, "the stretched strips of the bottom views");
        puts("every strip of the tint takes the copy of the picture, except at 1x the 2 stretched rows of each bottom view");
    }

    // Tile copy IDs count from one in each task, so equal IDs in two pictures can name copies of two images.
    // RT64 matches tiles by that ID. The Conker groups must keep every such draw out of the tile matching.
    void probeTileMatch(const char *path, WorkloadQueue &queue, std::vector<uint8_t> &ram) {
        constexpr uint32_t Maps[] = {0x400000, 0x410000};
        auto picture = [&](bool current, bool tagged) {
            Packet p;
            p.begin(path);
            for (uint32_t address : Maps) p.image(address);
            p.screen();
            // The second picture loads the images in the other order, and its tiles start elsewhere.
            p.sample(Maps[current], current ? 8 : 0);
            p.perspective(current ? 2 : -2, current ? 4 : -4);
            p.sample(Maps[!current], current ? 8 : 0);
            p.matrix(3, 12, Packet::translate(current ? 6 : 1, 0));
            p.parentTriangle();
            p.end();
            // Without a tag a model holds its pose.
            if (!tagged) p.groups[2].id = p.groups[3].id = 0;
            return p;
        };
        for (bool wide : {false, true}) for (bool tagged : {true, false}) {
            Conker::SampleTask previous, current;
            picture(false, tagged).draw(&previous, queue, ram, wide, 0);
            picture(true, tagged).draw(&current, queue, ram, wide, 1);
            const auto before = sampledImages(queue.workloads[0]), after = sampledImages(queue.workloads[1]);
            require(before.size() == 2 && after.size() == 2 && before[0].id == after[0].id &&
                    before[1].id == after[1].id && before[0].id != before[1].id, "tile copy IDs");
            require(before[0].address != after[0].address && before[1].address != after[1].address,
                    "equal IDs name the same image");

            GameFrame frames[2];
            auto match = [&] {
                for (uint32_t i = 0; i < 2; i++) {
                    frames[i] = {};
                    frames[i].set(queue, &i, 1);
                    auto &work = queue.workloads[i];
                    frames[i].buildTransformIdMap(work, work.transformIdMap, work.transformIgnoredIds);
                }
                bool velocity, tiles, look;
                frames[1].match(nullptr, queue, frames[0], nullptr, velocity, tiles, look);
                unsigned mapped = 0;
                for (const auto &t : frames[1].frameMap.workloads.at(1).tiles) mapped += t.mapped;
                require(!velocity && !look && tiles == (mapped != 0), "velocity or look-at match");
                return mapped;
            };
            require(match() == 0, "a draw matched the tile of another image");
            // RT64's default for a group pairs both draws with the wrong image. So the groups are what prevents it.
            for (auto &work : {&queue.workloads[0], &queue.workloads[1]})
                for (auto &g : work->drawData.transformGroups) g.tileInterpolation = G_EX_COMPONENT_AUTO;
            require(match() == 2, "the control does not match the wrong tiles");

            // prepare() refuses a pair with a moving tile, so it found no match here either.
            // The sample moves the models and keeps the images and the tiles of the current picture.
            Conker::SamplePair pair;
            if (!pair.prepare(previous, current)) throw std::runtime_error(pair.failure);
            const auto *half = pair.build(0.5f);
            if (!half) throw std::runtime_error(pair.failure);
            const auto shown = sampledImages(*half);
            require(shown.size() == 2, "sample draws");
            for (unsigned i = 0; i < 2; i++)
                require(shown[i].id == after[i].id && shown[i].address == after[i].address, "sample image");
            for (const auto &tile : half->drawData.rdpTiles) require(tile.uls == 32, "sample tile moved");
            require((half->drawData.posScreen.at(0).x == 160) == tagged, "model pose");
        }
        puts("equal tile copy IDs of different images do not match");
    }
}
