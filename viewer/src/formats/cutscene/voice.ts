// How the cutscene timeline plays one voice clip (bank 0x16 MP3 streams): the voice format's clean MP3
// (frames only), decoded by the browser (decodeAudioData) at the stream's own rate. The playback stage
// schedules its clips itself (audio.ts).

import type { Client } from '../../ui/client.ts';

export interface VoicePlayer {
  readonly available: boolean;
  /** Starts the clip `assetId` `offsetSeconds` into the stream; resolves false when it cannot. */
  play(client: Client, assetId: string, offsetSeconds: number): Promise<boolean>;
  stop(): void;
}

let ctx: AudioContext | undefined;
let current: AudioBufferSourceNode | undefined;

export const voicePlayer: VoicePlayer = {
  available: typeof AudioContext !== 'undefined',
  async play(client, assetId, offsetSeconds) {
    try {
      const { cleanMp3Of, decodeMp3 } = await import('../voice/audio.ts');
      const d = (await client.decode(assetId)).value as { sampleRate?: number };
      const buf = await decodeMp3(await cleanMp3Of(assetId, client), d.sampleRate || 22050);
      this.stop();
      ctx ??= new AudioContext();
      if (ctx.state === 'suspended') await ctx.resume();
      const src = ctx.createBufferSource();
      src.buffer = buf;
      src.connect(ctx.destination);
      src.start(0, Math.max(0, offsetSeconds));
      current = src;
      return true;
    } catch {
      return false;
    }
  },
  stop() {
    try {
      current?.stop();
    } catch {
      // not started
    }
    current = undefined;
  },
};
