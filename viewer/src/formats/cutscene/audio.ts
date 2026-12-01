// The sound of cutscene playback, on the page (Web Audio): the voice clips (bank 0x16 MP3 streams, decoded
// by the browser's decodeAudioData) and the music and sounds through the game synth (src/audio/).
// Everything follows the playback clock: start() schedules from a tick, cross() fires the synth cues that
// a clock step passes, stop() silences all.
//
// src: src/game/Cutscene/SeqEvents/seqevents.c:cutscene_handleEvent3 (type 11: mp3_startTrack, type 8:
//      music_playTune / music_stopTune, types 6 and 10: sound_addDynamicSound);
//      src/init/Audio/DynamicSound/dynamicsound.c:sound_startVoice (the 1-based sound id, the bus override);
//      src/init/Audio/Tune/tune.c:music_stopTune (id 0: every playing tune, else that tune)

import { GameSynth } from '../../audio/synth.ts';
import type { Client } from '../../ui/client.ts';
import type { CutsceneValue } from './index.ts';
import type { Clock } from './playback.ts';

export interface AudioOptions {
  voice: boolean;
  music: boolean;
  sounds: boolean;
}

export class CutsceneAudio {
  private ctx?: AudioContext;
  private gain?: GainNode;
  private buffers = new Map<number, AudioBuffer | null>();
  private sources: AudioBufferSourceNode[] = [];
  private synth: GameSynth;
  private synthUsed = false;
  /** The tune the synth's sequence player plays (one player: a new tune replaces the last). */
  private tune: number | undefined;
  /** Type-10 sounds playing: synth tag and the tick their end event stops them. */
  private loops: { tag: number; end: number }[] = [];
  private static nextTag = 1;
  problems: string[] = [];
  private client: Client;
  private v: CutsceneValue;

  constructor(client: Client, v: CutsceneValue) {
    this.client = client;
    this.v = v;
    this.synth = GameSynth.shared(client);
  }

  /** Decodes every voice clip of the scene (MP3 through decodeAudioData, at the stream's own rate). */
  async loadVoice(): Promise<void> {
    const { cleanMp3Of, decodeMp3 } = await import('../voice/audio.ts');
    for (const c of this.v.timeline.voice) {
      if (!c.exists || this.buffers.has(c.mp3)) continue;
      try {
        const d = (await this.client.decode(c.asset)).value as { sampleRate?: number };
        this.buffers.set(c.mp3, await decodeMp3(await cleanMp3Of(c.asset, this.client), d.sampleRate || 22050));
      } catch (e) {
        this.buffers.set(c.mp3, null);
        this.problems.push(`voice ${c.mp3}: ${(e as Error).message}`);
      }
    }
  }

  get voiceReady(): number {
    return [...this.buffers.values()].filter(Boolean).length;
  }

  private context(): AudioContext {
    if (!this.ctx) {
      this.ctx = new AudioContext();
      this.gain = this.ctx.createGain();
      this.gain.connect(this.ctx.destination);
    }
    if (this.ctx.state === 'suspended') void this.ctx.resume();
    return this.ctx;
  }

  /** Starts everything that sounds at tick `t` (and is scheduled after it) at `speed`. */
  start(t: number, clock: Clock, speed: number, o: AudioOptions) {
    this.stop();
    if (o.voice) {
      const ctx = this.context();
      const now = ctx.currentTime + 0.03;
      for (const c of this.v.timeline.voice) {
        const buf = this.buffers.get(c.mp3);
        if (!buf) continue;
        const startS = (c.start - t) / clock.ticksPerSecond / speed;
        // The stream plays to its end unless a later stop / start event of the stream cuts it.
        const until = c.until !== undefined ? (c.until - t) / clock.ticksPerSecond / speed : Infinity;
        const offset = startS < 0 ? -startS * speed : 0;
        if (offset >= buf.duration || until <= 0) continue;
        const src = ctx.createBufferSource();
        src.buffer = buf;
        src.playbackRate.value = speed;
        const g = ctx.createGain();
        g.gain.value = c.volume / 255;
        src.connect(g).connect(this.gain!);
        src.start(now + Math.max(0, startS), offset);
        if (Number.isFinite(until)) src.stop(now + until);
        this.sources.push(src);
      }
    }
    // The synth cannot change speed: music and sounds play at 1x only.
    if (o.music && speed === 1) {
      const tune = this.tuneAt(t);
      if (tune !== undefined) this.playTune(tune);
    }
  }

  private playTune(tune: number) {
    this.tune = tune;
    this.play(() => this.synth.playSequence(tune));
  }

  /** Fires the synth cues whose time the clock passed: (from, to]. */
  cross(from: number, to: number, speed: number, o: AudioOptions) {
    if (speed !== 1 || to <= from) return;
    if (o.music) {
      for (const m of this.v.timeline.music) {
        if (m.time <= from || m.time > to) continue;
        if (m.action === 0) this.playTune(m.tune);
        else if (m.action === 9 && this.tune !== undefined && ((m.tune & 0xfff) === 0 || (m.tune & 0xfff) === (this.tune & 0xfff))) {
          // music_stopTune(value, 0): that tune (0: every tune). The sounds play on.
          this.synth.stopSequence(0);
          this.tune = undefined;
        }
      }
    }
    // Type 10 stops at its end event, or at the scene's end (cutscene_handleEvent3).
    const end = this.v.timeline.endTime;
    this.loops = this.loops.filter((l) => {
      if (Math.min(l.end, end) > to) return true;
      this.synth.stopSound(l.tag);
      return false;
    });
    if (o.sounds) {
      for (const s of this.v.timeline.sounds) {
        if (s.start <= from || s.start > to) continue;
        // sound_addDynamicSound(value, position, volume, ...): played here without its 3D position. The id is 1-based
        // (soundBankIndex: audio_playSound plays soundArray[id - 1]); snd->volume = (vol * 0x7FFF) >> 8.
        if (s.bankIndex === null) continue;
        const tag = s.type === 10 ? CutsceneAudio.nextTag++ : undefined;
        if (tag !== undefined) this.loops.push({ tag, end: s.end ?? end });
        const index = s.bankIndex;
        this.play(() => this.synth.playSound(index, { volume: (s.volume * 0x7fff) >> 8, pitch: Math.pow(2, s.cents / 1200), bus: s.bus }, tag));
      }
    }
  }

  /** The tune a play event started before tick `t` and no stop event ended. */
  tuneAt(t: number): number | undefined {
    let tune: number | undefined;
    for (const m of [...this.v.timeline.music].sort((a, b) => a.time - b.time)) {
      if (m.time > t) break;
      if (m.action === 0) tune = m.tune;
      else if (m.action === 9 && tune !== undefined && ((m.tune & 0xfff) === 0 || (m.tune & 0xfff) === (tune & 0xfff))) tune = undefined;
    }
    return tune;
  }

  private play(f: () => Promise<void>) {
    this.synthUsed = true;
    f().catch((e) => this.problems.push(`game synth: ${(e as Error).message}`));
  }

  stop() {
    for (const s of this.sources) {
      try {
        s.stop();
      } catch {
        // not started
      }
    }
    this.sources = [];
    this.loops = [];
    this.tune = undefined;
    if (this.synthUsed) this.synth.stop();
  }

  dispose() {
    this.stop();
    void this.ctx?.close();
  }
}
