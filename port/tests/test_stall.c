/*
 * port_stall (port/include/port/host.h): the game's lines of a long wait in stalls.log of a recorded session. A run
 * without PORT_STALL_FD writes nothing, a wait under 50 ms writes nothing, and a longer one writes one line, in one
 * write, in the format that the launcher and the renderer also write. A full log gets one last line, and a failed
 * write ends the log without an error.
 */
#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#endif
#include "port/host.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifndef _WIN32
#include <fcntl.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

static int failures;

#ifndef _WIN32
static void expect(int ok, const char *what) {
    if (!ok) {
        fprintf(stderr, "test_stall: %s\n", what);
        failures++;
    }
}

/* One datagram is one write. */
static int next(int fd, char *line, unsigned size) {
    int n = (int)recv(fd, line, size - 1, MSG_DONTWAIT);
    line[n > 0 ? n : 0] = 0;
    return n > 0 ? n : 0;
}

static void start(int fd) {
    char name[16];
    snprintf(name, sizeof(name), "%d", fd);
    setenv("PORT_STALL_FD", name, 1);
    port_stallStart();
}
#endif

int main(void) {
#ifndef _WIN32
    int ends[2], file;
    char line[256], thread[32], call[32], path[] = "/tmp/test_stall.XXXXXX";
    double t, ms;
    long faults;
    unsigned long long now;
    if (socketpair(AF_UNIX, SOCK_DGRAM, 0, ends) != 0) {
        fprintf(stderr, "test_stall: no socket pair\n");
        return 1;
    }
    now = host_nanoseconds();
    unsetenv("PORT_STALL_FD");
    port_stallStart();
    port_stall(now - 2 * PORT_STALL_NS, "game", "none");
    expect(next(ends[0], line, sizeof(line)) == 0, "a run without PORT_STALL_FD wrote a line");

    start(ends[1]);
    port_stall(host_nanoseconds(), "game", "short");
    expect(next(ends[0], line, sizeof(line)) == 0, "a short wait wrote a line");

    now = host_nanoseconds();
    port_stall(now - PORT_STALL_NS - 10000000ull, "game", "pad-exchange");
    expect(next(ends[0], line, sizeof(line)) > 0, "a long wait wrote no line");
    expect(sscanf(line, "stall t=%lf ms=%lf thread=%31s call=%31s faults=%ld", &t, &ms, thread, call, &faults) == 5,
           "the first write is not a whole line in the stall format");
    expect(ms >= 60.0 && ms < 1000.0, "the line has the wrong length of the wait");
    expect(t >= now / 1e9 - .001 && t < now / 1e9 + 1, "the line has the wrong end time");
    expect(!strcmp(thread, "game") && !strcmp(call, "pad-exchange") && faults >= 0, "the line names the wrong call");
    expect(strchr(line, '\n') == line + strlen(line) - 1, "the line is not one line");
    expect(next(ends[0], line, sizeof(line)) == 0, "the line took two writes");
    port_stallField();
    expect(next(ends[0], line, sizeof(line)) == 0 || !strncmp(line, "faults t=", 9), "a field wrote another line");

    /* A full log: one last line, then nothing. */
    file = mkstemp(path);
    expect(file >= 0 && ftruncate(file, PORT_STALL_MAX) == 0 && fcntl(file, F_SETFL, O_APPEND) == 0,
           "no full log file"); /* as the launcher opens stalls.log */
    start(file);
    port_stall(host_nanoseconds() - 2 * PORT_STALL_NS, "game", "one");
    port_stall(host_nanoseconds() - 2 * PORT_STALL_NS, "game", "two");
    expect(lseek(file, 0, SEEK_END) == PORT_STALL_MAX + (long)strlen("stall log full thread=game\n") &&
           pread(file, line, 64, PORT_STALL_MAX) == (long)strlen("stall log full thread=game\n") &&
           !strncmp(line, "stall log full thread=game\n", 27), "the full log did not end with one line");
    close(file);
    unlink(path);

    /* A failed write ends the log. */
    file = open("/dev/full", O_WRONLY);
    expect(file >= 0, "no /dev/full");
    start(file);
    port_stall(host_nanoseconds() - 2 * PORT_STALL_NS, "game", "full");
    /* The same descriptor now reaches the socket, but the log has ended. */
    expect(dup2(ends[1], file) == file, "no dup2");
    port_stall(host_nanoseconds() - 2 * PORT_STALL_NS, "game", "again");
    expect(next(ends[0], line, sizeof(line)) == 0, "a write after a failed write");
    close(file);
#endif
    if (failures == 0) {
        printf("test_stall: all cases passed\n");
    }
    return failures != 0;
}
