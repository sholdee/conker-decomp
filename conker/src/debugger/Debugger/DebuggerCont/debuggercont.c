#include <ultra64.h>

#include "conker/debugger.h"
#include "controller.h"
#include "version.h"

s32 debugger_contStartReadData(void)
{
  s32 ret;
  s32 count;
  s32 count2;
  u32 end;
  s32 *ptr;
  if (__osContLastCmd != 1)
  {
    debugger_packReadData();
    debugger_siRawStartDma(1, &__osContPifRam);
    count = 0;
    end = osGetCount() + 0x30D40;
    if (osGetCount() < end)
    {
      do
      {
        count = debugger_returnArg(count);
      }
      while (osGetCount() < end);
    }
    debugger_returnArg(count);
  }
  /* matching: the do must start on the line of the pointer's initialization (IDO schedules the
   * loop by line number) */
  ptr = (s32 *)&__osContPifRam; do {
    *(ptr++) = 0xFF;
  }
  while ((u32)ptr < (u32)&__osContLastCmd);
  /* matching: __osContPifRam.pifstatus, spelled through the next symbol of controller.c's .bss (__osContLastCmd
   * follows it): with __osContPifRam itself IDO keeps its address in a register across the call */
  ((u32 *)&__osContLastCmd)[-1] = 0;
  ret = debugger_siRawStartDma(0, &__osContPifRam);
  __osContLastCmd = 1;
  count2 = 0;
  end = osGetCount() + 0xC3500;
  if (osGetCount() < end)
  {
    do
    {
      count2 = debugger_returnArg(count2);
    }
    while (osGetCount() < end);
  }
  debugger_returnArg(count2);
  return ret;
}

void debugger_contGetReadData(OSContPad *data)
{
  u8 *ptr;
  __OSContReadFormat readformat;
  s32 i;

  ptr = (u8 *)&__osContPifRam;
  i = 0;
  if (__osMaxControllers > 0)
  {
    do
    {
      readformat = *(__OSContReadFormat *)ptr;
      data->errno = (readformat.rxsize & CHNL_ERR_MASK) >> 4;
      if (data->errno == 0)
      {
        data->button = readformat.button;
        data->stick_x = readformat.stick_x;
        data->stick_y = readformat.stick_y;
      }
      i++;
      ptr += sizeof(__OSContReadFormat);
      data++;
    }
    while (i < __osMaxControllers);
  }
}
// __osPackReadData
void debugger_packReadData(void)
{
  u8 *ptr;
  __OSContReadFormat readformat;
  s32 i;

  ptr = (u8 *)&__osContPifRam;
  for (i = 0; i < ARRLEN(__osContPifRam.ramarray) + 1; i++)
  {
    __osContPifRam.ramarray[i] = 0;
  }
  __osContPifRam.pifstatus = 1;

  readformat.dummy = 0xFF;
  readformat.txsize = 1;
  readformat.rxsize = 4;
  readformat.cmd = 1;
  readformat.button = 0xFFFF;
  readformat.stick_x = -1;
  readformat.stick_y = -1;

  for (i = 0; i < __osMaxControllers; i++)
  {
    *(__OSContReadFormat *)ptr = readformat;
    ptr += sizeof(__OSContReadFormat);
  }
  *ptr = 0xFE;
}

// another __osSiDeviceBusy function
s32 debugger_siDeviceBusy()
{
    register u32 stat = IO_READ(SI_STATUS_REG);
    if (stat & (SI_STATUS_DMA_BUSY | SI_STATUS_RD_BUSY))
        return 1;
    return 0;
}

// very similar to __osSiRawStartDma
s32 debugger_siRawStartDma(s32 direction, void *dramAddr) {
    if ((s32)dramAddr & 3) { // what is this checking?
        return -1;
    }
    if (debugger_siDeviceBusy()) {
        return -1;
    }

    if (direction == OS_WRITE) {
        osWritebackDCache(dramAddr, 64);
    }

    IO_WRITE(SI_DRAM_ADDR_REG, osVirtualToPhysical(dramAddr));

    if (direction == OS_READ) {
        IO_WRITE(SI_PIF_ADDR_RD64B_REG, 0x1FC007C0);
    } else {
        IO_WRITE(SI_PIF_ADDR_WR64B_REG, 0x1FC007C0);
    }
    if (direction == OS_READ) {
        osInvalDCache(dramAddr, 64);
    }

    return 0;
}

void func_16001A64(void) {
}

#if VERSION == VERSION_DEBUG
extern void (*D_debug_1600AE00[])(void *addr, s32 y); /* debug: the struct dumpers, by type */
extern char *D_debug_1600AE4C[];                      /* debug: the struct type names */

/* Debug: dumps the struct at addr with the dumper of its type from text row y, under its type name if showName. */
void func_debug_16003620(void *addr, s32 type, s32 y, s32 showName) {
    if (((u32)addr & 3) || ((u32)addr < 0x80000000) || ((u32)addr > 0x80800000)) {
        debugger_printText(0, "ERROR: struct addr is invalid!");
        return;
    }
    if (showName) {
        debugger_setTextColor(0, 0xFF, 0);
        debugger_printText(12, D_debug_1600AE4C[type]);
    }
    gDebuggerFirstRow = 2;
    debugger_setTextColor(0xFF, 0xFF, 0xFF);
    D_debug_1600AE00[type](addr, y);
    gDebuggerFirstRow = 0;
}
#endif

#if VERSION >= VERSION_US
s32 debugger_isBadFloat(f32 arg0) {
    s32 tmp = *(s32*) &arg0;

    if ((tmp * 2) == 0) {
        return 0;
    }
    tmp = (tmp & 0x7F800000) >> 0x17;
    if ((tmp <= 0) || (tmp >= 255)) {
        return 1;
    }
    return 0;
}
#else
/* Debug: 1 unless addr is a word-aligned address in the first 8 MB of KSEG0 (func_debug_1600898C's heap walk). */
s32 func_debug_16008954(u32 addr) {
    if ((addr & 3) || (addr < 0x80000000) || (addr > 0x80800000)) {
        return 1;
    }
    return 0;
}
#endif
