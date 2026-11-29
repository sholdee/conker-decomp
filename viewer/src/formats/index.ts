// Worker-side format registry. Order matters: the first module whose match() accepts an asset owns it.
// Add new formats above `raw`.

import type { FormatModule } from '../core/format.ts';
import { leftover, padding, raw } from './basic.ts';
import { TEXTURE_FORMATS } from './texture/index.ts';

export const FORMATS: FormatModule[] = [padding, leftover, ...TEXTURE_FORMATS, raw];
