// VADPCM: the N64's ADPCM sample format, decoded the way the audio microcode's ADPCM command does it.
//
// The game does not decode ADPCM on the CPU. n_alAdpcmPull (src/init/Audio/AdpcmLoad/adpcmload.c)
// builds audio commands: n_aLoadADPCM loads the book (order * 2 * npredictors * 8 bytes), and
// n_aADPCMdec decodes 9-byte frames into 16 samples each, carrying the last 16 output samples as the
// state (dc_state). At a loop end it restarts from frame (loop.start >> 4) + 1 with the loop's
// stored ADPCM_STATE as the state (aSetLoop + A_LOOP), so the first samples of the loop pass come
// straight from that state. The per-frame arithmetic below is the public VADPCM algorithm (the
// predictor book convolved with the last `order` outputs, plus the scaled residuals, in 1/2048
// fixed point, saturated to 16 bits).

/** One predictor's 8 x (order + 8) table, expanded from the book as the microcode uses it. */
export type PredictorTable = Int32Array[];

/**
 * Expands book[pred][order][8] (flattened, s16) into one table per predictor. Row i holds the
 * weights of the `order` previous outputs and of the residuals 0..i-1 for output sample i.
 */
// src: include/2.0L/PR/libaudio.h:ALADPCMBook (book[order][npredictors][8], 8-byte aligned)
export function expandBook(order: number, npredictors: number, coefs: ArrayLike<number>): PredictorTable[] {
  const out: PredictorTable[] = [];
  for (let p = 0; p < npredictors; p++) {
    const t: Int32Array[] = Array.from({ length: 8 }, () => new Int32Array(order + 8));
    for (let j = 0; j < order; j++) for (let k = 0; k < 8; k++) t[k][j] = coefs[(p * order + j) * 8 + k];
    for (let k = 1; k < 8; k++) t[k][order] = t[k - 1][order - 1];
    t[0][order] = 1 << 11;
    for (let k = 1; k < 8; k++) {
      let j = 0;
      for (; j < k; j++) t[j][k + order] = 0;
      for (; j < 8; j++) t[j][k + order] = t[j - k][order];
    }
    out.push(t);
  }
  return out;
}

const clamp16 = (x: number) => (x > 32767 ? 32767 : x < -32768 ? -32768 : x);

/**
 * Decodes one 9-byte frame at in[o] into out[oo..oo+16). `state` holds the previous 16 outputs and
 * is updated to this frame's outputs. Throws if the frame names a predictor the book does not have:
 * the wave ROM ranges come from the bank, so this is the check that a range really holds frames.
 */
// src: src/libultra/audio/n_abi.h:n_aADPCMdec (the A_ADPCM command; flags A_INIT: zero state,
//      A_LOOP: state from aSetLoop), issued by src/init/Audio/AdpcmLoad/adpcmload.c:_decodeChunk.
//      The arithmetic runs in the RSP microcode, not in C; this is the public VADPCM algorithm.
export function decodeFrame(inp: Uint8Array, o: number, tables: PredictorTable[], order: number, state: Int32Array, out: Int16Array, oo: number): void {
  const header = inp[o];
  const scale = 1 << (header >> 4);
  const t = tables[header & 0xf];
  if (!t) throw new Error(`ADPCM frame at 0x${o.toString(16)} uses predictor ${header & 0xf}, but the book has ${tables.length}`);
  const ix = new Int32Array(16);
  for (let i = 0; i < 8; i++) {
    const c = inp[o + 1 + i];
    const hi = c >> 4;
    const lo = c & 0xf;
    ix[i * 2] = (hi > 7 ? hi - 16 : hi) * scale;
    ix[i * 2 + 1] = (lo > 7 ? lo - 16 : lo) * scale;
  }
  const vec = new Int32Array(order + 8);
  for (let half = 0; half < 2; half++) {
    // The previous `order` outputs: the last ones of the previous frame, then of the first half.
    for (let i = 0; i < order; i++) vec[i] = half === 0 ? state[16 - order + i] : state[8 - order + i];
    for (let i = 0; i < 8; i++) {
      const n = half * 8 + i;
      vec[order + i] = ix[n];
      const row = t[i];
      let acc = 0;
      for (let j = 0; j < order + i; j++) acc += row[j] * vec[j];
      // floor(acc / 2048), then the current residual (its weight is 2048 / 2048).
      const s = clamp16(Math.floor(acc / 2048) + ix[n]);
      state[n] = s;
      out[oo + n] = s;
    }
  }
}

export interface DecodeOptions {
  /** Book from the wave table. */
  order: number;
  npredictors: number;
  coefs: ArrayLike<number>;
}

/** Decodes `nframes` frames from `data[start]` with zero initial state (A_INIT). */
// src: src/init/Audio/AdpcmLoad/adpcmload.c:n_alAdpcmPull, _decodeChunk
export function decodeAdpcm(data: Uint8Array, start: number, nframes: number, book: DecodeOptions): Int16Array {
  const tables = expandBook(book.order, book.npredictors, book.coefs);
  const out = new Int16Array(nframes * 16);
  const state = new Int32Array(16);
  for (let f = 0; f < nframes; f++) decodeFrame(data, start + f * 9, tables, book.order, state, out, f * 16);
  return out;
}

/**
 * One pass of a loop as the game plays it after jumping back: the samples [loop.start, loop.end)
 * where the frame holding loop.start comes from the stored loop state and the decoding of the next
 * frames starts from that state. Compare with the linear decode to check the stored state.
 */
// src: src/init/Audio/AdpcmLoad/adpcmload.c:n_alAdpcmPull (dc_lastsam = loop.start & 0xF;
//      dc_memin = base + 9 * ((loop.start >> 4) + 1); _decodeChunk(..., A_LOOP) after aSetLoop(dc_lstate))
export function decodeLoopPass(data: Uint8Array, start: number, loop: { start: number; end: number; state: ArrayLike<number> }, book: DecodeOptions): Int16Array {
  const tables = expandBook(book.order, book.npredictors, book.coefs);
  const first = loop.start >> 4;
  const lastFrame = (loop.end + 15) >> 4; // exclusive
  const buf = new Int16Array((lastFrame - first) * 16);
  const state = new Int32Array(16);
  for (let i = 0; i < 16; i++) {
    state[i] = loop.state[i];
    buf[i] = loop.state[i];
  }
  for (let f = first + 1; f < lastFrame; f++) decodeFrame(data, start + f * 9, tables, book.order, state, buf, (f - first) * 16);
  return buf.slice(loop.start & 0xf, (loop.start & 0xf) + (loop.end - loop.start));
}

/** Big-endian 16-bit PCM (AL_RAW16_WAVE) to samples. */
export function decodeRaw16(data: Uint8Array, start: number, samples: number): Int16Array {
  const out = new Int16Array(samples);
  for (let i = 0; i < samples; i++) out[i] = (data[start + i * 2] << 8) | data[start + i * 2 + 1];
  return out;
}
