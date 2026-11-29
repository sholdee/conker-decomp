// UI-side exporters: exports that need browser APIs the worker does not have (a canvas for PNG
// encoding, WebAudio, ...). Worker-side exporters (FormatModule.exporters) stay the default; use this
// registry only when the export cannot run in a worker.
//
// Keyed by format id. Each entry is loaded lazily, so heavy libraries (three's GLTFExporter, ...)
// load only when the user asks for the export. The inspector lists these next to the worker exporters.

import type { Decoded, ExportFile } from '../core/asset.ts';
import type { AssetInfo } from '../worker/protocol.ts';
import type { Client } from './client.ts';
import { safeName } from './download.ts';

export interface UiExporter<T = unknown> {
  id: string;
  label: string;
  /** Builds the files to save. `decoded` is the asset's decoded value, as the view gets it. */
  run(asset: AssetInfo, decoded: Decoded<T>, client: Client): Promise<ExportFile[]>;
}

const glb: UiExporter = {
  id: 'glb',
  label: 'glTF (.glb)',
  async run(asset, decoded) {
    const { glbFile } = await import('../render/gltf.ts');
    return glbFile(decoded.value as Parameters<typeof glbFile>[0], safeName(asset.name ?? asset.id));
  },
};

// The character models (format 'model') export in the worker: see src/formats/model/index.ts.
export const UI_EXPORTERS: Record<string, UiExporter[]> = {
  // The assembled level: meshes, placed objects and characters as nodes with their transforms, markers as empties.
  levelscene: [
    {
      id: 'level-glb',
      label: 'Assembled level (.glb)',
      async run(asset, decoded, client) {
        const { levelGlb } = await import('../formats/level/glb.ts');
        return levelGlb(decoded.value as Parameters<typeof levelGlb>[0], client, safeName(asset.name ?? asset.id));
      },
    },
  ],
  modelasset: [glb],
  levelmodels: [glb],
  attachmodel: [glb],
  swarmmodel: [glb],
  voice: [
    {
      id: 'wav',
      label: 'WAV',
      // decodeAudioData exists only on the main thread.
      run: (a, _d, c) => import('../formats/voice/audio.ts').then((m) => m.exportWav(a, c)),
    },
  ],
};
