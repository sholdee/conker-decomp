// Cutscene data (bank 0x06; ECTS bank 0x07): decodes every file on every local ROM, checks full
// coverage, the structure invariants the game relies on, the timeline and the track evaluator.

import { describe, expect, it } from 'vitest';
import { rangeBytes } from '../src/core/bytes.ts';
import type { Explorer } from '../src/core/explorer.ts';
import type { CutsceneValue } from '../src/formats/cutscene/index.ts';
import { catmullRom, channelValues, evalTrack, gameAtan2, measurePath, pathPosition } from '../src/formats/cutscene/evaluate.ts';
import { cutsceneText, findEvent, subtitleCues, timeEvents } from '../src/formats/cutscene/timeline.ts';
import { US_FONT_CHARSET } from '../src/formats/font/glyphs.ts';
import { plainText, textCodes } from '../src/formats/text/codes.ts';
import { srt, vtt } from '../src/formats/cutscene/subtitles.ts';
import type { RawEvent, SeqFile } from '../src/formats/cutscene/seqfile.ts';
import { ALL, explorer, hasRom } from './roms.ts';

const ev = (type: number, delta: number, value: number, a4 = 0, a5 = 0, a6 = 0): RawEvent => ({ type, delta, value, a4, a5, a6 });
const HDR = [ev(0, 0, 100), ev(-1, 0, 500), ev(-2, 0, -9999), ev(-3, 0, 0)];

describe('timing (cutscene_dispatchEvents walk)', () => {
  it('chains delta-0 events, adds deltas, and lets markers set the clock', () => {
    const t = timeEvents([...HDR, ev(2, 0, 7), ev(5, 30, 1), ev(3, 10, 2), ev(0, 0, 400), ev(6, 5, 9), ev(6, 0, 10)]);
    expect(t.map((e) => [e.index, e.time])).toEqual([[4, 100], [5, 100], [6, 130], [7, 400], [8, 400], [9, 405]]);
    expect(findEvent(t, 4, 6, { value: 10 }, 999)).toMatchObject({ time: 405 });
    expect(findEvent(t, 9, 6, {}, 999)).toEqual({ time: 999 });
  });
});

describe('subtitle paging (text_updateBox)', () => {
  // A made-up text through the game-text decoder: style byte 0xBE, three pages split at the page break 0xBD.
  const bytes = [0xbe, ...[...'p1'].map((c) => c.charCodeAt(0)), 0xbd, ...[...'p2'].map((c) => c.charCodeAt(0)), 0xbd, ...[...'p3'].map((c) => c.charCodeAt(0))];
  const texts = [cutsceneText(bytes, textCodes('us'), US_FONT_CHARSET)];
  it('splits the text into pages with the text decoder', () => {
    expect(texts[0].style).toBe('BE');
    expect(texts[0].pages.map((p) => plainText(p.tokens))).toEqual(['p1', 'p2', 'p3']);
  });
  it('advances one page on either close kind and never merges pages', () => {
    // open, close now (unk5 1: next page without transition), close after page (unk5 0), release.
    const t = timeEvents([...HDR, ev(7, 10, 0, 0, 1), ev(7, 20, 0, 2, 1, 3), ev(7, 30, 0, 2, 0), ev(7, 0, 0, 1, 0)]);
    const c = subtitleCues(t, 0, texts, 999);
    expect(c.map((x) => [x.page, x.content, x.start, x.end, x.color])).toEqual([
      [0, 'p1', 100, 110, 1],
      [1, 'p2', 110, 130, 2],
      [2, 'p3', 130, 160, 2],
    ]);
  });
  it('ends the box after its last page, at a release, a re-open or the scene end, showing one page', () => {
    const t = timeEvents([...HDR, ev(7, 10, 0, 0), ev(7, 10, 0, 1, 1), ev(7, 10, 0, 0), ev(7, 10, 0, 0), ev(7, 0, 0, 2, 1)]);
    const c = subtitleCues(t, 0, texts, 999);
    expect(c.map((x) => [x.page, x.content, x.start, x.end])).toEqual([
      [0, 'p1', 100, 110],
      [0, 'p1', 120, 130],
      [0, 'p1', 130, 140],
      [1, 'p2', 140, 999],
    ]);
    // Closes past the last page end the box; later closes do nothing.
    const one = subtitleCues(timeEvents([...HDR, ev(7, 10, 0, 0), ev(7, 10, 0, 2), ev(7, 10, 0, 2), ev(7, 10, 0, 2), ev(7, 0, 0, 2)]), 0, texts, 999);
    expect(one.map((x) => [x.page, x.end])).toEqual([[0, 110], [1, 120], [2, 130]]);
  });
});

describe('evaluation (cutscene_evalTracks and the path functions)', () => {
  it('matches math_catmullRom at the ends', () => {
    expect(catmullRom([0, 1, 2, 3], 0)).toBe(1);
    expect(catmullRom([0, 1, 2, 3], 1)).toBeCloseTo(2, 5);
    expect(gameAtan2(1, 0)).toBeCloseTo(Math.PI / 2);
    expect(gameAtan2(-1, 0)).toBeCloseTo((3 * Math.PI) / 2);
  });
  it('interpolates channels linearly or by Catmull-Rom, and holds the ends', () => {
    const file: SeqFile = {
      numTracks: 1, numChannelLists: 1, numEventLists: 0, numTexts: 0, entries: 0,
      paths: [[{ x: 0, y: 0, z: 0, linear: 1 }, { x: 100, y: 0, z: 0, linear: 1 }]],
      infos: [{ type: 3, targetId: 0, refId: 0, yOffset: 0, unk6: 0 }],
      channels: [[
        { value: 0, interp: 1, channel: 10, time: 0 },
        { value: 100, interp: 1, channel: 10, time: 100 },
        { value: 10, interp: 0, channel: 7, time: 0 },
        { value: 20, interp: 0, channel: 7, time: 50 },
      ]],
      events: [], texts: [],
    };
    expect(channelValues(file, 0, 25)[10]).toBe(25);
    expect(channelValues(file, 0, -5)[10]).toBe(0);
    expect(channelValues(file, 0, 500)[7]).toBe(20);
    expect(channelValues(file, 0, 25)[7]).toBeCloseTo(15, 4);
    const paths = [measurePath(file.paths[0]!)];
    expect(paths[0]!.length).toBe(100);
    const s = evalTrack(file, paths, 0, 50);
    expect(s.x).toBeCloseTo(50, 3);
    expect(s.yaw).toBe(20);
    expect(evalTrack(file, paths, 0, 25).yaw).toBeCloseTo(15, 4);
    // A curved path passes through its keys.
    const curve = [{ x: 0, y: 0, z: 0, linear: 0 }, { x: 100, y: 0, z: 50, linear: 0 }, { x: 200, y: 0, z: 0, linear: 0 }];
    const m = measurePath(curve)!;
    expect(pathPosition(curve, m, 0)).toEqual([0, 0, 0]);
    const mid = (100 * m.keyDistance[1]) / m.length;
    const p = pathPosition(curve, m, mid)!;
    expect(p[0]).toBeCloseTo(100, 0);
    expect(p[2]).toBeCloseTo(50, 0);
  });
});

async function cutsceneAssets(ex: Explorer) {
  return [...ex.assets.values()].filter((a) => a.format === 'cutscene');
}

for (const v of ALL) {
  describe.skipIf(!hasRom(v))(`cutscenes ${v}`, () => {
    it('decodes every cutscene file with full coverage', async () => {
      const ex = await explorer(v);
      const list = await cutsceneAssets(ex);
      const heads = list.filter((a) => a.format === 'cutscene');
      expect(heads.length).toBeGreaterThan(v === 'ects' ? 300 : 400);
      // Everything in retail bank 06 is claimed (ECTS: the parts the table walk splits its uncompressed files into).
      expect([...ex.assets.values()].filter((a) => a.bank === 0x06 && a.format !== 'cutscene').map((a) => a.id)).toEqual([]);
      let bad = 0;
      for (const a of list) {
        const d = await ex.decode(a);
        const len = ex.unpacked(a).length;
        const cov = rangeBytes([...d.covered, ...(d.padding ?? [])]);
        if (cov !== len || d.warnings?.length) bad++;
        expect(d.warnings, a.id).toBeUndefined();
        expect(cov, a.id).toBe(len);
      }
      expect(bad).toBe(0);
    });

    it('builds a consistent timeline and samples every track', async () => {
      const ex = await explorer(v);
      const heads = (await cutsceneAssets(ex)).filter((a) => a.format === 'cutscene');
      let subs = 0, voice = 0, cuts = 0;
      for (const a of heads) {
        const { value } = (await ex.decode(a)) as { value: CutsceneValue };
        const t = value.timeline;
        expect(t.tracks.length).toBe(value.file.numTracks);
        for (const tr of t.tracks) {
          for (let i = 1; i < tr.events.length; i++) if (!tr.events[i - 1].marker && !tr.events[i].marker) expect(tr.events[i].time).toBeGreaterThanOrEqual(tr.events[i - 1].time);
          for (const time of [0, t.endTime >> 1, t.endTime]) {
            const s = evalTrack(value.file, value.paths, tr.index, time);
            for (const k of ['x', 'y', 'z', 'yaw', 'pitch', 'roll'] as const) expect(Number.isFinite(s[k]), `${a.id} track ${tr.index} ${k}`).toBe(true);
          }
        }
        for (const c of t.subtitles) {
          expect(c.end).toBeGreaterThanOrEqual(c.start);
          // Each cue is one page of its text.
          const page = t.texts[c.text]?.pages[c.page];
          expect(c.content).toBe(page ? plainText(page.tokens) : '');
        }
        if (v === 'eu') expect(t.timingNote).toBeDefined();
        for (const c of t.voice) expect(c.exists ? !!ex.asset(c.asset) : !ex.retailNode([0x16, c.mp3])).toBe(true);
        subs += t.subtitles.length;
        voice += t.voice.length;
        cuts += t.cameraCuts.length;
        // Exporters run.
        expect(srt(t).length + vtt(t).length).toBe(2 * new Set(t.subtitles.map((c) => c.language)).size);
      }
      expect(subs).toBeGreaterThan(100);
      expect(cuts).toBeGreaterThan(100);
      expect(voice).toBeGreaterThan(100);
    });
  });
}
