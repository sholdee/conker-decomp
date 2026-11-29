/*
 * RSP (Reality Signal Processor) interpreter: scalar unit, vector unit, DMEM/IMEM, SP DMA and the SP
 * status registers.
 *
 * Ported from ares (https://github.com/ares-emulator/ares), ares/n64/rsp/ at commit
 * 1875ec6ec4942e162b1ac84ed482dc8d960ed69f: rsp.hpp, rsp.cpp, interpreter.cpp, interpreter-ipu.cpp,
 * interpreter-scc.cpp, interpreter-vpu.cpp (the scalar "SISD" paths), dma.cpp and io.cpp.
 *
 * Copyright (c) 2004-2025 ares team, Near et al
 *
 * Permission to use, copy, modify, and/or distribute this software for any purpose with or without fee
 * is hereby granted, provided that the above copyright notice and this permission notice appear in all
 * copies.
 *
 * THE SOFTWARE IS PROVIDED "AS IS" AND THE AUTHOR DISCLAIMS ALL WARRANTIES WITH REGARD TO THIS SOFTWARE
 * INCLUDING ALL IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS. IN NO EVENT SHALL THE AUTHOR BE LIABLE
 * FOR ANY SPECIAL, DIRECT, INDIRECT, OR CONSEQUENTIAL DAMAGES OR ANY DAMAGES WHATSOEVER RESULTING FROM
 * LOSS OF USE, DATA OR PROFITS, WHETHER IN AN ACTION OF CONTRACT, NEGLIGENCE OR OTHER TORTIOUS ACTION,
 * ARISING OUT OF OR IN CONNECTION WITH THE USE OR PERFORMANCE OF THIS SOFTWARE.
 *
 * What the port leaves out, and why it does not change results here:
 *  - the pipeline model (stalls, dual issue) and all clocks: they only decide WHEN things happen. A task
 *    that runs to its BREAK with no CPU access in between gives the same memory either way.
 *  - DMA timing: a transfer completes at the register write, so SP_STATUS never shows DMA busy or full.
 *  - the recompiler, the debugger, the emux extensions, serialization.
 *  - the RDP itself. The DP command registers (COP0 8-15) are modelled just far enough for a graphics
 *    microcode to hand over its command list: every DPC_END write gives the new commands to `rdpSink`
 *    and DPC_CURRENT catches up at once, so the microcode never waits for the RDP. Without a sink the
 *    commands are dropped. This part is not from ares: the register layout and the status bits are the
 *    hardware's (PR/rcp.h: DPC_*_REG, DPC_STATUS_*, DPC_SET_ and DPC_CLR_ bits).
 *  - the MI interrupt line: SP_STATUS interrupt bits are accepted and dropped.
 */
#ifndef CONKER_RSP_H
#define CONKER_RSP_H

#include <stdint.h>

/* One vector register: eight 16-bit elements, element 0 first. Host byte order (WebAssembly is always
 * little-endian), so RSP byte i of the register is b[i ^ 1]. */
typedef union {
  uint16_t u[8];
  int16_t s[8];
  uint8_t b[16];
} RspVec;

typedef struct {
  uint32_t pbusAddress; /* 12 bits */
  uint32_t pbusRegion;  /* 0: DMEM, 1: IMEM */
  uint32_t dramAddress; /* 24 bits */
  uint32_t length;      /* 12 bits */
  uint32_t skip;        /* 12 bits */
  uint32_t count;       /* 8 bits */
} RspDmaRegs;

typedef struct {
  /* IPU */
  uint32_t r[32];
  uint32_t pc;     /* address of the instruction to execute next */
  uint32_t nextpc; /* address of the one after it (differs from pc + 4 after a taken branch) */

  /* VPU */
  RspVec vr[32];
  uint64_t acc[8]; /* 48-bit accumulator per element: high, middle, low slices */
  uint8_t vcol[8], vcoh[8]; /* VCO */
  uint8_t vccl[8], vcch[8]; /* VCC */
  uint8_t vce[8];           /* VCE */
  int16_t divin, divout;
  uint8_t divdp;

  /* SP status */
  uint8_t halted, broken, full, singleStep, interruptOnBreak, semaphore;
  uint8_t signal[8];

  RspDmaRegs dmaPending, dmaCurrent;

  /* DP command registers (COP0 8-11). `dpXbus`: the commands are in DMEM instead of RDRAM. */
  uint32_t dpStart, dpEnd, dpCurrent; /* 24 bits */
  uint8_t dpXbus, dpFreeze, dpFlush;
  /* Receives the bytes of each new stretch of RDP commands (whole 64-bit words). May be null. */
  void (*rdpSink)(const uint8_t *bytes, uint32_t length);

  /* DMEM at 0x000-0xFFF, IMEM at 0x1000-0x1FFF (the layout of the SP memory bus) */
  uint8_t mem[0x2000];

  uint16_t reciprocals[512];
  uint16_t inverseSquareRoots[512];

  /* RDRAM as the DMA sees it: `rdram` is physical address 0. */
  uint8_t *rdram;
  uint32_t rdramSize;

  uint64_t instructions; /* executed since reset */
} Rsp;

extern Rsp rsp;

/* Power-on state. Keeps the RDRAM binding. */
void rsp_reset(void);
/* Binds the RDRAM the SP DMA reads and writes. */
void rsp_bindRdram(uint8_t *base, uint32_t size);
/* Sets SP_PC. */
void rsp_setPc(uint32_t pc);
/* Clears halt and runs until the RSP halts or `maxInstructions` were executed. Returns how many ran. */
uint32_t rsp_run(uint32_t maxInstructions);
/* The same, and also stops before it executes the instruction at IMEM address `pc` (after at least one
 * instruction, so that a second call continues from a stop). The RSP is not halted by such a stop. */
uint32_t rsp_runUntil(uint32_t pc, uint32_t maxInstructions);
/* Sets the function that receives the RDP commands. rsp_reset keeps it. */
void rsp_setRdpSink(void (*sink)(const uint8_t *bytes, uint32_t length));
/* SP_STATUS as the CPU reads it. */
uint32_t rsp_status(void);
/* COP0 register access, as MFC0/MTC0 do it (0-7: SP registers, 8-15: DP command registers). */
uint32_t rsp_ioRead(uint32_t reg);
void rsp_ioWrite(uint32_t reg, uint32_t data);

#endif
