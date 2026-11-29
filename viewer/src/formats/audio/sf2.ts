// SoundFont 2.01 writer for the bank's instruments. Pure: bytes out.
//
// Mapping (an approximation: the N64 envelope is linear in volume, the SoundFont one is not):
//  - one preset per instrument: bank = number >> 7, preset = number & 127, the same split the
//    game's program change uses (bank controller 0x20 * 128 + program);
//  - one instrument zone per sound: keyRange keyMin..keyMax, velRange velocityMin..velocityMax,
//    overridingRootKey keyBase and fineTune detune (the game plays key k at
//    (k - keyBase) * 100 + detune cents: n_csplayer.c:__n_CSPHandleMIDIMsg);
//  - loop: sampleModes 1 with the wave table's loop points;
//  - attack/decay/release times (us) to timecents; decayTime -1 (never ends) keeps the attack
//    level as the sustain level; sustain = decayVolume relative to attackVolume, in centibels;
//  - initialAttenuation from instrument volume * sample volume; pan from samplePan.

import type { Envelope, KeyMap } from './bank.ts';

export interface Sf2Sound {
  /** Index into `samples`. */
  sample: number;
  keyMap: KeyMap;
  envelope: Envelope;
  samplePan: number;
  sampleVolume: number;
}

export interface Sf2Instrument {
  number: number;
  name: string;
  volume: number;
  sounds: Sf2Sound[];
}

export interface Sf2Sample {
  name: string;
  pcm: Int16Array;
  rate: number;
  rootKey: number;
  loop?: { start: number; end: number };
}

class W {
  parts: Uint8Array[] = [];
  len = 0;
  push(b: Uint8Array) {
    this.parts.push(b);
    this.len += b.length;
  }
  bytes(): Uint8Array {
    const out = new Uint8Array(this.len);
    let p = 0;
    for (const b of this.parts) {
      out.set(b, p);
      p += b.length;
    }
    return out;
  }
}

const ascii = (s: string, n: number) => {
  const b = new Uint8Array(n);
  for (let i = 0; i < Math.min(s.length, n - 1); i++) b[i] = s.charCodeAt(i) & 0x7f;
  return b;
};

function chunk(id: string, body: Uint8Array): Uint8Array {
  const pad = body.length & 1;
  const b = new Uint8Array(8 + body.length + pad);
  b.set(ascii(id, 5).subarray(0, 4), 0);
  new DataView(b.buffer).setUint32(4, body.length, true);
  b.set(body, 8);
  return b;
}

function list(type: string, kids: Uint8Array[]): Uint8Array {
  const w = new W();
  w.push(ascii(type, 5).subarray(0, 4));
  for (const k of kids) w.push(k);
  return chunk('LIST', w.bytes());
}

/** A little-endian record builder. */
class Rec {
  b: number[] = [];
  u8(v: number) {
    this.b.push(v & 0xff);
  }
  u16(v: number) {
    this.b.push(v & 0xff, (v >> 8) & 0xff);
  }
  u32(v: number) {
    this.b.push(v & 0xff, (v >>> 8) & 0xff, (v >>> 16) & 0xff, (v >>> 24) & 0xff);
  }
  name(s: string) {
    for (const x of ascii(s, 20)) this.b.push(x);
  }
  out() {
    return new Uint8Array(this.b);
  }
}

const timecents = (us: number) => (us <= 0 ? -12000 : Math.max(-12000, Math.min(8000, Math.round(1200 * Math.log2(us / 1e6)))));
const centibels = (ratio: number) => (ratio <= 0 ? 1440 : Math.max(0, Math.min(1440, Math.round(-200 * Math.log10(ratio)))));

// SoundFont generator operators.
const G = {
  pan: 17,
  attackVolEnv: 34,
  decayVolEnv: 36,
  sustainVolEnv: 37,
  releaseVolEnv: 38,
  instrument: 41,
  keyRange: 43,
  velRange: 44,
  initialAttenuation: 48,
  fineTune: 52,
  sampleID: 53,
  sampleModes: 54,
  overridingRootKey: 58,
};

export function writeSf2(name: string, instruments: Sf2Instrument[], samples: Sf2Sample[]): Uint8Array {
  // sdta: every sample followed by 46 zero samples.
  const starts: number[] = [];
  let total = 0;
  for (const s of samples) {
    starts.push(total);
    total += s.pcm.length + 46;
  }
  const smpl = new Uint8Array(total * 2);
  const dv = new DataView(smpl.buffer);
  samples.forEach((s, i) => {
    for (let k = 0; k < s.pcm.length; k++) dv.setInt16((starts[i] + k) * 2, s.pcm[k], true);
  });

  const phdr = new Rec();
  const pbag = new Rec();
  const pgen = new Rec();
  const inst = new Rec();
  const ibag = new Rec();
  const igen = new Rec();
  const shdr = new Rec();
  let pgenN = 0;
  let igenN = 0;
  let ibagN = 0;
  const gen = (r: Rec, op: number, amount: number) => {
    r.u16(op);
    r.u16(amount & 0xffff);
  };
  const range = (r: Rec, op: number, lo: number, hi: number) => {
    r.u16(op);
    r.u8(Math.min(lo, hi));
    r.u8(Math.max(lo, hi));
  };
  instruments.forEach((ins, ii) => {
    phdr.name(ins.name);
    phdr.u16(ins.number & 0x7f);
    phdr.u16(ins.number >> 7);
    phdr.u16(ii); // one bag per preset
    phdr.u32(0);
    phdr.u32(0);
    phdr.u32(0);
    pbag.u16(pgenN);
    pbag.u16(0);
    gen(pgen, G.instrument, ii);
    pgenN++;
    inst.name(ins.name);
    inst.u16(ibagN);
    for (const s of ins.sounds) {
      ibag.u16(igenN);
      ibag.u16(0);
      ibagN++;
      const km = s.keyMap;
      const env = s.envelope;
      range(igen, G.keyRange, km.keyMin & 0x7f, km.keyMax & 0x7f);
      range(igen, G.velRange, km.velocityMin & 0x7f, km.velocityMax & 0x7f);
      gen(igen, G.pan, Math.round(((s.samplePan - 64) / 64) * 500));
      gen(igen, G.initialAttenuation, centibels(((ins.volume / 127) * s.sampleVolume) / 127));
      gen(igen, G.attackVolEnv, timecents(env.attackTime));
      if (env.decayTime === -1) {
        gen(igen, G.decayVolEnv, -12000);
        gen(igen, G.sustainVolEnv, 0);
      } else {
        gen(igen, G.decayVolEnv, timecents(env.decayTime));
        gen(igen, G.sustainVolEnv, centibels(env.attackVolume ? env.decayVolume / env.attackVolume : 0));
      }
      gen(igen, G.releaseVolEnv, timecents(env.releaseTime));
      gen(igen, G.overridingRootKey, km.keyBase & 0x7f);
      gen(igen, G.fineTune, km.detune);
      gen(igen, G.sampleModes, samples[s.sample].loop ? 1 : 0);
      gen(igen, G.sampleID, s.sample);
      igenN += 12;
    }
  });
  // Terminal records.
  phdr.name('EOP');
  phdr.u16(0);
  phdr.u16(0);
  phdr.u16(instruments.length);
  phdr.u32(0);
  phdr.u32(0);
  phdr.u32(0);
  pbag.u16(pgenN);
  pbag.u16(0);
  gen(pgen, 0, 0);
  inst.name('EOI');
  inst.u16(ibagN);
  ibag.u16(igenN);
  ibag.u16(0);
  gen(igen, 0, 0);
  samples.forEach((s, i) => {
    shdr.name(s.name);
    shdr.u32(starts[i]);
    shdr.u32(starts[i] + s.pcm.length);
    const ls = s.loop ? s.loop.start : 0;
    const le = s.loop ? s.loop.end : s.pcm.length;
    shdr.u32(starts[i] + ls);
    shdr.u32(starts[i] + le);
    shdr.u32(s.rate);
    shdr.u8(s.rootKey & 0x7f);
    shdr.u8(0);
    shdr.u16(0);
    shdr.u16(1); // mono
  });
  shdr.name('EOS');
  for (let i = 0; i < 26; i++) shdr.u8(0);
  const mod = new Uint8Array(10);

  const ver = new Rec();
  ver.u16(2);
  ver.u16(1);
  const info = list('INFO', [
    chunk('ifil', ver.out()),
    chunk('isng', ascii('EMU8000', 8)),
    chunk('INAM', ascii(name, name.length + 2 - (name.length & 1))),
    chunk('ISFT', ascii('Conker Explorer', 16)),
  ]);
  const sdta = list('sdta', [chunk('smpl', smpl)]);
  const pdta = list('pdta', [
    chunk('phdr', phdr.out()),
    chunk('pbag', pbag.out()),
    chunk('pmod', mod),
    chunk('pgen', pgen.out()),
    chunk('inst', inst.out()),
    chunk('ibag', ibag.out()),
    chunk('imod', mod),
    chunk('igen', igen.out()),
    chunk('shdr', shdr.out()),
  ]);
  const w = new W();
  w.push(ascii('sfbk', 5).subarray(0, 4));
  w.push(info);
  w.push(sdta);
  w.push(pdta);
  return chunk('RIFF', w.bytes());
}
