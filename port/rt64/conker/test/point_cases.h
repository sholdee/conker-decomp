// Included by the GPU-free GBI probe. Smooth corner points (rt64_conker_points.h).
#pragma once
#include <memory>

namespace {
    // A strip of one segment under the identity matrix. Its first pair hangs on a bone 4 units from the axis, and the
    // bone turns by 90 degrees between the two pictures. Its second pair stands still. The camera moves, so that a point
    // that stands still in the world moves by 2 units to the left.
    // One unit is 10 pixels across and 7.5 pixels down from the centre (160, 120).
    struct RopePacket : Packet {
        enum Bone { None, Turns, Held, Lost }; // Lost: only the renderer knows that the bone has no old matrix
        void rope(const char *path, bool current, Bone bone, unsigned corners = 0) {
            begin(path);
            matrix(7, 10, {4096,0,0,0, 0,4096,0,0, 0,0,4096,0, current ? 0 : 2*4096,0,0,one});
            matrices.back().source = SIDE_PROJECTION;
            const int c = current ? 0 : one, s = one - c;
            matrix(3, bone >= Held && current ? 12 : 11, {c,s,0,0, -s,c,0,0, 0,0,one,0, 0,0,0,one});
            matrices.back().source = SIDE_ACTOR;
            parentTriangle();
            matrix(3, 0, translate(0, 0));
            matrices.back().source = SIDE_IDENTITY;
            const uint32_t index = uint32_t(words.size() / 2);
            emit(corners == 6 ? 0x0100600c : 0x01004008, address());
            if (current) { vertex(0,5,0); vertex(0,3,0); }
            else { vertex(4,1,0); vertex(4,-1,0); }
            vertex(10,1,0); vertex(10,-1,0);
            if (corners == 6) { vertex(12,1,0); vertex(12,-1,0); }
            emit(0x05000204, 0);
            emit(0x05020604, 0);
            end();
            if (!current) return;
            points.push_back({index, 0, 4, {{4,1,0}, {4,-1,0}, {10,1,0}, {10,-1,0}}, {0, 0, 1, 1}});
            ConkerPointStrip strip{};
            if (bone != None) strip.ties[0] = {bone >= Held ? 12u : 11u, bone == Held, {4,0,0}, {-4,4,0}};
            strips.push_back(strip);
            if (!corners) return;
            points[0].strip = POINTS_FREE;
            points[0].count = corners;
            for (unsigned k = 4; k < corners; k++) points[0].from[k][0] = 12, points[0].from[k][1] = k & 1 ? -1 : 1;
            strips.clear();
        }
    };

    // A record that does not fit the packet: another number of corners, a strip that the list does not have, and corners
    // behind the end of the payload.
    void probePointRecords() {
        const auto loads = [](uint32_t count, uint32_t strip, uint32_t at) {
            std::vector<uint8_t> payload(128);
            payload.resize(64);
            ConkerPoints p{};
            p.index = 1;
            p.count = count;
            p.strip = strip;
            ConkerPointStrip strips[4]{};
            ConkerSideList side{};
            side.points = &p;
            side.pointCount = 1;
            side.pointStrips = strips;
            side.pointStripCount = 1;
            Conker::SamplePoints out;
            out.capture(side, {0xe7000000, 0, 0x01004008, 0x500000 + at}, payload, 0x500000);
            return out.loads.size();
        };
        require(loads(4, 0, 0) == 1 && loads(4, POINTS_FREE, 0) == 1, "a good record");
        require(!loads(3, 0, 0), "a record with another number of corners");
        require(!loads(4, 1, 0), "a record of a strip that is not there");
        require(!loads(4, 0, 16), "corners behind the payload");
    }

    void probePoints(const char *path, WorkloadQueue &queue, std::vector<uint8_t> &ram) {
        probePointRecords();
        const auto isAt = [](const DrawData &d, float weight, unsigned i, double x, double y) {
            const auto &p = d.posScreen[3 + i]; // after the bone's triangle
            return std::fabs(p.x - (160 + 10*(x + 2*(1 - weight)))) <= 0.26 && std::fabs(p.y - (120 - 7.5*y)) <= 0.26;
        };
        for (auto bone : {RopePacket::None, RopePacket::Turns, RopePacket::Held, RopePacket::Lost}) {
            RopePacket a, b;
            a.rope(path, false, bone);
            b.rope(path, true, bone);
            auto previous = std::make_shared<Conker::SampleTask>(), current = std::make_shared<Conker::SampleTask>();
            a.draw(previous.get(), queue, ram);
            b.draw(current.get(), queue, ram);
            b.draw(nullptr, queue, ram);
            const auto &control = queue.workloads[0];
            Conker::SamplePair pair;
            require(pair.prepare(*previous, *current), "rope pair");
            sameMesh(control, pair.endpoint());
            const auto sample = [&](float weight) -> const DrawData & {
                const auto *w = pair.build(weight);
                require(w, "rope sample");
                return w->drawData;
            };
            for (float w : {0.0f, 0.25f, 0.5f, 0.75f}) {
                const DrawData &d = sample(w);
                // On the line between the pictures, on the arc of the bone, or on the bone that stands still.
                const double turn = w * 3.141592653589793 / 2;
                const double x = bone == RopePacket::None ? 4 - 4*w : bone == RopePacket::Turns ? 4*std::cos(turn) : 0;
                const double y = bone == RopePacket::None ? 4*w : bone == RopePacket::Turns ? 4*std::sin(turn) : 4;
                // The width of the strip turns with the corners: (0, 1) in both pictures.
                require(isAt(d, w, 0, x, y + 1) && isAt(d, w, 1, x, y - 1), "end of the rope");
                require(isAt(d, w, 2, 10, 1) && isAt(d, w, 3, 10, -1), "standing end of the rope");
            }
            // Weight one draws the packet's own corners, and no walk changes the picture itself.
            const auto *one = pair.build(1);
            require(one, "rope at weight one");
            sameMesh(control, *one);
            sameMesh(control, pair.endpoint());

            // A worker's walk has its own copy of the corners, also after the next weights.
            uint32_t mi = 0;
            State live(ram.data(), &mi, []{});
            EmulatorConfiguration emulator{};
            UserConfiguration user{};
            EnhancementConfiguration enhancements{};
            live.ext.emulatorConfig = &emulator;
            live.ext.userConfig = &user;
            live.ext.enhancementConfig = &enhancements;
            Conker::SamplePair workers;
            workers.start(2);
            require(workers.prepare(*previous, *current), "rope pair of the workers");
            workers.schedule(current, 60, 240, live);
            for (unsigned tick = 60; tick < 240; tick += 60) {
                const auto *walk = workers.walkedAt(tick, true);
                require(walk && Conker::drawDigest(*walk) == Conker::drawDigest(*pair.build(tick / 240.0f)),
                        "rope of a worker");
            }
            workers.drop();
        }

        // A quad of an effect has no strip. Its corners move on lines. A load of a surface trail has six corners.
        for (unsigned corners : {4u, 6u}) {
            RopePacket a, b;
            a.rope(path, false, RopePacket::None, corners);
            b.rope(path, true, RopePacket::None, corners);
            Conker::SampleTask previous, current;
            a.draw(&previous, queue, ram);
            b.draw(&current, queue, ram);
            Conker::SamplePair pair;
            require(pair.prepare(previous, current), "quad pair");
            for (float w : {0.0f, 0.5f, 0.75f}) {
                const auto *walk = pair.build(w);
                require(walk && isAt(walk->drawData, w, 0, 4 - 4*w, 4*w + 1) && isAt(walk->drawData, w, 1, 4 - 4*w, 4*w - 1) &&
                        isAt(walk->drawData, w, 2, 10, 1), "quad");
            }
            sameMesh(pair.endpoint(), *pair.build(1));
        }

        // A list that does not fit the packet moves nothing.
        RopePacket a, b;
        a.rope(path, false, RopePacket::None);
        b.rope(path, true, RopePacket::None);
        b.points[0].index++;
        Conker::SampleTask previous, current;
        a.draw(&previous, queue, ram);
        b.draw(&current, queue, ram);
        require(current.points.loads.empty(), "a wrong index");
        Conker::SamplePair pair;
        require(pair.prepare(previous, current), "pair without a rope");
        const auto *half = pair.build(0.5f);
        require(half && isAt(half->drawData, 0.5f, 0, 0, 5) && isAt(half->drawData, 0.5f, 2, 10, 1), "held rope");
        puts("rope points passed");
    }
}
