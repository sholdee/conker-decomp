// Cutscene data: retail bank 0x06 [level][cutscene]. Each file is a SeqFile (see seqfile.ts),
// loaded by cutscene_loadFile -> rom_loadPathTable(&unused, 0, &size, 3, 6, map, cutscene).
// src: src/game/Cutscene/Sequence/sequence.c:cutscene_loadFile, cutscene_start
//
// The ECTS prototype keeps the same files uncompressed in its bank 0x07 (retail 06). The pinned bank depths
// (core/versions.ts) stop the table walk at the file, so each one is a single asset there too.

import type { Asset, Decoded, ExportFile } from '../../core/asset.ts';
import type { Explorer } from '../../core/explorer.ts';
import type { FormatModule } from '../../core/format.ts';
import { measureAll, pathPosition, type MeasuredPath } from './evaluate.ts';
import { looksLikeSeqFile, parseSeqFile, type SeqFile } from './seqfile.ts';
import { buildTimeline, EU_TIMING_NOTE, type CutsceneTimeline } from './timeline.ts';
import { srt, vtt } from './subtitles.ts';
import { buildStage, type CutsceneStage } from './stage.ts';
import { cutsceneGlb } from './gltf.ts';
import { fontCharset } from '../font/glyphs.ts';
import { textCodes } from '../text/codes.ts';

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

function decodeCutscene(bytes: Uint8Array, a: Asset, ex: Explorer): Decoded<CutsceneValue> {
  const level = a.path![1];
  const cutscene = a.path![2];
  const parsed = parseSeqFile(bytes);
  const file = parsed.file;
  // The part-set texture ids of the timeline are US pool ids (timeline.ts PART_SET_TEXTURES): linked in US only.
  const timeline = buildTimeline(file, {
    has: (id) => (!id.startsWith('tex/') || ex.version.id === 'us') && !!ex.asset(id),
    bank: (k) => ex.bank(k) ?? k,
    timingNote: ex.version.id === 'eu' ? EU_TIMING_NOTE : undefined,
    text: { codes: textCodes(ex.version.id), charset: fontCharset(ex) },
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
  const covered = parsed.covered;
  const padding = parsed.padding;
  return {
    value: { version: ex.version.id, level, cutscene, file, timeline, paths, plots, stage },
    covered,
    padding,
    warnings: parsed.warnings.length ? parsed.warnings : undefined,
    links: [...links].map(([id, rel]) => ({ id, rel })),
  };
}

const exportBase = (v: CutsceneValue) => `cutscene_${v.version}_${v.level}_${v.cutscene}`;

export const cutscene: FormatModule<CutsceneValue> = {
  id: 'cutscene',
  label: 'Cutscene (sequence)',
  category: 'cutscenes',
  match: (a, ex) => {
    if (a.bank !== 0x06 || !a.path || a.path.length !== 3) return false;
    // ECTS: with the pinned bank depths (core/romtable.ts) the walk stops at the file, so the whole
    // uncompressed SeqFile is one asset under its bank 07 (retail bank 06). Retail files are rzip-packed.
    return a.compressed || looksLikeSeqFile(ex.stored(a));
  },
  describe: (a) => {
    if (a.compressed) return { label: a.label.replace(/^Cutscenes · /, 'Cutscene · ') };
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
