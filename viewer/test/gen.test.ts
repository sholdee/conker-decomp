import { existsSync, readFileSync } from 'node:fs';
import { resolve } from 'node:path';
import { describe, expect, it } from 'vitest';
import { generate, locateDef, MAP_FILES, readFromDisk, type SourceReader } from '../scripts/gen.ts';

// scripts/gen.ts reads the decomp's C through scripts/versioncond.ts. These feed it altered C (the files on disk with
// one change) and check that every path that copies C stops on a version conditional instead of reading one text for
// every version. The committed src/gen itself is checked by `node scripts/gen.ts --check` (.github/workflows/viewer.yml).

const mapPath = process.env.CONKER_MAP ?? resolve(import.meta.dirname, '../../conker/build/conker.us.map');
const map = existsSync(mapPath) ? readFileSync(mapPath, 'utf8') : undefined;

/** The files on disk, with `edit` applied to `file`. */
const altered = (file: string, edit: (src: string) => string): SourceReader => (f) => {
  const src = readFromDisk(f);
  if (f !== file) return src;
  const t = edit(src);
  if (t === src) throw new Error(`the edit does not change ${file}`);
  return t;
};
const EU_ONLY = '#if VERSION == VERSION_EU\nint gEuOnly;\n#endif\n';
const append = (text: string) => (src: string) => `${src}\n${text}`;
const escape = (s: string) => s.replace(/[.*+?^${}()|[\]\\]/g, '\\$&');

/**
 * The definition that `re` matches, defined twice: `#if VERSION == VERSION_EU`, the definition changed by `eu`,
 * `#else`, the definition, `#endif`.
 */
const wrapEu = (re: RegExp, eu: (def: string) => string) => (src: string) => {
  const m = re.exec(src);
  if (!m) throw new Error(`${re} not found`);
  return `${src.slice(0, m.index)}#if VERSION == VERSION_EU\n${eu(m[0])}\n#else\n${m[0]}\n#endif${src.slice(m.index + m[0].length)}`;
};

describe('scripts/gen.ts', () => {
  it('reads CRLF sources as LF ones', () => {
    const crlf: SourceReader = (f) => readFromDisk(f).replace(/\r?\n/g, '\r\n');
    expect(generate({ read: crlf, map })).toEqual(generate({ map }));
  });

  it('refuses a stray carriage return', () => {
    const fog = locateDef('gFogPresets');
    expect(() => generate({ read: altered(fog, (s) => s.replace('\n', '\r;\n')) })).toThrow(new RegExp(`${escape(fog)}:1: a carriage return`));
  });

  // [a symbol that the file defines, what reads the file, an edit inside the text that it copies]
  const PATHS: [string, string, (src: string) => string][] = [
    ['gFogPresets', 'levelscene.ts (gFogPresets)', append(EU_ONLY)],
    ['gObjectBehaviors', 'levelscene.ts (gObjectBehaviors)', append(EU_ONLY)],
    // only the two tables are read (player_getBaseCharacterType's row count differs in debug)
    [
      'gCharacterTypeGroups',
      'levelscene.ts (gCharacterTypeGroups)',
      (s) => s.replace(/(gCharacterTypeGroupLengths\[\d+\] = \{)/, '$1\n#if VERSION == VERSION_EU\n    1,\n#endif\n'),
    ],
    ['gSubModelLists', 'levelscene.ts (gSubModelLists)', append(EU_ONLY)],
    ['gLightFlickerPeaks', 'lighttables.ts', append(EU_ONLY)],
    ['gLightCallbacks', 'lighttables.ts (the callbacks)', append(EU_ONLY)],
    ['gLabModelPositions', 'lighttables.ts (LAB_LIGHTS)', append(EU_ONLY)],
    ['gLampPositions', 'lighttables.ts (the lamps)', append(EU_ONLY)],
    ['particle_initLightSwingOnObject', 'lighttables.ts (the swing)', append(EU_ONLY)],
    ['gRaySpinnerDirections', 'lighttables.ts (the ray spinner)', append(EU_ONLY)],
    // only effect_placeSwayLight's body is read (the file's SwayObject layout differs in debug)
    [
      'effect_placeSwayLight',
      'lighttables.ts (the sway light)',
      (s) => s.replace(/(s32 effect_placeSwayLight\([^)]*\) \{\n[\s\S]*?\n)(    math_mtxRotateRPYF)/, `$1${EU_ONLY}$2`),
    ],
    ['gDaylightOnAmbient', 'lighttables.ts (the daylight)', append(EU_ONLY)],
    ['gModelXluRenderModes', 'rendermodes.ts', append(EU_ONLY)],
    [
      'attach_hookHeldProp',
      'heldprop.ts (the switch of attach_hookHeldProp)',
      (s) => s.replace(/(s32 attach_hookHeldProp\([^)]*\) \{\n[\s\S]*?\n)(    switch \(owner->character_type\) \{)/, `$1${EU_ONLY}$2`),
    ],
  ];
  for (const [sym, what, edit] of PATHS) {
    it(`stops on a version conditional in the file of ${sym}: ${what}`, () => {
      const file = locateDef(sym);
      expect(() => generate({ read: altered(file, edit) })).toThrow(new RegExp(`${escape(file)}.*differs in eu`));
      // and on a conditional that it cannot evaluate
      expect(() => generate({ read: altered(file, (s) => edit(s).replace('#if VERSION == VERSION_EU', '#ifdef EU')) })).toThrow(/#ifdef is not a version conditional/);
    });
  }

  // A table or function defined twice, under #if VERSION == VERSION_EU and #else: each version must see its own one.
  const TWICE: [string, string, RegExp, (def: string) => string][] = [
    ['gAttachHooks', 'procs.ts', /^[^\n]*\bgAttachHooks\[[^\]]*\][^=;\n]*=\s*\{[\s\S]*?\};/m, (d) => d.replace(/\{\n(\s*)(\w+),/, '{\n$1attach_hookEuOnly,')],
    ['gScriptQueryHandlers', 'scriptops.ts', /^[^\n]*\bgScriptQueryHandlers\[[^\]]*\][^=;\n]*=\s*\{[\s\S]*?\};/m, (d) => d.replace(/\{\n(\s*)(\w+),/, '{\n$1script_euQuery,')],
    ['attach_hookHeldProp', 'heldprop.ts', /^s32 attach_hookHeldProp\([^)]*\) \{\n[\s\S]*?\n\}\n/m, (d) => d.replace('switch (owner->character_type) {', 'switch (owner->drawtype) {')],
  ];
  for (const [sym, what, re, eu] of TWICE) {
    it(`stops on ${sym} defined twice under #if VERSION / #else (${what})`, () => {
      const file = locateDef(sym);
      expect(() => generate({ read: altered(file, wrapEu(re, eu)) })).toThrow(new RegExp(`${escape(file)} \\(${sym}\\): differs in eu`));
      // the same definition in both branches: one table, the same as without the conditional
      expect(generate({ read: altered(file, wrapEu(re, (d) => d)) })).toEqual(generate());
    });
  }

  it('writes a table per version for an enum defined twice under #if VERSION / #else', () => {
    const edit = wrapEu(/enum ZoneType \{[\s\S]*?\};/, (d) => d.replace(/\{\n(\s*)(\w+)/, '{\n$1ZONE_EU_ONLY,\n$1$2'));
    const names = generate({ read: altered('include/structs.h', edit) })['names.ts'];
    expect(names).toContain('export const ZONE_TYPE_BY_VERSION');
    expect(names).toMatch(/eu: \{\n {4}0: 'ZONE_EU_ONLY',/);
    expect(names).not.toMatch(/us: \{\n {4}0: 'ZONE_EU_ONLY',/);
  });

  it.skipIf(!map)('stops on a version conditional in the files that levelscroll.ts reads (needs the US linker map)', () => {
    const files = generate({ map });
    for (const f of MAP_FILES) expect(files[f]).toBeTruthy();
    const tex = locateDef('gTexAnims');
    expect(() => generate({ read: altered(tex, append(EU_ONLY)), map })).toThrow(new RegExp(`${escape(tex)}.*differs in eu`));
    const setup = locateDef('gLevelSetupFuncs');
    const re = /^[^\n]*\bgLevelSetupFuncs\[\][^=;\n]*=\s*\{[\s\S]*?\};/m;
    expect(() => generate({ read: altered(setup, wrapEu(re, (d) => d.replace(/\{\n(\s*)/, '{\n$1level_euOnly, '))), map })).toThrow(
      new RegExp(`${escape(setup)} \\(gLevelSetupFuncs\\): differs in eu`),
    );
  });

  it('finds each file by the definition of a symbol, not by its path', () => {
    expect(locateDef('gFogPresets')).toMatch(/^src\/.*\.c$/);
    expect(() => locateDef('gNoSuchTable')).toThrow(/no definition/);
  });

  it('leaves out the files that need the linker map when it has none', () => {
    const files = generate();
    for (const f of MAP_FILES) expect(files[f]).toBeUndefined();
    expect(Object.keys(files)).toContain('heldprop.ts');
  });
});
