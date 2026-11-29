// Worker-side format registry. Order matters: the first module whose match() accepts an asset owns it.
// Add new formats above `raw`.

import type { FormatModule } from '../core/format.ts';
import { AUDIO_FORMATS } from './audio/index.ts';
import { leftover, padding, raw } from './basic.ts';

export const FORMATS: FormatModule[] = [padding, leftover, ...AUDIO_FORMATS, raw];
