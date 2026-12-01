// Generates src/gen/* from the decomp, so names and addresses have one source of truth (the C).
//   names.ts        enums from the headers (enum CharacterType, enum LevelId, ...)
//   scriptops.ts    the script opcode names (the opcode enums of conker/include/conker/script.h)
//   rendermodes.ts  the render mode tables of src/game/View/Views/views.c (bound to segment 8)
//   symbols.us.ts   .data addresses from the US linker map (conker/build/conker.us.map; run `make` first)
//   map.us.ts       the US symbol table for the code views (linker map + symbol_addrs.us.txt)
//   syms.other.ts   names and addresses from symbol_addrs.<v>.txt for the versions without a map
//   levelscroll.ts  the texture scrolls of the level setup routines (speeds from the C, texture words by address)
//   lighttables.ts  the light callbacks and light effect tables (levellights.c, light.c) and the lab lights
// Usage: npm run gen
//        node scripts/gen.ts --check   writes nothing; exits 1 when a committed file differs from what the C gives.
//                                      Without a linker map it checks the files that need none (CI does this).

import { readFileSync, writeFileSync, existsSync, readdirSync, statSync } from 'node:fs';
import { resolve, dirname } from 'node:path';
import { fileURLToPath } from 'node:url';
import type { VersionId } from '../src/core/versions.ts';
import { normalizeNewlines, parseVersionMacros, perVersion, VERSION_IDS, type VersionMacros } from './versioncond.ts';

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
let versionCache = new Map<string, Record<VersionId, string>>();

/** The text of `file` with LF line ends (a carriage return that does not end a CRLF line throws). */
function readC(file: string): string {
  let t = textCache.get(file);
  if (t === undefined) textCache.set(file, (t = normalizeNewlines(readRaw(file), file)));
  return t;
}

/**
 * The whole text of `file` as the compiler of each version sees it (scripts/versioncond.ts). Every table and function
 * that the generator copies is matched in these texts, never in the raw file: a table defined twice, under
 * `#if VERSION == VERSION_EU` and `#else`, is then one definition in each version. A conditional that cannot be
 * evaluated (#ifdef, other than a header's include guard) throws.
 */
function versionTexts(file: string): Record<VersionId, string> {
  let t = versionCache.get(file);
  if (!t) versionCache.set(file, (t = perVersion(readC(file), VERSION_MACROS, file)));
  return t;
}

const differIn = (what: string, differ: VersionId[]) =>
  new Error(`${what}: differs in ${differ.join(', ')} (#if VERSION), but the generator writes one table for every version`);

/** The text of a whole C file that the generator reads as one text for every version: throws when a version conditional changes it. */
function readSame(file: string): string {
  const t = versionTexts(file);
  const differ = VERSION_IDS.filter((v) => t[v] !== t.us);
  if (differ.length) throw differIn(file, differ);
  return t.us;
}

/** `re` matched in the text of each version of `file` (versionTexts); throws where it does not match. */
function matchEach(file: string, re: RegExp, what: string): Record<VersionId, RegExpExecArray> {
  const t = versionTexts(file);
  const out = Object.fromEntries(VERSION_IDS.map((v) => [v, new RegExp(re.source, re.flags.replace('g', '')).exec(t[v])])) as Record<VersionId, RegExpExecArray | null>;
  const missing = VERSION_IDS.filter((v) => !out[v]);
  if (missing.length) throw new Error(`${what} not found in ${file} (${missing.join(', ')})`);
  return out as Record<VersionId, RegExpExecArray>;
}

/** `re` matched in every version of `file`, for a table written once for every version: throws when the match differs. */
function matchSame(file: string, re: RegExp, what: string): RegExpExecArray {
  const m = matchEach(file, re, what);
  const differ = VERSION_IDS.filter((v) => m[v][0] !== m.us[0]);
  if (differ.length) throw differIn(`${file} (${what})`, differ);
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
const definingFiles = (name: string) => C_FILES.filter((f) => defRe(name).test(readC(f)));

/** The one file under conker/src that defines `name` (a table or a function). Throws when none or several do. */
export function locateDef(name: string): string {
  const files = definingFiles(name);
  if (files.length !== 1) throw new Error(`${name}: ${files.length ? `defined in ${files.length} files (${files.join(', ')})` : 'no definition'} under conker/src`);
  return files[0];
}

/** The files of src/gen that need the US linker map. */
export const MAP_FILES = ['symbols.us.ts', 'map.us.ts', 'levelscroll.ts'] as const;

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
    return files;
  } finally {
    setSources(readFromDisk); // locateDef() between runs reads the files on disk
  }
}

function setSources(read: SourceReader) {
  readRaw = read;
  textCache = new Map();
  versionCache = new Map();
}

function main() {
  const check = process.argv.includes('--check');
  const mapPath = process.env.CONKER_MAP ?? resolve(inner, 'build/conker.us.map');
  let map: string | undefined;
  if (existsSync(mapPath)) {
    map = readFileSync(mapPath, 'utf8');
    checkMapFresh(mapPath, map);
  } else console.warn(`no ${mapPath}; ${check ? 'did not check' : 'kept the existing'} ${MAP_FILES.join(', ')}`);
  const files = generate({ map });
  if (!check) {
    for (const [name, text] of Object.entries(files)) writeFileSync(resolve(out, name), text);
    console.log('generated', out);
    return;
  }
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
    const items = parseEnum(header, e.name);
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
  const src = readSame(file);
  let s = `// GENERATED by scripts/gen.ts from conker/${file}. Do not edit.\n\n`;
  s += '/** Per table: 24 [other mode high, other mode low] pairs (one gsDPSetOtherMode each). */\n';
  s += 'export const RENDER_MODE_TABLES: Record<string, readonly (readonly [number, number])[]> = {\n';
  let n = 0;
  for (const m of src.matchAll(/^Gfx (\w+)\[24\]\[2\] = \{([\s\S]*?)\};/gm)) {
    const pairs = [...m[2].matchAll(/RENDER_MODE\((0x[0-9A-Fa-f]+),\s*(0x[0-9A-Fa-f]+)\)/g)];
    if (pairs.length !== 24) throw new Error(`${m[1]}: expected 24 RENDER_MODE entries, got ${pairs.length}`);
    s += `  ${m[1]}: [${pairs.map((p) => `[${p[1]}, ${p[2]}]`).join(', ')}],\n`;
    n++;
  }
  if (n === 0) throw new Error(`no render mode tables found in ${file}`);
  s += '};\n';
  return s;
}

// ---- level texture scrolls ----------------------------------------------------------------------
// The level setup routines (gLevelSetupFuncs in src/game/Game/LevelInit/levelinit.c, picked by
// LevelHeader.setupCallback) register texture scrolls with flamethrower_addTexScroll(dl, texture,
// doubled, occurrence, isNew, which, speedS, speedT). The speeds are literals in the code; the texture
// argument names a .data word that holds a texture id. This copies the calls into levelscroll.ts.
/** The text of `void name(void) { ... }` (the same in every version) and the file it is in; undefined when no file under conker/src defines it. */
function functionBody(name: string): { body: string; file: string } | undefined {
  const files = definingFiles(name);
  if (!files.length) return undefined;
  if (files.length > 1) throw new Error(`${name}: defined in ${files.join(', ')}`);
  const file = files[0];
  const re = new RegExp(`^void ${name}\\(void\\) \\{$`, 'm');
  const bodies = VERSION_IDS.map((v) => {
    const src = versionTexts(file)[v];
    const m = re.exec(src);
    if (!m) throw new Error(`${name} not found in ${file} (${v})`);
    let depth = 0;
    for (let i = m.index + m[0].length - 1; i < src.length; i++) {
      if (src[i] === '{') depth++;
      else if (src[i] === '}' && --depth === 0) return src.slice(m.index, i + 1);
    }
    throw new Error(`${name}: no closing brace in ${file} (${v})`);
  });
  const differ = VERSION_IDS.filter((_, k) => bodies[k] !== bodies[0]);
  if (differ.length) throw differIn(`${file} (${name})`, differ);
  return { body: bodies[0], file };
}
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
function setupScrolls(): { names: string[]; calls: Record<number, ScrollCall[]> } {
  const file = locateDef('gLevelSetupFuncs');
  const m = matchSame(file, /gLevelSetupFuncs\[\]\)\(void\) = \{([\s\S]*?)\};/, 'gLevelSetupFuncs');
  const names = m[1].split(',').map((s) => s.trim()).filter(Boolean);
  const num = (s: string) => Number(s.trim());
  const calls: Record<number, ScrollCall[]> = {};
  names.forEach((name, index) => {
    if (name === 'NULL') return;
    const out: ScrollCall[] = [];
    const seen = new Set<string>();
    const visit = (fn: string) => {
      if (seen.has(fn)) return;
      seen.add(fn);
      const f = functionBody(fn);
      if (!f) return;
      const re = /flamethrower_addTexScroll\(gLevelDisplayLists\[(\d)\],\s*(D_[0-9A-F]{8})(?:\[(0x[0-9A-Fa-f]+|\d+)\])?,\s*(-?\w+),\s*(-?\w+),\s*(-?\w+),\s*(-?\w+),\s*(-?\w+),\s*(-?\w+)\)/g;
      for (const c of f.body.matchAll(re)) {
        out.push({
          fn, file: f.file, which: num(c[7]), texture: c[2] + (c[3] ? `[${c[3]}]` : ''), symbol: c[2], index: c[3] ? num(c[3]) : 0,
          doubled: num(c[4]), occurrence: num(c[5]), speedS: num(c[8]), speedT: num(c[9]),
        });
        if (num(c[1]) !== num(c[7])) throw new Error(`${fn}: display list ${c[1]} registered as list ${c[7]}`);
      }
      // Setup routines that call other level setup routines (level_setup28 from a shared one).
      for (const c of f.body.matchAll(/\b(level_\w+)\(\);/g)) visit(c[1]);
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
  // level data (formats/leveldata)
  'gSkyTextureSets', 'gLevelAssetLists', 'gGroupedObjectDefaults',
  // part sets (runtime/partsets.ts)
  'gPartSets',
];

/** Parses the initializer of a function-pointer table `name[] = { f, g, NULL, ... };` from a C file. */
function parseFnTable(file: string, name: string): string[] {
  const m = matchSame(file, new RegExp(`\\b${name}\\s*\\[[^\\]]*\\][^=;\\n]*=\\s*\\{([\\s\\S]*?)\\};`), name);
  const body = m[1].replace(/\/\*[\s\S]*?\*\//g, '').replace(/\/\/.*$/gm, '');
  return body.split(',').map((s) => s.trim()).filter(Boolean).map((s) => (s === 'NULL' || s === '0' ? '' : s));
}

// Handler tables that animation data indexes (anim tables of bank 0F: states, timed events, hit reactions, scripts).
const FN_TABLES: { ts: string; name: string }[] = [
  { ts: 'ANIM_STATE_PROCS', name: 'gAnimStateProcs' },
  { ts: 'TIMED_EVENT_PROCS', name: 'gTimedEventProcs' },
  { ts: 'ANIM_COMMAND_PROCS', name: 'gAnimCommandProcs' },
  { ts: 'HIT_REACTION_PROCS', name: 'gHitReactionProcs' },
  { ts: 'OBJ_SCRIPT_HANDLERS', name: 'gObjScriptHandlers' },
  // ModelAttachment.handler (PartDef.handler) indexes it (runtime/attachments.ts).
  { ts: 'ATTACH_HOOKS', name: 'gAttachHooks' },
];
function genProcs(): string {
  let procs = '// GENERATED by scripts/gen.ts from the decomp sources. Do not edit.\n// Function names of handler tables, by index (\'\' = NULL).\n\n';
  for (const t of FN_TABLES) {
    const file = locateDef(t.name);
    const items = parseFnTable(file, t.name);
    procs += `/** ${t.name} (${file}) */\nexport const ${t.ts}: readonly string[] = [\n${items.map((s) => `  '${s}',`).join('\n')}\n];\n\n`;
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
    const src = readSame(file);
    const m = /static TexAnim gTexAnims\[(\d+)\] = \{([\s\S]*?)\n\};/.exec(src);
    if (!m) throw new Error(`gTexAnims not found in ${file}`);
    const levels = new Map(enumSameInEveryVersion('include/conker/game.h', 'LevelId').map(([v, n]) => [n, v]));
    const rows = [...m[2].matchAll(/\{\s*(D_[0-9A-F]{8}),\s*(\d+),\s*(\d+),\s*(\w+),\s*(\d+),\s*(\d+)\s*\}/g)];
    if (rows.length !== Number(m[1])) throw new Error(`gTexAnims: ${rows.length} rows, expected ${m[1]}`);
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
  const strip = (s: string) => s.replace(/\/\*[\s\S]*?\*\//g, '').replace(/\/\/.*$/gm, '');
  const read = (file: string) => strip(readSame(file));
  const num = (x: string): number => {
    const t = x.trim().replace(/f$/, '');
    const v = /^-?0x[0-9a-f]+$/i.test(t) ? parseInt(t, 16) : Number(t);
    if (!Number.isFinite(v)) throw new Error(`lighttables: not a number: ${x}`);
    return v;
  };
  const lightFile = locateDef('gLightFlickerPeaks');
  const light = read(lightFile);
  const table = (src: string, name: string): number[] => {
    const m = new RegExp(`(?:static )?const (?:f32|s32|u8) ${name}\\[(\\d+)\\] = \\{([^}]*)\\};`).exec(src);
    if (!m) throw new Error(`lighttables: ${name} not found`);
    const v = m[2].split(',').map((x) => x.trim()).filter(Boolean).map(num);
    if (v.length !== Number(m[1])) throw new Error(`lighttables: ${name} has ${v.length} values, expected ${m[1]}`);
    return v;
  };
  const NUMERIC = [
    'gLightFlickerPeaks', 'gLightJitterLows', 'gLightJitterMids', 'gLightJitterHighs',
    'gLightPulseBases', 'gLightPulseAmplitudes', 'gLightPulseSpeeds',
    'gLightCycleHighs', 'gLightCycleLows', 'gLightCycleStartTimes', 'gLightCycleLowTimes', 'gLightCycleRampTimes', 'gLightCycleHighTimes',
    'gLightningDecays', 'gLightningWaitMins', 'gLightningWaitRanges', 'gLightningFlashesMins', 'gLightningFlashesRanges',
    'gLightningFlashGapMins', 'gLightningFlashGapRanges', 'gLightningFlashMins', 'gLightningFlashRanges',
  ];
  let s = '// GENERATED by scripts/gen.ts from the decomp sources. Do not edit.\n\n';
  s += `/** The light effect parameter tables (${lightFile}), by name. */\n`;
  s += 'export const LIGHT_TABLES = {\n';
  for (const n of NUMERIC) s += `  ${n}: [${table(light, n).join(', ')}],\n`;
  s += '} as const;\n\n';

  /** The body of a C function definition `<ret> name(<args>) {`, or undefined. */
  const body = (src: string, name: string): string | undefined => {
    const m = new RegExp(`^[A-Za-z][\\w ]*\\*?\\s*${name}\\([^)]*\\) \\{$`, 'm').exec(src);
    if (!m) return undefined;
    let depth = 0;
    for (let i = m.index + m[0].length - 1; i < src.length; i++) {
      if (src[i] === '{') depth++;
      else if (src[i] === '}' && --depth === 0) return src.slice(m.index + m[0].length, i);
    }
    return undefined;
  };

  // The light effect wrappers of light.c that take no table index (light_createPulseBase50 and the like): their payload
  // fields, a literal or a random phase.
  const wrapper = (name: string): string | undefined => {
    const b = body(light, name);
    if (!b) return undefined;
    const update = /header\.update = (-?\w+);/.exec(b);
    const kind = /\bLightPulse pulse;/.test(b) ? 'pulse' : /\bLightJitter jitter;/.test(b) ? 'jitter' : undefined;
    if (!kind || !update) return undefined;
    const fields: string[] = [];
    for (const f of b.matchAll(new RegExp(`\\b${kind}\\.(\\w+) = ([^;]+);`, 'g'))) {
      const v = f[2].trim();
      if (/^math_randomFloat\(\) \* 6\.283185482f$/.test(v)) fields.push(`${f[1]}: 'random'`);
      else fields.push(`${f[1]}: ${num(v)}`);
    }
    return `{ effect: '${kind}', update: ${num(update[1])}, ${kind}: { ${fields.join(', ')} } }`;
  };

  const levelFile = locateDef('gLightCallbacks');
  const level = read(levelFile);
  const callbacks = parseFnTable(levelFile, 'gLightCallbacks');
  // Arrays a callback indexes with `id - N`: its own locals and the file's statics.
  const arrays = (src: string): Map<string, number[]> => {
    const out = new Map<string, number[]>();
    for (const m of src.matchAll(/(?:static )?(?:const )?u8 (\w+)\[\d+\](?:\[\d+\])? = \{([^;]*)\};/g)) {
      const flat = m[2].replace(/[{}]/g, '').split(',').map((x) => x.trim()).filter(Boolean);
      if (flat.every((x) => /^(0x[0-9A-Fa-f]+|\d+)$/.test(x))) out.set(m[1], flat.map(num));
    }
    return out;
  };
  const statics = arrays(level);
  const CREATORS: Record<string, { effect: string; kindArg: number; updateArg?: number; update?: number }> = {
    light_createPulse: { effect: 'pulse', kindArg: 1, update: 1 },
    light_createJitter: { effect: 'jitter', kindArg: 1, updateArg: 5 },
    light_createFlicker: { effect: 'flicker', kindArg: 2, update: 4 },
    light_createLightning: { effect: 'lightning', kindArg: 1, updateArg: 5 },
    light_createCycle: { effect: 'cycle', kindArg: 1, updateArg: 5 },
    light_createColourCycle: { effect: 'colourCycle', kindArg: 1, updateArg: 4 },
    light_createFlash: { effect: 'flash', kindArg: 1, update: 20 },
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
    const b = body(level, fn);
    if (b === undefined) throw new Error(`lighttables: ${fn} not found in ${levelFile}`);
    const locals = arrays(b);
    const value = (arg: string): number => {
      const a = arg.trim();
      const ix = /^(\w+)\[id - (\d+)\]$/.exec(a);
      if (ix) {
        const arr = locals.get(ix[1]) ?? statics.get(ix[1]);
        const v = arr?.[id - Number(ix[2])];
        if (v === undefined) throw new Error(`lighttables: ${fn}: cannot resolve ${a} for id ${id}`);
        return v;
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
      const w = wrapper(call[1]);
      def = w ? w.slice(2, -2) : "effect: 'other'";
    }
    s += `  /* ${id} */ { fn: '${fn}', call: '${call[1]}', ${def} },\n`;
  });
  s += '];\n\n';

  // level_setupLab: six floating models; three get a white light that hangs under the model's sway (update 22,
  // effect_placeSwayLight in src/game/Effects/SwayObject/swayobject.c).
  {
    const file = locateDef('gLabModelPositions');
    const src = read(file);
    const pos = /gLabModelPositions\[(\d+)\] = \{([\s\S]*?)\};/.exec(src);
    if (!pos) throw new Error(`lighttables: gLabModelPositions not found in ${file}`);
    const rows = [...pos[2].matchAll(/\{([^}]*)\}/g)].map((r) => r[1].split(',').map(num));
    if (rows.length !== Number(pos[1]) || rows.some((r) => r.length !== 3)) throw new Error('lighttables: gLabModelPositions');
    const lit = table(src, 'gLabModelLights');
    const c = /light_createWithEffect\(&header, &header2, ([^,]+), ([^,]+), ([^,]+), ([^,]+), ([^,]+), ([^,]+),/.exec(src);
    const upd = /header\.update = (\w+);/.exec(src);
    if (!c || !upd) throw new Error(`lighttables: the light of ${file}`);
    // The sway parameters: rnd (0 to 1) * scale + offset, in the order the code draws them.
    const sway = [...src.matchAll(/sway\.(\w+) = (?:\(rnd \+ rnd\) \* ([\d.]+)f|rnd \* ([\d.]+)f \+ ([\d.]+)f);/g)].map((m) =>
      m[2] ? { field: m[1], scale: 2 * num(m[2]), offset: 0 } : { field: m[1], scale: num(m[3]), offset: num(m[4]) },
    );
    if (sway.length !== 6) throw new Error(`lighttables: ${file}: ${sway.length} sway parameters, expected 6`);
    // Only this function of the file is read, in every version (the file's SwayObject layout differs in debug).
    const swayFile = locateDef('effect_placeSwayLight');
    const swayTexts = versionTexts(swayFile);
    const places = Object.fromEntries(VERSION_IDS.map((v) => [v, body(strip(swayTexts[v]), 'effect_placeSwayLight')])) as Record<VersionId, string | undefined>;
    const placeDiffer = VERSION_IDS.filter((v) => places[v] !== places.us);
    if (placeDiffer.length) throw differIn(`${swayFile} (effect_placeSwayLight)`, placeDiffer);
    const place = places.us;
    const hang = place && /math_mtxRotateRPYF\(mtx, \(\*link\)->rotX \* ([\d.]+)f, 0\.0f, \(\*link\)->rotZ \* ([\d.]+)f\);[\s\S]*math_transformPoint\(mtx, 0\.0f, (-?[\d.]+)f, 0\.0f/.exec(place);
    if (!hang) throw new Error(`lighttables: effect_placeSwayLight in ${swayFile}`);
    s += `/** level_setupLab (${file}) and effect_placeSwayLight (${swayFile}): the models, which of them carry a light, the light, the sway draws and where the light hangs. */\n`;
    s += 'export const LAB_LIGHTS = {\n';
    s += `  positions: [${rows.map((r) => `[${r.join(', ')}]`).join(', ')}] as [number, number, number][],\n`;
    s += `  lit: [${lit.join(', ')}],\n`;
    s += `  radius: ${num(c[1])}, colour: [${num(c[2])}, ${num(c[3])}, ${num(c[4])}] as [number, number, number], mask: ${num(c[5])}, disabled: ${num(c[6])}, update: ${num(upd[1])},\n`;
    s += `  sway: [${sway.map((w) => `{ field: '${w.field}', scale: ${w.scale}, offset: ${w.offset} }`).join(', ')}],\n`;
    s += `  angleScale: [${num(hang[1])}, ${num(hang[2])}], hang: ${num(hang[3])},\n`;
    s += '};\n\n';
  }

  // The lights that follow something: the callbacks that hang a light under a world object (light_createMounted,
  // light_cbSwingOnObjectByLevel, light_cbSwingOnObject), the lamp particles (light_spawnLampParticle), the disco ball zone
  // (level_spawnDiscoBallZone, effect_updateRaySpinner) and the daylight switch at level start (light_setDaylight).
  {
    const rows = (src: string, name: string, n: number): number[][] => {
      const m = new RegExp(`${name}\\[(\\d+)\\] = \\{([\\s\\S]*?)\\};`).exec(src);
      if (!m) throw new Error(`lighttables: ${name} not found`);
      const r = [...m[2].matchAll(/\{([^}]*)\}/g)].map((x) => x[1].split(',').map(num));
      if (r.length !== Number(m[1]) || r.some((x) => x.length !== n)) throw new Error(`lighttables: ${name}`);
      return r;
    };
    const local = (fn: string, name: string): number[] => {
      const b = body(level, fn);
      const v = b && arrays(b).get(name);
      if (!v) throw new Error(`lighttables: ${fn}: no ${name}`);
      return v;
    };
    const lit = (src: string | undefined, re: RegExp, what: string): number => {
      const m = src && re.exec(src);
      if (!m) throw new Error(`lighttables: ${what}`);
      return num(m[1]);
    };
    const lampFile = locateDef('gLampPositions');
    const lamp = read(lampFile);
    const smokeFile = locateDef('particle_initLightSwingOnObject');
    const initSwing = body(read(smokeFile).replace(/^(s32 particle_initLightSwingOnObject)\(id, out\)\s*u8 id;\s*LightSwing \*out;\s*\{/m, '$1(id, out) {'), 'particle_initLightSwingOnObject');
    const onObject = body(level, 'light_cbSwingOnObject');
    const rayFile = locateDef('gRaySpinnerDirections');
    const ray = read(rayFile);
    const dayFile = locateDef('gDaylightOnAmbient');
    const dayTables = arrays(read(dayFile));
    const day = dayTables.get('gDaylightOnAmbient');
    const night = dayTables.get('gDaylightOffAmbient');
    const dayBg = dayTables.get('gDaylightOnBackground');
    if (!day || !night || !dayBg) throw new Error(`lighttables: gDaylightOnAmbient, gDaylightOffAmbient or gDaylightOnBackground not found in ${dayFile}`);
    const byLevel = local('light_cbSwingOnObjectByLevel', 'objects');
    const colours = arrays(ray).get('gRaySpinnerChildColors');
    if (!colours) throw new Error(`lighttables: gRaySpinnerChildColors not found in ${rayFile}`);
    s += `/** The tables of the lights that follow something (${levelFile}, ${lightFile}, ${lampFile}, ${smokeFile}, ${rayFile}, ${dayFile}). */\n`;
    s += 'export const LIGHT_ATTACH = {\n';
    s += `  /** light_updateMounted: the point under the mount (gLightMountOffset). */\n  mountOffset: [${table(light, 'gLightMountOffset').join(', ')}],\n`;
    s += `  /** light_cbSwingOnObjectByLevel (callbacks 73-75): the object ids, [0] in other levels, [1] in LEVEL_THE_WINDMILL; particle_initLightSwingOnObject's offset and scale. */\n`;
    s += `  swingObjects73: [[${byLevel.slice(0, 3).join(', ')}], [${byLevel.slice(3, 6).join(', ')}]], swing73: { offset: ${lit(initSwing, /out->offset = ([-\d.]+f);/, 'swing offset')}, scale: ${lit(initSwing, /out->scale = ([-\d.]+f);/, 'swing scale')} },\n`;
    s += `  /** light_cbSwingOnObject (callbacks 80-85): the object ids, the offset and the scale. */\n`;
    s += `  swingObjects80: [${local('light_cbSwingOnObject', 'objects').join(', ')}], swing80: { offset: ${lit(onObject, /attachment\.offset = ([-\d.]+f);/, 'offset')}, scale: ${lit(onObject, /attachment\.scale = ([-\d.]+f);/, 'scale')} },\n`;
    s += `  /** light_cbLampParticleById (callbacks 51-54): the lamp kinds. */\n  lampKinds51: [${local('light_cbLampParticleById', 'kinds').join(', ')}],\n`;
    s += `  /** light_spawnLampParticle: the lamp position and size by kind (gLampPositions, gLampSizes). */\n`;
    s += `  lampPositions: [${rows(lamp, 'gLampPositions', 3).map((r) => `[${r.join(', ')}]`).join(', ')}] as [number, number, number][],\n`;
    s += `  lampSizes: [${table(lamp, 'gLampSizes').join(', ')}],\n`;
    s += `  /** effect_updateRaySpinner: the six ray directions (gRaySpinnerDirections) and level_spawnDiscoBallZone's light colours (gRaySpinnerChildColors). */\n`;
    s += `  rayDirections: [${rows(ray, 'gRaySpinnerDirections', 3).map((r) => `[${r.join(', ')}]`).join(', ')}] as [number, number, number][],\n`;
    s += `  rayColours: [${Array.from({ length: colours.length / 3 }, (_, i) => `[${colours.slice(i * 3, i * 3 + 3).join(', ')}]`).join(', ')}] as [number, number, number][],\n`;
    s += `  /** light_setDaylight: gAmbientColour with the daylight on and off, and the level's background colour with it on. */\n`;
    s += `  daylightOnAmbient: [${day.join(', ')}] as [number, number, number], daylightOffAmbient: [${night.join(', ')}] as [number, number, number],\n`;
    s += `  daylightOnBackground: [${dayBg.join(', ')}] as [number, number, number],\n`;
    s += '};\n';
  }
  return s;
}

/**
 * levelscene.ts: code constants of the level scene assembly (src/formats/level/): the fog presets of
 * src/game/Env/Fog/fog.c, the behaviour table of src/game/Level/ObjectTables/objecttables.c and the
 * character type rows of src/game/Player/SpawnPoint/spawnpoint.c (player_getBaseCharacterType).
 */
function genLevelScene(): string {
  const strip = (s: string) => s.replace(/\/\*[\s\S]*?\*\//g, '').replace(/\/\/.*$/gm, '');
  const read = readSame;
  let s = '// GENERATED by scripts/gen.ts from the decomp sources. Do not edit.\n\n';
  {
    const file = locateDef('gFogPresets');
    const m = /static FogPreset gFogPresets\[(\d+)\] = \{([\s\S]*?)\n\};/.exec(read(file));
    if (!m) throw new Error(`gFogPresets not found in ${file}`);
    const rows = [...strip(m[2]).matchAll(/\{\s*\{([^}]*)\},([^}]*)\}/g)].map((r) => ({
      colour: r[1].split(',').map((x) => Number(x.trim())),
      rest: r[2].split(',').map((x) => x.trim()).filter(Boolean).map(Number),
    }));
    if (rows.length !== Number(m[1]) || rows.some((r) => r.colour.length !== 4 || r.rest.length !== 6 || [...r.colour, ...r.rest].some(Number.isNaN)))
      throw new Error(`gFogPresets: cannot parse the ${m[1]} rows`);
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
    const m = /ObjectBehavior gObjectBehaviors\[(\d+)\] = \{([\s\S]*?)\n\};/.exec(read(file));
    if (!m) throw new Error(`gObjectBehaviors not found in ${file}`);
    const rows = [...strip(m[2]).matchAll(/\{\s*(\w+),\s*(\w+),\s*(\w+)\s*\}/g)].map((r) => [r[1], r[2], r[3]]);
    if (rows.length !== Number(m[1])) throw new Error(`gObjectBehaviors: ${rows.length} rows, expected ${m[1]}`);
    const fn = (x: string) => (x === 'NULL' || x === '0' ? '' : x);
    s += `/** gObjectBehaviors (${file}), by ObjectSpawn.behavior.index: moveProc, onContact, contactNonPlayers ('' = NULL). */\n`;
    s += 'export const OBJECT_BEHAVIORS: readonly { moveProc: string; onContact: string; contactNonPlayers: number }[] = [\n';
    for (const [a, b, c] of rows) s += `  { moveProc: '${fn(a)}', onContact: '${fn(b)}', contactNonPlayers: ${Number(c)} },\n`;
    s += '];\n\n';
  }
  {
    const file = locateDef('gCharacterTypeGroups');
    // The tables are the same in every version, but player_getBaseCharacterType's row count is not (debug's own
    // tables are the ROM's data), so the tables are compared version by version, not the whole file.
    matchSame(file, /gCharacterTypeGroups\[(\d+)\] = \{([^}]*)\}/, 'gCharacterTypeGroups');
    matchSame(file, /gCharacterTypeGroupLengths\[\d+\] = \{([^}]*)\}/, 'gCharacterTypeGroupLengths');
    const src = versionTexts(file).us;
    const types = new Map(enumSameInEveryVersion('include/structs.h', 'CharacterType').map(([v, n]) => [n, v]));
    const ptrs = /gCharacterTypeGroups\[(\d+)\] = \{([^}]*)\}/.exec(src);
    const lens = /gCharacterTypeGroupLengths\[\d+\] = \{([^}]*)\}/.exec(src);
    if (!ptrs || !lens) throw new Error(`gCharacterTypeGroups not found in ${file}`);
    const lengths = lens[1].split(',').map((x) => Number(x.trim()));
    const rows = ptrs[2].split(',').map((x) => x.trim()).filter(Boolean).map((name, i) => {
      const r = new RegExp(`const u8 ${name}\\[\\] = \\{([^}]*)\\}`).exec(src);
      if (!r) throw new Error(`${name} not found in ${file}`);
      const ids = strip(r[1]).split(',').map((x) => x.trim()).filter(Boolean).map((x) => (/^(0x[0-9A-Fa-f]+|\d+)$/.test(x) ? Number(x) : types.get(x)));
      if (ids.some((x) => x === undefined) || ids.length !== lengths[i]) throw new Error(`${name}: cannot resolve its ${lengths[i]} ids`);
      return ids as number[];
    });
    if (rows.length !== Number(ptrs[1])) throw new Error(`gCharacterTypeGroups: ${rows.length} rows, expected ${ptrs[1]}`);
    s += `/** gCharacterTypeGroups (${file}): player_getBaseCharacterType maps a model to the first id of its row (the bank 02 clip owner). */\n`;
    s += `export const CHARACTER_TYPE_GROUPS: readonly (readonly number[])[] = [\n${rows.map((r) => `  [${r.map((x) => `0x${x.toString(16).toUpperCase()}`).join(', ')}],`).join('\n')}\n];\n`;
  }
  {
    // gSubModelLists: per ModelDef.subModelList, the model's ids (subModelCount LODs, then extraModelCount models).
    const file = locateDef('gSubModelLists');
    const src = strip(read(file));
    const types = new Map(enumSameInEveryVersion('include/structs.h', 'CharacterType').map(([v, n]) => [n, v]));
    const ptrs = /gSubModelLists\[(\d+)\] = \{([^}]*)\}/.exec(src);
    if (!ptrs) throw new Error(`gSubModelLists not found in ${file}`);
    const rows = ptrs[2].split(',').map((x) => x.trim()).filter(Boolean).map((name) => {
      if (name === 'NULL') return null;
      const r = new RegExp(`const u8 ${name}\\[\\d+\\] = \\{([^}]*)\\}`).exec(src);
      if (!r) throw new Error(`${name} not found in ${file}`);
      const ids = r[1].split(',').map((x) => x.trim()).filter(Boolean).map((x) => (/^(0x[0-9A-Fa-f]+|\d+)$/.test(x) ? Number(x) : types.get(x)));
      if (ids.some((x) => x === undefined)) throw new Error(`${name}: cannot resolve its ids`);
      return ids as number[];
    });
    if (rows.length !== Number(ptrs[1])) throw new Error(`gSubModelLists: ${rows.length} rows, expected ${ptrs[1]}`);
    s += `/** gSubModelLists (${file}): per ModelDef.subModelList, Actor.modelIds (the LODs first; actor_selectLod). */\n`;
    s += `export const SUB_MODEL_LISTS: readonly (readonly number[] | null)[] = [\n${rows.map((r) => (r ? `  [${r.map((x) => `0x${x.toString(16).toUpperCase()}`).join(', ')}],` : '  null,')).join('\n')}\n];\n`;
  }
  return s;
}

/**
 * heldprop.ts: the choices of attach_hookHeldProp (src/game/Attach/Attachment/attachment.c, gAttachHooks[5]), the
 * hook that picks a held prop's animation (and for some models its bone and parent set) from its owner's model and
 * anim id. The C switch is copied as it stands and only re-spelled for TypeScript: `->` becomes `.`, float literals
 * lose their `f`, MODEL_ names become their enum CharacterType values, `return 1` (the hook removes the attachment)
 * returns `remove: true`, and the texture words D_800902D0 / D_800902D4 become their names (the caller reads them).
 * What follows the switch in the C (anim_play, the frame copy from the owner) is in runtime/attachments.ts.
 */
function genHeldProp(): string {
  const file = locateDef('attach_hookHeldProp');
  // The switch is copied as text for every version: a version conditional that changes the function stops the generator.
  const body = matchSame(file, /s32 attach_hookHeldProp\(ModelAttachment \*att, Actor \*owner\) \{([\s\S]*?)\n\}\n/, 'attach_hookHeldProp')[1];
  const start = body.indexOf('    switch (owner->character_type) {');
  const end = body.indexOf('    if (animId != -1) {');
  if (start < 0 || end < start) throw new Error('attach_hookHeldProp: the switch on owner->character_type was not found');
  const types = new Map(enumSameInEveryVersion('include/structs.h', 'CharacterType').map(([v, n]) => [n, v]));
  let sw = body.slice(start, end).replace(/\/\*[\s\S]*?\*\//g, '').replace(/\/\/.*$/gm, '').replace(/[ \t]+$/gm, '').replace(/^ {4}/gm, '');
  sw = sw
    .replace(/\b(owner|att)->/g, '$1.')
    .replace(/owner\.taskint\[(\d)\]/g, 'owner.taskint$1')
    .replace(/(\d+\.\d+)f\b/g, '$1')
    .replace(/\breturn 1;/g, 'return { animId, syncAll, remove: true };')
    .replace(/\bFALSE\b/g, 'false')
    .replace(/\bTRUE\b/g, 'true')
    .replace(/\b(D_800902D[04])\b/g, "'$1'")
    .replace(/\bMODEL_[A-Z0-9_]+\b/g, (n) => {
      const v = types.get(n);
      if (v === undefined) throw new Error(`attach_hookHeldProp: unknown ${n}`);
      return `0x${v.toString(16).toUpperCase()} /* ${n} */`;
    });
  // Anything C-only left over (a cast, an arrow, a call) would be a silent mistranslation: refuse it.
  const left = /->|\(\s*(s32|u8|u16|f32)\s*\)|[A-Za-z_]\w*\s*\((?!owner|att)/.exec(sw.replace(/\b(switch|if)\s*\(/g, ''));
  if (left) throw new Error(`attach_hookHeldProp: cannot translate "${left[0]}"`);
  let s = `// GENERATED by scripts/gen.ts from ${file} (attach_hookHeldProp). Do not edit.\n\n`;
  s += '/** What attach_hookHeldProp reads of the owner (Actor). `state` is Actor.animseq.uh, the anim id it plays. */\n';
  s += 'export interface HeldPropOwner {\n  character_type: number;\n  drawtype: number;\n  speed: number;\n  ygrav: number;\n  taskint1: number;\n}\n\n';
  s += '/** The ModelAttachment fields the hook reads and writes (`model` is a US bank 09 id). */\n';
  s += 'export interface HeldPropAtt {\n  model: number;\n  bone: number;\n  parentSet: number;\n  parentMtx: number;\n  seg6Id?: \'D_800902D0\' | \'D_800902D4\';\n}\n\n';
  s += '/** The switch of attach_hookHeldProp: the anim the prop plays (-1: keep the one it plays), whether the blend is copied too, and `remove` when the hook removes the attachment. */\n';
  s += 'export function heldPropChoice(owner: HeldPropOwner, att: HeldPropAtt, state: number): { animId: number; syncAll: boolean; remove: boolean } {\n';
  s += '  let animId = -1;\n  let syncAll = true;\n';
  s += sw.split('\n').filter((l) => l.trim()).map((l) => `  ${l}`).join('\n');
  s += '\n  return { animId, syncAll, remove: false };\n}\n';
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
