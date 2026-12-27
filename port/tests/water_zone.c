/*
 * water_zone GAME ROM NAME=ADDRESS...: free play in the water room of level 7 with the camera in zone 0.
 *
 * It starts GAME without a window or sound, as the launcher does, and answers each controller read. The game waits for
 * the answer, and in that time the test reads and writes its memory: once to request level 7, then only to see the
 * camera's zone. The controller swims to the corner of the room and turns the camera with C-left and C-right. The game
 * must go on for FRAMES reads in the level, with the camera in and out of zone 0. tests/water_zone_check.py gives the
 * addresses. Without the fix, the program stops by name at the first entry.
 */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE /* pread, setenv and the others under -std=c11 */
#endif
#define _FILE_OFFSET_BITS 64 /* the game's memory is above 2 GB, also in the 32-bit build */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { REQUEST = 150, SETTLE = 200, HOLD = 25, TURN = 600, FRAMES = 3200, ENTRIES = 3, LIMIT = 6000 };
/* The stick words of the swim, each held for HOLD reads: X in the high byte, Y in the low byte. */
static const uint16_t swim[] = {0x3F1C, 0x3131, 0x1F3E, 0x1343, 0x0D44, 0x0B45, 0x0A45, 0x0945,
                                0x0B45, 0x0C44, 0x1343, 0xF7BB, 0xDAC6, 0xBB0A, 0x4509, 0x34D2};
enum { SWIM = (int)(sizeof(swim) / sizeof(swim[0])) * HOLD };

static void fail(const char *what) {
    fprintf(stderr, "water_zone: %s\n", what);
    exit(1);
}

#ifdef _WIN32
#include <windows.h>
static HANDLE pipeEnd, game;

static void start(char *program, char *rom) {
    char name[64], number[32], line[2048];
    SECURITY_ATTRIBUTES inherit = {sizeof(inherit), NULL, TRUE};
    STARTUPINFOA info = {.cb = sizeof(info)};
    PROCESS_INFORMATION process;
    HANDLE child;
    snprintf(name, sizeof(name), "\\\\.\\pipe\\water-zone-%lu", GetCurrentProcessId());
    pipeEnd = CreateNamedPipeA(name, PIPE_ACCESS_DUPLEX | FILE_FLAG_FIRST_PIPE_INSTANCE,
                               PIPE_TYPE_BYTE | PIPE_REJECT_REMOTE_CLIENTS, 1, 64, 64, 0, NULL);
    child = CreateFileA(name, GENERIC_READ | GENERIC_WRITE, 0, &inherit, OPEN_EXISTING, 0, NULL);
    if (pipeEnd == INVALID_HANDLE_VALUE || child == INVALID_HANDLE_VALUE) fail("no pipe");
    snprintf(number, sizeof(number), "%llu", (unsigned long long)(uintptr_t)child);
    SetEnvironmentVariableA("PORT_LIVE_PAD_FD", number);
    if (snprintf(line, sizeof(line), "\"%s\" \"%s\"", program, rom) >= (int)sizeof(line)) fail("long path");
    if (!CreateProcessA(program, line, NULL, NULL, TRUE, 0, NULL, NULL, &info, &process)) fail("the game did not start");
    CloseHandle(child);
    game = process.hProcess;
}

static int receive(void) {
    char byte;
    DWORD n;
    return ReadFile(pipeEnd, &byte, 1, &n, NULL) && n == 1;
}

static int answer(uint32_t word) {
    DWORD n;
    return WriteFile(pipeEnd, &word, 4, &n, NULL) && n == 4;
}

static int memory(uintptr_t address, void *data, size_t size, int write) {
    void *at = (void *)address;
    SIZE_T n;
    return (write ? WriteProcessMemory(game, at, data, size, &n) : ReadProcessMemory(game, at, data, size, &n)) && n == size;
}

static unsigned long stop(void) {
    DWORD status = 0;
    if (WaitForSingleObject(game, 5000) == WAIT_TIMEOUT) TerminateProcess(game, 0);
    WaitForSingleObject(game, INFINITE);
    GetExitCodeProcess(game, &status);
    return status;
}

static void end(void) {
    TerminateProcess(game, 0);
    WaitForSingleObject(game, INFINITE);
}
#else
#include <fcntl.h>
#include <signal.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>
static int pipeEnd, mem = -1;
static pid_t game;

static void start(char *program, char *rom) {
    int ends[2];
    char text[32];
    if (socketpair(AF_UNIX, SOCK_STREAM, 0, ends)) fail("no socket pair");
    signal(SIGPIPE, SIG_IGN);
    game = fork();
    if (game < 0) fail("no process");
    if (game == 0) {
        close(ends[0]);
        snprintf(text, sizeof(text), "%d", ends[1]);
        setenv("PORT_LIVE_PAD_FD", text, 1);
        execl(program, program, rom, (char *)NULL);
        _exit(127);
    }
    close(ends[1]);
    pipeEnd = ends[0];
}

static int receive(void) {
    char byte;
    return read(pipeEnd, &byte, 1) == 1;
}

static int answer(uint32_t word) {
    return write(pipeEnd, &word, 4) == 4;
}

/* The game is a child of the test, so /proc lets the test read and write its memory. */
static int memory(uintptr_t address, void *data, size_t size, int write) {
    char name[64];
    if (mem < 0) {
        snprintf(name, sizeof(name), "/proc/%ld/mem", (long)game);
        mem = open(name, O_RDWR);
    }
    return (write ? pwrite(mem, data, size, (off_t)address) : pread(mem, data, size, (off_t)address)) == (ssize_t)size;
}

static unsigned long stop(void) {
    int status = 0;
    waitpid(game, &status, 0);
    return (unsigned long)status;
}

static void end(void) {
    kill(game, SIGKILL);
    waitpid(game, NULL, 0);
}
#endif

static int args;
static char **arg;

static uintptr_t address(const char *name) {
    size_t n = strlen(name);
    for (int i = 3; i < args; i++)
        if (!strncmp(arg[i], name, n) && arg[i][n] == '=') return (uintptr_t)strtoull(arg[i] + n + 1, NULL, 0);
    fail(name);
    return 0;
}

static void put(uintptr_t at, uint32_t value, size_t size) { /* both hosts are little-endian */
    if (!memory(at, &value, size, 1)) fail("cannot write the game's memory");
}

int main(int argc, char **argv) {
    args = argc, arg = argv;
    if (argc < 3) fail("usage: water_zone GAME ROM NAME=ADDRESS...");
    uintptr_t next = address("gNextLevel"), spawn = address("gPlayerSpawnPoints"), change = address("gLevelChangeRequest"),
              front = address("gFrontEndState"), level = address("level"), zones = address("gViewCameraZones");
    int frames = 0, entries = 0, exits = 0, inside = 0, reads;
    start(argv[1], argv[2]);
    for (reads = 0; receive(); reads++) {
        uint32_t word = 0;
        int32_t now = 0;
        int16_t zone = -1;
        if (reads == LIMIT) {
            end();
            fail("the level did not start");
        }
        if (reads == REQUEST) { /* level 7 at spawn point 1, as a level change of the game asks for it */
            put(next, 7, 4), put(front, 0, 1), put(spawn, 1, 1), put(change, 2, 1);
        }
        if (!memory(level, &now, 4, 0) || !memory(zones, &zone, 2, 0)) {
            end();
            fail("cannot read the game's memory");
        }
        if (reads > REQUEST && now == 7) frames++;
        if (frames >= SETTLE) {
            int t = frames - SETTLE;
            word = t < SWIM ? swim[t / HOLD] : (t / TURN % 2 ? 1u : 2u) << 16; /* the stick, then C-left or C-right */
            entries += zone == 0 && !inside;
            exits += zone != 0 && inside;
            inside = zone == 0;
        }
        if (frames == FRAMES) {
            end();
            printf("water_zone: %d frames in the level, camera %d times into zone 0 and %d times out\n", frames, entries, exits);
            return entries >= ENTRIES && exits >= ENTRIES ? 0 : 1;
        }
        if (!answer(word)) break;
    }
    fprintf(stderr, "water_zone: the game ended with status %#lx after %d reads, %d frames in the level, %d entries of zone 0\n",
            stop(), reads, frames, entries);
    return 1;
}
