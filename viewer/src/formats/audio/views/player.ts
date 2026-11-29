// WebAudio playback of decoded PCM (UI side). One sound plays at a time: starting one stops the last.
// Samples come already decoded from the worker (decode() of a snd/<k> or inst/<n> asset).

let ctx: AudioContext | undefined;
let current: { src: AudioBufferSourceNode; started: number; rate: number; onEnd?: () => void } | undefined;

export interface PlayOptions {
  /** Playback rate multiplier (the game's pitch ratio). */
  ratio?: number;
  loop?: { start: number; end: number };
  onEnd?: () => void;
}

export function stopAll() {
  if (!current) return;
  const c = current;
  current = undefined;
  try {
    c.src.stop();
  } catch {
    /* already stopped */
  }
  c.onEnd?.();
}

export function playPcm(pcm: Int16Array, rate: number, o: PlayOptions = {}) {
  stopAll();
  ctx ??= new AudioContext();
  void ctx.resume();
  const buf = ctx.createBuffer(1, Math.max(1, pcm.length), rate);
  const ch = buf.getChannelData(0);
  for (let i = 0; i < pcm.length; i++) ch[i] = pcm[i] / 32768;
  const src = ctx.createBufferSource();
  src.buffer = buf;
  src.playbackRate.value = o.ratio ?? 1;
  if (o.loop && o.loop.end > o.loop.start) {
    src.loop = true;
    src.loopStart = o.loop.start / rate;
    src.loopEnd = o.loop.end / rate;
  }
  src.connect(ctx.destination);
  const me = { src, started: ctx.currentTime, rate: (o.ratio ?? 1) * rate, onEnd: o.onEnd };
  src.onended = () => {
    if (current === me) {
      current = undefined;
      me.onEnd?.();
    }
  };
  current = me;
  src.start();
}

/** The sample position now playing (no loop wrap-around), or -1. */
export function playheadSample(): number {
  if (!current || !ctx) return -1;
  return (ctx.currentTime - current.started) * current.rate;
}
