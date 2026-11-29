// UI-side exporters: exports that need a main-thread browser API the worker does not have (for
// example AudioContext.decodeAudioData, which turns an MP3 into PCM for a WAV). The Inspector shows
// them next to the worker exporters of the asset's format. Keep the heavy code in the format's own
// module and load it lazily from `run`, as VIEWS does.
//
// Register by format id. `run` gets the asset and the worker client (so it can call the format's
// worker exporters or fetch bytes first) and returns files like a worker exporter does.

import type { ExportFile } from '../core/asset.ts';
import type { AssetInfo } from '../worker/protocol.ts';
import type { Client } from './client.ts';

export interface UiExporter {
  id: string;
  label: string;
  run(asset: AssetInfo, client: Client): Promise<ExportFile[]>;
}

export const UI_EXPORTERS: Record<string, UiExporter[]> = {
  voice: [
    {
      id: 'wav',
      label: 'WAV',
      run: (a, c) => import('../formats/voice/audio.ts').then((m) => m.exportWav(a, c)),
    },
  ],
};
