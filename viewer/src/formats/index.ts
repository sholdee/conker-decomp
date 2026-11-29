// Worker-side format registry. Order matters: the first module whose match() accepts an asset owns it.
// Add new formats above `raw`.

import type { FormatModule } from '../core/format.ts';
import { ANIM_FORMATS } from './anim/index.ts';
import { leftover, padding, raw } from './basic.ts';

export const FORMATS: FormatModule[] = [padding, leftover, ...ANIM_FORMATS, raw];
