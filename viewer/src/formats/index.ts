// Worker-side format registry. Order matters: the first module whose match() accepts an asset owns it.
// Add new formats above `raw`.

import type { FormatModule } from '../core/format.ts';
import { leftover, padding, raw } from './basic.ts';
import { code, ucode } from './code/index.ts';

export const FORMATS: FormatModule[] = [padding, leftover, code as FormatModule, ucode as FormatModule, raw];
