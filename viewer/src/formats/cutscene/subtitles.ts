// SRT and WebVTT export of a cutscene's subtitle cues, one file per language that has cues. The cue
// text is game text decoded at run time; it is never stored in the repository.

import type { CutsceneTimeline, SubtitleCue } from './timeline.ts';

const stamp = (ticks: number, tps: number, sep: ',' | '.') => {
  const ms = Math.max(0, Math.round((ticks * 1000) / tps));
  const h = Math.floor(ms / 3600000);
  const m = Math.floor(ms / 60000) % 60;
  const s = Math.floor(ms / 1000) % 60;
  const pad = (n: number, w = 2) => String(n).padStart(w, '0');
  return `${pad(h)}:${pad(m)}:${pad(s)}${sep}${pad(ms % 1000, 3)}`;
};

/** Cues grouped by language; the times start at the scene's start time (gCutsceneStartTime). */
function byLanguage(t: CutsceneTimeline): { suffix: string; cues: SubtitleCue[] }[] {
  const langs = [...new Set(t.subtitles.map((c) => c.language))].sort();
  return langs.map((l) => ({ suffix: langs.length > 1 || l !== 0 ? `.lang${l}` : '', cues: t.subtitles.filter((c) => c.language === l && c.content.trim()) }));
}

export function srt(t: CutsceneTimeline): { suffix: string; text: string }[] {
  return byLanguage(t).map(({ suffix, cues }) => ({
    suffix,
    text: cues
      .map((c, i) => `${i + 1}\n${stamp(c.start - t.startTime, t.ticksPerSecond, ',')} --> ${stamp(c.end - t.startTime, t.ticksPerSecond, ',')}\n${c.content.trim()}\n`)
      .join('\n'),
  }));
}

export function vtt(t: CutsceneTimeline): { suffix: string; text: string }[] {
  return byLanguage(t).map(({ suffix, cues }) => ({
    suffix,
    text:
      'WEBVTT\n\n' +
      (t.timingNote ? `NOTE ${t.timingNote.replace(/-->/g, '- ->')}\n\n` : '') +
      cues
        .map((c) => `${stamp(c.start - t.startTime, t.ticksPerSecond, '.')} --> ${stamp(c.end - t.startTime, t.ticksPerSecond, '.')}\n${c.content.trim().replace(/-->/g, '- ->')}\n`)
        .join('\n'),
  }));
}
