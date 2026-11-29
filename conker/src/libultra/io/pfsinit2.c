/*
 * Project-owned: upstream ultralib's src/io/pfsinit.c at e24c836796, changed to match the 2.0G code of
 * the ROM: osPfsInit does not set pfs->activebank, and the file defines __osPfsGetStatus (written from
 * the ROM's code at 0x27714; upstream has only a later form, which asks one channel, in its own file
 * io/pfsgetstatus.c).
 */
#include "PR/os_internal.h"
#include "PRinternal/controller.h"
#include "PRinternal/siint.h"

s32 osPfsInit(OSMesgQueue* queue, OSPfs* pfs, int channel) {
    s32 ret = 0;

    __osSiGetAccess();
    ret = __osPfsGetStatus(queue, channel);
    __osSiRelAccess();

    if (ret != 0) {
        return ret;
    }

    pfs->queue = queue;
    pfs->channel = channel;
    pfs->status = 0;
    ERRCK(__osGetId(pfs));

    ret = osPfsChecker(pfs);
    pfs->status |= PFS_INITIALIZED;
    return ret;
}

// 2.0G: ask every channel for its status and judge the pack in this one.
s32 __osPfsGetStatus(OSMesgQueue* queue, int channel) {
    s32 ret = 0;
    OSMesg dummy;
    u8 pattern;
    OSContStatus data[MAXCONTROLLERS];

    __osPfsRequestData(CONT_CMD_REQUEST_STATUS);
    ret = __osSiRawStartDma(OS_WRITE, &__osPfsPifRam);
    osRecvMesg(queue, &dummy, OS_MESG_BLOCK);
    ret = __osSiRawStartDma(OS_READ, &__osPfsPifRam);
    osRecvMesg(queue, &dummy, OS_MESG_BLOCK);
    __osPfsGetInitData(&pattern, data);

    if ((data[channel].status & CONT_CARD_ON) && (data[channel].status & CONT_CARD_PULL)) {
        return PFS_ERR_NEW_PACK;
    }

    if (data[channel].errno || !(data[channel].status & CONT_CARD_ON)) {
        return PFS_ERR_NOPACK;
    }

    if (data[channel].status & CONT_ADDR_CRC_ER) {
        return PFS_ERR_CONTRFAIL;
    }

    return ret;
}
