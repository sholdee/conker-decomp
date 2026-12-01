import { readFileSync } from 'node:fs';
import { resolve } from 'node:path';
import { describe, expect, it } from 'vitest';
import { evalCondition, parseVersionMacros, perVersion, resolveVersionConditionals, sameInEveryVersion } from '../scripts/versioncond.ts';

// src: conker/include/version.h - the VERSION_ names in build order
const macros = parseVersionMacros(readFileSync(resolve(import.meta.dirname, '../../conker/include/version.h'), 'utf8'));

/** The non-empty lines of `src` for version `v`. */
const kept = (src: string, v: 'us' | 'eu' | 'debug' | 'ects') =>
  resolveVersionConditionals(src, macros, v, 'test').split('\n').filter((l) => l.trim());

describe('version conditionals (scripts/versioncond.ts)', () => {
  it('reads version.h: ECTS < debug < US < EU', () => {
    expect(macros.ects).toBeLessThan(macros.debug);
    expect(macros.debug).toBeLessThan(macros.us);
    expect(macros.us).toBeLessThan(macros.eu);
    expect(() => parseVersionMacros('#define VERSION_US 3\n')).toThrow(/VERSION_EU/);
  });

  it('evaluates ==, !=, <, <=, >, >=, &&, ||, ! and parentheses', () => {
    const t = (expr: string, v: 'us' | 'eu' | 'debug' | 'ects') => evalCondition(expr, macros, v);
    expect(t('VERSION == VERSION_EU', 'eu')).toBe(1);
    expect(t('VERSION == VERSION_EU', 'us')).toBe(0);
    expect(t('VERSION != VERSION_EU', 'us')).toBe(1);
    expect(t('VERSION >= VERSION_US', 'eu')).toBe(1);
    expect(t('VERSION >= VERSION_US', 'debug')).toBe(0);
    expect(t('VERSION < VERSION_DEBUG', 'ects')).toBe(1);
    expect(t('VERSION <= VERSION_DEBUG', 'debug')).toBe(1);
    expect(t('VERSION > VERSION_DEBUG', 'debug')).toBe(0);
    expect(t('VERSION_US <= VERSION', 'us')).toBe(1);
    expect(t('VERSION == VERSION_ECTS || VERSION == VERSION_EU', 'eu')).toBe(1);
    expect(t('VERSION >= VERSION_DEBUG && !(VERSION == VERSION_EU)', 'us')).toBe(1);
    expect(t('VERSION >= VERSION_DEBUG && !(VERSION == VERSION_EU)', 'eu')).toBe(0);
    expect(t('0', 'us')).toBe(0);
    expect(t('1 /* on */', 'us')).toBe(1);
  });

  it('fails loudly on a condition it cannot evaluate', () => {
    for (const bad of ['defined(VERSION)', 'NON_MATCHING', 'VERSION == VERSION_JP', 'VERSION ==', 'VERSION + 1', ''])
      expect(() => evalCondition(bad, macros, 'us'), bad).toThrow(/cannot evaluate/);
    expect(() => kept('#ifdef NON_MATCHING\nx\n#endif\n', 'us')).toThrow(/test:1: #ifdef/);
    expect(() => kept('#ifndef X\n#endif\n', 'us')).toThrow(/#ifndef/);
    // a bad condition inside a block that no version compiles is still an error
    expect(() => kept('#if 0\n#if FOO\n#endif\n#endif\n', 'us')).toThrow(/test:2: .*FOO/);
    // and a bad #elif after a taken branch
    expect(() => kept('#if 1\n#elif FOO\n#endif\n', 'us')).toThrow(/test:2: .*FOO/);
  });

  it('fails loudly on unbalanced directives', () => {
    expect(() => kept('#if 1\nx\n', 'us')).toThrow(/test:1: #if without #endif/);
    expect(() => kept('x\n#endif\n', 'us')).toThrow(/test:2: #endif without #if/);
    expect(() => kept('#else\n', 'us')).toThrow(/#else without #if/);
    expect(() => kept('#if 1\n#else\n#else\n#endif\n', 'us')).toThrow(/#else after #else/);
    expect(() => kept('#if 1\n#else\n#elif 1\n#endif\n', 'us')).toThrow(/#elif after #else/);
  });

  it('keeps the branch of each version: #if, #elif, #else and nesting', () => {
    const src = [
      'all',
      '#if VERSION == VERSION_EU',
      'eu',
      '#elif VERSION >= VERSION_US',
      'us',
      '#  elif VERSION == VERSION_DEBUG',
      'debug',
      '#if 1',
      'debug-nested',
      '#endif',
      '#else',
      'ects',
      '#if VERSION != VERSION_ECTS',
      'never',
      '#endif',
      '#endif',
      'end',
    ].join('\n');
    expect(kept(src, 'eu')).toEqual(['all', 'eu', 'end']);
    expect(kept(src, 'us')).toEqual(['all', 'us', 'end']);
    expect(kept(src, 'debug')).toEqual(['all', 'debug', 'debug-nested', 'end']);
    expect(kept(src, 'ects')).toEqual(['all', 'ects', 'end']);
    // line numbers stay: the dropped lines become empty lines
    expect(resolveVersionConditionals(src, macros, 'us', 'test').split('\n')).toHaveLength(src.split('\n').length);
    // other directives are kept in the compiled branch
    expect(kept('#if VERSION == VERSION_EU\n#define X 1\n#endif\n', 'eu')).toEqual(['#define X 1']);
  });

  it('gives every version its text, and refuses one table for text that differs', () => {
    const src = 'A = 1,\n#if VERSION == VERSION_EU\nB = 2\n#else\nB = 3\n#endif\n';
    const t = perVersion(src, macros, 'test');
    expect(t.eu).toContain('B = 2');
    expect(t.us).toContain('B = 3');
    expect(t.ects).toBe(t.us);
    expect(() => sameInEveryVersion(src, macros, 'enum E')).toThrow(/enum E: differs in eu/);
    expect(sameInEveryVersion('A,\n#if 1\nB\n#endif\n', macros, 'x')).toContain('B');
  });
});
