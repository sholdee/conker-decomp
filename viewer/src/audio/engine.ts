// The game-accurate audio engine: the game's own synthesizer and sequence player (compiled from the
// decomp's C to WebAssembly) building audio command lists, and Rare's audio microcode from the ROM running
// them on an RSP interpreter. See docs/formats/audio-engine.md.
//
// This file is the only caller of the module's exports (viewer/wasm/audio/engine.c). It has no DOM and no
// worker dependency: it runs in Node (tests, offline rendering), in a Web Worker (engine.worker.ts) or in
// an AudioWorklet alike.

import type { AudioPack } from './locate.ts';

/** N_ALCSPlayer.state (libaudio.h: AL_STOPPED, AL_PLAYING, AL_STOPPING; 3 is Rare's paused state). */
export const SEQ_STOPPED = 0;
export const SEQ_PLAYING = 1;
export const SEQ_STOPPING = 2;
export const SEQ_PAUSED = 3;

/** audio_setOutputMode (init/Audio/OutputMode/outputmode.c), as the options menu calls it (frontend.c). */
export const OUTPUT_MONO = 1;
export const OUTPUT_STEREO = 2;
export const OUTPUT_HEADPHONES = 3;
export const OUTPUT_SURROUND = 4;

const VI_NTSC_CLOCK = 48681812;
const VI_PAL_CLOCK = 49656530;
const RDRAM_BASE = 0x80000000;

/** The sequence player the note API uses; sequences play on players 0 and 1 by default. */
export const NOTE_PLAYER = 2;

export interface Exports {
  memory: WebAssembly.Memory;
  ae_ucodeText(): number;
  ae_ucodeData(): number;
  ae_init(viClock: number, fieldsPerKilosecond: number): number;
  ae_frame(): number;
  ae_pcm(): number;
  ae_seqCount(): number;
  ae_seqLength(seq: number): number;
  ae_seqState(player: number): number;
  ae_seqStop(player: number): void;
  ae_seqLoad(player: number, seq: number): number;
  ae_seqPlay(player: number): void;
  ae_seqPause(player: number): void;
  ae_seqSetVolume(player: number, volume: number): void;
  ae_seqSetChannelsEnabled(player: number, mask: number, enable: number): void;
  ae_seqSetChannelsFade(player: number, mask: number, volume: number): void;
  ae_seqFadeChannels(player: number, mask: number, volume: number, time: number): void;
  ae_seqChannelsInUse(player: number): number;
  ae_notePlayerStart(player: number): void;
  ae_midi(player: number, status: number, byte1: number, byte2: number): void;
  ae_soundPlay(id: number, volume: number, pan: number, pitch: number, fxMix: number, bus: number): number;
  ae_soundState(handle: number): number;
  ae_soundStop(handle: number): void;
  ae_soundStopAll(): void;
  ae_soundCount(): number;
  ae_instrumentCount(): number;
  ae_setOutputMode(mode: number): void;
  ae_setBusReverbMode(bus: number, mode: number): void;
  ae_selfCheck(): number;
  ae_forceAiLen(samples: number): void;
  ae_stat(which: number): number;
  ae_scratch(): number;
  ae_captureCommands(on: number): void;
  ae_swap(kind: number, p: number, size: number): void;
  rsp_state(): number;
  rsp_reset(): void;
  rsp_setPc(pc: number): void;
  rsp_run(max: number): number;
  rsp_status(): number;
  rsp_ioWrite(reg: number, data: number): void;
  rsp_ioRead(reg: number): number;
  rsp_offset(which: number): number;
}

const TRAPS: Record<number, string> = {
  1: 'the game hit a debug trap (gDebugStatusCode in arg)',
  2: 'osRecvMesg would block: the queue is empty',
  3: 'osSendMesg would block: the queue is full',
  4: 'heap corruption',
  5: 'a ROM structure does not fit its typed description',
  6: 'the audio task did not finish on the RSP',
  7: 'a call this build does not model',
};

export class EngineTrap extends Error {
  code: number;
  arg: number;
  constructor(code: number, arg: number) {
    super(`audio engine: ${TRAPS[code] ?? 'trap'} (code ${code}, arg 0x${(arg >>> 0).toString(16)})`);
    this.code = code;
    this.arg = arg >>> 0;
  }
}

/** The raw module: memory and exports, with no ROM. The RSP unit tests use it directly. */
export interface EngineModule {
  x: Exports;
  /** The whole linear memory. Index it with a C pointer (`ptr >>> 0`): pointers are KSEG0 addresses. */
  mem: Uint8Array;
}

/**
 * Instantiates the module. Its linear memory is 2 GB + 8 MB of address space (the RDRAM is linked at its
 * console address 0x80000000); only the pages it touches, a few megabytes, are ever committed.
 */
export async function instantiateEngine(
  wasm: BufferSource | WebAssembly.Module,
  host: Partial<Record<'rom_read' | 'rom_find' | 'rom_size' | 'rom_load', (...a: number[]) => number | void>> = {},
): Promise<EngineModule> {
  const none = () => {
    throw new Error('audio engine: no ROM bound');
  };
  const env = {
    rom_read: host.rom_read ?? none,
    rom_find: host.rom_find ?? none,
    rom_size: host.rom_size ?? none,
    rom_load: host.rom_load ?? none,
    trap: (code: number, arg: number) => {
      throw new EngineTrap(code, arg);
    },
  };
  let instance: WebAssembly.Instance;
  try {
    const module = wasm instanceof WebAssembly.Module ? wasm : await WebAssembly.compile(wasm);
    instance = await WebAssembly.instantiate(module, { env });
  } catch (e) {
    if (e instanceof RangeError) {
      throw new Error('audio engine: this browser cannot reserve the 2 GB address space the module needs', { cause: e });
    }
    throw e;
  }
  const x = instance.exports as unknown as Exports;
  return { x, mem: new Uint8Array(x.memory.buffer) };
}

export interface SequenceOptions {
  /** Sequence player 0-2. Default 0. */
  player?: number;
  /** n_alCSPSetVol volume, 0-0x7FFF. Default: the sequence's gMusicInfo volume when known, else 0x7FFF. */
  volume?: number;
  /** MIDI channels (bit n: channel n) that start muted: the tune manager's tuneOffChannels. Default 0. */
  mutedChannels?: number;
}

export interface SoundOptions {
  /** 0-0x7FFF. Default 0x7FFF. */
  volume?: number;
  /** 0 (left) - 127 (right). Default 64. */
  pan?: number;
  /** Pitch ratio. Default 1. */
  pitch?: number;
  /** Reverb send, 0-127. Default 0. */
  fxMix?: number;
  /** Aux bus 0 or 1. Default 0. */
  bus?: number;
}

export interface EngineStats {
  /** RSP instructions of the last audio task. */
  rspInstructions: number;
  /** Audio commands in the last task's list. */
  commands: number;
  /** Bytes in use of the game heap arena and of the audio heap. */
  gameHeap: number;
  audioHeap: number;
  /** Instrument and sound blobs currently loaded from the ROM. */
  loadedBanks: number;
  /** Audio thread steps since the start. */
  frames: number;
  /** Buffers the AI model had no room for (0 when the frame-length control works). */
  dropped: number;
}

interface Pending {
  sequence: number;
  volume: number;
  /** Channels to switch off right after the start (audio_playSequence itself enables all 16). */
  mutedChannels: number;
  stopSent: boolean;
}

export class AudioEngine {
  /** Output sample rate: what osAiSetFrequency(22020) returns (22018 Hz NTSC, 22020 Hz PAL). */
  readonly sampleRate: number;
  readonly sequenceCount: number;
  readonly soundCount: number;
  readonly instrumentCount: number;
  /** Requests of the sequence data to start an MP3 track (mp3_startTrack), newest last. */
  readonly mp3Requests: { id: number; volume: number; pan: number; frame: number }[] = [];

  private x: Exports;
  private mem: Uint8Array;
  private pcm: Int16Array;
  private pack: AudioPack;
  private pending = new Map<number, Pending>();
  private noteReady = false;
  private notePrograms = new Map<number, number>();
  private mp3Seen = 0;

  private constructor(m: EngineModule, pack: AudioPack, sampleRate: number) {
    this.x = m.x;
    this.mem = m.mem;
    this.pack = pack;
    this.sampleRate = sampleRate;
    const p = this.x.ae_pcm() >>> 0;
    this.pcm = new Int16Array(this.x.memory.buffer, p, 2 * 1024);
    this.sequenceCount = this.x.ae_seqCount();
    this.soundCount = this.x.ae_soundCount();
    this.instrumentCount = this.x.ae_instrumentCount();
  }

  /** Builds an engine for one ROM. `outputMode` defaults to stereo. */
  static async create(wasm: BufferSource | WebAssembly.Module, pack: AudioPack, outputMode = OUTPUT_STEREO): Promise<AudioEngine> {
    const { files, bank } = pack.layout;
    let mem: Uint8Array | undefined;
    const check = (b: number) => {
      // The C asks for bank 0x17 (audio_init); the host maps it to the version's audio bank.
      if (b !== 0x17) throw new Error(`audio engine: unexpected ROM bank ${b}`);
    };
    const m = await instantiateEngine(wasm, {
      rom_read(addr, dst, len) {
        const out = mem!.subarray(dst >>> 0, (dst >>> 0) + len);
        out.fill(0);
        addr >>>= 0;
        for (const s of pack.slices) {
          const from = Math.max(addr, s.start);
          const to = Math.min(addr + len, s.start + s.bytes.length);
          if (from < to) out.set(s.bytes.subarray(from - s.start, to - s.start), from - addr);
        }
      },
      rom_find(b, index) {
        check(b);
        return files[index].start;
      },
      rom_size(b, index) {
        check(b);
        return index === 0 ? pack.bankFile.length : files[index].size;
      },
      rom_load(b, index, dst, max) {
        check(b);
        if (index !== 0 || max < pack.bankFile.length) throw new Error('audio engine: unexpected rom_loadPathInto');
        mem!.set(pack.bankFile, dst >>> 0);
        return pack.bankFile.length;
      },
    });
    mem = m.mem;
    void bank;
    mem.set(pack.ucodeText, m.x.ae_ucodeText() >>> 0);
    mem.set(pack.ucodeData, m.x.ae_ucodeData() >>> 0);
    const rate = m.x.ae_init(pack.pal ? VI_PAL_CLOCK : VI_NTSC_CLOCK, pack.pal ? 50000 : 59940);
    const e = new AudioEngine(m, pack, rate);
    e.x.ae_setOutputMode(outputMode);
    return e;
  }

  // ---- rendering -----------------------------------------------------------------------------------

  /**
   * Runs one step of the game's audio thread and returns the samples that went to the AI in it:
   * interleaved stereo, 736 or 552 pairs (none in the first two steps). The array is a copy.
   */
  frame(): Int16Array {
    this.advancePending();
    const n = this.x.ae_frame();
    const count = this.x.ae_stat(8);
    while (this.mp3Seen < count) {
      const p = ((this.x.ae_stat(9) >>> 0) + (this.mp3Seen++ & 15) * 16) >>> 0;
      const w = new Int32Array(this.x.memory.buffer, p, 4);
      this.mp3Requests.push({ id: w[0], volume: w[1], pan: w[2], frame: w[3] });
    }
    return this.pcm.slice(0, n * 2);
  }

  /** Renders `seconds` of audio offline: interleaved stereo at `sampleRate`. */
  render(seconds: number): Int16Array {
    const want = Math.round(seconds * this.sampleRate) * 2;
    const out = new Int16Array(want);
    let have = 0;
    while (have < want) {
      const f = this.frame();
      const n = Math.min(f.length, want - have);
      out.set(n === f.length ? f : f.subarray(0, n), have);
      have += n;
    }
    return out;
  }

  // ---- sequences -----------------------------------------------------------------------------------

  /**
   * Plays a sequence the way the tune manager does: stop the player, and once it has stopped,
   * audio_playSequence, set the volume, audio_playSeqIfStopped, then switch off the muted channels. The
   * stop takes a few frames, so the switch happens inside later frame() calls.
   * src: init/Audio/Tune/tune.c:music_updateChannel
   */
  playSequence(sequence: number, opts: SequenceOptions = {}): void {
    if (!(sequence >= 0 && sequence < this.sequenceCount)) throw new RangeError(`no sequence ${sequence}`);
    const volume = opts.volume ?? this.pack.musicVolumes?.[sequence] ?? 0x7fff;
    this.pending.set(opts.player ?? 0, { sequence, volume, mutedChannels: (opts.mutedChannels ?? 0) & 0xffff, stopSent: false });
  }

  stopSequence(player = 0): void {
    this.pending.delete(player);
    this.x.ae_seqStop(player);
  }

  /** SEQ_STOPPED, SEQ_PLAYING, SEQ_STOPPING or SEQ_PAUSED. A pending playSequence counts as playing. */
  sequenceState(player = 0): number {
    return this.pending.has(player) ? SEQ_PLAYING : this.x.ae_seqState(player);
  }

  setSequenceVolume(volume: number, player = 0): void {
    this.x.ae_seqSetVolume(player, volume);
  }

  /**
   * Mutes or unmutes the MIDI channels in `mask` (audio_setChannelsEnabled). While a playSequence on this
   * player has not started yet, the change goes into its start mask: audio_playSequence enables every
   * channel (init/Audio/SeqChannel/seqchannel.c:audio_enableAllCspChannels), so an event sent to the
   * player now would be undone by the start.
   */
  setChannelsEnabled(mask: number, enabled: boolean, player = 0): void {
    const p = this.pending.get(player);
    if (p) {
      p.mutedChannels = (enabled ? p.mutedChannels & ~mask : p.mutedChannels | mask) & 0xffff;
      return;
    }
    this.x.ae_seqSetChannelsEnabled(player, mask, enabled ? 1 : 0);
  }

  /** Bit n set: MIDI channel n of the player holds an instrument. */
  channelsInUse(player = 0): number {
    return this.x.ae_seqChannelsInUse(player);
  }

  /** Length in bytes of a sequence's data, from the sequence table (0: an empty slot). */
  sequenceLength(sequence: number): number {
    return this.x.ae_seqLength(sequence);
  }

  private advancePending(): void {
    for (const [player, p] of this.pending) {
      if (this.x.ae_seqState(player) !== SEQ_STOPPED) {
        if (!p.stopSent) this.x.ae_seqStop(player);
        p.stopSent = true;
        continue;
      }
      this.pending.delete(player);
      if (this.x.ae_seqLoad(player, p.sequence) !== 0) throw new Error(`audio engine: no memory for sequence ${p.sequence}`);
      this.x.ae_seqSetVolume(player, p.volume);
      this.x.ae_seqPlay(player);
      // As tune.c does with MusicTrack.tuneOffChannels: after the play call, before the next audio frame.
      if (p.mutedChannels) this.x.ae_seqSetChannelsEnabled(player, p.mutedChannels, 0);
    }
  }

  // ---- sounds and notes ------------------------------------------------------------------------------

  /**
   * Plays sound `index` (0-based) of the sound bank's instrument 0 with audio_playSound. Returns a handle
   * for stopSound and soundPlaying, or -1 when the sound player has no free state.
   */
  playSound(index: number, o: SoundOptions = {}): number {
    if (!(index >= 0 && index < this.soundCount)) throw new RangeError(`no sound ${index}`);
    return this.x.ae_soundPlay(index + 1, o.volume ?? 0x7fff, o.pan ?? 64, o.pitch ?? 1, o.fxMix ?? 0, o.bus ?? 0);
  }

  stopSound(handle: number): void {
    if (handle >= 0) this.x.ae_soundStop(handle);
  }

  soundPlaying(handle: number): boolean {
    return handle >= 0 && this.x.ae_soundState(handle) !== 0;
  }

  stopAllSounds(): void {
    this.x.ae_soundStopAll();
  }

  /**
   * Starts a note of bank instrument `program` (1 to instrumentCount - 1; 0 is the sound-effect
   * instrument) on sequence player NOTE_PLAYER. The game loads the instrument from the ROM on demand and
   * holds the note until it is there.
   */
  noteOn(program: number, key: number, velocity = 127, channel = 0): void {
    if (!(program >= 0 && program < this.instrumentCount)) throw new RangeError(`no instrument ${program}`);
    if (!this.noteReady) {
      this.x.ae_notePlayerStart(NOTE_PLAYER);
      this.noteReady = true;
    }
    if (this.notePrograms.get(channel) !== program) {
      this.x.ae_midi(NOTE_PLAYER, 0xc0 | channel, program, 0);
      this.notePrograms.set(channel, program);
    }
    this.x.ae_midi(NOTE_PLAYER, 0x90 | channel, key, velocity);
  }

  noteOff(key: number, channel = 0): void {
    if (this.noteReady) this.x.ae_midi(NOTE_PLAYER, 0x80 | channel, key, 0);
  }

  // ---- settings and inspection -----------------------------------------------------------------------

  setOutputMode(mode: number): void {
    this.x.ae_setOutputMode(mode);
  }

  /**
   * How aux bus 0 or 1 runs its reverb (audio_setBusReverbMode, modes 1-5). audio_init sets both to 2; the
   * game sets bus 1 for each level (game/Audio/LevelMusic/levelmusic.c).
   */
  setBusReverbMode(bus: number, mode: number): void {
    this.x.ae_setBusReverbMode(bus, mode);
  }

  /**
   * Test hook: the next frame() reads `samples` from AI_LEN_REG instead of the AI model's value, so a
   * recorded console run can be replayed with the same frame lengths (scripts/acmd-console.ts).
   */
  forceAiLen(samples: number): void {
    this.x.ae_forceAiLen(samples);
  }

  /** Physical address and length of the audio heap (gAudioHeap), to compare addresses in command lists. */
  audioHeap(): { base: number; length: number } {
    return { base: (this.x.ae_stat(13) >>> 0) - RDRAM_BASE, length: this.x.ae_stat(14) >>> 0 };
  }

  stats(): EngineStats {
    const s = (i: number) => this.x.ae_stat(i) >>> 0;
    return { rspInstructions: s(0), commands: s(1), gameHeap: s(2), audioHeap: s(3), dropped: s(4), loadedBanks: s(5), frames: s(6) };
  }

  /** Makes the engine keep a copy of each task's command list for lastCommands(). */
  captureCommands(on: boolean): void {
    this.x.ae_captureCommands(on ? 1 : 0);
  }

  /** The last task's Acmd list as [w0, w1, w0, w1, ...] (needs captureCommands(true)). */
  lastCommands(): Uint32Array {
    const p = this.x.ae_scratch() >>> 0;
    return new Uint32Array(this.x.memory.buffer, p, (this.x.ae_stat(10) >>> 0) / 4).slice();
  }

  /** 8 MB of RDRAM as the RSP sees it, for tests. */
  rdram(): Uint8Array {
    return this.mem.subarray(RDRAM_BASE, RDRAM_BASE + 0x800000);
  }

  /** Low-level access for tests. */
  get raw(): EngineModule {
    return { x: this.x, mem: this.mem };
  }
}
