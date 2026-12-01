import { existsSync, readFileSync } from 'node:fs';
import { resolve } from 'node:path';
import { describe, expect, it } from 'vitest';
import { generate, MAP_FILES, readFromDisk, type SourceReader } from '../scripts/gen.ts';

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

describe('scripts/gen.ts', () => {
  it('reads CRLF sources as LF ones', () => {
    const crlf: SourceReader = (f) => readFromDisk(f).replace(/\r?\n/g, '\r\n');
    expect(generate({ read: crlf, map })).toEqual(generate({ map }));
  });

  it('refuses a stray carriage return', () => {
    expect(() => generate({ read: altered('src/game/Env/Fog/fog.c', (s) => s.replace('\n', '\r;\n')) })).toThrow(/fog\.c:1: a carriage return/);
  });

  // [file, what reads it, an edit inside the text that it copies]
  const PATHS: [string, string, (src: string) => string][] = [
    ['src/game/Env/Fog/fog.c', 'levelscene.ts (gFogPresets)', append(EU_ONLY)],
    ['src/game/Level/ObjectTables/objecttables.c', 'levelscene.ts (gObjectBehaviors)', append(EU_ONLY)],
    ['src/game/Player/SpawnPoint/spawnpoint.c', 'levelscene.ts (gCharacterTypeGroups)', append(EU_ONLY)],
    ['src/game/Collision/PartSets/partsets.c', 'levelscene.ts (gSubModelLists)', append(EU_ONLY)],
    ['src/game/Effects/Light/light.c', 'lighttables.ts', append(EU_ONLY)],
    ['src/game/Lighting/LevelLights/levellights.c', 'lighttables.ts (the callbacks)', append(EU_ONLY)],
    ['src/game/Level/LevelSetupLab/levelsetuplab.c', 'lighttables.ts (LAB_LIGHTS)', append(EU_ONLY)],
    ['src/game/Effects/LampParticle/lampparticle.c', 'lighttables.ts (the lamps)', append(EU_ONLY)],
    ['src/game/Particle/SmokeEmitter/smokeemitter.c', 'lighttables.ts (the swing)', append(EU_ONLY)],
    ['src/game/Effects/RaySpinner/rayspinner.c', 'lighttables.ts (the ray spinner)', append(EU_ONLY)],
    ['src/game/Effects/SwayObject/swayobject.c', 'lighttables.ts (the sway light)', append(EU_ONLY)],
    ['src/game_22D1B0.c', 'lighttables.ts (the daylight)', append(EU_ONLY)],
    ['src/game/View/Views/views.c', 'rendermodes.ts', append(EU_ONLY)],
    [
      'src/game/Attach/Attachment/attachment.c',
      'heldprop.ts (the switch of attach_hookHeldProp)',
      (s) => s.replace(/(s32 attach_hookHeldProp\([^)]*\) \{\n[\s\S]*?\n)(    switch \(owner->character_type\) \{)/, `$1${EU_ONLY}$2`),
    ],
  ];
  for (const [file, what, edit] of PATHS) {
    it(`stops on a version conditional in ${file}: ${what}`, () => {
      expect(() => generate({ read: altered(file, edit) })).toThrow(new RegExp(`${file.replace(/[.]/g, '\\.')}.*differs in eu`));
      // and on a conditional that it cannot evaluate
      expect(() => generate({ read: altered(file, (s) => edit(s).replace('#if VERSION == VERSION_EU', '#ifdef EU')) })).toThrow(/#ifdef is not a version conditional/);
    });
  }

  it.skipIf(!map)('stops on a version conditional in src/game/Prop/TextureAnim/textureanim.c (levelscroll.ts, gTexAnims; needs the US linker map)', () => {
    const files = generate({ map });
    for (const f of MAP_FILES) expect(files[f]).toBeTruthy();
    expect(() => generate({ read: altered('src/game/Prop/TextureAnim/textureanim.c', append(EU_ONLY)), map })).toThrow(/textureanim\.c.*differs in eu/);
  });

  it('leaves out the files that need the linker map when it has none', () => {
    const files = generate();
    for (const f of MAP_FILES) expect(files[f]).toBeUndefined();
    expect(Object.keys(files)).toContain('heldprop.ts');
  });
});
