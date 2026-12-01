// UI-side view registry: format id -> lazy view component. Formats without a view get the hex view.
// Views are lazy so three.js and friends load only when needed.

import type { ComponentType } from 'preact';
import type { Decoded } from '../core/asset.ts';
import type { AssetInfo } from '../worker/protocol.ts';
import type { Client } from './client.ts';

export interface ViewProps<T = unknown> {
  asset: AssetInfo;
  decoded: Decoded<T>;
  client: Client;
  /** Navigate to another asset. */
  open: (id: string) => void;
}

export type ViewLoader = () => Promise<{ default: ComponentType<ViewProps<any>> }>;

const levelDataView: ViewLoader = () => import('../formats/leveldata/View.tsx');

export const VIEWS: Record<string, ViewLoader> = {
  model: () => import('../formats/model/View.tsx'),
  modelasset: () => import('../formats/model/View.tsx'),
  levelmodels: () => import('../formats/model/View.tsx'),
  attachmodel: () => import('../formats/model/View.tsx'),
  swarmmodel: () => import('../formats/model/View.tsx'),
  modeldef: () => import('../formats/modeldef/View.tsx'),
  anchorset: () => import('../formats/modelasset/AnchorView.tsx'),
  texture: () => import('../formats/texture/View.tsx'),
  'particle-texture': () => import('../formats/texture/View.tsx'),
  'hud-image-ids': () => import('../formats/texture/View.tsx'),
  'audio-bankfile': () => import('../formats/audio/views/BankView.tsx'),
  'audio-bankdata': () => import('../formats/audio/views/ListView.tsx'),
  'audio-waverom': () => import('../formats/audio/views/ListView.tsx'),
  'audio-seqfile': () => import('../formats/audio/views/ListView.tsx'),
  'audio-sound': () => import('../formats/audio/views/SoundView.tsx'),
  'audio-inst': () => import('../formats/audio/views/InstrumentView.tsx'),
  // register.ts plugs the game synth (src/audio/) into the sequence view's Play button
  'audio-seq': () => import('../audio/register.ts').then(() => import('../formats/audio/views/SequenceView.tsx')),
  voice: () => import('../formats/voice/View.tsx'),
  mp3tables: () => import('../formats/voice/TablesView.tsx'),
  font: () => import('../formats/font/View.tsx'),
  fixedfont: () => import('../formats/fixedfont/View.tsx'),
  effecttextures: () => import('../formats/effecttextures/View.tsx'),
  contexttext: () => import('../formats/text/View.tsx'),
  menutext: () => import('../formats/text/View.tsx'),
  taskscript: () => import('../formats/script/View.tsx'),
  tasktable: () => import('../formats/script/TableView.tsx'),
  savedata: () => import('../formats/savedata/View.tsx'),
  spawnrecords: () => import('../formats/spawn/RecordsView.tsx'),
  spawnpaths: () => import('../formats/spawn/PathsView.tsx'),
  spawnsounds: () => import('../formats/spawn/SoundsView.tsx'),
  hudwater: () => import('../formats/hudwater/View.tsx'),
  pathgraph: () => import('../formats/pathgraph/View.tsx'),
  camshake: () => import('../formats/camshake/View.tsx'),
  romheader: () => import('../formats/rom/View.tsx'),
  pagetable: () => import('../formats/rom/View.tsx'),
  protoviews: () => import('../formats/proto/View.tsx'),
  protoinput: () => import('../formats/proto/View.tsx'),
  code: () => import('../formats/code/View.tsx'),
  ucode: () => import('../formats/code/View.tsx'),
  // 'texture': () => import('../formats/texture/View.tsx'),
  ...Object.fromEntries(
    ['levelheader', 'leveltasks', 'objectspawns', 'aimpoints', 'placement7', 'placement0', 'linkgroups', 'zones', 'spawnpoints', 'camposes', 'cylindersets', 'particleslots', 'skydata', 'quadpvs', 'quadpvscodes'].map((id) => [id, levelDataView]),
  ),
  levelscene: () => import('../formats/level/View.tsx'),
  cutscene: () => import('../formats/cutscene/View.tsx'),
  'audio-ucode': () => import('../formats/audio-ucode/View.tsx'),
  'anim-clip': () => import('../formats/anim/ClipView.tsx'),
  'anim-table': () => import('../formats/anim/TableView.tsx'),
  'vertex-morph': () => import('../formats/anim/MorphView.tsx'),
};

// Note for view authors: Preact 11 does not append "px" to numeric style values. Write `${n}px`.
