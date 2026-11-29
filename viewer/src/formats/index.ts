// Worker-side format registry. Order matters: the first module whose match() accepts an asset owns it.
// Add new formats above `raw`.

import type { FormatModule } from '../core/format.ts';
import { leftover, padding, raw } from './basic.ts';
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
