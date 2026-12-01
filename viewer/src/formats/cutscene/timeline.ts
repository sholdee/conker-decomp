// Builds a clean timeline from a parsed SeqFile: event times, what each event does, spans, subtitles,
// voice clips, sounds, music and camera cuts. Times are in game ticks (VI retraces, 1/60 s on every
// version: see TICKS_PER_SECOND; EU counts PAL retraces and converts, docs/formats/cutscene.md).

import {
  CHANNEL_FIELDS,
  channelMeaning,
  COMMANDS,
  EVENT_TYPES,
  PART_SET_TEXTURES,
  SPAN_COMMANDS,
  SUBTITLE_LANGUAGE,
  TIMED_EFFECTS,
  TRACK_TYPES,
} from './commands.ts';
import type { ChannelKey, PathKey, RawEvent, SeqFile, TrackInfo } from './seqfile.ts';
import { US_FONT_CHARSET } from '../font/glyphs.ts';
import { plainText, textCodes, type TextCodes } from '../text/codes.ts';
import { textPages, type TextPage } from '../text/index.ts';

/** The unit of every time in a cutscene file, on every version: 1/60 s. US, debug and ECTS run an NTSC VI (60
 *  retraces a second) and the clock counts retraces. EU runs a PAL VI (50 a second) and its clock counts those, but
 *  the EU cutscene code converts the file times x 50 / 60 onto the clock and the clock x 60 / 50 back
 *  (cutscene_computeEndTime, cutscene_dispatchEvents, cutscene_evalTracks, cutscene_findEvent), so a file tick is
 *  1/60 s there too. test/cutscenetiming.test.ts pins the instructions; docs/formats/cutscene.md, Clock. */
export const TICKS_PER_SECOND = 60;

export interface TimedEvent extends RawEvent {
  /** Index in the track's event list (the game's `index`; 0-3 are the header). */
  index: number;
  time: number;
}

export interface TimelineEvent extends TimedEvent {
  kind: EventKind;
  label: string;
  detail: string;
  /** End of the span the handler gives the event (from cutscene_findEvent), when it has one. */
  end?: number;
  /** The event is a time marker (type 0, delta 0): it only sets the clock. */
  marker?: boolean;
  /** Asset ids this event refers to. */
  refs?: { id: string; rel: string }[];
}

export type EventKind =
  | 'marker' | 'wait' | 'lod' | 'anim' | 'camera' | 'morph' | 'command' | 'sound' | 'subtitle' | 'music'
  | 'eye' | 'voice' | 'face' | 'partset' | 'trackmode' | 'unknown';

export interface ChannelLane {
  channel: number;
  field: string;
  meaning: string;
  keys: ChannelKey[];
}

export interface TrackTimeline {
  index: number;
  info: TrackInfo | null;
  kind: string;
  /** Header events: [0].value start, [1].value end, [2].value scene length (-9999 = none). */
  start: number | null;
  end: number | null;
  sceneLength: number | null;
  path: PathKey[];
  channels: ChannelLane[];
  /** A channel-key list exists for this track (else the game evaluates no channels). */
  hasChannelList: boolean;
  events: TimelineEvent[];
}

export interface SubtitleCue {
  track: number;
  language: number;
  /** gSeqTextLists index. */
  text: number;
  page: number;
  start: number;
  end: number;
  /** Colour index (u.subtitle.unk5): 0 white, 1 light yellow, 2 dark grey. */
  color: number;
  /** The page as plain text (text/codes.ts:plainText; runtime only). */
  content: string;
}

export interface VoiceClip {
  track: number;
  /** Bank 0x16 entry: mp3_startTrack(id) loads rom_findPath(2, 22, id). */
  mp3: number;
  asset: string;
  /** False when bank 0x16 has no data for this id (mp3_startTrack then plays nothing). */
  exists: boolean;
  start: number;
  /** Next stop / start event of the voice stream, if any (the stream may end before). */
  until?: number;
  volume: number;
}

export interface SoundCue {
  track: number;
  /** sound_addDynamicSound id: a 1-based game sound id (soundBankIndex). */
  sound: number;
  /** The sound in the bank's instrument 0 (`snd/<k>`, the game synth's playSound index), or null for no sound. */
  bankIndex: number | null;
  start: number;
  end?: number;
  /** Type 6 plays to its end; type 10 stops at its end event (or the scene's end). */
  type: 6 | 10;
  volume: number;
  cents: number;
  /** The voice's fx bus: type 6 sets the record's bus override (0x400 bus 0, 0x800 with unk4 2: bus 1); type 10 none. */
  bus?: 0 | 1;
}

/** Sound ids the voice code rejects: 0 is no sound, and sound_startVoice plays no id >= 1763. src: dynamicsound.c:sound_startVoice */
export const SOUND_ID_LIMIT = 1763;

/**
 * The instrument-0 sound of a game sound id: sound_startVoice passes the id to audio_playSound, which plays
 * soundArray[id - 1] (audio_allocSoundState(bank, soundId - 1)). Null for 0 and for ids sound_startVoice drops.
 * src: src/init/Audio/DynamicSound/dynamicsound.c:sound_startVoice; src/libultra/audio/n_sndplayer.c:audio_playSound
 */
export function soundBankIndex(id: number): number | null {
  const s = id & 0x7fff;
  return s === 0 || s >= SOUND_ID_LIMIT ? null : s - 1;
}

export interface MusicCue {
  track: number;
  tune: number;
  time: number;
  action: number;
  label: string;
}

export interface TextRef {
  track: number;
  text: number;
  time: number;
  end: number;
  label: string;
}

export interface CutsceneTimeline {
  ticksPerSecond: number;
  /** gCutsceneEndTimes (cutscene_computeEndTime). */
  endTime: number;
  /** gCutsceneStartTime: the time of the first command 0x77 (cutscene_prescanEvents), else 0. */
  startTime: number;
  flags: { chained: boolean; noSkip: boolean; keepPlayer: boolean; changesLevel: boolean };
  /** cutscene_pickCameraTrack at the start. */
  initialCamera: number;
  cameraCuts: { time: number; track: number; from: number }[];
  tracks: TrackTimeline[];
  /** Channel / event lists past numTracks: the game never reads them. */
  unusedChannelLists: number[];
  unusedEventLists: number[];
  subtitles: SubtitleCue[];
  voice: VoiceClip[];
  sounds: SoundCue[];
  music: MusicCue[];
  textBoxes: TextRef[];
  texts: (CutsceneText | null)[];
  /** Event type / command counts (for the summary). */
  stats: { events: number; keys: number; pathKeys: number };
}

/** Assigns each event its time, as cutscene_dispatchEvents / cutscene_findEvent walk the list:
 *  the clock starts at header [0].value; a type-0 event with delta 0 sets it to its value; every other
 *  event fires at the clock and then advances it by its delta (delta 0 chains events at one time). */
export function timeEvents(list: RawEvent[]): TimedEvent[] {
  // src: src/game/Cutscene/SeqEvents/seqevents.c:cutscene_dispatchEvents
  const out: TimedEvent[] = [];
  let time = list[0]?.value ?? 0;
  for (let i = 4; i < list.length; i++) {
    const e = list[i];
    out.push({ ...e, index: i, time });
    if (e.delta === 0 && e.type === 0) time = e.value;
    else time += e.delta;
  }
  // A marker's own time is the time it sets.
  for (const e of out) if (e.delta === 0 && e.type === 0) e.time = e.value;
  return out;
}

export interface Match {
  value?: number;
  a4?: number;
  a5?: number;
}

/** cutscene_findEvent: the first event after `afterIndex` of `type` matching `m` on the track, and its
 *  time; the scene's end time when there is none. Markers are skipped (they only set the clock). */
export function findEvent(events: TimedEvent[], afterIndex: number, type: number, m: Match, endTime: number): { event?: TimedEvent; time: number } {
  // src: src/game/Cutscene/SeqEvents/seqevents.c:cutscene_findEvent
  for (const e of events) {
    if (e.index <= afterIndex || (e.delta === 0 && e.type === 0)) continue;
    if (e.type !== type) continue;
    if (m.value !== undefined && e.value !== m.value) continue;
    if (m.a4 !== undefined && e.a4 !== m.a4) continue;
    if (m.a5 !== undefined && e.a5 !== m.a5) continue;
    return { event: e, time: e.time };
  }
  return { time: endTime };
}

/** cutscene_computeEndTime. */
export function computeEndTime(file: SeqFile): number {
  // src: src/game/Cutscene/Sequence/sequence.c:cutscene_computeEndTime
  const n = file.numTracks;
  if (!n) return 0;
  const ev0 = file.events[0];
  if (ev0 && ev0.length >= 4 && ev0[2].value !== -9999) return ev0[2].value;
  let end = 0;
  let found = false;
  for (let i = 0; i < n; i++) {
    const ev = file.events[i];
    if ((file.paths[i]?.length ?? 0) && ev?.length) {
      if (end < ev[1].value) {
        end = ev[1].value;
        found = true;
      }
    }
  }
  if (!found) {
    for (let i = 0; i < n; i++) {
      const ch = file.channels[i];
      if ((file.paths[i]?.length ?? 0) && ch?.length && end < ch[ch.length - 1].time) end = ch[ch.length - 1].time;
    }
  }
  return end;
}

const hex2 = (n: number) => '0x' + (n >>> 0).toString(16).toUpperCase();
const vol255 = (v: number) => (v === 0 ? 255 : v & 0xff);

export interface TimelineContext {
  /** Asset ids that exist (to only link to real assets). */
  has: (id: string) => boolean;
  /** Retail bank number -> this ROM's bank index, for the asset ids of links (default: the identity, US/EU). */
  bank?: (retail: number) => number;
  /** Ticks per second, when not 60. */
  ticksPerSecond?: number;
  /** This ROM's text codes and font charset (default: the US ones). */
  text?: { codes: TextCodes; charset: number[] };
}

/** One gSeqTextLists entry: the text box style its first byte picks, and its pages (the game-text decoder). */
export interface CutsceneText {
  /** 'BE' / 'BF' when the text starts with that style byte. */
  style?: 'BE' | 'BF';
  pages: TextPage[];
}

/** A leading 0xBE / 0xBF picks the subtitle box style (config.flags 0x8013 / 0x8019) and is not drawn; the rest is
 *  game text, split into pages and tokenized by the text decoder.
 *  src: src/game/Cutscene/SeqEvents/seqevents.c:cutscene_handleEvent1 (subtitle types) */
export function cutsceneText(bytes: number[], codes: TextCodes, charset: number[]): CutsceneText {
  const style = bytes[0] === 0xbe ? 'BE' : bytes[0] === 0xbf ? 'BF' : undefined;
  return { style, pages: textPages(style ? bytes.slice(1) : bytes, codes, charset) };
}

// src: src/init/Audio/Mp3Stream/mp3stream.c:mp3_startTrack (rom_findPath(&size, 2, 22, id)); level geometry: bank 4
const voiceAssetId = (ctx: TimelineContext, n: number) => `t/${(ctx.bank ?? ((k: number) => k))(0x16)}/${n}`;
const levelAssetId = (ctx: TimelineContext, n: number) => `t/${(ctx.bank ?? ((k: number) => k))(0x04)}/${n}`;

export function buildTimeline(file: SeqFile, ctx: TimelineContext): CutsceneTimeline {
  const voiceId = (n: number) => voiceAssetId(ctx, n);
  const endTime = computeEndTime(file);
  // Only lists below numTracks are ever read (gSeqTrackCounts bounds every loop).
  const timed = Array.from({ length: file.numTracks }, (_, i) => (file.events[i] ? timeEvents(file.events[i]!) : []));
  const tx = ctx.text ?? { codes: textCodes('us'), charset: US_FONT_CHARSET };
  const texts = file.texts.map((t) => (t ? cutsceneText(t.bytes, tx.codes, tx.charset) : null));

  // ---- prescan (src: sequence.c:cutscene_prescanEvents) ----
  const has5 = (v: number) => timed.some((l) => l.some((e) => e.type === 5 && e.value === v));
  let startTime = 0;
  for (let i = 0; i < file.numTracks; i++) {
    const f = findEvent(timed[i], 3, 5, { value: 0x77 }, endTime);
    if (f.event) startTime = f.time; // the last track with one wins, as in the C
  }
  const flags = { chained: has5(0x1e), noSkip: has5(0xe), keepPlayer: has5(0x68), changesLevel: has5(0x44) };

  // ---- camera (src: sequence.c:cutscene_pickCameraTrack, seqevents.c:cutscene_handleEvent1 type 3) ----
  let initialCamera = -1;
  let best = 99999;
  for (let i = 0; i < file.numTracks; i++) {
    const f = findEvent(timed[i], 3, 3, {}, endTime);
    if (f.event && f.time < best) {
      best = f.time;
      initialCamera = f.event.value;
    }
  }
  if (initialCamera === -1) {
    initialCamera = 0;
    for (let i = 0; i < file.numTracks; i++) if (file.infos[i]?.type === 1) { initialCamera = i; break; }
  }
  const cuts = timed
    .flatMap((l) => l.filter((e) => e.type === 3))
    .filter((e) => e.value < file.numTracks && file.infos[e.value]?.type === 1)
    .sort((a, b) => a.time - b.time);
  const cameraCuts: CutsceneTimeline['cameraCuts'] = [];
  let cam = initialCamera;
  for (const e of cuts) {
    if (e.value !== cam) cameraCuts.push({ time: e.time, track: e.value, from: cam });
    cam = e.value;
  }

  const subtitles: SubtitleCue[] = [];
  const voice: VoiceClip[] = [];
  const sounds: SoundCue[] = [];
  const music: MusicCue[] = [];
  const textBoxes: TextRef[] = [];

  const tracks: TrackTimeline[] = [];
  for (let i = 0; i < file.numTracks; i++) {
    const info = file.infos[i] ?? null;
    const raw = file.events[i];
    const evs = timed[i];
    const events = evs.map((e) => describe(e, evs, file, endTime, ctx));
    for (const e of events) {
      if (e.type === 11 && e.a4 === 0) {
        const nx = evs.find((n) => n.index > e.index && n.type === 11 && (n.a4 === 3 || n.a4 === 0));
        voice.push({ track: i, mp3: e.value, asset: voiceId(e.value), exists: ctx.has(voiceId(e.value)), start: e.time, until: nx?.time, volume: vol255(e.a6) });
      } else if ((e.type === 6 || (e.type === 10 && e.a4 === 0))) {
        // src: seqevents.c:cutscene_handleEvent3 (types 6 and 10): sflags 0x800 (bus 1) for type 6 with unk4 2, else 0x400 (bus 0)
        const bus = e.type === 6 ? (e.a4 === 2 ? 1 : 0) : undefined;
        sounds.push({ track: i, sound: e.value, bankIndex: soundBankIndex(e.value), start: e.time, end: e.end, type: e.type as 6 | 10, volume: vol255(e.a6), cents: e.a5 * 50, bus });
      } else if (e.type === 8) {
        music.push({ track: i, tune: e.value, time: e.time, action: e.a4, label: e.label });
      } else if (e.type === 5 && e.value === 0x65 && e.a4 === 0 && (e.a5 === 17 || e.a5 === 18 || e.a5 === 21)) {
        textBoxes.push({ track: i, text: e.a6, time: e.time, end: e.end ?? endTime, label: TIMED_EFFECTS[e.a5] });
      }
    }
    subtitles.push(...subtitleCues(evs, i, texts, endTime));
    const lanes = new Map<number, ChannelKey[]>();
    for (const k of file.channels[i] ?? []) (lanes.get(k.channel) ?? lanes.set(k.channel, []).get(k.channel)!).push(k);
    tracks.push({
      index: i,
      info,
      kind: TRACK_TYPES[info?.type ?? 0] ?? `type ${info?.type}`,
      start: raw && raw.length >= 4 ? raw[0].value : null,
      end: raw && raw.length >= 4 ? raw[1].value : null,
      sceneLength: raw && raw.length >= 4 ? raw[2].value : null,
      path: file.paths[i] ?? [],
      hasChannelList: !!file.channels[i],
      channels: [...lanes.entries()]
        .sort((a, b) => a[0] - b[0])
        .map(([channel, keys]) => {
          const field = CHANNEL_FIELDS[channel] ?? `channel ${channel}`;
          return { channel, field, meaning: CHANNEL_FIELDS[channel] ? channelMeaning(info?.type ?? 0, CHANNEL_FIELDS[channel]) : field, keys };
        }),
      events,
    });
  }
  subtitles.sort((a, b) => a.start - b.start || a.track - b.track);

  const unused = (n: number) => Array.from({ length: Math.max(0, n - file.numTracks) }, (_, j) => file.numTracks + j);
  return {
    ticksPerSecond: ctx.ticksPerSecond ?? TICKS_PER_SECOND,
    endTime,
    startTime,
    flags,
    initialCamera,
    cameraCuts,
    tracks,
    unusedChannelLists: unused(file.numChannelLists),
    unusedEventLists: unused(file.numEventLists),
    subtitles,
    voice,
    sounds,
    music,
    textBoxes,
    texts,
    stats: {
      events: tracks.reduce((n, t) => n + t.events.length, 0),
      keys: tracks.reduce((n, t) => n + t.channels.reduce((m, c) => m + c.keys.length, 0), 0),
      pathKeys: tracks.reduce((n, t) => n + t.path.length, 0),
    },
  };
}

/** Subtitle pages, as the text box shows them. Open (action 0) creates the box on page 0. A close
 *  (action 2) sets TEXTBOX_CLOSE: text_advancePage (unk5 0) with the fade, text_advancePageNow
 *  (unk5 != 0) with TEXTBOX_SKIP_ANIM as well. Both make text_updateBox leave TEXTBOX_STATE_SHOW, go
 *  through TEXT_OUT and page++, so the next page shows (at once with SKIP_ANIM); only when no page is
 *  left does the box shrink away. Release (action 1) ends the box after the current page
 *  (text_closeBoxSkipPages sets page = numPages) or at once (unk5 != 0: text_removeBox); another open
 *  removes the old box; the scene's end destroys it (cutsceneOnly). The pages left unshown at a box end
 *  are never shown, so each cue is exactly one page.
 *  src: seqevents.c:cutscene_handleEvent1 (subtitle types), sequence.c:cutscene_getSubtitleSlot,
 *  cutscene_releaseSubtitle; Text/TextBox/textbox.c:text_updateBox, text_advancePage,
 *  text_advancePageNow, text_closeBoxSkipPages, text_removeBox. */
export function subtitleCues(evs: TimedEvent[], track: number, texts: (Pick<CutsceneText, 'pages'> | null)[], endTime: number): SubtitleCue[] {
  const out: SubtitleCue[] = [];
  type Open = { e: TimedEvent; page: number; start: number; color: number };
  let open = null as Open | null;
  const pagesOf = (o: TimedEvent) => texts[o.value]?.pages ?? [];
  const emit = (end: number) => {
    if (!open) return;
    const page = pagesOf(open.e)[open.page];
    const content = page ? plainText(page.tokens) : '';
    out.push({ track, language: SUBTITLE_LANGUAGE[open.e.type], text: open.e.value, page: open.page, start: open.start, end, color: open.color, content });
  };
  for (const e of evs) {
    if (!(e.type in SUBTITLE_LANGUAGE) || (e.delta === 0 && e.type === 0)) continue;
    if (e.a4 === 0) {
      emit(e.time);
      open = { e, page: 0, start: e.time, color: e.a5 };
    } else if (e.a4 === 1) {
      emit(e.time);
      open = null;
    } else if (open) {
      // Either close kind: next page, or the end of the box after the last one. The colour change
      // (closeColor = unk6) applies to the box from here on.
      emit(e.time);
      const o: Open = open;
      open = o.page + 1 < pagesOf(o.e).length ? { e: o.e, page: o.page + 1, start: e.time, color: e.a6 ? e.a6 - 1 : o.color } : null;
    }
  }
  emit(endTime);
  return out.filter((c) => c.end >= c.start);
}

function describe(e: TimedEvent, evs: TimedEvent[], file: SeqFile, endTime: number, ctx: TimelineContext): TimelineEvent {
  const voiceId = (n: number) => voiceAssetId(ctx, n);
  const levelId = (n: number) => levelAssetId(ctx, n);
  const base = (kind: EventKind, label: string, detail = '', extra: Partial<TimelineEvent> = {}): TimelineEvent => ({ ...e, kind, label, detail, ...extra });
  const next = (type: number, m: Match = {}) => findEvent(evs, e.index, type, m, endTime);
  const args = `unk4 ${e.a4}, unk5 ${e.a5}, unk6 ${e.a6}`;
  // src: seqevents.c:cutscene_handleEvent1/2/3 for every branch below
  switch (e.type) {
    case 0:
      return e.delta === 0 ? base('marker', `time ${e.value}`, 'sets the clock', { marker: true }) : base('wait', `wait ${e.delta}`, 'no handler; only advances the clock');
    case 1:
      return base('lod', `LOD ${e.value || 'auto (0xFF)'}`, 'Actor.forced_lod');
    case 2: {
      if (e.a4 !== 0) return base('anim', 'animation end', e.a5 === 1 ? 'keeps the previous animation looping' : 'ends the previous animation');
      const f = next(2);
      const blend = e.a6 > 0 ? e.a6 - 1 : 5;
      // Loops unless the next type-2 event is an end marker that does not ask to keep looping.
      const loop = !f.event || f.event.a4 === 0 || (f.event.a4 === 1 && f.event.a5 === 1);
      return base('anim', `animation ${e.value}`, `actor_playAnim: blend ${blend}${e.a5 ? ', held (speed 0)' : ', speed fits the span'}${loop ? ', loops' : ''}`, { end: f.time });
    }
    case 3:
      return base('camera', `camera → track ${e.value}`, file.infos[e.value]?.type === 1 ? '' : 'not a camera track: ignored');
    case 4:
      return e.a4 ? base('morph', 'morph end', '') : base('morph', `morph to ${e.value}`, 'Actor.morphTarget; duration = span / 2', { end: next(4).time });
    case 5: {
      const name = COMMANDS[e.value] ?? `command ${hex2(e.value)}`;
      const span = SPAN_COMMANDS[e.value];
      let end: number | undefined;
      if (span && e.a4 === 0) end = next(5, { value: e.value, a4: span.end1 ? 1 : undefined, a5: span.a5 ? e.a5 : undefined }).time;
      let label = name;
      const refs: { id: string; rel: string }[] = [];
      if (e.value === 0x65) label = `${name}: ${TIMED_EFFECTS[e.a5] ?? `kind ${e.a5}`}${e.a4 ? ' (end)' : ''}`;
      else if (span && e.a4 !== 0) label = `${name} (end)`;
      if (e.value === 0x44) label = `${name} → level ${e.a4}${e.a5 ? `, spawn ${e.a6}` : ''}`;
      if (e.value === 0x1e) label = `${name} → cutscene ${e.a4}`;
      if (e.value === 0x44 && ctx.has(levelId(e.a4))) refs.push({ id: levelId(e.a4), rel: 'level' });
      return base('command', label, `${hex2(e.value)}: ${args}`, { end, refs: refs.length ? refs : undefined });
    }
    case 6:
    case 10: {
      if (e.type === 10 && e.a4 !== 0) return base('sound', `sound ${e.value} ${['', 'end', 'fade-in end', 'fade-out start'][e.a4] ?? `mark ${e.a4}`}`);
      const f = next(e.type, { value: e.value, a4: 1 });
      // The id is 1-based: instrument 0's sound id - 1 (soundBankIndex), the snd/<k> asset.
      const k = soundBankIndex(e.value);
      const snd = k === null ? undefined : `snd/${k}`;
      return base('sound', `sound ${e.value}`, `volume ${vol255(e.a6)}, ${e.a5 * 50} cents${e.type === 6 ? ', plays to its end' + (e.a4 === 2 ? ', bus 1' : '') : ''}${k === null ? ', no sound (id 0 or >= 1763)' : ''}`, {
        end: e.type === 10 ? (f.event ? f.time : endTime) : undefined,
        refs: snd && ctx.has(snd) ? [{ id: snd, rel: 'sound' }] : undefined,
      });
    }
    case 8: {
      const acts: Record<number, string> = { 0: 'play', 1: 'set channel volume', 2: 'set fade', 3: 'no-op', 4: 'fade channel volume', 5: 'fade target', 6: 'fade', 7: 'fade target', 8: 'jump to marker', 9: 'stop' };
      let end: number | undefined;
      if (e.a4 === 4) end = next(8, { value: e.value, a4: 5, a5: e.a5 }).time;
      if (e.a4 === 6) end = next(8, { value: e.value, a4: 7 }).time;
      return base('music', `tune ${e.value}: ${acts[e.a4] ?? `action ${e.a4}`}`, `channel ${e.a5}, unk6 ${e.a6}`, { end });
    }
    case 9:
      return base('eye', `eye ${e.a4} = ${e.value + 10}`, 'Actor.eyeCode');
    case 11: {
      const acts: Record<number, string> = { 0: 'start', 1: 'fade volume', 2: 'fade end', 3: 'stop', 4: 'pause', 5: 'resume' };
      const refs = e.a4 === 0 && ctx.has(voiceId(e.value)) ? [{ id: voiceId(e.value), rel: 'voice' }] : undefined;
      const end = e.a4 === 1 ? next(11, { value: e.value, a4: 2 }).time : undefined;
      return base('voice', e.a4 === 0 ? `voice ${e.value}` : `voice ${acts[e.a4] ?? `action ${e.a4}`}`, `volume ${vol255(e.a6)}`, { refs, end });
    }
    case 12: {
      if (!e.value) return base('face', 'expression 0', 'ignored');
      const end = e.a5 ? undefined : next(12).time;
      return base('face', e.a6 ? `default expression ${e.value}` : `expression ${e.value}`, `morph ${e.a4}${e.a5 ? ', held' : ''}`, { end: e.a6 ? undefined : end });
    }
    case 13: {
      const acts = ['create', 'remove', 'set seg6 texture', 'set seg7 texture'];
      const tex = e.a4 >= 2 ? PART_SET_TEXTURES[e.a5] : undefined;
      const refs = tex !== undefined && ctx.has(`tex/${tex}`) ? [{ id: `tex/${tex}`, rel: 'texture' }] : undefined;
      return base('partset', `part set ${e.value + 1}: ${acts[e.a4] ?? `action ${e.a4}`}`, tex !== undefined ? `texture ${tex}` : '', { refs });
    }
    case 17: {
      const slots = ['follow path heading', 'look target', 'look at track'];
      return base('trackmode', `${slots[e.value] ?? `slot ${e.value}`} ${e.a4 ? 'on' : 'off'}`, e.value === 2 ? `track ${e.a5}, y + ${e.a6}` : e.value === 1 ? `${e.a5 ? 'camera eye' : 'own angles'}, y + ${e.a6}` : '');
    }
    case 7:
    case 14:
    case 15:
    case 16:
    case 18: {
      const lang = SUBTITLE_LANGUAGE[e.type];
      const what = e.a4 === 0 ? `open text ${e.value}` : e.a4 === 1 ? (e.a5 ? 'remove now' : 'release') : e.a5 ? 'next page (no transition)' : 'next page';
      return base('subtitle', `subtitle: ${what}`, `language ${lang}${e.a4 === 0 ? `, colour ${e.a5}` : ''}`);
    }
    default:
      return base('unknown', EVENT_TYPES[e.type] ?? `type ${e.type}`, args);
  }
}
