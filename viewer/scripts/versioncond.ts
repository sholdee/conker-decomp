// Evaluates the version conditionals of the decomp's C for one ROM version, so that scripts/gen.ts (and the tests
// that read the C) see the same text as the compiler of that version.
//
// The decomp builds every version from one tree: conker/Makefile passes -DVERSION=VERSION_<V>, and
// conker/include/version.h defines the VERSION_ names in build order (CONTRIBUTING.md, "Versions"). Code that
// differs between versions tests VERSION with #if, #elif and #else. This module resolves those tests. It knows
// only integers, VERSION and the VERSION_ names; every other condition (#ifdef, defined(), another macro) is an
// error, so a conditional that it cannot evaluate stops the generator instead of being read in every version.

import type { VersionId } from '../src/core/versions.ts';

/** The value of each VERSION_ name of conker/include/version.h, by the viewer's version id (VERSION_US = us). */
export type VersionMacros = Record<VersionId, number>;

const VERSION_IDS: readonly VersionId[] = ['us', 'eu', 'debug', 'ects'];

/** Reads the `#define VERSION_<V> <n>` lines of conker/include/version.h. Throws unless it finds every version. */
export function parseVersionMacros(versionH: string): VersionMacros {
  const out: Partial<VersionMacros> = {};
  for (const m of versionH.matchAll(/^#define\s+VERSION_(\w+)\s+(\d+)\b/gm)) {
    const id = m[1].toLowerCase() as VersionId;
    if (!VERSION_IDS.includes(id)) throw new Error(`version.h: VERSION_${m[1]} is not a version that the viewer knows`);
    out[id] = Number(m[2]);
  }
  for (const id of VERSION_IDS) if (out[id] === undefined) throw new Error(`version.h: no VERSION_${id.toUpperCase()}`);
  return out as VersionMacros;
}

/**
 * The value of the #if or #elif expression `expr` when VERSION is `version`. Allowed: integers, VERSION, the
 * VERSION_ names, == != < <= > >=, && || !, and parentheses. Anything else throws (an octal literal such as 010
 * too, rather than read it as decimal).
 */
export function evalCondition(expr: string, macros: VersionMacros, version: VersionId): number {
  const toks = expr.replace(/\/\*[\s\S]*?\*\//g, ' ').replace(/\/\/.*$/, '').match(/\d+|\w+|&&|\|\||[=!<>]=|[()<>!]|\S/g) ?? [];
  let i = 0;
  const fail = (why: string): never => {
    throw new Error(`cannot evaluate "#if ${expr.trim()}": ${why}`);
  };
  const peek = () => toks[i];
  const primary = (): number => {
    const t = toks[i++];
    if (t === undefined) return fail('unexpected end');
    if (t === '(') {
      const v = or();
      if (toks[i++] !== ')') fail('missing )');
      return v;
    }
    if (t === '!') return primary() ? 0 : 1;
    if (/^0\d+$/.test(t)) return fail(`"${t}" is an octal literal in C; write it in decimal`);
    if (/^\d+$/.test(t)) return Number(t);
    if (t === 'VERSION') return macros[version];
    const m = /^VERSION_(\w+)$/.exec(t);
    if (m && VERSION_IDS.includes(m[1].toLowerCase() as VersionId)) return macros[m[1].toLowerCase() as VersionId];
    return fail(`"${t}" is not VERSION, a VERSION_ name or an integer`);
  };
  // C's precedence: the relational operators bind tighter than == and != (`VERSION == VERSION_US > 0` is
  // `VERSION == (VERSION_US > 0)`), and both are left-associative.
  const rel = (): number => {
    let v = primary();
    for (let op = peek(); op && /^([<>]=?)$/.test(op); op = peek()) {
      i++;
      const r = primary();
      v = Number(op === '<' ? v < r : op === '<=' ? v <= r : op === '>' ? v > r : v >= r);
    }
    return v;
  };
  const eq = (): number => {
    let v = rel();
    for (let op = peek(); op === '==' || op === '!='; op = peek()) {
      i++;
      const r = rel();
      v = Number(op === '==' ? v === r : v !== r);
    }
    return v;
  };
  const and = (): number => {
    let v = eq();
    while (peek() === '&&') {
      i++;
      const r = eq();
      v = Number(!!v && !!r);
    }
    return v;
  };
  const or = (): number => {
    let v = and();
    while (peek() === '||') {
      i++;
      const r = and();
      v = Number(!!v || !!r);
    }
    return v;
  };
  if (!toks.length) fail('empty condition');
  const v = or();
  if (i !== toks.length) fail(`unexpected "${toks[i]}"`);
  return v;
}

/**
 * `src` with CRLF line ends made LF. A carriage return anywhere else throws: the directive match works on whole
 * lines, so a line that ends in a stray CR would not be seen as a directive, and its block would be read in every
 * version without a word.
 */
export function normalizeNewlines(src: string, where: string): string {
  const t = src.replace(/\r\n/g, '\n');
  const cr = t.indexOf('\r');
  if (cr >= 0) throw new Error(`${where}:${t.slice(0, cr).split('\n').length}: a carriage return that does not end a CRLF line`);
  return t;
}

/**
 * For each line of `lines`: does it start inside a block comment, and its text with the comments made spaces
 * (translation phase 3 of C, which comes before the directives). String and character literals are skipped, so
 * that a "/*" in a string opens no comment.
 */
function scanComments(lines: string[]): { inComment: boolean; code: string }[] {
  let inBlock = false;
  let inLine = false; // a // comment continued onto this line with a backslash
  return lines.map((line) => {
    const inComment = inBlock || inLine;
    let code = '';
    let k = 0;
    if (inLine) {
      inLine = /\\$/.test(line);
      return { inComment, code: ' '.repeat(line.length) };
    }
    while (k < line.length) {
      if (inBlock) {
        const end = line.indexOf('*/', k);
        if (end < 0) {
          code += ' '.repeat(line.length - k);
          k = line.length;
        } else {
          code += ' '.repeat(end + 2 - k);
          k = end + 2;
          inBlock = false;
        }
        continue;
      }
      const c = line[k];
      if (c === '/' && line[k + 1] === '*') {
        inBlock = true;
        code += '  ';
        k += 2;
      } else if (c === '/' && line[k + 1] === '/') {
        inLine = /\\$/.test(line);
        code += ' '.repeat(line.length - k);
        k = line.length;
      } else if (c === '"' || c === "'") {
        let e = k + 1;
        while (e < line.length && line[e] !== c) e += line[e] === '\\' ? 2 : 1;
        code += line.slice(k, Math.min(e + 1, line.length));
        k = e + 1;
      } else {
        code += c;
        k++;
      }
    }
    return { inComment, code };
  });
}

const DIRECTIVE = /^\s*#\s*(\w+)\b(.*)$/;

/**
 * The include guard of a header: `#ifndef NAME` as its first code line, `#define NAME` as the next one and `#endif`
 * as its last one. Returns the line indexes of the #ifndef and the #endif, or undefined.
 */
function includeGuard(code: string[]): [number, number] | undefined {
  const lines = code.map((c, n) => [c, n] as const).filter(([c]) => c.trim());
  if (lines.length < 3) return undefined;
  const g = /^\s*#\s*ifndef\s+(\w+)\s*$/.exec(lines[0][0]);
  if (!g || !new RegExp(`^\\s*#\\s*define\\s+${g[1]}\\b`).test(lines[1][0])) return undefined;
  const end = lines[lines.length - 1];
  return /^\s*#\s*endif\b/.test(end[0]) ? [lines[0][1], end[1]] : undefined;
}

const CONDITIONALS = ['if', 'ifdef', 'ifndef', 'elif', 'else', 'endif'];

/**
 * The text of `src` as the compiler of `version` sees it: the lines of the branches that this version does not
 * compile, and every #if, #elif, #else and #endif line, become empty lines (so line numbers stay; CRLF line ends
 * become LF). Other directives are kept. A line inside a block comment is not a directive. Throws on a condition
 * that evalCondition cannot evaluate (#ifdef and #ifndef included), on an unbalanced #elif, #else or #endif, on an
 * #if without #endif, on a conditional that follows the end of a block comment on its line or opens a comment that
 * runs onto the next line, and on a stray carriage return. A header's include guard (`#ifndef X_H`, `#define X_H`
 * at the top, `#endif` at the end) is the one #ifndef that it accepts: it is always true. `where` names the text in
 * errors.
 *
 * With `opaque`, a conditional that cannot be evaluated does not throw: every line of it, from its #if to its #endif,
 * becomes an empty line (in every branch), and its lines and the error are added to `opaque`. A caller that reads only
 * part of the text then throws only when that part touches such a block (scripts/gen.ts). The other errors still throw.
 */
export function resolveVersionConditionals(src: string, macros: VersionMacros, version: VersionId, where: string, opaque?: OpaqueBlock[]): string {
  const lines = normalizeNewlines(src, where).split('\n');
  const scanned = scanComments(lines);
  const guard = includeGuard(scanned.map((l) => (l.inComment ? '' : l.code)));
  // One frame per open #if: is the enclosing text active, has a branch been taken, is the current branch active.
  // `opaque`: the error of a condition that cannot be evaluated (opaque mode only).
  const stack: { outer: boolean; taken: boolean; active: boolean; seenElse: boolean; line: number; guard?: boolean; opaque?: string }[] = [];
  const active = () => (stack.length ? stack[stack.length - 1].active : true);
  const err = (n: number, why: string): never => {
    throw new Error(`${where}:${n + 1}: ${why}`);
  };
  /** The value of a condition, or (opaque mode) the error that it cannot be evaluated. */
  const cond = (n: number, expr: string): boolean | string => {
    try {
      return !!evalCondition(expr, macros, version);
    } catch (e) {
      if (opaque) return `${where}:${n + 1}: ${(e as Error).message}`;
      return err(n, (e as Error).message);
    }
  };
  const resolveLine = (line: string, n: number): string => {
    const { inComment, code } = scanned[n];
    const d = DIRECTIVE.exec(code);
    const kw = d?.[1];
    if (!d || !kw || !CONDITIONALS.includes(kw)) return active() ? line : '';
    // `*/ #if X` on a line that starts inside a comment: whether C takes it as a directive depends on the line the
    // comment began on, so refuse it rather than guess.
    if (inComment) err(n, `#${kw} after the end of a block comment on the same line`);
    if (/\\\s*$/.test(line)) err(n, `a continued #${kw} line is not supported`);
    // `#if X /* ...` with the comment closed on a later line: dropping the directive line would drop the opener
    if (scanned[n + 1]?.inComment) err(n, `the #${kw} line opens a comment that runs onto the next line`);
    if (guard && n === guard[0]) {
      stack.push({ outer: true, taken: true, active: true, seenElse: true, line: n, guard: true });
      return '';
    }
    if (kw === 'if' || kw === 'ifdef' || kw === 'ifndef') {
      // evaluated in an inactive block too, so that a bad condition is reported in every version
      const c = kw === 'if' ? cond(n, d[2]) : opaque ? `${where}:${n + 1}: #${kw} is not a version conditional` : err(n, `#${kw} is not a version conditional`);
      const outer = active();
      if (typeof c === 'string') stack.push({ outer, taken: true, active: false, seenElse: false, line: n, opaque: c });
      else {
        const v = outer && c;
        stack.push({ outer, taken: v, active: v, seenElse: false, line: n });
      }
    } else {
      const top = stack[stack.length - 1];
      if (!top) err(n, `#${kw} without #if`);
      if (kw === 'endif') {
        if (top.guard && n !== guard?.[1]) err(n, `#endif of the include guard (line ${top.line + 1}) before the end of the text`);
        stack.pop();
        if (top.opaque !== undefined) {
          opaque!.push({ from: top.line, to: n, error: top.opaque });
          // the lines of the branch that was active before an #elif that cannot be evaluated
          for (let k = top.line; k < n; k++) out[k] = '';
        }
      } else if (top.guard) err(n, `#${kw} in the include guard of line ${top.line + 1}`);
      else if (top.seenElse) err(n, `#${kw} after #else`);
      else if (top.opaque !== undefined) {
        if (kw === 'else') top.seenElse = true;
        else cond(n, d[2]);
      } else if (kw === 'else') {
        top.seenElse = true;
        top.active = top.outer && !top.taken;
        top.taken = true;
      } else {
        // #elif: evaluated even when an earlier branch was taken, so that a bad condition is always reported
        const c = cond(n, d[2]);
        if (typeof c === 'string') {
          top.opaque = c;
          top.active = false;
        } else {
          const v = c && top.outer;
          top.active = v && !top.taken;
          top.taken ||= v;
        }
      }
    }
    return '';
  };
  const out: string[] = [];
  lines.forEach((line, n) => out.push(resolveLine(line, n)));
  if (stack.length) err(stack[stack.length - 1].line, '#if without #endif');
  return out.join('\n');
}

/** A conditional that resolveVersionConditionals could not evaluate: its #if and #endif lines (0-based) and the error. */
export interface OpaqueBlock {
  from: number;
  to: number;
  error: string;
}

/** The text of `src` for every version. */
export function perVersion(src: string, macros: VersionMacros, where: string): Record<VersionId, string> {
  return Object.fromEntries(VERSION_IDS.map((v) => [v, resolveVersionConditionals(src, macros, v, where)])) as Record<VersionId, string>;
}

/**
 * The text of `src` for every version, with the conditionals that cannot be evaluated left out (empty lines) and
 * listed instead of thrown (resolveVersionConditionals' `opaque`). The list is the same in every version.
 */
export function perVersionOpaque(src: string, macros: VersionMacros, where: string): { texts: Record<VersionId, string>; opaque: OpaqueBlock[] } {
  // Which conditionals cannot be evaluated does not depend on the version, so the first version's list is the list.
  const opaque: OpaqueBlock[] = [];
  const texts = Object.fromEntries(
    VERSION_IDS.map((v, k) => [v, resolveVersionConditionals(src, macros, v, where, k === 0 ? opaque : [])]),
  ) as Record<VersionId, string>;
  return { texts, opaque };
}

/**
 * The text of `src` for a table that the generator emits once for every version: throws when a version
 * conditional makes it differ between versions (or when it holds a conditional that cannot be evaluated).
 */
export function sameInEveryVersion(src: string, macros: VersionMacros, where: string): string {
  const t = perVersion(src, macros, where);
  const differ = VERSION_IDS.filter((v) => t[v] !== t.us);
  if (differ.length) throw new Error(`${where}: differs in ${differ.join(', ')} (#if VERSION), but the generator writes one table for every version`);
  return t.us;
}

export { VERSION_IDS };
