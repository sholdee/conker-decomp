/*
 * RSP interpreter. See rsp.h for what this is, where it comes from and what it leaves out.
 *
 * Ported from ares, ares/n64/rsp/ (ISC license; copyright and permission notice in rsp.h).
 * Each section names the ares file it follows. The instruction semantics are a line-for-line port of the
 * scalar ("SISD") paths; C++ templates on the element field became an `e` argument.
 */
#include "rsp.h"

typedef uint8_t u8;
typedef int8_t s8;
typedef uint16_t u16;
typedef int16_t s16;
typedef uint32_t u32;
typedef int32_t s32;
typedef uint64_t u64;
typedef int64_t s64;

#if !defined(__BYTE_ORDER__) || __BYTE_ORDER__ != __ORDER_LITTLE_ENDIAN__
#error "RspVec byte indexing assumes a little-endian host (WebAssembly)"
#endif

Rsp rsp;

#define R rsp.r
#define VR rsp.vr
#define DMEM_MASK 0xfffu

/* ---- memory (rsp.hpp: RSP::Writable) ------------------------------------------------------------- */

static inline u8 dmemRead8(u32 a) { return rsp.mem[a & DMEM_MASK]; }
static inline void dmemWrite8(u32 a, u32 v) { rsp.mem[a & DMEM_MASK] = (u8)v; }
static inline u32 dmemRead16(u32 a) { return (u32)dmemRead8(a) << 8 | dmemRead8(a + 1); }
static inline u32 dmemRead32(u32 a) { return dmemRead16(a) << 16 | dmemRead16(a + 2); }
static inline void dmemWrite16(u32 a, u32 v) { dmemWrite8(a, v >> 8); dmemWrite8(a + 1, v); }
static inline void dmemWrite32(u32 a, u32 v) { dmemWrite16(a, v >> 16); dmemWrite16(a + 2, v); }

/* RSP byte i of a vector register (byte 0 is the high byte of element 0). */
#define VB(v, i) ((v)->b[((i) & 15) ^ 1])

/* ---- accumulator (interpreter-vpu.cpp) ------------------------------------------------------------ */

#define ACC_MASK 0xffffffffffffull
#define ACCH(n) ((u16)(rsp.acc[n] >> 32))
#define ACCM(n) ((u16)(rsp.acc[n] >> 16))
#define ACCL(n) ((u16)(rsp.acc[n]))
#define SET_ACC(n, v) (rsp.acc[n] = (u64)(v) & ACC_MASK)
#define SET_ACCL(n, v) (rsp.acc[n] = (rsp.acc[n] & ~0xffffull) | (u16)(v))

static inline u16 accumulatorSaturate(u32 n, int slice, u16 negative, u16 positive) {
  if ((s16)ACCH(n) < 0) {
    if (ACCH(n) != 0xffff) return negative;
    if ((s16)ACCM(n) >= 0) return negative;
  } else {
    if (ACCH(n) != 0x0000) return positive;
    if ((s16)ACCM(n) < 0) return positive;
  }
  return !slice ? ACCL(n) : ACCM(n);
}

static inline s32 sclamp16(s32 x) { return x < -32768 ? -32768 : x > 32767 ? 32767 : x; }

/* r128::operator()(index): the element-select ("broadcast") forms of a vector operand. */
static inline RspVec vte(const RspVec *vt, u32 e) {
  RspVec v = *vt;
  u32 n;
  switch (e) {
    case 0: case 1: break;
    case 2: v.u[1] = v.u[0]; v.u[3] = v.u[2]; v.u[5] = v.u[4]; v.u[7] = v.u[6]; break;
    case 3: v.u[0] = v.u[1]; v.u[2] = v.u[3]; v.u[4] = v.u[5]; v.u[6] = v.u[7]; break;
    case 4: v.u[1] = v.u[2] = v.u[3] = v.u[0]; v.u[5] = v.u[6] = v.u[7] = v.u[4]; break;
    case 5: v.u[0] = v.u[2] = v.u[3] = v.u[1]; v.u[4] = v.u[6] = v.u[7] = v.u[5]; break;
    case 6: v.u[0] = v.u[1] = v.u[3] = v.u[2]; v.u[4] = v.u[5] = v.u[7] = v.u[6]; break;
    case 7: v.u[0] = v.u[1] = v.u[2] = v.u[3]; v.u[4] = v.u[5] = v.u[6] = v.u[7]; break;
    default: {
      u16 x = v.u[e & 7];
      for (n = 0; n < 8; n++) v.u[n] = x;
      break;
    }
  }
  return v;
}

static inline void setFlags(u8 *f, u8 v) {
  u32 n;
  for (n = 0; n < 8; n++) f[n] = v;
}

static inline void vdFromAccl(RspVec *vd) {
  u32 n;
  for (n = 0; n < 8; n++) vd->u[n] = ACCL(n);
}

/* ---- DMA (dma.cpp) -------------------------------------------------------------------------------- */

static inline u8 *spMem(u32 region, u32 address) { return &rsp.mem[(region ? 0x1000 : 0) + (address & 0xfff)]; }

/* Runs the pending transfer to completion. `read`: RDRAM -> SP memory; otherwise SP memory -> RDRAM. */
static void dmaTransfer(int read) {
  RspDmaRegs *c = &rsp.dmaCurrent;
  u32 i, k;
  *c = rsp.dmaPending;
  for (;;) {
    for (i = 0; i <= c->length; i += 8) {
      u32 dram = c->dramAddress & 0xffffff;
      int inRange = rsp.rdram != 0 && dram + 8 <= rsp.rdramSize;
      for (k = 0; k < 8; k++) {
        u8 *p = spMem(c->pbusRegion, c->pbusAddress + k);
        if (read) *p = inRange ? rsp.rdram[dram + k] : 0;
        else if (inRange) rsp.rdram[dram + k] = *p;
      }
      c->dramAddress = (c->dramAddress + 8) & 0xffffff;
      c->pbusAddress = (c->pbusAddress + 8) & 0xfff;
    }
    if (c->count == 0) break;
    c->count -= 1;
    c->dramAddress = (c->dramAddress + c->skip) & 0xffffff;
  }
  c->length = 0xff8;
}

/* ---- SP registers (io.cpp) ------------------------------------------------------------------------ */

uint32_t rsp_status(void) {
  u32 data = 0, n;
  data |= rsp.halted << 0;
  data |= rsp.broken << 1;
  /* bits 2, 3: DMA busy, DMA full. Always 0: transfers complete at the register write. */
  data |= rsp.full << 4;
  data |= rsp.singleStep << 5;
  data |= rsp.interruptOnBreak << 6;
  for (n = 0; n < 8; n++) data |= (u32)rsp.signal[n] << (7 + n);
  return data;
}

/* ---- DP command registers (PR/rcp.h; not from ares, see rsp.h) --------------------------------------- */

/* Hands [dpCurrent, dpEnd) to the sink. The RDP reads whole 64-bit words from RDRAM, or from DMEM
 * when DPC_STATUS has XBUS_DMEM_DMA set. */
static void dpDeliver(void) {
  u32 length;
  if (rsp.dpFreeze || rsp.dpEnd <= rsp.dpCurrent) return;
  length = rsp.dpEnd - rsp.dpCurrent;
  if (rsp.rdpSink) {
    if (rsp.dpXbus) {
      u8 chunk[8];
      u32 i, k;
      for (i = 0; i < length; i += 8) {
        for (k = 0; k < 8; k++) chunk[k] = rsp.mem[(rsp.dpCurrent + i + k) & DMEM_MASK];
        rsp.rdpSink(chunk, 8);
      }
    } else if (rsp.rdram != 0 && rsp.dpEnd <= rsp.rdramSize) {
      rsp.rdpSink(rsp.rdram + rsp.dpCurrent, length);
    }
  }
  rsp.dpCurrent = rsp.dpEnd;
}

static u32 dpRead(u32 address) {
  if (address == 0) return rsp.dpStart;   /* DPC_START */
  if (address == 1) return rsp.dpEnd;     /* DPC_END */
  if (address == 2) return rsp.dpCurrent; /* DPC_CURRENT */
  if (address == 3)                       /* DPC_STATUS: never busy; bit 7 is "command buffer ready" */
    return (u32)rsp.dpXbus << 0 | (u32)rsp.dpFreeze << 1 | (u32)rsp.dpFlush << 2 | 1u << 7;
  return 0; /* DPC_CLOCK, DPC_BUFBUSY, DPC_PIPEBUSY, DPC_TMEM */
}

static void dpWrite(u32 address, u32 data) {
  if (address == 0) rsp.dpStart = rsp.dpCurrent = data & 0xfffff8; /* DPC_START */
  if (address == 1) {                                              /* DPC_END */
    rsp.dpEnd = data & 0xfffff8;
    dpDeliver();
  }
  if (address == 3) { /* DPC_STATUS */
    if (data & 0x01) rsp.dpXbus = 0;
    if (data & 0x02) rsp.dpXbus = 1;
    if (data & 0x04) { rsp.dpFreeze = 0; dpDeliver(); }
    if (data & 0x08) rsp.dpFreeze = 1;
    if (data & 0x10) rsp.dpFlush = 0;
    if (data & 0x20) rsp.dpFlush = 1;
  }
}

uint32_t rsp_ioRead(uint32_t address) {
  u32 data = 0;
  if (address & 8) return dpRead(address & 7);
  address &= 7;
  if (address == 0) data = rsp.dmaCurrent.pbusAddress | rsp.dmaCurrent.pbusRegion << 12; /* SP_PBUS_ADDRESS */
  if (address == 1) data = rsp.dmaCurrent.dramAddress;                                  /* SP_DRAM_ADDRESS */
  if (address == 2 || address == 3)                                                     /* SP_READ/WRITE_LENGTH */
    data = rsp.dmaCurrent.length | rsp.dmaCurrent.count << 12 | rsp.dmaCurrent.skip << 20;
  if (address == 4) data = rsp_status(); /* SP_STATUS */
  /* 5: SP_DMA_FULL, 6: SP_DMA_BUSY: always 0 */
  if (address == 7) { /* SP_SEMAPHORE */
    data = rsp.semaphore;
    rsp.semaphore = 1;
  }
  return data;
}

#define BIT(d, n) (((d) >> (n)) & 1)

void rsp_ioWrite(uint32_t address, uint32_t data) {
  u32 n;
  if (address & 8) {
    dpWrite(address & 7, data);
    return;
  }
  address &= 7;
  if (address == 0) { /* SP_PBUS_ADDRESS */
    rsp.dmaPending.pbusAddress = data & 0xff8;
    rsp.dmaPending.pbusRegion = BIT(data, 12);
  }
  if (address == 1) rsp.dmaPending.dramAddress = data & 0xfffff8; /* SP_DRAM_ADDRESS */
  if (address == 2 || address == 3) {                           /* SP_READ_LENGTH, SP_WRITE_LENGTH */
    rsp.dmaPending.length = data & 0xff8;
    rsp.dmaPending.count = (data >> 12) & 0xff;
    rsp.dmaPending.skip = (data >> 20) & 0xff8;
    dmaTransfer(address == 2);
  }
  if (address == 4) { /* SP_STATUS */
    if (BIT(data, 0) && !BIT(data, 1)) rsp.halted = 0;
    if (BIT(data, 1) && !BIT(data, 0)) rsp.halted = 1;
    if (BIT(data, 2)) rsp.broken = 0;
    /* bits 3, 4: clear / raise the SP interrupt (no MI here) */
    if (BIT(data, 5) && !BIT(data, 6)) rsp.singleStep = 0;
    if (BIT(data, 6) && !BIT(data, 5)) rsp.singleStep = 1;
    if (BIT(data, 7) && !BIT(data, 8)) rsp.interruptOnBreak = 0;
    if (BIT(data, 8) && !BIT(data, 7)) rsp.interruptOnBreak = 1;
    for (n = 0; n < 8; n++) {
      if (BIT(data, 9 + n * 2) && !BIT(data, 10 + n * 2)) rsp.signal[n] = 0;
      if (BIT(data, 10 + n * 2) && !BIT(data, 9 + n * 2)) rsp.signal[n] = 1;
    }
  }
  if (address == 7) rsp.semaphore = 0; /* SP_SEMAPHORE */
}

/* ---- vector loads and stores (interpreter-vpu.cpp) ------------------------------------------------ */

static void opLWC2(u32 op) {
  u32 e = (op >> 7) & 15;
  u32 vtn = (op >> 16) & 31;
  RspVec *vt = &VR[vtn];
  u32 rs = R[(op >> 21) & 31];
  s32 imm = (s32)(op << 25) >> 25; /* 7-bit signed */
  u32 address, start, end, offset, index;

  switch ((op >> 11) & 31) {
    case 0x00: /* LBV */
      address = rs + imm;
      VB(vt, e) = dmemRead8(address);
      break;
    case 0x01: /* LSV */
      address = rs + imm * 2;
      start = e;
      end = start + 2 < 16 ? start + 2 : 16;
      for (offset = start; offset < end; offset++) VB(vt, offset) = dmemRead8(address++);
      break;
    case 0x02: /* LLV */
      address = rs + imm * 4;
      start = e;
      end = start + 4 < 16 ? start + 4 : 16;
      for (offset = start; offset < end; offset++) VB(vt, offset) = dmemRead8(address++);
      break;
    case 0x03: /* LDV */
      address = rs + imm * 8;
      start = e;
      end = start + 8 < 16 ? start + 8 : 16;
      for (offset = start; offset < end; offset++) VB(vt, offset) = dmemRead8(address++);
      break;
    case 0x04: /* LQV */
      address = rs + imm * 16;
      start = e;
      end = 16 + e - (address & 15);
      if (end > 16) end = 16;
      for (offset = start; offset < end; offset++) VB(vt, offset) = dmemRead8(address++);
      break;
    case 0x05: /* LRV */
      address = rs + imm * 16;
      index = e;
      start = 16 - ((address & 15) - index);
      address &= ~15u;
      for (offset = start; offset < 16; offset++) VB(vt, offset) = dmemRead8(address++);
      break;
    case 0x06: /* LPV */
      address = rs + imm * 8;
      index = (address & 7) - e;
      address &= ~7u;
      for (offset = 0; offset < 8; offset++) vt->u[offset] = (u16)(dmemRead8(address + ((index + offset) & 15)) << 8);
      break;
    case 0x07: /* LUV */
      address = rs + imm * 8;
      index = (address & 7) - e;
      address &= ~7u;
      for (offset = 0; offset < 8; offset++) vt->u[offset] = (u16)(dmemRead8(address + ((index + offset) & 15)) << 7);
      break;
    case 0x08: /* LHV */
      address = rs + imm * 16;
      index = (address & 7) - e;
      address &= ~7u;
      for (offset = 0; offset < 8; offset++) vt->u[offset] = (u16)(dmemRead8(address + ((index + offset * 2) & 15)) << 7);
      break;
    case 0x09: { /* LFV */
      RspVec tmp;
      address = rs + imm * 16;
      index = (address & 7) - e;
      address &= ~7u;
      start = e;
      end = start + 8 < 16 ? start + 8 : 16;
      for (offset = 0; offset < 4; offset++) {
        tmp.u[offset + 0] = (u16)(dmemRead8(address + ((index + offset * 4 + 0) & 15)) << 7);
        tmp.u[offset + 4] = (u16)(dmemRead8(address + ((index + offset * 4 + 8) & 15)) << 7);
      }
      for (offset = start; offset < end; offset++) VB(vt, offset) = VB(&tmp, offset);
      break;
    }
    case 0x0b: { /* LTV */
      u32 begin, vtbase, vtoff, i;
      address = rs + imm * 16;
      begin = address & ~7u;
      address = begin + ((e + (address & 8)) & 15);
      vtbase = vtn & ~7u;
      vtoff = e >> 1;
      for (i = 0; i < 8; i++) {
        VB(&VR[vtbase + vtoff], i * 2 + 0) = dmemRead8(address++);
        if (address == begin + 16) address = begin;
        VB(&VR[vtbase + vtoff], i * 2 + 1) = dmemRead8(address++);
        if (address == begin + 16) address = begin;
        vtoff = (vtoff + 1) & 7;
      }
      break;
    }
    default: /* 0x0a LWV: not present on the N64 RSP */
      break;
  }
}

static void opSWC2(u32 op) {
  u32 e = (op >> 7) & 15;
  u32 vtn = (op >> 16) & 31;
  const RspVec *vt = &VR[vtn];
  u32 rs = R[(op >> 21) & 31];
  s32 imm = (s32)(op << 25) >> 25;
  u32 address, start, end, offset, index, base;

  switch ((op >> 11) & 31) {
    case 0x00: /* SBV */
      address = rs + imm;
      dmemWrite8(address, VB(vt, e));
      break;
    case 0x01: /* SSV */
      address = rs + imm * 2;
      for (offset = e; offset < e + 2; offset++) dmemWrite8(address++, VB(vt, offset));
      break;
    case 0x02: /* SLV */
      address = rs + imm * 4;
      for (offset = e; offset < e + 4; offset++) dmemWrite8(address++, VB(vt, offset));
      break;
    case 0x03: /* SDV */
      address = rs + imm * 8;
      for (offset = e; offset < e + 8; offset++) dmemWrite8(address++, VB(vt, offset));
      break;
    case 0x04: /* SQV */
      address = rs + imm * 16;
      start = e;
      end = start + (16 - (address & 15));
      for (offset = start; offset < end; offset++) dmemWrite8(address++, VB(vt, offset));
      break;
    case 0x05: /* SRV */
      address = rs + imm * 16;
      start = e;
      end = start + (address & 15);
      base = 16 - (address & 15);
      address &= ~15u;
      for (offset = start; offset < end; offset++) dmemWrite8(address++, VB(vt, offset + base));
      break;
    case 0x06: /* SPV */
      address = rs + imm * 8;
      for (offset = e; offset < e + 8; offset++) {
        if ((offset & 15) < 8) dmemWrite8(address++, VB(vt, (offset & 7) << 1));
        else dmemWrite8(address++, vt->u[offset & 7] >> 7);
      }
      break;
    case 0x07: /* SUV */
      address = rs + imm * 8;
      for (offset = e; offset < e + 8; offset++) {
        if ((offset & 15) < 8) dmemWrite8(address++, vt->u[offset & 7] >> 7);
        else dmemWrite8(address++, VB(vt, (offset & 7) << 1));
      }
      break;
    case 0x08: /* SHV */
      address = rs + imm * 16;
      index = address & 7;
      address &= ~7u;
      for (offset = 0; offset < 8; offset++) {
        u32 byte = e + offset * 2;
        u32 value = (u32)VB(vt, byte + 0) << 1 | VB(vt, byte + 1) >> 7;
        dmemWrite8(address + ((index + offset * 2) & 15), value);
      }
      break;
    case 0x09: { /* SFV */
      static const s8 order[16][4] = {
        {0, 1, 2, 3}, {6, 7, 4, 5}, {-1, -1, -1, -1}, {-1, -1, -1, -1}, {1, 2, 3, 0}, {7, 4, 5, 6}, {-1, -1, -1, -1},
        {-1, -1, -1, -1}, {4, 5, 6, 7}, {-1, -1, -1, -1}, {-1, -1, -1, -1}, {3, 0, 1, 2}, {5, 6, 7, 4}, {-1, -1, -1, -1},
        {-1, -1, -1, -1}, {0, 1, 2, 3},
      };
      address = rs + imm * 16;
      base = address & 7;
      address &= ~7u;
      for (offset = 0; offset < 4; offset++) {
        s32 el = order[e][offset];
        dmemWrite8(address + ((base + offset * 4) & 15), el < 0 ? 0 : vt->u[el] >> 7);
      }
      break;
    }
    case 0x0a: /* SWV */
      address = rs + imm * 16;
      start = e;
      end = start + 16;
      base = address & 7;
      address &= ~7u;
      for (offset = start; offset < end; offset++) dmemWrite8(address + (base++ & 15), VB(vt, offset));
      break;
    case 0x0b: { /* STV */
      u32 element;
      address = rs + imm * 16;
      start = vtn & ~7u;
      end = start + 8;
      element = 16 - (e & ~1u);
      base = (address & 7) - (e & ~1u);
      address &= ~7u;
      for (offset = start; offset < end; offset++) {
        dmemWrite8(address + (base++ & 15), VB(&VR[offset], element++));
        dmemWrite8(address + (base++ & 15), VB(&VR[offset], element++));
      }
      break;
    }
    default:
      break;
  }
}

/* ---- vector computational instructions (interpreter-vpu.cpp) -------------------------------------- */

static inline u32 countLeadingZeros(u32 value) { return (u32)__builtin_clz(value); }

static void opVRCP(RspVec *vd, u32 de, const RspVec *vt, u32 e, int L) {
  s32 result = 0;
  u32 n;
  s32 input = L && rsp.divdp ? (s32)((u32)(u16)rsp.divin << 16 | vt->u[e & 7]) : (s32)(s16)vt->u[e & 7];
  s32 mask = input >> 31;
  s32 data = input ^ mask;
  RspVec t;
  if (input > -32768) data -= mask;
  if (data == 0) {
    result = 0x7fffffff;
  } else if (input == -32768) {
    result = (s32)0xffff0000u;
  } else {
    u32 shift = countLeadingZeros((u32)data);
    u32 index = (u32)((((u64)(u32)data << shift) & 0x7fc00000u) >> 22);
    result = rsp.reciprocals[index];
    result = (0x10000 | result) << 14;
    result = (result >> (31 - shift)) ^ mask;
  }
  rsp.divdp = 0;
  rsp.divout = (s16)(result >> 16);
  t = vte(vt, e);
  for (n = 0; n < 8; n++) SET_ACCL(n, t.u[n]);
  vd->u[de] = (u16)result;
}

static void opVRSQ(RspVec *vd, u32 de, const RspVec *vt, u32 e, int L) {
  s32 result = 0;
  u32 n;
  s32 input = L && rsp.divdp ? (s32)((u32)(u16)rsp.divin << 16 | vt->u[e & 7]) : (s32)(s16)vt->u[e & 7];
  s32 mask = input >> 31;
  s32 data = input ^ mask;
  RspVec t;
  if (input > -32768) data -= mask;
  if (data == 0) {
    result = 0x7fffffff;
  } else if (input == -32768) {
    result = (s32)0xffff0000u;
  } else {
    u32 shift = countLeadingZeros((u32)data);
    u32 index = (u32)((((u64)(u32)data << shift) & 0x7fc00000u) >> 22);
    result = rsp.inverseSquareRoots[(index & 0x1fe) | (shift & 1)];
    result = (0x10000 | result) << 14;
    result = (result >> ((31 - shift) >> 1)) ^ mask;
  }
  rsp.divdp = 0;
  rsp.divout = (s16)(result >> 16);
  t = vte(vt, e);
  for (n = 0; n < 8; n++) SET_ACCL(n, t.u[n]);
  vd->u[de] = (u16)result;
}

/* VRCPH and VRSQH */
static void opVDIVH(RspVec *vd, u32 de, const RspVec *vt, u32 e) {
  RspVec t = vte(vt, e);
  u32 n;
  for (n = 0; n < 8; n++) SET_ACCL(n, t.u[n]);
  rsp.divdp = 1;
  rsp.divin = (s16)vt->u[e & 7];
  vd->u[de] = (u16)rsp.divout;
}

/* VRNDP (D = 1) and VRNDN (D = 0) */
static void opVRND(RspVec *vd, u32 vs, const RspVec *vt, u32 e, int D) {
  RspVec t = vte(vt, e);
  u32 n;
  for (n = 0; n < 8; n++) {
    s32 product = t.s[n];
    s64 acc;
    if (vs & 1) product = (s32)((u32)product << 16);
    acc = (s64)(rsp.acc[n] << 16) >> 16; /* sign-extend 48 bits */
    if (D == 0 && acc < 0) acc = (s64)((u64)(acc + product) << 16) >> 16;
    if (D == 1 && acc >= 0) acc = (s64)((u64)(acc + product) << 16) >> 16;
    SET_ACC(n, acc);
    vd->u[n] = (u16)sclamp16((s32)(acc >> 16)); /* acc >> 16 fits 32 bits: acc is 48 bits, sign-extended */
  }
}

static void opCOP2(u32 op) {
  u32 rsf = (op >> 21) & 31;
  u32 n;

  if (rsf < 0x10) {
    u32 e = (op >> 7) & 15;
    u32 rt = (op >> 16) & 31;
    u32 rd = (op >> 11) & 31;
    RspVec *vs = &VR[rd];
    switch (rsf) {
      case 0x00: { /* MFC2 */
        u32 hi = VB(vs, e), lo = VB(vs, e + 1);
        if (rt) R[rt] = (u32)(s32)(s16)(hi << 8 | lo);
        break;
      }
      case 0x02: { /* CFC2 */
        const u8 *hi = 0, *lo;
        u32 v = 0;
        switch (rd & 3) {
          case 0: hi = rsp.vcoh; lo = rsp.vcol; break;
          case 1: hi = rsp.vcch; lo = rsp.vccl; break;
          default: lo = rsp.vce; break;
        }
        for (n = 0; n < 8; n++) {
          v |= (u32)(lo[n] != 0) << n;
          if (hi) v |= (u32)(hi[n] != 0) << (8 + n);
        }
        if (rt) R[rt] = (u32)(s32)(s16)v;
        break;
      }
      case 0x04: /* MTC2 */
        VB(vs, e) = (u8)(R[rt] >> 8);
        if (e != 15) VB(vs, e + 1) = (u8)R[rt];
        break;
      case 0x06: { /* CTC2 */
        u8 *hi = 0, *lo;
        switch (rd & 3) {
          case 0: hi = rsp.vcoh; lo = rsp.vcol; break;
          case 1: hi = rsp.vcch; lo = rsp.vccl; break;
          default: lo = rsp.vce; break;
        }
        for (n = 0; n < 8; n++) {
          lo[n] = (R[rt] >> n) & 1;
          if (hi) hi[n] = (R[rt] >> (8 + n)) & 1;
        }
        break;
      }
      default:
        break;
    }
    return;
  }

  {
    u32 e = (op >> 21) & 15;
    RspVec *vd = &VR[(op >> 6) & 31];
    u32 vsn = (op >> 11) & 31;
    const RspVec *vs = &VR[vsn];
    const RspVec *vt = &VR[(op >> 16) & 31];
    u32 de = (op >> 11) & 7;
    RspVec t;
    u32 fn = op & 0x3f;

    /* Operations that do not use the broadcast operand, or use it in their own way. */
    switch (fn) {
      case 0x02: opVRND(vd, vsn, vt, e, 1); return; /* VRNDP */
      case 0x0a: opVRND(vd, vsn, vt, e, 0); return; /* VRNDN */
      case 0x0b: /* VMACQ */
        for (n = 0; n < 8; n++) {
          s32 product = (s32)((u32)ACCH(n) << 16 | ACCM(n));
          if (product < 0 && !(product & 1 << 5)) product += 32;
          else if (product >= 32 && !(product & 1 << 5)) product -= 32;
          rsp.acc[n] = ((u64)(u32)product << 16 | ACCL(n)) & ACC_MASK;
          vd->u[n] = (u16)(sclamp16(product >> 1) & ~15);
        }
        return;
      case 0x1d: /* VSAR */
        for (n = 0; n < 8; n++) vd->u[n] = e == 8 ? ACCH(n) : e == 9 ? ACCM(n) : e == 10 ? ACCL(n) : 0;
        return;
      case 0x30: opVRCP(vd, de, vt, e, 0); return; /* VRCP */
      case 0x31: opVRCP(vd, de, vt, e, 1); return; /* VRCPL */
      case 0x32: opVDIVH(vd, de, vt, e); return;   /* VRCPH */
      case 0x33: /* VMOV */
        t = vte(vt, e);
        vd->u[de] = t.u[de];
        for (n = 0; n < 8; n++) SET_ACCL(n, t.u[n]);
        return;
      case 0x34: opVRSQ(vd, de, vt, e, 0); return; /* VRSQ */
      case 0x35: opVRSQ(vd, de, vt, e, 1); return; /* VRSQL */
      case 0x36: opVDIVH(vd, de, vt, e); return;   /* VRSQH */
      case 0x37: case 0x3f: return;                /* VNOP, VNULL */
      default: break;
    }

    t = vte(vt, e);
    switch (fn) {
      case 0x00: /* VMULF */
      case 0x01: /* VMULU */
        for (n = 0; n < 8; n++) {
          SET_ACC(n, (s64)vs->s[n] * (s64)t.s[n] * 2 + 0x8000);
          if (fn == 0x00) vd->u[n] = accumulatorSaturate(n, 1, 0x8000, 0x7fff);
          else vd->u[n] = (s16)ACCH(n) < 0 ? 0x0000 : (s16)(ACCH(n) ^ ACCM(n)) < 0 ? 0xffff : ACCM(n);
        }
        break;
      case 0x03: /* VMULQ */
        for (n = 0; n < 8; n++) {
          s32 product = (s32)vs->s[n] * (s32)t.s[n];
          if (product < 0) product += 31; /* round */
          rsp.acc[n] = ((u64)(u32)product << 16) & ACC_MASK;
          vd->u[n] = (u16)(sclamp16(product >> 1) & ~15);
        }
        break;
      case 0x04: /* VMUDL */
        for (n = 0; n < 8; n++) {
          SET_ACC(n, (u16)(((u32)vs->u[n] * (u32)t.u[n]) >> 16));
          vd->u[n] = ACCL(n);
        }
        break;
      case 0x05: /* VMUDM */
        for (n = 0; n < 8; n++) {
          SET_ACC(n, (s64)((s32)vs->s[n] * (s32)t.u[n]));
          vd->u[n] = ACCM(n);
        }
        break;
      case 0x06: /* VMUDN */
        for (n = 0; n < 8; n++) {
          SET_ACC(n, (s64)((s32)vs->u[n] * (s32)t.s[n]));
          vd->u[n] = ACCL(n);
        }
        break;
      case 0x07: /* VMUDH */
        for (n = 0; n < 8; n++) {
          SET_ACC(n, (u64)(s64)((s32)vs->s[n] * (s32)t.s[n]) << 16);
          vd->u[n] = accumulatorSaturate(n, 1, 0x8000, 0x7fff);
        }
        break;
      case 0x08: /* VMACF */
      case 0x09: /* VMACU */
        for (n = 0; n < 8; n++) {
          SET_ACC(n, rsp.acc[n] + (u64)((s64)vs->s[n] * (s64)t.s[n] * 2));
          if (fn == 0x08) vd->u[n] = accumulatorSaturate(n, 1, 0x8000, 0x7fff);
          else vd->u[n] = (s16)ACCH(n) < 0 ? 0x0000 : (ACCH(n) || (s16)ACCM(n) < 0) ? 0xffff : ACCM(n);
        }
        break;
      case 0x0c: /* VMADL */
        for (n = 0; n < 8; n++) {
          SET_ACC(n, rsp.acc[n] + (((u32)vs->u[n] * (u32)t.u[n]) >> 16));
          vd->u[n] = accumulatorSaturate(n, 0, 0x0000, 0xffff);
        }
        break;
      case 0x0d: /* VMADM */
        for (n = 0; n < 8; n++) {
          SET_ACC(n, rsp.acc[n] + (u64)(s64)((s32)vs->s[n] * (s32)t.u[n]));
          vd->u[n] = accumulatorSaturate(n, 1, 0x8000, 0x7fff);
        }
        break;
      case 0x0e: /* VMADN */
        for (n = 0; n < 8; n++) {
          SET_ACC(n, rsp.acc[n] + (u64)(s64)((s32)vs->u[n] * (s32)t.s[n]));
          vd->u[n] = accumulatorSaturate(n, 0, 0x0000, 0xffff);
        }
        break;
      case 0x0f: /* VMADH */
        for (n = 0; n < 8; n++) {
          s32 result = (s32)(u32)(rsp.acc[n] >> 16) + (s32)vs->s[n] * (s32)t.s[n];
          rsp.acc[n] = ((u64)(u32)result << 16 | ACCL(n)) & ACC_MASK;
          vd->u[n] = accumulatorSaturate(n, 1, 0x8000, 0x7fff);
        }
        break;
      case 0x10: /* VADD */
        for (n = 0; n < 8; n++) {
          s32 result = vs->s[n] + t.s[n] + rsp.vcol[n];
          SET_ACCL(n, result);
          vd->s[n] = (s16)sclamp16(result);
        }
        setFlags(rsp.vcol, 0);
        setFlags(rsp.vcoh, 0);
        break;
      case 0x11: /* VSUB */
        for (n = 0; n < 8; n++) {
          s32 result = vs->s[n] - t.s[n] - rsp.vcol[n];
          SET_ACCL(n, result);
          vd->s[n] = (s16)sclamp16(result);
        }
        setFlags(rsp.vcol, 0);
        setFlags(rsp.vcoh, 0);
        break;
      case 0x13: /* VABS */
        for (n = 0; n < 8; n++) {
          if (vs->s[n] < 0) {
            if (t.s[n] == -32768) {
              SET_ACCL(n, 0x8000);
              vd->s[n] = 32767;
            } else {
              SET_ACCL(n, -t.s[n]);
              vd->s[n] = (s16)-t.s[n];
            }
          } else if (vs->s[n] > 0) {
            SET_ACCL(n, t.u[n]);
            vd->u[n] = t.u[n];
          } else {
            SET_ACCL(n, 0);
            vd->u[n] = 0;
          }
        }
        break;
      case 0x14: /* VADDC */
        for (n = 0; n < 8; n++) {
          u32 result = (u32)vs->u[n] + t.u[n];
          SET_ACCL(n, result);
          rsp.vcol[n] = (result >> 16) != 0;
        }
        setFlags(rsp.vcoh, 0);
        vdFromAccl(vd);
        break;
      case 0x15: /* VSUBC */
        for (n = 0; n < 8; n++) {
          u32 result = (u32)vs->u[n] - t.u[n];
          SET_ACCL(n, result);
          rsp.vcol[n] = (result >> 16) != 0;
          rsp.vcoh[n] = result != 0;
        }
        vdFromAccl(vd);
        break;
      case 0x20: /* VLT */
        for (n = 0; n < 8; n++) {
          rsp.vccl[n] = vs->s[n] < t.s[n] || (vs->s[n] == t.s[n] && rsp.vcol[n] && rsp.vcoh[n]);
          SET_ACCL(n, rsp.vccl[n] ? vs->u[n] : t.u[n]);
        }
        setFlags(rsp.vcch, 0);
        setFlags(rsp.vcol, 0);
        setFlags(rsp.vcoh, 0);
        vdFromAccl(vd);
        break;
      case 0x21: /* VEQ */
        for (n = 0; n < 8; n++) {
          rsp.vccl[n] = !rsp.vcoh[n] && vs->u[n] == t.u[n];
          SET_ACCL(n, rsp.vccl[n] ? vs->u[n] : t.u[n]);
        }
        setFlags(rsp.vcch, 0);
        setFlags(rsp.vcol, 0);
        setFlags(rsp.vcoh, 0);
        vdFromAccl(vd);
        break;
      case 0x22: /* VNE */
        for (n = 0; n < 8; n++) {
          rsp.vccl[n] = vs->u[n] != t.u[n] || rsp.vcoh[n];
          SET_ACCL(n, rsp.vccl[n] ? vs->u[n] : t.u[n]);
        }
        setFlags(rsp.vcch, 0);
        setFlags(rsp.vcol, 0);
        setFlags(rsp.vcoh, 0);
        vdFromAccl(vd);
        break;
      case 0x23: /* VGE */
        for (n = 0; n < 8; n++) {
          rsp.vccl[n] = vs->s[n] > t.s[n] || (vs->s[n] == t.s[n] && (!rsp.vcol[n] || !rsp.vcoh[n]));
          SET_ACCL(n, rsp.vccl[n] ? vs->u[n] : t.u[n]);
        }
        setFlags(rsp.vcch, 0);
        setFlags(rsp.vcol, 0);
        setFlags(rsp.vcoh, 0);
        vdFromAccl(vd);
        break;
      case 0x24: /* VCL */
        for (n = 0; n < 8; n++) {
          if (rsp.vcol[n]) {
            if (rsp.vcoh[n]) {
              SET_ACCL(n, rsp.vccl[n] ? (u16)-t.u[n] : vs->u[n]);
            } else {
              u32 full = (u32)vs->u[n] + t.u[n];
              u16 sum = (u16)full;
              int carry = full != sum;
              if (rsp.vce[n]) rsp.vccl[n] = (!sum || !carry);
              else rsp.vccl[n] = (!sum && !carry);
              SET_ACCL(n, rsp.vccl[n] ? (u16)-t.u[n] : vs->u[n]);
            }
          } else {
            if (rsp.vcoh[n]) {
              SET_ACCL(n, rsp.vcch[n] ? t.u[n] : vs->u[n]);
            } else {
              rsp.vcch[n] = (s32)vs->u[n] - (s32)t.u[n] >= 0;
              SET_ACCL(n, rsp.vcch[n] ? t.u[n] : vs->u[n]);
            }
          }
        }
        setFlags(rsp.vcol, 0);
        setFlags(rsp.vcoh, 0);
        setFlags(rsp.vce, 0);
        vdFromAccl(vd);
        break;
      case 0x25: /* VCH */
        for (n = 0; n < 8; n++) {
          if ((vs->s[n] ^ t.s[n]) < 0) {
            s16 result = (s16)(vs->s[n] + t.s[n]);
            SET_ACCL(n, result <= 0 ? (u16)-t.s[n] : vs->u[n]);
            rsp.vccl[n] = result <= 0;
            rsp.vcch[n] = t.s[n] < 0;
            rsp.vcol[n] = 1;
            rsp.vcoh[n] = result != 0 && vs->u[n] != (t.u[n] ^ 0xffff);
            rsp.vce[n] = result == -1;
          } else {
            s16 result = (s16)(vs->s[n] - t.s[n]);
            SET_ACCL(n, result >= 0 ? t.u[n] : vs->u[n]);
            rsp.vccl[n] = t.s[n] < 0;
            rsp.vcch[n] = result >= 0;
            rsp.vcol[n] = 0;
            rsp.vcoh[n] = result != 0 && vs->u[n] != (t.u[n] ^ 0xffff);
            rsp.vce[n] = 0;
          }
        }
        vdFromAccl(vd);
        break;
      case 0x26: /* VCR */
        for (n = 0; n < 8; n++) {
          if ((vs->s[n] ^ t.s[n]) < 0) {
            rsp.vcch[n] = t.s[n] < 0;
            rsp.vccl[n] = vs->s[n] + t.s[n] + 1 <= 0;
            SET_ACCL(n, rsp.vccl[n] ? (u16)~t.u[n] : vs->u[n]);
          } else {
            rsp.vccl[n] = t.s[n] < 0;
            rsp.vcch[n] = vs->s[n] - t.s[n] >= 0;
            SET_ACCL(n, rsp.vcch[n] ? t.u[n] : vs->u[n]);
          }
        }
        setFlags(rsp.vcol, 0);
        setFlags(rsp.vcoh, 0);
        setFlags(rsp.vce, 0);
        vdFromAccl(vd);
        break;
      case 0x27: /* VMRG */
        for (n = 0; n < 8; n++) SET_ACCL(n, rsp.vccl[n] ? vs->u[n] : t.u[n]);
        setFlags(rsp.vcoh, 0);
        setFlags(rsp.vcol, 0);
        vdFromAccl(vd);
        break;
      case 0x28: for (n = 0; n < 8; n++) SET_ACCL(n, vs->u[n] & t.u[n]); vdFromAccl(vd); break;    /* VAND */
      case 0x29: for (n = 0; n < 8; n++) SET_ACCL(n, ~(vs->u[n] & t.u[n])); vdFromAccl(vd); break; /* VNAND */
      case 0x2a: for (n = 0; n < 8; n++) SET_ACCL(n, vs->u[n] | t.u[n]); vdFromAccl(vd); break;    /* VOR */
      case 0x2b: for (n = 0; n < 8; n++) SET_ACCL(n, ~(vs->u[n] | t.u[n])); vdFromAccl(vd); break; /* VNOR */
      case 0x2c: for (n = 0; n < 8; n++) SET_ACCL(n, vs->u[n] ^ t.u[n]); vdFromAccl(vd); break;    /* VXOR */
      case 0x2d: for (n = 0; n < 8; n++) SET_ACCL(n, ~(vs->u[n] ^ t.u[n])); vdFromAccl(vd); break; /* VNXOR */
      default: /* VZERO: the unimplemented slots (VSUT, VADDB, ..., VINSN) */
        for (n = 0; n < 8; n++) {
          s32 result = vs->s[n] + t.s[n];
          SET_ACCL(n, result);
          vd->u[n] = 0;
        }
        break;
    }
  }
}

/* ---- scalar unit (interpreter.cpp, interpreter-ipu.cpp, interpreter-scc.cpp) ---------------------- */

#define TAKE(address) (nnext = (address) & 0xfff)

static inline void execute(void) {
  u32 pc = rsp.pc & 0xffc;
  u32 next = rsp.nextpc;
  u32 nnext = (next + 4) & 0xfff;
  const u8 *ip = &rsp.mem[0x1000 + pc];
  u32 op = (u32)ip[0] << 24 | (u32)ip[1] << 16 | (u32)ip[2] << 8 | ip[3];
  u32 rsn = (op >> 21) & 31, rtn = (op >> 16) & 31, rdn = (op >> 11) & 31, sa = (op >> 6) & 31;
  s32 imm = (s16)op;
  u32 immu = op & 0xffff;
#define RS R[rsn]
#define RT R[rtn]
#define RD R[rdn]
#define BRANCH TAKE(pc + 4 + ((u32)imm << 2))

  switch (op >> 26) {
    case 0x00: /* SPECIAL */
      switch (op & 0x3f) {
        case 0x00: RD = RT << sa; break;                    /* SLL */
        case 0x02: RD = RT >> sa; break;                    /* SRL */
        case 0x03: RD = (u32)((s32)RT >> sa); break;        /* SRA */
        case 0x04: RD = RT << (RS & 31); break;             /* SLLV */
        case 0x06: RD = RT >> (RS & 31); break;             /* SRLV */
        case 0x07: RD = (u32)((s32)RT >> (RS & 31)); break; /* SRAV */
        case 0x08: TAKE(RS); break;                         /* JR */
        case 0x09: {                                        /* JALR */
          u32 target = RS;
          TAKE(target);
          RD = (pc + 8) & 0xfff;
          break;
        }
        case 0x0d: /* BREAK */
          rsp.halted = 1;
          rsp.broken = 1;
          break;
        case 0x20: case 0x21: RD = RS + RT; break; /* ADD, ADDU */
        case 0x22: case 0x23: RD = RS - RT; break; /* SUB, SUBU */
        case 0x24: RD = RS & RT; break;
        case 0x25: RD = RS | RT; break;
        case 0x26: RD = RS ^ RT; break;
        case 0x27: RD = ~(RS | RT); break;
        case 0x2a: RD = (s32)RS < (s32)RT; break; /* SLT */
        case 0x2b: RD = RS < RT; break;           /* SLTU */
        default: RD = RS >> (RS & 31); break;     /* SPECIAL_INVALID: SRLV(rd, rs, rs) */
      }
      break;
    case 0x01: /* REGIMM */
      switch (rtn) {
        case 0x00: if ((s32)RS < 0) BRANCH; break;  /* BLTZ */
        case 0x01: if ((s32)RS >= 0) BRANCH; break; /* BGEZ */
        case 0x10: if ((s32)RS < 0) BRANCH; R[31] = (pc + 8) & 0xfff; break;  /* BLTZAL */
        case 0x11: if ((s32)RS >= 0) BRANCH; R[31] = (pc + 8) & 0xfff; break; /* BGEZAL */
        default: break;
      }
      break;
    case 0x02: TAKE((op & 0x03ffffff) << 2); break;                             /* J */
    case 0x03: R[31] = (pc + 8) & 0xfff; TAKE((op & 0x03ffffff) << 2); break;   /* JAL */
    case 0x04: if (RS == RT) BRANCH; break;       /* BEQ */
    case 0x05: if (RS != RT) BRANCH; break;       /* BNE */
    case 0x06: if ((s32)RS <= 0) BRANCH; break;   /* BLEZ */
    case 0x07: if ((s32)RS > 0) BRANCH; break;    /* BGTZ */
    case 0x08: case 0x09: RT = RS + (u32)imm; break; /* ADDI, ADDIU */
    case 0x0a: RT = (s32)RS < imm; break;         /* SLTI */
    case 0x0b: RT = RS < (u32)imm; break;         /* SLTIU */
    case 0x0c: RT = RS & immu; break;
    case 0x0d: RT = RS | immu; break;
    case 0x0e: RT = RS ^ immu; break;
    case 0x0f: RT = immu << 16; break;            /* LUI */
    case 0x10: /* COP0 */
      if (rsn == 0x00) { /* MFC0 */
        u32 data = rsp_ioRead(rdn & 15);
        if (rtn) RT = data;
      } else if (rsn == 0x04) { /* MTC0 */
        rsp_ioWrite(rdn & 15, RT);
      }
      break;
    case 0x12: opCOP2(op); break;
    case 0x20: RT = (u32)(s32)(s8)dmemRead8(RS + (u32)imm); break;    /* LB */
    case 0x21: RT = (u32)(s32)(s16)dmemRead16(RS + (u32)imm); break;  /* LH */
    case 0x23: case 0x27: RT = dmemRead32(RS + (u32)imm); break;      /* LW, LWU */
    case 0x24: RT = dmemRead8(RS + (u32)imm); break;                  /* LBU */
    case 0x25: RT = dmemRead16(RS + (u32)imm); break;                 /* LHU */
    case 0x28: dmemWrite8(RS + (u32)imm, RT); break;                  /* SB */
    case 0x29: dmemWrite16(RS + (u32)imm, RT); break;                 /* SH */
    case 0x2b: dmemWrite32(RS + (u32)imm, RT); break;                 /* SW */
    case 0x32: opLWC2(op); break;
    case 0x3a: opSWC2(op); break;
    default: break; /* INVALID */
  }
#undef RS
#undef RT
#undef RD
#undef BRANCH
  R[0] = 0;
  rsp.pc = next;
  rsp.nextpc = nnext;
}

/* ---- rsp.cpp ---------------------------------------------------------------------------------------- */

void rsp_reset(void) {
  uint8_t *rdram = rsp.rdram;
  uint32_t rdramSize = rsp.rdramSize;
  void (*rdpSink)(const uint8_t *, uint32_t) = rsp.rdpSink;
  u32 index;
  __builtin_memset(&rsp, 0, sizeof(rsp));
  rsp.rdram = rdram;
  rsp.rdramSize = rdramSize;
  rsp.rdpSink = rdpSink;
  rsp.halted = 1;
  rsp.nextpc = 4;

  rsp.reciprocals[0] = 0xffff;
  for (index = 1; index < 512; index++) {
    u64 a = index + 512;
    u64 b = ((u64)1 << 34) / a;
    rsp.reciprocals[index] = (u16)((b + 1) >> 8);
  }
  for (index = 0; index < 512; index++) {
    u64 a = (index + 512) >> (index % 2 == 1);
    /* the largest b where a * b * b < 2^44, at least 2^17. ares counts up to it; this bisects. */
    u64 lo = (u64)1 << 17, hi = (u64)1 << 19;
    while (lo + 1 < hi) {
      u64 mid = (lo + hi) >> 1;
      if (a * mid * mid < ((u64)1 << 44)) lo = mid;
      else hi = mid;
    }
    rsp.inverseSquareRoots[index] = (u16)(lo >> 1);
  }
}

void rsp_bindRdram(uint8_t *base, uint32_t size) {
  rsp.rdram = base;
  rsp.rdramSize = size;
}

void rsp_setPc(uint32_t pc) {
  rsp.pc = pc & 0xffc;
  rsp.nextpc = (rsp.pc + 4) & 0xfff;
}

uint32_t rsp_run(uint32_t maxInstructions) {
  u32 n = 0;
  rsp.halted = 0;
  while (!rsp.halted && n < maxInstructions) {
    execute();
    n++;
  }
  rsp.instructions += n;
  return n;
}

uint32_t rsp_runUntil(uint32_t pc, uint32_t maxInstructions) {
  u32 n = 0;
  pc &= 0xffc;
  rsp.halted = 0;
  while (!rsp.halted && n < maxInstructions) {
    execute();
    n++;
    if (rsp.pc == pc) break;
  }
  rsp.instructions += n;
  return n;
}

void rsp_setRdpSink(void (*sink)(const uint8_t *bytes, uint32_t length)) {
  rsp.rdpSink = sink;
}
