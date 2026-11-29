// Web Worker host of the audio engine. The page asks it for PCM a little ahead of the playback position
// ("pull") and schedules what comes back; commands (play a sequence, a sound, a note) take effect in the
// PCM rendered after them. Offline renders run on a second, fresh engine so they are reproducible and do
// not disturb what is playing.

import { AudioEngine, type SequenceOptions, type SoundOptions } from './engine.ts';
import type { AudioPack } from './locate.ts';

export type SynthRequest =
  | { t: 'init'; wasm: ArrayBuffer; pack: AudioPack; outputMode: number }
  | { t: 'pull'; frames: number }
  | { t: 'playSequence'; sequence: number; opts: SequenceOptions }
  | { t: 'stopSequence'; player: number }
  | { t: 'channels'; mask: number; enabled: boolean; player: number }
  | { t: 'playSound'; index: number; opts: SoundOptions; tag?: number }
  | { t: 'stopSound'; tag: number }
  | { t: 'stopSounds' }
  | { t: 'noteOn'; program: number; key: number; velocity: number; channel: number }
  | { t: 'noteOff'; key: number; channel: number }
  | { t: 'outputMode'; mode: number }
  | { t: 'render'; id: number; what: RenderWhat; seconds: number };

/** What an offline render plays from time 0. */
export type RenderWhat =
  | { sequence: number; volume?: number; mutedChannels?: number }
  | { sound: number; opts?: SoundOptions }
  | { note: { program: number; key: number; velocity?: number; seconds: number } };

export interface SynthInfo {
  sampleRate: number;
  sequenceCount: number;
  soundCount: number;
  instrumentCount: number;
  musicVolumes?: number[];
}

export interface SynthStatus {
  /** N_ALCSPlayer.state of the three sequence players. */
  players: number[];
  /** MIDI channels that hold an instrument on player 0. */
  channels: number;
  rspInstructions: number;
  commands: number;
  loadedBanks: number;
  /** Peak of the PCM in this reply (0-32767). */
  peak: number;
}

export type SynthReply =
  | { t: 'ready'; info: SynthInfo }
  | { t: 'pcm'; pcm: Int16Array; status: SynthStatus }
  | { t: 'rendered'; id: number; pcm: Int16Array; ms: number }
  | { t: 'error'; message: string; id?: number };

let engine: AudioEngine | undefined;
let module: WebAssembly.Module | undefined;
let pack: AudioPack | undefined;
let outputMode = 2;
/** The engine handles of the sounds the page started with a tag (GameSynth.playSound's `tag`). */
const tagged = new Map<number, number>();

const post = (r: SynthReply, transfer: Transferable[] = []) => (self as unknown as Worker).postMessage(r, transfer);

function concat(chunks: Int16Array[]): Int16Array {
  const out = new Int16Array(chunks.reduce((n, c) => n + c.length, 0));
  let o = 0;
  for (const c of chunks) {
    out.set(c, o);
    o += c.length;
  }
  return out;
}

function start(e: AudioEngine, what: RenderWhat): number {
  if ('sequence' in what) {
    e.playSequence(what.sequence, { volume: what.volume, mutedChannels: what.mutedChannels });
    return 0;
  }
  if ('sound' in what) {
    e.playSound(what.sound, what.opts);
    return 0;
  }
  e.noteOn(what.note.program, what.note.key, what.note.velocity ?? 127);
  return what.note.seconds;
}

async function handle(m: SynthRequest): Promise<void> {
  if (m.t === 'init') {
    module = await WebAssembly.compile(m.wasm);
    pack = m.pack;
    outputMode = m.outputMode;
    engine = await AudioEngine.create(module, pack, outputMode);
    const info: SynthInfo = {
      sampleRate: engine.sampleRate,
      sequenceCount: engine.sequenceCount,
      soundCount: engine.soundCount,
      instrumentCount: engine.instrumentCount,
      musicVolumes: pack.musicVolumes,
    };
    return post({ t: 'ready', info });
  }
  if (!engine || !module || !pack) throw new Error('audio engine not initialised');
  switch (m.t) {
    case 'pull': {
      const chunks: Int16Array[] = [];
      for (let i = 0; i < m.frames; i++) chunks.push(engine.frame());
      const pcm = concat(chunks);
      let peak = 0;
      for (const s of pcm) if (s > peak || -s > peak) peak = Math.abs(s);
      const st = engine.stats();
      const status: SynthStatus = {
        players: [0, 1, 2].map((p) => engine!.sequenceState(p)),
        channels: engine.channelsInUse(0),
        rspInstructions: st.rspInstructions,
        commands: st.commands,
        loadedBanks: st.loadedBanks,
        peak,
      };
      return post({ t: 'pcm', pcm, status }, [pcm.buffer]);
    }
    case 'playSequence':
      return engine.playSequence(m.sequence, m.opts);
    case 'stopSequence':
      return engine.stopSequence(m.player);
    case 'channels':
      return engine.setChannelsEnabled(m.mask, m.enabled, m.player);
    case 'playSound': {
      const h = engine.playSound(m.index, m.opts);
      if (m.tag !== undefined) tagged.set(m.tag, h);
      return;
    }
    case 'stopSound': {
      const h = tagged.get(m.tag);
      tagged.delete(m.tag);
      if (h !== undefined) engine.stopSound(h);
      return;
    }
    case 'stopSounds':
      tagged.clear();
      return engine.stopAllSounds();
    case 'noteOn':
      return engine.noteOn(m.program, m.key, m.velocity, m.channel);
    case 'noteOff':
      return engine.noteOff(m.key, m.channel);
    case 'outputMode':
      outputMode = m.mode;
      return engine.setOutputMode(m.mode);
    case 'render': {
      const t0 = performance.now();
      const e = await AudioEngine.create(module, pack, outputMode);
      const noteSeconds = start(e, m.what);
      let pcm: Int16Array;
      if (noteSeconds > 0) {
        const held = e.render(noteSeconds);
        e.noteOff((m.what as { note: { key: number } }).note.key);
        pcm = concat([held, e.render(Math.max(0, m.seconds - noteSeconds))]);
      } else {
        pcm = e.render(m.seconds);
      }
      return post({ t: 'rendered', id: m.id, pcm, ms: performance.now() - t0 }, [pcm.buffer]);
    }
  }
}

self.onmessage = (ev: MessageEvent<SynthRequest>) => {
  handle(ev.data).catch((e) => post({ t: 'error', message: (e as Error).message ?? String(e), id: 'id' in ev.data ? ev.data.id : undefined }));
};
