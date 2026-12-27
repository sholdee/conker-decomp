/* Record free play at the oracle's STATE boundary without replaying a
   message, changing gFrameTicks or enabling either option in a replay. */
#include <ultra64.h>
#include "port/host.h"

extern OSMesgQueue gGameMesgQueue;
extern s32 gTotalTicks;
extern const unsigned port_stateCount;
extern u32 port_stateValues[], port_stateMasks[];
void port_stateRead(u32 *values, u32 *masks);
void __real_port_beforeRecv(OSMesgQueue *mq, s32 flag);
void __real_port_afterRecv(OSMesgQueue *mq, OSMesg msg);

static int last = -1;
static s32 ticks;

void __wrap_port_afterRecv(OSMesgQueue *mq, OSMesg msg) {
    __real_port_afterRecv(mq, msg);
    if (mq == &gGameMesgQueue) last = *(s16 *)msg;
}

static void writeWords(const u32 *words, unsigned count) {
    static int fd = -1;
    if (fd < 0) {
        const char *path = host_getenv("PORT_STATE_LOG");
        if (!path || (fd = host_fileOpen(path, 1)) < 0) port_fatal("cannot open PORT_STATE_LOG");
    }
    unsigned bytes = count * sizeof(*words);
    if (host_fileWrite(fd, words, bytes) != (int)bytes) port_fatal("short STATE write");
}

void __wrap_port_beforeRecv(OSMesgQueue *mq, s32 flag) {
    static unsigned frame;
    if (mq == &gGameMesgQueue) {
        if (last == 1) {
            u32 header[] = {frame++, 0, ticks != gTotalTicks};
            port_stateRead(port_stateValues, port_stateMasks);
            writeWords(header, 3);
            writeWords(port_stateValues, port_stateCount);
            writeWords(port_stateMasks, (port_stateCount + 31) / 32);
        }
        if (last == -1 || last == 1) ticks = gTotalTicks;
    }
    __real_port_beforeRecv(mq, flag);
}
