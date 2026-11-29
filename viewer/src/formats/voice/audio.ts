// Main-thread audio helpers for the voice view and the WAV export (src/ui/exporters.ts). Web Audio's
// decodeAudioData exists only on the main thread, so this file must not be imported by the worker.

import type { ExportFile } from '../../core/asset.ts';
import type { Client } from '../../ui/client.ts';
import type { AssetInfo } from '../../worker/protocol.ts';

/** The clean MP3 of a voice asset, from the worker exporter. */
export async function cleanMp3Of(id: string, client: Client): Promise<Uint8Array> {
  const [f] = await client.export(id, 'mp3');
  return f.data as Uint8Array;
}

/** Decodes an MP3 to PCM at `rate` Hz (the stream's own rate, so nothing is resampled). */
export async function decodeMp3(mp3: Uint8Array, rate = 22050): Promise<AudioBuffer> {
  const ctx = new OfflineAudioContext(1, 1, rate);
  // decodeAudioData detaches the buffer it is given: pass a copy.
  return ctx.decodeAudioData(mp3.slice().buffer as ArrayBuffer);
}

/** 16-bit PCM WAV of an AudioBuffer (all channels, interleaved). */
export function encodeWav(buf: AudioBuffer): Uint8Array {
  const ch = buf.numberOfChannels;
  const n = buf.length;
  const out = new Uint8Array(44 + n * ch * 2);
  const dv = new DataView(out.buffer);
  const str = (o: number, s: string) => [...s].forEach((c, i) => (out[o + i] = c.charCodeAt(0)));
  str(0, 'RIFF');
  dv.setUint32(4, 36 + n * ch * 2, true);
  str(8, 'WAVE');
  str(12, 'fmt ');
  dv.setUint32(16, 16, true);
  dv.setUint16(20, 1, true);
  dv.setUint16(22, ch, true);
  dv.setUint32(24, buf.sampleRate, true);
  dv.setUint32(28, buf.sampleRate * ch * 2, true);
  dv.setUint16(32, ch * 2, true);
  dv.setUint16(34, 16, true);
  str(36, 'data');
  dv.setUint32(40, n * ch * 2, true);
  const data = [...Array(ch)].map((_, c) => buf.getChannelData(c));
  let o = 44;
  for (let i = 0; i < n; i++) {
    for (let c = 0; c < ch; c++) {
      const s = Math.max(-1, Math.min(1, data[c][i]));
      dv.setInt16(o, s < 0 ? s * 0x8000 : s * 0x7fff, true);
      o += 2;
    }
  }
  return out;
}

export async function exportWav(a: AssetInfo, client: Client): Promise<ExportFile[]> {
  const buf = await decodeMp3(await cleanMp3Of(a.id, client));
  return [{ name: `${a.id.replace(/[^A-Za-z0-9._-]+/g, '_')}.wav`, mime: 'audio/wav', data: encodeWav(buf) }];
}
