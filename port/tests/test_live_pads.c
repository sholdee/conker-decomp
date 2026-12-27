/* Free play with up to four controllers (port/src/platform/cont.c). With PORT_LIVE_PADS, the boot mask of the launcher, the
 * ports of the mask answer osContInit, and each controller read takes four pad words from PORT_LIVE_PAD_FD, one per
 * port. Without it, port 1 alone answers and a read takes one word, as before. A strict replay hides the variable.
 *
 * The test builds cont.c itself, with stubs for the rest of the program, and plays the launcher on a socket pair. */
#define _POSIX_C_SOURCE 200809L
#include "../src/platform/cont.c"

#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef __linux__
#include <sys/prctl.h>
#endif
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>

s32 level, gCurrentTaskId;
u8 gCutsceneStates[1], gFrontEndState, gCheckpointSpawn, gConnectedPads;
Actor movement_obj[1];
u32 port_spNextRetrace, port_spTaskRetrace; /* sp.c and os.c: the later controller read never waits here */
int port_spTaskWanted, port_spIdleWanted;
u64 port_spIdleAt;
u64 port_retraceDueNanoseconds(unsigned after) {
    (void)after;
    return 0;
}
void osCreateMesgQueue(OSMesgQueue *mq, OSMesg *msg, s32 count) {
    (void)mq, (void)msg, (void)count;
}
void port_postEvent(OSEvent event) {
    (void)event;
}
int port_oracleBootPads(u8 *errors) {
    (void)errors;
    return 0;
}
int port_oraclePads(OSContPad *pads) {
    (void)pads;
    return 0;
}
void port_oracleEepromRead(unsigned block, const u8 *data) {
    (void)block, (void)data;
}
static unsigned gTurns; /* cameraturn.c: the ports whose camera the C buttons turn */
unsigned port_cameraTurns(void) {
    return gTurns;
}
/* sp.c: the device byte changes of a version 6 or 7 movie. This test plays no movie. */
int port_liveDeviceMovie(void) {
    return 0;
}
const u32 *port_liveDeviceChanges(unsigned *count) {
    *count = 0;
    return NULL;
}
void port_liveDeviceAnswer(int live, const u32 *changes, unsigned count) {
    (void)live, (void)changes, (void)count;
}

#define REQUIRE(x) do { \
    if (!(x)) { \
        fprintf(stderr, "test_live_pads: line %d: %s\n", __LINE__, #x); \
        exit(1); \
    } \
} while (0)

static int gLauncher; /* the launcher's end of the pad channel */

static void channel(void) {
    int pair[2];
    char number[16];
    REQUIRE(socketpair(AF_UNIX, SOCK_STREAM, 0, pair) == 0);
    gLauncher = pair[0];
    snprintf(number, sizeof(number), "%d", pair[1]);
    setenv("PORT_LIVE_PAD_FD", number, 1);
}

/* The launcher's answer to reads: count words. */
static void answer(const u32 *words, unsigned count) {
    REQUIRE(write(gLauncher, words, 4 * count) == (ssize_t)(4 * count));
}

static unsigned pending(void) {
    int bytes = 0;
    u8 buffer[64];
    ssize_t n = recv(gLauncher, buffer, sizeof(buffer), MSG_DONTWAIT);
    bytes = n > 0 ? (int)n : 0;
    return (unsigned)bytes;
}

static void boot(unsigned expect) {
    u8 pattern = 0xEE;
    OSContStatus status[MAXCONTROLLERS];
    REQUIRE(osContInit(NULL, &pattern, status) == 0);
    if (pattern != expect) {
        fprintf(stderr, "test_live_pads: boot mask 0x%X, want 0x%X\n", pattern, expect);
        exit(1);
    }
    for (int i = 0; i < MAXCONTROLLERS; i++) {
        int on = expect >> i & 1;
        REQUIRE(status[i].type == (on ? CONT_TYPE_NORMAL : 0));
        REQUIRE(status[i].errno == (on ? 0 : CONT_NO_RESPONSE_ERROR));
        REQUIRE(status[i].status == 0); /* no pak */
    }
}

/* port_fatal ends with abort. A child that must stop so ends with a status of its own, and the machine writes no core
   file for it, also not after a crash (Linux). */
#define ABORTED 42
static void aborted(int signal) {
    (void)signal;
    _exit(ABORTED);
}
static void expectStop(void) {
#ifdef __linux__
    prctl(PR_SET_DUMPABLE, 0);
#endif
    signal(SIGABRT, aborted);
}

/* A mask that the launcher can never send stops the game by name. */
static void refused(const char *mask) {
    pid_t pid = fork();
    REQUIRE(pid >= 0);
    if (pid == 0) {
        u8 pattern;
        OSContStatus status[MAXCONTROLLERS];
        setenv("PORT_LIVE_PADS", mask, 1);
        if (freopen("/dev/null", "w", stderr) == NULL) {
            _exit(3);
        }
        expectStop();
        osContInit(NULL, &pattern, status);
        _exit(0);
    }
    int code;
    REQUIRE(waitpid(pid, &code, 0) == pid);
    REQUIRE(WIFEXITED(code) && WEXITSTATUS(code) == ABORTED);
}

int main(void) {
    OSContPad pads[MAXCONTROLLERS];
    u8 request;

    channel();
    /* Without PORT_LIVE_PADS: port 1 alone, one word per read (the launcher of a version 1 to 3 movie). */
    unsetenv("PORT_LIVE_PADS");
    boot(0x1);
    answer((u32[]){0x80000102u, 0x40000000u}, 2);
    osContGetReadData(pads);
    REQUIRE(read(gLauncher, &request, 1) == 1 && request == 1);
    REQUIRE(pads[0].button == 0x8000 && pads[0].stick_x == 1 && pads[0].stick_y == 2 && pads[0].errno == 0);
    for (int i = 1; i < MAXCONTROLLERS; i++) {
        REQUIRE(pads[i].errno == CONT_NO_RESPONSE_ERROR && pads[i].button == 0);
    }
    /* The read took one word: the second one is the next read's. */
    osContGetReadData(pads);
    REQUIRE(read(gLauncher, &request, 1) == 1 && request == 1);
    REQUIRE(pads[0].button == 0x4000);
    REQUIRE(pending() == 0);

    /* With PORT_LIVE_PADS: the ports of the mask answer at boot, and each read takes four words. */
    setenv("PORT_LIVE_PADS", "0xb", 1);
    boot(0xB);
    setenv("PORT_LIVE_PADS", "1", 1);
    boot(0x1);
    setenv("PORT_LIVE_PADS", "15", 1);
    boot(0xF);
    answer((u32[]){0x00010000u | 0x05FB, PORT_LIVE_PAD_ABSENT, 0x20000000u, 0x0000807Fu}, 4);
    osContGetReadData(pads);
    REQUIRE(read(gLauncher, &request, 1) == 1 && request == 1);
    REQUIRE(pads[0].button == 0x0001 && pads[0].stick_x == 5 && pads[0].stick_y == -5 && pads[0].errno == 0);
    REQUIRE(pads[1].button == 0 && pads[1].errno == CONT_NO_RESPONSE_ERROR);
    REQUIRE(pads[2].button == 0x2000 && pads[2].errno == 0);
    REQUIRE(pads[3].button == 0 && pads[3].stick_x == -128 && pads[3].stick_y == 127 && pads[3].errno == 0);
    /* Port 1 can be absent too, while ports 2 to 4 play. */
    answer((u32[]){PORT_LIVE_PAD_ABSENT, 0x10000000u, 0, PORT_LIVE_PAD_ABSENT}, 4);
    osContGetReadData(pads);
    REQUIRE(read(gLauncher, &request, 1) == 1 && request == 1);
    REQUIRE(pads[0].errno == CONT_NO_RESPONSE_ERROR && pads[1].button == 0x1000 && pads[1].errno == 0);
    REQUIRE(pads[2].errno == 0 && pads[3].errno == CONT_NO_RESPONSE_ERROR);
    REQUIRE(pending() == 0);

    /* PORT_LIVE_CAMERA_TURNS: the cameras that the C buttons turn come before the request, with 0xC0 as the mark. */
    setenv("PORT_LIVE_CAMERA_TURNS", "1", 1);
    for (gTurns = 0; gTurns < 16; gTurns += 5) {
        u8 message[2];
        answer((u32[]){0x00020000u, 0x00010000u, 0, 0}, 4);
        osContGetReadData(pads);
        REQUIRE(read(gLauncher, message, 2) == 2 && message[0] == (0xC0 | gTurns) && message[1] == 1);
        REQUIRE(pads[0].button == L_CBUTTONS && pads[1].button == R_CBUTTONS); /* the game takes the words as they are */
        REQUIRE(pending() == 0);
    }
    unsetenv("PORT_LIVE_CAMERA_TURNS");

    /* Masks that the launcher never sends: none, more than four ports, and a mask without port 1. */
    refused("0");
    refused("16");
    refused("0x2");
    refused("x");
    /* Only a whole number: no trailing text, and no value that wraps. */
    refused("1junk");
    refused("4294967297");
    refused("18446744073709551617");
    refused("");
    refused("0x");
    refused("-15");
    refused(" 1");

    /* A strict replay hides PORT_LIVE_PADS (host_getenv): the boot answer is port 1 alone, as before. */
    setenv("PORT_LIVE_PADS", "0xF", 1);
    setenv("PORT_ORACLE_REPLAY", "reference.orc", 1);
    boot(0x1);
    unsetenv("PORT_ORACLE_REPLAY");

    printf("live pads: the boot mask answers osContInit; a read takes four words with the mask and one without; the cameras that turn go first\n");
    return 0;
}
