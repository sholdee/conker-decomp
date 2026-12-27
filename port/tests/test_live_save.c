/* The game's side of the player's save (port/src/platform/cont.c): the starting image comes from PORT_LIVE_EEPROM, and each
 * written block goes to PORT_LIVE_SAVE_FD as its number and its 8 bytes. A strict replay sends nothing, reads no
 * starting save of the player, and gives the game the same answers.
 *
 * The test builds cont.c itself, with stubs for the rest of the program, and sends it the PIF frames of osEepromRead
 * and osEepromWrite. */
#define _POSIX_C_SOURCE 200809L
#include "../src/platform/cont.c"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>

s32 level, gCurrentTaskId;
u8 gCutsceneStates[1], gFrontEndState, gCheckpointSpawn, gConnectedPads;
Actor movement_obj[1];
static unsigned gEvents;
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
    gEvents++;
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
/* sp.c: the device byte changes of a version 6 movie. This test plays no movie. */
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
        fprintf(stderr, "test_live_save: line %d: %s\n", __LINE__, #x); \
        exit(1); \
    } \
} while (0)

/* One command on channel 4, as the game's osEepromWrite and osEepromRead pack it. */
static void command(const u8 *tx, unsigned sent, u8 *rx, unsigned got) {
    u8 frame[64] = {0};
    memcpy(frame + 4, (u8[]){(u8)sent, (u8)got}, 2);
    memcpy(frame + 6, tx, sent);
    frame[6 + sent + got] = 0xFE;
    frame[63] = 1;
    __osSiRawStartDma(OS_WRITE, frame);
    __osSiRawStartDma(OS_READ, frame);
    REQUIRE(frame[5] == got); /* no error bits */
    memcpy(rx, frame + 6 + sent, got);
}

static void readBlock(u8 block, u8 *data) {
    command((u8[]){0x04, block}, 2, data, 8);
}

static void writeBlock(u8 block, const u8 *data) {
    u8 tx[10] = {0x05, block}, status = 0xFF;
    memcpy(tx + 2, data, 8);
    command(tx, 10, &status, 1);
    REQUIRE(status == 0);
}

static void game(const u8 *start) {
    static const u8 first[8] = {1, 2, 3, 4, 5, 6, 7, 8}, last[8] = {0xFE, 0, 0xFF, 10, 13, 26, 0, 9};
    u8 data[8];
    for (unsigned i = 0; i < 256; i++) {
        readBlock((u8)i, data);
        REQUIRE(!memcmp(data, start + i * 8, 8));
    }
    writeBlock(0, first);
    writeBlock(255, last);
    readBlock(0, data);
    REQUIRE(!memcmp(data, first, 8));
    readBlock(255, data);
    REQUIRE(!memcmp(data, last, 8));
    readBlock(1, data);
    REQUIRE(!memcmp(data, start + 8, 8));
    REQUIRE(gEvents == 2 * (256 + 5));
    exit(0);
}

/* Run the game's side in a child. Return the bytes that it sent. */
static ssize_t run(const u8 *start, u8 *sent, size_t size) {
    int pair[2], status;
    ssize_t total = 0, n;
    char number[16];
    REQUIRE(socketpair(AF_UNIX, SOCK_STREAM, 0, pair) == 0);
    snprintf(number, sizeof(number), "%d", pair[1]);
    setenv("PORT_LIVE_SAVE_FD", number, 1);
    pid_t pid = fork();
    REQUIRE(pid >= 0);
    if (pid == 0) {
        close(pair[0]);
        game(start);
    }
    close(pair[1]);
    while ((n = read(pair[0], sent + total, size - (size_t)total)) > 0) total += n;
    close(pair[0]);
    REQUIRE(waitpid(pid, &status, 0) == pid && status == 0);
    return total;
}

int main(void) {
    static const u8 want[18] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 255, 0xFE, 0, 0xFF, 10, 13, 26, 0, 9};
    char path[] = "test_live_save.XXXXXX";
    u8 image[2048], blank[2048], sent[64];
    int fd = mkstemp(path);
    REQUIRE(fd >= 0);
    for (unsigned i = 0; i < sizeof(image); i++) image[i] = (u8)(i * 7 + i / 8);
    memset(blank, 0xFF, sizeof(blank));
    REQUIRE(write(fd, image, sizeof(image)) == sizeof(image) && close(fd) == 0);

    REQUIRE(run(blank, sent, sizeof(sent)) == sizeof(want) && !memcmp(sent, want, sizeof(want)));
    setenv("PORT_LIVE_EEPROM", path, 1);
    REQUIRE(run(image, sent, sizeof(sent)) == sizeof(want) && !memcmp(sent, want, sizeof(want)));
    setenv("PORT_ORACLE_REPLAY", "reference.orc", 1);
    REQUIRE(run(blank, sent, sizeof(sent)) == 0);
    unlink(path);
    printf("test_live_save: each written block reaches the launcher, and a replay sends none\n");
    return 0;
}
