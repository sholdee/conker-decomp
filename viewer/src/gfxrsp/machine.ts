// Runs the game's graphics microcodes on the RSP interpreter (viewer/wasm/rsp/, built into
// src/wasm/conker_gfx.wasm with the harness in viewer/wasm/gfx/host.c) and captures the RDP commands
// they produce. docs/formats/gfx-ucode.md is the spec.
//
// The machine is an 8 MB RDRAM with the boot microcode, the eight graphics microcodes of
// gUcodeRomTable and a heap for the caller's display lists and data. A task is built the way
// cutscene_sendGfxTask builds it, and rspboot starts it as on the console.
// src: src/game/Cutscene/Sequence/sequence.c:cutscene_sendGfxTask, cutscene_loadMicrocodes
//
// Pure: no DOM. It runs in Node (tests, scripts) and in a worker.

import type { Explorer } from '../core/explorer.ts';

export interface GfxExports {
  memory: WebAssembly.Memory;
  gx_rdram(): number;
  gx_rdramSize(): number;
  gx_rdpOut(): number;
  gx_rdpLen(): number;
  gx_rdpDropped(): number;
  gx_spMem(): number;
  gx_gpr(): number;
  gx_pc(): number;
  gx_status(): number;
  gx_startTask(task: number): void;
  gx_run(maxInstructions: number): number;
  gx_runUntil(pc: number, maxInstructions: number): number;
}

/** One microcode of gUcodeRomTable. */
export interface Ucode {
  /** Index into gUcodeRomTable: 0-3 gUcodeText, 4-7 gAltUcodeText. */
  index: number;
  text: Uint8Array;
  data: Uint8Array;
  /** The name in the microcode's ID string, for example 'F3DEX.NoN' or 'F3DEXBG.NoN'. */
  name: string;
}

/** What the harness reads from the ROM. Game data: keep it in memory only. */
export interface UcodePack {
  /** rspboot (0xD0 bytes). src: src/init/Audio/AudioMgr/audiomgr.c (rspbootTextStart) */
  boot: Uint8Array;
  ucodes: Ucode[];
}

/**
 * The name between "ucode " and " fifo" in the ID string at DMEM 0x138 of a microcode's data
 * ("RSP Gfx ucode F3DEX.NoN   fifo 2.08  Yoshitaka Yasumoto 1999 Nintendo.").
 */
export function ucodeName(data: Uint8Array): string {
  let s = '';
  for (let i = 0x138; i < 0x180 && data[i] >= 0x20; i++) s += String.fromCharCode(data[i]);
  const m = /ucode (.*?)\s*fifo/.exec(s);
  return m ? m[1].trim() : s.trim();
}

/** The boot microcode and the eight graphics microcodes of a loaded ROM. */
export function loadUcodePack(ex: Explorer): UcodePack {
  const boot = ex.version.fixed.find((r) => r.id === 'rspboot');
  const block = ex.version.fixed.find((r) => r.id === 'ucode');
  if (!boot || !block || !ex.ucode) throw new Error('this ROM has no microcode table');
  const at = (o: number, e: number) => ex.rom.slice(block.start + o, block.start + e);
  return {
    boot: ex.rom.slice(boot.start, boot.end),
    ucodes: ex.ucode.entries.map((e, index) => {
      const data = at(e.dataStart, e.dataEnd);
      return { index, text: at(e.textStart, e.textEnd), data, name: ucodeName(data) };
    }),
  };
}

// ---- the RDRAM layout ---------------------------------------------------------------------------------
const TASK = 0x000400;
const BOOT = 0x001000;
const UCODE_BASE = 0x002000;
/** gUcodeText is u64[0x496]: 0x24B0 bytes for the text and, right after it, the data. */
const UCODE_SLOT = 0x3000;
const DRAM_STACK = 0x020000;
const YIELD = 0x021000;
const FIFO = 0x030000;
const FIFO_END = 0x070000;
export const HEAP = 0x080000;

const M_GFXTASK = 1;
const OS_TASK_LOADABLE = 4;
const SP_UCODE_DATA_SIZE = 0x800;
const SP_DRAM_STACK_SIZE8 = 0x400;

export interface GfxRun {
  /** The RDP commands, as the 64-bit words the RDP would read. */
  rdp: Uint8Array;
  instructions: number;
  /** True when the task ended the way a finished task does: SP_STATUS has halt, broke and the task-done signal. */
  done: boolean;
  /** DMEM at the end of the run. */
  dmem: Uint8Array;
}

export class GfxMachine {
  readonly x: GfxExports;
  readonly pack: UcodePack;
  private heapAt = HEAP;
  private rdramAt: number;
  private rdramSize: number;

  private constructor(x: GfxExports, pack: UcodePack) {
    this.x = x;
    this.pack = pack;
    this.rdramAt = x.gx_rdram() >>> 0;
    this.rdramSize = x.gx_rdramSize() >>> 0;
    this.rdram.set(pack.boot, BOOT);
    pack.ucodes.forEach((u, i) => {
      // cutscene_loadMicrocodes reads the text and then the data right after it.
      const base = UCODE_BASE + i * UCODE_SLOT;
      if (u.text.length + SP_UCODE_DATA_SIZE > UCODE_SLOT) throw new Error(`microcode ${i} is too long`);
      this.rdram.set(u.text, base);
      this.rdram.set(u.data, base + u.text.length);
    });
  }

  static async create(wasm: BufferSource, pack: UcodePack): Promise<GfxMachine> {
    const { instance } = await WebAssembly.instantiate(wasm, {});
    return new GfxMachine(instance.exports as unknown as GfxExports, pack);
  }

  /** RDRAM, physical address 0 first. The view is valid until the next call into the module. */
  get rdram(): Uint8Array {
    return new Uint8Array(this.x.memory.buffer, this.rdramAt, this.rdramSize);
  }

  get dmem(): Uint8Array {
    return new Uint8Array(this.x.memory.buffer, this.x.gx_spMem() >>> 0, 0x1000);
  }

  /** RDRAM address of a microcode's text and data (gUcodeText / gUcodeData). */
  ucodeText(index: number): number {
    return UCODE_BASE + index * UCODE_SLOT;
  }

  ucodeData(index: number): number {
    return this.ucodeText(index) + this.pack.ucodes[index].text.length;
  }

  /** Frees everything allocated with alloc(). */
  resetHeap() {
    this.rdram.fill(0, HEAP, this.heapAt);
    this.heapAt = HEAP;
  }

  /** Copies bytes into RDRAM (or reserves `data` zero bytes) and returns the physical address. */
  alloc(data: Uint8Array | number, align = 8): number {
    const size = typeof data === 'number' ? data : data.length;
    const at = (this.heapAt + align - 1) & ~(align - 1);
    if (at + size > this.rdramSize) throw new Error('GfxMachine: out of RDRAM');
    if (typeof data !== 'number') this.rdram.set(data, at);
    this.heapAt = at + size;
    return at;
  }

  write32(addr: number, value: number) {
    new DataView(this.x.memory.buffer, this.rdramAt, this.rdramSize).setUint32(addr, value >>> 0);
  }

  /**
   * Puts the OSTask for the display list at `dl` into RDRAM and loads it into the RSP, as
   * cutscene_sendGfxTask and osSpTaskLoad do. The RSP is ready to run.
   * `ucode`: the gUcodeRomTable index of the microcode the task starts with.
   */
  start(dl: number, dlSize: number, ucode: number) {
    const t = new DataView(this.x.memory.buffer, this.rdramAt + TASK, 0x40);
    const words = [
      M_GFXTASK,
      OS_TASK_LOADABLE,
      BOOT, // ucode_boot
      this.pack.boot.length,
      this.ucodeText(ucode),
      0, // ucode_size: not set by the game, not read by rspboot
      this.ucodeData(ucode),
      SP_UCODE_DATA_SIZE,
      DRAM_STACK,
      SP_DRAM_STACK_SIZE8,
      FIFO, // output_buff
      FIFO_END, // output_buff_size: the fifo microcodes take it as the end address
      dl,
      dlSize,
      YIELD,
      0xc00,
    ];
    words.forEach((w, i) => t.setUint32(i * 4, w >>> 0));
    this.x.gx_startTask(TASK);
  }

  /** Runs the loaded task to its end (or until `budget` instructions ran). */
  finish(budget = 2_000_000_000): GfxRun {
    let instructions = 0;
    while (instructions < budget) {
      const n = this.x.gx_run(Math.min(budget - instructions, 0x40000000)) >>> 0;
      instructions += n;
      if (this.x.gx_status() & 1) break;
    }
    return this.result(instructions);
  }

  /**
   * Runs until the RSP is about to execute the instruction at IMEM `pc`, or halts. Returns the
   * instruction count and whether it stopped at `pc`.
   */
  runUntil(pc: number, budget = 2_000_000_000): { instructions: number; hit: boolean } {
    const n = this.x.gx_runUntil(pc, budget) >>> 0;
    return { instructions: n, hit: (this.x.gx_status() & 1) === 0 && (this.x.gx_pc() & 0xffc) === (pc & 0xffc) };
  }

  /** The state after the RSP stopped. */
  result(instructions: number): GfxRun {
    const len = this.x.gx_rdpLen() >>> 0;
    if (this.x.gx_rdpDropped()) throw new Error('GfxMachine: the RDP capture buffer overflowed');
    const status = this.x.gx_status() >>> 0;
    return {
      rdp: new Uint8Array(this.x.memory.buffer, this.x.gx_rdpOut() >>> 0, len).slice(),
      instructions,
      // SP_STATUS: halt (bit 0), broke (bit 1), signal 2 (bit 9, SP_STATUS_TASKDONE)
      done: (status & 0x203) === 0x203,
      dmem: this.dmem.slice(),
    };
  }

  /** Starts a task and runs it to its end. */
  run(dl: number, dlSize: number, ucode: number): GfxRun {
    this.start(dl, dlSize, ucode);
    return this.finish();
  }
}
