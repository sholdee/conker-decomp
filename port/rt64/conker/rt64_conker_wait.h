// The wait of the present thread until a picture is due.
#pragma once

#include "rt64_conker_clock.h"

#include <thread>
#ifdef _WIN32
#include <windows.h>
#ifndef CREATE_WAITABLE_TIMER_HIGH_RESOLUTION
#define CREATE_WAITABLE_TIMER_HIGH_RESOLUTION 0x00000002
#endif
#endif

namespace RT64::Conker {
#ifdef _WIN32
    // The high-resolution timer of Windows 10 1803 and later, as in host_sleepUntil (port/src/platform/host_win32.c). It ends
    // about 1 ms late. An ordinary sleep does so only while a program asks for the short system tick (SDL does). Without the
    // short tick, it ends about 14 ms late, and at 240 Hz a picture has 4.2 ms. Null if Windows has no such timer. Each
    // thread that waits has its own one, until the program ends.
    inline HANDLE fineTimer() {
        static const bool on = switchOn("CONKER_FINE_TIMER");
        static thread_local const HANDLE timer = on ?
            CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS) : nullptr;
        return timer;
    }

    // False if the timer does not work. Then the caller waits in the ordinary way.
    inline bool fineWait(HANDLE timer, Clock::time_point due) {
        if (!timer) return false;
        for (auto now = Clock::now(); now < due; now = Clock::now()) {
            LARGE_INTEGER left; // from now, in units of 100 ns, rounded up
            left.QuadPart = -((std::chrono::duration_cast<std::chrono::nanoseconds>(due - now).count() + 99) / 100);
            if (!SetWaitableTimer(timer, &left, 0, nullptr, nullptr, FALSE) ||
                WaitForSingleObject(timer, INFINITE) != WAIT_OBJECT_0) return false;
        }
        return true;
    }
#endif

    // It never returns before due. One ordinary sleep can end a little early under Wine, so it sleeps again.
    inline void waitUntil(Clock::time_point due) {
#ifdef _WIN32
        if (fineWait(fineTimer(), due)) return;
#endif
        while (Clock::now() < due) std::this_thread::sleep_until(due);
    }
}
