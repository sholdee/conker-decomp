import { readFileSync } from 'node:fs';
import { resolve } from 'node:path';
import { describe, expect, it } from 'vitest';
import { dropPortEdits, evalCondition, normalizeNewlines, type OpaqueBlock, parseVersionMacros, perVersion, perVersionOpaque, resolveVersionConditionals, sameInEveryVersion } from '../scripts/versioncond.ts';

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

  it('gives == and != a lower precedence than <, <=, > and >=, as C does', () => {
    const t = (expr: string, v: 'us' | 'eu' | 'debug' | 'ects') => evalCondition(expr, macros, v);
    // VERSION == (VERSION_US > 0), that is VERSION == 1: true in ECTS only
    expect(t('VERSION == VERSION_US > 0', 'ects')).toBe(Number(macros.ects === 1));
    expect(t('VERSION == VERSION_US > 0', 'us')).toBe(Number(macros.us === 1));
    expect(t('VERSION != VERSION_US > 0', 'us')).toBe(Number(macros.us !== 1));
    // (VERSION < VERSION_US) == 1
    expect(t('VERSION < VERSION_US == 1', 'debug')).toBe(1);
    expect(t('VERSION < VERSION_US == 1', 'eu')).toBe(0);
    expect(t('1 == VERSION >= VERSION_US', 'eu')).toBe(1);
    // both levels are left-associative
    expect(t('2 == 2 == 2', 'us')).toBe(0);
    expect(t('1 == 1 == 1', 'us')).toBe(1);
    expect(t('3 > 2 > 1', 'us')).toBe(0);
  });

  it('does not take a #if inside a comment or a string for a directive', () => {
    const block = ['/*', '#if FOO', '#else', '*/', 'a', '/* one line */ #if VERSION == VERSION_EU', 'eu', '#endif /* x */', 'b'].join('\n');
    expect(kept(block, 'eu')).toEqual(['/*', '#if FOO', '#else', '*/', 'a', 'eu', 'b']);
    expect(kept(block, 'us')).toEqual(['/*', '#if FOO', '#else', '*/', 'a', 'b']);
    // a comment opened on a conditional line and closed on a later one: dropping the line would drop its opener
    expect(() => kept('#if 1 /* x\n*/\n#endif\n', 'us')).toThrow(/test:1: the #if line opens a comment/);
    expect(() => kept('#if 1\n#endif /* x\n*/\n', 'us')).toThrow(/test:2: the #endif line opens a comment/);
    // a "/*" in a string or after // opens no comment, so the #if that follows is a directive
    expect(() => kept('char *s = "/*";\n#if FOO\n#endif\n', 'us')).toThrow(/test:2: .*FOO/);
    expect(() => kept("char c = '\"'; /* \"x */\n#if FOO\n#endif\n", 'us')).toThrow(/test:2: .*FOO/);
    expect(() => kept('// a /* b\n#if FOO\n#endif\n', 'us')).toThrow(/test:2: .*FOO/);
    // a // comment continued with a backslash
    expect(kept('// a \\\n#if FOO\nx\n', 'us')).toEqual(['// a \\', '#if FOO', 'x']);
    // a directive just after the end of a comment that began on another line: refused
    expect(() => kept('/*\n*/ #if VERSION == VERSION_EU\n#endif\n', 'us')).toThrow(/test:2: #if after the end of a block comment/);
  });

  it('reads CRLF text as LF text and refuses a stray carriage return', () => {
    const lf = 'a\n#if VERSION == VERSION_EU\neu\n#else\nus\n#endif\nb\n';
    for (const v of ['us', 'eu'] as const) expect(resolveVersionConditionals(lf.replace(/\n/g, '\r\n'), macros, v, 'test')).toBe(resolveVersionConditionals(lf, macros, v, 'test'));
    expect(kept(lf.replace(/\n/g, '\r\n'), 'us')).toEqual(['a', 'us', 'b']);
    expect(() => kept('a\n#if 1\r#endif\n', 'us')).toThrow(/test:2: a carriage return/);
    expect(normalizeNewlines('x\r\ny', 'f')).toBe('x\ny');
  });

  it('fails loudly on a condition it cannot evaluate', () => {
    // 010 is 8 in C: refused rather than read as 10
    expect(() => evalCondition('VERSION == 010', macros, 'us')).toThrow(/octal/);
    expect(evalCondition('VERSION == 0', macros, 'us')).toBe(0);
    for (const bad of ['defined(VERSION)', 'NON_MATCHING', 'VERSION == VERSION_JP', 'VERSION ==', 'VERSION + 1', ''])
      expect(() => evalCondition(bad, macros, 'us'), bad).toThrow(/cannot evaluate/);
    expect(() => kept('#ifdef NON_MATCHING\nx\n#endif\n', 'us')).toThrow(/test:1: #ifdef/);
    expect(() => kept('#ifndef X\n#endif\n', 'us')).toThrow(/#ifndef/);
    // a bad condition inside a block that no version compiles is still an error
    expect(() => kept('#if 0\n#if FOO\n#endif\n#endif\n', 'us')).toThrow(/test:2: .*FOO/);
    // and a bad #elif after a taken branch
    expect(() => kept('#if 1\n#elif FOO\n#endif\n', 'us')).toThrow(/test:2: .*FOO/);
  });

  it("accepts a header's include guard as the only #ifndef", () => {
    const h = '/* x.h */\n#ifndef X_H\n#define X_H\n#if VERSION == VERSION_EU\neu\n#endif\nall\n#endif\n';
    expect(kept(h, 'eu')).toEqual(['/* x.h */', '#define X_H', 'eu', 'all']);
    expect(kept(h, 'us')).toEqual(['/* x.h */', '#define X_H', 'all']);
    // not a guard: no #define of the name, or more text after its #endif
    expect(() => kept('#ifndef X_H\n#define Y_H\n#endif\n', 'us')).toThrow(/test:1: #ifndef/);
    expect(() => kept('#ifndef X_H\n#define X_H\n#endif\nint x;\n', 'us')).toThrow(/test:1: #ifndef/);
    expect(() => kept('#ifndef X_H\n#define X_H\n#else\n#endif\n', 'us')).toThrow(/test:3: #else in the include guard/);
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

  it('with `opaque`, lists a conditional that it cannot evaluate instead of throwing, and leaves all of it out', () => {
    const src = 'A\n#ifdef X\nB\n#if VERSION == VERSION_EU\nC\n#endif\n#else\nD\n#endif\nE\n#if VERSION == VERSION_EU\nF\n#elif FOO\nG\n#else\nH\n#endif\nI\n';
    const o: OpaqueBlock[] = [];
    const us = resolveVersionConditionals(src, macros, 'us', 'test', o);
    expect(us.split('\n')).toHaveLength(src.split('\n').length);
    expect(us.split('\n').filter((l) => l)).toEqual(['A', 'E', 'I']);
    expect(o).toEqual([
      { from: 1, to: 8, error: 'test:2: #ifdef is not a version conditional' },
      { from: 10, to: 16, error: expect.stringMatching(/^test:13: cannot evaluate "#if FOO"/) },
    ]);
    // without it, the same text throws
    expect(() => resolveVersionConditionals(src, macros, 'us', 'test')).toThrow(/test:2: #ifdef is not a version conditional/);
    // the other errors still throw
    expect(() => resolveVersionConditionals('#ifdef X\n', macros, 'us', 'test', [])).toThrow(/#if without #endif/);
    const { texts, opaque } = perVersionOpaque(src, macros, 'test');
    expect(texts.eu.split('\n').filter((l) => l)).toEqual(['A', 'E', 'I']);
    expect(opaque).toEqual(o);
  });
});

describe('port edits (dropPortEdits)', () => {
  const drop = (...lines: string[]) => dropPortEdits(lines.join('\n'), 'test').split('\n');

  it('keeps the original side, and every line number', () => {
    expect(drop('a', '#ifdef NATIVE_PORT /* port: a reason */', 'p', '#else', 'o', '#endif', 'b')).toEqual(['a', '', '', '', 'o', '', 'b']);
    expect(drop('#ifdef NATIVE_PORT', 'p', '#endif', 'b')).toEqual(['', '', '', 'b']);
    expect(drop('#ifndef NATIVE_PORT', 'o', '#else // port', 'p', '#endif')).toEqual(['', 'o', '', '', '']);
  });

  it('gives a text without port edits back unchanged', () => {
    const src = '#ifdef FOO\na\r\n#elif BAR\n#endif\n/* NATIVE_PORTS */\n';
    expect(dropPortEdits(src, 'test')).toBe(src);
  });

  it('keeps the other conditionals inside a site and around it', () => {
    const inside = ['#ifdef NATIVE_PORT', '#if VERSION == VERSION_EU', 'p', '#else', 'q', '#endif', '#else', '#if VERSION == VERSION_EU', 'eu', '#else', 'other', '#endif', '#endif'];
    expect(drop(...inside).filter((l) => l)).toEqual(['#if VERSION == VERSION_EU', 'eu', '#else', 'other', '#endif']);
    expect(kept(inside.join('\n'), 'eu')).toEqual(['eu']);
    expect(kept(inside.join('\n'), 'us')).toEqual(['other']);
    const around = ['#if VERSION == VERSION_EU', '#ifdef NATIVE_PORT', 'p', '#else', 'eu', '#endif', '#else', '#ifndef NATIVE_PORT', 'other', '#endif', '#endif'].join('\n');
    expect(kept(around, 'eu')).toEqual(['eu']);
    expect(kept(around, 'us')).toEqual(['other']);
    // the #else of another conditional inside a site is not the site's
    expect(drop('#ifdef NATIVE_PORT', '#ifdef FOO', 'p', '#else', 'q', '#endif', '#endif', 'b').filter((l) => l)).toEqual(['b']);
  });

  it('keeps a comment closed that starts on a line that goes', () => {
    expect(drop('#ifdef NATIVE_PORT /* a', 'reason */', 'p', '#else', 'o', '#endif').map((l) => l.trim())).toEqual(['', '', '', '', 'o', '']);
    expect(drop('/*', '#ifdef NATIVE_PORT', '*/', 'a')).toEqual(['/*', '#ifdef NATIVE_PORT', '*/', 'a']);
  });

  it('throws on a site in another form', () => {
    for (const site of ['#if defined(NATIVE_PORT)\n#endif', '#if !defined NATIVE_PORT && VERSION == VERSION_EU\n#endif', '#if 0\n#elif NATIVE_PORT\n#endif',
      '#ifdef NATIVE_PORT\n#elif VERSION == VERSION_EU\n#endif', '#define NATIVE_PORT', '#undef NATIVE_PORT', '#ifdef NATIVE_PORT FOO\n#endif'])
      expect(() => dropPortEdits(`a\n${site}\n`, 'test'), site).toThrow(/^test:[23]: cannot read the port edit "#/);
    expect(() => dropPortEdits('#ifdef NATIVE_PORT\n', 'test')).toThrow(/^test:1: #if without #endif/);
    expect(() => dropPortEdits('#ifdef NATIVE_PORT\n#else\n#else\n#endif\n', 'test')).toThrow(/^test:3: #else after #else/);
    expect(() => dropPortEdits('/*\n*/ #ifdef NATIVE_PORT\n#endif\n', 'test')).toThrow(/^test:2: #ifdef after the end of a block comment/);
  });

  it('throws on a conditional that a line continuation cuts', () => {
    for (const [line, src] of [[3, '#ifdef NATIVE_PORT\np\n#el\\\nse\no\n#endif'], [3, '#ifdef NATIVE_PORT\np\n#\\\nelse\no\n#endif'],
      [1, '#ifdef \\\nNATIVE_PORT\np\n#endif'], [1, '#ifdef NATIVE_\\\nPORT\np\n#endif'], [2, '#ifndef NATIVE_PORT\n#else \\\n\np\n#endif'],
      [3, '#ifdef NATIVE_PORT\np \\\n#else\no\n#endif'], [2, '#ifdef NATIVE_PORT\n%:else\no\n#endif']] as const)
      expect(() => dropPortEdits(src, 'test'), src).toThrow(new RegExp(`^test:${line}: .*in a file with port edits$`));
    expect(dropPortEdits('#define A \\\n b\n#ifdef NATIVE_PORT\n#endif', 'test')).toBe('#define A \\\n b\n\n');
    expect(dropPortEdits('#el\\\nse', 'test')).toBe('#el\\\nse'); // no port edit in the file
  });

  it('throws on a conditional that shares its line with a longer block comment', () => {
    expect(() => dropPortEdits('#ifndef NATIVE_PORT\n{ a },\n/* end\n*/ #endif\n{ b }, /* next */\n', 'test')).toThrow(/^test:4: #endif after the end/);
    expect(() => dropPortEdits('#ifdef NATIVE_PORT\n/* p\n*/ #else\no\n#endif\n', 'test')).toThrow(/^test:3: #else after the end/);
    expect(() => dropPortEdits('#ifdef NATIVE_PORT\np\n# /* a\n*/ else\no\n#endif\n', 'test')).toThrow(/^test:3: a block comment between the #/);
    expect(() => dropPortEdits('#ifdef NATIVE_PORT\n#else /* a\nb */\no\n#endif\n', 'test')).toThrow(/^test:2: #else before a block comment/);
    expect(() => dropPortEdits('#ifndef NATIVE_PORT /* a\nb */\no\n#endif\n', 'test')).toThrow(/^test:1: #ifndef before a block comment/);
    expect(() => dropPortEdits('#ifdef NATIVE_PORT\n#endif /* a\nb */\n', 'test')).toThrow(/^test:2: #endif before a block comment/);
  });
});
