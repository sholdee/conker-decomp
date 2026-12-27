import { existsSync, readFileSync } from 'node:fs';
import { resolve } from 'node:path';
import { describe, expect, it } from 'vitest';
import { generate, generateUncommitted, locateDef, MAP_FILES, readFromDisk, REFRESH_FILES, UNCOMMITTED, type SourceReader } from '../scripts/gen.ts';

// scripts/gen.ts reads parts of the decomp's C (a table, a function) through scripts/versioncond.ts. These feed it
// altered C (the files on disk with one change) and check that it ignores a version conditional outside those parts or
// one that does not change what it extracts, and stops on one that does (or on one that it cannot evaluate in a part
// that it reads) instead of reading one text for every version. The committed src/gen itself is checked by
// `node scripts/gen.ts --check` (.github/workflows/viewer.yml).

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
const IFDEF_ONLY = '#ifdef EU\nint gEuOnly;\n#endif\n';
const append = (text: string) => (src: string) => `${src}\n${text}`;
const bumpLast = (l: string) => l.replace(/(\d+)(\D*)$/, (_, n: string, t: string) => `${Number(n) + 1}${t}`);

/** The first line that `re` matches, as `#if VERSION == VERSION_EU`, the line changed by `eu`, `#else`, the line, `#endif`. */
const wrapLine = (re: RegExp, eu: (line: string) => string) => (src: string) => {
  const m = re.exec(src);
  if (!m) throw new Error(`${re} not found`);
  return `${src.slice(0, m.index)}#if VERSION == VERSION_EU\n${eu(m[0])}\n#else\n${m[0]}\n#endif${src.slice(m.index + m[0].length)}`;
};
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
  it('writes the uncommitted files alone as the full run does, and refreshes only map files', () => {
    const all = generate({ map });
    const own = generateUncommitted();
    expect(Object.keys(own).sort()).toEqual([...UNCOMMITTED].sort());
    for (const name of UNCOMMITTED) expect(own[name]).toBe(all[name]);
    for (const name of REFRESH_FILES) expect(MAP_FILES as readonly string[]).toContain(name);
  });
  it('reads CRLF sources as LF ones', () => {
    const crlf: SourceReader = (f) => readFromDisk(f).replace(/\r?\n/g, '\r\n');
    expect(generate({ read: crlf, map })).toEqual(generate({ map }));
  });

  it('refuses a stray carriage return', () => {
    const fog = locateDef('gFogPresets');
    expect(() => generate({ read: altered(fog, (s) => s.replace('\n', '\r;\n')) })).toThrow(new RegExp(`${escape(fog)}:1: a carriage return`));
  });

  it('reads the original side of a port edit', () => {
    const fog = locateDef('gFogPresets');
    const line = /^ +\{ \{ 0x08, 0x07, 0x25, 0x00 \}.*$/m;
    const site = (port: (l: string) => string, original: (l: string) => string) => (src: string) =>
      src.replace(line, (l) => `#ifdef NATIVE_PORT\n${port(l)}\n#else\n${original(l)}\n#endif`);
    const keep = (l: string) => l;
    expect(generate({ read: altered(fog, site(bumpLast, keep)), map })).toEqual(generate({ map }));
    expect(generate({ read: altered(fog, site(keep, bumpLast)), map })).not.toEqual(generate({ map }));
    expect(() => generate({ read: altered(fog, append('#if defined(NATIVE_PORT)\n#endif\n')) })).toThrow(/cannot read the port edit/);
  });

  // The generator reads parts of files (a table, a function) and compares what it extracts from them in every version.
  // Each row: a symbol that the file defines, what reads the file, a line inside a part that it reads, and a change of
  // that line that changes what it extracts. The line is the same in every version unless the test wraps it.
  const PARTS: [string, string, RegExp, (line: string) => string][] = [
    ['gFogPresets', 'levelscene.ts (gFogPresets)', /^ +\{ \{ 0x08, 0x07, 0x25, 0x00 \}.*$/m, bumpLast],
    ['gObjectBehaviors', 'levelscene.ts (gObjectBehaviors)', /^ +\/\* +1 \*\/ \{.*$/m, bumpLast],
    // spawnpoint.c: the pointer table, the lengths and each row (player_getBaseCharacterType differs in debug: not read)
    ['gCharacterTypeGroups', 'levelscene.ts (gCharacterTypeGroups)', /^ +gCharacterTypeGroupConker, gCharacterTypeGroupTediz,$/m, (l) => l.replace('gCharacterTypeGroupConker, gCharacterTypeGroupTediz', 'gCharacterTypeGroupTediz, gCharacterTypeGroupConker')],
    ['gCharacterTypeGroups', 'levelscene.ts (gCharacterTypeGroupLengths)', /^const u8 gCharacterTypeGroupLengths\[.*$/m, (l) => l.replace('{ 21,', '{ 1, 21,')],
    ['gCharacterTypeGroups', 'levelscene.ts (gCharacterTypeGroupFireImp)', /^const u8 gCharacterTypeGroupFireImp\[\].*$/m, (l) => l.replace(/\{ (\w+), (\w+) \}/, '{ $2, $1 }')],
    ['gSubModelLists', 'levelscene.ts (gSubModelLists)', /^ +NULL, D_8009CDD0, .*$/m, (l) => l.replace('D_8009CDD0, D_8009CDE0', 'D_8009CDE0, D_8009CDD0')],
    ['gLightFlickerPeaks', 'lighttables.ts (LIGHT_TABLES)', /^static const f32 gLightFlickerPeaks\[.*$/m, (l) => l.replace('70.0f', '71.0f')],
    ['gLightCallbacks', 'lighttables.ts (the callbacks)', /^ +func_150096C4, light_cbPulseBase127, .*$/m, (l) => l.replace('func_150096C4, light_cbPulseBase127', 'light_cbPulseBase127, func_150096C4')],
    ['gLightCallbacks', 'lighttables.ts (light_cbSwingOnObject)', /^ +attachment\.offset = -400\.0f;$/m, (l) => l.replace('400', '401')],
    ['gLabModelPositions', 'lighttables.ts (LAB_LIGHTS)', /^ +\{ 3432\.0f, .*$/m, (l) => l.replace('3432', '3433')],
    ['gLabModelPositions', 'lighttables.ts (level_setupLab)', /^ +header\.update = 0x16;$/m, (l) => l.replace('0x16', '0x17')],
    ['gLampPositions', 'lighttables.ts (the lamps)', /^ +\{ 1993\.0f, 367\.0f, 7294\.0f \},$/m, (l) => l.replace('7294', '7295')],
    ['particle_initLightSwingOnObject', 'lighttables.ts (the swing)', /^ +out->offset = -150\.0f;$/m, (l) => l.replace('150', '151')],
    ['gRaySpinnerDirections', 'lighttables.ts (the ray spinner)', /^ +\{ 0\.0f, 10\.0f, 0\.0f \}, .*$/m, (l) => l.replace('10.0f', '11.0f')],
    ['effect_placeSwayLight', 'lighttables.ts (the sway light)', /^ +math_transformPoint\(mtx, 0\.0f, -495\.0f.*$/m, (l) => l.replace('-495', '-496')],
    ['gDaylightOnAmbient', 'lighttables.ts (the daylight)', /^u8 gDaylightOffAmbient\[3\] = .*$/m, (l) => l.replace('0x30', '0x31')],
    ['gModelXluRenderModes', 'rendermodes.ts', /^ +RENDER_MODE\(0x182C3F, 0x04D049D8\), .*$/m, (l) => l.replace('0x04D049D8', '0x04D049D9')],
  ];
  const base = generate();
  for (const [sym, what, line, change] of PARTS) {
    describe(`${sym}: ${what}`, () => {
      const file = locateDef(sym);
      it('ignores a version conditional outside the parts that it reads, one that it cannot evaluate too', () => {
        expect(generate({ read: altered(file, append(EU_ONLY + IFDEF_ONLY)) })).toEqual(base);
      });
      it('ignores a version conditional in a part that it reads when the value is the same', () => {
        expect(generate({ read: altered(file, wrapLine(line, (l) => l)) })).toEqual(base);
      });
      it('stops on a version conditional that changes the value', () => {
        expect(() => generate({ read: altered(file, wrapLine(line, change)) })).toThrow(new RegExp(`${escape(file)} \\(.*\\): differs in eu`));
        // and on a conditional that it cannot evaluate in that part
        expect(() => generate({ read: altered(file, (s) => wrapLine(line, change)(s).replace('#if VERSION == VERSION_EU', '#ifdef EU')) })).toThrow(/#ifdef is not a version conditional/);
      });
    });
  }

  it('writes spawnpoint.c\'s rows by version: debug and ECTS have an 8th row, US and EU must agree', () => {
    const ts = base['levelscene.ts'];
    const rows = (v: string) => new RegExp(`^ {2}${v}: \\[\\n((?: {4}\\[.*\\],\\n)*) {2}\\],$`, 'm').exec(ts)![1].split('\n').filter(Boolean).length;
    expect([rows('us'), rows('eu'), rows('debug'), rows('ects')]).toEqual([7, 7, 8, 8]);
  });

  it('reads only the tables of spawnpoint.c, not player_getBaseCharacterType (debug: another row count)', () => {
    const file = locateDef('gCharacterTypeGroups');
    expect(generate({ read: altered(file, wrapLine(/^ +for \(i = 0; i < 7; i\+\+\) \{$/m, (l) => l.replace('7', '6'))) })).toEqual(base);
  });

  // A table or function defined twice, under #if VERSION == VERSION_EU and #else: each version must see its own one.
  const TWICE: [string, string, RegExp, (def: string) => string][] = [
    ['gAttachHooks', 'procs.ts', /^[^\n]*\bgAttachHooks\[[^\]]*\][^=;\n]*=\s*\{[\s\S]*?\};/m, (d) => d.replace(/\{\n(\s*)(\w+),/, '{\n$1attach_hookEuOnly,')],
    ['gScriptQueryHandlers', 'scriptops.ts', /^[^\n]*\bgScriptQueryHandlers\[[^\]]*\][^=;\n]*=\s*\{[\s\S]*?\};/m, (d) => d.replace(/\{\n(\s*)(\w+),/, '{\n$1script_euQuery,')],
  ];
  for (const [sym, what, re, eu] of TWICE) {
    it(`stops on ${sym} defined twice under #if VERSION / #else (${what})`, () => {
      const file = locateDef(sym);
      expect(() => generate({ read: altered(file, wrapEu(re, eu)) })).toThrow(new RegExp(`${escape(file)} \\(${sym}\\): differs in eu`));
      // the same definition in both branches: one table, the same as without the conditional
      expect(generate({ read: altered(file, wrapEu(re, (d) => d)) })).toEqual(generate());
    });
  }

  describe('heldprop.ts: the switch of attach_hookHeldProp, per version', () => {
    const file = locateDef('attach_hookHeldProp');
    const held = (edit: (src: string) => string) => generate({ read: altered(file, edit) })['heldprop.ts'];
    /** The text of the function for `name` in heldprop.ts, and which function each version uses. */
    const fn = (ts: string, name: string) => new RegExp(`^function ${name}\\([\\s\\S]*?\\n\\}\\n`, 'm').exec(ts)?.[0];
    const uses = (ts: string) => Object.fromEntries([...ts.matchAll(/^ {2}(us|eu|debug|ects): (\w+),$/gm)].map((m) => [m[1], m[2]]));

    /** attach_hookHeldProp with its US-only case 0x358 and its US case value 0x220 shared by every version (no
     * conditional in the switch). */
    const shared = (s: string) =>
      s
        .replace(/^#if VERSION >= VERSION_US\n( +case 0x358:\n)#endif\n/m, '$1')
        .replace(/^#if VERSION >= VERSION_US\n( +case 0x220:\n)#else\n +case 0x21F:[^\n]*\n#endif\n/m, '$1');
    const sharedTs = held(shared);

    it('writes one function for every version when the switch is the same', () => {
      expect(uses(sharedTs)).toEqual({ us: 'heldPropChoiceUs', eu: 'heldPropChoiceUs', debug: 'heldPropChoiceUs', ects: 'heldPropChoiceUs' });
      // an #if outside the switch, or one that keeps it the same
      expect(held((s) => wrapLine(/^ +if \(animId != -1\) \{$/m, (l) => l)(shared(s)))).toBe(sharedTs);
      expect(held((s) => wrapLine(/^ +animId = 3;$/m, (l) => l)(shared(s)))).toBe(sharedTs);
    });

    it('writes a function per version for an #if in the switch that changes a case', () => {
      const ts = held((s) => wrapLine(/^ +animId = 3;$/m, (l) => l.replace('3', '5'))(shared(s)));
      expect(uses(ts)).toEqual({ us: 'heldPropChoiceUs', eu: 'heldPropChoiceEu', debug: 'heldPropChoiceUs', ects: 'heldPropChoiceUs' });
      expect(fn(ts, 'heldPropChoiceEu')).toBe(fn(ts, 'heldPropChoiceUs')!.replace('heldPropChoiceUs', 'heldPropChoiceEu').replace(/animId = 3;/, 'animId = 5;'));
      expect(ts).toMatch(/\/\*\* The switch of attach_hookHeldProp in US, debug and ECTS\. \*\//);
      // the tree's case that only US and EU have (debug: `#if VERSION >= VERSION_US`)
      const usOnly = base['heldprop.ts'];
      expect(uses(usOnly)).toEqual({ us: 'heldPropChoiceUs', eu: 'heldPropChoiceUs', debug: 'heldPropChoiceDebug', ects: 'heldPropChoiceDebug' });
      expect(fn(usOnly, 'heldPropChoiceUs')).toContain('case 0x358:');
      expect(fn(usOnly, 'heldPropChoiceDebug')).not.toContain('case 0x358:');
      // a conditional that it cannot evaluate in the switch stops it
      expect(() => held((s) => wrapLine(/^ +animId = 3;$/m, (l) => l)(shared(s)).replace('#if VERSION == VERSION_EU', '#ifdef EU'))).toThrow(/#ifdef is not a version conditional/);
    });

    it('writes ATTACH_MODEL_ names as US bank 09 ids in every version (the viewer gives the hook US ids)', () => {
      expect(fn(sharedTs, 'heldPropChoiceUs')).toContain('if (att.model == 0x9B /* ATTACH_MODEL_09B */) {');
      // the tree, with its case that only US and EU have: debug and ECTS differ by that case and by one case value
      // (state 0x21F where US has 0x220)
      const both = base['heldprop.ts'];
      expect(uses(both)).toEqual({ us: 'heldPropChoiceUs', eu: 'heldPropChoiceUs', debug: 'heldPropChoiceDebug', ects: 'heldPropChoiceDebug' });
      expect(fn(both, 'heldPropChoiceUs')).toContain('if (att.model == 0x9B /* ATTACH_MODEL_09B */) {');
      expect(fn(both, 'heldPropChoiceDebug')).toContain('if (att.model == 0x9B /* ATTACH_MODEL_09B */) {');
      const lines = (t: string) => t.split('\n').slice(1);
      const us = lines(fn(both, 'heldPropChoiceUs')!);
      expect(us.filter((l) => !lines(fn(both, 'heldPropChoiceDebug')!).includes(l) || l.includes('case 0x358:'))).toEqual(us.filter((l) => l.includes('case 0x358:') || l.includes('case 0x220:')));
      expect(lines(fn(both, 'heldPropChoiceDebug')!).filter((l) => !us.includes(l))).toEqual([expect.stringContaining('case 0x21F:')]);
      expect(us.length - lines(fn(both, 'heldPropChoiceDebug')!).length).toBe(1);
    });
  });

  it('writes a table per version for an enum defined twice under #if VERSION / #else', () => {
    const edit = wrapEu(/enum ZoneType \{[\s\S]*?\};/, (d) => d.replace(/\{\n(\s*)(\w+)/, '{\n$1ZONE_EU_ONLY,\n$1$2'));
    const names = generate({ read: altered('include/structs.h', edit) })['names.ts'];
    expect(names).toContain('export const ZONE_TYPE_BY_VERSION');
    expect(names).toMatch(/eu: \{\n {4}0: 'ZONE_EU_ONLY',/);
    expect(names).not.toMatch(/us: \{\n {4}0: 'ZONE_EU_ONLY',/);
  });

  describe.skipIf(!map)('levelscroll.ts (needs the US linker map)', () => {
    const withMap = map ? generate({ map }) : {};
    const gen = (read: SourceReader) => generate({ read, map });
    it('makes the files that need the map', () => {
      for (const f of MAP_FILES) expect(withMap[f]).toBeTruthy();
    });

    // level_setupW3HauntedHouse: its scroll calls are read, the rest of its body is not
    const w3 = 'level_setupW3HauntedHouse';
    const DEBUG_LINE = '#if VERSION == VERSION_DEBUG\n    gHauntedHouseHiddenZone = 0;\n#endif\n';
    it('reads a level setup routine with a version #if that does not change its scroll calls', () => {
      const file = locateDef(w3);
      expect(gen(altered(file, (s) => s.replace(/(\n    collision_selectMap\(0\);)/, `\n${DEBUG_LINE.trimEnd()}$1`)))).toEqual(withMap);
      expect(gen(altered(file, wrapLine(/^ +gW3HauntedHouseTexScrolls\[1\] = .*$/m, (l) => l)))).toEqual(withMap);
    });
    it('stops on a version #if that changes the scroll calls of a level setup routine', () => {
      const file = locateDef(w3);
      const scroll = /^ +gW3HauntedHouseTexScrolls\[0\] = flamethrower_addTexScroll\(.*$/m;
      expect(() => gen(altered(file, wrapLine(scroll, (l) => l.replace('0, 0);', '0, -2);'))))).toThrow(new RegExp(`${escape(file)} \\(${w3}\\): differs in eu`));
      // a level setup routine that one version calls and another does not
      expect(() => gen(altered(file, wrapLine(/^ +collision_selectMap\(0\);$/m, () => '    level_setup01();')))).toThrow(new RegExp(`${escape(file)} \\(${w3}\\): differs in eu`));
      expect(() => gen(altered(file, (s) => s.replace(/(\n    collision_selectMap\(0\);)/, `\n#ifdef EU\n    gHauntedHouseHiddenZone = 0;\n#endif$1`)))).toThrow(/#ifdef is not a version conditional/);
    });

    it('reads only gTexAnims of textureanim.c', () => {
      const file = locateDef('gTexAnims');
      // prop_animateTexture differs in debug: not read
      expect(gen(altered(file, wrapLine(/^ +modelId = gTexAnims\[i\]\.modelId;$/m, (l) => `${l}\n        modelId++;`)))).toEqual(withMap);
      expect(gen(altered(file, append(EU_ONLY + IFDEF_ONLY)))).toEqual(withMap);
      const row = /^ +\{ D_8009177C, 15, 11, LEVEL_W1_TRAINING, 1, 1 \},$/m;
      expect(gen(altered(file, wrapLine(row, (l) => l)))).toEqual(withMap);
      expect(() => gen(altered(file, wrapLine(row, (l) => l.replace('15, 11', '15, 12'))))).toThrow(new RegExp(`${escape(file)} \\(gTexAnims\\): differs in eu`));
    });

    it('stops on gLevelSetupFuncs defined twice under #if VERSION / #else', () => {
      const setup = locateDef('gLevelSetupFuncs');
      const re = /^[^\n]*\bgLevelSetupFuncs\[\][^=;\n]*=\s*\{[\s\S]*?\};/m;
      expect(() => gen(altered(setup, wrapEu(re, (d) => d.replace(/\{\n(\s*)/, '{\n$1level_euOnly, '))))).toThrow(new RegExp(`${escape(setup)} \\(gLevelSetupFuncs\\): differs in eu`));
    });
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
