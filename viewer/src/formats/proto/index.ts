// The banks that only the prototypes have (core/versions.ts ProtoBank). docs/formats/proto.md is the spec.
//
//   before00 (ECTS bank 00)          71 view-settings files, a relocatable table of sections. No US C loads the bank:
//                                    the layout comes from ROM evidence and is prototype-only.
//   after17  (debug 18, ECTS 19)     6 attract-demo recordings: the US C's struct DemoInput, which os_playDemoInput
//                                    (src/game/Os/EepromWrite/eepromwrite.c) replays; retail kept the code, not the bank.
//
// The containers they use are the retail ones: the section table is a RomTableEntry list as rom_relocateTable reads it
// (src: src/game/Rom/RomTable/romtable.c:rom_relocateTable), and the button bits are libultra's masks
// (include/2.0L/PR/os_cont.h).

import type { Range } from '../../core/bytes.ts';
import { f32, isFill, s32, u16, u32 } from '../../core/bytes.ts';
import type { FormatModule } from '../../core/format.ts';
import { baseName, csvFile, jsonFile } from '../datakit/export.ts';

// ---- before00: view settings ----------------------------------------------------------------------------------

/** One section of a file's leading table. src: romtable.c:rom_relocateTable (offset; info bits 0-27 size, 31 last) */
export interface ProtoSection {
  offset: number;
  size: number;
  last: boolean;
}

/** A view record {fovX, fovY, a, b} (f32 each); see ProtoViewsValue. */
export interface ProtoView {
  fovX: number;
  fovY: number;
  unk8: number;
  unkC: number;
}

export interface ProtoViewsValue {
  index: number;
  sections: ProtoSection[];
  /** Section 0: u16 words (meaning unknown). */
  words: number[];
  /** Section 2: one record per screen layout (inferred). */
  views: ProtoView[];
}

/**
 * ECTS bank `before00` (prototype only). ROM evidence, every one of the 71 files (128 bytes unpacked; 70 are
 * identical, entry 6 differs in two words):
 *  - 0x00: a RomTableEntry list of four sections, the last with bit 31 set: (0x20, 0x1E), (0x40, 0), (0x40, 0x40),
 *    (0x80, 0 | last).
 *  - section 0 (0x20, 30 bytes): 15 u16; then two zero bytes up to section 2.
 *  - section 2 (0x40, 64 bytes): four records of four f32. Record 0 starts {60.6, 50.0}: the fovX and fovY that
 *    view_setupView (src: src/game/View/Views/views.c) gives a one-player view, and record 1 has a wider fovX, as the
 *    two-player layout has there. So the records are read here as per screen layout {fovX, fovY, unk8, unkC}: unk8
 *    varies by layout like RenderView.frustumSlopeX (gLayoutFrustumSlopesX[layout]) and unkC is the same in every record, like
 *    RenderView.frustumSlopeY. This is inferred: no code that reads the bank is known.
 */
function decodeProtoViews(b: Uint8Array, index: number): { value: ProtoViewsValue; covered: Range[]; padding: Range[]; warnings: string[] } {
  const warnings: string[] = [];
  const sections: ProtoSection[] = [];
  for (let o = 0; o + 8 <= b.length && sections.length < 16; o += 8) {
    const info = u32(b, o + 4);
    sections.push({ offset: s32(b, o), size: info & 0x0fffffff, last: (info & 0x80000000) !== 0 });
    if (sections[sections.length - 1].last) break;
  }
  if (!sections.length || !sections[sections.length - 1].last) throw new Error('section table has no last entry (bit 31)');
  const covered: Range[] = [{ start: 0, end: sections.length * 8 }];
  const padding: Range[] = [];
  const s0 = sections[0];
  const s2 = sections[2];
  if (!s0 || !s2 || s0.offset + s0.size > b.length || s2.offset + s2.size > b.length) throw new Error('sections run past the file');
  const words: number[] = [];
  for (let i = 0; i + 2 <= s0.size; i += 2) words.push(u16(b, s0.offset + i));
  covered.push({ start: s0.offset, end: s0.offset + words.length * 2 });
  const views: ProtoView[] = [];
  for (let i = 0; i + 16 <= s2.size; i += 16) {
    const o = s2.offset + i;
    views.push({ fovX: f32r(b, o), fovY: f32r(b, o + 4), unk8: f32r(b, o + 8), unkC: f32r(b, o + 12) });
  }
  covered.push({ start: s2.offset, end: s2.offset + views.length * 16 });
  // Between the sections: alignment, zero in every file.
  const gap = { start: s0.offset + s0.size, end: s2.offset };
  if (gap.end > gap.start) {
    if (isFill(b, gap.start, gap.end, 0)) padding.push(gap);
    else warnings.push(`bytes 0x${gap.start.toString(16)}-0x${(gap.end - 1).toString(16)} between the sections are not zero`);
  }
  const end = Math.max(...sections.map((s) => s.offset + s.size));
  if (end < b.length) warnings.push(`${b.length - end} bytes after the last section`);
  if (sections[1]?.size) warnings.push('section 1 is not empty');
  return { value: { index, sections, words, views }, covered, padding, warnings };
}

/** f32 rounded to the precision it has. */
const f32r = (b: Uint8Array, o: number) => Number(f32(b, o).toPrecision(7));

export const protoViews: FormatModule<ProtoViewsValue> = {
  id: 'protoviews',
  label: 'View settings (prototype bank before00)',
  category: 'data',
  match: (a) => a.bank === 'before00' && a.path?.length === 2,
  describe: (a) => ({ label: `Prototype view settings · ${a.path![1]}`, note: 'ECTS only (bank 00); layout from ROM evidence, meaning inferred' }),
  decode(b, a) {
    const d = decodeProtoViews(b, a.path![1]);
    return { value: d.value, covered: d.covered, padding: d.padding, warnings: d.warnings.length ? d.warnings : undefined };
  },
  exporters: [
    { id: 'json', label: 'JSON', run: (v, a) => [jsonFile(`${baseName(a)}_views.json`, v)] },
    { id: 'csv', label: 'CSV (views)', run: (v, a) => [csvFile(`${baseName(a)}_views.csv`, v.views.map((r, i) => ({ layout: i, ...r })))] },
  ],
};

// ---- after17: attract-demo input -------------------------------------------------------------------------------

/** libultra button masks (include/2.0L/PR/os_cont.h: A_BUTTON ... R_CBUTTONS), for the labels. */
export const BUTTONS: [number, string][] = [
  [0x8000, 'A'],
  [0x4000, 'B'],
  [0x2000, 'Z'],
  [0x1000, 'Start'],
  [0x0800, 'D-up'],
  [0x0400, 'D-down'],
  [0x0200, 'D-left'],
  [0x0100, 'D-right'],
  [0x0020, 'L'],
  [0x0010, 'R'],
  [0x0008, 'C-up'],
  [0x0004, 'C-down'],
  [0x0002, 'C-left'],
  [0x0001, 'C-right'],
];

export const buttonNames = (bits: number): string[] => BUTTONS.filter(([m]) => bits & m).map(([, n]) => n);

/**
 * One recorded game frame. src: src/game/Os/EepromWrite/eepromwrite.c (struct DemoInput). os_playDemoInput copies x,
 * y and buttons into gPads[0] (stick_x, stick_y, button, keeping a live Start) and sets gFrameTicks = time, so `time`
 * is the number of VI ticks that game frame lasts.
 */
export interface DemoInput {
  x: number;
  y: number;
  time: number;
  buttons: number;
}

export interface ProtoInputValue {
  index: number;
  /** The records os_playDemoInput reads (0..0x1F3). */
  records: DemoInput[];
  /**
   * Whole records stored after those (files 0-2: 100 each). The replay of the build that holds the bank never reads
   * them (DEMO_REPLAY), so they are proven unused: shown here, counted as padding.
   */
  unread: DemoInput[];
  /** Sum of the read records' time: the demo's length in VI ticks. */
  totalTicks: number;
}

const RECORD = 6;
/** src: eepromwrite.c:os_playDemoInput caps gDemoInputIndex at 0x1F3 and reads e[1] only below it: records 0-499. */
export const DEMO_RECORDS = 0x1f3 + 1;

/**
 * The replay in the prototypes' own game code (the builds that hold the bank), found by its US shape and checked by
 * test/proto.test.ts. Both have the US os_playDemoInput instruction for instruction, with the same bound:
 *   `slti $at, $v1, 0x1F3` (idx < 0x1F3: read e[1].time), `slti $at, $t5, 0x1F3` + `addiu $t7, $zero, 0x1F3` (the
 *   index stops at 0x1F3). So the highest record read is 0x1F3 = 499.
 * `gDemoInput` is loaded (as the base of the records) by that function only: every %hi/%lo pair in the game code that
 * builds its address is the replay's `lw`, the end of the .bss clear loop of the unit (`addiu`, the address only), or
 * (ECTS) the loader's `sw`. The debugger segment and the init code hold no such pair. ECTS also ends the demo when the
 * index reaches 0x1F3 (`endCheck`: `lw` index, `addiu $at, $zero, 0x1F3`, `bne`, then `jal 0x151CA64C`, which sets
 * gFrontEndState to 7). The debug build has no store to `gDemoInput` at all: it does not load the bank.
 */
export const DEMO_REPLAY = {
  debug: { fn: 0x151dfdf0, bounds: [0x151dfe2c, 0x151dfe80, 0x151dfe8c], gDemoInput: 0x800c1440, gDemoInputIndex: 0x800c1444, load: 0x151dfe10, store: null, endCheck: null },
  // loader 0x151CA2FC (`store` is its sw): gDemoInputIndex = 0; gDemoInput = rom_loadPath(NULL, 2, 0x19 (ECTS after17), demo) (0x150280D4,
  // the root table walk from 0xB802E0); demo is the byte at 0x800D0D35, a random demo not yet played among 0-4.
  ects: { fn: 0x151c3770, bounds: [0x151c37ac, 0x151c3800, 0x151c380c], gDemoInput: 0x800d0b50, gDemoInputIndex: 0x800d0b54, load: 0x151c3790, store: 0x151ca328, endCheck: 0x151c44ac },
} as const;

function readDemoInput(b: Uint8Array, o: number): DemoInput {
  // src: eepromwrite.c (struct DemoInput { s8 x; s8 y; u16 time; u16 buttons; })
  return { x: (b[o] << 24) >> 24, y: (b[o + 1] << 24) >> 24, time: u16(b, o + 2), buttons: u16(b, o + 4) };
}

/**
 * Bank `after17` (debug bank 18 and ECTS bank 19 hold the same 6 files; retail has no such bank). The record is the
 * US C's struct DemoInput, and the code that replays it is in US: os_playDemoInput
 * (src: src/game/Os/EepromWrite/eepromwrite.c), called by padread.c while gFrontEndState is 2 (the attract demo), with
 * hudoverlay.c fading the screen out at 0x1EA - gDemoInputIndex and mainloop.c / gamemain.c seeding the RNG with
 * 0x81280783 for state 2. Nothing in US sets gDemoInput: retail dropped the bank and kept the replay code.
 * The replay reads records 0-499, in US and in the debug and ECTS builds' own code (DEMO_REPLAY). Files 0-2 store 600: the
 * last 100 are whole records that no code of the build reads, so they are proven unused, decoded (`unread`) and counted as
 * padding with that proof. Files 3-5 store 500 and 8 zero bytes (checked zero padding).
 */
function decodeProtoInput(b: Uint8Array, index: number) {
  const warnings: string[] = [];
  const records: DemoInput[] = [];
  const n = Math.min(DEMO_RECORDS, Math.floor(b.length / RECORD));
  for (let i = 0; i < n; i++) records.push(readDemoInput(b, i * RECORD));
  if (n < DEMO_RECORDS) warnings.push(`${n} records; os_playDemoInput reads ${DEMO_RECORDS}, so it would read past the file`);
  const end = n * RECORD;
  const covered: Range[] = [{ start: 0, end }];
  const padding: Range[] = [];
  const unread: DemoInput[] = [];
  if (end < b.length) {
    if (isFill(b, end, b.length, 0)) padding.push({ start: end, end: b.length });
    else {
      // Proven unused (padding): os_playDemoInput never reads a record past 0x1F3 (DEMO_REPLAY: the bound in the prototypes' own
      // code, and no other reader of gDemoInput). src: eepromwrite.c:os_playDemoInput
      for (let o = end; o + RECORD <= b.length; o += RECORD) unread.push(readDemoInput(b, o));
      padding.push({ start: end, end: end + unread.length * RECORD });
      if ((b.length - end) % RECORD) warnings.push(`${(b.length - end) % RECORD} bytes after the last whole record`);
    }
  }
  const known = BUTTONS.reduce((m, [x]) => m | x, 0);
  const odd = records.filter((s) => s.buttons & ~known).length;
  if (odd) warnings.push(`${odd} records set button bits that are no CONT_* mask`);
  if (records.some((s) => s.time === 0)) warnings.push('a record with time 0');
  const totalTicks = records.reduce((t, s) => t + s.time, 0);
  return { value: { index, records, unread, totalTicks }, covered, padding, warnings };
}

export const protoInput: FormatModule<ProtoInputValue> = {
  id: 'protoinput',
  label: 'Attract-demo input (prototype bank after17)',
  category: 'data',
  match: (a) => a.bank === 'after17' && a.path?.length === 2,
  describe: (a) => ({ label: `Demo input · ${a.path![1]}`, note: 'debug and ECTS only; struct DemoInput, replayed by os_playDemoInput' }),
  decode(b, a) {
    const d = decodeProtoInput(b, a.path![1]);
    return { value: d.value, covered: d.covered, padding: d.padding, warnings: d.warnings.length ? d.warnings : undefined };
  },
  exporters: [
    { id: 'json', label: 'JSON', run: (v, a) => [jsonFile(`${baseName(a)}_input.json`, v)] },
    {
      id: 'csv',
      label: 'CSV',
      run: (v, a) => {
        let t = 0;
        const row = (s: DemoInput, i: number, read: boolean) => {
          const r = { record: i, read: read ? 1 : 0, startTick: read ? t : '', time: s.time, x: s.x, y: s.y, buttons: `0x${s.buttons.toString(16)}`, names: buttonNames(s.buttons).join(' ') };
          if (read) t += s.time;
          return r;
        };
        return [csvFile(`${baseName(a)}_input.csv`, [...v.records.map((s, i) => row(s, i, true)), ...v.unread.map((s, i) => row(s, DEMO_RECORDS + i, false))])];
      },
    },
  ],
};

export const PROTO_FORMATS: FormatModule[] = [protoViews as FormatModule, protoInput as FormatModule];
