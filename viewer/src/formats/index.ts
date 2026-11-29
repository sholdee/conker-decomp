// Worker-side format registry. Order matters: the first module whose match() accepts an asset owns it.
// Add new formats above `raw`.

import type { FormatModule } from '../core/format.ts';
import { AUDIO_FORMATS } from './audio/index.ts';
import { leftover, padding, raw } from './basic.ts';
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
