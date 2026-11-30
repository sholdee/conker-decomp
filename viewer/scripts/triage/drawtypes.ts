// Counts ModelDef.drawType values (bank 0x11, byte 0x12) per version, with the CharacterTypes that use 5.
// src: conker/src/game/Collision/Spawn/spawn.c - obj->drawtype = def->drawType (collision_applyModelDefaults);
//      timedevent.c:event_spawnProjectile / event_spawnAnimProjectile set drawtype 5 on projectiles.
// Usage (in viewer/): scripts/heavy.sh node scripts/triage/drawtypes.ts
// Prints numbers only (values, counts and CharacterType numbers), no ROM bytes.
import { explorer, ALL, hasRom } from '../../test/roms.ts';

for (const v of ALL) {
  if (!hasRom(v)) continue;
  const ex = await explorer(v);
  const n = ex.retailNode([0x11]);
  const counts = new Map<number, number>();
  const five: number[] = [];
  for (const c of n?.children ?? []) {
    if (c.empty || c.isTable) continue;
    const a = ex.retailAsset([0x11, c.path[c.path.length - 1]]);
    if (!a) continue;
    const b = ex.unpacked(a);
    if (b.length <= 0x12) continue;
    const d = b[0x12];
    counts.set(d, (counts.get(d) ?? 0) + 1);
    if (d === 5) five.push(c.path[c.path.length - 1]);
  }
  console.log(`${v}: drawType counts ${[...counts].sort((a, b) => a[0] - b[0]).map(([k, x]) => `${k}:${x}`).join(' ')}; drawType 5 in types ${five.map((x) => '0x' + x.toString(16)).join(' ') || '-'}`);
}
