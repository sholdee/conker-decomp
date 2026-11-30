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
 * VERSION_ names, == != < <= > >=, && || !, and parentheses. Anything else throws.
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
    if (/^\d+$/.test(t)) return Number(t);
    if (t === 'VERSION') return macros[version];
    const m = /^VERSION_(\w+)$/.exec(t);
    if (m && VERSION_IDS.includes(m[1].toLowerCase() as VersionId)) return macros[m[1].toLowerCase() as VersionId];
    return fail(`"${t}" is not VERSION, a VERSION_ name or an integer`);
  };
  const cmp = (): number => {
    let v = primary();
    for (let op = peek(); op && /^([=!<>]=|[<>])$/.test(op); op = peek()) {
      i++;
      const r = primary();
      v = Number(op === '==' ? v === r : op === '!=' ? v !== r : op === '<' ? v < r : op === '<=' ? v <= r : op === '>' ? v > r : v >= r);
    }
    return v;
  };
  const and = (): number => {
    let v = cmp();
    while (peek() === '&&') {
      i++;
      const r = cmp();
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
 * The text of `src` as the compiler of `version` sees it: the lines of the branches that this version does not
 * compile, and every #if, #elif, #else and #endif line, become empty lines (so line numbers stay). Other
 * directives are kept. Throws on a condition that evalCondition cannot evaluate (#ifdef and #ifndef included),
 * on an unbalanced #elif, #else or #endif, and on an #if without #endif. `where` names the text in errors.
 */
export function resolveVersionConditionals(src: string, macros: VersionMacros, version: VersionId, where: string): string {
  const lines = src.split('\n');
  // One frame per open #if: is the enclosing text active, has a branch been taken, is the current branch active.
  const stack: { outer: boolean; taken: boolean; active: boolean; seenElse: boolean; line: number }[] = [];
  const active = () => (stack.length ? stack[stack.length - 1].active : true);
  const err = (n: number, why: string): never => {
    throw new Error(`${where}:${n + 1}: ${why}`);
  };
  const cond = (n: number, expr: string) => {
    try {
      return !!evalCondition(expr, macros, version);
    } catch (e) {
      return err(n, (e as Error).message);
    }
  };
  const out = lines.map((line, n) => {
    const d = /^\s*#\s*(\w+)\b(.*)$/.exec(line);
    const kw = d?.[1];
    if (!d || !kw || !['if', 'ifdef', 'ifndef', 'elif', 'else', 'endif'].includes(kw)) return active() ? line : '';
    if (/\\\s*$/.test(line)) err(n, `a continued #${kw} line is not supported`);
    if (kw === 'ifdef' || kw === 'ifndef') err(n, `#${kw} is not a version conditional`);
    if (kw === 'if') {
      // evaluated in an inactive block too, so that a bad condition is reported in every version
      const c = cond(n, d[2]);
      const outer = active();
      const v = outer && c;
      stack.push({ outer, taken: v, active: v, seenElse: false, line: n });
    } else {
      const top = stack[stack.length - 1];
      if (!top) err(n, `#${kw} without #if`);
      if (kw === 'endif') stack.pop();
      else if (top.seenElse) err(n, `#${kw} after #else`);
      else if (kw === 'else') {
        top.seenElse = true;
        top.active = top.outer && !top.taken;
        top.taken = true;
      } else {
        // #elif: evaluated even when an earlier branch was taken, so that a bad condition is always reported
        const v = cond(n, d[2]) && top.outer;
        top.active = v && !top.taken;
        top.taken ||= v;
      }
    }
    return '';
  });
  if (stack.length) err(stack[stack.length - 1].line, '#if without #endif');
  return out.join('\n');
}

/** The text of `src` for every version. */
export function perVersion(src: string, macros: VersionMacros, where: string): Record<VersionId, string> {
  return Object.fromEntries(VERSION_IDS.map((v) => [v, resolveVersionConditionals(src, macros, v, where)])) as Record<VersionId, string>;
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
