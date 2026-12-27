// Included by the GPU-free GBI probe, after sample_cases.h: the world sprites of in-between pictures.
#pragma once

namespace {
    // One picture with a model and world sprites. The camera is at X = -camera and looks along -Z from Z = 16, so a
    // point at Z = 0 has W = 16, and X = 1 is 10 pixels. A sprite of size 8 and 64 texels is 32 pixels wide there.
    struct SpritePacket : Packet {
        float camera, other = 0;

        SpritePacket(const char *path, int x, uint32_t id = 10) : camera(float(x)) {
            begin(path);
            image(0x410000);
            screen();
            sample(0x410000, 0);
            perspective(x, 0);
            for (auto &g : groups) if (g.id == 10) g.id = id;
            spriteViews[0] = {0, 0, 320, 240, {160, 120}, {160, 120}, {1, 1}, 511, 511, 1, 1};
        }

        // The camera of the second player, with a model of its own.
        void second(int x) {
            other = float(x);
            matrix(7, 20, {one,0,0,0, 0,one,0,0, 0,0,-one,-one, 0,0,-2*one,0});
            matrices.back().source = SIDE_PROJECTION;
            matrices.back().command.view = 1;
            matrix(5, 20, translate(x, -16));
            matrices.back().source = SIDE_VIEW;
            matrices.back().command.view = 1;
            matrix(3, 21, translate(0, 0));
            matrices.back().source = SIDE_ACTOR;
            parentTriangle();
            spriteViews[1] = spriteViews[0];
        }

        // As the game: the depth, a state command, and the rectangle with the rule of the emitter.
        void sprite(uint64_t lifetime, float x, float y = 0, float z = 0, int rule = SPRITE_WORLD, float size = 8,
                    int view = 0) {
            ConkerSprite s{};
            s.view = uint8_t(view);
            s.lifetime = lifetime;
            s.position[0] = x;
            s.position[1] = y;
            s.position[2] = z;
            s.size[0] = s.size[1] = size;
            s.texture[0] = s.texture[1] = 64;
            s.rule = uint8_t(rule);
            s.type = 59;
            s.exact = 1;
            s.index = SPRITE_CLIPPED;
            const float m[4][4] = {{1,0,0,0}, {0,1,0,0}, {0,0,-1,-1}, {view ? other : camera,0,14,16}};
            ConkerSpriteDraw d;
            if (sprite_place_world(&s, &spriteViews[view], m, &d)) {
                s.depthIndex = uint32_t(words.size() / 2);
                emit(0xee000000, d.depth);
                emit(0xfa000000, 0xffffffff);
                s.index = uint32_t(words.size() / 2);
                ConkerPlacement place{};
                place.origin = d.origin;
                place.cut = int16_t(d.cut);
                place.right = 320;
                place.bottom = 240;
                anchors.push_back({s.index, place});
                for (int i = 0; i < 6; i += 2) emit(d.words[i], d.words[i + 1]);
            }
            sprites.push_back(s);
        }
    };

    std::vector<const DrawCall *> rectangles(const Workload &work) {
        std::vector<const DrawCall *> found;
        const auto &fb = work.fbPairs[work.fbPairCount - 1]; // the screen
        for (unsigned p = 0; p < fb.projectionCount; p++) {
            const auto &projection = fb.projections[p];
            if (projection.type != Projection::Type::Rectangle) continue;
            for (unsigned c = 0; c < projection.gameCallCount; c++) found.push_back(&projection.gameCalls[c].callDesc);
        }
        return found;
    }

    void probeSprites(const char *path, WorkloadQueue &queue, std::vector<uint8_t> &ram) {
        Conker::SampleTask tasks[2];
        Conker::SamplePair pair;
        auto prepare = [&](SpritePacket &a, SpritePacket &b, bool wide = false) {
            a.end();
            b.end();
            a.draw(&tasks[0], queue, ram, wide);
            b.draw(&tasks[1], queue, ram, wide);
            if (!pair.prepare(tasks[0], tasks[1])) throw std::runtime_error(pair.failure);
        };
        auto build = [&](float weight) {
            const auto *work = pair.build(weight);
            if (!work) throw std::runtime_error(pair.failure);
            return rectangles(*work);
        };
        auto left = [&](float weight, size_t count = 1, size_t i = 0) {
            const auto all = build(weight);
            require(all.size() == count, "sprite rectangle count");
            return all[i]->rect.ulx;
        };
        // The left edge in quarter pixels of a sprite whose centre is x units from the camera's axis.
        auto edge = [](float x) { return int((160 + 10 * x - 16) * 4); };

        for (int rule : {SPRITE_WORLD, SPRITE_PARTICLE}) {
            // The particle rule has the half width: 8 * 16.949 / 16 pixels.
            auto at = [&](float x) { return rule ? int((160 + 10 * x - 8 * 16.94900131f / 16) * 4) : edge(x); };
            // A still camera and a moving sprite. RT64 moves nothing here.
            SpritePacket a(path, 0), b(path, 0);
            a.sprite(5, -2, 0, 0, rule);
            b.sprite(5, 2, 4, 0, rule);
            prepare(a, b);
            const auto end = rectangles(pair.endpoint());
            const auto one = build(1);
            require(end.size() == 1 && one.size() == 1 && end[0]->rect.ulx == at(2) && one[0]->rect.ulx == at(2) &&
                    one[0]->rect.lry == end[0]->rect.lry && one[0]->rdpParams.primDepth.x == end[0]->rdpParams.primDepth.x,
                    "sprite of the endpoint");
            require(left(0.5f) == at(0) && left(0.25f) == at(-1) && left(0) == at(-2), "moving sprite with a still camera");
            require(pair.sprites().moved == 1 && !pair.sprites().fresh && !pair.sprites().held, "sprite counts");
            require(build(0.5f)[0]->rect.uly == end[0]->rect.uly + 60, "sprite in Y");
            require(left(1) == at(2), "endpoint after a sample");
            // The late look turns the view, and the sprite goes with it, as far as a face of the world at its place would.
            const int still = left(0.5f);
            pair.late = [](float, bool) { Conker::LateTurn t; t.on = true; t.yaw = 3; t.pivot[2] = 16; return t; }; // about the eye
            const int seen = left(0.5f);
            pair.late = nullptr;
            require(seen < still - 20 && left(0.5f) == still, "a sprite with a late turn");
        }
        {
            // A moving camera: a still sprite, a new one, one that jumps, two with one identity, and one that the
            // record does not reproduce.
            SpritePacket a(path, 4), b(path, 0);
            a.sprite(5, 1);
            a.sprite(6, -100);
            a.sprite(7, 1);
            a.sprite(7, 2);
            a.sprite(9, 1);
            b.sprite(5, 1);
            b.sprite(6, 1);
            b.sprite(7, 1);
            b.sprite(8, 1);
            b.sprite(9, 1);
            b.sprites[4].exact = 0;
            prepare(a, b);
            for (size_t i = 0; i < 4; i++) require(left(0.5f, 5, i) == edge(3), "sprite under a moving camera");
            require(left(0.5f, 5, 4) == edge(1), "a sprite without an exact record holds");
            const auto &n = pair.sprites();
            require(n.shown == 5 && n.moved == 1 && n.fresh == 2 && n.jumped == 1 && n.held == 1, "sprite outcomes");
        }
        {
            // Depth: Z moves from -16 to 0, so W is 24 half way.
            SpritePacket a(path, 0), b(path, 0);
            a.sprite(5, 0, 0, -16);
            b.sprite(5, 0);
            prepare(a, b);
            const auto half = build(0.5f);
            const float w = 24, z = 22 / w * 511 + 511; // clip Z is W - 2
            require(std::fabs(half[0]->rdpParams.primDepth.x * 32768 - z * 32) < 2, "sprite depth");
            require(half[0]->rect.lrx - half[0]->rect.ulx < 24 * 4, "sprite size with depth");
        }
        {
            // A camera cut: every sprite holds.
            SpritePacket a(path, 4), b(path, 0, 30);
            for (auto &g : b.groups) g.previous = UINT32_MAX;
            a.sprite(5, 1);
            b.sprite(5, 2);
            // A second model keeps the pair alive.
            prepare(a, b);
            require(left(0.5f) == edge(2) && pair.sprites().held == 1, "sprite after a camera cut");
        }
        {
            // A jump of the teleport serial, and a slot that another object uses.
            SpritePacket a(path, 0), b(path, 0);
            a.sprite(5, -2);
            a.sprite(6, -2);
            b.sprite(5, 2);
            b.sprite(6, 2);
            b.sprites[0].moved = 1;
            b.sprites[1].type = 5;
            prepare(a, b);
            require(left(0.5f, 2, 0) == edge(2) && left(0.5f, 2, 1) == edge(2) && pair.sprites().fresh == 2,
                    "sprite with another identity");
        }
        {
            // Two current sprites with one identity, and one partner for them: neither moves.
            SpritePacket a(path, 0), b(path, 0);
            a.sprite(5, -2);
            b.sprite(5, 2);
            b.sprite(5, 4);
            prepare(a, b);
            require(left(0.5f, 2, 0) == edge(2) && left(0.5f, 2, 1) == edge(4) && pair.sprites().fresh == 2,
                    "two sprites with one identity");
        }
        {
            // The commands are not at the place that RT64's camera gives: hold. A quarter pixel is its rounding, and
            // weight one keeps it.
            SpritePacket a(path, 0), b(path, 0);
            for (int i = 0; i < 2; i++) {
                a.sprite(5 + i, -2);
                b.sprite(5 + i, 2);
                b.words[2 * b.sprites[i].index] += (i ? 1 : 8) << 12;
                b.words[2 * b.sprites[i].index + 1] += (i ? 1 : 8) << 12;
            }
            prepare(a, b);
            require(left(0.5f, 2, 0) == edge(2) + 8 && pair.sprites().held == 1, "a sprite at another place holds");
            require(left(0.5f, 2, 1) == edge(0) && left(1, 2, 1) == edge(2) + 1, "the endpoint keeps its words");
        }
        {
            // RT64 cannot take the previous camera apart, so the views do not continue. This is no still camera.
            SpritePacket a(path, 0), b(path, 0);
            a.sprite(5, -2);
            b.sprite(5, 2);
            a.setInteger(1, 0, 0);
            prepare(a, b);
            require(left(0.5f) == edge(2) && pair.sprites().held == 1, "sprite after a refused camera");
        }
        {
            // The size changes from 8 to 4, then the lens from 1 to 0.5: the width is 24 pixels half way. The last
            // pixel is not in the rectangle of the game.
            for (bool lens : {false, true}) {
                SpritePacket a(path, 0), b(path, 0);
                a.sprite(5, 0);
                if (lens) b.spriteViews[0].project[0] = b.spriteViews[0].project[1] = 0.5f;
                b.sprite(5, 0, 0, 0, SPRITE_WORLD, lens ? 8 : 4);
                prepare(a, b);
                const auto half = build(0.5f);
                require(half.size() == 1 && half[0]->rect.ulx == (160 - 12) * 4 && half[0]->rect.lrx == (160 + 11) * 4,
                        lens ? "a lens that changes" : "a size that changes");
            }
        }
        {
            // The first sprite after a picture without one, while the lens changes. The old lens is not known, so the
            // sprite has its size, and it follows the camera.
            SpritePacket a(path, 4), b(path, 0);
            a.spriteViews[0] = {};
            b.spriteViews[0].project[0] = b.spriteViews[0].project[1] = 0.5f;
            b.sprite(5, 1);
            prepare(a, b);
            const auto end = rectangles(pair.endpoint());
            const int width = end[0]->rect.lrx - end[0]->rect.ulx, place = end[0]->rect.ulx;
            for (float weight : {0.25f, 0.5f}) {
                const auto now = build(weight);
                require(now.size() == 1 && now[0]->rect.lrx - now[0]->rect.ulx == width &&
                        now[0]->rect.ulx == place + int(160 * (1 - weight)), "first sprite of a view");
            }
            require(pair.sprites().fresh == 1 && !pair.sprites().held, "first sprite counts");
        }
        {
            // A sprite that was near the camera: its rectangle does not fit in the command at first, so it is not
            // there. W moves from 2 to 16.
            SpritePacket a(path, 0), b(path, 0);
            a.sprite(5, 0, 0, 14, SPRITE_WORLD, 64);
            b.sprite(5, 0, 0, 0, SPRITE_WORLD, 64);
            // The words of the previous picture are not used, but RT64 walks them.
            for (int i = 0; i < 6; i++) a.words[2 * a.sprites[0].index + i] = i & 1 ? 0 : 0xe7000000;
            prepare(a, b);
            require(build(0).empty() && build(0.5f).size() == 1, "a rectangle too large for the command");
        }
        {
            // Split screen: the same object in two views with two cameras. The second camera moves.
            SpritePacket a(path, 0), b(path, 0);
            a.second(4);
            b.second(0);
            for (int view = 0; view < 2; view++) {
                a.sprite(5, view ? 1.0f : -2.0f, 0, 0, SPRITE_WORLD, 8, view);
                b.sprite(5, view ? 1.0f : 2.0f, 0, 0, SPRITE_WORLD, 8, view);
            }
            prepare(a, b);
            require(left(0.5f, 2, 0) == edge(0) && left(0.5f, 2, 1) == edge(3) && pair.sprites().moved == 2,
                    "sprites of two views");
        }
        for (bool wide : {false, true}) {
            // From outside the view: the record of the clipped sprite is the start. It has no rectangle at first.
            SpritePacket a(path, 0), b(path, 0);
            a.sprite(5, -30);
            b.sprite(5, 2);
            b.sprite(6, 4);
            a.sprite(6, 4);
            prepare(a, b, wide);
            require(a.sprites[0].index == SPRITE_CLIPPED, "sprite outside the view");
            require(left(0.25f, 1) == edge(4), "a sprite that is not in the view yet");
            require(left(0.75f, 2) == edge(-6) && left(1, 2) == edge(2), "a sprite that comes into the view");
            // The centre is 6 pixels left of the edge at this time.
            const auto all = build(0.421875f);
            require(all.size() == 2 && all[0]->rect.ulx == (wide ? edge(-16.5f) : 0), "a sprite at the edge");
            require(all[0]->conkerArt.origin == (wide ? -5.0f : 0) && all[1]->conkerArt.origin == (wide ? 200 : 0),
                    "wide place of a sprite");
        }
        puts("world sprites move with their object and the camera, and hold without a proof");
    }
}
