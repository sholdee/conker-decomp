/*
 * Upstream ultralib's src/io/siacs.c at e24c836796 with one project edit, needed to match: the access
 * queue and its enable flag are extern (the init copy, io/siacs.c, defines them).
 */
#include "PRinternal/macros.h"
#include "PR/os_internal.h"

// The game segment's copy of siacs.c. It shares the access queue and its enable flag with the
// main copy (siacs.c defines them); only the one-slot message buffer is its own (0x800E0D20).
#define SI_Q_BUF_LEN 1
static OSMesg siAccessBuf[SI_Q_BUF_LEN] ALIGNED(0x8);
extern OSMesgQueue __osSiAccessQueue;
extern u32 __osSiAccessQueueEnabled;

void __osSiCreateAccessQueue(void) {
    __osSiAccessQueueEnabled = 1;
    osCreateMesgQueue(&__osSiAccessQueue, siAccessBuf, SI_Q_BUF_LEN);
    osSendMesg(&__osSiAccessQueue, NULL, OS_MESG_NOBLOCK);
}

void __osSiGetAccess(void) {
    OSMesg dummyMesg;
    if (!__osSiAccessQueueEnabled) {
        __osSiCreateAccessQueue();
    }
    osRecvMesg(&__osSiAccessQueue, &dummyMesg, OS_MESG_BLOCK);
}

void __osSiRelAccess(void) {
    osSendMesg(&__osSiAccessQueue, NULL, OS_MESG_NOBLOCK);
}
