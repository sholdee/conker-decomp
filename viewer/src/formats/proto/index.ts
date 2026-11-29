// The banks that only the prototypes have (core/versions.ts ProtoBank). The decomp is of the US build, so no C loads
// them: both layouts below come from ROM evidence alone and are prototype-only. docs/formats/proto.md is the spec.
//
//   before00 (ECTS bank 00)          71 view-settings files, a relocatable table of sections
//   after17  (debug 18, ECTS 19)     6 recordings of controller input
//
// The containers they use are the retail ones: the section table is a RomTableEntry list as rom_relocateTable reads it
// (src: src/game/Rom/RomTable/romtable.c:rom_relocateTable), and the button bits are libultra's CONT_* masks
// (include/PR/os_cont.h).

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
 *  - section 2 (0x40, 64 bytes): four records of four f32. Record 0 is {60.6, 50.0, 1.96, 2.9}; 60.6 and 50.0 are the
 *    fovX and fovY that view_setupView (src: src/game/View/Views/views.c) gives a one-player view, and record 1
 *    {87.9, 40.0, 1.23, 2.9} has a wider fovX as the two-player layout does there. So the records are read here as per
 *    screen layout {fovX, fovY, unk8, unkC}: unk8 varies by layout like RenderView.unk64 (D_80082FA8[layout]) and
 *    unkC is constant like RenderView.unk68 (2.0 in US). This is inferred: no code that reads the bank is known.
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

// ---- after17: controller input recordings -----------------------------------------------------------------------

/** libultra button masks (include/PR/os_cont.h: CONT_A ... CONT_F), for the labels. */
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

/** One held input: the stick position and buttons for `frames` frames. */
export interface InputStep {
  stickX: number;
  stickY: number;
  frames: number;
  buttons: number;
}

export interface ProtoInputValue {
  index: number;
  steps: InputStep[];
  /** Sum of the steps' frames. */
  totalFrames: number;
  /** True when the steps end with an all-zero step (files 3-5). */
  terminated: boolean;
}

const STEP = 6;

/**
 * Bank `after17` (prototype only: debug bank 18 and ECTS bank 19 hold the same 6 files). ROM evidence: each file is
 * a run of 6-byte steps {s8 stickX, s8 stickY, u16 frames, u16 buttons}: files 0-2 hold exactly 600 steps (3600
 * bytes), files 3-5 hold 500 steps, an all-zero step and two zero bytes (3008 bytes). Every buttons word is a
 * combination of libultra CONT_* bits (A, B, Z, R, C-left, C-right occur), the stick values stay within -71..73 (an N64
 * stick's range), and frames is 1-8 in every step but the terminator. The steps add up to 1505-2423 frames (25 to 40
 * seconds at 60 Hz), so these are taken to be recorded play (an attract-mode demo). Inferred: no code that reads the
 * bank is known.
 */
function decodeProtoInput(b: Uint8Array, index: number) {
  const warnings: string[] = [];
  const steps: InputStep[] = [];
  let terminated = false;
  let o = 0;
  for (; o + STEP <= b.length; o += STEP) {
    const s: InputStep = { stickX: (b[o] << 24) >> 24, stickY: (b[o + 1] << 24) >> 24, frames: u16(b, o + 2), buttons: u16(b, o + 4) };
    if (!s.stickX && !s.stickY && !s.frames && !s.buttons) {
      terminated = true;
      break;
    }
    steps.push(s);
  }
  const covered: Range[] = [{ start: 0, end: steps.length * STEP }];
  const padding: Range[] = [];
  if (terminated) {
    if (isFill(b, o, b.length, 0)) padding.push({ start: o, end: b.length });
    else warnings.push(`bytes after the terminating step are not zero`);
  } else if (o < b.length) warnings.push(`${b.length - o} bytes after the last step`);
  const known = BUTTONS.reduce((m, [x]) => m | x, 0);
  const odd = steps.filter((s) => s.buttons & ~known).length;
  if (odd) warnings.push(`${odd} steps set button bits that are no CONT_* mask`);
  if (steps.some((s) => s.frames === 0)) warnings.push('a step of 0 frames before the end');
  const totalFrames = steps.reduce((n, s) => n + s.frames, 0);
  return { value: { index, steps, totalFrames, terminated }, covered, padding, warnings };
}

export const protoInput: FormatModule<ProtoInputValue> = {
  id: 'protoinput',
  label: 'Controller input recording (prototype bank after17)',
  category: 'data',
  match: (a) => a.bank === 'after17' && a.path?.length === 2,
  describe: (a) => ({ label: `Prototype input recording · ${a.path![1]}`, note: 'debug and ECTS only; layout from ROM evidence, meaning inferred' }),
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
        return [
          csvFile(
            `${baseName(a)}_input.csv`,
            v.steps.map((s, i) => {
              const row = { step: i, startFrame: t, frames: s.frames, stickX: s.stickX, stickY: s.stickY, buttons: `0x${s.buttons.toString(16)}`, names: buttonNames(s.buttons).join(' ') };
              t += s.frames;
              return row;
            }),
          ),
        ];
      },
    },
  ],
};

export const PROTO_FORMATS: FormatModule[] = [protoViews as FormatModule, protoInput as FormatModule];
