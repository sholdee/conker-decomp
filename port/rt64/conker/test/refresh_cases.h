// Included by the GPU-free GBI probe. The measured refreshes of the display (rt64_conker_refresh.h) and the clock with them.
#pragma once
#include "../rt64_conker_pace.h"
#include "../rt64_conker_refresh.h"

#include <cmath>
#include <cstdio>
#include <functional>
#include <random>
#include <stdexcept>
#include <string>
#include <utility>

namespace RT64::Conker {
    // seconds of made refresh times: at(i) is refresh i in seconds, a negative time is a missing one.
    inline RefreshLine measured(double reported, int count, const std::function<double(int)> &at, RefreshLine line = {}) {
        for (int i = 0; i < count; ++i) if (const double t = at(i); t >= 0) line.add(t * 1e9, 1e9 / reported);
        return line;
    }

    inline void probeRefreshes() {
        const auto require = [](bool ok, const std::string &what) {
            if (!ok) throw std::runtime_error("refreshes: " + what);
        };
        std::mt19937 dice(3);
        const auto roll = [&](double most) { return std::uniform_real_distribution<double>(0, most)(dice); };
        struct Display { double real, reported; };
        for (const auto [real, reported] : {Display{239.8929, 240}, {59.9504, 60}, {74.973, 74}, {143.856, 143}, {164.958, 164}, {119.877, 120}, {359.96, 360}}) {
            const std::string name = std::to_string(real) + " Hz: ";
            // Up to 0.15 ms late, each 97th one is missing and each 61st one half a refresh late.
            const auto real_time = [&, r = real](int i) {
                return i % 97 == 5 ? -1 : 5000 + i / r + roll(1.5e-4) + (i % 61 == 7 ? .5 / r : 0);
            };
            const int count = int(12 * real);
            const auto line = measured(reported, count, real_time).now();
            require(line.period > 0, name + "no line");
            require(std::abs(1e9 / line.period / real - 1) < 30e-6, name + "found " + std::to_string(1e9 / line.period));
            const double at = double(line.at.time_since_epoch().count()) / 1e9 - 5000;
            require(std::abs(at * real - std::round(at * real)) / real < .3e-3, name + "a refresh at a wrong time");
            // A pause of ten seconds, as with a window on a display that sleeps, keeps the number of the refresh.
            auto longer = measured(reported, count, real_time);
            for (int i = 0; i < int(4 * real); ++i) longer.add((5000 + (std::round(22 * real) + i) / real) * 1e9, 1e9 / reported);
            const auto after = longer.now();
            require(after.period > 0, name + "no line after a pause");
            const double off = double(after.at.time_since_epoch().count()) / 1e9 - 5000, number = double(after.index - line.index) - (off - at) * real;
            require(std::abs(number) < .2, name + "a wrong number after a pause: " + std::to_string(number));
            // The times move by 0.4 of a refresh, as after a new mode: the old line ends, and a new one comes later.
            auto moved = measured(reported, count, real_time);
            const double end = 5000 + count / real;
            for (int i = 0; i < int(3 * real); ++i) moved.add((end + (i + .4) / real) * 1e9, 1e9 / reported);
            require(!(moved.now().period > 0), name + "an old line after a jump");
            for (int i = int(3 * real); i < int(20 * real); ++i) moved.add((end + (i + .4) / real) * 1e9, 1e9 / reported);
            require(moved.now().period > 0, name + "no new line after a jump");
            // Too many are missing, as at half the rate.
            const auto half = measured(reported, count, [&, r = real](int i) { return 5000 + 2 * i / r; }).now();
            require(!(half.period > 0), name + "a line at half the rate");
            // Times that are not even give no line: a random length, and a rate that moves.
            double t = 5000;
            require(!(measured(reported, count, [&, r = real](int) { return t += (.6 + roll(.8)) / r; }).now().period > 0), name + "a line through random times");
            t = 5000;
            require(!(measured(reported, count, [&, r = real](int i) { return t += (1 + .012 * std::sin(3 * i / r)) / r; }).now().period > 0), name + "a line through a variable rate");
        }

        // Old times, and times of a display with another rate, are not used.
        const Clock::time_point then(std::chrono::seconds(5000));
        const Refreshes good{then, 7, 1e9 / 239.8929};
        for (const auto &[hz, later, use] : {std::tuple(240u, 1.9, true), {240u, 2.1, false}, {144u, .1, false}, {0u, .1, false}})
            require(RefreshWatch::usable(good, hz, then + std::chrono::nanoseconds((long long)(later * 1e9))) == use, "old or wrong times are used");
        require(!RefreshWatch::usable({}, 240, then), "no times are used");

        // The places between two refreshes. Logs of real play at 239.893 Hz gave .35 (Radeon RX 9070 XT). The model does not show that a
        // larger value is worse there, so a new value needs new logs.
        for (const auto &[real, ticks, lead] : {std::tuple(239.8929, 1u, .35), {239.8929, 4u, .9}, {143.856, 1u, .9}, {143.856, 2u, .9}, {59.9504, 1u, .5}, {119.877, 1u, .5}, {119.877, 2u, .9}})
            require(Refreshes::best(1e9 / real, ticks) == lead, std::to_string(real) + " Hz: another place between two refreshes");

        // The clock. Each picture is due at the same place between two refreshes, not before the time Start and not earlier than
        // without a measurement. The refreshes follow one after another, the game's time does not move, and the shift changes once
        // in each beat. At a lower frame rate no picture is left out, and none stays longer than one refresh too long.
        for (const auto [real, hz] : {Display{239.8929, 240}, {59.9504, 60}, {74.973, 75}, {143.856, 144}, {119.877, 120}, {164.958, 165}, {359.96, 360}})
        for (unsigned ticks : {1u, 2u, 3u, 4u, 6u}) {
            const std::string name = std::to_string(real) + " Hz, every " + std::to_string(ticks) + ": ";
            if (2 * hz < 60 * ticks) continue;
            DisplayClock clock, plain;
            const double period = 1e9 / real;
            int64_t last = 0;
            int jumps = 0;
            for (int i = 0; i < 30 * 60; ++i) {
                const Clock::time_point latched(std::chrono::nanoseconds(1'000'000'000LL * (2 * i + 60) / 60));
                const double now = double(latched.time_since_epoch().count());
                Refreshes r;
                r.index = int64_t(now / period);
                r.at = Clock::time_point(std::chrono::nanoseconds((long long)(double(r.index) * period + (roll(.2) - .1) * 1e6)));
                r.period = period, r.lead = Refreshes::best(period, ticks);
                clock.display(r);
                const auto a = clock.latch(uint32_t(1 + 2 * i), unsigned(hz), 876, 648, latched, nullptr, ticks);
                const auto b = plain.latch(uint32_t(1 + 2 * i), unsigned(hz), 876, 648, latched, nullptr, ticks);
                require(a.start == b.start && a.span == b.span && !a.hold == !b.hold, name + "the time of the game moved");
                require(a.first == b.first || (ticks == 1 && a.first == b.first + a.step), name + "a picture is left out");
                if (a.hold) continue;
                const double shift = double(a.shift.count()) / period;
                require(shift > -.12 && shift < 2.2, name + "shift " + std::to_string(shift));
                const double from = (double(a.due(a.first).time_since_epoch().count()) - now) / 1e6;
                require(from > std::min(4.2, 1.5 * period / 1e6) - .15 * period / 1e6, name + "the first picture is due after " + std::to_string(from) + " ms");
                for (unsigned tick = a.first; tick <= a.span; tick += a.step) {
                    const double where = double(a.due(tick).time_since_epoch().count()) / period + r.lead;
                    require(std::abs(where - std::round(where)) < .12, name + "a picture is not at a refresh");
                    const auto refresh = int64_t(std::llround(where));
                    require(!last || refresh > last, name + "two pictures for one refresh");
                    jumps += last && refresh != last + int64_t(ticks);
                    require(!last || ticks == 1 || refresh <= last + int64_t(ticks) + 1, name + "a picture stays too long");
                    last = refresh;
                }
            }
            const double beats = 60 * std::abs(double(hz) - real);
            require(jumps <= int(beats) + 3, name + std::to_string(jumps) + " jumps");
        }
        // A display with a variable rate shows each picture when it comes, but never faster than its highest rate. The line can
        // start and fail a few times and then stays away.
        for (const auto [real, hz] : {Display{143.856, 143}, {164.958, 164}, {144, 144}, {239.8929, 240}}) for (unsigned ticks : {1u, 2u}) {
            DisplayClock clock;
            RefreshLine line;
            double shown = 0;
            int starts = 0;
            bool on = false;
            for (int i = 0; i < 30 * 300; ++i) {
                const Clock::time_point latched(std::chrono::nanoseconds(1'000'000'000LL * (2 * i + 60) / 60));
                auto r = line.now();
                starts += r.period > 0 && !on;
                on = r.period > 0;
                clock.display(r);
                const auto a = clock.latch(uint32_t(1 + 2 * i), unsigned(hz), 876, 648, latched, nullptr, ticks);
                if (!a.hold) for (unsigned tick = a.first; tick <= a.span; tick += a.step) {
                    shown = std::max(double(a.due(tick).time_since_epoch().count()) + roll(.1) * 1e6, shown + 1e9 / real);
                    line.add(shown + roll(.1) * 1e6, 1e9 / hz);
                }
            }
            require(starts <= 5, std::to_string(real) + " Hz, variable: the line started " + std::to_string(starts) + " times");
        }
        // Gaps of 1 to 3 fields: a refresh gets two pictures only if its interval has no other one, and a later interval leaves
        // one out, so the pictures never wait longer and longer. The measurement stops and starts again in between.
        for (const double real : {59.9504, 74.973, 89.95}) {
            const auto hz = unsigned(std::lround(real));
            DisplayClock clock;
            const double period = 1e9 / real;
            double busy = 0, most = 0; // the last refresh with a picture, and the longest wait, in refreshes
            uint32_t field = 1;
            for (int i = 0; i < 30 * 300; ++i) {
                const Clock::time_point latched(std::chrono::nanoseconds(1'000'000'000LL * (field + 60) / 60));
                const double now = double(latched.time_since_epoch().count());
                Refreshes r;
                r.index = int64_t(now / period), r.at = Clock::time_point(std::chrono::nanoseconds((long long)(double(r.index) * period)));
                r.period = i % 3000 > 2900 ? 0 : period;
                clock.display(r);
                const auto a = clock.latch(field, hz, 876, 648, latched);
                field += i % 1000 < 500 ? 2 : 1 + dice() % 3;
                if (a.hold) continue;
                for (unsigned tick = a.first; tick <= a.span; tick += a.step) {
                    const double due = double(a.due(tick).time_since_epoch().count()) / period;
                    busy = std::max(std::ceil(due), busy + 1);
                    if (i % 1000 > 100 && i % 1000 < 500 && i % 3000 < 2900 && i > 200) most = std::max(most, busy - due);
                }
            }
            require(most < 1.7, std::to_string(real) + " Hz, mixed gaps: a wait of " + std::to_string(most) + " refreshes");
        }
        // Some latches come late, and the next one is in time again. Then the display gets as many pictures as with whole Hz.
        const auto count = [&](double real, unsigned hz, double late, bool measured) {
            DisplayClock clock;
            SlowScene slow;
            const double period = 1e9 / real, begin = 661e9 / 60;
            const auto ns = [](Clock::time_point t) { return double(t.time_since_epoch().count()); };
            const auto at = [](double t) { return Clock::time_point(std::chrono::nanoseconds((long long)t)); };
            double now = 0, last = 0, line = 0; // the last picture and the one before it. The display has three images.
            int pictures = 0;
            const auto show = [&](double t) {
                line = std::exchange(last, std::max((std::floor(t / period - .4) + 1.4) * period, last + period));
                pictures += last > begin && last < begin + 15e9;
            };
            for (int i = 0; i < 900; ++i) {
                const uint32_t field = uint32_t(3 + 2 * i);
                const double latched = (60 + field) * 1e9 / 60 + (i >= 300 && i % 15 == 0 ? late * 1e6 : 0);
                now = std::max(now, latched);
                Refreshes r;
                r.period = measured ? period : 0, r.index = int64_t(latched / period - .4);
                r.at = at((double(r.index) + .4) * period), r.lead = Refreshes::best(period, 1);
                clock.display(r);
                SampleRun run;
                const auto paced = pace(clock, field, hz, 0, 8, 8, at(latched), nullptr, 7, false, [&] { return at(now); },
                    [](unsigned, unsigned) -> const char * { return nullptr; }, [](unsigned, unsigned, unsigned) {},
                    [&](const Presentation &p, unsigned) -> const char * {
                        const bool earlier = std::exchange(run.shown, false);
                        now += 1.2e6;
                        if (run.accept(p, false, at(now))) {
                            now = std::max({now, ns(p.due) + 3e5, line});
                            if ((run.shown = run.accept(p, false, at(now)))) show(now);
                        }
                        slow.took(run, earlier, false);
                        return nullptr;
                    }, nullptr, &slow);
                const auto &interval = paced.interval;
                if (interval.hold || !run.skipEndpoint(paced.tick, interval.span))
                    show(std::max({now, ns(interval.due(interval.span)) + 3e5, line}));
            }
            return pictures;
        };
        for (const auto [real, hz] : {Display{239.8929, 240}, {143.856, 144}, {119.877, 120}, {59.9504, 60}}) for (double late : {0., 5., 10., 20., 30.}) {
            const int whole = count(real, unsigned(hz), late, false), exact = count(real, unsigned(hz), late, true);
            printf("%.3f Hz, each 15th latch %.0f ms late: %d pictures with whole Hz, %d measured\n", real, late, whole, exact);
            require(exact > whole * .985, std::to_string(real) + " Hz: fewer pictures after a late latch");
        }
        // Without a measurement nothing changes.
        DisplayClock clock;
        clock.display({});
        clock.latch(1, 240, 876, 648, Clock::time_point{});
        require(!clock.latch(3, 240, 876, 648, Clock::time_point(std::chrono::nanoseconds(33'333'333))).shift.count(), "a shift without a measurement");
        printf("refreshes passed\n");
    }
}
