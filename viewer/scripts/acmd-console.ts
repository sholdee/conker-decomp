// Checks the audio engine's command lists against the ones the game builds on the console.
//
// The console side is a test build of the US ROM made by tools/dyntrace (it runs in an emulator; only the
// CPU side matters here: the lists are copied before the task goes to the RSP). This script writes the
// probe file for that build, and afterwards replays the run in the engine and compares the lists.
//
//   node scripts/acmd-console.ts probes 1 > /tmp/acmd.tsv           # sequence 1 on sequence player 0
//   TOOLCHAIN_IMAGE=conker-tc tools/dyntrace/dyntrace.sh --probes /tmp/acmd.tsv --frames 3000 \
//       --out build/dyntrace-acmd attract                            # in the repository root
//   node scripts/acmd-console.ts compare ../build/dyntrace-acmd/runs/attract/trace.bin
//
// What the probes do in the test build (statement rows: see tools/dyntrace/README.md, "Rerun a probe"):
//   - music_update (init/Audio/Tune/tune.c) returns at once, so the game starts no music. On its 60th call
//     it starts the sequence the way the engine's playSequence does: audio_playSequence,
//     audio_setSeqVolume, audio_playSeqIfStopped.
//   - audio_playSound (libultra/audio/n_sndplayer.c) returns NULL and n_alMainBusPull clears the MP3
//     voice's active flag, so no sound effect and no MP3 frame is in the lists.
//   - audio_handleFrame (init/Audio/AudioMgr/audiomgr.c) logs, for every frame, the sample count it read
//     from AI_LEN_REG and the output mode flags, and copies the command list of some frames (the first
//     ones, then 6 frames from the start of the sequence, then every power of two and every 50th).
// Everything is written to RDRAM above 0x80780000, which the game does not use and dyntrace dumps
// (trace.bin). The dump holds addresses and mixer parameters: keep it out of git, as dyntrace says.
//
// The replay gives the engine the same inputs: the AI_LEN_REG values, the output mode, the bus reverb
// flags when the game changes them, and the sequence start in the same audio frame. A console frame with
// an empty list (the audio thread ran before audio_init made the players) has no engine frame.
//
// Compared per command: the opcode and every operand bit that is not an RDRAM address must be equal.
// Addresses are compared by class: inside the audio heap (as an offset from its base) or outside it.
// The results are in docs/formats/audio-engine.md, "Checked against the console".

import { existsSync, readFileSync } from 'node:fs';
import { dirname, resolve } from 'node:path';
import { fileURLToPath } from 'node:url';
import { AudioEngine, OUTPUT_MONO, OUTPUT_STEREO, OUTPUT_SURROUND } from '../src/audio/engine.ts';
import { loadAudioPack } from '../src/audio/locate.ts';
import { loadRom } from '../src/core/rom.ts';

const here = dirname(fileURLToPath(import.meta.url));

/** RDRAM address of the capture area, and its offset in dyntrace's trace.bin (a dump from 0x80400000). */
const AREA = 0x80780000;
const AREA_IN_DUMP = AREA - 0x80400000;
const MAGIC = 0x41434d44; // 'ACMD'
const AI_LOG = 0x100; // u16 per frame: AI_LEN_REG >> 2
const AI_LOG_FRAMES = 0x1000;
const FLAG_LOG = 0x2100; // u8 per frame
const FLAG_LOG_FRAMES = 0x1f00;
const LISTS = 0x4000;
const LISTS_SIZE = 0x7c000;
const RECORD_HEAD = 32;

// Header words (h[n]).
const H_UPDATES = 1; // music_update calls
const H_STATE = 2; // 0: waiting, 1: the sequence was started, 2: the audio thread saw it
const H_START_FRAME = 3; // the first audio frame that sees the start
const H_BEFORE = 4; // the audio frame counter read before and after the three start calls:
const H_FRAMES = 5; // audio frames so far
const H_AFTER = 6; //   equal when no audio frame came between them
const H_LIST_BYTES = 7;
const H_LISTS = 8;
const H_HEAP_BASE = 9;
const H_HEAP_CUR = 10;
const H_HEAP_LEN = 11;
const H_FRAME_SAMPLES = 14;
const H_MP3_SEEN = 16;
const H_SEQUENCE = 17;
const H_LOAD_RESULT = 18;
const H_VOLUME = 19;
const H_AUDIO_MAGIC = 20;

// Per-frame flag bits.
const F_BUS0_SECOND = 1; // gBusStereoReverbs[0]
const F_BUS1_SECOND = 2; // gBusStereoReverbs[1]
const F_BUS0_INVERT = 4; // gBusInvertFeeds[0]
const F_BUS1_INVERT = 8; // gBusInvertFeeds[1]
const F_ALIGNED = 0x10; // info->alignedData != info->data
const F_EMPTY = 0x20; // cmdLen == 0
const F_SURROUND = 0x40; // gOutputSurround
const F_MONO = 0x80; // gOutputMono

function probes(sequence: number, volume: number, startCall: number): string {
  const h = `volatile u32 *h = (volatile u32 *)0x${AREA.toString(16).toUpperCase()};`;
  const start =
    `{ ${h} if (h[0] != ${MAGIC}) { h[0] = ${MAGIC}; h[${H_UPDATES}] = 0; } h[${H_UPDATES}]++; ` +
    `if (h[${H_UPDATES}] >= ${startCall} && h[${H_AUDIO_MAGIC}] == ${MAGIC} && h[${H_STATE}] == 0 && h[${H_FRAMES}] >= 8) { ` +
    `h[${H_BEFORE}] = h[${H_FRAMES}]; h[${H_LOAD_RESULT}] = audio_playSequence(0, ${sequence}); audio_setSeqVolume(0, ${volume}); ` +
    `audio_playSeqIfStopped(0); h[${H_AFTER}] = h[${H_FRAMES}]; h[${H_SEQUENCE}] = ${sequence}; h[${H_VOLUME}] = ${volume}; h[${H_STATE}] = 1; } return; }`;
  const entry =
    `{ ${h} if (h[${H_AUDIO_MAGIC}] != ${MAGIC}) { h[${H_AUDIO_MAGIC}] = ${MAGIC}; h[${H_STATE}] = 0; h[${H_START_FRAME}] = 0; h[${H_FRAMES}] = 0; ` +
    `h[${H_LIST_BYTES}] = 0; h[${H_LISTS}] = 0; h[${H_MP3_SEEN}] = 0; } if (h[${H_STATE}] == 1) { h[${H_STATE}] = 2; h[${H_START_FRAME}] = h[${H_FRAMES}]; } }`;
  const base = `0x${AREA.toString(16).toUpperCase()}`;
  const capture =
    `{ ${h} u32 idx = h[${H_FRAMES}]; u32 rel = idx - h[${H_START_FRAME}]; u32 *list = (u32 *)gAudioMgr.ACMDList[gAcmdListIndex]; ` +
    `u32 nb = (u32)((u8 *)cmdp - (u8 *)list); u32 k; volatile u32 *c; ` +
    `u32 fl = gBusStereoReverbs[0] | gBusStereoReverbs[1] << 1 | gBusInvertFeeds[0] << 2 | gBusInvertFeeds[1] << 3 | (info->alignedData != info->data ? ${F_ALIGNED} : 0) | ` +
    `(cmdLen == 0 ? ${F_EMPTY} : 0) | (gOutputSurround ? ${F_SURROUND} : 0) | (gOutputMono ? ${F_MONO} : 0); ` +
    `if (idx < ${AI_LOG_FRAMES}) { ((volatile u16 *)(${base} + ${AI_LOG}))[idx] = samplesLeft > 0xFFFF ? 0xFFFF : samplesLeft; } ` +
    `if (idx < ${FLAG_LOG_FRAMES}) { ((volatile u8 *)(${base} + ${FLAG_LOG}))[idx] = fl; } ` +
    `if (cmdLen != 0 && (h[${H_STATE}] == 2 ? (rel < 6 || (rel & (rel - 1)) == 0 || rel % 50 == 0) : idx < 8) && h[${H_LIST_BYTES}] + nb + ${RECORD_HEAD} <= ${LISTS_SIZE}) { ` +
    `c = (volatile u32 *)(${base} + ${LISTS} + h[${H_LIST_BYTES}]); c[0] = idx; c[1] = nb; c[2] = (u32)list; c[3] = (u32)outBuffer; c[4] = info->frameSamples; ` +
    `c[5] = cmdLen; c[6] = samplesLeft; c[7] = fl; for (k = 0; k < nb / 4; k++) { c[8 + k] = list[k]; } h[${H_LIST_BYTES}] += nb + ${RECORD_HEAD}; h[${H_LISTS}]++; } ` +
    `h[${H_HEAP_BASE}] = (u32)gAudioHeap.base; h[${H_HEAP_CUR}] = (u32)gAudioHeap.cur; h[${H_HEAP_LEN}] = gAudioHeap.len; h[${H_FRAME_SAMPLES}] = gFrameSamples; h[${H_FRAMES}] = idx + 1; }`;
  const rows: [string, string, string][] = [
    ['music_update', 'before:kind5Mask = 0;', start],
    ['audio_handleFrame', 'before:outBuffer = (s16 *)osVirtualToPhysical(info->data);', entry],
    ['audio_handleFrame', 'after:cmdp = n_alAudioFrame(', capture],
    ['audio_playSound', 'before:result = NULL;', 'if (1) { return NULL; }'],
    ['n_alMainBusPull', 'before:p = cmdList;', `{ ${h} h[${H_MP3_SEEN}] |= gStreamVoice.playState; gStreamVoice.playState = 0; }`],
  ];
  return (
    `# Made by viewer/scripts/acmd-console.ts (probes ${sequence}): see that file. Statement rows (tag -).\n` +
    rows.map((r) => `${r[0]}\t${r[1]}\t-\t${r[2]}\n`).join('')
  );
}

/** Which operand of a command holds an RDRAM address: [word, mask]. src: libultra/audio/n_abi.h, PR/abi.h. */
const ADDRESS: Record<number, [0 | 1, number]> = {
  0x1: [0, 0xffffff], // A_ADPCM: decoder state
  0x3: [1, 0xffffffff], // A_ENVMIXER: mixer state
  0x4: [1, 0xffffffff], // A_LOADBUFF
  0x5: [0, 0xffffff], // A_RESAMPLE: resampler state
  0x6: [1, 0xffffffff], // A_SAVEBUFF
  0xb: [1, 0xffffffff], // A_LOADADPCM: the table
  0xe: [1, 0xffffff], // A_POLEF: filter state
  0xf: [1, 0xffffffff], // A_SETLOOP: loop state
};
const A_INTERLEAVE = 0xd;
const A_SAVEBUFF = 0x6;

interface Frame {
  index: number;
  words: Uint32Array;
  frameSamples: number;
}

/** audio_setBusReverbMode's mode for a bus's two flags (init/Audio/OutputMode/outputmode.c). */
function busMode(second: boolean, invert: boolean, surround: boolean): number {
  if (second && invert) return 5;
  if (second) return surround ? 3 : 4;
  if (invert) return 2;
  return 1;
}

async function compare(tracePath: string, romPath: string, verbose: boolean): Promise<number> {
  const dump = new Uint8Array(readFileSync(tracePath));
  const dv = new DataView(dump.buffer, dump.byteOffset + AREA_IN_DUMP);
  const h = (i: number) => dv.getUint32(i * 4);
  if (h(0) !== MAGIC || h(H_AUDIO_MAGIC) !== MAGIC) throw new Error(`${tracePath}: no capture area (was the ROM built with the probes?)`);
  if (h(H_STATE) !== 2) throw new Error('the sequence was not started in the run (too few frames?)');
  if (h(H_LOAD_RESULT) !== 0) throw new Error('audio_playSequence failed on the console');
  const frames = h(H_FRAMES);
  const startFrame = h(H_START_FRAME);
  const sequence = h(H_SEQUENCE);
  const volume = h(H_VOLUME);
  const flag = (i: number) => dv.getUint8(FLAG_LOG + Math.min(i, FLAG_LOG_FRAMES - 1));
  const aiLen = (i: number) => dv.getUint16(AI_LOG + i * 2);

  const lists = new Map<number, Frame>();
  for (let k = 0, o = LISTS; k < h(H_LISTS); k++) {
    const nb = dv.getUint32(o + 4);
    const words = new Uint32Array(nb / 4);
    for (let i = 0; i < words.length; i++) words[i] = dv.getUint32(o + RECORD_HEAD + i * 4);
    lists.set(dv.getUint32(o), { index: dv.getUint32(o), words, frameSamples: dv.getUint32(o + 16) });
    o += RECORD_HEAD + nb;
  }
  const lastFrame = Math.min(Math.max(...lists.keys()), AI_LOG_FRAMES - 1, FLAG_LOG_FRAMES - 1);

  const rom = await loadRom(new Uint8Array(readFileSync(romPath)));
  if (rom.version.id !== 'us') throw new Error('the console capture is of the US build: give the US ROM');
  const pack = await loadAudioPack((s, n) => rom.bytes.subarray(s, s + n), rom.version.rootTable, false);
  // audio_init leaves the output mode at 4 (surround) and both buses in reverb mode 2; the replay follows
  // the console's flags from there.
  const modeOf = (fl: number) => (fl & F_MONO ? OUTPUT_MONO : fl & F_SURROUND ? OUTPUT_SURROUND : OUTPUT_STEREO);
  const e = await AudioEngine.create(new Uint8Array(readFileSync(resolve(here, '../src/wasm/conker_audio.wasm'))), pack, OUTPUT_SURROUND);
  e.captureCommands(true);

  const heapC = { base: h(H_HEAP_BASE) & 0xffffff, length: h(H_HEAP_LEN) };
  const heapE = e.audioHeap();
  const freeC = heapC.length - (h(H_HEAP_CUR) - h(H_HEAP_BASE));
  const freeE = heapE.length - e.stats().audioHeap;
  console.log(`console: ${frames} audio frames, ${lists.size} lists captured; sequence ${sequence} at volume 0x${volume.toString(16)} from audio frame ${startFrame}`);
  console.log(`  the start calls ran between audio frames ${h(H_BEFORE)} and ${h(H_AFTER)}${h(H_BEFORE) === h(H_AFTER) ? ' (no frame in between)' : ' (A FRAME CAME IN BETWEEN: run again)'}`);
  console.log(`  frame length ${h(H_FRAME_SAMPLES)} samples; output mode ${modeOf(flag(startFrame))} at the start; MP3 voice flag seen (and cleared): ${h(H_MP3_SEEN)}`);
  console.log(`  audio heap: console 0x${heapC.base.toString(16)}, ${freeC} bytes free; engine 0x${heapE.base.toString(16)}, ${freeE} bytes free`);

  let empty = 0;
  let aligned = 0;
  let short = 0;
  let busChanges = 0;
  let modeChanges = 0;
  let prevMode = OUTPUT_SURROUND;
  let prevBus = F_BUS0_INVERT | F_BUS1_INVERT; // mode 2 in surround
  const total = { frames: 0, commands: 0, equalFrames: 0, operandDiffs: 0, opcodeDiffs: 0, lengthDiffs: 0, heapAddrs: 0, otherAddrs: 0, outputAddrs: 0, classDiffs: 0, interleaveW1: 0 };
  const heapDeltas = new Map<number, number>();
  const outputDeltas = new Map<number, number>();
  // Addresses outside the audio heap (instrument and sound blobs in the general heap): the same console
  // address must always meet the same engine address, and the other way round.
  const c2e = new Map<number, number>();
  const e2c = new Map<number, number>();
  let pairingBreaks = 0;

  for (let idx = 0; idx <= lastFrame; idx++) {
    const fl = flag(idx);
    if (fl & F_ALIGNED) aligned++;
    if (fl & F_EMPTY) {
      empty++;
      if (idx >= startFrame) throw new Error(`console frame ${idx} is empty after the start`);
      continue;
    }
    const bus = fl & 0xf;
    if (modeOf(fl) !== prevMode) {
      prevMode = modeOf(fl);
      e.setOutputMode(prevMode);
      prevBus = -1; // audio_setOutputMode sets both buses again
      modeChanges++;
      if (verbose) console.log(`  frame ${idx}: output mode ${prevMode}`);
    }
    if (bus !== prevBus) {
      for (const b of [0, 1]) {
        const second = (bus & (b ? F_BUS1_SECOND : F_BUS0_SECOND)) !== 0;
        const invert = (bus & (b ? F_BUS1_INVERT : F_BUS0_INVERT)) !== 0;
        e.setBusReverbMode(b, busMode(second, invert, (fl & F_SURROUND) !== 0));
      }
      if (verbose) console.log(`  frame ${idx}: bus reverb flags 0x${bus.toString(16)}`);
      if (prevBus >= 0) busChanges++;
      prevBus = bus;
    }
    if (idx === startFrame) e.playSequence(sequence, { volume });
    e.forceAiLen(aiLen(idx));
    e.frame();
    const want = lists.get(idx);
    if (!want) continue;
    if (want.frameSamples !== h(H_FRAME_SAMPLES)) short++;
    const got = e.lastCommands();
    total.frames++;
    total.commands += want.words.length / 2;
    let diffs = 0;
    let firstDiff = '';
    if (got.length !== want.words.length) {
      total.lengthDiffs++;
      diffs++;
      firstDiff = `${want.words.length / 2} commands on the console, ${got.length / 2} in the engine`;
    }
    const n = Math.min(got.length, want.words.length) / 2;
    let outC = -1;
    let outE = -1;
    for (let i = 0; i < n; i++) {
      const c = [want.words[i * 2], want.words[i * 2 + 1]];
      const g = [got[i * 2], got[i * 2 + 1]];
      const op = c[0] >>> 24;
      if (op !== g[0] >>> 24) {
        total.opcodeDiffs++;
        if (!diffs++) firstDiff = `command ${i}: opcode ${op} on the console, ${g[0] >>> 24} in the engine`;
        continue;
      }
      const a = ADDRESS[op];
      if (a) {
        const ca = c[a[0]] & 0xffffff;
        const ga = g[a[0]] & 0xffffff;
        c[a[0]] = (c[a[0]] & ~a[1]) >>> 0;
        g[a[0]] = (g[a[0]] & ~a[1]) >>> 0;
        const cin = ca >= heapC.base && ca < heapC.base + heapC.length;
        const gin = ga >= heapE.base && ga < heapE.base + heapE.length;
        const isOutput = op === A_SAVEBUFF && i > 0 && want.words[(i - 1) * 2] >>> 24 === A_INTERLEAVE;
        if (cin !== gin) {
          total.classDiffs++;
          if (!diffs++) firstDiff = `command ${i}: address in the audio heap on one side only`;
        } else if (isOutput) {
          // The frame's output buffer: one of three (gAudioFrameCount % 3), so its distance to the
          // engine's depends on the empty frames. Inside a frame the four saves must be 184 samples apart.
          if (outC < 0) [outC, outE] = [ca, ga];
          total.outputAddrs++;
          const d = ca - heapC.base - (ga - heapE.base);
          outputDeltas.set(d, (outputDeltas.get(d) ?? 0) + 1);
          if (ca - outC !== ga - outE) {
            total.operandDiffs++;
            if (!diffs++) firstDiff = `command ${i}: output save at +${ca - outC} on the console, +${ga - outE} in the engine`;
          }
        } else if (cin) {
          total.heapAddrs++;
          const d = ca - heapC.base - (ga - heapE.base);
          heapDeltas.set(d, (heapDeltas.get(d) ?? 0) + 1);
        } else {
          total.otherAddrs++;
          if ((c2e.has(ca) && c2e.get(ca) !== ga) || (e2c.has(ga) && e2c.get(ga) !== ca)) pairingBreaks++;
          c2e.set(ca, ga);
          e2c.set(ga, ca);
        }
      }
      if (op === A_INTERLEAVE && c[1] !== g[1]) {
        // n_aInterleave sets w0 only (n_abi.h): w1 is what an earlier list left in that slot.
        total.interleaveW1++;
        c[1] = g[1] = 0;
      }
      if (c[0] !== g[0] || c[1] !== g[1]) {
        total.operandDiffs++;
        if (!diffs++) firstDiff = `command ${i}: ${c.map((x) => x.toString(16)).join(' ')} on the console, ${g.map((x) => x.toString(16)).join(' ')} in the engine (addresses masked)`;
      }
    }
    if (!diffs) total.equalFrames++;
    if (verbose || diffs) {
      console.log(`  frame ${idx} (start${idx >= startFrame ? '+' : ''}${idx - startFrame}): ${want.words.length / 2} commands, ${want.frameSamples} samples: ${diffs ? `DIFFERENT: ${firstDiff}` : 'equal'}`);
    }
  }

  const fmt = (m: Map<number, number>) => [...m].sort((x, y) => y[1] - x[1]).map(([d, n]) => `${d >= 0 ? '+' : ''}${d} (${n})`).join(', ') || 'none';
  console.log(`replayed ${lastFrame + 1} console frames: ${empty} empty (no engine frame), ${modeChanges} output mode changes, ${busChanges} bus reverb changes, output buffer shifted by 0x10 in ${aligned}`);
  console.log(`compared ${total.frames} lists, ${total.commands} commands (${short} short frames among them)`);
  console.log(`  equal lists: ${total.equalFrames} of ${total.frames}`);
  console.log(`  differences: ${total.lengthDiffs} list lengths, ${total.opcodeDiffs} opcodes, ${total.operandDiffs} operands, ${total.classDiffs} address classes`);
  console.log(`  A_INTERLEAVE w1 (never written by the C) differs in ${total.interleaveW1} commands: not counted`);
  console.log(`  audio heap addresses: ${total.heapAddrs}; console offset minus engine offset: ${fmt(heapDeltas)}`);
  console.log(`  output buffer addresses: ${total.outputAddrs}; console offset minus engine offset: ${fmt(outputDeltas)}`);
  console.log(`  addresses outside the audio heap: ${total.otherAddrs} uses of ${c2e.size} console and ${e2c.size} engine addresses; pairing broken ${pairingBreaks} times`);
  const ok = total.equalFrames === total.frames && pairingBreaks === 0 && heapDeltas.size <= 1 && c2e.size === e2c.size;
  console.log(ok ? 'RESULT: the engine builds the same command lists' : 'RESULT: DIFFERENT');
  return ok ? 0 : 1;
}

const [cmd, ...rest] = process.argv.slice(2);
const opt = (name: string): string | undefined => {
  const i = rest.indexOf(name);
  return i >= 0 ? rest.splice(i, 2)[1] : undefined;
};
const verbose = rest.includes('--verbose') && rest.splice(rest.indexOf('--verbose'), 1).length > 0;
if (cmd === 'probes' && rest.length >= 1) {
  const volume = Number(opt('--volume') ?? 0x7fff);
  const startCall = Number(opt('--start') ?? 60);
  process.stdout.write(probes(Number(rest[0]), volume, startCall));
} else if (cmd === 'compare' && rest.length >= 1) {
  const romPath = opt('--rom') ?? resolve(process.env.CONKER_ROM_DIR ?? resolve(here, '../..'), 'baserom.us.z64');
  if (!existsSync(romPath)) throw new Error(`no US ROM at ${romPath} (--rom PATH)`);
  process.exit(await compare(rest[0], romPath, verbose));
} else {
  console.error('usage: acmd-console.ts probes SEQUENCE [--volume N] [--start CALL] | compare TRACE.bin [--rom PATH] [--verbose]');
  process.exit(2);
}
