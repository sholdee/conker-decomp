// The late look (rt64_conker_late.h): the turn of a picture, the stick, the walks ahead and the moment that a picture shows.
#pragma once
#include "../rt64_conker_late.h"

#include <cstdint>
#include <initializer_list>
#include <string>

namespace RT64::Conker {
    inline void probeLate() {
        using namespace std::chrono_literals;
        using Clock = std::chrono::steady_clock;
        const auto check = [](bool good, const std::string &what) { if (!good) throw std::runtime_error("late look: " + what); };
        const auto same = [](double a, double b, double most = 1e-4) { return std::abs(a - b) <= most; };
        const Clock::time_point t0 = Clock::time_point{} + 100s;

        // Two pictures of the game with 100 and 300 counts, 0.05 degrees each, and the hand at 400. The picture at each
        // weight shows the hand, so the turn is what the pose at this weight does not have.
        ConkerLook from{}, to{};
        from.on = to.on = 1;
        from.total[0] = 100;
        to.total[0] = 300;
        to.degrees[0] = from.degrees[0] = to.degrees[1] = from.degrees[1] = 0.05f;
        to.low = from.low = -35;
        to.high = from.high = 65;
        const double hand[2] = {400, 0}, still[2] = {};
        for (float weight : {0.0f, 0.25f, 0.5f, LateEnd})
            check(same(lateTurn(from, to, weight, hand, still, 30).yaw, (400 - (100 + 200 * weight)) * 0.05), "the turn at a weight");
        // After a cut, each picture shows the new view, so the turn counts from there (SamplePair::turn gives the new look twice).
        for (float weight : {0.0f, 0.5f, LateEnd}) check(same(lateTurn(to, to, weight, hand, still, 30).yaw, 5), "the turn after a cut");
        const double fast[2] = {5000, 5000}, slow[2] = {-5000, -5000};
        const double side[2] = {5000, 0}, back[2] = {-5000, 0};
        check(same(lateTurn(from, to, 1, side, still, 30).yaw, 30) && same(lateTurn(from, to, 1, back, still, 30).yaw, -30), "the limit");
        to.low = from.low = -1000, to.high = from.high = 1000;
        for (const auto &hand : {fast, slow}) { // both ways together have this limit too, and the way stays
            const LateTurn turn = lateTurn(to, to, 1, hand, still, 30);
            const double yaw = (hand[0] - 300) * 0.05, pitch = -hand[1] * 0.05;
            check(same(std::hypot(turn.yaw, turn.pitch), 30) && same(turn.yaw * pitch, turn.pitch * yaw, 1e-2), "the limit of a diagonal turn");
        }
        to.low = from.low = -35, to.high = from.high = 65;
        // The pitch keeps the limits of the camera, and a view that the game holds beyond them does not jump.
        to.pitch = from.pitch = 60;
        const double up[2] = {300, -5000}, down[2] = {300, 5000};
        check(same(lateTurn(from, to, 1, up, still, 100).pitch, 5) && same(lateTurn(from, to, 1, down, still, 100).pitch, -95),
              "the pitch stays between its limits");
        to.pitch = from.pitch = 70;
        check(same(lateTurn(from, to, 1, up, still, 90).pitch, 0), "a pitch beyond the limit stays");
        to.on = 0;
        check(!lateTurn(from, to, 0.5f, hand, still, 30).on, "a picture without the look has no turn");

        // Each direction: with a turn right or up, a point in front of the eye goes left or down. The game gives the stick's turn
        // and the degrees of a count, both right and up (test_play_look.c, late), so an inverted row needs nothing here.
        for (int axis : {0, 1}) for (double way : {1.0, -1.0}) for (bool stick : {true, false}) for (float count : {0.05f, -0.05f}) {
            ConkerLook flat{};
            flat.on = 1;
            flat.degrees[0] = flat.degrees[1] = count;
            flat.low = -80;
            flat.high = 80;
            double turned[2] = {}, counts[2] = {};
            (stick ? turned : counts)[axis] = stick ? 5 * way : 5 * way / count;
            const LateTurn turn = lateTurn(flat, flat, 0.5f, counts, turned, 30);
            float now[4][4] = {{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}, {0, 0, 0, 1}}; // the eye looks along -z
            turnView(now, turn);
            check(turn.on && now[2][axis] * way > 0.08 && same(now[2][1 - axis], 0), "the direction of a turn"); // the point (0, 0, -1)
        }

        // turnView turns as the game does: the view of the new angles, about the same pivot.
        const auto view = [](double yaw, double pitch, const float *pivot, double arm, float (&m)[4][4]) {
            const double r = 3.14159265358979323846 / 180, sa = std::sin(yaw * r), ca = std::cos(yaw * r);
            const double sp = std::sin(pitch * r), cp = std::cos(pitch * r);
            const double back[3] = {sa * cp, sp, ca * cp}, right[3] = {ca, 0, -sa}, up[3] = {-sa * sp, cp, -ca * sp};
            for (int i = 0; i < 3; i++) m[i][0] = float(right[i]), m[i][1] = float(up[i]), m[i][2] = float(back[i]), m[i][3] = 0;
            for (int j = 0; j < 3; j++) {
                const double *axis = j == 0 ? right : j == 1 ? up : back;
                double at = 0;
                for (int i = 0; i < 3; i++) at -= (pivot[i] + arm * back[i]) * axis[i];
                m[3][j] = arm ? float(at) : 0;
            }
            m[3][3] = 1;
        };
        for (double arm : {0.0, 250.0}) { // without a place, as the sky, and with one
            float now[4][4], next[4][4];
            LateTurn turn;
            turn.on = true;
            turn.yaw = 12;
            turn.pitch = 9;
            const float pivot[3] = {arm ? 1200.0f : 0, arm ? 80.0f : 0, arm ? -700.0f : 0};
            std::copy_n(pivot, 3, turn.pivot);
            view(40, 20, pivot, arm, now);
            view(28, 29, pivot, arm, next);
            turnView(now, turn);
            for (int i = 0; i < 16; i++) check(same(now[i/4][i%4], next[i/4][i%4], i < 12 ? 1e-5 : 1e-2), "the turned view is the game's view");
        }

        // The limits come from both pictures of the game, so they do not jump from one interval to the next. The arm stays as
        // it is: only the game changes it.
        {
            ConkerLook a{}, b{};
            a.on = b.on = 1;
            a.degrees[1] = b.degrees[1] = -0.05f;
            a.pitch = b.pitch = 10, a.low = -20, b.low = 4, a.high = 60, b.high = 12;
            const double none[2] = {}, up[2] = {0, -2000}, over[2] = {0, 2000};
            for (float weight : {0.0f, 0.25f, 0.5f, 1.0f}) {
                check(same(10 + lateTurn(a, b, weight, up, still, 100).pitch, -20 + 24 * weight), "the lowest pitch between two pictures");
                check(same(10 + lateTurn(a, b, weight, over, still, 100).pitch, 60 - 48 * weight), "the highest pitch between two pictures");
            }
            b.pitch = a.pitch = 2, a.low = b.low = 4; // the game holds the eye lower than that
            check(same(lateTurn(a, b, 0.5f, up, still, 100).pitch, 0) && same(lateTurn(a, b, 0.5f, none, still, 100).pitch, 0),
                  "no late turn at the ground, and no turn back");
            const double both[2] = {40, -2000};
            a.degrees[0] = b.degrees[0] = 0.05f;
            check(same(lateTurn(a, b, 0.5f, both, still, 100).yaw, 2), "the turn to the side goes on at the ground");
        }

        // The camera comes to a stop with no room up and down (a wall behind the player). The late pitch goes away over the interval, as
        // the limits close. It does not go in one picture. The same where only the sensitivity changes (zoom, or a view that
        // turns only to the side).
        for (int part = 0; part < 3; part++) {
            ConkerLook a{}, b{};
            a.on = b.on = 1;
            a.degrees[0] = a.degrees[1] = b.degrees[0] = b.degrees[1] = 0.05f;
            a.pitch = b.pitch = 48, a.low = b.low = 20, a.high = b.high = 65;
            if (part == 0) b.pitch = b.low = b.high = 50;
            if (part == 1) b.degrees[1] = 0;
            if (part == 2) b.degrees[0] = b.degrees[1] = 0.01f;
            const double pending[2] = {200, 200};
            double before = lateTurn(a, a, 1, pending, still, 30).pitch, side = lateTurn(a, a, 1, pending, still, 30).yaw;
            check(same(before, -10) && same(side, 10), "the late pitch before the stop");
            for (int n = 1; n <= 8; n++) {
                const LateTurn turn = lateTurn(a, b, n / 8.0f, pending, still, 30);
                check(std::abs(turn.pitch - before) < 1.3 && turn.pitch >= before, "the late pitch goes away evenly at a stop");
                check(std::abs(turn.yaw - side) < 1.01 && (part == 2 || same(turn.yaw, 10)), "the turn to the side");
                before = turn.pitch, side = turn.yaw;
            }
            check(same(before, part == 2 ? -2 : 0), "the late pitch at the end");
        }

        // Beside a wall, a stop of the camera starts and ends between two looks: the limit up or down jumps by 41 and by 56 degrees. The
        // waiting turn of 4.2 degrees comes and goes evenly there too (two cases from a real run, with the hand up).
        for (int part = 0; part < 2; part++) {
            ConkerLook a{}, b{};
            a.on = b.on = 1;
            a.degrees[1] = b.degrees[1] = -0.05f;
            if (part == 0) a.pitch = 36.3f, a.low = 36.3f, a.high = b.high = 65, b.pitch = 32.1f, b.low = -4.9f;
            else a.pitch = 21.5f, a.low = -27.5f, a.high = 37.6f, b.pitch = 28.5f, b.low = 28.5f, b.high = 38.5f;
            const double up[2] = {0, -83.2};
            double before = lateTurn(a, a, 1, up, still, 30).pitch;
            check(same(before, part ? -4.16 : 0), "the waiting turn before");
            for (int n = 0; n <= 8; n++) {
                const double turn = lateTurn(a, b, n / 8.0f, up, still, 30).pitch;
                check(std::abs(turn - before) < 0.53, "the waiting turn comes and goes evenly where a stop starts or ends");
                before = turn;
            }
            check(same(before, part ? 0 : -4.16) && same(before, lateTurn(b, b, 0, up, still, 30).pitch), "and the next interval goes on from there");
        }

        // The game catches up with a still hand and reaches the upper limit: the picture stands at the limit for the whole interval. The turn
        // comes from the mouse (200 counts) or from a stick that is back in its middle.
        for (bool stick : {false, true}) {
            ConkerLook a{}, b{};
            a.on = b.on = 1;
            a.degrees[1] = b.degrees[1] = -0.05f;
            a.low = b.low = -35, a.high = b.high = 65, a.pitch = 55, b.pitch = 65;
            if (stick) b.stick[1] = -10; else b.total[1] = 200;
            const double counts[2] = {0, stick ? 0.0 : 200.0}, turned[2] = {0, stick ? -10.0 : 0.0};
            for (int n = 0; n <= 8; n++)
                check(same(55 + 10 * n / 8.0 + lateTurn(a, b, n / 8.0f, counts, turned, 30).pitch, 65), "no way back at a limit while the game catches up");
        }
        // The same while the hand is further to the side than the largest turn, and the game turns the other way. The largest turn must not
        // take a part of the pitch in the middle of the interval.
        {
            ConkerLook a{}, b{};
            a.on = b.on = 1;
            a.degrees[0] = b.degrees[0] = 0.05f, a.degrees[1] = b.degrees[1] = -0.05f;
            a.low = b.low = -35, a.high = b.high = 65, a.pitch = 50, b.pitch = 65, b.total[0] = -340, b.total[1] = 300;
            const double counts[2] = {500, 300};
            for (int n = 0; n <= 8; n++) {
                const LateTurn turn = lateTurn(a, b, n / 8.0f, counts, still, 30);
                check(same(50 + 15 * n / 8.0 + turn.pitch, 65), "no way back at a limit with the largest turn");
                check(same(turn.yaw, 25 + 5 * n / 8.0), "and the turn to the side goes evenly to its largest");
            }
        }

        // The property behind these cases: between any two looks, while the hand is still, the picture goes only one way, in even steps.
        uint32_t seed = 1;
        const auto pick = [&seed](double least, double most) { seed = seed * 1664525u + 1013904223u; return least + (most - least) * (seed >> 8) / 16777216.0; };
        for (int run = 0; run < 20000; run++) {
            ConkerLook looks[2]{};
            for (ConkerLook &look : looks) {
                look.on = 1;
                look.pitch = float(pick(-35, 65)), look.low = float(pick(-35, 65)), look.high = float(pick(-35, 65));
                if (run % 4 == 0) look.low = look.high = look.pitch; // no room
                for (int i = 0; i < 2; i++) look.total[i] = (long long)(pick(-300, 300)), look.stick[i] = pick(-15, 15), look.degrees[i] = float(pick(-0.1, 0.1));
            }
            const double counts[2] = {pick(-300, 300), pick(-300, 300)}, turned[2] = {pick(-15, 15), pick(-15, 15)};
            for (double most : {1000.0, 30.0}) for (int axis : {0, 1}) { // to the side, the turn itself; up and down, the pitch of the picture
                const auto shown = [&](double weight) {
                    const LateTurn turn = lateTurn(looks[0], looks[1], float(weight), counts, turned, most);
                    check(std::hypot(turn.yaw, turn.pitch) <= most + 1e-4, "never more than the largest turn");
                    return axis ? looks[0].pitch + (looks[1].pitch - looks[0].pitch) * weight + turn.pitch : turn.yaw;
                };
                const double first = shown(0), last = shown(1);
                for (double weight : {0.125, 0.25, 0.5, 0.875}) check(same(shown(weight), first + (last - first) * weight, 1e-3), "a still hand, and even steps one way");
            }
        }

        // The stick: a picture never goes farther than the game, and never back when the player lets go.
        LateStick stick;
        double turned[2] = {4, 0}, at[2], last = 0;
        stick.set(turned, 2, t0);
        for (auto t = t0; t < t0 + 33ms; t += 1ms) {
            stick.at(t, at);
            check(at[0] >= last && at[0] <= 4, "the stick moves on to the game's turn");
            last = at[0];
        }
        stick.set(turned, 2, t0 + 33ms); // the stick is at rest
        for (auto t = t0 + 33ms; t < t0 + 90ms; t += 1ms) {
            stick.at(t, at);
            check(at[0] >= last && at[0] <= 4, "a released stick does not turn back");
            last = at[0];
        }
        check(last == 4, "the stick ends at the game's turn");

        // The hand at a moment between two reads of the mouse, and before the first one.
        LateMouse mouse;
        for (long long i = 0; i < 100; i++) {
            const long long counts[2] = {10 * i, -i};
            mouse.put(t0 + i * 4ms, counts);
        }
        mouse.at(t0 + 390ms, at);
        check(same(at[0], 975) && same(at[1], -97.5), "the counts between two reads");
        mouse.at(t0 + 500ms, at);
        check(at[0] == 990, "the newest counts");

        // The moments never go back, and all pictures get the same age when the walks start at the same time before them.
        LateAge age;
        Clock::time_point before{};
        for (int i = 0; i < 40; i++) {
            // Now and then, three walks start at the same time.
            const auto due = t0 + i * 4ms, now = t0 + (i % 8 > 5 ? i / 8 * 8 + 5 : i) * 4ms - 8ms, moment = age.at(due, now, 4ms);
            check(moment >= before && moment <= now, "a moment goes back or is not here yet");
            before = moment;
        }
        for (int i = 40; i < 200; i++) before = age.at(t0 + i * 4ms, t0 + i * 4ms - 8ms, 4ms);
        check(before == t0 + 199 * 4ms - 8ms, "the age goes back to the usual one");

        // A picture that is too late adds one walk at once, up to the number of workers. Each calm time takes one away.
        LateAhead ahead;
        ahead.most = 3;
        auto t = t0;
        const auto picture = [&](bool shown, Clock::duration walk) {
            const unsigned lead = ahead.lead;
            const auto due = t + 4ms;
            const bool changed = ahead.add(5, shown, t, t + (lead ? 0ms : walk), due, due, 4ms, lead ? walk : Clock::duration{}, !shown);
            t += 4ms;
            check(changed == (lead != ahead.lead), "add tells of a new lead");
        };
        picture(true, 1ms);
        check(ahead.lead == 0, "a calm start has no walk ahead");
        for (unsigned lead : {1u, 2u, 3u, 3u}) {
            picture(false, 9ms);
            check(ahead.lead == lead, "one walk more for a late picture");
        }
        const auto calm = [&] { const auto start = t; const unsigned lead = ahead.lead; while (ahead.lead == lead && t < start + 20s) picture(true, 100us); return t - start; };
        for (unsigned lead : {2u, 1u, 0u}) {
            const auto time = calm();
            check(ahead.lead == lead && time > 1900ms && time < 2100ms, "two calm seconds for one walk less");
        }
        // The slow moments come again right after each walk less: the calm time doubles, up to 8 seconds.
        for (auto rest : {4000ms, 8000ms, 8000ms}) {
            picture(false, 100us);
            check(ahead.lead == 1, "the walk comes back");
            const auto time = calm();
            check(ahead.lead == 0 && time > rest - 100ms && time < rest + 100ms, "a longer calm time after a walk less that did not hold");
        }
        // At 60 Hz an interval has only two pictures, fewer than the walks ahead. The lead goes back there too.
        LateAhead two;
        two.lead = 3;
        for (unsigned n = 0; n < 600 && two.lead; n++, t += 16ms) two.add(n % 2, true, t, t, t + 16ms, t + 16ms, 16ms, 100us, false);
        check(two.lead == 0, "the lead goes back at 60 Hz");
        // Without workers there is nothing ahead.
        LateAhead alone;
        alone.most = 0;
        check(!alone.add(5, false, t0, t0 + 9ms, t0 + 4ms, t0 + 9ms, 4ms, Clock::duration{}, false) && !alone.lead, "no walk ahead without workers");
        // Card pictures that were ready and still too late are not the walks' fault.
        LateAhead card;
        card.lead = 1;
        check(!card.add(5, false, t0, t0 + 100us, t0 + 4ms, t0 + 9ms, 4ms, 1ms, false) && card.lead == 1, "a slow card adds no walk");
        puts("late look: turn, limits, cut, stick, mouse, age and walks ahead passed");
    }
}
