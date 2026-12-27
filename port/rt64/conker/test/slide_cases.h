// Included by the GPU-free GBI probe. Sliding textures (ConkerSlide): an in-between picture draws a texture between the
// places of its tile in two pictures.
#pragma once
#include <memory>

namespace {
    // Two textures in one draw, each with its own step, then the same draw after a load that sets the place of tile 0.
    struct SlidePacket : Packet {
        uint32_t loads = 0;

        void load(uint32_t tmem) {
            while (bytes.size() % 8) bytes.push_back(0);
            emit(0xfd100000, address());
            for (int i = 0; i < 2048; i++) bytes.push_back(uint8_t(i * 7 + loads));
            loads++;
            emit(0xf5100000 | tmem, 0x07000000);
            emit(0xf3000000, 0x073ff000);
        }

        void slide(const char *path, bool current) {
            begin(path);
            emit(0xef100000, 0x30);       // two cycles
            emit(0xfc26a004, 0x1510d3ff); // both textures
            emit(0xd7000002, 0xffffffff);
            perspectiveOnly(current);
            load(0);
            load(256);
            emit(0xf5101000, 0x00014050);
            emit(0xf5101100, 0x01014050);
            const uint32_t index = uint32_t(words.size() / 2);
            emit(0xf2000000 | (current ? 10 : 7) << 12 | 126, 0x0007e07e);
            emit(0xf2000000 | 1 << 12 | (current ? 20 : 26), 0x0107e07e);
            parentTriangle();
            emit(0xf4000000 | 4 << 12, 0x0007c07c);
            otherTriangle();
            end();
            if (current) slides = {{index, {3, -4}}, {index + 1, {0, -6}}};
        }

        void perspectiveOnly(bool current) {
            matrix(7, 10, {one,0,0,0, 0,one,0,0, 0,0,-one,-one, 0,0,-2*one,0});
            matrices.back().source = SIDE_PROJECTION;
            matrix(5, 10, translate(current ? 2 : -2, -16));
            matrices.back().source = SIDE_VIEW;
            matrix(3, 11, translate(current ? 4 : -4, 0));
            matrices.back().source = SIDE_ACTOR;
        }
    };

    void probeSlides(const char *path, WorkloadQueue &queue, std::vector<uint8_t> &ram) {
        SlidePacket a, b;
        a.slide(path, false);
        b.slide(path, true);
        auto previous = std::make_shared<Conker::SampleTask>(), current = std::make_shared<Conker::SampleTask>();
        a.draw(previous.get(), queue, ram);
        b.draw(current.get(), queue, ram);
        const auto known = queue.workloads[0].drawData.rdpTiles;
        b.draw(nullptr, queue, ram);
        const DrawData shown = queue.workloads[0].drawData;
        // A picture of the game does not use the slides.
        require(known.size() == shown.rdpTiles.size() &&
                !memcmp(known.data(), shown.rdpTiles.data(), known.size() * sizeof known[0]), "a game picture slides");
        require(shown.rdpTiles.size() == 4 && shown.rdpTiles[0].uls == 10 && shown.rdpTiles[0].ult == 126 &&
                shown.rdpTiles[1].uls == 1 && shown.rdpTiles[1].ult == 20 && shown.rdpTiles[2].uls == 4, "the tiles of the packet");

        Conker::SamplePair pair;
        if (!pair.prepare(*previous, *current)) throw std::runtime_error(pair.failure);
        const auto places = [&](const DrawData &d, float weight, bool slides) {
            require(d.rdpTiles.size() == 4 && d.callTiles.size() == 4, "the tiles of a sample");
            const float back = slides ? 1 - weight : 0;
            const float to[4][2] = {{10 - 3*back, 126 + 4*back}, {1, 20 + 6*back}, {4, 0}, {1, 20 + 6*back}};
            for (int i = 0; i < 4; i++) {
                interop::RDPTile tile = d.rdpTiles[i];
                require(std::fabs(tile.uls - to[i][0]) < 1e-4f && std::fabs(tile.ult - to[i][1]) < 1e-4f, "the place of a tile");
                // Nothing else of the tile changes: the size, the texture and the part that the draw reads.
                tile.uls = shown.rdpTiles[i].uls;
                tile.ult = shown.rdpTiles[i].ult;
                require(!memcmp(&tile, &shown.rdpTiles[i], sizeof tile), "another field of the tile");
                const auto &x = d.callTiles[i], &y = shown.callTiles[i];
                require(x.loadTile.uls == y.loadTile.uls && x.loadTile.ult == y.loadTile.ult && x.sampleWidth == y.sampleWidth &&
                        x.sampleHeight == y.sampleHeight && x.tmemHashOrID == y.tmemHashOrID, "the texture of the tile");
            }
        };
        places(pair.endpoint().drawData, 1, false);
        for (float w : {0.0f, 0.25f, 0.5f, 0.75f, 1.0f}) {
            const auto *walk = pair.build(w);
            if (!walk) throw std::runtime_error(pair.failure);
            places(walk->drawData, w, true);
            require((w == 1) == !memcmp(walk->drawData.rdpTiles.data(), shown.rdpTiles.data(), 4 * sizeof(interop::RDPTile)),
                    "weight one draws the tiles of the packet");
        }

        // The walk of a worker has its own weight.
        uint32_t mi = 0;
        State live(ram.data(), &mi, []{});
        EmulatorConfiguration emulator{};
        UserConfiguration user{};
        EnhancementConfiguration enhancements{};
        live.ext.emulatorConfig = &emulator;
        live.ext.userConfig = &user;
        live.ext.enhancementConfig = &enhancements;
        Conker::SamplePair workers;
        workers.start(3);
        require(workers.prepare(*previous, *current), "slide pair of the workers");
        workers.schedule(current, 60, 240, live);
        for (unsigned tick = 60; tick < 240; tick += 60) {
            const auto *walk = workers.walkedAt(tick, true);
            require(walk, "no walk of a worker");
            places(walk->drawData, tick / 240.0f, true);
            require(Conker::drawDigest(*walk) == Conker::drawDigest(*pair.build(tick / 240.0f)), "slide of a worker");
        }
        workers.drop();

        // A list that does not fit the packet moves nothing.
        b.slides[1].index++;
        Conker::SampleTask wrong;
        b.draw(&wrong, queue, ram);
        require(wrong.slides.empty(), "a wrong index");
        Conker::SamplePair held;
        require(held.prepare(*previous, wrong), "pair without slides");
        const auto *half = held.build(0.5f);
        require(half, "held slides");
        places(half->drawData, 0.5f, false);
        puts("sliding textures passed");
    }
}
