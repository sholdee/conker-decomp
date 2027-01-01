// Included by the GPU-free GBI probe. The paced wiring of inproc.cpp's interpolation (ADR 0023): the
// latch gets the refresh step k of the frame rate, and the in-between pictures, their expiry and the sample schedule
// move by 60 k units. Without these cases, a latch without k (every refresh again) passed every test.
#pragma once
#include "../rt64_conker_pace.h"
#include "../rt64_conker_late.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <functional>
#include <stdexcept>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace RT64::Conker {
    // Two latches 2 fields apart (the first one cuts), or three with late at the third. The text names each call of
    // the renderer: prepare TICK/SPAN, schedule FIRST SPAN STEP, then TICK@DUE-EXPIRES for each in-between picture
    // (microseconds from the first latch), then the end tick or the cut.
    inline std::string pacedCalls(unsigned hz, unsigned rate, int latches = 2, Clock::duration late = {}) {
        DisplayClock clock;
        const Clock::time_point start{};
        Clock::time_point time = start;
        std::string text;
        auto us = [&](Clock::time_point t) {
            return std::to_string(std::chrono::duration_cast<std::chrono::microseconds>(t - start).count());
        };
        for (int latch = 0; latch < latches; ++latch) {
            if (latch == 2) time += late;
            // Each latch comes at its own field, 2 fields (33.3 ms) after the previous one. The second latch is at
            // the start, so the times of the text count from it (the first latch only cuts).
            const auto latched = start + std::chrono::nanoseconds(1'000'000'000LL * 2 * (latch - 1) / 60);
            const auto paced = pace(clock, uint32_t(1 + 2 * latch), hz, rate, 876, 648, latched, nullptr, 7, false,
                [&] { return time; },
                [&](unsigned tick, unsigned span) -> const char * {
                    text += "prepare " + std::to_string(tick) + "/" + std::to_string(span) + " ";
                    return nullptr;
                },
                [&](unsigned first, unsigned span, unsigned step) {
                    text += "schedule " + std::to_string(first) + " " + std::to_string(span) + " " +
                            std::to_string(step) + " ";
                },
                [&](const Presentation &p, unsigned tick) -> const char * {
                    if (!p.scratch || p.task != 7) throw std::runtime_error("paced picture");
                    text += std::to_string(tick) + "@" + us(p.due) + "-" + us(p.expires) + " ";
                    return nullptr;
                });
            text += paced.cut ? std::string("cut ") + paced.cut : "end " + std::to_string(paced.tick);
            text += "; ";
        }
        return text;
    }

    // The play log's frame rate line for the first latch at hz and the rate setting: the step that pace used.
    inline std::string pacedLine(unsigned hz, unsigned rate) {
        DisplayClock clock;
        const Clock::time_point start{};
        const auto paced = pace(clock, 1, hz, rate, 876, 648, start, nullptr, 7, false, [&] { return start; },
            [](unsigned, unsigned) -> const char * { return nullptr; }, [](unsigned, unsigned, unsigned) {},
            [](const Presentation &, unsigned) -> const char * { return nullptr; });
        return frameRateLine(paced);
    }

    // A latch that came late does not delay the pictures after it. The display clock used to start
    // each interval at the later of its latch and the previous endpoint, so one late latch moved every later
    // interval by its lateness until the next cut. A shorter field gap still
    // starts at the previous endpoint, as in the case "task 122 after task 121" of the probe.
    inline void probeCarry() {
        using namespace std::chrono_literals;
        auto field = [](uint32_t f) { return Clock::time_point(std::chrono::nanoseconds(1'000'000'000LL * f / 60)); };
        for (unsigned hz : {60u, 120u, 144u, 240u}) {
            for (unsigned ticks : {1u, 2u, 4u}) {
                for (auto late : {2500us, 5000us, 10000us, 20000us}) {
                    DisplayClock clock;
                    if (!clock.latch(1, hz, 876, 648, field(1), nullptr, ticks).hold)
                        throw std::runtime_error("carry: first picture");
                    // The latch of field 3 comes late; the latches after it come on time.
                    const auto slow = clock.latch(3, hz, 876, 648, field(3) + late, nullptr, ticks);
                    if (slow.hold || slow.start != field(3) + late) throw std::runtime_error("carry: late latch");
                    for (uint32_t f = 5; f <= 21; f += 2) {
                        const auto interval = clock.latch(f, hz, 876, 648, field(f), nullptr, ticks);
                        const auto off = interval.due(interval.span) - field(f + 2);
                        if (interval.hold || interval.start != field(f) || off > 1us || off < -1us) {
                            fprintf(stderr,
                                    "carry: %u Hz, k %u, %lld us late: field %u starts %lld us after its latch\n",
                                    hz, ticks, (long long)late.count(), f,
                                    (long long)std::chrono::duration_cast<std::chrono::microseconds>(
                                        interval.start - field(f)).count());
                            throw std::runtime_error("carry: a late latch delays a later picture");
                        }
                    }
                }
            }
            // Jitter of up to 2 ms keeps the intervals back to back: the next one starts at the previous endpoint.
            DisplayClock clock;
            clock.latch(1, hz, 876, 648, field(1));
            const auto early = clock.latch(3, hz, 876, 648, field(3) + 1500us);
            const auto next = clock.latch(5, hz, 876, 648, field(5));
            if (next.start != early.due(early.span)) throw std::runtime_error("carry: jitter below 2 ms");
            // A shorter field gap with a late latch: the overlap of the gap stays, the lateness goes. Fields 294,
            // 298 (10 ms late) and 300: 300 starts 2 fields after its latch, at the endpoint that 298 had on time.
            DisplayClock w3;
            w3.latch(294, hz, 876, 648, field(294));
            const auto a = w3.latch(298, hz, 876, 648, field(298) + 10ms);
            const auto b = w3.latch(300, hz, 876, 648, field(300));
            const bool aligned = b.start >= field(302) - 2ms && b.start <= field(302) + 2ms;
            if (a.hold || b.hold || b.start >= a.due(a.span) || !aligned)
                throw std::runtime_error("carry: shorter field gap after a late latch");
            // A host stall that uses up the overlap: fields 294 and 298 on time, then 300 and
            // every later two-field latch 100 ms late, as when the event loop drops the owed time. 298's endpoint has
            // passed when 300 latches, so 300 and the latches after it start at their latch.
            auto within = [](Clock::time_point t, Clock::time_point want) {
                return t >= want - 1us && t <= want + 1us;
            };
            DisplayClock stall;
            stall.latch(294, hz, 876, 648, field(294));
            stall.latch(298, hz, 876, 648, field(298));
            for (uint32_t f = 300; f <= 600; f += 2) {
                const auto interval = stall.latch(f, hz, 876, 648, field(f) + 100ms);
                if (interval.hold || !within(interval.start, field(f) + 100ms)) {
                    fprintf(stderr, "carry: %u Hz, field %u starts %lld us after its latch\n", hz, f,
                            (long long)std::chrono::duration_cast<std::chrono::microseconds>(
                                interval.start - field(f) - 100ms).count());
                    throw std::runtime_error("carry: overlap kept after a stall used it up");
                }
            }
            // A latch that comes late inside the overlap: field 300 20 ms late, while 298's endpoint (field 302) is
            // still ahead. 300 starts at that endpoint, not 2 fields after its late latch.
            DisplayClock inside;
            inside.latch(294, hz, 876, 648, field(294));
            inside.latch(298, hz, 876, 648, field(298));
            const auto c = inside.latch(300, hz, 876, 648, field(300) + 20ms);
            if (c.hold || !within(c.start, field(302)))
                throw std::runtime_error("carry: late latch inside the overlap");
        }
        printf("display clock carry passed\n");
    }

    // Play on a fake clock with a card that needs a time for each picture, as RT64's threads do it: the game's own picture
    // comes first, a picture that expired in its walk is not drawn, and the present thread waits until it is due. The display
    // shows one picture for each refresh, in the order of the present calls. With N images, a picture gets its image when the
    // one N - 1 before it shows. look: the late look is on, without worker threads.
    struct SlowPlay {
        struct Cost { double walk, card; }; // ms, for picture 0 the game's own one
        struct Seen { Clock::time_point at, of; int interval; Clock::time_point moment; };
        unsigned images = 3;
        double phase = 0;                   // the time of the display's refreshes, 0 to 1
        bool after = false;                 // the wait for the image comes after the present call before it, not before its own
        double wake = 0;                    // the present thread wakes so many ms after the start, for the first picture of interval 12
        double real = 0;                    // the display's true rate in Hz if it is not the hz of the clock (refresh_model.cpp)
        double deadline = 0;                // a picture must come so many ms before the refresh that shows it
        double release = 0;                 // the display gives an image back so many ms after a refresh
        double oversleep = 0;               // the present thread wakes up to so many ms after the time that a picture is due
        std::function<void(DisplayClock &, Clock::time_point)> tell; // before each latch, what the port knows of the display (refresh_model.cpp)
        std::vector<Seen> display;          // the refresh of each picture, the time when it is due, and the moment of the game that it shows
        std::vector<int> shown;             // the in-between pictures of each interval
        std::string starts;                 // the ticks that started, with the result of each: + in time, ~ late, - not shown
        bool out = false;                   // a picture came after the end of its interval, or before the one before it, or the end tick is wrong

        static std::chrono::nanoseconds ms(double v) { return std::chrono::nanoseconds((long long)(v * 1e6)); }

        template <class CostOf> void play(unsigned hz, unsigned rate, int latches, const CostOf &cost, SlowScene *slow, LateAhead *look = nullptr) {
            DisplayClock clock;
            Clock::time_point now{}, busy{}, last{};
            const double refresh = 1e9 / (real ? real : hz);
            uint32_t dice = 1;
            const auto late = [&] { // 0 to oversleep, the same row of numbers in each run
                dice = dice * 1664525u + 1013904223u;
                return ms(oversleep * (dice >> 8) / 0x1p24);
            };
            const auto image = [&](Clock::time_point t) {
                return display.size() + 1 < images ? t : std::max(t, display[display.size() + 1 - images].at + ms(release));
            };
            const auto present = [&](Clock::time_point t, Clock::time_point of, int i, double weight) {
                auto at = Clock::time_point(std::chrono::nanoseconds(
                    (long long)((std::floor((t.time_since_epoch().count() + deadline * 1e6) / refresh - phase) + 1 + phase) * refresh)));
                if (!display.empty()) at = std::max(at, display.back().at + std::chrono::nanoseconds((long long)refresh));
                display.push_back({at, of, i, Clock::time_point(std::chrono::nanoseconds(1'000'000'000LL * (2 * i + 60) / 60)) + ms(weight * 100 / 3)});
                if (after) now = std::max(now, image(t));
            };
            for (int i = 0; i < latches; ++i) {
                const Clock::time_point latched(std::chrono::nanoseconds(1'000'000'000LL * (2 * i + 60) / 60));
                now = std::max(now, latched);
                busy = std::max(busy, now) + ms(cost(i, 0).card);
                now += ms(cost(i, 0).walk);
                SampleRun run;
                int picture = 0, all = 0;
                const auto step = std::chrono::nanoseconds(look ? 1'000'000'000LL * refreshStep(hz, rate) / hz : 0);
                LateSpan span{true, look ? &look->needs : nullptr};
                if (tell) tell(clock, latched);
                const auto paced = pace(clock, uint32_t(1 + 2 * i), hz, rate, 876, 648, latched, nullptr, 7, false,
                    [&] { return now; }, [](unsigned, unsigned) -> const char * { return nullptr; },
                    [](unsigned, unsigned, unsigned) {}, [&](const Presentation &p, unsigned tick) -> const char * {
                        const bool earlier = std::exchange(run.shown, false);
                        const bool ending = p.weight == LateEnd; // the late look's picture in place of the game's own one
                        const Cost c = cost(i, ++picture);
                        const auto walks = now;
                        now += ms(c.walk);
                        const auto walked = now;
                        if (!p.expired(now)) now = busy = std::max(now, busy) + ms(c.card);
                        if (run.accept(p, false, now)) {
                            now = std::max(image(now), p.due + late());
                            if (i == 12 && picture == 1) now = std::max(now, latched + ms(wake));
                            if ((run.shown = run.accept(p, false, now))) {
                                out |= now >= p.expires || now < last;
                                last = now;
                                present(now, p.due, i, p.weight);
                            }
                        }
                        const bool seen = run.shown;
                        SlowScene unused;
                        const bool own = (slow ? *slow : unused).took(run, earlier, ending);
                        if (look) look->add(picture - 1, own, walks, walked, p.due, now, step, {}, false);
                        all += seen && !ending;
                        starts += std::to_string(tick) + (own ? "+ " : seen ? "~ " : "- ");
                        now += ms(.03);
                        return nullptr;
                    }, look ? &span : nullptr, slow);
                const bool hold = paced.interval.hold;
                out |= !hold && paced.tick >= paced.interval.span + paced.interval.step; // the end tick is the first one at the end or after it
                const auto end = hold ? latched : paced.interval.due(paced.interval.span);
                const bool skip = look && paced.tick == paced.interval.span ? run.shown : run.skipEndpoint(paced.tick, paced.interval.span);
                if (hold || !skip) present(std::max(image(std::max(now, busy)), end + late()), end, i, hold ? 0 : 1);
                shown.push_back(all);
                starts += "; ";
            }
        }
        int sum(int from, int to) const {
            int n = 0;
            for (int i = from; i < to; ++i) n += shown[i];
            return n;
        }
        // The longest time from the moment that a picture shows to its refresh.
        double delay(int from) const {
            double most = 0;
            for (const auto &s : display)
                if (s.interval >= from) most = std::max(most, std::chrono::duration<double, std::milli>(s.at - s.of).count());
            return most;
        }
    };

    inline void probeSlowScene() {
        using Cost = SlowPlay::Cost;
        const auto require = [](bool ok, const std::string &what) {
            if (!ok) throw std::runtime_error("slow scene: " + what);
        };
        // One picture: what it leaves for the interval. Only one in its own time stands for the game's own picture.
        for (const auto &[shown, late, earlier, end, own, flag] : {std::tuple(true, false, false, false, true, true),
                {true, false, false, true, true, true}, {true, true, false, false, false, false}, {true, true, true, false, false, true},
                {false, true, true, false, false, true}, {false, false, true, true, false, false}, {false, true, false, false, false, false}}) {
            SlowScene s;
            SampleRun run;
            run.shown = shown, run.late = late;
            require(s.took(run, earlier, end) == own && run.shown == flag && s.late == unsigned(late) && s.passed == (shown && late), "the result of one picture");
        }
        // The next picture shows late after one late picture of the same interval, or after two of the interval before.
        for (const auto &[late, before, shows] : {std::tuple(0u, 0u, false), {1u, 0u, true}, {0u, 1u, false}, {0u, 2u, true}}) {
            SlowScene s;
            s.late = late, s.before = before;
            require(s.shows() == shows, "which pictures show late");
        }
        { // A cut of the clock ends all of it.
            DisplayClock clock;
            SlowScene s;
            s.late = 5;
            pace(clock, 1, 240, 0, 876, 648, {}, nullptr, 7, false, [] { return Clock::time_point{}; },
                [](unsigned, unsigned) -> const char * { return nullptr; }, [](unsigned, unsigned, unsigned) {},
                [](const Presentation &, unsigned) -> const char * { return nullptr; }, nullptr, &s);
            require(!s.shows() && !s.late, "after a cut");
        }
        // One refresh is 4.2 ms at 240 Hz. The first picture is late and does not show. The second one shows late, so the third one
        // does not start. In the last part of a calm interval, no late picture shows. With two late pictures in the interval
        // before, it does. At 120 pictures a second on the same display, no picture is left out.
        for (const auto &[rate, before, first, second, wanted] : {std::tuple(0u, 0u, 9., 5., "60- 120~ 240+ 300+ 360+ 420+ ; "),
                {0u, 1u, 9., 17., "60- 120~ 360+ 420+ ; "},
                {0u, 1u, 9., 20.2, "60- 120- 420+ ; "}, {0u, 2u, 9., 20.2, "60~ 180~ 420+ ; "}, {120u, 0u, 18., 9., "120- 240~ 360+ ; "}}) {
            SlowPlay p{3, .3};
            SlowScene s;
            p.play(240, rate, 2, [&s, before = before, first = first, second = second](int i, int k) {
                if (i && !k) s.late = before; // of the interval before this one
                return i && k == 1 ? Cost{first, .1} : i && k == 2 ? Cost{second, .1} : Cost{.1, .1};
            }, &s);
            require(p.starts == std::string("; ") + wanted, "the pictures after a late one: " + p.starts);
        }
        // The scene of the measurement: 6.9 ms for each picture. At 240 Hz, one refresh is 4.2 ms, so without late pictures
        // only the game's own 30 pictures a second stay. least: in-between pictures for each picture of the game.
        for (const auto &[hz, rate, least] : {std::tuple(120u, 0u, 1), {144u, 0u, 1}, {165u, 0u, 2}, {240u, 0u, 3}, {360u, 0u, 3}, {240u, 120u, 1}, {240u, 80u, 1}}) {
            const auto cost = [](int, int k) { return k ? Cost{4.5, 2.4} : Cost{5, 10}; };
            const std::string name = std::to_string(hz) + " Hz, rate " + std::to_string(rate);
            SlowPlay old, now;
            SlowScene slow;
            old.play(hz, rate, 100, cost, nullptr);
            now.play(hz, rate, 100, cost, &slow);
            printf("slow scene, %s: %d and %d in-between pictures a second\n", name.c_str(), old.sum(40, 70), now.sum(40, 70));
            require(now.sum(10, 100) >= 90 * least && now.sum(10, 100) >= old.sum(10, 100), name + ": " + now.starts.substr(0, 200));
            require(!now.out, name + ": a picture outside its interval");
        }
        // A stall of 2.96 refreshes in the first picture, in its work or in the wait of the present thread. The late second picture
        // must not take the refresh of the game's own one.
        for (unsigned images : {2u, 3u}) for (bool waitsAfter : {false, true}) for (bool wakes : {false, true}) {
            const double refresh = 1000 / 120.;
            SlowPlay calm{images, .7, waitsAfter}, p{images, .7, waitsAfter};
            if (wakes) p.wake = 2.96 * refresh;
            SlowScene slow;
            calm.play(120, 0, 60, [&](int, int k) { return Cost{k ? .79 * refresh : 0, 0}; }, nullptr);
            p.play(120, 0, 60, [&](int i, int k) { return Cost{(!k ? 0 : i == 12 && k == 1 && !wakes ? 2.96 : .79) * refresh, 0}; }, &slow);
            require(p.delay(14) <= calm.delay(14) + .1, "a stall of 2.96 refreshes stays in the line: " + p.starts);
        }
        // The wait for the display can come before the present call, with or without the late look, or after it.
        for (int mode : {0, 1, 2}) {
            const bool look = mode == 1, waitsAfter = mode == 2;
            const auto with = [&](LateAhead &&ahead) { ahead.most = 0; return look ? &ahead : nullptr; };
            long stalls = 0, stuck = 0, stays = 0, fresh = 0, gone = 0, fewer = 0, more = 0;
            for (unsigned hz : {60u, 75u, 120u, 144u, 165u, 240u, 360u}) for (unsigned rate : {0u, 60u}) for (unsigned images : {2u, 3u})
            for (double phase : {.02, .15, .3, .45, .6, .7, .8, .95}) for (double own : {1., 5.}) for (double c : {.1, .35, .6, .8}) {
                const double refresh = 1000.0 / hz;
                const std::string name = std::to_string(hz) + " Hz, rate " + std::to_string(rate) + ", " + std::to_string(images) +
                    " images, phase " + std::to_string(phase) + ", own " + std::to_string(own) + " ms, cost " + std::to_string(c);
                // A calm machine with small differences: exactly the same pictures at the same times. With two images, a few of
                // these machines lose pictures in the old pacing too. Then the new one shows no fewer.
                const auto calm = [&](int i, int k) {
                    const double v = 1 + .1 * ((i * 7919u + k * 104729u) % 97 / 97.);
                    return k ? Cost{c * refresh * .6 * v, c * refresh * .4 * v} : Cost{.5, own * v};
                };
                SlowPlay old{images, phase, waitsAfter}, now{images, phase, waitsAfter};
                SlowScene slow;
                old.play(hz, rate, 45, calm, nullptr, with({}));
                now.play(hz, rate, 45, calm, &slow, with({}));
                const bool clean = old.starts.find('-') == std::string::npos;
                require(clean ? old.starts == now.starts : now.display.size() >= old.display.size(), name + ", calm: " + old.starts + " and " + now.starts);
                // One stall of one picture (0 is the game's own one). In some cases a picture then stays in the line of the display
                // without end. The old pacing has this too. The new one must not have it more often. A new case does not count if the
                // old pacing already loses pictures on the calm machine: there, its line gets free refreshes all the time. A stall
                // of a picture that never starts is no stall, and is not in the number of cases.
                for (double stall : {.6 * refresh, .9 * refresh, 1.3 * refresh, 2.75 * refresh, 25., 60., 150.}) for (int k = 0; k <= 9; ++k) {
                    bool hit = false;
                    const auto once = [&](int i, int j) {
                        Cost v = calm(i, j);
                        hit |= i == 12 && j == k;
                        if (i == 12 && j == k) (j == 1 ? v.card : v.walk) += stall;
                        if (i == 12 && j == k && !j) v.card += stall; // the first picture waits for both parts of the game's
                        return v;
                    };
                    SlowPlay before{images, phase, waitsAfter}, after{images, phase, waitsAfter};
                    SlowScene scene;
                    before.play(hz, rate, 45, once, nullptr, with({}));
                    after.play(hz, rate, 45, once, &scene, with({}));
                    const bool was = before.delay(30) > old.delay(30) + .1, is = after.delay(30) > old.delay(30) + .1;
                    // With two images, a stall can change if the last picture of each interval still gets its image, with both pacings.
                    const int gain = after.sum(0, 45) - before.sum(0, 45);
                    fewer += gain < -3, more += gain > 3;
                    stalls += hit, stuck += was, stays += is, fresh += is && !was && clean, gone += was && !is;
                    require(!after.out, name + ", a stall of " + std::to_string(stall) + " ms in picture " + std::to_string(k) + ": " + after.starts);
                }
            }
            printf("one stall%s: the display stays late in %ld of %ld cases, with the old pacing in %ld (%ld new, %ld gone). More than 3 pictures fewer in %ld, more in %ld\n",
                   look ? ", late look" : waitsAfter ? ", waits after" : "", stays, stalls, stuck, fresh, gone, fewer, more);
            require(fresh <= gone + 3 && fresh * 250 <= stalls, "the display stays late more often");
            require(fewer <= more && fewer * 10000 <= stalls, "a stall costs more pictures");
        }
        long loads = 0, more = 0, fewer = 0;
        // Many loads, also with single slow pictures and slow parts. Never a picture outside its interval.
        double worst = 1;
        std::string bad;
        for (unsigned hz : {60u, 120u, 144u, 165u, 240u, 360u}) for (unsigned rate : {0u, 60u, 120u}) for (double own : {1., 5., 10.})
        for (double c = .5; c < 24; c += .7) for (int kind = 0; kind < 4; ++kind) {
            const auto cost = [&](int i, int j) {
                double v = c;
                if (!j) return Cost{.5, own};
                if (kind == 1 && (i * 7919u + j * 104729u) % 97 < 10) v = 9;
                if (kind == 2 && i % 20 < 4) v = c * 3;
                if (kind == 3) v = 1 + (i * 7919u) % 97 / 97. * 9;
                return Cost{v * .6, v * .4};
            };
            SlowPlay before{3, .3}, after{3, .3};
            SlowScene scene;
            before.play(hz, rate, 100, cost, nullptr);
            after.play(hz, rate, 100, cost, &scene);
            const std::string where = std::to_string(hz) + " Hz, rate " + std::to_string(rate) + ", " + std::to_string(c) + " ms, own " +
                std::to_string(own) + ", kind " + std::to_string(kind) + ": " + std::to_string(before.display.size()) + " and " + std::to_string(after.display.size());
            loads++, more += after.display.size() > before.display.size(), fewer += after.display.size() < before.display.size();
            if (const double r = double(after.display.size()) / before.display.size(); r < worst) worst = r, bad = where;
            require(!after.out, where + ", a picture outside its interval");
        }
        printf("%ld loads: more pictures in %ld, fewer in %ld, at worst %.3f (%s)\n", loads, more, fewer, worst, bad.c_str());
        require(worst > .97, bad);
        printf("slow scene passed\n");
    }

    inline void probePace() {
        probeCarry();
        probeSlowScene();
        auto expect = [](const std::string &actual, const std::string &wanted, const char *name) {
            if (actual == wanted) return;
            fprintf(stderr, "%s: %s\n", name, actual.c_str());
            throw std::runtime_error(std::string("paced wiring: ") + name);
        };
        // 240 Hz at 60: every 4th refresh. One in-between picture at the half, expiring at the endpoint.
        expect(pacedCalls(240, 60), "cut first picture; prepare 240/480 schedule 240 480 240 240@16666-33333 end 480; ",
               "240 Hz at 60");
        expect(pacedCalls(240, 120),
               "cut first picture; prepare 120/480 schedule 120 480 120 120@8333-16666 240@16666-25000 "
               "360@25000-33333 end 480; ",
               "240 Hz at 120");
        // Match refresh rate: every refresh, as before the setting.
        expect(pacedCalls(240, 0),
               "cut first picture; prepare 60/480 schedule 60 480 60 60@4166-8333 120@8333-12500 180@12500-16666 "
               "240@16666-20833 300@20833-25000 360@25000-29166 420@29166-33333 end 480; ",
               "240 Hz at the display rate");
        // 144 Hz at 60: every 2nd refresh (72 fps). The phase carries into the next picture, and the last
        // in-between picture expires at the endpoint.
        expect(pacedCalls(144, 60, 3),
               "cut first picture; prepare 120/288 schedule 120 288 120 120@13888-27777 240@27777-33333 end 360; "
               "prepare 72/288 schedule 72 288 120 72@41666-55555 192@55555-66666 end 312; ",
               "144 Hz at 60");
        // A saved 98 at 240 Hz is 80 fps, every 3rd refresh.
        expect(pacedCalls(240, 98),
               "cut first picture; prepare 180/480 schedule 180 480 180 180@12500-25000 360@25000-33333 end 540; ",
               "240 Hz at 98");
        // A late renderer at the third latch of 240 Hz at 120: the tick at 120 expired, so the pictures move on by
        // the step to 240 and 360.
        expect(pacedCalls(240, 120, 3, std::chrono::microseconds(52000)),
               "cut first picture; prepare 120/480 schedule 120 480 120 120@8333-16666 240@16666-25000 "
               "360@25000-33333 end 480; prepare 240/480 schedule 240 480 120 240@49999-58333 360@58333-66666 "
               "end 480; ",
               "240 Hz at 120, late");
        // The play log names the rate and the step that the latch used (port/rt64/README.md), also when it cuts.
        expect(pacedLine(240, 60), "RT64 frame rate: 60 fps. Every 4th refresh of this 240 Hz display.",
               "log line at 240 Hz and 60");
        expect(pacedLine(144, 60), "RT64 frame rate: 72 fps. Every 2nd refresh of this 144 Hz display.",
               "log line at 144 Hz and 60");
        expect(pacedLine(240, 98), "RT64 frame rate: 80 fps. Every 3rd refresh of this 240 Hz display.",
               "log line at 240 Hz and 98");
        expect(pacedLine(240, 0), "RT64 frame rate: 240 fps. Every refresh of this 240 Hz display.",
               "log line at the display rate");
        expect(pacedLine(0, 60), "RT64 frame rate: 0 fps. The refresh rate of this display is unknown.",
               "log line on an unknown display");
        // The menu changes the rate at once. Only play with interpolation takes it, and only a new rate.
        if (menuRate(false, true, 60, false, 120) != 120 || menuRate(false, true, 60, true, 120) != 0 ||
            menuRate(false, true, 0, false, 144) != 144 || menuRate(false, true, 60, false, 60) != -1 ||
            menuRate(false, true, 0, true, 60) != -1 || menuRate(true, true, 60, false, 120) != -1 ||
            menuRate(false, false, 60, false, 120) != -1 ||
            // With a modern control, the rows do not change the rate.
            menuRate(false, true, 0, false, 144, true) != -1 || menuRate(false, true, 0, true, 60, true) != -1)
            throw std::runtime_error("paced wiring: menu rate");
        // After the change, the reset clock cuts at the next latch, which then uses the new step (k = 2 at 240 Hz
        // and 120), as at a first picture.
        {
            DisplayClock clock;
            const Clock::time_point start{};
            auto none = [](unsigned, unsigned) -> const char * { return nullptr; };
            auto submit = [](const Presentation &, unsigned) -> const char * { return nullptr; };
            auto now = [&] { return start; };
            pace(clock, 1, 240, 60, 876, 648, start, nullptr, 7, false, now, none, [](unsigned, unsigned, unsigned) {},
                 submit);
            clock.reset();
            const auto after = pace(clock, 3, 240, 120, 876, 648, start + std::chrono::milliseconds(33), nullptr, 7,
                                    false, now, none, [](unsigned, unsigned, unsigned) {}, submit);
            expect(std::string(after.cut ? after.cut : "none") + " " + frameRateLine(after),
                   "first picture RT64 frame rate: 120 fps. Every 2nd refresh of this 240 Hz display.",
                   "menu rate change");
        }
        // The late look: its last picture is a scratch picture too, so the renderer needs the pair also when a stall
        // left no other picture of the interval, or the interval has no other one.
        for (const auto stall : {std::chrono::milliseconds(0), std::chrono::milliseconds(35)}) for (uint32_t fields : {1u, 2u}) {
            DisplayClock clock;
            LateSpan late;
            late.on = true;
            const Clock::time_point start{};
            const auto latched = start + std::chrono::nanoseconds(1'000'000'000LL * fields / 60);
            bool pair = false;
            std::string text;
            for (int latch = 0; latch < 2; ++latch) {
                pair = false;
                pace(clock, latch ? 1 + fields : 1, 60, 0, 876, 648, latch ? latched : start, nullptr, 7, false,
                    [&] { return latch ? latched + stall : start; },
                    [&](unsigned tick, unsigned span) -> const char * { pair = tick < span; return nullptr; },
                    [](unsigned, unsigned, unsigned) {},
                    [&](const Presentation &p, unsigned) -> const char * {
                        text += p.weight == LateEnd ? "end" : "between ";
                        if (!pair) text += " without its pair";
                        return nullptr;
                    }, &late);
            }
            expect(text, fields == 2 && !stall.count() ? "between end" : "end", "the late look at 60 Hz");
        }
        printf("paced wiring passed\n");
    }
}
