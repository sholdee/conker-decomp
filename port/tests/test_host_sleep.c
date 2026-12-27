/* host_sleepUntil (port/include/port/host.h) returns at or after its deadline, also when a signal interrupts the sleep,
   and the time that a signal handler takes does not add to the sleep (the later controller
   read and the real-time event loop sleep with it). Windows has no such signal, so there the test checks only the
   deadline. */
#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L /* sigaction and setitimer under -std=c11 */
#endif
#include "port/host.h"

#include <stdio.h>
#ifndef _WIN32
#include <signal.h>
#include <string.h>
#include <sys/time.h>

static volatile sig_atomic_t gAlarms;
static void onAlarm(int sig) {
    (void)sig;
    gAlarms++;
}
/* A handler that works for 25 ms (clock_gettime is safe in a handler). */
static void onSlowAlarm(int sig) {
    unsigned long long until = host_nanoseconds() + 25000000ull;
    (void)sig;
    while (host_nanoseconds() < until) {
    }
    gAlarms++;
}
#endif

int main(void) {
    unsigned long long deadline;
#ifndef _WIN32
    struct sigaction sa;
    struct itimerval tick;
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = onAlarm; /* no SA_RESTART: the alarm interrupts the sleep */
    sigemptyset(&sa.sa_mask);
    if (sigaction(SIGALRM, &sa, NULL) != 0) {
        fputs("cannot set the alarm handler\n", stderr);
        return 1;
    }
    memset(&tick, 0, sizeof tick);
    tick.it_value.tv_usec = 5000;
    tick.it_interval.tv_usec = 5000;
    setitimer(ITIMER_REAL, &tick, NULL);
#endif
    deadline = host_nanoseconds() + 40000000ull;
    host_sleepUntil(deadline);
    if (host_nanoseconds() < deadline) {
        fprintf(stderr, "host_sleepUntil returned %llu us before its deadline\n",
                (deadline - host_nanoseconds()) / 1000);
        return 1;
    }
#ifndef _WIN32
    memset(&tick, 0, sizeof tick);
    setitimer(ITIMER_REAL, &tick, NULL);
    if (gAlarms == 0) {
        fputs("no alarm came during the sleep\n", stderr);
        return 1;
    }
    /* One alarm at 5 ms, whose handler works 25 ms, during a 40 ms sleep: the sleep still ends near its deadline,
       not 25 ms after it. A busy machine can delay any single try (the gate runs ctest under load), so the test
       takes up to 5 tries and fails only if every one ends more than 15 ms late. A sleep that adds the handler's
       time ends at least 25 ms late in every try. No try may end before its deadline. */
    sa.sa_handler = onSlowAlarm;
    if (sigaction(SIGALRM, &sa, NULL) != 0) {
        fputs("cannot set the alarm handler\n", stderr);
        return 1;
    }
    {
        long long late[5];
        int tries, onTime = 0;
        for (tries = 0; tries < 5 && !onTime; tries++) {
            unsigned long long end;
            gAlarms = 0;
            memset(&tick, 0, sizeof tick);
            tick.it_value.tv_usec = 5000;
            setitimer(ITIMER_REAL, &tick, NULL);
            deadline = host_nanoseconds() + 40000000ull;
            host_sleepUntil(deadline);
            end = host_nanoseconds();
            late[tries] = (long long)end - (long long)deadline;
            if (end < deadline || gAlarms != 1) {
                fprintf(stderr, "host_sleepUntil with a 25 ms handler ended %lld us before its deadline (alarms %d)\n",
                        -late[tries] / 1000, (int)gAlarms);
                return 1;
            }
            onTime = late[tries] <= 15000000ll;
        }
        if (!onTime) {
            int i;
            fputs("host_sleepUntil with a 25 ms handler ended late in every try (us):", stderr);
            for (i = 0; i < tries; i++) {
                fprintf(stderr, " %lld", late[i] / 1000);
            }
            fputs("\n", stderr);
            return 1;
        }
    }
#endif
    puts("host_sleepUntil reached its deadline");
    return 0;
}
