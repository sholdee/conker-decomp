// CPU cases for the in-between pictures of the frame echo and the red views (rt64_conker_echo.h, feedback.h). Include
// this after sample_cases.h.
#pragma once
#include "../rt64_conker_echo_history.h"

namespace {
    constexpr uint32_t EchoSlot = 0x100000, EchoCopy = FEEDBACK_COPY;

    void echoStrips(Packet &p) {
        for (uint32_t w : {0xfc11fe23u, 0xfffff7fbu, 0xfa000000u, 0xffffffd2u, 0xef000cffu, 0x00504340u, 0xd9000000u, 0u, 0xd7000002u, 0xffffffffu})
            p.words.push_back(w);
        for (uint32_t y = 0; y < 216; y += 4) {
            p.emit(0xf5100000, 0x07000000);
            p.emit(0xfd100000, EchoCopy + y * 584);
            p.emit(0xf3000000, 0x0748f01d);
            p.emit(0xf5109200, 0);
            p.emit(0xf2000000, 0x0048c00c);
            p.emit(0xe4490000 | (y + 4) << 2, y << 2);
            p.emit(0xe1000000, 0);
            p.emit(0xf1000000, 0x04000400);
            p.emit(0xe7000000, 0);
        }
    }

    // One strip of the save is enough: each one has the same words.
    void saveStrip(Packet &p) {
        p.emit(0xff100123, EchoCopy);
        p.emit(0xed000000, 0x00490360);
        p.emit(0xfcffffff, 0xfffcf279);
        p.emit(0xef000cff, 0x0f0a4000);
        p.emit(0xf5104000, 0x07000000);
        p.emit(0xfd100123, EchoSlot);
        p.emit(0xf4000000, 0x071fc03c);
        p.emit(0xf5104000, 0);
        p.emit(0xf2000000, 0x001fc03c);
        p.emit(0xe4200040, 0);
        p.emit(0xe1000000, 0);
        p.emit(0xf1000000, 0x04000400);
        p.emit(0xe7000000, 0);
        p.emit(0xef080c3f, 0x0f0a4000);
        p.emit(0xff100123, EchoSlot);
    }

    void tintStrip(Packet &p) {
        p.emit(0xfc119623, 0xff2fffff);
        p.emit(0xfa000100, 0xc00000ff);
        p.emit(0xef000c0f, 0x0f0a4004);
        p.emit(0xfd100123, EchoSlot);
        p.emit(0xf5108000, 0x07080200);
        p.emit(0xf4000000, 0x073fc01c);
        p.emit(0xf5108000, 0x00080200);
        p.emit(0xf2000000, 0x003fc01c);
        p.emit(0xe4400020, 0);
        p.emit(0xe1000000, 0);
        p.emit(0xf1000000, 0x04000400);
    }

    enum class Effect { Echo, FirstSave, EchoTwice, Tint, EchoAndTint };

    Packet effectPicture(const char *path, Effect effect, int x) {
        Packet p;
        p.begin(path);
        p.emit(0xff100123, EchoSlot);
        // The game draws the whole picture before the effect.
        p.emit(0xef300000, 0);
        p.emit(0xf7000000, 0x00010001);
        p.emit(0xf648c35c, 0);
        p.emit(0xe7000000, 0);
        p.emit(0xef000000, 0x30);
        p.lights();
        p.perspective(0, x);
        if (effect == Effect::Echo || effect == Effect::EchoTwice || effect == Effect::EchoAndTint) echoStrips(p);
        if (effect != Effect::Tint) saveStrip(p);
        if (effect == Effect::Tint || effect == Effect::EchoAndTint) tintStrip(p);
        if (effect == Effect::EchoTwice) echoStrips(p);
        p.end();
        return p;
    }

    // copy and slot: the strips that read the screen copy and the picture itself. copied: those with a picture on the card.
    // split: the tint starts a new pair, because it reads what the pair before it drew.
    struct Reads { unsigned copy = 0, slot = 0, copied = 0; bool intoCopy = false, split = false; };

    Reads readsOf(const Workload &work) {
        Reads r;
        for (uint32_t f = 0; f < work.fbPairCount; f++) {
            const auto &fb = work.fbPairs[f];
            r.intoCopy |= fb.colorImage.address == EchoCopy;
            for (uint32_t p = 0; p < fb.projectionCount; p++) {
                for (uint32_t c = 0; c < fb.projections[p].gameCallCount; c++) {
                    const auto &call = fb.projections[p].gameCalls[c].callDesc;
                    if (!call.tileCount || !call.loadCount) continue;
                    const uint32_t address = work.drawData.loadOperations.at(call.loadIndex).texture.address;
                    r.copy += address >= EchoCopy && address < EchoCopy + FEEDBACK_BYTES;
                    r.slot += address == EchoSlot;
                    r.split |= address == EchoSlot && f > 0;
                    DrawCallTile tile = work.drawData.callTiles.at(call.tileIndex);
                    State::checkTileCopyTexcoords(tile);
                    r.copied += tile.tileCopyUsed;
                }
            }
        }
        return r;
    }

    void probeEchoHistory() {
        // Numbers in place of pictures. World n draws the value world(n), at each time between two pictures. The game
        // picture is F(n) = (1-a) W(n) + a C(n-1), and C(n) = F(n).
        const double a = 210 / 255.0;
        auto world = [](double t) { return 10 + 3 * t; };
        for (int rate : {2, 4, 8}) {
            Conker::EchoHistory history;
            double saved[2] = {}, copy = world(0), shown = copy; // Picture 0 only writes the copy.
            for (int n = 1; n < 40; n++) {
                const unsigned place = history.next(); // The save runs before picture n changes the copy.
                saved[place] = copy;
                history.saved();
                const double before = copy, game = (1 - a) * world(n) + a * copy;
                copy = game;
                auto between = [&](double t) {
                    const auto mix = history.mix(float(t));
                    return (1 - a) * world(n - 1 + t) + a * ((1 - mix.weight) * saved[mix.older] + mix.weight * saved[mix.newer]);
                };
                require(std::abs(between(1) - game) < 1e-9, "the echo at weight 1 is not the game picture");
                require(std::abs(between(0) - before) < 1e-9, "the echo at weight 0 is not the game picture before it");
                for (int k = 1; k <= rate; k++) {
                    const double now = k < rate ? between(double(k) / rate) : game;
                    require(now > shown && now - shown < 1.01 * 3 / rate, "the echo jumps between two pictures");
                    shown = now;
                }
            }
            history.clear();
            require(!history.count, "the end of the effect keeps a copy");
        }
    }

    void probeEcho(const char *path, WorkloadQueue &queue, std::vector<uint8_t> &ram) {
        probeEchoHistory();
        auto sample = [&](Effect effect, const char *&failure) -> Reads {
            const Packet a = effectPicture(path, effect, 0), b = effectPicture(path, effect, 2);
            Conker::SampleTask previous, current;
            Conker::SamplePair pair;
            a.draw(&previous, queue, ram);
            b.draw(&current, queue, ram);
            failure = pair.prepare(previous, current) ? nullptr : pair.failure;
            if (failure) return {};
            const Workload *half = pair.build(0.5f);
            if (!half) throw std::runtime_error(pair.failure);
            const float x = half->drawData.posScreen[0].x, start = pair.build(0.0f)->drawData.posScreen[0].x,
                        end = pair.build(1.0f)->drawData.posScreen[0].x;
            require(start < x && x < end, "a picture with a screen effect does not move");
            require(b.words.size() == current.words.size(), "a sample has another number of commands");
            // The in-between takes the light of the first walk of its task, as an ordinary one does.
            Conker::SamplePair own, wrong;
            own.plant.noShades = wrong.plant.wrongShade = true;
            require(own.prepare(previous, current) && wrong.prepare(previous, current), "lit pairs with a screen effect");
            const uint64_t lit = Conker::drawDigest(*own.build(0.5f));
            require(Conker::drawDigest(*pair.build(0.5f)) == lit, "a screen effect with kept shades");
            require(Conker::drawDigest(*wrong.build(0.5f)) != lit, "a screen effect works out its own light");
            return readsOf(*pair.build(0.5f));
        };
        const char *failure = nullptr;
        // The in-between picture reads each strip of the copy, on the card, and never writes the copy.
        const Reads echo = sample(Effect::Echo, failure);
        require(!failure, failure ? failure : "");
        require(echo.copy == 54 && echo.copied == 54, "a strip of the echo has no picture to read");
        require(!echo.intoCopy && !echo.slot, "an in-between picture writes the copy of the next game picture");
        // The first picture of the effect has no echo yet.
        const Reads first = sample(Effect::FirstSave, failure);
        require(!failure && !first.copy && !first.slot && !first.intoCopy, "the first picture of the echo");
        // A second echo after the write needs the copy that an in-between picture does not make.
        bool held = false;
        try { sample(Effect::EchoTwice, failure); }
        catch (const std::runtime_error &e) { held = std::string(e.what()) == "sync or framebuffer texture"; }
        require(held, "an echo after the write of the copy is not held");
        // The red view reads the in-between picture itself.
        const Reads tint = sample(Effect::Tint, failure);
        require(!failure && tint.slot == 1 && tint.copied == 1 && !tint.copy, "the tint has no picture to read");
        // Both in one picture: a hit in a match with several players, for one of them with the sight.
        const Reads both = sample(Effect::EchoAndTint, failure);
        require(!failure && both.copy == 54 && both.slot == 1 && both.copied == 55 && !both.intoCopy, "the echo with the tint");
        require(tint.split && both.split, "echo_memory.h: the tint is no pair of its own");
        puts("the frame echo and the red views have in-between pictures");
    }
}
