// The page-side handle of the game synth: one engine worker and one AudioContext per page, shared by every
// view that embeds <PlayWithGameSynth>. The worker renders PCM a quarter of a second ahead of the playback
// position; this class schedules it. Nothing is created until the first play or render.

import type { Client } from '../ui/client.ts';
import { OUTPUT_STEREO, SEQ_STOPPED, type SequenceOptions, type SoundOptions } from './engine.ts';
import type { RenderWhat, SynthInfo, SynthReply, SynthRequest, SynthStatus } from './engine.worker.ts';
import { writeWav } from '../formats/audio/wav.ts';

export interface SynthState {
  phase: 'idle' | 'loading' | 'ready' | 'error';
  error?: string;
  info?: SynthInfo;
  /** True while PCM is being produced and scheduled. */
  running: boolean;
  status?: SynthStatus;
  /** What the last play call started, for views to show their own button as active. */
  current?: string;
}

/** Seconds of audio to keep scheduled ahead of the playback position. */
const LEAD = 0.25;
/** Audio thread steps per pull (about 33 ms each). */
const PULL_FRAMES = 4;
/** Stop pulling after this many seconds of digital silence with every player stopped. */
const IDLE_SECONDS = 1.5;

const wasmUrl = new URL('../wasm/conker_audio.wasm', import.meta.url);

export class GameSynth {
  private static instances = new WeakMap<Client, GameSynth>();

  /** The synth of this page (one per explorer client, that is, per loaded ROM). */
  static shared(client: Client): GameSynth {
    let s = GameSynth.instances.get(client);
    if (!s) GameSynth.instances.set(client, (s = new GameSynth(client)));
    return s;
  }

  state: SynthState = { phase: 'idle', running: false };

  private client: Client;
  private worker?: Worker;
  private ready?: Promise<SynthInfo>;
  private ctx?: AudioContext;
  private gain?: GainNode;
  private nextTime = 0;
  private pulling = false;
  private timer?: ReturnType<typeof setInterval>;
  private silentFor = 0;
  private listeners = new Set<(s: SynthState) => void>();
  private renders = new Map<number, { resolve: (r: { pcm: Int16Array; ms: number }) => void; reject: (e: Error) => void }>();
  private nextId = 1;

  private constructor(client: Client) {
    this.client = client;
  }

  subscribe(fn: (s: SynthState) => void): () => void {
    this.listeners.add(fn);
    fn(this.state);
    return () => this.listeners.delete(fn);
  }

  private set(patch: Partial<SynthState>) {
    this.state = { ...this.state, ...patch };
    for (const fn of this.listeners) fn(this.state);
  }

  /** Starts the worker and loads the ROM's audio files into it (once). */
  load(): Promise<SynthInfo> {
    if (this.ready) return this.ready;
    this.set({ phase: 'loading', error: undefined });
    this.ready = (async () => {
      const res = await fetch(wasmUrl);
      const wasm = res.ok ? await res.arrayBuffer() : new ArrayBuffer(0);
      // A dev server answers a missing file with the app's HTML: check the WebAssembly magic, not the status.
      if (new DataView(wasm).byteLength < 4 || new DataView(wasm).getUint32(0) !== 0x0061736d) {
        throw new Error('The game synth module is not built. Run "npm run build:wasm" in viewer/.');
      }
      const pack = await this.client.audioPack();
      const worker = new Worker(new URL('./engine.worker.ts', import.meta.url), { type: 'module' });
      this.worker = worker;
      const info = await new Promise<SynthInfo>((resolve, reject) => {
        worker.onmessage = (ev: MessageEvent<SynthReply>) => {
          const r = ev.data;
          if (r.t === 'ready') resolve(r.info);
          else if (r.t === 'pcm') this.onPcm(r.pcm, r.status);
          else if (r.t === 'rendered') {
            this.renders.get(r.id)?.resolve(r);
            this.renders.delete(r.id);
          } else if (r.t === 'error') {
            const e = new Error(r.message);
            if (r.id !== undefined && this.renders.has(r.id)) {
              this.renders.get(r.id)!.reject(e);
              this.renders.delete(r.id);
            } else {
              reject(e);
              this.fail(e);
            }
          }
        };
        worker.onerror = (ev) => reject(new Error(ev.message || 'audio engine worker failed'));
        const slices = pack.slices.map((s) => s.bytes.buffer as ArrayBuffer);
        this.send({ t: 'init', wasm, pack, outputMode: OUTPUT_STEREO }, [wasm, ...slices]);
      });
      this.set({ phase: 'ready', info });
      return info;
    })();
    const attempt = this.ready;
    attempt.catch((e) => {
      // A failed load is not kept: the next play or render tries again, for example after the module was
      // built. The state keeps the error text until then.
      if (this.ready === attempt) this.ready = undefined;
      this.worker?.terminate();
      this.worker = undefined;
      this.fail(e as Error);
    });
    return attempt;
  }

  private fail(e: Error) {
    this.stopPump();
    this.set({ phase: 'error', error: e.message, running: false, current: undefined });
  }

  private send(m: SynthRequest, transfer: Transferable[] = []) {
    this.worker?.postMessage(m, transfer);
  }

  // ---- playback ----------------------------------------------------------------------------------------

  /** Must run inside a user gesture the first time (browsers start an AudioContext only then). */
  private async wake(): Promise<void> {
    const info = await this.load();
    if (!this.ctx) {
      this.ctx = new AudioContext({ latencyHint: 'interactive' });
      this.gain = this.ctx.createGain();
      this.gain.connect(this.ctx.destination);
      void info;
    }
    if (this.ctx.state === 'suspended') await this.ctx.resume().catch(() => undefined);
    this.silentFor = 0;
    if (!this.timer) {
      this.nextTime = this.ctx.currentTime + 0.05;
      this.timer = setInterval(() => this.pump(), 40);
      this.set({ running: true });
      this.pump();
    }
  }

  private pump() {
    if (!this.ctx || this.pulling || this.state.phase !== 'ready') return;
    if (this.nextTime - this.ctx.currentTime > LEAD) return;
    this.pulling = true;
    this.send({ t: 'pull', frames: PULL_FRAMES });
  }

  private onPcm(pcm: Int16Array, status: SynthStatus) {
    this.pulling = false;
    const ctx = this.ctx;
    const rate = this.state.info?.sampleRate;
    if (!ctx || !rate) return;
    const n = pcm.length / 2;
    if (n > 0) {
      const buf = ctx.createBuffer(2, n, rate);
      const l = buf.getChannelData(0);
      const r = buf.getChannelData(1);
      for (let i = 0; i < n; i++) {
        l[i] = pcm[i * 2] / 32768;
        r[i] = pcm[i * 2 + 1] / 32768;
      }
      const src = ctx.createBufferSource();
      src.buffer = buf;
      src.connect(this.gain!);
      // After an underrun (a slow tab), restart a little ahead instead of piling up late buffers.
      if (this.nextTime < ctx.currentTime) this.nextTime = ctx.currentTime + 0.03;
      src.start(this.nextTime);
      this.nextTime += n / rate;
    }
    const quiet = status.peak === 0 && status.players.every((p) => p === SEQ_STOPPED);
    this.silentFor = quiet ? this.silentFor + n / rate : 0;
    this.set({ status });
    if (this.silentFor > IDLE_SECONDS) {
      this.stopPump();
      this.set({ running: false, current: undefined });
    } else {
      this.pump();
    }
  }

  private stopPump() {
    if (this.timer) clearInterval(this.timer);
    this.timer = undefined;
    this.pulling = false;
  }

  async playSequence(sequence: number, opts: SequenceOptions = {}): Promise<void> {
    await this.wake();
    this.send({ t: 'playSequence', sequence, opts });
    this.set({ current: `sequence:${sequence}` });
  }

  /** Plays sound `index`. With a `tag`, stopSound(tag) stops just that sound later. */
  async playSound(index: number, opts: SoundOptions = {}, tag?: number): Promise<void> {
    await this.wake();
    this.send({ t: 'playSound', index, opts, tag });
    this.set({ current: `sound:${index}` });
  }

  async noteOn(program: number, key: number, velocity = 127, channel = 0): Promise<void> {
    await this.wake();
    this.send({ t: 'noteOn', program, key, velocity, channel });
    this.set({ current: `note:${program}:${key}` });
  }

  noteOff(key: number, channel = 0): void {
    this.send({ t: 'noteOff', key, channel });
  }

  setChannelsEnabled(mask: number, enabled: boolean, player = 0): void {
    this.send({ t: 'channels', mask, enabled, player });
  }

  setOutputMode(mode: number): void {
    this.send({ t: 'outputMode', mode });
  }

  /** Stops the sound started with `tag` (if it still plays). */
  stopSound(tag: number): void {
    this.send({ t: 'stopSound', tag });
  }

  /** Stops sequence player `player` only; the sounds play on. */
  stopSequence(player = 0): void {
    this.send({ t: 'stopSequence', player });
  }

  /** Stops every sequence and sound. Notes end through their own release. */
  stop(): void {
    for (const player of [0, 1]) this.send({ t: 'stopSequence', player });
    this.send({ t: 'stopSounds' });
    this.set({ current: undefined });
  }

  // ---- offline -----------------------------------------------------------------------------------------

  /** Renders `seconds` of `what` from silence on a fresh engine. Reproducible: same input, same samples. */
  async render(what: RenderWhat, seconds: number): Promise<{ pcm: Int16Array; sampleRate: number; ms: number }> {
    const info = await this.load();
    const id = this.nextId++;
    const r = await new Promise<{ pcm: Int16Array; ms: number }>((resolve, reject) => {
      this.renders.set(id, { resolve, reject });
      this.send({ t: 'render', id, what, seconds });
    });
    return { ...r, sampleRate: info.sampleRate };
  }

  async renderWav(what: RenderWhat, seconds: number): Promise<{ wav: Uint8Array; ms: number; seconds: number }> {
    const r = await this.render(what, seconds);
    return { wav: writeWav(r.pcm, { rate: r.sampleRate, channels: 2 }), ms: r.ms, seconds };
  }
}
