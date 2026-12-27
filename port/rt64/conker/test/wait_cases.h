// Included by the GPU-free GBI probe. The wait of the present thread (rt64_conker_wait.h).
#pragma once
#include "../rt64_conker_wait.h"

#include <algorithm>
#include <cstdio>
#include <functional>
#include <stdexcept>
#include <vector>

namespace RT64::Conker {
    inline void probeWait() {
        // The middle one of 21 waits of 2.3 ms: how much later than the wanted time it ended. waitUntil may not end early. The
        // ordinary sleep, for comparison, sometimes does under Wine.
        const auto lateness = [](const std::function<void(Clock::time_point)> &wait, bool exact) {
            std::vector<double> late;
            for (int i = 0; i < 21; i++) {
                const auto due = Clock::now() + std::chrono::microseconds(2300);
                wait(due);
                const auto now = Clock::now();
                if (exact && now < due) throw std::runtime_error("the wait of the present thread ended early");
                late.push_back(std::chrono::duration<double, std::milli>(now - due).count());
            }
            std::sort(late.begin(), late.end());
            return late[late.size() / 2];
        };
        const auto start = Clock::now();
        waitUntil(start - std::chrono::hours(1));
        if (Clock::now() - start > std::chrono::seconds(5)) throw std::runtime_error("a wait for a time in the past");
        printf("the wait of the present thread ends %.2f ms late, std::this_thread::sleep_until %.2f ms\n", lateness(waitUntil, true),
               lateness([](Clock::time_point due) { std::this_thread::sleep_until(due); }, false));
#ifdef _WIN32
        // Without the timer, waitUntil takes the ordinary wait. Windows 10 1803 and later and Wine have it.
        if (fineWait(nullptr, start)) throw std::runtime_error("a wait without a timer");
        if (!switchOn("CONKER_FINE_TIMER")) puts("CONKER_FINE_TIMER=0: no high-resolution timer");
        else if (!fineTimer() || !fineWait(fineTimer(), Clock::now() + std::chrono::milliseconds(1)))
            throw std::runtime_error("no high-resolution timer");
#endif
        printf("wait passed\n");
    }
}
