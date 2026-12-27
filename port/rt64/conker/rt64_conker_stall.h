// Long waits of a played session: the renderer's form of port_stall (port/include/port/host.h). The
// renderer is a separate library, so it writes its own lines to PORT_STALL_FD in the same format.
// It counts the major faults of each field from its own field mark (stallField at each retrace).
// The renderer runs in the game's process, so the game alone writes the faults lines. Clock is
// steady_clock, which on Linux reads the same clock as host_nanoseconds and the launcher's
// time.monotonic. The Windows launcher does not set the variable, so nothing is written there.
#pragma once

#include "rt64_conker_clock.h"

#include <atomic>
#include <cstdio>
#include <cstdlib>
#ifndef _WIN32
#include <sys/resource.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace RT64::Conker {
#ifndef _WIN32
    struct StallLog {
        std::atomic<int> fd{-1};
        std::atomic<long> faults{0}; // major faults at the start of this field

        static long majorFaults() {
            struct rusage usage {};
            return getrusage(RUSAGE_SELF, &usage) == 0 ? usage.ru_majflt : 0;
        }

        // One write for each line: the game's threads, the renderer and the launcher share the file (O_APPEND).
        void write(const char *line, int size) {
            static const char full[] = "stall log full thread=renderer\n";
            const int to = fd.load();
            if (to < 0 || size <= 0 || size >= 192) return;
            struct stat file {};
            if (fstat(to, &file) == 0 && file.st_size >= 1000000) {
                line = full;
                size = int(sizeof(full)) - 1;
            }
            // A full or failed log ends the log, not the game.
            if (::write(to, line, size_t(size)) != size || line == full) fd.store(-1);
        }
    };

    inline StallLog &stallLog() {
        static StallLog log;
        return log;
    }
#endif

    // Read PORT_STALL_FD once, when the renderer starts.
    inline void stallStart() {
#ifndef _WIN32
        const char *name = getenv("PORT_STALL_FD");
        stallLog().fd.store(name ? int(strtoul(name, nullptr, 0)) : -1);
        stallLog().faults.store(StallLog::majorFaults());
#endif
    }

    // A wait from start to end, logged when it lasted limit ms or more. A caller that holds a lock takes the
    // times and logs after the release.
    inline void stallSpan(Clock::time_point start, Clock::time_point end, const char *thread, const char *call,
                          double limit = 50) {
#ifndef _WIN32
        auto &log = stallLog();
        if (log.fd.load() < 0) return;
        const double ms = std::chrono::duration<double, std::milli>(end - start).count();
        if (ms < limit) return;
        char line[192];
        const double t = std::chrono::duration<double>(end.time_since_epoch()).count();
        log.write(line, snprintf(line, sizeof(line), "stall t=%.3f ms=%.1f thread=%s call=%s faults=%ld\n", t, ms,
                                 thread, call, StallLog::majorFaults() - log.faults.load()));
#else
        (void)start, (void)end, (void)thread, (void)call, (void)limit;
#endif
    }

    inline void stall(Clock::time_point start, const char *thread, const char *call, double limit = 50) {
        stallSpan(start, Clock::now(), thread, call, limit);
    }

    // The end of a field of the renderer: its faults count starts again. The game writes the faults lines of
    // the process (port_stallField), so the renderer writes none.
    inline void stallField() {
#ifndef _WIN32
        if (stallLog().fd.load() >= 0) stallLog().faults.store(StallLog::majorFaults());
#endif
    }
}
