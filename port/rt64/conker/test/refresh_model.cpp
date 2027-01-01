// How even is the motion if the display does not run at a whole number of Hz? The port's own clock and pacing
// (rt64_conker_clock.h, rt64_conker_pace.h) play against a display with its true rate (SlowPlay in pace_cases.h), first with
// the whole number of Hz alone, as on a system without a measurement, then with measured refreshes. refresh_model.sh runs it.
// It needs no graphics card. It is a model: it has no compositor and no driver.
#include "pace_cases.h"

#include <cstdlib>
#include <random>

using namespace RT64::Conker;

namespace {
    constexpr double Seconds = 600;

    struct Result {
        int uneven = 0;     // changes on the display that do not fit the motion in the picture
        double delay = 0;   // ms, the longest wait of a picture for its refresh
        int longest = 0;    // refreshes, the longest time of one picture on the display
    };

    double seconds(Clock::duration d) { return std::chrono::duration<double>(d).count(); }

    // Once a second the port takes the time of the last refresh. The measured period is up to 5 parts in a million off.
    void tellTimes(SlowPlay &p, double real, double phase, double noise, double lead) {
        p.tell = [=, dice = std::mt19937(5), second = int64_t(-1)](DisplayClock &clock, Clock::time_point now) mutable {
            const double t = seconds(now.time_since_epoch());
            if (int64_t(t) == second) return;
            second = int64_t(t);
            const double index = std::floor(t * real - phase);
            const double at = (index + phase) / real + std::uniform_real_distribution<double>(-noise, noise)(dice) * 1e-3;
            clock.display({Clock::time_point(std::chrono::nanoseconds((long long)(at * 1e9))), int64_t(index), 1e9 / real * (1 + (int(second % 3) - 1) * 5e-6), lead});
        };
    }

    // The play on Windows at 239.893 Hz, which Windows reports as 240, in a scene at the gargoyle bridge. Logs of real play
    // (Radeon RX 9070 XT) gave these values, in two ways that fit about as well. The driver gives an image back 1.15 ms after a
    // refresh, and there are two images.
    struct Scene { SlowPlay::Cost first, each; double deadline; };
    constexpr Scene Scenes[] = {{{1, .5}, {.8, 3}, 2}, {{3, .5}, {.8, 1.2}, 2}, {{4, .5}, {.05, .6}, 2.4}};
    struct Count { double mean = 0, slow = 0; }; // pictures a second, and the part of the seconds with more than 3 missing

    Count bridge(const Scene &scene, double real, bool times, double lead, double oversleep) {
        const double phase = .4;
        constexpr int Length = 30;
        SlowPlay p{2, phase};
        p.real = real, p.oversleep = oversleep, p.deadline = scene.deadline, p.release = 1.15;
        if (times) tellTimes(p, real, phase, .2, lead);
        SlowScene slow;
        unsigned dice = 1;
        p.play(unsigned(std::lround(real)), 0, 30 * Length, [&](int, int k) {
            dice = dice * 1664525u + 1013904223u;
            const double v = 1 + .15 * (dice >> 8) / 0x1p24;
            const auto &c = k ? scene.each : scene.first;
            return SlowPlay::Cost{c.walk * v, c.card * v};
        }, &slow);
        std::vector<int> shown(Length);
        for (const auto &x : p.display) if (const auto s = size_t(seconds(x.at.time_since_epoch()) - 1); s < shown.size()) shown[s]++;
        Count r;
        for (int i = 3; i < Length - 1; ++i) r.mean += shown[i] / (Length - 4.), r.slow += (shown[i] < real - 3.9) / (Length - 4.);
        return r;
    }

    // What a driver does: ms before a refresh when a picture must be there, and ms after it when an image comes back.
    struct Driver { double deadline = 0, release = 0; };

    // noise: ms, the error of each measured refresh time, up or down.
    Result measure(bool times, double real, unsigned hz, unsigned rate, unsigned images, double phase, double oversleep, double noise, Driver driver = {}) {
        SlowPlay p{images, phase};
        p.real = real, p.oversleep = oversleep, p.deadline = driver.deadline, p.release = driver.release;
        if (times) tellTimes(p, real, phase, noise, Refreshes::best(1e9 / real, refreshStep(hz, rate)));
        SlowScene slow;
        p.play(hz, rate, int(Seconds * 30), [](int i, int k) {
            const double v = 1 + .1 * ((i * 7919u + k * 104729u) % 97 / 97.);
            return SlowPlay::Cost{.3 * v, 1 * v};
        }, &slow);
        Result r;
        const double refresh = 1 / real;
        const double step = refreshStep(hz, rate);
        for (size_t i = 1; i < p.display.size(); ++i) {
            const auto &a = p.display[i - 1], &b = p.display[i];
            if (seconds(b.at.time_since_epoch()) < 3) continue; // the start
            const double held = seconds(b.at - a.at);
            // The motion does not fit the time, or the display shows one picture longer than the frame rate setting wants.
            r.longest = std::max(r.longest, int(std::lround(held / refresh)));
            r.uneven += std::abs(seconds(b.moment - a.moment) - held) > .5 * refresh || held > (step + .5) * refresh;
        }
        r.delay = p.delay(60);
        return r;
    }
}

int main() {
    bool ok = true;
    printf("%-10s %8s %5s %5s %8s %8s %8s %9s\n", "clock", "true Hz", "rate", "beats", "fewest", "median", "most", "delay ms");
    for (bool times : {false, true}) for (double hz : {59.9504, 60.0, 74.973, 119.877, 143.856, 144.0, 164.958, 239.8929}) for (unsigned rate : {0u, 60u}) {
        const unsigned whole = unsigned(std::lround(hz));
        if (rate && refreshStep(whole, rate) == 1) continue; // the same as every refresh
        std::vector<int> all;
        double delay = 0;
        for (int phase = 0; phase < 8; ++phase) for (unsigned images : {2u, 3u}) for (double oversleep : {0., .1, 1.}) {
            const auto r = measure(times, hz, whole, rate, images, phase / 8. + .01, oversleep, .2);
            all.push_back(r.uneven), delay = std::max(delay, r.delay);
        }
        std::sort(all.begin(), all.end());
        const double beats = Seconds * std::abs(hz - whole);
        printf("%-10s %8.3f %5u %5.0f %8d %8d %8d %9.1f\n", times ? "measured" : "whole Hz", hz, rate, beats, all.front(), all[all.size() / 2], all.back(), delay);
        // One moment for each beat, which is up to two changes on the display.
        if (times && all.back() > 2 * beats + 2) ok = false, puts("more than the beats");
    }
    puts("the bridge on Windows: pictures a second and the part of the slow seconds, with whole Hz and measured");
    for (const auto &scene : Scenes) for (double hz : {59.95, 99.9, 119.877, 143.856, 164.958, 239.8929}) for (double oversleep : {.3, 1.}) {
        const Count before = bridge(scene, hz, false, 0, oversleep), now = bridge(scene, hz, true, Refreshes::best(1e9 / hz, 1), oversleep);
        printf("%8.3f Hz, the wait ends up to %.1f ms late: %6.1f %.2f  %6.1f %.2f\n", hz, oversleep, before.mean, before.slow, now.mean, now.slow);
        if (now.slow > .05 || now.mean < hz - 1) ok = false, puts("  too many are missing");
        // The log of 1.1.4 has 237 pictures a second and 0.17.
        if (hz > 200 && (before.mean > 239 || before.slow < .1)) ok = false, puts("  the model does not show the fault");
    }
    puts("60 pictures a second with other drivers: uneven moments in 10 minutes and the longest time of one picture in refreshes, whole Hz and measured");
    for (double hz : {119.877, 143.856, 164.958, 239.8929, 240., 359.96}) for (const auto driver : {Driver{1, 1.15}, {2.2, 1.15}, {1, 2.7}, {0, 0}}) {
        const unsigned whole = unsigned(std::lround(hz));
        Result before, now;
        for (double phase : {.1, .6}) for (bool times : {false, true}) {
            const auto r = measure(times, hz, whole, 60, 3, phase, 1, .2, driver);
            auto &most = times ? now : before;
            most.uneven = std::max(most.uneven, r.uneven), most.longest = std::max(most.longest, r.longest);
        }
        printf("%8.3f Hz, %.1f ms before and %.2f ms after a refresh: %5d %2d  %5d %2d\n", hz, driver.deadline, driver.release, before.uneven, before.longest, now.uneven, now.longest);
        // At 360 Hz, 0.9 refreshes are only 2.5 ms. This is too near to a driver that needs a picture 2.2 ms before the refresh.
        if (hz > 300 && driver.deadline > 2) continue;
        if (now.uneven > 2 * Seconds * std::abs(hz - whole) + 2 || now.longest > int(refreshStep(whole, 60)) + 1) ok = false, puts("  uneven");
    }
    puts("a slow card: pictures a second with whole Hz and measured, the worst place of the refreshes");
    for (double hz : {59.9504, 60., 119.877, 120.}) for (double first : {hz > 100 ? 12. : 24., hz > 100 ? 14. : 26.}) {
        double least[2] = {1e9, 1e9};
        for (double phase : {0., .2, .4, .6, .8}) for (bool times : {false, true}) {
            SlowPlay p{3, phase};
            p.real = hz, p.oversleep = .5, p.deadline = 1, p.release = 1.15;
            if (times) tellTimes(p, hz, phase, .2, Refreshes::best(1e9 / hz, 1));
            SlowScene slow;
            p.play(unsigned(std::lround(hz)), 0, 30 * 30, [&](int, int k) { return k ? SlowPlay::Cost{.5, hz > 100 ? 2.5 : 4.5} : SlowPlay::Cost{3, first - 3}; }, &slow);
            least[times] = std::min(least[times], p.display.size() / 30.);
        }
        printf("%8.3f Hz, the first picture needs %.0f ms: %6.1f  %6.1f\n", hz, first, least[0], least[1]);
        if (least[1] < least[0] - 1) ok = false, puts("  fewer than with whole Hz");
    }
    puts(ok ? "refresh model passed" : "refresh model FAILED");
    return !ok;
}
