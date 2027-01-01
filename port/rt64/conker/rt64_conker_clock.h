#pragma once

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <numeric>
#include <string_view>

namespace RT64::Conker {
    using Clock = std::chrono::steady_clock;

    // A part of the pacing that is on. NAME=0 in the environment turns it off, for tests (port/rt64/README.md).
    inline bool switchOn(const char *name) {
        const char *value = std::getenv(name);
        return !value || std::string_view(value) != "0";
    }

    // The unit is 1 / (60 * Hz) seconds. One US field is Hz units,
    // one display tick is 60. Never round the game rate to an integer.
    // A frame rate setting shows every k-th display tick: step is 60 * k
    // (ADR 0023). Without one, step is 60.
    struct Interval {
        Clock::time_point start{};
        unsigned hz = 0, span = 0, first = 0;
        const char *hold = nullptr;
        unsigned step = 60;
        std::chrono::nanoseconds shift{}; // moves the pictures onto the refreshes of the display (Refreshes)

        Clock::time_point due(unsigned tick) const {
            return start + shift + std::chrono::nanoseconds(1'000'000'000LL * tick / (60 * hz));
        }

        // An expired tick never postpones another tick or the endpoint.
        unsigned next(unsigned tick, Clock::time_point now) const {
            while (tick < span && (now >= due(span) || now >= due(tick + step))) tick += step;
            return tick;
        }
    };

    // The measured refreshes of the display: number index was at the time at, and each one comes period ns after the one before
    // it. Windows says 240 Hz for a display that runs at 239.893 Hz. With 240, the pictures move against the refreshes, and
    // about every 9 s they meet. Then a burst of pictures is lost, because a small delay decides which refresh each one gets.
    // So each picture is due at the same place between two refreshes. Only the moment when it shows moves, by a range that is
    // one refresh wide. The time of the game and of the sound stays exact, so once in each 9 s one refresh has no new picture.
    struct Refreshes {
        Clock::time_point at{};
        int64_t index = 0;
        double period = 0;  // 0: not known. Then the clock counts with the whole number of Hz alone.
        double lead = .5;   // a picture is due so many refreshes before the one that shows it

        // The first picture after a latch needs this long. If it is due earlier, it comes late, and all others of the interval
        // after it. Measured at 240 Hz: with 2 to 4 ms, one or two of eight pictures were lost for half of the time.
        static constexpr double Start = 4.2e6;
        // A Windows driver gave each image back 1.15 ms after a refresh (measured at 240 Hz). If a picture expires near this
        // moment, a small delay loses it. At up to 217 Hz a picture is due just after a refresh, well before this moment.
        // Above this rate that is too near, and it is due well after it. With a lower frame rate setting (ticks: refreshes for each
        // picture) no picture expires there, so it gets the most time before its refresh. At 60, 120 and 180 Hz each interval has
        // the same pictures, so the first one has a whole refresh of time. There the middle is enough, and pictures show earlier.
        static double best(double period, unsigned ticks) {
            if (ticks > 1) return .9;
            if (period < 4.6e6) return .35;
            return std::lround(1e9 / period) % 60 ? .9 : .5;
        }

        double due(int64_t i) const { return double(at.time_since_epoch().count()) + (double(i - index) - lead) * period; }
    };

    class DisplayClock {
        // A previous endpoint at most this much after the start that its latch gives keeps the intervals back to
        // back. More than this is lateness, which the clock drops.
        static constexpr std::chrono::nanoseconds jitter{2'000'000};
        Clock::time_point end{};
        uint32_t field = 0, endField = 0;
        unsigned rate = 0, phase = 0;
        int width = 0, height = 0;
        bool valid = false;
        Refreshes refreshes{};
        int64_t next = 0;    // the refresh of the next picture
        bool placed = false; // next is known
        int64_t owed = 0;    // so many pictures must still be left out

        // The range of the shift is one refresh wide. It changes only when it is outside by slack, or an error of the measured time
        // could change it again and again. Beyond this slack no picture is due earlier than without a measurement, because a slow
        // card needs that time: a display of exactly 60 Hz would keep a place that is too early for the whole session. And the
        // first picture of each interval keeps the time Start.
        void place(Interval &interval) {
            constexpr double slack = .1;
            const double least = std::gcd(2 * interval.hz, interval.step) / 60.; // the earliest first picture, in refreshes after the start
            const double low = std::clamp(Refreshes::Start / refreshes.period - least, 0., 1.);
            const double first = double(interval.due(interval.first).time_since_epoch().count());
            const auto shift = [&] { return refreshes.due(next) - first; };
            const double away = shift() / refreshes.period - low; // 0 to 1: inside
            if (!placed || away < -slack || away > 1 + slack) {
                const auto slip = int64_t(std::floor(away));
                next -= slip;
                // The drift passes the limit only by a little. Farther away, a game's picture came late or in time again. Then
                // the intervals overlap, and pace() leaves out what expired.
                if (placed && slip == 1 && away < 1 + 2 * slack) owed++;
            }
            placed = true;
            // At a lower frame rate the line of the display gets free refreshes anyway. There a picture that is left out would only
            // leave the one before it on the display for twice the time.
            if (interval.step > 60) owed = 0;
            interval.shift = std::chrono::nanoseconds((long long)shift());
            // The display is slower than the pictures. The first one would get the refresh of the one before it. Then it and all
            // later ones would wait in the line of the display. So it is left out, or one of the next interval if this one has no other.
            if (owed && interval.first + interval.step <= interval.span) {
                interval.first += interval.step, next += interval.step / 60;
                owed--;
            }
            // The pictures at every k-th refresh up to the end, which can be the game's own one, belong to this interval.
            if (interval.span >= interval.first) next += int64_t((interval.span - interval.first) / interval.step + 1) * (interval.step / 60);
        }

    public:
        void reset() { valid = false; }
        // What is known of the display from now on. Call it before latch.
        void display(const Refreshes &measured) {
            // At the start, pictures of the time before can still wait in the line of the display. Two free refreshes empty it.
            if (!(measured.period > 0)) placed = false, owed = 0;
            else if (!(refreshes.period > 0)) placed = false, owed = 2;
            refreshes = measured;
        }

        // Call only on a changed latch. A repeat is part of the gap. ticks
        // is k, the display ticks from one shown picture to the next. The
        // caller derives it from the display rate, so it changes only with
        // a display change, which cuts.
        Interval latch(uint32_t index, unsigned hz, int w, int h, Clock::time_point now,
                       const char *cut = nullptr, unsigned ticks = 1) {
            const unsigned step = 60 * (ticks ? ticks : 1);
            const uint32_t gap = index - field;
            if (!cut) {
                if (!valid) cut = "first picture";
                else if (!gap || gap > 6) cut = "field gap";
                else if (w != width || h != height) cut = "resize";
                else if (hz != rate) cut = "display change";
                else if (!hz || hz > 1000 || hz * gap < 60) cut = "display rate";
            }
            field = index;
            rate = hz;
            width = w;
            height = h;
            valid = w > 0 && h > 0;
            if (!valid) cut = "empty drawable";
            if (cut) {
                phase = 0;
                placed = false;
                end = now;
                endField = index;
                return {now, hz, 0, 0, cut, step};
            }
            // A shorter field gap can latch before the previous endpoint: the
            // overlap, in fields, is part of the design. Such an interval
            // starts at the previous endpoint, or that many fields after its
            // latch if the endpoint is later than that by more than jitter (a
            // late previous latch). Once the previous endpoint has passed (a
            // host stall), the overlap is obsolete and the interval starts at
            // its latch. A latch that came late does not move the intervals
            // after it: without an overlap, an interval starts at its latch,
            // unless the previous endpoint lies within jitter of that time.
            // While no latch is more than jitter late, each interval
            // starts at the previous endpoint or later. When the
            // clock drops a lateness, an interval can start before
            // the previous endpoint, by up to that lateness, and
            // rarely even before the previous interval's start (a
            // short-gap latch inside an overlap whose dropped
            // lateness is longer than that interval's span). No
            // picture shows out of order: pace() waits for each
            // present and skips the in-between pictures that expired.
            // The cost is only those skipped in-between pictures.
            const uint32_t overlap = int32_t(endField - index) > 0 && end > now ? endField - index : 0;
            Clock::time_point start = now;
            if (overlap) {
                const auto designed = now + std::chrono::nanoseconds(1'000'000'000LL * overlap / 60);
                start = end <= designed + jitter ? end : designed; // the endpoint, exactly, when it is not late
            } else if (end >= now && end <= now + jitter) {
                start = end;
            }
            Interval result{start, hz, hz * gap, step - phase, nullptr, step};
            end = result.due(result.span);
            endField = index + overlap + gap;
            phase = (phase + result.span) % step;
            if (refreshes.period > 0) place(result);
            return result;
        }
    };

    // Queue metadata. Only the display thread waits for due. Expiry applies
    // to scratch pictures alone. A real picture always finishes rendering.
    struct Presentation {
        Clock::time_point due{}, expires{};
        uint32_t task = 0;
        float weight = 1;
        bool scratch = false, skip = false, trace = false;
        // The game greyed the shown frame on the CPU: RT64 greys its own picture at this present.
        bool grey = false;
        // A picture of a slow scene can show after its own time: expires lies so many nanoseconds after it.
        uint32_t after = 0;

        bool expired(Clock::time_point now) const {
            return scratch && now >= expires;
        }
    };

    // One scratch present at a time. The producer reads the result only
    // after the present thread releases its ID.
    struct SampleRun {
        bool shown = false, resized = false;
        bool late = false; // the last picture was not ready in its own time

        bool accept(const Presentation &tick, bool resize, Clock::time_point now) {
            resized |= resize;
            late = now >= tick.expires - std::chrono::nanoseconds(tick.after);
            return !resized && !tick.expired(now);
        }

        bool skipEndpoint(unsigned tick, unsigned span) const {
            return shown && !resized && tick != span;
        }
    };
}
