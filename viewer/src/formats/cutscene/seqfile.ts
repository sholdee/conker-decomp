// Parses one cutscene ("sequence") file of bank 06 into its raw blocks. No interpretation of event
// meanings here (see events.ts) and no evaluation (see evaluate.ts).
//
// File layout (src: src/game/Cutscene/Sequence/sequence.c:cutscene_start, SeqFileHeader, SeqFileEntry):
//   The file is a RomTableEntry table relative to the file (rom_loadPathTable -> rom_relocateTable,
//   count 0: up to the entry with bit 31 of info set). Entry 0 points at SeqFileHeader
//   {u16 numTracks, numChannelLists, numEventLists, numTexts}. Then come
//     numTracks   path-key lists         (SeqPathKey, 8 bytes)   -> gSeqPathKeys[scene][i]
//     numTracks   entries; the first one's data is used as the whole SeqTrackInfo array
//                 (gSeqTrackInfos[scene] = file[k].data), so the per-track entries must be contiguous
//     numChannelLists channel-key lists  (SeqChannelKey, 8 bytes) -> gSeqChannelKeys[scene][i]
//     numEventLists   event lists        (SeqEvent, 8 bytes)      -> gSeqEventTracks[scene][i]
//     numTexts        texts              (NUL-terminated)         -> gSeqTextLists[scene][i]
//   Each list's element count is `size >> 3`. Missing entries (offset -1 / size 0) become NULL lists.

import { f32, s16, s32, s8, u16, u8, type Range } from '../../core/bytes.ts';
import { fileTable } from '../../core/romtable.ts';

/** SeqPathKey (include/structs.h). */
export interface PathKey {
  x: number;
  y: number;
  z: number;
  /** Nonzero: straight segment to the next key; 0: Catmull-Rom curve. */
  linear: number;
}

/** SeqTrackInfo (include/structs.h). */
export interface TrackInfo {
  type: number;
  targetId: number;
  refId: number;
  yOffset: number;
  unk6: number;
}

/** SeqChannelKey (src/game/Cutscene/Sequence/sequence.c). */
export interface ChannelKey {
  value: number;
  /** 0: Catmull-Rom (math_catmullRom) to the next key; any other value: linear. */
  interp: number;
  channel: number;
  time: number;
}

/** SeqEvent (include/structs.h), with the u.args bytes kept raw. */
export interface RawEvent {
  type: number;
  delta: number;
  value: number;
  a4: number;
  a5: number;
  a6: number;
}

export interface SeqText {
  /** Raw bytes without the NUL (game text: kept in memory only, never written to the repo). */
  bytes: number[];
}

export interface SeqFile {
  numTracks: number;
  numChannelLists: number;
  numEventLists: number;
  numTexts: number;
  /** Per track: path keys (null = missing entry). */
  paths: (PathKey[] | null)[];
  /** gSeqTrackInfos: numTracks records read from the first info entry, as the game does. */
  infos: TrackInfo[];
  channels: (ChannelKey[] | null)[];
  events: (RawEvent[] | null)[];
  texts: (SeqText | null)[];
  /** Entries in the file table (including the terminator-flagged last one). */
  entries: number;
}

export interface ParsedSeqFile {
  file: SeqFile;
  covered: Range[];
  padding: Range[];
  warnings: string[];
}

/** True when `buf` has the SeqFile shape: a file table whose entry count matches its header. */
export function looksLikeSeqFile(buf: Uint8Array): boolean {
  if (buf.length < 16) return false;
  const first = s32(buf, 0);
  if (first <= 0 || first % 8 || first > buf.length) return false;
  const t = fileTable(buf);
  const h = t[0];
  if (!h || h.size !== 8 || h.offset + 8 > buf.length) return false;
  const nT = u16(buf, h.offset), nC = u16(buf, h.offset + 2), nE = u16(buf, h.offset + 4), nX = u16(buf, h.offset + 6);
  return 1 + 2 * nT + nC + nE + nX === t.length;
}

export function parseSeqFile(buf: Uint8Array): ParsedSeqFile {
  const warnings: string[] = [];
  const covered: Range[] = [];
  const padding: Range[] = [];
  // src: src/game/Rom/RomTable/romtable.c:rom_relocateTable (count 0: until the bit-31 entry)
  const table = fileTable(buf);
  covered.push({ start: 0, end: table.length * 8 });
  const used: Range[] = [{ start: 0, end: table.length * 8 }];
  const entry = (i: number) => {
    const e = table[i];
    if (!e) return undefined;
    if (e.compressed) warnings.push(`entry ${i} is marked compressed; the game never inflates it`);
    if (e.offset < 0 || e.offset + e.size > buf.length) {
      warnings.push(`entry ${i} runs outside the file`);
      return undefined;
    }
    used.push({ start: e.offset, end: e.offset + e.size });
    return e;
  };

  const h = entry(0);
  if (!h || h.size < 8) throw new Error('no SeqFileHeader in entry 0');
  // src: src/game/Cutscene/Sequence/sequence.c:SeqFileHeader
  const numTracks = u16(buf, h.offset);
  const numChannelLists = u16(buf, h.offset + 2);
  const numEventLists = u16(buf, h.offset + 4);
  const numTexts = u16(buf, h.offset + 6);
  covered.push({ start: h.offset, end: h.offset + 8 });
  const expect = 1 + 2 * numTracks + numChannelLists + numEventLists + numTexts;
  if (expect !== table.length) warnings.push(`header implies ${expect} entries, table has ${table.length}`);
  if (numTracks > 30) warnings.push(`${numTracks} tracks; the game keeps at most 30 (gSeqEventTracks[2][30])`);

  const records = <T>(i: number, read: (o: number) => T): T[] | null => {
    const e = entry(i);
    if (!e) return null;
    const out: T[] = [];
    // src: sequence.c:cutscene_start (count = file[k].size >> 3)
    const n = e.size >> 3;
    for (let j = 0; j < n; j++) out.push(read(e.offset + j * 8));
    covered.push({ start: e.offset, end: e.offset + n * 8 });
    return out;
  };

  let k = 1;
  const paths: (PathKey[] | null)[] = [];
  for (let i = 0; i < numTracks; i++, k++) {
    paths.push(records(k, (o) => ({ x: s16(buf, o), y: s16(buf, o + 2), z: s16(buf, o + 4), linear: u16(buf, o + 6) })));
  }

  // gSeqTrackInfos[scene] = file[k].data; the game indexes it as an array of numTracks records.
  const infos: TrackInfo[] = [];
  const infoEntry = table[k];
  for (let i = 0; i < numTracks; i++) {
    const e = entry(k + i);
    if (infoEntry && (!e || e.offset !== infoEntry.offset + 8 * i)) warnings.push(`track info ${i} is not contiguous with the info array`);
  }
  if (numTracks) {
    if (!infoEntry || infoEntry.offset + numTracks * 8 > buf.length) {
      warnings.push('no SeqTrackInfo array');
    } else {
      for (let i = 0; i < numTracks; i++) {
        const o = infoEntry.offset + i * 8;
        infos.push({ type: u16(buf, o), targetId: u8(buf, o + 2), refId: u8(buf, o + 3), yOffset: s16(buf, o + 4), unk6: s16(buf, o + 6) });
      }
      covered.push({ start: infoEntry.offset, end: infoEntry.offset + numTracks * 8 });
    }
  }
  k += numTracks;

  const channels: (ChannelKey[] | null)[] = [];
  for (let i = 0; i < numChannelLists; i++, k++) {
    channels.push(records(k, (o) => ({ value: f32(buf, o), interp: u8(buf, o + 4), channel: u8(buf, o + 5), time: s16(buf, o + 6) })));
  }

  const events: (RawEvent[] | null)[] = [];
  for (let i = 0; i < numEventLists; i++, k++) {
    const e = entry(k);
    if (!e) {
      events.push(null);
      continue;
    }
    const n = e.size >> 3;
    const list: RawEvent[] = [];
    for (let j = 0; j < n; j++) {
      const o = e.offset + j * 8;
      list.push({ type: s8(buf, o), delta: u8(buf, o + 1), value: s16(buf, o + 2), a4: s8(buf, o + 4), a5: s8(buf, o + 5), a6: s16(buf, o + 6) });
      if (j < 4) {
        // The 4 header events. The game reads only [0].value (the clock start), [1].value (end) and
        // [2].value (scene length); cutscene_findEvent and cutscene_dispatchEvents walk the list from
        // +4 and [3] is only an address (&events[3]). Every type / delta is a constant (type -j,
        // delta 0, checked here), so bytes 0-1 count as covered as checked constants and bytes 2-3 of
        // [0..2] as read values. [3].value (0, or -1 in 2 US lists) and all u.args bytes 4-7 are never
        // read: proven unused, kept as padding.
        // src: seqevents.c:cutscene_findEvent, cutscene_dispatchEvents; sequence.c:cutscene_computeEndTime
        const h = list[j];
        if (h.type !== -j || h.delta !== 0 || (j === 3 && h.value !== 0 && h.value !== -1))
          warnings.push(`event list ${i} header event ${j} is not the usual form (type ${h.type}, delta ${h.delta}${j === 3 ? `, value ${h.value}` : ''})`);
        covered.push({ start: o, end: o + (j === 3 ? 2 : 4) });
        padding.push({ start: o + (j === 3 ? 2 : 4), end: o + 8 });
      } else covered.push({ start: o, end: o + 8 });
    }
    if (n < 4) warnings.push(`event list ${i} has ${n} events, fewer than the 4-event header`);
    events.push(list);
  }

  const texts: (SeqText | null)[] = [];
  for (let i = 0; i < numTexts; i++, k++) {
    const e = entry(k);
    if (!e) {
      texts.push(null);
      continue;
    }
    let end = e.offset;
    while (end < e.offset + e.size && buf[end] !== 0) end++;
    if (end === e.offset + e.size) warnings.push(`text ${i} has no NUL terminator`);
    const nulEnd = Math.min(end + 1, e.offset + e.size);
    covered.push({ start: e.offset, end: nulEnd });
    // Bytes after the NUL inside the entry: check that they are filler.
    if (nulEnd < e.offset + e.size) {
      if (buf.subarray(nulEnd, e.offset + e.size).every((x) => x === 0)) padding.push({ start: nulEnd, end: e.offset + e.size });
      else warnings.push(`text ${i} has data after its NUL`);
    }
    texts.push({ bytes: Array.from(buf.subarray(e.offset, end)) });
  }

  // Bytes no entry points at (alignment between entries, the end of the file): zero fill?
  const marks = new Uint8Array(buf.length);
  for (const r of used) marks.fill(1, r.start, r.end);
  for (let i = 0; i < buf.length; ) {
    if (marks[i]) {
      i++;
      continue;
    }
    let j = i;
    while (j < buf.length && !marks[j]) j++;
    if (buf.subarray(i, j).every((x) => x === 0)) padding.push({ start: i, end: j });
    else warnings.push(`${j - i} unreferenced non-zero bytes at 0x${i.toString(16)}`);
    i = j;
  }

  return {
    file: { numTracks, numChannelLists, numEventLists, numTexts, paths, infos, channels, events, texts, entries: table.length },
    covered,
    padding,
    warnings,
  };
}
