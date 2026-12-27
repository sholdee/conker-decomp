// The paced in-between pictures of one latch (ADR 0023): the wiring of inproc.cpp's interpolation, apart
// from the renderer, so that the GPU-free probe tests it (test/pace_cases.h).
#pragma once

#include "rt64_conker_clock.h"
#include "rt64_conker_late.h"
#include "../../front/frame_rate.h"

#include <algorithm>
#include <cstdint>
#include <string>

namespace RT64::Conker {
    struct Paced {
        Interval interval;
        unsigned tick = 0;           // the first tick that was not shown
        const char *cut = nullptr;   // the reason of a hold, or nothing
    };

    // Latch a changed picture on the display clock at every k-th refresh of the frame rate setting (rate 0 for
    // every refresh), then show its in-between pictures. The renderer does the work:
    //   prepare(tick, span) -> cut or nullptr, once for each latch that does not cut, before the first picture
    //   schedule(first, span, step), for the sample workers, if a tick lies inside the span
    //   submit(presentation, tick) -> cut or nullptr, for each in-between picture
    // time() is the clock of the renderer. A tick that expired moves on by the step.
    // slow: nullptr shows no late picture.
    // The frame rate that the menu chose (0 for every refresh), or -1 to keep the current one. A
    // comparison run and play without interpolation keep theirs. After a change the caller resets its display
    // clock, so the next latch cuts and uses the new step.
    // every: a modern control is on, so play keeps every refresh, whatever the rows of the menu have.
    inline int menuRate(bool compare, bool interpolation, int current, bool match, int frameRate, bool every = false) {
        if (compare || !interpolation || every) return -1;
        const int chosen = match ? 0 : frameRate;
        return chosen == current ? -1 : chosen;
    }

    // The late look: the caller says how long a picture needs before it shows (needs), and pace says when the
    // interval starts and how long it is. on: the last picture of the interval is a scratch picture too.
    struct LateSpan {
        bool on = false;
        const Clock::duration *needs = nullptr;
        Clock::time_point start{};
        Clock::duration length{};
    };

    // A slow scene. If a picture needs longer than the time from one refresh to the next, each picture of the interval is
    // ready just after its own time. Without this, all of them were thrown away after the work was done, so the display fell
    // to the game's own rate. After one late picture, the next ones of the interval show until the interval ends, also if they
    // are late. If two came late, the scene is slow, and the next interval shows a late one from its first picture on.
    // A single late picture is still thrown away: the next one is usually ready before the next refresh, and the display would
    // hold it back, with all pictures after it.
    //
    // The display shows one picture for each refresh, and the others wait in line. A picture that missed its refresh takes
    // the next one. If all later ones showed too, each could come one refresh later without end. So with a picture for each
    // refresh:
    // - A late picture that shows takes the place of the next one.
    // - Until the scene is slow, a late picture must be ready one refresh before the interval ends. Then the last refresh stays
    //   free for the game's own picture.
    struct SlowScene {
        unsigned late = 0, before = 0; // the late pictures of this interval and of the one before it
        bool passed = false;           // the last picture showed late

        bool shows() const { return late || before >= 2; }
        void next(bool cut) {
            before = cut ? 0 : late;
            late = 0;
        }
        // After each picture. earlier: one before it in the interval was in its own time. end: it is the last one of the late
        // look. True: this one showed in its own time. Only such a picture stands for the game's one (skipEndpoint).
        bool took(SampleRun &run, bool earlier, bool end) {
            late += run.late;
            passed = run.shown && run.late;
            const bool inTime = run.shown && !run.late;
            run.shown = inTime || (earlier && !end);
            return inTime;
        }
    };

    template <class Time, class Prepare, class Schedule, class Submit>
    Paced pace(DisplayClock &clock, uint32_t index, unsigned hz, unsigned rate, int width, int height,
               Clock::time_point latched, const char *cut, uint32_t task, bool trace, Time &&time,
               Prepare &&prepare, Schedule &&schedule, Submit &&submit, LateSpan *late = nullptr, SlowScene *slow = nullptr) {
        Paced result;
        result.interval = clock.latch(index, hz, width, height, latched, cut, refreshStep(hz, rate));
        const Interval &interval = result.interval;
        if (slow) slow->next(interval.hold);
        if ((result.cut = interval.hold)) return result;
        if (late) late->start = interval.start, late->length = interval.due(interval.span) - interval.start;
        unsigned tick = interval.next(interval.first, time());
        // The last picture of the late look needs the pair too, also when a stall left no other picture.
        const unsigned paired = late && late->on ? std::min(tick, interval.span - 1) : tick;
        if ((result.cut = prepare(paired, interval.span))) return result;
        if (tick < interval.span) schedule(interval.next(tick, time()), interval.span, interval.step);
        // The late look calculates a picture just before it shows, so it skips a tick that it cannot reach.
        const auto ready = [&] { return time() + (late && late->needs ? *late->needs : Clock::duration{}); };
        // At a lower frame rate, the line of the display gets free refreshes anyway.
        const bool line = slow && interval.step == 60;
        while ((tick = interval.next(tick, ready())) < interval.span) {
            const auto own = interval.due(std::min(tick + interval.step, interval.span));
            const auto end = std::max(own, interval.due(interval.span - (line && slow->before < 2 ? interval.step : 0)));
            const bool longer = slow && slow->shows();
            const Presentation p{interval.due(tick), longer ? end : own, task, float(tick) / interval.span, true, false, trace, false,
                                 longer ? uint32_t(std::chrono::nanoseconds(end - own).count()) : 0};
            if ((result.cut = submit(p, tick))) break;
            tick += interval.step;
            if (line && slow->passed) tick += interval.step; // the last picture of an interval never shows late
        }
        if (late && late->on && !result.cut && tick == interval.span)
            result.cut = submit({interval.due(tick), interval.due(tick) + std::chrono::seconds(1), task, LateEnd, true, false, trace}, tick);
        result.tick = tick;
        return result;
    }

    // The play log's line for the refresh step that a latch used, also on a cut: k is step / 60 (port/rt64/README.md).
    inline std::string frameRateLine(const Paced &paced) {
        const unsigned hz = paced.interval.hz, ticks = paced.interval.step / 60;
        return "RT64 frame rate: " + std::to_string(hz ? shownFrameRate(hz, ticks) : 0) + " fps. " +
               refreshText(hz, ticks);
    }
}
