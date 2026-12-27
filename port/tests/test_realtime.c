#include "port/os.h"
#include <stdio.h>

int main(void) {
    /* At NTSC's 46,875,000 Hz, retraces cross the old overflow at 393.53 s.
       Check the complete 8-minute schedule, including nonintegral frame times. */
    for (unsigned retrace = 1; retrace <= 8 * 60 * 60; retrace++) {
        u64 actual = port_realtimeNanoseconds((u64)retrace * (OS_CPU_COUNTER / 60));
        u64 expected = (u64)retrace * 1000000000ull / 60;
        if (actual != expected) {
            fprintf(stderr, "retrace %u deadline %llu ns, expected %llu ns\n", retrace, (unsigned long long)actual,
                    (unsigned long long)expected);
            return 1;
        }
    }
    /* Timers can fall between retraces, including either side of a second. */
    if (port_realtimeNanoseconds(400ull * OS_CPU_COUNTER - 1) != 399999999978ull ||
        port_realtimeNanoseconds(400ull * OS_CPU_COUNTER + 1) != 400000000021ull) {
        fputs("incorrect fractional timer deadline\n", stderr);
        return 1;
    }
    /* Catch-up bound: up to REALTIME_LATE_RETRACES retraces late, the start stays and the loop runs the owed
       retraces fast. Later than that, the start moves so the event is due now. */
    {
        u64 start = 5000000000ull, due = port_realtimeNanoseconds(600ull * (OS_CPU_COUNTER / 60));
        u64 past = (u64)REALTIME_LATE_RETRACES * 1000000000ull / 60 + 1; /* 1 ns past the limit */
        if (port_realtimeStart(start, due, start + due - 1) != start ||   /* early: sleeps */
            port_realtimeStart(start, due, start + due + past - 1) != start ||   /* at the limit: catches up */
            port_realtimeStart(start, due, start + due + past) != start + past ||   /* past it: due now */
            port_realtimeStart(start, due, start + due + 2000000000ull) != start + 2000000000ull) {
            fputs("incorrect catch-up bound\n", stderr);
            return 1;
        }
    }
    /* The later controller read. The retraces from a read to its graphics task: 1 to 3 predict a
       start, anything else (none, a task before the next retrace, a long gap) predicts nothing. */
    if (port_latePadAhead(10, 12) != 2 || port_latePadAhead(10, 11) != 1 || port_latePadAhead(10, 13) != 3 ||
        port_latePadAhead(10, 10) != 0 || port_latePadAhead(10, 14) != 0 || port_latePadAhead(10, 9) != 0 ||
        port_latePadAhead(0xFFFFFFFFu, 1) != 2) {
        fputs("incorrect later read prediction\n", stderr);
        return 1;
    }
    /* The read comes PORT_LATE_PAD_MARGIN and the recent work (BUSY) before the predicted task retrace, never in the
       past, never more than PORT_LATE_PAD_MAX ahead, and never with unknown work. A 30 fps frame in RT64 play: the
       read comes 1 ms after retrace R (at 10 s), the task starts at R+2. */
    {
        u64 r = 10000000000ull, field = 1000000000ull / 60, read = r + 1000000, task = r + 2 * field;
        u64 busy = 3000000, m = PORT_LATE_PAD_MARGIN, max = PORT_LATE_PAD_MAX;
        if (port_latePadAt(task, 0, read) != task - m || port_latePadAt(task, busy, read) != task - m - busy ||
            port_latePadAt(task, busy, task - m - busy) != 0 || /* due now: at once */
            port_latePadAt(task, busy, task) != 0 || port_latePadAt(task, busy, task + field) != 0 ||
            port_latePadAt(task, 2 * field, read) != 0 ||  /* the work fills the frame: at once */
            port_latePadAt(r + 3 * field, max, read) != 0 || /* unknown work */
            port_latePadAt(r + 3 * field, max - 1, read) != r + 3 * field - m - (max - 1) ||
            port_latePadAt(0, 0, read) != 0 || /* no real-time pacing */
            port_latePadAt(m, 0, 0) != 0 || port_latePadAt(m + busy, busy, 0) != 0 ||
            port_latePadAt(read + m + busy + max, busy, read) != read + max ||
            port_latePadAt(read + m + busy + max + 1, busy, read) != 0) {
            fputs("incorrect later read time\n", stderr);
            return 1;
        }
        /* The gain in that frame with 3 ms of work after the read: from 1 ms after R to 7 ms before R+2, 25.3 ms. */
        if (port_latePadAt(task, busy, read) - read != 2 * field - 1000000 - m - busy) {
            fputs("incorrect later read gain\n", stderr);
            return 1;
        }
    }
    /* The self-disable counts the last 3 late wakes by read number, so 3 late wakes close together turn the wait off
       also when they cross a multiple of PORT_LATE_PAD_STRIKE_READS. */
    {
        static const PortLatePadStrikes zero;
        const u64 at = 10000000000ull, late = at + PORT_LATE_PAD_MARGIN + 500000, ontime = at + 200000;
        PortLatePadStrikes s = zero;
        if (port_latePadStrike(&s, 298, at, late) || port_latePadStrike(&s, 299, at, late) ||
            !port_latePadStrike(&s, 300, at, late)) {
            fputs("incorrect self-disable: 3 late wakes at reads 298 to 300\n", stderr);
            return 1;
        }
        s = zero;
        if (port_latePadStrike(&s, 200, at, late) || port_latePadStrike(&s, 280, at, late) ||
            port_latePadStrike(&s, 300, at, ontime) || !port_latePadStrike(&s, 360, at, late)) {
            fputs("incorrect self-disable: 3 late wakes at reads 200, 280 and 360\n", stderr);
            return 1;
        }
        s = zero;
        if (port_latePadStrike(&s, 10, at, late) || port_latePadStrike(&s, 200, at, late) ||
            port_latePadStrike(&s, 310, at, late) || !port_latePadStrike(&s, 400, at, late)) {
            fputs("incorrect self-disable: 3 late wakes 300 reads apart, then a fourth\n", stderr);
            return 1;
        }
        /* An early wake is not late: host_sleepUntil can return early. */
        s = zero;
        if (port_latePadStrike(&s, 1, at, at - 1000000) || port_latePadStrike(&s, 2, at, at - 1000000) ||
            port_latePadStrike(&s, 3, at, at - 1000000) || port_latePadStrike(&s, 4, at, at)) {
            fputs("incorrect self-disable: early wakes counted as late\n", stderr);
            return 1;
        }
    }
    return 0;
}
