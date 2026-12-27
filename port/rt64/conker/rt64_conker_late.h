// The late look. The renderer turns the camera of each picture by the mouse movement
// that the game has not seen yet. The game and a recording do not see this turn.
#pragma once
#include "../side_list.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>

namespace RT64::Conker {
    // The last picture of an interval is a scratch picture too, because RT64's own one has no late turn. Below 1, so that
    // it takes the path of the in-between pictures.
    constexpr float LateEnd = 0.9999f;

    struct LateTurn {
        double yaw = 0, pitch = 0; // degrees that the game's CameraAngle and pitch still lose and gain
        double shown[2] = {};      // mouse counts in the picture, with the turn
        float pivot[3] = {};
        bool on = false;
    };

    // The stick. The game says after each read how far it turned the view with it (goal). The pictures show this turn over the
    // time until the next read, so they never go farther than the game, and a released stick never turns back. Slack: the
    // reads do not come at exact times, and a picture must not wait for the next one.
    struct LateStick {
        using Clock = std::chrono::steady_clock;
        static constexpr std::chrono::milliseconds Slack{3};
        double base[2] = {}, goal[2] = {};
        Clock::time_point start;
        Clock::duration span{1};
        // The part before start, for a picture that shows an earlier moment.
        double oldBase[2] = {}, oldGoal[2] = {};
        Clock::time_point oldStart;
        Clock::duration oldSpan{1};

        void at(Clock::time_point when, double out[2]) const {
            const bool old = when < start;
            const auto first = old ? oldStart : start;
            const auto length = old ? oldSpan : span;
            const double part = std::clamp(double((when - first).count()) / double(length.count()), 0.0, 1.0);
            for (int i = 0; i < 2; i++) {
                const double from = old ? oldBase[i] : base[i], to = old ? oldGoal[i] : goal[i];
                out[i] = from + (to - from) * part;
            }
        }
        void set(const double turned[2], int ticks, Clock::time_point now) {
            double here[2];
            at(now, here);
            for (int i = 0; i < 2; i++) oldBase[i] = base[i], oldGoal[i] = goal[i], base[i] = here[i], goal[i] = turned[i];
            oldStart = start;
            oldSpan = span;
            start = now;
            span = std::chrono::nanoseconds(1'000'000'000ll * std::clamp(ticks, 1, 6) / 60) + Slack;
        }
    };

    // How many walks run ahead of their pictures on the worker threads. 0: the video thread calculates each picture just before
    // it shows, for the shortest way from the hand to the picture. A slow walk then costs the picture. So one more walk runs
    // ahead at once when a walk was too late, and one less only after a calm time.
    struct LateAhead {
        using Clock = std::chrono::steady_clock;
        using Duration = Clock::duration;
        static constexpr std::chrono::milliseconds Calm{2000}, Longest{8000};
        unsigned lead = 0;
        unsigned most = 4; // the number of workers
        bool fixed = false; // for tests: lead never changes
        Duration here{}, wait{}, margin{std::chrono::microseconds(500)}; // usual times: a walk on the video thread, the card
        Duration needs{};   // with lead 0, pace() skips a refresh that it cannot reach
        Duration rest{Calm}; // the calm time before one walk less
        Clock::time_point calm{}, less{}; // the start of the calm time, and the last walk less that still holds

        static void mean(Duration &usual, Duration now) {
            usual += (std::min<Duration>(now, std::chrono::milliseconds(20)) - usual) / 8;
        }

        // One picture. index: its number in the interval. The first ones come right after the game's picture, so more walks
        // ahead do not help them. start: the video thread took it, done: it was ready for the card, end: the present is over.
        // ahead: the time of its walk on a worker, or 0 if the video thread calculated it. waited: the video thread waited for
        // this worker. A picture that was ready and still too late is the card's fault, and more walks ahead do not help. True:
        // lead is new.
        bool add(unsigned index, bool shown, Clock::time_point start, Clock::time_point done, Clock::time_point due,
                 Clock::time_point end, Duration step, Duration ahead, bool waited) {
            const Duration none{};
            mean(wait, std::max(none, end - std::max(done, due)));
            if (ahead == none) mean(here, done - start);
            // A picture that came too late adds to the margin, or all others of the interval are too late by the same time.
            if (!lead) margin = shown ? margin - margin / 64 : std::min<Duration>(margin + std::chrono::milliseconds(1), std::chrono::milliseconds(4));
            needs = lead ? none : here + margin;
            if (calm == Clock::time_point{}) calm = end;
            // With one walk less, a walk as long as this one is too late.
            const Duration walk = ahead == none ? done - start : ahead;
            if (lead && walk > (lead > 1 ? step * (lead - 1) * 3 / 4 : step - std::min(wait, step))) calm = end;
            if (fixed) return false;
            if (lead < most && index > lead && !shown && (!lead || ahead == none || waited)) {
                // One walk less was too early: the next time, wait twice as long. Only once for each slow moment.
                if (less != Clock::time_point{}) rest = end - less < Duration(Calm) ? std::min<Duration>(rest * 2, Longest) : Duration(Calm);
                less = {};
                lead++;
                calm = end;
                return true;
            }
            if (lead && end - calm > rest) {
                lead--;
                if (less != Clock::time_point{}) rest = Calm; // the one before it held
                calm = less = end;
                return true;
            }
            return false;
        }
    };

    // The moment whose mouse and stick a picture shows. All pictures show the same age, or the turn would jump when a walk
    // starts earlier or later. The age grows at once with a walk that starts earlier. Then the turn stands still for this
    // time, and it never goes back. The age gets smaller by a 16th of a refresh for each picture.
    struct LateAge {
        using Clock = std::chrono::steady_clock;
        using Duration = Clock::duration;
        Duration age{};
        Clock::time_point last{}, before{}; // the moment of the last picture, and its due time

        Clock::time_point at(Clock::time_point due, Clock::time_point now, Duration step) {
            const bool fresh = due - before > std::chrono::milliseconds(200) || due < before - std::chrono::milliseconds(200);
            age = fresh ? due - now : std::max<Duration>(due - now, age - step / 16);
            before = due;
            return last = std::min(now, std::max(last, due - age));
        }
    };

    // The counts of the mouse at a moment of the last 100 ms or more.
    struct LateMouse {
        using Clock = std::chrono::steady_clock;
        struct Mark { Clock::time_point at; long long counts[2]; };
        std::array<Mark, 64> marks{};
        size_t used = 0;

        void put(Clock::time_point at, const long long counts[2]) {
            if (used && at - marks[(used - 1) % marks.size()].at < std::chrono::milliseconds(2)) used--; // the newest one replaces it
            marks[used++ % marks.size()] = {at, {counts[0], counts[1]}};
        }
        void at(Clock::time_point when, double out[2]) const {
            for (int i = 0; i < 2; i++) out[i] = 0;
            for (size_t n = 0; n < std::min(used, marks.size() - 1); n++) {
                const Mark &a = marks[(used - 1 - n) % marks.size()];
                for (int i = 0; i < 2; i++) out[i] = double(a.counts[i]);
                if (a.at > when) continue;
                if (!n) return;
                const Mark &b = marks[(used - n) % marks.size()];
                const double part = double((when - a.at).count()) / double((b.at - a.at).count());
                for (int i = 0; i < 2; i++) out[i] += double(b.counts[i] - a.counts[i]) * part;
                return;
            }
        }
    };

    // The turn of a picture at this weight between two pictures of the game. now: the counts of the mouse at the moment of the
    // picture (LateAge). stick: the degrees of the stick at that moment (LateStick). limit: no picture turns by more
    // degrees than this, both ways together.
    inline LateTurn lateTurn(const ConkerLook &from, const ConkerLook &to, float weight, const double now[2],
                             const double stick[2], double limit) {
        LateTurn turn;
        if (!to.on) return turn;
        const ConkerLook &old = from.on ? from : to;
        const auto mix = [weight](double a, double b) { return a + (b - a) * weight; };
        turn.on = true;
        // How far the hand is ahead of a look of the game, to the side and up or down: mouse and stick. The limits of that look hold the pitch,
        // and two turns about axes at a right angle are together never more than LIMIT. The picture mixes the two looks last. So while
        // the hand is still, the picture goes evenly from the one place to the other and never back.
        const auto ahead = [&](const ConkerLook &look) {
            const auto rest = [&](int i) { return (now[i] - double(look.total[i])) * look.degrees[i] + stick[i] - look.stick[i]; };
            const double pitch = std::clamp(look.pitch - rest(1), double(std::min(look.low, look.pitch)), double(std::max(look.high, look.pitch)));
            std::array<double, 2> way = {rest(0), pitch - look.pitch};
            if (const double size = std::hypot(way[0], way[1]); size > limit) way[0] *= limit / size, way[1] *= limit / size;
            return way;
        };
        const auto first = ahead(old), last = ahead(to);
        for (int i = 0; i < 3; i++) turn.pivot[i] = float(mix(old.pivot[i], to.pivot[i]));
        turn.yaw = mix(first[0], last[0]);
        turn.pitch = mix(first[1], last[1]);
        for (int i = 0; i < 2; i++) turn.shown[i] = now[i];
        return turn;
    }

    // Turns a view (row vectors, y up, the eye looks along -z) about the pivot. A view without a place (the sky) only turns.
    // The game has eye = pivot + arm * (sin a cos p, sin p, cos a cos p), and yaw makes a smaller.
    template<class View>
    void turnView(View &view, const LateTurn &turn) {
        constexpr double Degrees = 3.14159265358979323846 / 180;
        const double cy = std::cos(turn.yaw * Degrees), sy = std::sin(turn.yaw * Degrees);
        const double cp = std::cos(turn.pitch * Degrees), sp = std::sin(turn.pitch * Degrees);
        double m[4][3], out[4][3];
        for (int i = 0; i < 4; i++) for (int j = 0; j < 3; j++) m[i][j] = double(float(view[i][j]));
        const bool place = m[3][0] != 0 || m[3][1] != 0 || m[3][2] != 0;
        double at[3] = {}; // the pivot in the space of the eye
        for (int j = 0; j < 3 && place; j++) {
            at[j] = m[3][j];
            for (int i = 0; i < 3; i++) at[j] += turn.pivot[i] * m[i][j];
        }
        for (int j = 0; j < 3; j++) { // the world turns about its y axis, before the view
            out[0][j] = cy * m[0][j] - sy * m[2][j];
            out[1][j] = m[1][j];
            out[2][j] = sy * m[0][j] + cy * m[2][j];
        }
        for (int i = 0; i < 3; i++) { // then about the x axis of the eye
            const double y = out[i][1], z = out[i][2];
            out[i][1] = cp * y - sp * z;
            out[i][2] = sp * y + cp * z;
        }
        for (int j = 0; j < 3; j++) { // the pivot stays where it is in the picture, and the eye goes round it
            out[3][j] = 0;
            if (!place) continue;
            out[3][j] = at[j];
            for (int i = 0; i < 3; i++) out[3][j] -= turn.pivot[i] * out[i][j];
        }
        for (int i = 0; i < 4; i++) for (int j = 0; j < 3; j++) view[i][j] = float(out[i][j]);
    }
}
