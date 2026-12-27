// Included by the GPU-free GBI probe. Translucent faces in the plane of the surface behind them (rt64_conker_screen.h).
#pragma once

namespace {
    // Faces through a projection where one unit is 10 pixels across, 7.5 pixels down from the centre (160, 120), and
    // one depth step of the console (2^18 steps, 256 in the terms of the RSP's 16.16 depth) towards the back.
    struct PanePacket : Packet {
        using Corners = std::vector<std::array<int, 3>>;
        // The base: a depth-writing surface of two faces (corners 0 1 2 and 0 2 3). Then the pane in the given mode:
        // one face for each three corners. camera and depth move everything, as between two game pictures.
        void pane(const char *path, const Corners &base, const Corners &pane, uint32_t mode = Translucent, int camera = 0,
                  int depth = 0, int middle = 511) {
            begin(path);
            emit(0xdc080008, address());
            for (int i : {640,480,256,0,640,480,middle,0}) half(i);
            matrix(7, 10, {4096,0,0,0, 0,4096,0,0, 0,0,1,0, camera*4096,0,depth,one});
            matrices.back().source = SIDE_PROJECTION;
            matrix(3, 11, translate(0, 0));
            matrices.back().source = SIDE_ACTOR;
            const unsigned n = unsigned(base.size() + pane.size());
            emit(0x01000000u | n << 12 | 2 * n, address());
            for (const auto &c : base) vertex(c[0], c[1], c[2]);
            for (const auto &c : pane) vertex(c[0], c[1], c[2]);
            emit(0x05000204, 0);
            emit(0x05000406, 0);
            emit(0xef000000, mode);
            for (unsigned k = unsigned(base.size()); k < n; k += 3) emit(0x05000000u | (2*k) << 16 | (2*k + 2) << 8 | (2*k + 4), 0);
            end();
        }
        // One face whose third depth is INT32_MAX: triangleDepth holds it there.
        void behind(const char *path, uint32_t mode) {
            begin(path);
            perspective(0, 0);
            emit(0x01003006, address());
            vertex(-6,6,5); vertex(-1,1,14); vertex(24,-23,-43);
            emit(0xef000000, mode);
            emit(0x05000204, 0);
            end();
        }
        static constexpr uint32_t Translucent = 0x810, TranslucentWrites = 0x830, Opaque = 0x10;
    };

    // How far the pane lies behind the base (above 0) or in front of it (below 0), as the renderer's depth test sees
    // it: the depths of the corners that go to the GPU, interpolated at each pixel centre of the picture at a scale,
    // in units of 1/256 console step. The smallest and the largest value of all pixels that the pane and the base cover.
    struct PaneGap { double least = 1e9, most = -1e9; unsigned pixels = 0; };
    PaneGap paneGap(const DrawData &d, double scale) {
        PaneGap gap;
        const auto at = [&](size_t face, double x, double y, double &z) {
            struct { double x, y, z; } p[3];
            for (unsigned k = 0; k < 3; k++) {
                const auto &q = d.posScreen[d.faceIndices[face*3 + k]];
                p[k] = {float(q.x), float(q.y), float(q.z)};
            }
            const auto &[a, b, c] = p;
            const double area = (b.x - a.x) * (c.y - a.y) - (c.x - a.x) * (b.y - a.y);
            if (area == 0) return false;
            const double v = ((x - a.x) * (c.y - a.y) - (c.x - a.x) * (y - a.y)) / area;
            const double w = ((b.x - a.x) * (y - a.y) - (x - a.x) * (b.y - a.y)) / area;
            // Not on an edge: a pixel there belongs to one of two faces, by a rule of the GPU.
            if (v < 1e-6 || w < 1e-6 || v + w > 1 - 1e-6) return false;
            z = a.z + v * (b.z - a.z) + w * (c.z - a.z);
            return true;
        };
        for (size_t f = 2; f < d.faceIndices.size() / 3; f++) {
            for (double y = 0.5 / scale; y < 240; y += 1 / scale) {
                for (double x = 0.5 / scale; x < 320; x += 1 / scale) {
                    double front, back;
                    if (!at(f, x, y, front) || (!at(0, x, y, back) && !at(1, x, y, back))) continue;
                    const double g = (front - back) * 67108864.0;
                    gap.least = std::min(gap.least, g);
                    gap.most = std::max(gap.most, g);
                    gap.pixels++;
                }
            }
        }
        return gap;
    }

    void probePanes(const char *path, WorkloadQueue &queue, std::vector<uint8_t> &ram) {
        const Packet::Image screenImage{0x100000, 292, G_IM_SIZ_16b};
        // Two roundings of a depth near 1 (4 each): the most by which the GPU can move a pixel of either face.
        constexpr double Rounding = 8;
        const auto nearer = [](PanePacket::Corners c, int steps) { for (auto &v : c) v[2] -= steps; return c; };
        const PanePacket::Corners flat = {{{-12,-12,100}}, {{12,-12,100}}, {{12,12,100}}, {{-12,12,100}}};
        // A plane that falls by 700 steps for each unit across and by 300 for each unit down.
        const auto slope = [](int x, int y) { return std::array<int, 3>{{x, y, 700*x + 300*y}}; };
        const PanePacket::Corners sloped = {slope(-12,-12), slope(12,-12), slope(12,12), slope(-12,12)};
        // samePlane: the RSP computes one plane for both. For two faces of a slope with other corners it computes two
        // planes, up to about one console step apart (the last scene), so on the console too a part of the pane shows.
        const struct { const char *name; PanePacket::Corners base, pane; bool samePlane; } scenes[] = {
            {"flat, other corners", flat, {{{-10,-9,100}}, {{11,-7,100}}, {{3,10,100}}}, true},
            {"flat, larger than the base", flat, {{{-15,-14,100}}, {{15,-13,100}}, {{2,15,100}}}, true},
            {"sloped, the base again", sloped, {sloped[0], sloped[1], sloped[2], sloped[0], sloped[2], sloped[3]}, true},
            {"sloped, other corners", sloped, {slope(-10,-9), slope(11,-7), slope(3,10)}, false},
        };
        for (const auto &s : scenes) {
            for (const double scale : {1.0, 3.0, 5.0}) {
                const auto gapOf = [&](const PanePacket::Corners &pane, uint32_t mode) {
                    PanePacket p;
                    p.pane(path, s.base, pane, mode);
                    p.draw(nullptr, queue, ram, false, 0, scale, screenImage);
                    const PaneGap gap = paneGap(queue.workloads[0].drawData, scale);
                    require(gap.pixels > 1000, "the pane lies over the base");
                    return gap;
                };
                const PaneGap shared = gapOf(s.pane, PanePacket::Translucent), front = gapOf(nearer(s.pane, 1), PanePacket::Translucent),
                              opaque = gapOf(s.pane, PanePacket::Opaque), writes = gapOf(s.pane, PanePacket::TranslucentWrites);
                printf("pane %s, %gx: in the plane %.1f to %.1f, one step nearer %.1f to %.1f, without the step %.1f to %.1f\n",
                       s.name, scale, shared.least, shared.most, front.least, front.most, opaque.least, opaque.most);
                fflush(stdout);
                if (s.samePlane) {
                    require(shared.least >= Rounding, "a translucent face in the plane of the surface behind it draws nothing");
                    require(front.most <= -Rounding, "a translucent face one console step nearer draws all its pixels");
                }
                // Only a translucent face that does not write depth moves, and by the same step everywhere.
                require(std::fabs(shared.least - opaque.least - 16) < 6 && std::fabs(shared.most - opaque.most - 16) < 6,
                        "the pane moves by 1/16 of a console step");
                require(writes.least == opaque.least && writes.most == opaque.most, "a pane that writes depth keeps its depth");
            }
        }

        // A depth that RasterPS still draws stays one: the farthest is 1022.
        PanePacket last;
        last.pane(path, nearer(flat, 100), nearer(scenes[0].pane, 100), PanePacket::Translucent, 0, 0, 1022);
        last.draw(nullptr, queue, ram, false, 0, 1, screenImage);
        const auto &fd = queue.workloads[0].drawData;
        require(fd.faceIndices.size() == 9 && float(fd.posScreen[fd.faceIndices[6]].z) == 1022.0f / 1024.0f, "a pane at the farthest depth stays");

        // Depths at the farthest depth and behind it stay, up to INT32_MAX. The others of the face take the step.
        for (const double scale : {1.0, 5.0}) {
            std::array<double, 3> depths[2];
            for (const bool pane : {false, true}) {
                PanePacket p;
                p.behind(path, pane ? PanePacket::Translucent : PanePacket::Opaque);
                p.draw(nullptr, queue, ram, false, 0, scale, screenImage);
                const auto &d = queue.workloads[0].drawData;
                const size_t n = d.faceIndices.size();
                require(n == 6, "the parent triangle and the face with a depth behind the farthest");
                for (unsigned k = 0; k < 3; k++) depths[pane][k] = float(d.posScreen[d.faceIndices[n - 3 + k]].z) * 67108864.0;
            }
            require(depths[0][2] == 2147483648.0, "the third depth is INT32_MAX, as a float");
            for (unsigned k = 0; k < 3; k++) {
                const double moved = depths[1][k] - depths[0][k];
                require(depths[0][k] >= 1022 * 65536.0 ? moved == 0 : std::fabs(moved - 16) < 6,
                        "a pane keeps a depth behind the farthest and moves the others by the step");
            }
        }

        // The pictures between two game pictures: the camera and the depth of the whole scene move. The pane stays
        // behind its base at every weight, so it cannot flicker.
        for (const auto &s : scenes) {
            if (!s.samePlane) continue;
            for (int steps : {0, 1}) {
                PanePacket a, b;
                a.pane(path, s.base, nearer(s.pane, steps), PanePacket::Translucent, -1, -900);
                b.pane(path, s.base, nearer(s.pane, steps), PanePacket::Translucent, 1, 1111);
                Conker::SampleTask previous, current;
                a.draw(&previous, queue, ram);
                b.draw(&current, queue, ram);
                Conker::SamplePair pair;
                require(pair.prepare(previous, current), "pane pair");
                for (int k = 0; k <= 12; k++) {
                    const auto *w = pair.build(k / 12.0f);
                    require(w, "pane sample");
                    const PaneGap gap = paneGap(w->drawData, 1);
                    require(gap.pixels > 1000, "the pane of an in-between picture lies over the base");
                    if (steps ? gap.most > -Rounding : gap.least < Rounding)
                        fprintf(stderr, "pane %s, weight %d/12, %d nearer: %.1f to %.1f\n", s.name, k, steps, gap.least, gap.most);
                    require(steps ? gap.most <= -Rounding : gap.least >= Rounding,
                            steps ? "a nearer pane shows in every in-between picture" : "a pane in the plane shows in no in-between picture");
                }
            }
        }
        puts("translucent panes passed");
    }

    // Two faces at given places on the screen, in console pixels, with given projected depths (0 to 1): the front face,
    // then the back face. A vertex unit is 1/128 pixel and one depth step of the console (2^-18).
    struct ScreenCorner { double x, y, z; };
    using ScreenFace = std::array<ScreenCorner, 3>;
    struct LimitPacket : Packet {
        static constexpr int32_t W = 30; // makes the matrix whole: 96 = 65536 * 30 / (160 * 128), 128 = 65536 * 30 / (120 * 128)
        std::vector<Conker::Position> corners; // as the vertex unit projects them, before the depth plane

        static constexpr uint32_t Opaque = 0x30, Translucent = 0x810; // depth test, and depth write or none
        void faces(const char *path, const ScreenFace &front, const ScreenFace &back, uint32_t backMode = Opaque) {
            // The viewport gives depth 511/1024 * (1 + z/w). The middle of the vertex range is at depth 0.97.
            const auto ndc = [](double depth) { return depth * 1024 / 511 - 1; };
            const int middle = int(std::lround(ndc(0.97) * one));
            Conker::VertexUnit unit;
            const uint8_t vp[16] = {2,128, 1,224, 1,255, 0,0, 2,128, 1,224, 1,255, 0,0}; // 640 480 511 0, twice
            unit.moveWord(0xdb0e0000, 65535);
            require(!unit.moveMem(0xdc080008, vp, Conker::Layout::Console), "limit viewport");
            begin(path);
            matrix(7, 10, {96,0,0,0, 0,128,0,0, 0,0,W,0, 0,0,middle*W,W*one});
            matrices.back().source = SIDE_PROJECTION;
            matrix(3, 11, translate(0, 0));
            matrices.back().source = SIDE_ACTOR;
            emit(0x0100600c, address());
            for (const ScreenFace *face : {&front, &back}) {
                for (const auto &c : *face) {
                    const int x = int(std::lround((c.x - 160) * 128)), y = int(std::lround((120 - c.y) * 128)),
                              z = int(std::lround(ndc(c.z) * one)) - middle;
                    require(std::abs(x) < 32768 && std::abs(y) < 32768 && std::abs(z) < 32768, "limit vertex range");
                    vertex(x, y, z);
                    Conker::Position p{};
                    p.clip[0] = 96 * x;
                    p.clip[1] = 128 * y;
                    p.clip[2] = W * (z + middle);
                    p.clip[3] = W * one;
                    unit.project(p);
                    corners.push_back(p);
                }
            }
            emit(0xef000000, Opaque);
            emit(0x05000204, 0);
            emit(0xef000000, backMode);
            emit(0x0506080a, 0);
            end();
        }
    };

    // The depth of the second face minus the depth of the first at each pixel centre at a scale: the smallest and the
    // largest value of the pixels that both cover.
    PaneGap backGap(const DrawData &d, double scale) {
        PaneGap gap;
        struct Point { double x, y, z; };
        const auto at = [&](size_t face, double x, double y, double &z) {
            Point p[3];
            for (unsigned k = 0; k < 3; k++) {
                const auto &q = d.posScreen[d.faceIndices[face*3 + k]];
                p[k] = {float(q.x), float(q.y), float(q.z)};
            }
            const auto &[a, b, c] = p;
            const double area = (b.x - a.x) * (c.y - a.y) - (c.x - a.x) * (b.y - a.y);
            const double v = ((x - a.x) * (c.y - a.y) - (c.x - a.x) * (y - a.y)) / area;
            const double w = ((b.x - a.x) * (y - a.y) - (x - a.x) * (b.y - a.y)) / area;
            z = a.z + v * (b.z - a.z) + w * (c.z - a.z);
            return v >= 0 && w >= 0 && v + w <= 1;
        };
        for (double y = 0.5 / scale; y < 240; y += 1 / scale) {
            for (double x = 0.5 / scale; x < 320; x += 1 / scale) {
                double front, back;
                if (!at(0, x, y, front) || !at(1, x, y, back)) continue;
                gap.least = std::min(gap.least, back - front);
                gap.most = std::max(gap.most, back - front);
                gap.pixels++;
            }
        }
        return gap;
    }

    // Above 1x, a corner's depth stays near its own depth: within 1/100 of what is left to 1 (limitDepth). The corners
    // are measured ones of two places in the game where a narrow face behind another one showed as a line in front of
    // it. In both, the limit holds corners that came too near. The third case is the post with near and distant swapped,
    // so there the narrow face is in front and the limit holds corners that went too deep.
    void probeDepthLimit(const char *path, WorkloadQueue &queue, std::vector<uint8_t> &ram) {
        const Packet::Image screenImage{0x100000, 292, G_IM_SIZ_16b};
        struct Place { const char *name; ScreenFace front, back; };
        std::vector<Place> places = {
            // The sign post at the Windy entrance (the front face) and the ground behind it: the green line.
            {"post", {{{155.32921, -15.29890, 0.9689747}, {152.43298, 33.14026, 0.9720662}, {156.16789, 32.37814, 0.9722185}}},
                     {{{154.78084, 30.94012, 0.9726145}, {168.46014, 32.34538, 0.9742211}, {154.48592, 30.52803, 0.9749445}}}},
            // The spiral path in Windy (the front face) and the cliff behind it: the dark line.
            {"path", {{{206.17325, 114.19525, 0.9906760}, {207.43825, 109.98975, 0.9908664}, {200.33250, 107.38450, 0.9910872}}},
                     {{{206.09950, 116.46250, 0.9913689}, {207.15700, 102.43425, 0.9911938}, {206.01650, 114.19700, 0.9916202}}}},
        };
        const auto swapped = [](ScreenFace face) {
            for (auto &c : face) c.z = 1.94 - c.z;
            return face;
        };
        places.push_back({"swapped post", swapped(places[0].back), swapped(places[0].front)});
        bool beyond = false, nearer = false, deeper = false;
        for (const auto &place : places) {
            LimitPacket p;
            p.faces(path, place.front, place.back);
            const auto depthOf = [&](unsigned corner, bool fine) {
                const auto *f = &p.corners[corner / 3 * 3];
                return Conker::triangleDepth(f[0], f[1], f[2], fine).z[corner % 3];
            };
            const auto limitOf = [&](unsigned corner) { return (67108864.0 - p.corners[corner].z) / 100; };

            // At 1x every corner keeps the console's place and the console's plane to the bit, also where the plane is
            // farther from the corner's own depth than the limit.
            p.draw(nullptr, queue, ram, false, 0, 1.0, screenImage);
            const DrawData one = queue.workloads[0].drawData;
            require(one.faceIndices.size() == 6, "two faces at 1x");
            for (unsigned k = 0; k < 6; k++) {
                const auto &q = one.posScreen[one.faceIndices[k]];
                const auto &c = p.corners[k];
                require(q.x == c.xy[0] * 0.25f && q.y == c.xy[1] * 0.25f && q.z == depthOf(k, false) / 67108864.0f,
                        "a corner at 1x is the console's, to the bit");
                beyond |= std::fabs(double(depthOf(k, false)) - c.z) > limitOf(k);
            }

            for (const double scale : {3.0, 5.0, 7.0}) {
                p.draw(nullptr, queue, ram, false, 0, scale, screenImage);
                const DrawData &fine = queue.workloads[0].drawData;
                require(fine.faceIndices.size() == 6, "two faces above 1x");
                const PaneGap limited = backGap(fine, scale);
                require(limited.pixels > 0 && limited.least > 0, "the back face stays behind the front face");
                // The same faces with the plane's depth at each moved corner, as before the limit.
                DrawData before = fine;
                unsigned held = 0;
                for (unsigned k = 0; k < 6; k++) {
                    auto &q = before.posScreen[before.faceIndices[k]];
                    const double own = p.corners[k].z, plane = depthOf(k, true), limit = limitOf(k), now = float(q.z) * 67108864.0;
                    require(std::fabs(now - own) <= limit + 4, "a corner within the limit of its own depth");
                    if (std::fabs(plane - own) <= limit - 1) require(float(q.z) == float(plane) / 67108864.0f, "a depth within the limit stays");
                    else {
                        held++;
                        (plane < own ? nearer : deeper) = true;
                    }
                    q.z = float(plane) / 67108864.0f;
                }
                const PaneGap unlimited = backGap(before, scale);
                printf("depth limit %s, %gx: %u pixels, %u corners held, the back face at least %.7f behind, without the limit %.7f\n",
                       place.name, scale, limited.pixels, held, limited.least, unlimited.least);
                fflush(stdout);
                require(held > 0, "the limit holds a corner");
                require(unlimited.least < 0, "without the limit the back face shows in front");
            }
        }
        require(beyond, "a corner at 1x beyond the limit, which does not apply there");
        require(nearer && deeper, "the limit holds a corner on each side");

        // A translucent face with the corners of an opaque one stays behind it by its step of 16, also at the corners
        // that the limit holds on each side: the limit comes before the step.
        for (const ScreenFace &held : {places[0].back, swapped(places[0].back)}) {
            for (const double scale : {3.0, 5.0, 7.0}) {
                LimitPacket p;
                p.faces(path, held, held, LimitPacket::Translucent);
                p.draw(nullptr, queue, ram, false, 0, scale, screenImage);
                const DrawData &d = queue.workloads[0].drawData;
                require(d.faceIndices.size() == 6, "an opaque face and its translucent copy");
                unsigned atLimit = 0;
                for (unsigned k = 0; k < 3; k++) {
                    const double opaque = float(d.posScreen[d.faceIndices[k]].z) * 67108864.0,
                                 pane = float(d.posScreen[d.faceIndices[3 + k]].z) * 67108864.0, own = p.corners[k].z;
                    atLimit += std::fabs(std::fabs(opaque - own) - (67108864.0 - own) / 100) < 6;
                    require(std::fabs(pane - opaque - 16) < 6, "a translucent face takes its step after the limit");
                }
                require(atLimit > 0, "the limit holds a corner of the opaque face");
            }
        }
        puts("depth limit passed");
    }
}
