#pragma once

#include <chrono>
#include <cstdint>
#include <cstdlib>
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

        Clock::time_point due(unsigned tick) const {
            return start + std::chrono::nanoseconds(1'000'000'000LL * tick / (60 * hz));
        }

        // An expired tick never postpones another tick or the endpoint.
        unsigned next(unsigned tick, Clock::time_point now) const {
            while (tick < span && (now >= due(span) || now >= due(tick + step))) tick += step;
            return tick;
        }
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

    public:
        void reset() { valid = false; }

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
