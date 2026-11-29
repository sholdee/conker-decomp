// Worker-side format registry. Order matters: the first module whose match() accepts an asset owns it.
// Add new formats above `raw`.

import type { FormatModule } from '../core/format.ts';
import { leftover, padding, raw } from './basic.ts';
import { cutscene, cutscenePart } from './cutscene/index.ts';

export const FORMATS: FormatModule[] = [padding, leftover, cutscene as FormatModule, cutscenePart as FormatModule, raw];
