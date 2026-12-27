// Generates src/gen/* from the decomp, so names and addresses have one source of truth (the C).
//   names.ts        enums from the headers (enum CharacterType, enum LevelId, ...)
//   scriptops.ts    the script opcode names (the opcode enums of conker/include/conker/script.h)
//   rendermodes.ts  the render mode tables of src/game/View/Views/views.c (bound to segment 8)
//   symbols.us.ts   .data addresses from the US linker map (conker/build/conker.us.map; run `make` first)
//   map.us.ts       the US symbol table for the code views (linker map + symbol_addrs.us.txt); only --map-refresh
//                   writes it, from a build of master, and no pull request commits it (CONTRIBUTING.md)
//   syms.other.ts   names and addresses from symbol_addrs.<v>.txt for the versions without a map; not committed
//                   (.gitignore): every run writes it, and so do the npm scripts and CI before they need it
//   levelscroll.ts  the texture scrolls of the level setup routines (speeds from the C, texture words by address)
//   lighttables.ts  the light callbacks and light effect tables (levellights.c, light.c) and the lab lights
//   particles.ts    the particle tables: combiner and render modes, effect kind tables, dust emitter presets, blood spray points, particle models
// Usage: npm run gen                    writes every file but map.us.ts (the MAP_FILES only with a US build)
//        node scripts/gen.ts --check    writes nothing; exits 1 when a committed file differs from what the C gives.
//                                       Without a linker map it checks the files that need none (CI does this).
//                                       It checks neither map.us.ts nor syms.other.ts.
//        node scripts/gen.ts --uncommitted   writes only the files that are not committed (syms.other.ts)
//        node scripts/gen.ts --map-refresh   writes every file, map.us.ts too; needs the US linker map. Run it on a
//                                       build of master, and commit map.us.ts in a pull request of its own.

import { readFileSync, writeFileSync, existsSync, readdirSync, statSync } from 'node:fs';
import { resolve, dirname } from 'node:path';
import { fileURLToPath } from 'node:url';
import type { VersionId } from '../src/core/versions.ts';
import { dropPortEdits, normalizeNewlines, parseVersionMacros, perVersionOpaque, VERSION_IDS, type OpaqueBlock, type VersionMacros } from './versioncond.ts';

const here = dirname(fileURLToPath(import.meta.url));
const repo = resolve(here, '../..');
const inner = resolve(repo, 'conker');
const out = resolve(here, '../src/gen');

/** Reads a file under conker/ (a path relative to it) as text. The tests pass another to feed the generator altered C. */
export type SourceReader = (file: string) => string;
export const readFromDisk: SourceReader = (file) => readFileSync(resolve(inner, file), 'utf8');

// The sources of the current run (generate() sets them).
let readRaw: SourceReader = readFromDisk;
let VERSION_MACROS: VersionMacros;
let textCache = new Map<string, string>();
let viewCache = new Map<string, FileView>();

/** The text of `file` with LF line ends (a carriage return that does not end a CRLF line throws), port edits left out. */
function readC(file: string): string {
  let t = textCache.get(file);
  if (t === undefined) textCache.set(file, (t = dropPortEdits(normalizeNewlines(readRaw(file), file), file)));
  return t;
}

/** `src` without its comments, with the newlines of a block comment kept, so that a match is on the line it is on in the file. */
const stripKeepLines = (src: string) => src.replace(/\/\*[\s\S]*?\*\//g, (c) => c.replace(/[^\n]/g, '')).replace(/\/\/.*$/gm, '');

interface FileView {
  /** The text of each version (scripts/versioncond.ts), and the same without comments. */
  texts: Record<VersionId, string>;
  stripped: Record<VersionId, string>;
  /** The conditionals that cannot be evaluated (#ifdef, another macro): empty lines in `texts`. */
  opaque: OpaqueBlock[];
  lines: string[];
}

/**
 * `file` as the compiler of each version sees it. The generator never reads a whole file: it reads parts (a table, a
 * function) of these texts with part(), fnPart() and parts(), and compares what it extracts from them in every
 * version with same(). So a version conditional elsewhere in the file, or one that does not change what it extracts,
 * does not stop it; a table defined twice, under `#if VERSION == VERSION_EU` and `#else`, is one definition in each
 * version; and a conditional that cannot be evaluated throws only when it touches a part that the generator reads.
 */
function view(file: string): FileView {
  let t = viewCache.get(file);
  if (!t) {
    const src = readC(file);
    const { texts, opaque } = perVersionOpaque(src, VERSION_MACROS, file);
    const stripped = Object.fromEntries(VERSION_IDS.map((v) => [v, stripKeepLines(texts[v])])) as Record<VersionId, string>;
    viewCache.set(file, (t = { texts, stripped, opaque, lines: src.split('\n') }));
  }
  return t;
}

const lineAt = (text: string, offset: number) => {
  let n = 0;
  for (let i = text.indexOf('\n'); i >= 0 && i < offset; i = text.indexOf('\n', i + 1)) n++;
  return n;
};

/**
 * Throws when the part of `text` (a version text of `file`) at `range` (offsets; undefined: not found) touches a
 * conditional that cannot be evaluated, or when `re` (what finds the part) matches inside such a conditional: the part,
 * or another definition of it, could be there.
 */
function checkPart(file: string, text: string, range: [number, number] | undefined, re: RegExp, what: string, strip: boolean) {
  const v = view(file);
  const a = range ? lineAt(text, range[0]) : -1;
  const b = range ? lineAt(text, Math.max(range[0], range[1] - 1)) : -1;
  for (const o of v.opaque) {
    if (range && o.from <= b && o.to >= a) throw new Error(`${o.error} (in ${what})`);
    const block = v.lines.slice(o.from + 1, o.to).join('\n');
    if (new RegExp(re.source, re.flags.replace('g', '')).test(strip ? stripKeepLines(block) : block)) throw new Error(`${o.error} (it may hold ${what})`);
  }
}

/** `re` matched in version `v` of `file` (in its text without comments when `strip`): the part that the generator reads. */
function part(file: string, v: VersionId, re: RegExp, what: string, opts: { strip?: boolean; optional: true }): RegExpExecArray | undefined;
function part(file: string, v: VersionId, re: RegExp, what: string, opts?: { strip?: boolean; optional?: false }): RegExpExecArray;
function part(file: string, v: VersionId, re: RegExp, what: string, { strip = false, optional = false } = {}): RegExpExecArray | undefined {
  const text = (strip ? view(file).stripped : view(file).texts)[v];
  const m = new RegExp(re.source, re.flags.replace('g', '')).exec(text);
  checkPart(file, text, m ? [m.index, m.index + m[0].length] : undefined, re, what, strip);
  if (!m && !optional) throw new Error(`${what} not found in ${file} (${v})`);
  return m ?? undefined;
}

/** Every match of `re` in version `v` of `file` (parts that the generator reads). */
function parts(file: string, v: VersionId, re: RegExp, what: string, strip = false): RegExpExecArray[] {
  const text = (strip ? view(file).stripped : view(file).texts)[v];
  const all = [...text.matchAll(new RegExp(re.source, re.flags.includes('g') ? re.flags : `${re.flags}g`))];
  for (const m of all) checkPart(file, text, [m.index, m.index + m[0].length], re, what, strip);
  if (!all.length) checkPart(file, text, undefined, re, what, strip);
  return all;
}

/**
 * The body of the C function whose definition `head` matches (up to and with its `{`) in version `v` of `file`: the
 * text between its braces. Undefined when `head` does not match and `optional` is set.
 */
function fnPart(file: string, v: VersionId, head: RegExp, what: string, opts: { strip?: boolean; optional: true }): string | undefined;
function fnPart(file: string, v: VersionId, head: RegExp, what: string, opts?: { strip?: boolean; optional?: false }): string;
function fnPart(file: string, v: VersionId, head: RegExp, what: string, { strip = false, optional = false } = {}): string | undefined {
  const text = (strip ? view(file).stripped : view(file).texts)[v];
  const m = new RegExp(head.source, head.flags.replace('g', '')).exec(text);
  if (!m) {
    checkPart(file, text, undefined, head, what, strip);
    if (optional) return undefined;
    throw new Error(`${what} not found in ${file} (${v})`);
  }
  let depth = 0;
  for (let i = m.index + m[0].length - 1; i < text.length; i++) {
    if (text[i] === '{') depth++;
    else if (text[i] === '}' && --depth === 0) {
      checkPart(file, text, [m.index, i + 1], head, what, strip);
      return text.slice(m.index + m[0].length, i);
    }
  }
  throw new Error(`${what}: no closing brace in ${file} (${v})`);
}

const differIn = (what: string, differ: VersionId[]) =>
  new Error(`${what}: differs in ${differ.join(', ')} (#if VERSION), but the generator writes one table for every version`);

/**
 * What `make` extracts in every version, for a table that the generator writes once for every version: throws, naming
 * `what`, when a version gives another value (compared as JSON). A version conditional that does not change it is ignored.
 */
function same<T>(what: string, make: (v: VersionId) => T): T {
  const vals = VERSION_IDS.map(make);
  const keys = vals.map((x) => JSON.stringify(x));
  const differ = VERSION_IDS.filter((_, k) => keys[k] !== keys[0]);
  if (differ.length) throw differIn(what, differ);
  return vals[0];
}

/** `re` matched in the text of each version of `file`; throws where it does not match. */
function matchEach(file: string, re: RegExp, what: string): Record<VersionId, RegExpExecArray> {
  return Object.fromEntries(VERSION_IDS.map((v) => [v, part(file, v, re, what)])) as Record<VersionId, RegExpExecArray>;
}

/** `re` matched in every version of `file`, for a table written once for every version: throws when the match differs. */
function matchSame(file: string, re: RegExp, what: string): RegExpExecArray {
  const m = matchEach(file, re, what);
  same(`${file} (${what})`, (v) => m[v][0]);
  return m.us;
}

// The C files under conker/src, so that the generator finds a table or a function by its definition and not by a
// path that tools/mvfile.py would have to change.
const C_FILES: string[] = []; // paths under conker/
{
  const walk = (dir: string) => {
    for (const e of readdirSync(dir, { withFileTypes: true })) {
      const p = resolve(dir, e.name);
      if (e.isDirectory()) walk(p);
      else if (e.name.endsWith('.c')) C_FILES.push(p.slice(inner.length + 1));
    }
  };
  walk(resolve(inner, 'src'));
  C_FILES.sort();
}

/** A definition of `name` at file scope: `<type> name[...]... =` (data) or `<type> name(<args>)` not followed by `;` (a function). */
const defRe = (name: string) =>
  new RegExp(`^(?:[A-Za-z_][^\\n;=]*[\\s*(])?${name}\\s*(?:\\[[^\\]\\n]*\\][^=;\\n]*=|\\([^;{]*\\)\\s*(?:\\{\\s*)?$)`, 'm');

/** The files under conker/src that define `name` (defRe). */
const definingFiles = (name: string) => {
  const re = defRe(name);
  return C_FILES.filter((f) => {
    const src = readC(f);
    return src.includes(name) && re.test(src); // the includes() first: the regex is slow on a file without the name
  });
};

/** The one file under conker/src that defines `name` (a table or a function). Throws when none or several do. */
export function locateDef(name: string): string {
  const files = definingFiles(name);
  if (files.length !== 1) throw new Error(`${name}: ${files.length ? `defined in ${files.length} files (${files.join(', ')})` : 'no definition'} under conker/src`);
  return files[0];
}

/** The files of src/gen that need the US linker map. */
export const MAP_FILES = ['symbols.us.ts', 'map.us.ts', 'levelscroll.ts'] as const;
/** The files of src/gen that are not committed (.gitignore): every run that writes writes them; --check leaves them out. */
export const UNCOMMITTED = ['syms.other.ts'] as const;
/**
 * The files of src/gen that only --map-refresh writes. map.us.ts changes with every line of US C that moves, so
 * pull requests that each committed it conflicted; it is refreshed from a build of master in a pull request of its own.
 */
export const REFRESH_FILES = ['map.us.ts'] as const;

/** The files of src/gen that are not committed, made from the decomp's files (they need no linker map). */
export function generateUncommitted(read: SourceReader = readFromDisk): Record<string, string> {
  setSources(read);
  try {
    return { 'syms.other.ts': genOtherSyms() };
  } finally {
    setSources(readFromDisk);
  }
}

export interface GenOptions {
  /** Reads the decomp's files (default: from conker/). */
  read?: SourceReader;
  /** The text of the US linker map. Without it, the MAP_FILES are left out. */
  map?: string;
}

/** Every file of src/gen, by file name. */
export function generate(opts: GenOptions = {}): Record<string, string> {
  setSources(opts.read ?? readFromDisk);
  try {
    VERSION_MACROS = parseVersionMacros(readC('include/version.h'));
    const files: Record<string, string> = {
      'names.ts': genNames(),
      'scriptops.ts': genScriptOps(),
      'rendermodes.ts': genRenderModes(),
      'procs.ts': genProcs(),
    };
    if (opts.map !== undefined) Object.assign(files, genMapFiles(opts.map));
    files['syms.other.ts'] = genOtherSyms();
    files['levelscene.ts'] = genLevelScene();
    files['heldprop.ts'] = genHeldProp();
    files['lighttables.ts'] = genLightTables();
    files['particles.ts'] = genParticles();
    return files;
  } finally {
    setSources(readFromDisk); // locateDef() between runs reads the files on disk
  }
}

function setSources(read: SourceReader) {
  readRaw = read;
  textCache = new Map();
  viewCache = new Map();
}

function main() {
  const check = process.argv.includes('--check');
  if (process.argv.includes('--uncommitted')) {
    for (const [name, text] of Object.entries(generateUncommitted())) writeFileSync(resolve(out, name), text);
    return;
  }
  const refresh = process.argv.includes('--map-refresh');
  const mapPath = process.env.CONKER_MAP ?? resolve(inner, 'build/conker.us.map');
  let map: string | undefined;
  if (existsSync(mapPath)) {
    map = readFileSync(mapPath, 'utf8');
    checkMapFresh(mapPath, map);
  } else if (refresh) {
    console.error(`no ${mapPath}: --map-refresh needs the US linker map (build master first)`);
    process.exitCode = 1;
    return;
  } else console.warn(`no ${mapPath}; ${check ? 'did not check' : 'kept the existing'} ${MAP_FILES.join(', ')}`);
  const files = generate({ map });
  if (!refresh) for (const name of REFRESH_FILES) delete files[name];
  if (!check) {
    for (const [name, text] of Object.entries(files)) writeFileSync(resolve(out, name), text);
    console.log('generated', out, refresh ? '(map.us.ts too)' : '(not map.us.ts: --map-refresh writes it)');
    return;
  }
  for (const name of UNCOMMITTED) delete files[name];
  let stale = 0;
  for (const [name, text] of Object.entries(files)) {
    const path = resolve(out, name);
    const old = existsSync(path) ? readFileSync(path, 'utf8') : undefined;
    if (old === text) continue;
    stale++;
    const a = old?.split('\n') ?? [];
    const b = text.split('\n');
    let line = 0;
    while (line < a.length && line < b.length && a[line] === b[line]) line++;
    console.error(old === undefined ? `src/gen/${name}: missing` : `src/gen/${name}:${line + 1}: differs from what scripts/gen.ts makes`);
  }
  if (stale) {
    console.error(`${stale} generated file(s) out of date: run \`npm run gen\` in viewer/ and commit src/gen.`);
    process.exitCode = 1;
  } else console.log(`src/gen is up to date (${Object.keys(files).length} files checked)`);
}

/**
 * Parses `enum <name> { ... };` from a C header for every version: explicit `= value` and implicit increments,
 * after the version conditionals inside the enum are resolved (scripts/versioncond.ts; any other conditional throws).
 */
function parseEnum(file: string, name: string): Record<VersionId, [number, string][]> {
  const m = matchEach(file, new RegExp(`enum\\s+${name}\\s*\\{([\\s\\S]*?)\\};`), `enum ${name}`);
  return Object.fromEntries(VERSION_IDS.map((v) => [v, parseEnumBody(m[v][1], name)])) as Record<VersionId, [number, string][]>;
}

function parseEnumBody(text: string, name: string): [number, string][] {
  const body = text.replace(/\/\*[\s\S]*?\*\//g, '').replace(/\/\/.*$/gm, '');
  const out: [number, string][] = [];
  let next = 0;
  for (const part of body.split(',')) {
    const t = part.trim();
    if (!t) continue;
    const mm = /^([A-Za-z_][A-Za-z0-9_]*)\s*(?:=\s*(.+))?$/.exec(t);
    if (!mm) throw new Error(`cannot parse enum item "${t}" in ${name}`);
    if (mm[2] !== undefined) next = Number(mm[2].trim());
    if (Number.isNaN(next)) throw new Error(`non-literal enum value "${t}" in ${name}`);
    out.push([next, mm[1]]);
    next++;
  }
  return out;
}

const sameItems = (a: [number, string][], b: [number, string][]) => a.length === b.length && a.every(([v, n], i) => b[i][0] === v && b[i][1] === n);

/** The versions whose items differ from the US ones. */
const differFromUs = (items: Record<VersionId, [number, string][]>) => VERSION_IDS.filter((v) => !sameItems(items[v], items.us));

/** The items of an enum that a table for every version uses: throws when a version conditional changes them. */
function enumSameInEveryVersion(file: string, name: string): [number, string][] {
  const items = parseEnum(file, name);
  const differ = differFromUs(items);
  if (differ.length) throw new Error(`enum ${name} (${file}) differs in ${differ.join(', ')}, but the generator writes one table for every version`);
  return items.us;
}

const tsRecord = (items: [number, string][], indent: string) => `{\n${items.map(([v, n]) => `${indent}  ${v}: '${n}',\n`).join('')}${indent}}`;

const ENUMS: { ts: string; file: string; name: string }[] = [
  { ts: 'CHARACTER_TYPE', file: 'include/structs.h', name: 'CharacterType' },
  { ts: 'LEVEL_ID', file: 'include/conker/game.h', name: 'LevelId' },
  { ts: 'ACTOR_TYPE', file: 'include/structs.h', name: 'ActorType' },
  { ts: 'PART_SET_ID', file: 'include/structs.h', name: 'PartSetId' },
  { ts: 'ZONE_TYPE', file: 'include/structs.h', name: 'ZoneType' },
  { ts: 'ZONE_AREA_TYPE', file: 'include/structs.h', name: 'ZoneAreaType' },
];

// An enum that is the same in every version is one table. An enum with a version conditional that changes it is
// emitted as <TS>_BY_VERSION instead, so that every user of the plain name stops compiling and has to pick the
// table of the loaded ROM's version (ex.version.id).
function genNames(): string {
  let names = '// GENERATED by scripts/gen.ts from the decomp headers. Do not edit.\n\n';
  let namesByVersion = false;
  for (const e of ENUMS) {
    const items = parseEnum(e.file, e.name);
    if (differFromUs(items).length === 0) {
      names += `/** enum ${e.name} (${e.file}), the same in every version */\nexport const ${e.ts}: Record<number, string> = ${tsRecord(items.us, '')};\n\n`;
    } else {
      namesByVersion = true;
      names += `/** enum ${e.name} (${e.file}), by version (its #if VERSION blocks differ) */\nexport const ${e.ts}_BY_VERSION: Record<VersionId, Record<number, string>> = {\n`;
      for (const v of VERSION_IDS) names += `  ${v}: ${tsRecord(items[v], '  ')},\n`;
      names += '};\n\n';
    }
  }
  if (namesByVersion) names = names.replace('\n\n', "\n\nimport type { VersionId } from '../core/versions.ts';\n\n");
  return names;
}

// Script opcode names: one enum per handler in conker/include/conker/script.h. The class of each handler is its
// index + 1 in gScriptQueryHandlers / gScriptCommandHandlers (src/game/Script/CmdTables/cmdtables.c).
function genScriptOps(): string {
  const header = 'include/conker/script.h';
  const tables = locateDef('gScriptQueryHandlers');
  const OPCODE_ENUMS: { name: string; handler: string }[] = [
    { name: 'CutsceneCmd', handler: 'script_cutsceneCommand' },
    { name: 'CutsceneQuery', handler: 'script_cutsceneQuery' },
    { name: 'ActorCmd', handler: 'script_actorCommand' },
    { name: 'ActorQuery', handler: 'script_actorQuery' },
    { name: 'ObjectCmd', handler: 'script_worldObjectCommand' },
    { name: 'ObjectQuery', handler: 'script_worldObjectQuery' },
    { name: 'ZoneCmd', handler: 'script_zoneCommand' },
    { name: 'ZoneQuery', handler: 'script_zoneQuery' },
    { name: 'TaskCmd', handler: 'script_taskCommand' },
    { name: 'TaskQuery', handler: 'script_taskQuery' },
    { name: 'StreamCmd', handler: 'script_streamCommand' },
    { name: 'StreamQuery', handler: 'script_streamQuery' },
    { name: 'ActorSoundCmd', handler: 'script_actorSoundCommand' },
    { name: 'SwarmCmd', handler: 'script_swarmCommand' },
    { name: 'SwarmQuery', handler: 'script_swarmQuery' },
    { name: 'CameraCmd', handler: 'script_cameraCommand' },
    { name: 'CameraQuery', handler: 'script_cameraQuery' },
    { name: 'MusicCmd', handler: 'script_musicCommand' },
    { name: 'MusicQuery', handler: 'script_musicQuery' },
    { name: 'TimerCmd', handler: 'script_timerCommand' },
    { name: 'TimerQuery', handler: 'script_timerQuery' },
    { name: 'MiscCmd', handler: 'script_miscCommand' },
    { name: 'MiscQuery', handler: 'script_miscQuery' },
  ];
  const table = (sym: string) => {
    const m = matchSame(tables, new RegExp(`${sym}\\[\\d+\\]\\)\\(\\) = \\{([\\s\\S]*?)\\};`), sym);
    return m[1].replace(/\/\*[\s\S]*?\*\//g, '').split(',').map((x) => x.trim()).filter(Boolean);
  };
  const handlers = { query: table('gScriptQueryHandlers'), command: table('gScriptCommandHandlers') };
  // Per version: every opcode name and its value (a name may not occur in two enums).
  const all = Object.fromEntries(VERSION_IDS.map((v) => [v, new Map<string, number>()])) as Record<VersionId, Map<string, number>>;
  let s = `// GENERATED by scripts/gen.ts from conker/${header} (the enums) and conker/${tables} (the classes). Do not edit.\n\n`;
  s += "import type { VersionId } from '../core/versions.ts';\n\n";
  s += '/** One opcode enum: the handler of `kind` for command class `cls` (bits 12-15 of the command word). */\n';
  s += "export interface ScriptOpcodeEnum {\n  cls: number;\n  kind: 'query' | 'command';\n  enumName: string;\n  handler: string;\n  /** The handler's file, under conker/. */\n  file: string;\n";
  s += '  /** The names in US, and in every version that `byVersion` does not list. */\n  names: Record<number, string>;\n';
  s += "  /** The names of each version whose enum differs from US (its #if VERSION blocks). Read them with vm.ts opcodeName. */\n";
  s += '  byVersion?: Partial<Record<VersionId, Record<number, string>>>;\n}\n\n';
  s += 'export const SCRIPT_OPCODE_ENUMS: ScriptOpcodeEnum[] = [\n';
  for (const e of OPCODE_ENUMS) {
    const kind = handlers.query.includes(e.handler) ? 'query' : handlers.command.includes(e.handler) ? 'command' : undefined;
    if (!kind) throw new Error(`${e.handler} (enum ${e.name}) is in neither handler table of ${tables}`);
    const cls = handlers[kind].indexOf(e.handler) + 1;
    const file = locateDef(e.handler);
    matchSame(file, new RegExp(`^s32 ${e.handler}\\(`, 'm'), e.handler);
    // the enum's end entry (ACTOR_CMD_END: one past its switch range) is no opcode
    const items = Object.fromEntries(
      VERSION_IDS.map((v) => [v, parseEnum(header, e.name)[v].filter(([, n]) => !/^[A-Z]+_(CMD|QUERY)_END$/.test(n))]),
    ) as Record<VersionId, [number, string][]>;
    s += `  {\n    cls: ${cls},\n    kind: '${kind}',\n    enumName: '${e.name}',\n    handler: '${e.handler}',\n    file: '${file}',\n    names: ${tsRecord(items.us, '    ')},\n`;
    const differ = differFromUs(items);
    if (differ.length) {
      s += '    byVersion: {\n';
      for (const v of differ) s += `      ${v}: ${tsRecord(items[v], '      ')},\n`;
      s += '    },\n';
    }
    s += '  },\n';
    for (const v of VERSION_IDS) {
      for (const [x, n] of items[v]) {
        if (all[v].has(n)) throw new Error(`opcode name ${n} occurs twice (${v})`);
        all[v].set(n, x);
      }
    }
  }
  // SCRIPT_OP holds only the names that have one value in every version, so that no comparison with a named opcode
  // is right for one version and wrong for another. Code that needs another name looks it up per version.
  s += '];\n\n/** Every opcode name that has the same value in every version, and its value, for code that compares an opcode with a named one. */\n';
  s += 'export const SCRIPT_OP = {\n';
  for (const [n, x] of all.us) if (VERSION_IDS.every((v) => all[v].get(n) === x)) s += `  ${n}: ${x},\n`;
  s += '} as const;\n';
  return s;
}

// Render mode tables (segment 8 of the model display lists): `Gfx NAME[24][2] = { RENDER_MODE(hi, lo), ... }`.
function genRenderModes(): string {
  const file = locateDef('gModelXluRenderModes');
  // Only the tables are read: [name, its 24 pairs as written] in every version.
  const tables = same(`${file} (the render mode tables)`, (v) =>
    parts(file, v, /^Gfx (\w+)\[24\]\[2\] = \{([\s\S]*?)\};/gm, 'a render mode table').map((m) => {
      const pairs = [...m[2].matchAll(/RENDER_MODE\((0x[0-9A-Fa-f]+),\s*(0x[0-9A-Fa-f]+)\)/g)];
      if (pairs.length !== 24) throw new Error(`${m[1]}: expected 24 RENDER_MODE entries, got ${pairs.length} (${v})`);
      return [m[1], pairs.map((p) => `[${p[1]}, ${p[2]}]`)] as const;
    }),
  );
  let s = `// GENERATED by scripts/gen.ts from conker/${file}. Do not edit.\n\n`;
  s += '/** Per table: 24 [other mode high, other mode low] pairs (one gsDPSetOtherMode each). */\n';
  s += 'export const RENDER_MODE_TABLES: Record<string, readonly (readonly [number, number])[]> = {\n';
  for (const [name, pairs] of tables) s += `  ${name}: [${pairs.join(', ')}],\n`;
  if (tables.length === 0) throw new Error(`no render mode tables found in ${file}`);
  s += '};\n';
  return s;
}

// ---- level texture scrolls ----------------------------------------------------------------------
// The level setup routines (gLevelSetupFuncs in src/game/Game/LevelInit/levelinit.c, picked by
// LevelHeader.setupCallback) register texture scrolls with flamethrower_addTexScroll(dl, texture,
// doubled, occurrence, isNew, which, speedS, speedT). The speeds are literals in the code; the texture
// argument names a .data word that holds a texture id. This copies the calls into levelscroll.ts.
interface ScrollCall {
  fn: string;
  file: string;
  which: number;
  /** The texture argument as written, and the symbol and index it reads. */
  texture: string;
  symbol: string;
  index: number;
  doubled: number;
  occurrence: number;
  speedS: number;
  speedT: number;
}
/**
 * What the generator reads of the setup routine `name` (`void name(void) { ... }`): its texture scroll calls and the
 * level setup routines it calls, the same in every version (a version conditional in the body that changes neither is
 * ignored). Undefined when no file under conker/src defines it.
 */
function setupRoutine(name: string): { calls: ScrollCall[]; callees: string[] } | undefined {
  const files = definingFiles(name);
  if (!files.length) return undefined;
  if (files.length > 1) throw new Error(`${name}: defined in ${files.join(', ')}`);
  const file = files[0];
  const num = (s: string) => Number(s.trim());
  return same(`${file} (${name})`, (v) => {
    const body = fnPart(file, v, new RegExp(`^void ${name}\\(void\\) \\{$`, 'm'), name);
    const calls: ScrollCall[] = [];
    const re = /flamethrower_addTexScroll\(gLevelDisplayLists\[(\d)\],\s*(D_[0-9A-F]{8})(?:\[(0x[0-9A-Fa-f]+|\d+)\])?,\s*(-?\w+),\s*(-?\w+),\s*(-?\w+),\s*(-?\w+),\s*(-?\w+),\s*(-?\w+)\)/g;
    for (const c of body.matchAll(re)) {
      calls.push({
        fn: name, file, which: num(c[7]), texture: c[2] + (c[3] ? `[${c[3]}]` : ''), symbol: c[2], index: c[3] ? num(c[3]) : 0,
        doubled: num(c[4]), occurrence: num(c[5]), speedS: num(c[8]), speedT: num(c[9]),
      });
      if (num(c[1]) !== num(c[7])) throw new Error(`${name}: display list ${c[1]} registered as list ${c[7]}`);
    }
    // Setup routines that call other level setup routines (level_setup28 from a shared one).
    return { calls, callees: [...body.matchAll(/\b(level_\w+)\(\);/g)].map((c) => c[1]) };
  });
}
function setupScrolls(): { names: string[]; calls: Record<number, ScrollCall[]> } {
  const file = locateDef('gLevelSetupFuncs');
  const names = parseFnTable(file, 'gLevelSetupFuncs').map((n) => n || 'NULL');
  const calls: Record<number, ScrollCall[]> = {};
  names.forEach((name, index) => {
    if (name === 'NULL') return;
    const out: ScrollCall[] = [];
    const seen = new Set<string>();
    const visit = (fn: string) => {
      if (seen.has(fn)) return;
      seen.add(fn);
      const f = setupRoutine(fn);
      if (!f) return;
      out.push(...f.calls);
      for (const c of f.callees) visit(c);
    };
    visit(name);
    if (out.length) calls[index] = out;
  });
  return { names, calls };
}

// .data symbols the extractor reads. The texture id words of
// src/game/Texture/TextureTables/texturetables.c are read relative to gLevelAssetList4, the first word of
// that data-only unit (src/runtime/tables.ts finds the unit in the other versions).
const SYMBOLS = [
  'gTextureRomSizes', 'gParticleTexInfos', 'gFixedFontTexture', 'gTextIconA8Texture', 'gScriptStartHandlers',
  'gLevelAssetList4', 'gTumblingPropTexIds', 'gCutsceneAttachTexIds', 'gAttachCashLowTexId', 'gAttachCashHighTexId', 'gTexFrameTable0', 'gTexFrameTable1', 'gBeamFrameTexIds', 'D_80090298',
  'gAttachCycleTexIds', 'D_800902D0', 'D_800902D4', 'gAttachToggleTexIds', 'D_80090324',
  'gCosTable', 'gTintPresets', 'gTintPresetSteps', 'gTintPresetAmps', 'gTintPresetTargets', 'gRandomState',
  // the particle textures (runtime/particles/textures.ts)
  'gEffectTextures', 'gTrailTexIds', 'gTrailTexture',
  // level data (formats/leveldata)
  'gSkyTextureSets', 'gLevelAssetLists', 'gGroupedObjectDefaults',
  // part sets (runtime/partsets.ts)
  'gPartSets',
];

/**
 * Parses the initializer of a function-pointer table `name[] = { f, g, NULL, ... };` from a C file. With `retail`,
 * only US and EU must agree and the table is the retail one: debug and ECTS may have other entries.
 */
function parseFnTable(file: string, name: string, retail = false): string[] {
  const parse = (v: VersionId): string[] => {
    const m = part(file, v, new RegExp(`\\b${name}\\s*\\[[^\\]]*\\][^=;\\n]*=\\s*\\{([\\s\\S]*?)\\};`), name);
    const body = m[1].replace(/\/\*[\s\S]*?\*\//g, '').replace(/\/\/.*$/gm, '');
    return body.split(',').map((s) => s.trim()).filter(Boolean).map((s) => (s === 'NULL' || s === '0' ? '' : s));
  };
  if (!retail) return same(`${file} (${name})`, parse);
  const us = parse('us');
  if (JSON.stringify(parse('eu')) !== JSON.stringify(us)) throw differIn(`${file} (${name})`, ['eu']);
  return us;
}

// Handler tables that animation data indexes (anim tables of bank 0F: states, timed events, hit reactions, scripts).
// `retail`: the debug ROM has other entries in the table (#if VERSION == VERSION_DEBUG in timedevent.c), so the
// table written is the retail one (US and EU, which must agree).
const FN_TABLES: { ts: string; name: string; retail?: true }[] = [
  { ts: 'ANIM_STATE_PROCS', name: 'gAnimStateProcs' },
  { ts: 'TIMED_EVENT_PROCS', name: 'gTimedEventProcs', retail: true },
  { ts: 'ANIM_COMMAND_PROCS', name: 'gAnimCommandProcs', retail: true },
  { ts: 'HIT_REACTION_PROCS', name: 'gHitReactionProcs', retail: true },
  { ts: 'OBJ_SCRIPT_HANDLERS', name: 'gObjScriptHandlers' },
  // ModelAttachment.handler (PartDef.handler) indexes it (runtime/attachments.ts).
  { ts: 'ATTACH_HOOKS', name: 'gAttachHooks', retail: true },
];
function genProcs(): string {
  let procs = '// GENERATED by scripts/gen.ts from the decomp sources. Do not edit.\n// Function names of handler tables, by index (\'\' = NULL).\n\n';
  for (const t of FN_TABLES) {
    const file = locateDef(t.name);
    const items = parseFnTable(file, t.name, t.retail);
    procs += `/** ${t.name} (${file})${t.retail ? ': the retail table (US and EU); debug has other entries' : ''} */\nexport const ${t.ts}: readonly string[] = [\n${items.map((s) => `  '${s}',`).join('\n')}\n];\n\n`;
  }
  return procs;
}

/** symbols.us.ts, map.us.ts and levelscroll.ts: the files that need the US linker map (its text). */
function genMapFiles(map: string): Record<(typeof MAP_FILES)[number], string> {
  const addr = (sym: string): number => {
    const m = new RegExp(`^\\s+0x([0-9a-f]+)\\s+${sym}$`, 'm').exec(map);
    if (!m) throw new Error(`${sym} not in the linker map`);
    return parseInt(m[1], 16);
  };
  const hexs = (n: number) => `0x${n.toString(16).toUpperCase()}`;
  let s = '// GENERATED by scripts/gen.ts from conker/build/conker.us.map. Do not edit.\n\n';
  s += 'export const US_SYMBOLS = {\n';
  for (const sym of SYMBOLS) s += `  ${sym}: ${hexs(addr(sym))},\n`;
  s += '} as const;\n';
  const symbols = s;

  const { names, calls } = setupScrolls();
  let t = '// GENERATED by scripts/gen.ts from conker/src/game (the level setup routines) and the US linker map. Do not edit.\n\n';
  t += '/** One flamethrower_addTexScroll call of a level setup routine. `vram` is the US address of the .data word that holds the texture id. */\n';
  t += 'export interface LevelScrollCall {\n  fn: string;\n  src: string;\n  which: number;\n  texture: string;\n  vram: number;\n  doubled: number;\n  occurrence: number;\n  speedS: number;\n  speedT: number;\n}\n\n';
  t += '/** gLevelSetupFuncs, in order (LevelHeader.setupCallback indexes it). src: src/game/Game/LevelInit/levelinit.c */\n';
  t += `export const LEVEL_SETUP_FUNCS: readonly string[] = [${names.map((n) => `'${n}'`).join(', ')}];\n\n`;
  t += '/** The texture scrolls each setup routine registers, by LevelHeader.setupCallback. */\n';
  t += 'export const LEVEL_SETUP_SCROLLS: Record<number, readonly LevelScrollCall[]> = {\n';
  for (const [k, list] of Object.entries(calls)) {
    t += `  ${k}: [\n`;
    for (const c of list) {
      const vram = addr(c.symbol) + c.index * 4;
      t += `    { fn: '${c.fn}', src: '${c.file}', which: ${c.which}, texture: '${c.texture}', vram: ${hexs(vram)}, doubled: ${c.doubled}, occurrence: ${c.occurrence}, speedS: ${c.speedS}, speedT: ${c.speedT} },\n`;
    }
    t += '  ],\n';
  }
  t += '};\n\n';

  // gTexAnims (static, src/game/Prop/TextureAnim/textureanim.c): the texture animations that
  // prop_animateTexture binds to segment 4 (and the palette to 5) of world objects.
  {
    const file = locateDef('gTexAnims');
    // Only the table is read, in every version: the rest of the file (prop_animateTexture) may differ.
    const rows = same(`${file} (gTexAnims)`, (v) => {
      const m = part(file, v, /static TexAnim gTexAnims\[(\d+)\] = \{([\s\S]*?)\n\};/, 'gTexAnims');
      const r = [...m[2].matchAll(/\{\s*(D_[0-9A-F]{8}),\s*(\d+),\s*(\d+),\s*(\w+),\s*(\d+),\s*(\d+)\s*\}/g)].map((x) => [...x]);
      if (r.length !== Number(m[1])) throw new Error(`gTexAnims: ${r.length} rows, expected ${m[1]} (${v})`);
      return r;
    });
    const levels = new Map(enumSameInEveryVersion('include/conker/game.h', 'LevelId').map(([v, n]) => [n, v]));
    t += `/** gTexAnims: { frames (US address of the s32 id list), frameCount, kind (level model index, 255 any), levelId, ticksPerFrame, pingPong }. src: ${file} */\n`;
    t += 'export interface TexAnimRow {\n  frames: number;\n  framesName: string;\n  frameCount: number;\n  kind: number;\n  levelId: number;\n  ticksPerFrame: number;\n  pingPong: number;\n}\n';
    t += 'export const TEX_ANIMS: readonly TexAnimRow[] = [\n';
    for (const r of rows) {
      const lv = r[4] === '-1' ? -1 : levels.get(r[4]);
      if (lv === undefined) throw new Error(`gTexAnims: unknown level ${r[4]}`);
      t += `  { frames: ${hexs(addr(r[1]))}, framesName: '${r[1]}', frameCount: ${r[2]}, kind: ${r[3]}, levelId: ${lv}, ticksPerFrame: ${r[5]}, pingPong: ${r[6]} },\n`;
    }
    t += '];\n';
  }
  return { 'symbols.us.ts': symbols, 'map.us.ts': genMap(map), 'levelscroll.ts': t };
}

/**
 * lighttables.ts: the light effect tables of src/game/Effects/Light/light.c, what each light callback of
 * src/game/Lighting/LevelLights/levellights.c (gLightCallbacks, run by light_runCallback on a zone's point light)
 * creates with which arguments, and the lights of level_setupLab (src/game/Level/LevelSetupLab/levelsetuplab.c).
 * The update logic itself is ported by hand in src/runtime/pointlights.ts.
 */
function genLightTables(): string {
  const num = (x: string): number => {
    const t = x.trim().replace(/f$/, '');
    const v = /^-?0x[0-9a-f]+$/i.test(t) ? parseInt(t, 16) : Number(t);
    if (!Number.isFinite(v)) throw new Error(`lighttables: not a number: ${x}`);
    return v;
  };
  // Every read below is one part of a file (a table or a function, without comments) in version v; what it extracts
  // is compared in every version with same().
  /** A numeric table `[static] const f32|s32|u8 name[n] = { ... };`. */
  const table = (file: string, v: VersionId, name: string): number[] => {
    const m = part(file, v, new RegExp(`(?:static )?const (?:f32|s32|u8) ${name}\\[(\\d+)\\] = \\{([^}]*)\\};`), name, { strip: true });
    const vals = m[2].split(',').map((x) => x.trim()).filter(Boolean).map(num);
    if (vals.length !== Number(m[1])) throw new Error(`lighttables: ${name} has ${vals.length} values, expected ${m[1]}`);
    return vals;
  };
  /** The body of a C function definition `<ret> name(<args>) {`, or undefined. */
  const body = (file: string, v: VersionId, name: string): string | undefined =>
    fnPart(file, v, new RegExp(`^[A-Za-z][\\w ]*\\*?\\s*${name}\\([^)]*\\) \\{$`, 'm'), name, { strip: true, optional: true });
  /** The values of the u8 arrays of `src` (`[static] [const] u8 name[n] = { ... };`, all literals). */
  const U8_ARRAY = (name: string, flags: string) => new RegExp(`${flags === 'm' ? '^' : ''}(?:static )?(?:const )?u8 (${name})\\[\\d+\\](?:\\[\\d+\\])? = \\{([^;]*)\\};`, flags);
  const literals = (init: string): number[] | undefined => {
    const flat = init.replace(/[{}]/g, '').split(',').map((x) => x.trim()).filter(Boolean);
    return flat.every((x) => /^(0x[0-9A-Fa-f]+|\d+)$/.test(x)) ? flat.map(num) : undefined;
  };
  const arrays = (src: string): Map<string, number[]> => {
    const out = new Map<string, number[]>();
    for (const m of src.matchAll(U8_ARRAY('\\w+', 'g'))) {
      const vals = literals(m[2]);
      if (vals) out.set(m[1], vals);
    }
    return out;
  };
  /** The file-scope u8 array `name` of `file`, or undefined. */
  const u8Array = (file: string, v: VersionId, name: string): number[] | undefined => {
    const m = part(file, v, U8_ARRAY(name, 'm'), name, { strip: true, optional: true });
    return m && literals(m[2]);
  };
  const NUMERIC = [
    'gLightFlickerPeaks', 'gLightJitterLows', 'gLightJitterMids', 'gLightJitterHighs',
    'gLightPulseBases', 'gLightPulseAmplitudes', 'gLightPulseSpeeds',
    'gLightCycleHighs', 'gLightCycleLows', 'gLightCycleStartTimes', 'gLightCycleLowTimes', 'gLightCycleRampTimes', 'gLightCycleHighTimes',
    'gLightningDecays', 'gLightningWaitMins', 'gLightningWaitRanges', 'gLightningFlashesMins', 'gLightningFlashesRanges',
    'gLightningFlashGapMins', 'gLightningFlashGapRanges', 'gLightningFlashMins', 'gLightningFlashRanges',
  ];
  const lightFile = locateDef('gLightFlickerPeaks');
  /** A numeric table, the same in every version. */
  const tableSame = (file: string, name: string) => same(`${file} (${name})`, (v) => table(file, v, name));
  let s = '// GENERATED by scripts/gen.ts from the decomp sources. Do not edit.\n\n';
  s += `/** The light effect parameter tables (${lightFile}), by name. */\n`;
  s += 'export const LIGHT_TABLES = {\n';
  for (const n of NUMERIC) s += `  ${n}: [${tableSame(lightFile, n).join(', ')}],\n`;
  s += '} as const;\n\n';

  // The light effect wrappers of light.c that take no table index (light_createPulseBase50 and the like): their payload
  // fields, a literal or a random phase.
  const wrapper = (v: VersionId, name: string): string | undefined => {
    const b = body(lightFile, v, name);
    if (!b) return undefined;
    const update = /header\.update = (-?\w+);/.exec(b);
    const kind = /\bLightPulse pulse;/.test(b) ? 'pulse' : /\bLightJitter jitter;/.test(b) ? 'jitter' : undefined;
    if (!kind || !update) return undefined;
    const fields: string[] = [];
    for (const f of b.matchAll(new RegExp(`\\b${kind}\\.(\\w+) = ([^;]+);`, 'g'))) {
      const val = f[2].trim();
      if (/^math_randomFloat\(\) \* 6\.283185482f$/.test(val)) fields.push(`${f[1]}: 'random'`);
      else fields.push(`${f[1]}: ${num(val)}`);
    }
    return `{ effect: '${kind}', update: ${num(update[1])}, ${kind}: { ${fields.join(', ')} } }`;
  };

  const levelFile = locateDef('gLightCallbacks');
  const callbacks = parseFnTable(levelFile, 'gLightCallbacks');
  const CREATORS: Record<string, { effect: string; kindArg: number; updateArg?: number; update?: number }> = {
    light_createPulse: { effect: 'pulse', kindArg: 1, update: 1 },
    light_createJitter: { effect: 'jitter', kindArg: 1, updateArg: 5 },
    light_createFlicker: { effect: 'flicker', kindArg: 2, update: 4 },
    light_createLightning: { effect: 'lightning', kindArg: 1, updateArg: 5 },
    light_createCycle: { effect: 'cycle', kindArg: 1, updateArg: 5 },
    light_createColourCycle: { effect: 'colourCycle', kindArg: 1, updateArg: 4 },
    light_createFlash: { effect: 'flash', kindArg: 1, update: 20 },
  };
  /** What callback `fn` (id `id`) makes in version v: the fields of its LIGHT_CALLBACKS row after `fn` and `call`. */
  const callbackDef = (v: VersionId, fn: string, id: number): string => {
    const b = body(levelFile, v, fn);
    if (b === undefined) throw new Error(`lighttables: ${fn} not found in ${levelFile}`);
    // Arrays a callback indexes with `id - N`: its own locals and the file's statics.
    const locals = arrays(b);
    const value = (arg: string): number => {
      const a = arg.trim();
      const ix = /^(\w+)\[id - (\d+)\]$/.exec(a);
      if (ix) {
        const arr = locals.get(ix[1]) ?? u8Array(levelFile, v, ix[1]);
        const val = arr?.[id - Number(ix[2])];
        if (val === undefined) throw new Error(`lighttables: ${fn}: cannot resolve ${a} for id ${id}`);
        return val;
      }
      const d = /^id - (\d+)$/.exec(a);
      if (d) return id - Number(d[1]);
      return num(a);
    };
    const call = /\b(light_\w+|func_\w+)\(([^;]*)\);/.exec(b);
    if (!call) throw new Error(`lighttables: ${fn}: no call`);
    const args = call[2].split(',').map((x) => x.trim());
    const c = CREATORS[call[1]];
    let def: string;
    if (c) {
      const update = c.update ?? value(args[c.updateArg!]);
      def = `effect: '${c.effect}', kind: ${value(args[c.kindArg])}, update: ${update}`;
    } else if (call[1] === 'light_createEffect') {
      const u = /header\.update = (-?\w+);/.exec(b);
      if (!u) throw new Error(`lighttables: ${fn}: no header.update`);
      def = `effect: 'effect', update: ${num(u[1])}`;
    } else if (call[1] === 'light_createEmptyEffect') {
      def = "effect: 'effect', update: -1";
    } else if (call[1] === 'light_createSizedEffect') {
      // light_updateColourAnimFollow: radius = base + scale * the blend of a colour animation (src/game/Effects/ColorAnim/coloranim.c)
      const base = /params\.base = ([^;]+);/.exec(b);
      const scale = /params\.scale = ([^;]+);/.exec(b);
      const anim = /effect_newColorAnim\((\w+), ([^,]+),/.exec(b);
      if (!base || !scale || !anim || args[2] !== '16') throw new Error(`lighttables: ${fn}: cannot read the colour animation follow`);
      def = `effect: 'follow', update: 16, follow: { base: ${num(base[1])}, scale: ${num(scale[1])}, animType: ${num(anim[1])}, animRate: ${num(anim[2])} }`;
    } else {
      const w = wrapper(v, call[1]);
      def = w ? w.slice(2, -2) : "effect: 'other'";
    }
    return `call: '${call[1]}', ${def}`;
  };
  s += `/** What light callback \`id\` (gLightCallbacks, ${levelFile}) makes for its light: the creator it calls with the arguments for that id. */\n`;
  s += 'export type LightCallbackDef =\n';
  s += "  | { fn: string; call: string; effect: 'pulse' | 'jitter' | 'flicker' | 'lightning' | 'cycle' | 'colourCycle' | 'flash'; kind: number; update: number }\n";
  s += "  | { fn: string; call: string; effect: 'pulse'; update: number; pulse: { base: number; amplitude: number; phase: number | 'random'; speed: number } }\n";
  s += "  | { fn: string; call: string; effect: 'jitter'; update: number; jitter: Record<string, number> }\n";
  s += "  | { fn: string; call: string; effect: 'effect'; update: number }\n";
  s += "  | { fn: string; call: string; effect: 'follow'; update: number; follow: { base: number; scale: number; animType: number; animRate: number } }\n";
  s += "  | { fn: string; call: string; effect: 'other' };\n";
  s += 'export const LIGHT_CALLBACKS: readonly (LightCallbackDef | null)[] = [\n';
  callbacks.forEach((fn, id) => {
    if (!fn) {
      s += '  null,\n';
      return;
    }
    s += `  /* ${id} */ { fn: '${fn}', ${same(`${levelFile} (${fn}, callback ${id})`, (v) => callbackDef(v, fn, id))} },\n`;
  });
  s += '];\n\n';

  // level_setupLab: six floating models; three get a white light that hangs under the model's sway (update 22,
  // effect_placeSwayLight in src/game/Effects/SwayObject/swayobject.c).
  {
    const file = locateDef('gLabModelPositions');
    const rows = same(`${file} (gLabModelPositions)`, (v) => {
      const pos = part(file, v, /gLabModelPositions\[(\d+)\] = \{([\s\S]*?)\};/, 'gLabModelPositions', { strip: true });
      const r = [...pos[2].matchAll(/\{([^}]*)\}/g)].map((x) => x[1].split(',').map(num));
      if (r.length !== Number(pos[1]) || r.some((x) => x.length !== 3)) throw new Error('lighttables: gLabModelPositions');
      return r;
    });
    const lit = tableSame(file, 'gLabModelLights');
    // The light and the sway draws of level_setupLab.
    const setup = same(`${file} (level_setupLab)`, (v) => {
      const b = fnPart(file, v, /^void level_setupLab\(void\) \{$/m, 'level_setupLab', { strip: true });
      const c = /light_createWithEffect\(&header, &header2, ([^,]+), ([^,]+), ([^,]+), ([^,]+), ([^,]+), ([^,]+),/.exec(b);
      const upd = /header\.update = (\w+);/.exec(b);
      if (!c || !upd) throw new Error(`lighttables: the light of ${file}`);
      // The sway parameters: rnd (0 to 1) * scale + offset, in the order the code draws them.
      const sway = [...b.matchAll(/sway\.(\w+) = (?:\(rnd \+ rnd\) \* ([\d.]+)f|rnd \* ([\d.]+)f \+ ([\d.]+)f);/g)].map((m) =>
        m[2] ? { field: m[1], scale: 2 * num(m[2]), offset: 0 } : { field: m[1], scale: num(m[3]), offset: num(m[4]) },
      );
      if (sway.length !== 6) throw new Error(`lighttables: ${file}: ${sway.length} sway parameters, expected 6`);
      return { light: c.slice(1, 7).map(num), update: num(upd[1]), sway };
    });
    // Only this function of the file is read, in every version (the file's SwayObject layout differs in debug).
    const swayFile = locateDef('effect_placeSwayLight');
    const hang = same(`${swayFile} (effect_placeSwayLight)`, (v) => {
      const place = body(swayFile, v, 'effect_placeSwayLight');
      const h = place && /math_mtxRotateRPYF\(mtx, \(\*link\)->rotX \* ([\d.]+)f, 0\.0f, \(\*link\)->rotZ \* ([\d.]+)f\);[\s\S]*math_transformPoint\(mtx, 0\.0f, (-?[\d.]+)f, 0\.0f/.exec(place);
      if (!h) throw new Error(`lighttables: effect_placeSwayLight in ${swayFile}`);
      return h.slice(1, 4).map(num);
    });
    const [radius, r, g, b, mask, disabled] = setup.light;
    s += `/** level_setupLab (${file}) and effect_placeSwayLight (${swayFile}): the models, which of them carry a light, the light, the sway draws and where the light hangs. */\n`;
    s += 'export const LAB_LIGHTS = {\n';
    s += `  positions: [${rows.map((x) => `[${x.join(', ')}]`).join(', ')}] as [number, number, number][],\n`;
    s += `  lit: [${lit.join(', ')}],\n`;
    s += `  radius: ${radius}, colour: [${r}, ${g}, ${b}] as [number, number, number], mask: ${mask}, disabled: ${disabled}, update: ${setup.update},\n`;
    s += `  sway: [${setup.sway.map((w) => `{ field: '${w.field}', scale: ${w.scale}, offset: ${w.offset} }`).join(', ')}],\n`;
    s += `  angleScale: [${hang[0]}, ${hang[1]}], hang: ${hang[2]},\n`;
    s += '};\n\n';
  }

  // The lights that follow something: the callbacks that hang a light under a world object (light_createMounted,
  // light_cbSwingOnObjectByLevel, light_cbSwingOnObject), the lamp particles (light_spawnLampParticle), the disco ball zone
  // (level_spawnDiscoBallZone, effect_updateRaySpinner) and the daylight switch at level start (light_setDaylight).
  {
    const rows = (file: string, name: string, n: number): number[][] =>
      same(`${file} (${name})`, (v) => {
        const m = part(file, v, new RegExp(`${name}\\[(\\d+)\\] = \\{([\\s\\S]*?)\\};`), name, { strip: true });
        const r = [...m[2].matchAll(/\{([^}]*)\}/g)].map((x) => x[1].split(',').map(num));
        if (r.length !== Number(m[1]) || r.some((x) => x.length !== n)) throw new Error(`lighttables: ${name}`);
        return r;
      });
    const local = (fn: string, name: string): number[] =>
      same(`${levelFile} (${fn})`, (v) => {
        const b = body(levelFile, v, fn);
        const val = b && arrays(b).get(name);
        if (!val) throw new Error(`lighttables: ${fn}: no ${name}`);
        return val;
      });
    const lit = (file: string, fn: string, read: (v: VersionId) => string | undefined, re: RegExp, what: string): number =>
      same(`${file} (${fn})`, (v) => {
        const src = read(v);
        const m = src && re.exec(src);
        if (!m) throw new Error(`lighttables: ${what}`);
        return num(m[1]);
      });
    const u8Same = (file: string, name: string) =>
      same(`${file} (${name})`, (v) => {
        const a = u8Array(file, v, name);
        if (!a) throw new Error(`lighttables: ${name} not found in ${file}`);
        return a;
      });
    const lampFile = locateDef('gLampPositions');
    const smokeFile = locateDef('particle_initLightSwingOnObject');
    // K&R: `s32 particle_initLightSwingOnObject(id, out) u8 id; LightSwing *out; {`
    const initSwing = (v: VersionId) =>
      fnPart(smokeFile, v, /^s32 particle_initLightSwingOnObject\(id, out\)\s*u8 id;\s*LightSwing \*out;\s*\{/m, 'particle_initLightSwingOnObject', { strip: true });
    const onObject = (v: VersionId) => body(levelFile, v, 'light_cbSwingOnObject');
    const rayFile = locateDef('gRaySpinnerDirections');
    const dayFile = locateDef('gDaylightOnAmbient');
    const day = u8Same(dayFile, 'gDaylightOnAmbient');
    const night = u8Same(dayFile, 'gDaylightOffAmbient');
    const dayBg = u8Same(dayFile, 'gDaylightOnBackground');
    const byLevel = local('light_cbSwingOnObjectByLevel', 'objects');
    const colours = u8Same(rayFile, 'gRaySpinnerChildColors');
    const swingInit = 'particle_initLightSwingOnObject';
    s += `/** The tables of the lights that follow something (${levelFile}, ${lightFile}, ${lampFile}, ${smokeFile}, ${rayFile}, ${dayFile}). */\n`;
    s += 'export const LIGHT_ATTACH = {\n';
    s += `  /** light_updateMounted: the point under the mount (gLightMountOffset). */\n  mountOffset: [${tableSame(lightFile, 'gLightMountOffset').join(', ')}],\n`;
    s += `  /** light_cbSwingOnObjectByLevel (callbacks 73-75): the object ids, [0] in other levels, [1] in LEVEL_THE_WINDMILL; particle_initLightSwingOnObject's offset and scale. */\n`;
    s += `  swingObjects73: [[${byLevel.slice(0, 3).join(', ')}], [${byLevel.slice(3, 6).join(', ')}]], swing73: { offset: ${lit(smokeFile, swingInit, initSwing, /out->offset = ([-\d.]+f);/, 'swing offset')}, scale: ${lit(smokeFile, swingInit, initSwing, /out->scale = ([-\d.]+f);/, 'swing scale')} },\n`;
    s += `  /** light_cbSwingOnObject (callbacks 80-85): the object ids, the offset and the scale. */\n`;
    s += `  swingObjects80: [${local('light_cbSwingOnObject', 'objects').join(', ')}], swing80: { offset: ${lit(levelFile, 'light_cbSwingOnObject', onObject, /attachment\.offset = ([-\d.]+f);/, 'offset')}, scale: ${lit(levelFile, 'light_cbSwingOnObject', onObject, /attachment\.scale = ([-\d.]+f);/, 'scale')} },\n`;
    s += `  /** light_cbLampParticleById (callbacks 51-54): the lamp kinds. */\n  lampKinds51: [${local('light_cbLampParticleById', 'kinds').join(', ')}],\n`;
    s += `  /** light_spawnLampParticle: the lamp position and size by kind (gLampPositions, gLampSizes). */\n`;
    s += `  lampPositions: [${rows(lampFile, 'gLampPositions', 3).map((r) => `[${r.join(', ')}]`).join(', ')}] as [number, number, number][],\n`;
    s += `  lampSizes: [${tableSame(lampFile, 'gLampSizes').join(', ')}],\n`;
    s += `  /** effect_updateRaySpinner: the six ray directions (gRaySpinnerDirections) and level_spawnDiscoBallZone's light colours (gRaySpinnerChildColors). */\n`;
    s += `  rayDirections: [${rows(rayFile, 'gRaySpinnerDirections', 3).map((r) => `[${r.join(', ')}]`).join(', ')}] as [number, number, number][],\n`;
    s += `  rayColours: [${Array.from({ length: colours.length / 3 }, (_, i) => `[${colours.slice(i * 3, i * 3 + 3).join(', ')}]`).join(', ')}] as [number, number, number][],\n`;
    s += `  /** light_setDaylight: gAmbientColour with the daylight on and off, and the level's background colour with it on. */\n`;
    s += `  daylightOnAmbient: [${day.join(', ')}] as [number, number, number], daylightOffAmbient: [${night.join(', ')}] as [number, number, number],\n`;
    s += `  daylightOnBackground: [${dayBg.join(', ')}] as [number, number, number],\n`;
    s += '};\n';
  }
  return s;
}

/**
 * particles.ts: the tables of the particle code (src/runtime/particles/): the combiner and render mode tables of
 * src/game/Particle/QuadParticle/quadparticle.c (particle_setCombineMode, gEffectRenderModes), the per effect kind
 * tables of src/game/Particle/Steam/steam.c and the dust emitter presets of
 * src/game/Particle/DustEmitter/dustemitter.c, the blood spray points of src/game/Effects/BloodSpray/bloodspray.c
 * the particle model ids of src/game/Particle/ParticleModelIds/particlemodelids.c and the TextureDescs of gEffectAnimTextures
 * (src/game/Effects/ObjectList/objectlist.c). The logic is ported by hand.
 */
function genParticles(): string {
  const num = (x: string): number => {
    const t = x.trim().replace(/f$/, '');
    const v = /^-?0x[0-9a-f]+$/i.test(t) ? parseInt(t, 16) : Number(t);
    if (!Number.isFinite(v)) throw new Error(`particles: not a number: ${x}`);
    return v;
  };
  /** The flattened literals of `[static] [const] <type> name[n]... = { ... };` in version v, with its declared count. */
  const table = (name: string, type: string, count: number, v: VersionId): number[] => {
    const file = locateDef(name);
    const m = part(file, v, new RegExp(`^(?:static )?(?:const )?${type} ${name}((?:\\[\\d*\\])+) = \\{([\\s\\S]*?)\\};`, 'm'), name, { strip: true });
    const vals = m[2].replace(/[{}]/g, ' ').split(',').map((x) => x.trim()).filter(Boolean).map(num);
    if (vals.length !== count) throw new Error(`particles: ${name} has ${vals.length} values, expected ${count}`);
    return vals;
  };
  const tbl = (name: string, type: string, count: number) => same(`${locateDef(name)} (${name})`, (v) => table(name, type, count, v));
  const rows = (vals: number[], n: number) => Array.from({ length: vals.length / n }, (_, i) => vals.slice(i * n, i * n + n));
  const combine = rows(tbl('gCombineModes', 'u8', 92 * 16), 16);
  // gEffectRenderModes grew (ECTS 24 pairs, debug 27, US and EU 28). The generator writes US's table once: every other
  // version must hold its first pairs, and never indexes past its own end.
  const renderModePairs: Record<VersionId, number> = { us: 28, eu: 28, debug: 27, ects: 24 };
  const renderModeVals = (v: VersionId) => table('gEffectRenderModes', 'RenderModePair', renderModePairs[v] * 2, v);
  for (const v of VERSION_IDS) {
    if (JSON.stringify(renderModeVals(v)) !== JSON.stringify(renderModeVals('us').slice(0, renderModePairs[v] * 2))) throw differIn(`${locateDef('gEffectRenderModes')} (gEffectRenderModes)`, [v]);
  }
  const renderModes = rows(renderModeVals('us'), 2);
  const hex = (x: number) => `0x${(x >>> 0).toString(16).toUpperCase().padStart(8, '0')}`;
  let s = '// GENERATED by scripts/gen.ts from conker/src (quadparticle.c, steam.c, dustemitter.c, bloodspray.c, particlemodelids.c, objectlist.c, acostable.c, mathutil.c, dripdata.c). Do not edit.\n\n';
  s += '/** gCombineModes: per combiner, the a, b, c, d inputs of cycle 0 colour, cycle 0 alpha, cycle 1 colour, cycle 1 alpha\n';
  s += ' *  (particle_setCombineMode packs them into gDPSetCombine). */\n';
  s += `export const COMBINE_MODES: readonly (readonly number[])[] = [\n${combine.map((r) => `  [${r.join(', ')}],`).join('\n')}\n];\n\n`;
  s += '/** gEffectRenderModes: [cycle1, cycle2] other mode low words, ORed together with 4 (G_ZS_PRIM) by the particle draws. */\n';
  s += `export const EFFECT_RENDER_MODES: readonly (readonly [number, number])[] = [\n${renderModes.map((r) => `  [${hex(r[0])}, ${hex(r[1])}],`).join('\n')}\n];\n\n`;
  const kinds: [string, string, string, number][] = [
    ['gKindSpriteTextures', 'u8', 'KIND_SPRITE_TEXTURES', 13],
    ['gKindPlainTextures', 'u8', 'KIND_PLAIN_TEXTURES', 13],
    ['D_800AB330', 'u8', 'KIND_FLAG_A', 13],
    ['gKindSplashTextures', 'u8', 'KIND_SPLASH_TEXTURES', 13],
    ['D_800AB404', 'u8', 'KIND_FLAG_B', 13],
  ];
  s += '/** Per effect kind (0..12), steam.c. KIND_FLAG_A is D_800AB330, KIND_FLAG_B is D_800AB404. */\n';
  for (const [name, type, out, n] of kinds) s += `export const ${out} = [${tbl(name, type, n).join(', ')}] as const; // ${name}\n`;
  s += `export const KIND_COLORS: readonly (readonly [number, number, number])[] = [${rows(tbl('gKindColors', 'Color24', 13 * 3), 3).map((r) => `[${r.join(', ')}]`).join(', ')}]; // gKindColors\n\n`;
  const dust: [string, string, string, number][] = [
    ['gDustPresetOffsets', 'Vec3f', 'offsets', 12],
    ['gDustPresetBones', 'u8', 'bones', 4],
    ['gDustPresetRateBases', 'f32', 'rateBases', 4],
    ['gDustPresetRateRandoms', 'f32', 'rateRandoms', 4],
    ['gDustPresetGravityBases', 'f32', 'gravityBases', 4],
    ['gDustPresetGravityRandoms', 'f32', 'gravityRandoms', 4],
    ['gDustPresetLifetimeBases', 's16', 'lifetimeBases', 4],
    ['gDustPresetLifetimeRandoms', 's16', 'lifetimeRandoms', 4],
    ['gDustPresetSizeBases', 'f32', 'sizeBases', 4],
    ['gDustPresetSizeRandoms', 'f32', 'sizeRandoms', 4],
    ['D_800A80D4', 'f32', 'landChances', 4],
    ['gDustPresetKinds', 'u8', 'kinds', 4],
  ];
  s += '/** The dust emitter presets of particle_startObjDustEmitter (dustemitter.c), by preset (0 Conker, 1 rock man,\n';
  s += ' *  2 SHC soldier, 3 cow). offsets is 4 Vec3f, flattened. landChances is D_800A80D4. */\n';
  s += 'export const DUST_PRESETS = {\n';
  for (const [name, type, key, n] of dust) s += `  ${key}: [${tbl(name, type, n).join(', ')}], // ${name}\n`;
  s += '} as const;\n\n';
  // BloodBonePoint: bone, pad1[3] ({ 0 }: one literal), from, to.
  const blood = rows(tbl('gBloodBonePoints', 'BloodBonePoint', 27 * 8), 8);
  s += '/** gBloodBonePoints (bloodspray.c): per blood_sprayFromBone type, the bone matrix and the two points in its space,\n';
  s += ' *  [bone, fromX, fromY, fromZ, toX, toY, toZ]. */\n';
  s += `export const BLOOD_BONE_POINTS: readonly (readonly number[])[] = [\n${blood.map((r) => `  [${[r[0], ...r.slice(2)].join(', ')}],`).join('\n')}\n];\n`;
  s += '\n';
  s += '/** gParticleModelIds (particlemodelids.c): the bank 09 model (US numbering) of each particle model (particle_loadModel). */\n';
  // the debug build numbers the bank 09 models otherwise (particlemodelids.c): the viewer writes the US numbering, which EU shares
  const modelIds = (v: VersionId) => table('gParticleModelIds', 's32', 233, v);
  if (JSON.stringify(modelIds('eu')) !== JSON.stringify(modelIds('us'))) throw differIn(`${locateDef('gParticleModelIds')} (gParticleModelIds)`, ['eu']);
  s += `export const PARTICLE_MODEL_IDS = [${modelIds('us').join(', ')}] as const;\n`;
  // gEffectAnimTextures (objectlist.c): `&D_<vram>` TextureDescs of texturetables.c, or NULL. The name gives the US VRAM.
  const anims = same('objectlist.c (gEffectAnimTextures)', (v) => {
    const m = part(locateDef('gEffectAnimTextures'), v, /^TextureDesc \*gEffectAnimTextures\[\] = \{([\s\S]*?)\};/m, 'gEffectAnimTextures', { strip: true });
    return m[1].split(',').map((x) => x.trim()).filter(Boolean).map((x) => {
      if (x === 'NULL') return 0;
      const d = /^&D_([0-9A-F]{8})$/.exec(x);
      if (!d) throw new Error(`particles: gEffectAnimTextures entry ${x} is not &D_<vram> or NULL`);
      return parseInt(d[1], 16);
    });
  });
  s += '\n/** gEffectAnimTextures (objectlist.c): the US VRAM of the texturetables.c TextureDesc of each entry (0: NULL), the\n';
  s += ' *  texture table of the style particles, the billboards and the beams (StyleParticle.texture, animIndex). */\n';
  s += `export const EFFECT_ANIM_TEXTURES = [${anims.map(hex).join(', ')}] as const;\n`;
  s += '\n/** The arc cosine tables of math_acosFixedAbs (acostable.c): acos(x) of an s16 x in steps of 512 from 0, of 32 from\n';
  s += ' *  30720 and of 8 from 32736 (0x8000 = pi / 2). */\n';
  // gColourPalettes (mathutil.c): declared [9 * 12].
  const palettes = same('mathutil.c (gColourPalettes)', (v) => {
    const m = part(locateDef('gColourPalettes'), v, /^static u8 gColourPalettes\[9 \* 12\] = \{([\s\S]*?)\};/m, 'gColourPalettes', { strip: true });
    const vals = m[1].split(',').map((x) => x.trim()).filter(Boolean).map(num);
    if (vals.length !== 108) throw new Error(`particles: gColourPalettes has ${vals.length} values, expected 108`);
    return vals;
  });
  s += '\n/** gColourPalettes (mathutil.c): nine palettes of four RGB colours (math_pickPaletteColour). */\n';
  s += `export const COLOUR_PALETTES: readonly (readonly number[])[] = [\n${rows(palettes, 12).map((r) => `  [${r.join(', ')}],`).join('\n')}\n];\n`;
  // dripdata.c: the drop kinds, the emitter kinds and their bone points (BoneMount: offset, bone).
  const dropKinds = rows(tbl('gDropKinds', 'DropKind', 2 * 6), 6);
  const emitterKinds = same('dripdata.c (gDripEmitterKinds)', (v) => {
    const m = part(locateDef('gDripEmitterKinds'), v, /^EmitterKind gDripEmitterKinds\[\] = \{([\s\S]*?)\};/m, 'gDripEmitterKinds', { strip: true });
    const r = [...m[1].matchAll(/\{([^}]*)\}/g)].map((x) => x[1].split(',').map((y) => y.trim()));
    if (r.length !== 4 || r.some((x) => x.length !== 7)) throw new Error('particles: gDripEmitterKinds is not 4 rows of 7');
    return r;
  });
  s += '\n/** gDropKinds (dripdata.c): lifeMin, lifeRange, baseWidth, baseHeight, wobbleWidth, wobbleHeight. */\n';
  s += `export const DROP_KINDS = [\n${dropKinds.map((r) => `  { lifeMin: ${r[0]}, lifeRange: ${r[1]}, baseWidth: ${r[2]}, baseHeight: ${r[3]}, wobbleWidth: ${r[4]}, wobbleHeight: ${r[5]} },`).join('\n')}\n] as const;\n`;
  s += '/** gDripEmitterKinds (dripdata.c), by ActorLink.kind: the drop kind, the bone points ([x, y, z, bone]) where drops hang,\n';
  s += ' *  the drops a unit of gFrameDelta, the most that hang and the hold time (holdMin + 0..holdRange ticks). */\n';
  s += 'export const DRIP_EMITTER_KINDS: readonly { dropKind: number; numMounts: number; mounts: readonly (readonly number[])[]; rate: number; maxDrops: number; holdMin: number; holdRange: number }[] = [\n';
  for (const r of emitterKinds) {
    const name = r[2];
    const n = same(`dripdata.c (${name})`, (v) => Number(part(locateDef(name), v, new RegExp(`static const BoneMount ${name}\\[(\\d+)\\]`), name)[1]));
    const mounts = rows(tbl(name, 'BoneMount', n * 4), 4);
    s += `  {\n    dropKind: ${num(r[0])}, numMounts: ${num(r[1])}, rate: ${num(r[3])}, maxDrops: ${num(r[4])}, holdMin: ${num(r[5])}, holdRange: ${num(r[6])},\n`;
    s += `    mounts: [${mounts.map((m) => `[${m.join(', ')}]`).join(', ')}], // ${name}\n  },\n`;
  }
  s += '];\n';
  s += `export const ACOS_TABLES = {\n  coarse: [${tbl('gAcosTableCoarse', 'u16', 61).join(', ')}],\n  medium: [${tbl('gAcosTableMedium', 'u16', 64).join(', ')}],\n  fine: [${tbl('gAcosTableFine', 'u16', 4).join(', ')}],\n} as const;\n`;
  return s;
}

/**
 * levelscene.ts: code constants of the level scene assembly (src/formats/level/): the fog presets of
 * src/game/Env/Fog/fog.c, the behaviour table of src/game/Level/ObjectTables/objecttables.c and the
 * character type rows of src/game/Player/SpawnPoint/spawnpoint.c (player_getBaseCharacterType).
 */
function genLevelScene(): string {
  const strip = (s: string) => s.replace(/\/\*[\s\S]*?\*\//g, '').replace(/\/\/.*$/gm, '');
  let s = '// GENERATED by scripts/gen.ts from the decomp sources. Do not edit.\n\n';
  {
    const file = locateDef('gFogPresets');
    const rows = same(`${file} (gFogPresets)`, (v) => {
      const m = part(file, v, /static FogPreset gFogPresets\[(\d+)\] = \{([\s\S]*?)\n\};/, 'gFogPresets');
      const r = [...strip(m[2]).matchAll(/\{\s*\{([^}]*)\},([^}]*)\}/g)].map((x) => ({
        colour: x[1].split(',').map((y) => Number(y.trim())),
        rest: x[2].split(',').map((y) => y.trim()).filter(Boolean).map(Number),
      }));
      if (r.length !== Number(m[1]) || r.some((x) => x.colour.length !== 4 || x.rest.length !== 6 || [...x.colour, ...x.rest].some(Number.isNaN)))
        throw new Error(`gFogPresets: cannot parse the ${m[1]} rows (${v})`);
      return r;
    });
    s += `/** gFogPresets (static, ${file}): colour, fogStart, unk6, fogEnd, unkA, nearPlane, farPlane. Row 0 is filled from the level header by env_initFog. */\n`;
    s += 'export interface FogPresetRow {\n  colour: readonly [number, number, number, number];\n  fogStart: number;\n  unk6: number;\n  fogEnd: number;\n  unkA: number;\n  nearPlane: number;\n  farPlane: number;\n}\n';
    s += 'export const FOG_PRESETS: readonly FogPresetRow[] = [\n';
    for (const r of rows) {
      const [a, b, c, d, e, f] = r.rest;
      s += `  { colour: [${r.colour.join(', ')}], fogStart: ${a}, unk6: ${b}, fogEnd: ${c}, unkA: ${d}, nearPlane: ${e}, farPlane: ${f} },\n`;
    }
    s += '];\n\n';
  }
  {
    const file = locateDef('gObjectBehaviors');
    // US and EU must agree (the retail table); debug has no behaviour 86 (its 87 and 88 are 86 and 87), so the
    // table is also written by version.
    const byVersion = Object.fromEntries(VERSION_IDS.map((v) => {
      const m = part(file, v, /ObjectBehavior gObjectBehaviors\[(\d+)\] = \{([\s\S]*?)\n\};/, 'gObjectBehaviors');
      const r = [...strip(m[2]).matchAll(/\{\s*(\w+),\s*(\w+),\s*(\w+)\s*\}/g)].map((x) => [x[1], x[2], x[3]]);
      if (r.length !== Number(m[1])) throw new Error(`gObjectBehaviors: ${r.length} rows, expected ${m[1]} (${v})`);
      return [v, r];
    })) as Record<VersionId, string[][]>;
    if (JSON.stringify(byVersion.eu) !== JSON.stringify(byVersion.us)) throw differIn(`${file} (gObjectBehaviors)`, ['eu']);
    const fn = (x: string) => (x === 'NULL' || x === '0' ? '' : x);
    const table = (rows: string[][], ind: string) => rows.map(([a, b, c]) => `${ind}{ moveProc: '${fn(a)}', onContact: '${fn(b)}', contactNonPlayers: ${Number(c)} },`).join('\n');
    s += 'export interface ObjectBehaviorRow {\n  moveProc: string;\n  onContact: string;\n  contactNonPlayers: number;\n}\n';
    s += `/** gObjectBehaviors (${file}), by ObjectSpawn.behavior.index: moveProc, onContact, contactNonPlayers ('' = NULL). */\n`;
    s += `export const OBJECT_BEHAVIORS: readonly ObjectBehaviorRow[] = [\n${table(byVersion.us, '  ')}\n];\n`;
    s += `/** The same table in each version (debug has no behaviour 86: its 87 and 88 are 86 and 87). */\n`;
    s += `export const OBJECT_BEHAVIORS_BY_VERSION: Readonly<Record<'us' | 'eu' | 'debug' | 'ects', readonly ObjectBehaviorRow[]>> = {\n`;
    for (const v of VERSION_IDS) s += `  ${v}: [\n${table(byVersion[v], '    ')}\n  ],\n`;
    s += '};\n\n';
  }
  const types = new Map(enumSameInEveryVersion('include/structs.h', 'CharacterType').map(([v, n]) => [n, v]));
  const ids = (init: string) => strip(init).split(',').map((x) => x.trim()).filter(Boolean).map((x) => (/^(0x[0-9A-Fa-f]+|\d+)$/.test(x) ? Number(x) : types.get(x)));
  {
    // Only the tables are read (player_getBaseCharacterType differs in debug): the pointer table, the lengths and each
    // row, in each version. Debug (and so ECTS's text) has an 8th row, so the tables are written by version; the
    // retail table (US and EU, which must agree) is also written alone.
    const file = locateDef('gCharacterTypeGroups');
    // US and EU must agree (the retail table); debug and ECTS may differ. Each part is compared before the next one
    // reads it: the pointer table, then the lengths, then each row.
    const retailSame = <T>(what: string, make: (v: VersionId) => T): Record<VersionId, T> => {
      const vals = Object.fromEntries(VERSION_IDS.map((v) => [v, make(v)])) as Record<VersionId, T>;
      if (JSON.stringify(vals.eu) !== JSON.stringify(vals.us)) throw differIn(`${file} (${what})`, ['eu']);
      return vals;
    };
    const names = retailSame('gCharacterTypeGroups', (v) => {
      const m = part(file, v, /gCharacterTypeGroups\[(\d*)\] = \{([^}]*)\}/, 'gCharacterTypeGroups');
      const n = m[2].split(',').map((x) => x.trim()).filter(Boolean);
      if (m[1] !== '' && n.length !== Number(m[1])) throw new Error(`gCharacterTypeGroups: ${n.length} rows, expected ${m[1]} (${v})`);
      return n;
    });
    const lengths = retailSame('gCharacterTypeGroupLengths', (v) =>
      part(file, v, /gCharacterTypeGroupLengths\[\d*\] = \{([^}]*)\}/, 'gCharacterTypeGroupLengths')[1].split(',').map((x) => Number(x.trim())),
    );
    const byVersion = Object.fromEntries(VERSION_IDS.map((v) => [v, [] as number[][]])) as Record<VersionId, number[][]>;
    for (const name of new Set(VERSION_IDS.flatMap((v) => names[v]))) {
      const row = retailSame(name, (v) => (names[v].includes(name) ? ids(part(file, v, new RegExp(`const u8 ${name}\\[\\] = \\{([^}]*)\\}`), name)[1]) : null));
      for (const v of VERSION_IDS) {
        const i = names[v].indexOf(name);
        if (i < 0) continue;
        const r = row[v]!;
        if (r.some((x) => x === undefined) || r.length !== lengths[v][i]) throw new Error(`${name}: cannot resolve its ${lengths[v][i]} ids (${v})`);
        byVersion[v][i] = r as number[];
      }
    }
    const retail = byVersion.us;
    const table = (rows: number[][], ind: string) => rows.map((r) => `${ind}[${r.map((x) => `0x${x.toString(16).toUpperCase()}`).join(', ')}],`).join('\n');
    s += `/** gCharacterTypeGroups (${file}): player_getBaseCharacterType maps a model to the first id of its row (the bank 02 clip owner). */\n`;
    s += `export const CHARACTER_TYPE_GROUPS: readonly (readonly number[])[] = [\n${table(retail, '  ')}\n];\n`;
    s += `/** The same rows in each version (debug has an 8th row, {MODEL_BUGA_THE_KNUT, 0x68}, after the Tediz row). */\n`;
    s += `export const CHARACTER_TYPE_GROUPS_BY_VERSION: Readonly<Record<'us' | 'eu' | 'debug' | 'ects', readonly (readonly number[])[]>> = {\n`;
    for (const v of VERSION_IDS) s += `  ${v}: [\n${table(byVersion[v], '    ')}\n  ],\n`;
    s += '};\n';
  }
  {
    // gSubModelLists: per ModelDef.subModelList, the model's ids (subModelCount LODs, then extraModelCount models).
    const file = locateDef('gSubModelLists');
    const rows = same(`${file} (gSubModelLists)`, (v) => {
      const ptrs = part(file, v, /gSubModelLists\[(\d+)\] = \{([^}]*)\}/, 'gSubModelLists', { strip: true });
      const r = ptrs[2].split(',').map((x) => x.trim()).filter(Boolean).map((name) => {
        if (name === 'NULL') return null;
        const row = ids(part(file, v, new RegExp(`const u8 ${name}\\[\\d+\\] = \\{([^}]*)\\}`), name, { strip: true })[1]);
        if (row.some((x) => x === undefined)) throw new Error(`${name}: cannot resolve its ids (${v})`);
        return row as number[];
      });
      if (r.length !== Number(ptrs[1])) throw new Error(`gSubModelLists: ${r.length} rows, expected ${ptrs[1]} (${v})`);
      return r;
    });
    s += `/** gSubModelLists (${file}): per ModelDef.subModelList, Actor.modelIds (the LODs first; actor_selectLod). */\n`;
    s += `export const SUB_MODEL_LISTS: readonly (readonly number[] | null)[] = [\n${rows.map((r) => (r ? `  [${r.map((x) => `0x${x.toString(16).toUpperCase()}`).join(', ')}],` : '  null,')).join('\n')}\n];\n`;
  }
  return s;
}

/**
 * heldprop.ts: the choices of attach_hookHeldProp (src/game/Attach/Attachment/attachment.c, gAttachHooks[5]), the
 * hook that picks a held prop's animation (and for some models its bone and parent set) from its owner's model and
 * anim id. The C switch is copied as it stands and only re-spelled for TypeScript: `->` becomes `.`, float literals
 * lose their `f`, MODEL_ names become their enum CharacterType values and ATTACH_MODEL_ names their US enum
 * AttachModelId values (include/attachmodel.h: the viewer gives the hook US bank 09 ids in every version, through
 * formats/anim/instance.ts usBank09Id), `return 1` (the hook removes the attachment) returns `remove: true`, and the texture
 * words D_800902D0 / D_800902D4 become their names (the caller reads them). The switch is copied for every version: a
 * version whose #if VERSION blocks change it gets a function of its own, and heldPropChoice picks it by version. What
 * follows the switch in the C (anim_play, the frame copy from the owner) is in runtime/attachments.ts.
 */
/** The switch of attach_hookHeldProp in version v, translated (genHeldProp). */
function heldPropSwitch(file: string, v: VersionId, types: Map<string, number>, attachModels: Map<string, number>): string {
  const body = fnPart(file, v, /^s32 attach_hookHeldProp\(ModelAttachment \*att, Actor \*owner\) \{$/m, 'attach_hookHeldProp');
  const start = body.indexOf('    switch (owner->character_type) {');
  const end = body.indexOf('    if (animId != -1) {');
  if (start < 0 || end < start) throw new Error(`attach_hookHeldProp: the switch on owner->character_type was not found (${v})`);
  const sw = body
    .slice(start, end)
    .replace(/\/\*[\s\S]*?\*\//g, '')
    .replace(/\/\/.*$/gm, '')
    .replace(/[ \t]+$/gm, '')
    .replace(/^ {4}/gm, '')
    .replace(/\b(owner|att)->/g, '$1.')
    .replace(/owner\.taskint\[(\d)\]/g, 'owner.taskint$1')
    .replace(/(\d+\.\d+)f\b/g, '$1')
    .replace(/\breturn 1;/g, 'return { animId, syncAll, remove: true };')
    .replace(/\bFALSE\b/g, 'false')
    .replace(/\bTRUE\b/g, 'true')
    .replace(/\b(D_800902D[04])\b/g, "'$1'")
    .replace(/\bATTACH_MODEL_\w+\b/g, (n) => {
      const id = attachModels.get(n);
      if (id === undefined) throw new Error(`attach_hookHeldProp: unknown ${n} (${v})`);
      return `0x${id.toString(16).toUpperCase()} /* ${n} */`;
    })
    .replace(/\bMODEL_[A-Z0-9_]+\b/g, (n) => {
      const id = types.get(n);
      if (id === undefined) throw new Error(`attach_hookHeldProp: unknown ${n} (${v})`);
      return `0x${id.toString(16).toUpperCase()} /* ${n} */`;
    });
  // Anything C-only left over (a cast, an arrow, a call) would be a silent mistranslation: refuse it.
  const left = /->|\(\s*(s32|u8|u16|f32)\s*\)|[A-Za-z_]\w*\s*\((?!owner|att)/.exec(sw.replace(/\b(switch|if)\s*\(/g, ''));
  if (left) throw new Error(`attach_hookHeldProp: cannot translate "${left[0]}"`);
  // without the empty lines (where a version's directives and other branches were)
  return sw.split('\n').filter((l) => l.trim()).join('\n');
}

function genHeldProp(): string {
  const file = locateDef('attach_hookHeldProp');
  const byName = (items: [number, string][]) => new Map(items.map(([v, n]) => [n, v]));
  const types = parseEnum('include/structs.h', 'CharacterType');
  const attachModels = parseEnum('include/attachmodel.h', 'AttachModelId');
  // The switch of each version, in US bank 09 ids (attach models) and that version's character types; one function for
  // each different switch.
  const usAttachModels = byName(attachModels.us);
  const sw = Object.fromEntries(VERSION_IDS.map((v) => [v, heldPropSwitch(file, v, byName(types[v]), usAttachModels)])) as Record<VersionId, string>;
  const fnOf = {} as Record<VersionId, string>;
  const fns: { name: string; versions: VersionId[]; sw: string }[] = [];
  for (const v of VERSION_IDS) {
    let f = fns.find((x) => x.sw === sw[v]);
    if (!f) fns.push((f = { name: `heldPropChoice${v[0].toUpperCase()}${v.slice(1)}`, versions: [], sw: sw[v] }));
    f.versions.push(v);
    fnOf[v] = f.name;
  }
  const NAMES: Record<VersionId, string> = { us: 'US', eu: 'EU', debug: 'debug', ects: 'ECTS' };
  const ret = '{ animId: number; syncAll: boolean; remove: boolean }';
  let s = `// GENERATED by scripts/gen.ts from ${file} (attach_hookHeldProp). Do not edit.\n\n`;
  s += "import type { VersionId } from '../core/versions.ts';\n\n";
  s += '/** What attach_hookHeldProp reads of the owner (Actor). `state` is Actor.animseq.uh, the anim id it plays. */\n';
  s += 'export interface HeldPropOwner {\n  character_type: number;\n  drawtype: number;\n  speed: number;\n  ygrav: number;\n  taskint1: number;\n}\n\n';
  s += '/** The ModelAttachment fields the hook reads and writes (`model` is a US bank 09 id in every version: formats/anim/instance.ts usBank09Id). */\n';
  s += 'export interface HeldPropAtt {\n  model: number;\n  bone: number;\n  parentSet: number;\n  parentMtx: number;\n  seg6Id?: \'D_800902D0\' | \'D_800902D4\';\n}\n\n';
  for (const f of fns) {
    const names = f.versions.map((v) => NAMES[v]);
    s += `/** The switch of attach_hookHeldProp in ${names.length > 1 ? `${names.slice(0, -1).join(', ')} and ${names[names.length - 1]}` : names[0]}. */\n`;
    s += `function ${f.name}(owner: HeldPropOwner, att: HeldPropAtt, state: number): ${ret} {\n`;
    s += '  let animId = -1;\n  let syncAll = true;\n';
    s += f.sw.split('\n').filter((l) => l.trim()).map((l) => `  ${l}`).join('\n');
    s += '\n  return { animId, syncAll, remove: false };\n}\n\n';
  }
  s += 'const BY_VERSION: Record<VersionId, (owner: HeldPropOwner, att: HeldPropAtt, state: number) => ' + ret + '> = {\n';
  for (const v of VERSION_IDS) s += `  ${v}: ${fnOf[v]},\n`;
  s += '};\n\n';
  s += "/**\n * The switch of attach_hookHeldProp of `version` (its #if VERSION blocks): the anim the prop plays (-1: keep the one it plays),\n * whether the blend is copied too, and `remove` when the hook removes the attachment. ECTS has no C of its own: it gets\n * the branches that its VERSION selects, which no match of its code has proven.\n */\n";
  s += `export function heldPropChoice(version: VersionId, owner: HeldPropOwner, att: HeldPropAtt, state: number): ${ret} {\n`;
  s += '  return BY_VERSION[version](owner, att, state);\n}\n';
  return s;
}

/** Newest modification time of the files under `dir`. */
function newest(dir: string): { t: number; path: string } {
  let best = { t: 0, path: '' };
  for (const e of readdirSync(dir, { withFileTypes: true })) {
    const p = resolve(dir, e.name);
    const n = e.isDirectory() ? newest(p) : { t: statSync(p).mtimeMs, path: p };
    if (n.t > best.t) best = n;
  }
  return best;
}

/**
 * A map built before source files moved gives object paths (and so GitHub links) that no longer exist:
 * fail when an object under src/ is missing from conker/, warn when conker/src has newer files than
 * the map (a fresh checkout makes every file new, so that alone is not an error).
 */
function checkMapFresh(path: string, map: string) {
  const missing = new Set<string>();
  for (const m of map.matchAll(/^ \.(?:text|data|rodata|bss)\s+0x[0-9a-f]+\s+0x[0-9a-f]+\s+(?:build\/)?(src\/\S+)\.o$/gm)) {
    if (!existsSync(resolve(inner, m[1]))) missing.add(m[1]);
  }
  if (missing.size) {
    throw new Error(`${path} is stale: ${missing.size} object sources no longer exist (e.g. ${[...missing].slice(0, 3).join(', ')}). Rebuild (make in conker/) and re-run gen.`);
  }
  const n = newest(resolve(inner, 'src'));
  if (n.t > statSync(path).mtimeMs) console.warn(`warning: ${n.path} is newer than ${path}; rebuild if the sources changed`);
}

/**
 * syms.other.ts: for EU, debug and ECTS (no linker map), the names and addresses that the decomp's
 * symbol_addrs.<v>.txt records (numbers and names only), sorted by address.
 */
function genOtherSyms(): string {
  let s = '// GENERATED by scripts/gen.ts from conker/symbol_addrs.{eu,debug,ects}.txt. Do not edit.\n\n';
  s += '/** Per version: symbol names (space-separated) and their VRAM addresses, sorted by address. */\n';
  s += 'export const OTHER_SYMS: Record<string, { names: string; addrs: number[] }> = {\n';
  for (const v of ['eu', 'debug', 'ects']) {
    const txt = readC(`symbol_addrs.${v}.txt`);
    const list = [...txt.matchAll(/^\s*([A-Za-z_.$][A-Za-z0-9_.$]*)\s*=\s*0x([0-9A-Fa-f]+)\s*;/gm)]
      .map((m) => ({ n: m[1], a: parseInt(m[2], 16) }))
      .sort((x, y) => x.a - y.a);
    s += `  ${v}: { names: '${list.map((e) => e.n).join(' ')}', addrs: [${list.map((e) => '0x' + e.a.toString(16).toUpperCase()).join(',')}] },\n`;
  }
  s += '};\n';
  return s;
}

/**
 * map.us.ts: the US symbol table for the code views (numbers and names only). From the linker map's
 * memory map: every input section (.text/.data/.rodata/.bss) with its object file, and every global
 * symbol. Static functions and data are not in a GNU ld map, so names that symbol_addrs.us.txt (the
 * decomp's own symbol list) gives inside a mapped section are added. A symbol's size runs to the next
 * symbol or the end of its input section.
 */
function genMap(map: string): string {
  const KIND: Record<string, number> = { '.text': 0, '.data': 1, '.rodata': 2, '.bss': 3 };
  const body = map.slice(map.indexOf('Linker script and memory map'));
  const objects: string[] = [];
  const objIndex = new Map<string, number>();
  const sections: { kind: number; vram: number; size: number; obj: number }[] = [];
  const syms = new Map<number, string[]>();
  const assigned = new Map<string, { a: number; plain: boolean }>();
  const addSym = (vram: number, name: string) => {
    const l = syms.get(vram) ?? [];
    if (!l.includes(name)) l.push(name);
    syms.set(vram, l);
  };
  for (const line of body.split('\n')) {
    let m = /^ (\.text|\.data|\.rodata|\.bss)\s+0x([0-9a-f]+)\s+0x([0-9a-f]+)\s+(\S+)$/.exec(line);
    if (m) {
      const size = parseInt(m[3], 16);
      const vram = parseInt(m[2], 16);
      if (!size || vram < 0x1000) continue; // header/boot blobs and empty sections
      const path = m[4].replace(/^build\//, '').replace(/\.o$/, '');
      if (!objIndex.has(path)) objIndex.set(path, objects.push(path) - 1);
      sections.push({ kind: KIND[m[1]], vram, size, obj: objIndex.get(path)! });
      continue;
    }
    m = /^\s+0x([0-9a-f]+)\s+([A-Za-z_.$][A-Za-z0-9_.$]*)$/.exec(line);
    if (m) addSym(parseInt(m[1], 16), m[2]);
    // Linker assignments from undefined_syms.us.txt that name RAM (gPageSlots, rspbootTextStart, ...);
    // the segment bookkeeping symbols (*_ROM_START, *_VRAM, *_SIZE...) and ROM offsets are left out.
    // Plain `D_X = 0xX` lines (splat's undefined_syms_auto.txt: addresses inside other symbols) are left
    // out too, unless they name an address outside every section (osTvType).
    m = /^\s+0x([0-9a-f]+)\s+([A-Za-z_][A-Za-z0-9_]*) = (.*)$/.exec(line);
    if (m && parseInt(m[1], 16) >= 0x04000000 && !/_(ROM_START|ROM_END|VRAM|VRAM_END|SIZE|START|END)$|^__/.test(m[2])) {
      assigned.set(m[2], { a: parseInt(m[1], 16), plain: /^0x[0-9a-fA-F]+$/.test(m[3].trim()) });
    }
  }
  sections.sort((a, b) => a.vram - b.vram);
  const inSection = (a: number) => {
    let lo = 0;
    let hi = sections.length - 1;
    while (lo <= hi) {
      const mid = (lo + hi) >> 1;
      const s = sections[mid];
      if (a < s.vram) hi = mid - 1;
      else if (a >= s.vram + s.size) lo = mid + 1;
      else return s;
    }
    return undefined;
  };
  // Map symbols outside every input section are linker assignments (ROM positions and the like).
  for (const a of [...syms.keys()]) if (!inSection(a)) syms.delete(a);
  for (const [n, { a, plain }] of assigned) if (!plain || (!inSection(a) && !/^(D|jtbl|func)_[0-9A-Fa-f]+$/.test(n))) addSym(a, n);
  const known = new Set([...syms.values()].flat());
  const addrsTxt = readC('symbol_addrs.us.txt');
  let statics = 0;
  for (const m of addrsTxt.matchAll(/^\s*([A-Za-z_.$][A-Za-z0-9_.$]*)\s*=\s*0x([0-9A-Fa-f]+)\s*;/gm)) {
    const a = parseInt(m[2], 16);
    if (known.has(m[1]) || syms.has(a) || !inSection(a)) continue;
    addSym(a, m[1]);
    statics++;
  }
  const addrs = [...syms.keys()].sort((a, b) => a - b);
  const names: string[] = [];
  const flat: number[] = [];
  let prev = 0;
  for (let k = 0; k < addrs.length; k++) {
    const a = addrs[k];
    const sec = inSection(a);
    const next = k + 1 < addrs.length ? addrs[k + 1] : Infinity;
    // An assigned symbol outside every section (a section end, an alias address) has size 0.
    const size = sec ? Math.min(next, sec.vram + sec.size) - a : 0;
    for (const n of syms.get(a)!) {
      names.push(n);
      flat.push(a - prev, size);
      prev = a;
    }
  }
  let prevSec = 0;
  const secFlat: number[] = [];
  for (const x of sections) {
    secFlat.push(x.kind, x.vram - prevSec, x.size, x.obj);
    prevSec = x.vram;
  }
  let s = '// GENERATED by scripts/gen.ts from conker/build/conker.us.map and conker/symbol_addrs.us.txt. Do not edit.\n';
  s += `// ${sections.length} input sections, ${names.length} symbols (${statics} static ones from symbol_addrs.us.txt).\n\n`;
  s += '/** Object files (build paths without the .o: src/... is the decomp source, asm/... is generated). */\n';
  s += `export const MAP_OBJECTS: string[] = ${JSON.stringify(objects)};\n\n`;
  s += '/** Input sections sorted by VRAM, 4 numbers each: kind (0 .text, 1 .data, 2 .rodata, 3 .bss), VRAM delta from the previous section, size, object index. */\n';
  s += `export const MAP_SECTIONS: number[] = [${secFlat.join(',')}];\n\n`;
  s += '/** Symbol names, space-separated, in the order of MAP_SYMBOLS. */\n';
  s += `export const MAP_NAMES = '${names.join(' ')}';\n\n`;
  s += '/** Symbols sorted by VRAM, 2 numbers each: VRAM delta from the previous symbol, size (aliases at one address share it). */\n';
  s += `export const MAP_SYMBOLS: number[] = [${flat.join(',')}];\n`;
  return s;
}

// Last, so that every table above is initialised before the run.
if (import.meta.main) main();
