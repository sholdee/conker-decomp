// Cutscene data: bank 0x06 [level][cutscene] (US, EU, debug). Each file is a SeqFile (see seqfile.ts),
// loaded by cutscene_loadFile -> rom_loadPathTable(&unused, 0, &size, 3, 6, map, cutscene).
// src: src/game/Cutscene/Sequence/sequence.c:cutscene_loadFile, cutscene_start
//
// The ECTS prototype keeps the same files uncompressed in its bank 0x07. Because they are tables
// themselves, the structural table walk splits each one into its entries; the first entry (the header)
// gets the whole cutscene and the other entries are claimed by `cutscene-part`.

import type { Asset, Decoded, ExportFile } from '../../core/asset.ts';
import { mergeRanges, type Range } from '../../core/bytes.ts';
import type { Explorer } from '../../core/explorer.ts';
import type { FormatModule } from '../../core/format.ts';
import { pathId, type TableNode } from '../../core/romtable.ts';
import { measureAll, pathPosition, type MeasuredPath } from './evaluate.ts';
import { looksLikeSeqFile, parseSeqFile, type SeqFile } from './seqfile.ts';
import { buildTimeline, EU_TIMING_NOTE, type CutsceneTimeline } from './timeline.ts';
import { srt, vtt } from './subtitles.ts';
import { buildStage, type CutsceneStage } from './stage.ts';
import { cutsceneGlb } from './gltf.ts';

export interface CutsceneValue {
  version: string;
  /** [level, cutscene] as cutscene_start takes them. */
  level: number;
  cutscene: number;
  file: SeqFile;
  timeline: CutsceneTimeline;
  paths: (MeasuredPath | null)[];
  /** Per track: the path sampled at 0, 1, ... 100 % (cutscene_getTrackPos), for plotting. */
  plots: ([number, number, number][] | null)[];
  /** The actors, objects and level the playback stage loads (stage.ts). */
  stage: CutsceneStage;
}

export interface CutscenePartValue {
  root: string;
  entry: number;
}

/** ECTS: the SeqFile root node for an asset under bank 0x07, if that node holds a SeqFile. */
function ectsRoot(a: Asset, ex: Explorer): TableNode | undefined {
  if (ex.version.id !== 'ects' || a.path?.[0] !== 7 || a.path.length < 4) return undefined;
  const node = ex.node(a.path.slice(0, 3));
  if (!node?.isTable) return undefined;
  return looksLikeSeqFile(ex.rom.subarray(node.rom.start, node.rom.start + node.size)) ? node : undefined;
}

/** The bytes of the whole SeqFile for an asset, with the file's ROM start. */
function seqBytes(a: Asset, bytes: Uint8Array, ex: Explorer): { buf: Uint8Array; level: number; cutscene: number; root?: TableNode } {
  const root = ectsRoot(a, ex);
  if (root) return { buf: ex.rom.subarray(root.rom.start, root.rom.start + root.size), level: a.path![1], cutscene: a.path![2], root };
  return { buf: bytes, level: a.path![1], cutscene: a.path![2] };
}

function decodeCutscene(bytes: Uint8Array, a: Asset, ex: Explorer): Decoded<CutsceneValue> {
  const { buf, level, cutscene, root } = seqBytes(a, bytes, ex);
  const parsed = parseSeqFile(buf);
  const file = parsed.file;
  // Links only where the bank meanings are known (retail layout; debug matches it).
  const retail = ex.version.id !== 'ects';
  const timeline = buildTimeline(file, {
    has: (id) => retail && (!id.startsWith('tex/') || ex.version.id === 'us') && !!ex.asset(id),
    timingNote: ex.version.id === 'eu' ? EU_TIMING_NOTE : undefined,
  });
  const paths = measureAll(file);
  const plots = file.paths.map((keys, i) => {
    if (!keys || keys.length < 2) return null;
    const pts: [number, number, number][] = [];
    for (let p = 0; p <= 100; p++) pts.push(pathPosition(keys, paths[i], p)!);
    return pts;
  });
  const stage = buildStage(ex, file, timeline, level);
  const links = new Map<string, string>();
  for (const t of timeline.tracks) for (const e of t.events) for (const r of e.refs ?? []) links.set(r.id, r.rel);
  for (const l of stage.links) if (!links.has(l.id)) links.set(l.id, l.rel);
  let covered = parsed.covered;
  let padding = parsed.padding;
  if (root) {
    // Only the part of the file inside this asset counts here; the rest belongs to the other parts.
    const local = clip(parsed, root, a);
    covered = local.covered;
    padding = local.padding;
  }
  return {
    value: { version: ex.version.id, level, cutscene, file, timeline, paths, plots, stage },
    covered,
    padding,
    warnings: parsed.warnings.length ? parsed.warnings : undefined,
    links: [...links].map(([id, rel]) => ({ id, rel })),
  };
}

/** Clips file-relative ranges to one ECTS part asset, made relative to that asset. */
function clip(p: { covered: Range[]; padding: Range[] }, root: TableNode, a: Asset) {
  const off = a.rom.start - root.rom.start;
  const len = a.rom.end - a.rom.start;
  const f = (rs: Range[]) =>
    mergeRanges(rs.map((r) => ({ start: Math.max(0, r.start - off), end: Math.min(len, r.end - off) })).filter((r) => r.end > r.start));
  return { covered: f(p.covered), padding: f(p.padding) };
}

const exportBase = (v: CutsceneValue) => `cutscene_${v.version}_${v.level}_${v.cutscene}`;

export const cutscene: FormatModule<CutsceneValue> = {
  id: 'cutscene',
  label: 'Cutscene (sequence)',
  category: 'cutscenes',
  match: (a, ex) => {
    if (ex.version.id === 'ects') {
      const root = ectsRoot(a, ex);
      if (root) return a.path!.length === 4 && a.path![3] === 0;
      // With the pinned bank depths (core/versions.ts) the ECTS walk stops at the file: the whole
      // uncompressed SeqFile is one asset under its bank 07 (retail bank 06).
      return a.bank === 6 && a.path?.length === 3 && !a.compressed && looksLikeSeqFile(ex.stored(a));
    }
    return a.bank === 6 && a.path?.length === 3;
  },
  describe: (a, ex) => {
    if (ex.version.id !== 'ects') return { label: a.label.replace(/^Cutscenes · /, 'Cutscene · ') };
    return { label: `Cutscene (ECTS bank 07) · ${a.path![1]} / ${a.path![2]}`, name: undefined, note: 'ECTS prototype: same SeqFile layout, uncompressed' };
  },
  decode: decodeCutscene,
  exporters: [
    {
      id: 'json',
      label: 'Timeline (JSON)',
      run: (v): ExportFile[] => [
        {
          name: `${exportBase(v)}.json`,
          mime: 'application/json',
          data: JSON.stringify(
            {
              format: 'conker-explorer cutscene timeline v1',
              version: v.version,
              level: v.level,
              cutscene: v.cutscene,
              ...v.timeline,
              header: { numTracks: v.file.numTracks, numChannelLists: v.file.numChannelLists, numEventLists: v.file.numEventLists, numTexts: v.file.numTexts },
              pathLengths: v.paths.map((p) => p?.length ?? null),
              stage: v.stage,
            },
            null,
            1,
          ),
        },
      ],
    },
    {
      id: 'glb',
      label: 'Camera and actor motion (glTF .glb)',
      run: (v, a, ex) => cutsceneGlb(v, a, ex),
    },
    {
      id: 'srt',
      label: 'Subtitles (SRT)',
      run: (v) => srt(v.timeline).map((s) => ({ name: `${exportBase(v)}${s.suffix}.srt`, mime: 'application/x-subrip', data: s.text })),
    },
    {
      id: 'vtt',
      label: 'Subtitles (WebVTT)',
      run: (v) => vtt(v.timeline).map((s) => ({ name: `${exportBase(v)}${s.suffix}.vtt`, mime: 'text/vtt', data: s.text })),
    },
  ],
};

/** ECTS only: the other entries of a SeqFile the table walk split apart. */
export const cutscenePart: FormatModule<CutscenePartValue> = {
  id: 'cutscene-part',
  label: 'Cutscene file entry',
  // ROM structure, not a cutscene of its own: kept out of the Library (the ROM tree still shows it).
  category: 'meta',
  match: (a, ex) => !!ectsRoot(a, ex),
  describe: (a) => ({ label: `Cutscene (ECTS bank 07) · ${a.path![1]} / ${a.path![2]} · entry ${a.path!.slice(3).join('/')}` }),
  decode: (_b, a, ex) => {
    const root = ectsRoot(a, ex)!;
    const parsed = parseSeqFile(ex.rom.subarray(root.rom.start, root.rom.start + root.size));
    const { covered, padding } = clip(parsed, root, a);
    const id = pathId([...root.path, 0]);
    return { value: { root: id, entry: a.path![3] }, covered, padding, links: [{ id, rel: 'cutscene' }] };
  },
};
