// Worker-side format registry. Order matters: the first module whose match() accepts an asset owns it.
// Add new formats above `raw`.

import type { FormatModule } from '../core/format.ts';
import { leftover, padding, raw } from './basic.ts';
import { mp3tables, voice } from './voice/index.ts';

export const FORMATS: FormatModule[] = [padding, leftover, voice, mp3tables, raw];
