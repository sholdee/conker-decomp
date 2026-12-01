// Worker-side format registry. Order matters: the first module whose match() accepts an asset owns it.
// Add new formats above `raw`.

import type { FormatModule } from '../core/format.ts';
import { ANIM_FORMATS } from './anim/index.ts';
import { AUDIO_FORMATS } from './audio/index.ts';
import { audioUcode } from './audio-ucode/index.ts';
import { leftover, padding, raw } from './basic.ts';
import { code, ucode } from './code/index.ts';
import { cutscene } from './cutscene/index.ts';
import { effecttextures } from './effecttextures/index.ts';
import { camshake } from './camshake/index.ts';
import { fixedfont } from './fixedfont/index.ts';
import { font } from './font/index.ts';
import { hudwater } from './hudwater/index.ts';
import { LEVELDATA_FORMATS } from './leveldata/index.ts';
import { levelScene, withLevelScenes } from './level/index.ts';
import { model } from './model/index.ts';
import { anchorset, attachmodel, levelmodels, modelasset, swarmmodel } from './modelasset/index.ts';
import { modeldef } from './modeldef/index.ts';
import { pathgraph } from './pathgraph/index.ts';
import { partsets } from './partsets/index.ts';
import { PROTO_FORMATS } from './proto/index.ts';
import { pagetable, romheader } from './rom/index.ts';
import { savedata } from './savedata/index.ts';
import { taskScript, taskTable } from './script/index.ts';
import { spawnPaths, spawnRecords, spawnSounds } from './spawn/index.ts';
import { contexttext, menutext } from './text/index.ts';
import { TEXTURE_FORMATS } from './texture/index.ts';
import { mp3tables, voice } from './voice/index.ts';

export const FORMATS: FormatModule[] = [
  padding,
  leftover,
  // models (banks 01, 03, 04, 09, 11)
  model,
  modeldef,
  levelmodels,
  anchorset,
  swarmmodel,
  modelasset,
  attachmodel,
  // animation (banks 02, 0A, 0F, 13)
  ...ANIM_FORMATS,
  // level data (banks 05, 0B, 0C, 0D, 15); the level headers derive the level scenes (lvl/<level>)
  ...LEVELDATA_FORMATS.map(withLevelScenes),
  levelScene as FormatModule,
  // cutscenes (bank 06)
  cutscene as FormatModule,
  // textures (texture pool, banks 00, 1D)
  ...TEXTURE_FORMATS,
  // audio bank and sequences (bank 17 entries 0-3), voice (bank 16, bank 17 entries 4-6)
  ...AUDIO_FORMATS,
  voice,
  mp3tables,
  // fonts and text (font region, game .data font, banks 1A, 1C)
  font as FormatModule,
  fixedfont as FormatModule,
  partsets as FormatModule,
  effecttextures as FormatModule,
  contexttext as FormatModule,
  menutext as FormatModule,
  // scripts and the small data banks (07, 08, 0E, 10, 12, 14, 18, 19, 1B)
  taskScript as FormatModule,
  taskTable as FormatModule,
  savedata as FormatModule,
  spawnRecords as FormatModule,
  spawnPaths as FormatModule,
  spawnSounds as FormatModule,
  hudwater as FormatModule,
  pathgraph as FormatModule,
  camshake as FormatModule,
  // the prototype-only banks (before00, after17)
  ...PROTO_FORMATS,
  // the audio microcode regions (rspboot, text, data); the game synth runs it (src/audio/)
  audioUcode as FormatModule,
  // code and RSP microcode disassembly (fixed/init, game/code, game/data, debugger, ucode)
  code as FormatModule,
  ucode as FormatModule,
  // the cartridge header (fixed/header) and the game code page table (game/header)
  romheader as FormatModule,
  pagetable as FormatModule,
  raw,
];
