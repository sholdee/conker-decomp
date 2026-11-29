// How the cutscene view plays a voice clip (bank 0x16 MP3 streams).
// TEMPORARY stand-in: the voice worker owns MP3 decoding and playback; the merge replaces
// `voicePlayer` with an implementation that decodes `t/22/<id>` and plays it from an offset.

import type { Client } from '../../ui/client.ts';

export interface VoicePlayer {
  /** False until a real player is wired in. */
  readonly available: boolean;
  /** Starts the clip `assetId` `offsetSeconds` into the stream; resolves false when it cannot. */
  play(client: Client, assetId: string, offsetSeconds: number): Promise<boolean>;
  stop(): void;
}

/** TEMPORARY: no playback yet. */
export const voicePlayer: VoicePlayer = {
  available: false,
  play: async () => false,
  stop: () => {},
};
