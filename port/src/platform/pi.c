/*
 * The SDK's parallel interface (cartridge ROM reads), for the host. Written from the libultra manual pages
 * of osCreatePiManager, osPiStartDma and osPiReadIo. The user's ROM is mapped at PORT_ROM_BASE in host form
 * (port/src/data/rom.c): the parts that the converters know are in host byte order, the rest is as in the ROM.
 * A DMA copies at once and sends its message: there is no PI manager thread, and the PI is never busy.
 */
#include <ultra64.h>

#include "port/convert.h"
#include "port/host.h"
#include "port/memory.h"
#include "port/os.h"
#include "port/rom.h"

static OSMesgQueue *gPiCmdQueue;

void osCreatePiManager(OSPri pri, OSMesgQueue *cmdQ, OSMesg *cmdBuf, s32 cmdMsgCnt) {
    (void)pri;
    (void)cmdBuf;
    (void)cmdMsgCnt;
    gPiCmdQueue = cmdQ;
}

/* The audio bank's data (bank 0x17, file 1; docs/formats/audio.md) holds the instrument and sound blobs that
   audio_fetchBank reads with this DMA. port/src/data/convert_audio.c converts each blob that the bank file references
   at load. A DMA from that file that does not start at such a blob stops by name. */
static void checkBankData(u32 devAddr, u32 nbytes) {
    unsigned size, file = port_romFile(0x17, 1, &size), off = devAddr & 0x0FFFFFFFu;
    if (off >= file && off < file + size && !port_bankBlobConverted(off)) {
        port_fatal("check: osPiStartDma: bank data: a DMA of 0x%X bytes from ROM 0x%X (bank 0x17 file 1 +0x%X) does"
                   " not start at a blob that the bank file references", (unsigned)nbytes, off, off - file);
    }
}

s32 osPiStartDma(OSIoMesg *mb, s32 priority, s32 direction, u32 devAddr, void *vAddr, u32 nbytes, OSMesgQueue *mq) {
    (void)priority;
    if (direction != OS_READ) {
        port_fatal("osPiStartDma: a write to the cartridge (0x%08X)", (unsigned)devAddr);
    }
    checkBankData(devAddr, nbytes);
    port_heapCheck("osPiStartDma, before");
    port_romCopy(vAddr, devAddr, nbytes);
    port_heapCheck("osPiStartDma, after");
    mb->hdr.type = OS_MESG_TYPE_DMAREAD;
    mb->hdr.pri = (u8)priority;
    mb->hdr.retQueue = mq;
    mb->dramAddr = vAddr;
    mb->devAddr = devAddr;
    mb->size = nbytes;
    if (mq != NULL) {
        osSendMesg(mq, (OSMesg)mb, OS_MESG_NOBLOCK);
    }
    return 0;
}

s32 osPiRawStartDma(s32 direction, u32 devAddr, void *dramAddr, u32 size) {
    if (direction != OS_READ) {
        port_fatal("osPiRawStartDma: a write to the cartridge");
    }
    port_romCopy(dramAddr, devAddr, size);
    return 0;
}

s32 osPiReadIo(u32 devAddr, u32 *data) {
    *data = port_romWord(devAddr);
    return 0;
}

s32 osPiRawReadIo(u32 devAddr, u32 *data) {
    *data = port_romWord(devAddr);
    return 0;
}

u32 osPiGetStatus(void) {
    return 0;
}

void __osPiGetAccess(void) {
}

void __osPiRelAccess(void) {
}
