// Worker-side format registry. Order matters: the first module whose match() accepts an asset owns it.
// Add new formats above `raw`.

import type { FormatModule } from '../core/format.ts';
import { leftover, padding, raw } from './basic.ts';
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
