// Which bank-00 particle files the levels pick (docs/formats/open-questions.md, "Textures").
// src: conker/src/game/Sprite/LevelSpriteSetup/levelspritesetup.c:sprite_initParticleSlots, sprite_loadParticleTextures
//   rom_loadPathInto(gParticleSlotResources, 0x3C, 3, 12, levelId, 10): 15 ParticleResource { u16 id; u16 flags; },
//   id 0xFF = none; only those ids are loaded with rom_findPath(2, 0, id).
// Usage (in viewer/): scripts/heavy.sh node scripts/triage/particle-slots.ts
// Prints numbers only (ids and level numbers), no ROM bytes.
import { explorer, ALL, hasRom } from '../../test/roms.ts';

for (const v of ALL) {
  if (!hasRom(v)) continue;
  const ex = await explorer(v);
  const ids = new Map<number, number[]>();
  for (let lv = 0; lv < 128; lv++) {
    const a = ex.retailAsset([0x0c, lv, 10]);
    if (!a) continue;
    const b = ex.unpacked(a);
    for (let i = 0; i + 4 <= Math.min(b.length, 60); i += 4) {
      const id = (b[i] << 8) | b[i + 1];
      if (id === 0xff) continue;
      if (!ids.has(id)) ids.set(id, []);
      ids.get(id)!.push(lv);
    }
  }
  const n = ex.retailNode([0x00]);
  console.log(`${v}: bank 00 has ${n?.children?.length ?? '?'} files; ids the levels pick: ${[...ids.keys()].sort((a, b) => a - b).join(' ')}`);
  const never = [];
  for (let k = 0; k < (n?.children?.length ?? 0); k++) if (!ids.has(k)) never.push(k);
  console.log(`${v}: never picked: ${never.join(' ')}`);
}
