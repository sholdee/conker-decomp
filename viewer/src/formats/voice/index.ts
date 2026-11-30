// Voice: the streamed MP3s (bank 0x16; bank 0x17 on the ECTS prototype) and the MP3 decoder's
// Huffman tables (bank 0x17 entries 4-6; one combined file, entry 4, on the debug ROM).
// Spec: docs/formats/voice.md.
//
//   src: src/init/Audio/Mp3Stream/mp3stream.c:mp3_startTrack  (rom_findPath(&size, 2, 22, id): ROM address + size)
//   src: src/game/Audio/Mp3Player/mp3player.c:mp3_playStream  (streams straight from ROM, uncompressed)

import type { Asset, Decoded, ExportFile } from '../../core/asset.ts';
import { s32 } from '../../core/bytes.ts';
import type { Explorer } from '../../core/explorer.ts';
import type { FormatModule } from '../../core/format.ts';
import { decodeHuffSet, FAST_SIZE, OFFSETS_SIZE, type HuffPart, type HuffTablesValue } from './huffman.ts';
import { cleanMp3, parseStream, SAMPLES_PER_FRAME, streamRanges, type Cue, type EndReason, type FrameHeader, type Id3v1, type MirrorRun } from './stream.ts';

/** This ROM's index of the bank that holds the voice streams: retail bank 0x16 (0x17 in ECTS, versions.ts `banks`). */
export function voiceBank(ex: Explorer): number {
  return ex.bank(0x16)!;
}

/** What the decomp says starts (or treats specially) a track id. Retail numbering (US/EU/debug). */
export function trackNotes(id: number): string[] {
  const n: string[] = [];
  // src: src/init/Audio/Mp3Stream/mp3stream.c:mp3_startTrack
  if (id === 210) n.push('played without the low-pass filter (mp3_startTrack)');
  // src: src/init/Audio/Tune/tune.c  (music_setDuck while a stream plays)
  if ((id >= 125 && id < 129) || id === 368 || id === 369 || id >= 457) n.push('does not duck the music while it plays (tune.c)');
  // src: src/game/Save/FrontEnd/frontend.c:save_updateSettingsAndCodesPage
  if ((id >= 0xbe && id <= 0xc0) || id === 0xc8 || id === 0xc9) n.push('a random pick when a front-end menu page changes (frontend.c)');
  // src: src/game/Hud/HudOverlay/hudoverlay.c:hud_updateCodeEntry
  if (id === 0xc1 || id === 0xc2) n.push('cheat code entry: a known word (hudoverlay.c)');
  if (id === 0xc3 || id === 0xc4) n.push('cheat code entry: cheat type 0x10 (hudoverlay.c)');
  if (id === 0xc5 || id === 0xc6) n.push('cheat code entry: an unknown code (hudoverlay.c)');
  if (id === 0xc7) n.push('cheat code entry: the same code entered twice (hudoverlay.c)');
  return n;
}

export interface VoiceFrame {
  offset: number;
  size: number;
  kbps: number;
  padding: number;
  copyright: number;
  mainDataBegin: number;
  part23Length: number;
  globalGain: number;
  blockType: number;
}

export interface VoiceValue {
  track: number;
  sampleRate: number;
  samplesPerFrame: number;
  frameCount: number;
  totalSamples: number;
  /** Seconds of audio (frames * 576 / sample rate). */
  duration: number;
  first: FrameHeader | null;
  /** Frames per bitrate (kbps). */
  bitrates: Record<number, number>;
  frames: VoiceFrame[];
  cues: Cue[];
  streamEnd: number;
  endReason: EndReason;
  endByte?: number;
  id3?: Id3v1;
  /** unread: bytes after the stream that the game never reads; mirrored: how many of them are a
   *  byte-reversed copy of earlier bytes of the file (ROM evidence of a tool artifact, see findMirror). */
  bytes: { frames: number; cues: number; id3: number; unread: number; mirrored: number; total: number };
  /** The unread trailer's reversed-copy runs (absolute offsets in the file). */
  mirror: MirrorRun[];
  /** Size of the clean .mp3 (frames only). */
  cleanSize: number;
  notes: string[];
}

function decodeVoice(b: Uint8Array, asset: Asset, ex: Explorer): Decoded<VoiceValue> {
  const p = parseStream(b);
  const { covered, padding } = streamRanges(p);
  const bitrates: Record<number, number> = {};
  let frameBytes = 0;
  const frames: VoiceFrame[] = p.frames.map((f) => {
    const kbps = f.bitrate / 1000;
    bitrates[kbps] = (bitrates[kbps] ?? 0) + 1;
    frameBytes += f.end - f.offset;
    return {
      offset: f.offset,
      size: f.end - f.offset,
      kbps,
      padding: f.header.paddingBit,
      copyright: f.header.copyright,
      mainDataBegin: f.side.mainDataBegin,
      part23Length: f.side.part23Length,
      globalGain: f.side.globalGain,
      blockType: f.side.windowSwitching ? f.side.blockType : 0,
    };
  });
  const id3 = p.trailer.find((t) => t.kind === 'id3v1');
  const unread = p.trailer.filter((t) => t.kind === 'unread').reduce((n, t) => n + t.end - t.start, 0);
  const mirror = p.trailer.flatMap((t) => (t.kind === 'unread' ? t.mirror : []));
  const mirrored = mirror.reduce((n, r) => n + r.length, 0);
  const cueBytes = p.cues.reduce((n, c) => n + c.end - c.start, 0);
  const track = asset.path?.[1] ?? 0;
  const warnings = [...p.warnings];
  if (!p.frames.length) warnings.push(`no MPEG frame at the start (${p.endReason})`);
  const totalSamples = p.frames.length * SAMPLES_PER_FRAME;
  const links: { id: string; rel: string }[] = [];
  for (const i of [4, 5, 6]) {
    const t = ex.retailAsset([0x17, i]);
    if (t && t.format === 'mp3tables') links.push({ id: t.id, rel: 'decoder Huffman tables' });
  }
  return {
    value: {
      track,
      sampleRate: p.sampleRate,
      samplesPerFrame: SAMPLES_PER_FRAME,
      frameCount: p.frames.length,
      totalSamples,
      duration: totalSamples / p.sampleRate,
      first: p.first,
      bitrates,
      frames,
      cues: p.cues,
      streamEnd: p.streamEnd,
      endReason: p.endReason,
      endByte: p.endByte,
      id3: id3?.kind === 'id3v1' ? id3.tag : undefined,
      bytes: { frames: frameBytes, cues: cueBytes, id3: id3 ? 128 : 0, unread, mirrored, total: b.length },
      mirror,
      cleanSize: frameBytes,
      notes: ex.version.id === 'ects' ? [] : trackNotes(track),
    },
    covered,
    padding,
    warnings: warnings.length ? warnings : undefined,
    links,
  };
}

const safe = (id: string) => id.replace(/[^A-Za-z0-9._-]+/g, '_');

export const voice: FormatModule<VoiceValue> = {
  id: 'voice',
  label: 'MP3 voice stream',
  category: 'voice',
  match(a, ex) {
    if (!a.path || a.path.length !== 2 || a.bank !== 0x16 || a.compressed) return false;
    const u = ex.stored(a);
    return u.length >= 4 && u[0] === 0xff && (u[1] & 0xf0) === 0xf0;
  },
  describe(a, ex) {
    const n = a.path![1];
    const notes = ex.version.id === 'ects' ? [] : trackNotes(n);
    return { label: `Voice · ${n}`, name: `track ${n}`, note: notes.length ? notes.join('; ') : undefined };
  },
  decode: (b, a, ex) => decodeVoice(b, a, ex),
  exporters: [
    {
      id: 'mp3',
      label: 'MP3 (clean)',
      run(_v, a, ex): ExportFile[] {
        const b = ex.unpacked(a);
        return [{ name: `${safe(a.id)}.mp3`, mime: 'audio/mpeg', data: cleanMp3(b, parseStream(b).frames) }];
      },
    },
    {
      id: 'cues',
      label: 'Cues .json',
      run(v, a): ExportFile[] {
        const out = {
          asset: a.id,
          track: v.track,
          sampleRate: v.sampleRate,
          samplesPerFrame: v.samplesPerFrame,
          frames: v.frameCount,
          duration: v.duration,
          note: 'expression = message[3] - 1 (index into the speaker\'s expression table); value = 28-bit field (samples to the next cue); morphDuration = value / 367 (game ticks), 0 -> 20',
          cues: v.cues.map((c) => ({
            frame: c.frame,
            sample: c.sample,
            time: Number(c.time.toFixed(4)),
            type: c.type,
            expression: c.expression,
            value: c.value,
            morphDuration: c.morphDuration,
            bytes: c.bytes.map((x) => x.toString(16).padStart(2, '0')).join(' '),
          })),
        };
        return [{ name: `${safe(a.id)}.cues.json`, mime: 'application/json', data: JSON.stringify(out, null, 2) }];
      },
    },
  ],
};

// ---- decoder tables --------------------------------------------------------------------------------

/** Which part of the Huffman set an asset is, or null. */
function huffPart(a: Asset, ex: Explorer): HuffPart | null {
  if (!a.path || a.path.length !== 2 || a.bank !== 0x17) return null;
  const i = a.path[1];
  if (i === 4) {
    const u = ex.unpacked(a);
    if (u.length > OFFSETS_SIZE + FAST_SIZE && s32(u, 4) === OFFSETS_SIZE + FAST_SIZE) return 'combined';
    return u.length >= OFFSETS_SIZE && u.length < 0x100 ? 'offsets' : null;
  }
  if (i === 5) return ex.unpacked(a).length === FAST_SIZE ? 'fast' : null;
  if (i === 6) return 'trees';
  return null;
}

const PART_LABEL: Record<HuffPart, string> = {
  offsets: 'MP3 Huffman tree offsets',
  fast: 'MP3 Huffman 8-bit lookup',
  trees: 'MP3 Huffman trees',
  combined: 'MP3 Huffman tables (combined)',
};

export const mp3tables: FormatModule<HuffTablesValue> = {
  id: 'mp3tables',
  label: 'MP3 decoder tables',
  category: 'voice',
  match: (a, ex) => huffPart(a, ex) !== null,
  describe(a, ex) {
    const p = huffPart(a, ex)!;
    return { label: PART_LABEL[p], name: ['gMp3HuffTreeRoots', 'gMp3HuffLookup', 'gMp3HuffTrees'][a.path![1] - 4] };
  },
  decode(b, a, ex) {
    const part = huffPart(a, ex);
    if (!part) throw new Error('not an MP3 table');
    const sib = (i: number) => {
      const s = ex.retailAsset([0x17, i]);
      return s ? ex.unpacked(s) : null;
    };
    const d =
      part === 'combined'
        ? decodeHuffSet({ offsets: b, offsetsBase: 0, fast: b, trees: b, treeBase: 0, treesStart: OFFSETS_SIZE + FAST_SIZE }, part, 'combined')
        : decodeHuffSet(
            { offsets: part === 'offsets' ? b : sib(4)!, offsetsBase: 0, fast: part === 'fast' ? b : sib(5), trees: part === 'trees' ? b : sib(6), treeBase: 0, treesStart: 0 },
            part,
            'retail',
          );
    const links = part === 'combined' ? [] : [4, 5, 6].filter((i) => i !== a.path![1]).map((i) => ({ id: ex.retailId([0x17, i]) ?? `t/23/${i}`, rel: PART_LABEL[(['offsets', 'fast', 'trees'] as const)[i - 4]] }));
    return { value: d.value, covered: d.covered, padding: d.padding, warnings: d.warnings.length ? d.warnings : undefined, links };
  },
  exporters: [
    {
      id: 'json',
      label: 'Tables .json',
      run(v, a): ExportFile[] {
        const tables = v.tables.map((t) => ({
          table: t.index,
          linbits: t.linbits,
          treeOffset: t.treeOffset,
          sameTreeAs: t.sameTreeAs,
          codes: t.codes.map((c) => ({ x: c.x, y: c.y, len: c.bits.length, bits: c.bits })),
          // the 8-bit lookup rows, by peek (next 8 bits): [length, x, y]; length 0 = walk the tree
          lookup: t.fast?.map((e) => [e.length, e.x, e.y]),
        }));
        return [{ name: `${safe(a.id)}.huffman.json`, mime: 'application/json', data: JSON.stringify({ part: v.part, note: 'codes: bits first bit first; lookup[peek] = [length, x, y] for the next 8 bits (length 0: longer code, walk the tree); count1 tables: x = vwxy', tables }, null, 1) }];
      },
    },
  ],
};
