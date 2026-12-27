/* Rumble Paks in free play (port/src/platform/cont.c). PORT_LIVE_PAKS is the launcher's pak mask: a port of
 * the mask has a Rumble Pak in its controller while that controller answers. The game's own osMotorInit, osMotorStart
 * and osMotorStop (conker/src/init/Cont) run here on cont.c's pak and PIF, and each controller read sends the motors
 * to the launcher first. Without the mask nothing changes, and a strict replay hides it.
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
unsigned port_cameraTurns(void) {
    return 0;
}
void port_postEvent(OSEvent event) {
    (void)event;
}
/* The SI events of the motor calls: each DMA posts its event at once, so a wait returns at once. */
s32 osRecvMesg(OSMesgQueue *mq, OSMesg *msg, s32 flag) {
    (void)mq, (void)msg, (void)flag;
    return 0;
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

/* The game's motor calls (conker/src/init/Cont/Motor/motor.c and MotorInit/motorinit.c): the 2.0G functions, which
   the 2.0L header has as macros. */
#undef osMotorStart
#undef osMotorStop
s32 osMotorInit(OSMesgQueue *queue, OSPfs *device, int channel);
s32 osMotorStart(OSPfs *device);
s32 osMotorStop(OSPfs *device);

#define REQUIRE(x) do { \
    if (!(x)) { \
        fprintf(stderr, "test_live_paks: line %d: %s\n", __LINE__, #x); \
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

static unsigned pending(void) {
    u8 buffer[64];
    ssize_t n = recv(gLauncher, buffer, sizeof(buffer), MSG_DONTWAIT);
    return n > 0 ? (unsigned)n : 0;
}

/* One controller read with four words. Returns the motor byte that came before the request, or -1 for none. */
static int exchange(const u32 words[4], int motors) {
    OSContPad pads[MAXCONTROLLERS];
    u8 bytes[2];
    REQUIRE(write(gLauncher, words, 16) == 16);
    osContGetReadData(pads);
    if (motors) {
        REQUIRE(read(gLauncher, bytes, 2) == 2 && bytes[1] == 1);
        return bytes[0];
    }
    REQUIRE(read(gLauncher, bytes, 1) == 1 && bytes[0] == 1);
    return -1;
}

static unsigned boot(OSContStatus status[MAXCONTROLLERS]) {
    u8 pattern = 0xEE;
    REQUIRE(osContInit(NULL, &pattern, status) == 0);
    return pattern;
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

/* A pak mask that the launcher can never send stops the game by name. */
static void refused(const char *pads, const char *paks) {
    pid_t pid = fork();
    REQUIRE(pid >= 0);
    if (pid == 0) {
        u8 pattern;
        OSContStatus status[MAXCONTROLLERS];
        if (pads) {
            setenv("PORT_LIVE_PADS", pads, 1);
        } else {
            unsetenv("PORT_LIVE_PADS");
        }
        setenv("PORT_LIVE_PAKS", paks, 1);
        if (freopen("/dev/null", "w", stderr) == NULL) {
            _exit(3);
        }
        expectStop();
        osContInit(NULL, &pattern, status);
        _exit(0);
    }
    int code;
    REQUIRE(waitpid(pid, &code, 0) == pid);
    if (!WIFEXITED(code) || WEXITSTATUS(code) != ABORTED) {
        fprintf(stderr, "test_live_paks: PORT_LIVE_PADS=%s PORT_LIVE_PAKS=%s did not stop the game\n",
                pads ? pads : "(none)", paks);
        exit(1);
    }
}

/* The game's motor frames (motor.c), one for each channel. */
extern OSPifRam _MotorStartData[MAXCONTROLLERS], _MotorStopData[MAXCONTROLLERS];

/* Sends `frame` to the PIF in a child. Returns whether the PIF stopped the game because of the command at byte `at`:
   the child ends with that message. Any other end of the child but a normal one fails the test. */
static int stops(const OSPifRam *frame, unsigned at) {
    char text[4096], want[80];
    size_t size = 0;
    ssize_t n;
    int code, out[2];
    pid_t pid;
    REQUIRE(pipe(out) == 0);
    pid = fork();
    REQUIRE(pid >= 0);
    if (pid == 0) {
        OSPifRam copy = *frame;
        if (dup2(out[1], STDERR_FILENO) < 0) {
            _exit(3);
        }
        close(out[0]);
        close(out[1]);
        expectStop();
        __osSiRawStartDma(OS_WRITE, &copy);
        _exit(0);
    }
    close(out[1]);
    while (size < sizeof(text) - 1 && (n = read(out[0], text + size, sizeof(text) - 1 - size)) > 0) {
        size += (size_t)n;
    }
    text[size] = '\0';
    close(out[0]);
    REQUIRE(waitpid(pid, &code, 0) == pid);
    if (WIFEXITED(code) && WEXITSTATUS(code) == 0) {
        return 0;
    }
    snprintf(want, sizeof(want), "check: PIF: the command at byte %u runs past the frame\n", at);
    if (!WIFEXITED(code) || WEXITSTATUS(code) != ABORTED || strstr(text, want) == NULL) {
        fprintf(stderr, "test_live_paks: the PIF ended with another message than \"%s\": %s\n", want, text);
        exit(1);
    }
    return 1;
}

/* _MakeMotorData copies a PakReply of 39 bytes as a struct of 40, so the byte after the data CRC is one that no code
   sets (the N64 and GCC Release copy it from the stack). Whatever it is, the motor command runs and the frame ends. */
static void motorPadding(int i, OSPfs *pak, const u32 all[4]) {
    u8 *start = (u8 *)&_MotorStartData[i] + i, *stop = (u8 *)&_MotorStopData[i] + i;
    unsigned value;
    REQUIRE(start[1] == 35 && start[2] == 1 && start[3] == 3 && start[40] == 0xFE);
    for (value = 0; value <= 0xFF; value++) {
        start[39] = stop[39] = (u8)value;
        if (stops(&_MotorStartData[i], 39 + (unsigned)i)) {
            fprintf(stderr, "test_live_paks: port %d: the unset byte of the motor frame is 0x%02X: the game stops\n",
                    i + 1, value);
            exit(1);
        }
        REQUIRE(osMotorStart(pak) == 0);
        REQUIRE(exchange(all, 1) == 1 << i);
        REQUIRE(osMotorStop(pak) == 0);
        REQUIRE(exchange(all, 1) == 0);
    }
}

/* Every other frame with a command that does not fit still stops the game. `good` is a motor
   frame of port i + 1. */
static void overruns(int i, const OSPifRam *good) {
    typedef union {
        u16 value;
        u8 bytes[2];
    } PakAddress; /* the u16 of the PakReply, in host order */
    /* A write to another address (the probe address, block 0), and to the motor's with a wrong CRC */
    const u16 others[3] = {(u16)(PAK_PROBE << 5 | __osContAddressCrc(PAK_PROBE)), 0,
                           (u16)(PAK_MOTOR << 5 | (__osContAddressCrc(PAK_MOTOR) ^ 1))};
    OSPifRam base = *good, frame;
    u8 *bytes = (u8 *)&frame;
    unsigned port = (unsigned)i, unset = port + 39, k;
    ((u8 *)&base)[unset] = 0x20; /* a command that does not fit */
    REQUIRE(!stops(&base, unset));
    /* One changed byte. A change at or before the transmit count makes a command that does not fit at that byte. */
    for (k = 0; k <= port + 40; k++) {
        if (k == unset) {
            continue;
        }
        frame = base;
        bytes[k] ^= 0x40;
        if (!stops(&frame, k <= port + 1 ? k : unset)) {
            fprintf(stderr, "test_live_paks: port %d: the frame with another byte %u passes\n", i + 1, k);
            exit(1);
        }
    }
    frame = base;
    bytes[port + 6] = 0x7E; /* the first data byte alone */
    REQUIRE(stops(&frame, unset));
    frame = base;
    memset(&bytes[port + 6], 2, BLOCKSIZE); /* equal data bytes that are not 0 or 1 */
    REQUIRE(stops(&frame, unset));
    for (k = 0; k < 3; k++) {
        PakAddress field;
        frame = base;
        field.value = others[k];
        bytes[port + 4] = field.bytes[0], bytes[port + 5] = field.bytes[1];
        REQUIRE(stops(&frame, unset));
    }
    /* The whole motor command at another place: with 0xFF before it, so that the status byte is its end mark, */
    memset(bytes, 0xFF, sizeof(frame));
    memcpy(&bytes[23], (u8 *)&base + port, 41);
    REQUIRE(stops(&frame, 62));
    /* and on channel 5, which has no controller */
    memset(bytes, 0, sizeof(frame));
    memcpy(&bytes[5], (u8 *)&base + port, 41);
    REQUIRE(stops(&frame, 44));
    /* no command before the byte */
    memset(bytes, 0xFF, sizeof(frame));
    bytes[39] = 0x20;
    bytes[40] = 0xFE;
    REQUIRE(stops(&frame, 39));
}

int main(void) {
    OSContStatus status[MAXCONTROLLERS];
    OSPfs paks[MAXCONTROLLERS];
    const u32 all[4] = {0, 0, 0, 0};
    const u32 port1Gone[4] = {PORT_LIVE_PAD_ABSENT, 0, 0, 0};
    int i;

    channel();
    /* Without PORT_LIVE_PAKS: no pak, and a read sends no motor byte (port/tests/test_live_pads.c). */
    setenv("PORT_LIVE_PADS", "0x3", 1);
    unsetenv("PORT_LIVE_PAKS");
    REQUIRE(boot(status) == 0x3);
    for (i = 0; i < MAXCONTROLLERS; i++) REQUIRE(status[i].status == 0);
    REQUIRE(osMotorInit(NULL, &paks[0], 0) != 0);
    REQUIRE(exchange(all, 0) == -1);
    REQUIRE(pending() == 0);

    /* With the mask 0x1: port 1's controller has a pak. padinit.c sees CONT_CARD_ON, osPfsInit finds no file system
       on it (PFS_ERR_ID_FATAL), and osMotorInit finds a Rumble Pak. Port 2 answers with no pak. */
    setenv("PORT_LIVE_PAKS", "1", 1);
    REQUIRE(boot(status) == 0x3);
    REQUIRE(status[0].status == CONT_CARD_ON && status[1].status == 0);
    REQUIRE(osPfsInit(NULL, &paks[0], 0) == PFS_ERR_ID_FATAL);
    REQUIRE(osPfsInit(NULL, &paks[1], 1) == PFS_ERR_NOPACK);
    REQUIRE(osMotorInit(NULL, &paks[0], 0) == 0);
    REQUIRE(osMotorInit(NULL, &paks[1], 1) != 0);
    REQUIRE(exchange(all, 1) == 0x0);

    /* The motor: on after osMotorStart, off after osMotorStop. Each read sends the motors first. */
    REQUIRE(osMotorStart(&paks[0]) == 0);
    REQUIRE(exchange(all, 1) == 0x1);
    REQUIRE(exchange(all, 1) == 0x1);
    REQUIRE(osMotorStop(&paks[0]) == 0);
    REQUIRE(exchange(all, 1) == 0x0);
    REQUIRE(osMotorStart(&paks[0]) == 0);

    /* A controller that does not answer takes its pak with it: the motor stops, and the pak calls fail. */
    REQUIRE(exchange(port1Gone, 1) == 0x1); /* the motors of this read went out before its words */
    REQUIRE(exchange(port1Gone, 1) == 0x0);
    REQUIRE(osMotorStart(&paks[0]) != 0);
    REQUIRE(osMotorInit(NULL, &paks[0], 0) != 0);
    REQUIRE(exchange(port1Gone, 1) == 0x0);
    /* It answers again with its pak, as gRumbleRedetect finds at a level start (padread.c). */
    REQUIRE(exchange(all, 1) == 0x0);
    REQUIRE(osMotorInit(NULL, &paks[0], 0) == 0);
    REQUIRE(osMotorStart(&paks[0]) == 0);
    REQUIRE(exchange(all, 1) == 0x1);
    REQUIRE(osMotorStop(&paks[0]) == 0);
    REQUIRE(exchange(all, 1) == 0x0);

    /* Four paks: each channel has its own motor bit. */
    setenv("PORT_LIVE_PADS", "0xF", 1);
    setenv("PORT_LIVE_PAKS", "0xF", 1);
    REQUIRE(boot(status) == 0xF);
    for (i = 0; i < MAXCONTROLLERS; i++) {
        REQUIRE(status[i].status == CONT_CARD_ON);
        REQUIRE(osMotorInit(NULL, &paks[i], i) == 0);
    }
    REQUIRE(osMotorStart(&paks[1]) == 0 && osMotorStart(&paks[3]) == 0);
    REQUIRE(exchange(all, 1) == 0xA);
    REQUIRE(osMotorStop(&paks[1]) == 0 && osMotorStop(&paks[3]) == 0);
    REQUIRE(exchange(all, 1) == 0x0);
    for (i = 0; i < MAXCONTROLLERS; i++) {
        overruns(i, &_MotorStartData[i]);
        overruns(i, &_MotorStopData[i]);
        motorPadding(i, &paks[i], all);
    }
    REQUIRE(pending() == 0);

    /* Masks that the launcher never sends: a pak without a controller at boot, more than four ports, no pad mask, no
       port (the launcher leaves the variable out). */
    refused("0x3", "0x4");
    refused("0xF", "16");
    refused(NULL, "1");
    refused("1", "x");
    refused("1", "0");
    /* Only a whole number, as the boot mask: no trailing text, no value that wraps. */
    refused("1", "1junk");
    refused("1", "4294967297");
    refused("1", "");

    /* A strict replay hides PORT_LIVE_PAKS (host_getenv): no pak, as the reference has none. */
    setenv("PORT_ORACLE_REPLAY", "reference.orc", 1);
    REQUIRE(boot(status) == 0x1);
    for (i = 0; i < MAXCONTROLLERS; i++) REQUIRE(status[i].status == 0);
    REQUIRE(osMotorInit(NULL, &paks[0], 0) != 0);
    unsetenv("PORT_ORACLE_REPLAY");

    printf("live paks: the pak mask gives Rumble Paks to the game's motor calls, and each read sends the motors\n");
    return 0;
}
