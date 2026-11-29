// RIFF WAVE writer: 16-bit PCM, mono by default or interleaved channels, with an optional 'smpl' chunk
// (unity note, fine tune, one forward loop). Pure: bytes out.

export interface WavLoop {
  /** First sample of the loop. */
  start: number;
  /** One past the last sample of the loop (the smpl chunk stores the last sample, inclusive). */
  end: number;
  /** 0 = forever. */
  playCount: number;
}

export interface WavOptions {
  rate: number;
  /** Channels interleaved in `pcm`. Default 1. */
  channels?: number;
  /**
   * The MIDI note (fractional) at which the sample plays at its stored rate. Written to the smpl
   * chunk as dwMIDIUnityNote plus dwMIDIPitchFraction (the fraction of a semitone above it).
   */
  unity?: number;
  loop?: WavLoop;
}

export function writeWav(pcm: Int16Array, o: WavOptions): Uint8Array {
  const dataLen = pcm.length * 2;
  const channels = o.channels ?? 1;
  const smpl = o.loop !== undefined || o.unity !== undefined;
  const smplLen = smpl ? 36 + (o.loop ? 24 : 0) : 0;
  const total = 12 + 24 + 8 + dataLen + (dataLen & 1) + (smpl ? 8 + smplLen : 0);
  const buf = new Uint8Array(total);
  const dv = new DataView(buf.buffer);
  let p = 0;
  const tag = (s: string) => {
    for (let i = 0; i < 4; i++) buf[p++] = s.charCodeAt(i);
  };
  const u32 = (v: number) => {
    dv.setUint32(p, v >>> 0, true);
    p += 4;
  };
  const u16 = (v: number) => {
    dv.setUint16(p, v, true);
    p += 2;
  };
  tag('RIFF');
  u32(total - 8);
  tag('WAVE');
  tag('fmt ');
  u32(16);
  u16(1); // PCM
  u16(channels);
  u32(o.rate);
  u32(o.rate * 2 * channels);
  u16(2 * channels);
  u16(16);
  tag('data');
  u32(dataLen);
  for (let i = 0; i < pcm.length; i++) {
    dv.setInt16(p, pcm[i], true);
    p += 2;
  }
  if (dataLen & 1) p++;
  if (smpl) {
    tag('smpl');
    u32(smplLen);
    u32(0); // manufacturer
    u32(0); // product
    u32(Math.round(1e9 / o.rate)); // sample period, ns
    const unity = Math.max(0, Math.min(127, o.unity ?? 60));
    const note = Math.floor(unity + 1e-9);
    u32(note);
    u32(Math.min(0xffffffff, Math.round((unity - note) * 0x100000000)) >>> 0);
    u32(0); // SMPTE format
    u32(0); // SMPTE offset
    u32(o.loop ? 1 : 0);
    u32(0); // sampler data
    if (o.loop) {
      u32(0); // cue point id
      u32(0); // forward loop
      u32(o.loop.start);
      u32(Math.max(o.loop.start, o.loop.end - 1));
      u32(0); // fraction
      u32(o.loop.playCount);
    }
  }
  return buf;
}
