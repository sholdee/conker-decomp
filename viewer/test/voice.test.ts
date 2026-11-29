import { readFileSync } from 'node:fs';
import { resolve } from 'node:path';
import { describe, expect, it } from 'vitest';
import { rangeBytes } from '../src/core/bytes.ts';
import { decodeHuffSet, walkTree, type HuffTablesValue } from '../src/formats/voice/huffman.ts';
import { voiceBank, type VoiceValue } from '../src/formats/voice/index.ts';
import { cleanMp3, decodeCue, findMirror, MIRROR_MIN, parseHeader, parseStream } from '../src/formats/voice/stream.ts';
import { ALL, explorer, hasRom } from './roms.ts';

// ---- synthetic streams (no ROM data) ---------------------------------------------------------

/** One MPEG-2 layer III mono frame: 24 kbps, 22050 Hz, no CRC: 78 (+1 padding) bytes. */
function frame(opts: { copyright?: boolean; padding?: boolean; kbpsIndex?: number; fill?: number } = {}): number[] {
  const bi = opts.kbpsIndex ?? 3;
  const h = [0xff, 0xf3, (bi << 4) | (opts.padding ? 2 : 0), 0xc0 | (opts.copyright ? 8 : 0)];
  const br = [0, 8000, 16000, 24000, 32000, 40000, 48000, 56000, 64000][bi];
  const size = Math.trunc((br * 72) / 22050) + (opts.padding ? 1 : 0);
  return [...h, ...new Array(size - 4).fill(opts.fill ?? 0x11)];
}
const cue = (expr: number, value: number) => [
  0x4c, 0x3a, 0x01, expr + 1,
  0x80 | ((value >> 21) & 0x7f), 0x80 | ((value >> 14) & 0x7f), 0x80 | ((value >> 7) & 0x7f), 0x80 | (value & 0x7f), 0,
];

describe('voice stream walk (synthetic)', () => {
  it('reads the header fields mp3_syncFrame reads', () => {
    const h = parseHeader(new Uint8Array([0xff, 0xf3, 0x32, 0xc8]), 0);
    expect(h).toMatchObject({ id: 0, layer: 1, protectionBit: 1, bitrateIndex: 3, sampleRateIndex: 0, paddingBit: 1, mode: 3, copyright: 1 });
  });

  it('frames sizes follow bitrate * 72 / sampleRate + padding', () => {
    const b = new Uint8Array([...frame(), ...frame({ padding: true }), ...frame({ kbpsIndex: 5 })]);
    const p = parseStream(b);
    expect(p.frames.map((f) => f.end - f.offset)).toEqual([78, 79, 130]);
    expect(p.frames.every((f) => f.sideInfoLen === 9 && f.headerLen === 4)).toBe(true);
    expect(p.endReason).toBe('end of data');
    expect(p.streamEnd).toBe(b.length);
  });

  it('reads a NUL-terminated cue after a copyright frame, except after frame 0', () => {
    const b = new Uint8Array([...frame(), ...frame({ copyright: true }), ...cue(4, 2304), ...frame()]);
    const p = parseStream(b);
    expect(p.frames).toHaveLength(3);
    expect(p.cues).toHaveLength(1);
    const c = p.cues[0];
    expect(c).toMatchObject({ frame: 1, start: 156, end: 165, type: 0x4c, expression: 4, value: 2304, morphDuration: 6, sample: 576 });
    expect(cleanMp3(b, p.frames)).toHaveLength(78 * 3);
    // frame 0 never gets its cue read (mp3_decodeLayer3 returns 0 for it): the cue's 'L' ends the stream
    const b0 = new Uint8Array([...frame({ copyright: true }), ...cue(4, 2304), ...frame()]);
    const p0 = parseStream(b0);
    expect(p0.frames).toHaveLength(1);
    expect(p0.cues).toHaveLength(0);
    expect(p0.endReason).toBe('no sync');
    expect(p0.endByte).toBe(0x4c);
  });

  it('decodes the cue fields like face_processMessages', () => {
    expect(decodeCue([0x4c, 0x3a, 1, 1, 0x80, 0x80, 0x80, 0x80])).toMatchObject({ expression: 0, value: 0, morphDuration: 20 });
    expect(decodeCue([0x4c, 0x3a, 1, 3, 0x80, 0x89, 0xdf, 0xab]).value).toBe((9 << 14) | (0x5f << 7) | 0x2b);
    expect(decodeCue([0x41, 0x42]).kind).toBe('other');
  });

  it('stops at the first byte that is not 0xFF/0xF3 and classifies the trailer', () => {
    const id3 = [0x54, 0x41, 0x47, ...new Array(125).fill(0x20)];
    const b = new Uint8Array([...frame(), ...frame(), ...id3, 1, 2, 3]);
    const p = parseStream(b);
    expect(p.frames).toHaveLength(2);
    expect(p.streamEnd).toBe(156);
    expect(p.trailer.map((t) => [t.kind, t.end - t.start])).toEqual([
      ['id3v1', 128],
      ['unread', 3],
    ]);
  });

  it('finds byte-reversed copies of earlier bytes in the trailer', () => {
    const body = Array.from({ length: 64 }, (_, i) => (i * 37 + 11) & 0xff);
    const src = body.slice(10, 40); // 30 bytes
    const b = new Uint8Array([...body, ...src.slice().reverse(), 0x01, 0x02, 0x03]);
    const m = findMirror(b, 64, b.length);
    expect(m.mirror).toEqual([{ at: 64, length: 30, source: 10 }]);
    expect(m.unmatched).toBe(3);
    // shorter than MIRROR_MIN: not reported
    const c = new Uint8Array([...body, ...body.slice(0, MIRROR_MIN - 1).reverse()]);
    expect(findMirror(c, 64, c.length)).toEqual({ mirror: [], unmatched: MIRROR_MIN - 1 });
  });

  it('ends on a header that changes mode, as mp3_syncFrame does', () => {
    const stereo = frame();
    stereo[3] = 0x00;
    const p = parseStream(new Uint8Array([...frame(), ...stereo, ...frame()]));
    expect(p.frames).toHaveLength(1);
  });

  it('never throws on garbage', () => {
    for (const b of [new Uint8Array(0), new Uint8Array([0xff]), new Uint8Array([0xff, 0xf3]), new Uint8Array([0xff, 0xf3, 0x00, 0xc0, 1]), new Uint8Array([0xff, 0xff, 0xff, 0xff])]) {
      expect(() => parseStream(b)).not.toThrow();
    }
  });
});

// ---- Huffman trees against the C's own (unreferenced) code tables -------------------------------

const cSrc = readFileSync(resolve(import.meta.dirname, '../../conker/src/game/Audio/Mp3Decoder/mp3decoder.c'), 'utf8');

/** gMp3HuffCodes* from mp3decoder.c: name -> [x, y, hlen, code (bit-reversed)][] */
function cHuffTables(): { byIndex: string[]; codes: Map<string, number[][]> } {
  const codes = new Map<string, number[][]>();
  const re = /static const Mp3HuffCode (gMp3HuffCodes\w+)\[\] = \{([\s\S]*?)\n\};/g;
  for (const m of cSrc.matchAll(re)) {
    const list = [...m[2].matchAll(/\{\s*(\d+),\s*(\d+),\s*(\d+),\s*0x([0-9A-F]+)\s*\}/g)].map((x) => [+x[1], +x[2], +x[3], parseInt(x[4], 16)]);
    codes.set(m[1], list.filter((c) => c[2] !== 100));
  }
  const t = /gMp3HuffTables\[34\] = \{([\s\S]*?)\};/.exec(cSrc)![1];
  const byIndex = t.split(',').map((s) => s.trim()).filter(Boolean);
  return { byIndex, codes };
}

const reverse = (bits: string) => [...bits].reverse().join('');

describe('Huffman tree walk', () => {
  it('walks a hand-made tree', () => {
    // root -> (0: leaf x=1 y=2) (1: leaf x=3 y=4)
    const t = new Uint8Array([1, 2, 0xff, 0xff, 0, 0, 1, 2, 0, 0, 3, 4]);
    expect(walkTree(t, 0).codes).toEqual([
      { x: 1, y: 2, bits: '0' },
      { x: 3, y: 4, bits: '1' },
    ]);
  });
});

for (const v of ALL) {
  describe.skipIf(!hasRom(v))(`voice ${v}`, () => {
    it('decodes every voice stream, accounting for every byte', async () => {
      const ex = await explorer(v);
      const bank = voiceBank(ex);
      expect(bank).toBe(v === 'ects' ? 0x17 : 0x16);
      const inBank = [...ex.assets.values()].filter((a) => a.bank === 0x16 && a.path!.length === 2);
      const streams = inBank.filter((a) => a.format === 'voice');
      expect(streams.length).toBe(v === 'ects' ? 377 : v === 'debug' ? 450 : 453);
      // every asset of the bank is a stream
      expect(streams.length).toBe(inBank.length);
      let cues = 0, unread = 0, mirrored = 0;
      for (const a of streams) {
        const d = await ex.decode(a);
        const val = d.value as VoiceValue;
        const len = ex.unpacked(a).length;
        expect(d.warnings ?? [], a.id).toEqual([]);
        expect(rangeBytes([...d.covered, ...(d.padding ?? [])]), a.id).toBe(len);
        expect(val.frameCount, a.id).toBeGreaterThan(0);
        expect(val.first, a.id).toMatchObject({ id: 0, layer: 1, sampleRateIndex: 0, mode: 3 });
        expect(val.bytes.frames + val.bytes.cues + val.bytes.id3 + val.bytes.unread).toBe(len);
        for (const c of val.cues) {
          expect(c.bytes.length).toBe(8);
          expect(c.type).toBe(0x4c);
        }
        cues += val.cues.length;
        // the reversed-copy runs say what they claim
        const u = ex.unpacked(a);
        for (const r of val.mirror) for (let q = 0; q < r.length; q++) expect(u[r.at + q]).toBe(u[r.source + r.length - 1 - q]);
        expect(val.bytes.mirrored).toBeLessThanOrEqual(val.bytes.unread);
        unread += val.bytes.unread;
        mirrored += val.bytes.mirrored;
      }
      expect(cues).toBeGreaterThan(5000);
      // most of the unread tail bytes are byte-reversed copies of earlier stream bytes
      expect(mirrored / unread).toBeGreaterThan(0.75);
    });

    it('exports a clean MP3 and cues for a stream', async () => {
      const ex = await explorer(v);
      const a = [...ex.assets.values()].find((x) => x.format === 'voice' && x.path![1] === 0)!;
      const [mp3] = await ex.export(a.id, 'mp3');
      const bytes = mp3.data as Uint8Array;
      const p = parseStream(bytes);
      const d = (await ex.decode(a)).value as VoiceValue;
      expect(p.frames.length).toBe(d.frameCount);
      expect(p.cues.length).toBe(0);
      expect(p.streamEnd).toBe(bytes.length);
      const [cj] = await ex.export(a.id, 'cues');
      expect(JSON.parse(cj.data as string).cues.length).toBe(d.cues.length);
    });

    // ECTS has no decoder tables in its audio bank (retail 17 holds entries 0-3 only there).
    if (v === 'ects') {
      it('has no MP3 decoder tables in the audio bank', async () => {
        const ex = await explorer(v);
        expect(ex.retailNode([0x17])!.children!.length).toBe(4);
        expect([...ex.assets.values()].filter((a) => a.format === 'mp3tables')).toEqual([]);
      });
    } else {
      it('decodes the decoder Huffman tables fully, matching the C code lists', async () => {
        const ex = await explorer(v);
        const parts = [...ex.assets.values()].filter((a) => a.format === 'mp3tables');
        expect(parts.map((a) => a.id)).toEqual(v === 'debug' ? ['t/23/4'] : ['t/23/4', 't/23/5', 't/23/6']);
        const { byIndex, codes } = cHuffTables();
        for (const a of parts) {
          const d = await ex.decode(a);
          expect(d.warnings ?? [], a.id).toEqual([]);
          expect(rangeBytes([...d.covered, ...(d.padding ?? [])]), a.id).toBe(ex.unpacked(a).length);
          const val = d.value as HuffTablesValue;
          const hasLookup = val.part === 'fast' || val.part === 'combined';
          for (const t of val.tables) expect(t.fast?.length ?? 0, `${a.id} table ${t.index}`).toBe(hasLookup ? 256 : 0);
          if (val.part !== 'trees' && val.part !== 'combined') continue;
          for (const t of val.tables) {
            if (t.index === 0) {
              expect(t.treeOffset).toBeNull();
              continue;
            }
            const want = codes.get(byIndex[t.index])!.map(([x, y, len, code]) => `${x},${y},${len},${code}`).sort();
            const got = t.codes.map((c) => `${c.x},${c.y},${c.bits.length},${parseInt(reverse(c.bits), 2)}`).sort();
            expect(got, `table ${t.index}`).toEqual(want);
            expect(t.fastMismatches).toBe(0);
          }
        }
      });
    }
  });
}

it('reports holes in tree data', () => {
  // offsets: table 1 at 0; a tree with one stray node after it
  const offsets = new Uint8Array(34 * 4);
  const trees = new Uint8Array([1, 2, 0xff, 0xff, 0, 0, 0, 0, 0, 0, 0, 1, 9, 9, 9, 9]);
  const d = decodeHuffSet({ offsets, offsetsBase: 0, fast: null, trees, treeBase: 0, treesStart: 0 }, 'trees', 'retail');
  expect(d.warnings.some((w) => w.includes('not understood'))).toBe(true);
});
