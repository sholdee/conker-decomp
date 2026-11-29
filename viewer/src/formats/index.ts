// Worker-side format registry. Order matters: the first module whose match() accepts an asset owns it.
// Add new formats above `raw`.

import type { FormatModule } from '../core/format.ts';
import { AUDIO_FORMATS } from './audio/index.ts';
import { leftover, padding, raw } from './basic.ts';
<<<<<<< HEAD
<<<<<<< HEAD
import { model } from './model/index.ts';
import { anchorset, attachmodel, levelmodels, modelasset, swarmmodel } from './modelasset/index.ts';
import { modeldef } from './modeldef/index.ts';
import { TEXTURE_FORMATS } from './texture/index.ts';
import { mp3tables, voice } from './voice/index.ts';

export const FORMATS: FormatModule[] = [padding, leftover, model, modeldef, levelmodels, anchorset, swarmmodel, modelasset, attachmodel, ...TEXTURE_FORMATS, ...AUDIO_FORMATS, voice, mp3tables, raw];
=======
import { fixedfont } from './fixedfont/index.ts';
import { font } from './font/index.ts';
import { contexttext, menutext } from './text/index.ts';

export const FORMATS: FormatModule[] = [
  padding,
  leftover,
  font as FormatModule,
  fixedfont as FormatModule,
  contexttext as FormatModule,
  menutext as FormatModule,
  raw,
];
>>>>>>> explorer-text
=======
import { camshake } from './camshake/index.ts';
import { hudwater } from './hudwater/index.ts';
import { pathgraph } from './pathgraph/index.ts';
import { savedata } from './savedata/index.ts';
import { taskScript, taskTable } from './script/index.ts';
import { spawnPaths, spawnRecords, spawnSounds } from './spawn/index.ts';

export const FORMATS: FormatModule[] = [
  padding,
  leftover,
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
  raw,
];
>>>>>>> explorer-scripts
