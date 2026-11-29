// Labels and detail rows for what the level view picks (hover and click), and the assets each one opens. Pure.

import { prettyEnum } from '../../core/banks.ts';
import type { LevelScene } from './types.ts';

export interface PickDetail {
  title: string;
  rows: [string, string][];
  /** Assets to open: [label, asset id]. */
  open: [string, string][];
}

const hex = (n: number, w = 0) => '0x' + (n >>> 0).toString(16).toUpperCase().padStart(w, '0');
const xyz = (p: readonly number[]) => p.map((x) => Math.round(x * 10) / 10).join(', ');
const num = (x: number) => String(Number(x.toPrecision(6)));
const pretty = (s: string) => (/^[A-Z0-9_]+$/.test(s) ? prettyEnum(s) : s);

/** Asset ids of the level data pieces in this ROM's numbering (US, EU and debug share the bank numbers below 0x18). */
function pieces(v: LevelScene) {
  const L = v.level;
  return {
    objects: `t/11/${L}`,
    grouped: `t/12/${L}/2`,
    aim: `t/12/${L}/3`,
    links: `t/12/${L}/4`,
    zones: `t/12/${L}/5`,
    spawns: `t/12/${L}/6`,
    cameras: `t/12/${L}/8`,
    cylinders: `t/12/${L}/9`,
    records: `t/14/${L}`,
    paths: `t/16/${L}`,
  };
}

export function pickLabel(v: LevelScene, kind: string, index: number): string {
  switch (kind) {
    case 'object': {
      const o = v.objects[index];
      if (!o) return `object ${index}`;
      const m = o.model.kind === 'object' ? `object model ${o.model.id}` : `level model ${o.model.part}`;
      return `Object ${index} · ${m}${o.behaviorName ? ` · ${o.behaviorName}` : ''}${o.drawn ? '' : ' (hidden at load)'}`;
    }
    case 'character': {
      const c = v.characters[index];
      if (!c) return `character ${index}`;
      const which = c.record >= 0 ? ` · spawn record ${c.record}` : c.player ? ` · player ${c.player}` : ` · base record ${c.base}`;
      return `${pretty(c.typeName)}${which}${c.atLoad ? '' : ' (scripted)'}`;
    }
    case 'zone': {
      const z = v.zones[index];
      return z ? `Zone ${index} · ${pretty(z.typeName.replace(/^ZONE_TYPE_/, ''))} · ${pretty(z.areaName.replace(/^ZONE_AREA_/, ''))}` : `zone ${index}`;
    }
    case 'aim':
      return `Aim point ${index}`;
    case 'link':
      return `Link group ${index}`;
    case 'spawn':
      return `Spawn point ${index}`;
    case 'camera':
      return `Camera pose ${index}`;
    case 'cylinder': {
      const c = v.cylinders[index];
      return c ? `Cylinder ${c.index} of set ${c.set} (id ${c.id})${c.keepOut ? ' · keep-out' : ''}` : `cylinder ${index}`;
    }
    case 'pathNode': {
      const n = v.pathGraph?.nodes[index];
      return n ? `Path node ${index} · layer ${n.layer} · type ${n.type}` : `path node ${index}`;
    }
    case 'spawnPath':
      return `Spawn path of record ${index}`;
    case 'mesh':
      return `Level mesh ${index}`;
    case 'collision': {
      const w = v.collision.map0?.materials?.[index];
      return `Collision triangle ${index}${w !== undefined ? ` · surface ${w & 0x1f} (${hex(w, 8)})` : ''}`;
    }
    case 'map1':
      return 'Collision map 1 (level display list 3)';
    case 'map2': {
      const o = v.collision.map2?.objects[index];
      return `Collision map 2 triangle ${index}${o !== undefined ? ` · object ${o}` : ''}`;
    }
  }
  return `${kind} ${index}`;
}

export function pickDetail(v: LevelScene, kind: string, index: number): PickDetail {
  const p = pieces(v);
  const title = pickLabel(v, kind, index);
  switch (kind) {
    case 'object': {
      const o = v.objects[index];
      if (!o) break;
      const open: [string, string][] = [];
      if (o.model.asset) open.push([o.model.kind === 'object' ? 'Object model' : 'Level model table', o.model.asset]);
      open.push([o.list === 'ungrouped' ? 'Object spawns (0x0B)' : 'Grouped spawns (0x0C/2)', o.list === 'ungrouped' ? p.objects : p.grouped]);
      return {
        title,
        open,
        rows: [
          ['List', `${o.list}, record ${o.spawn}`],
          ['Model', o.model.kind === 'object' ? `bank 0x03 model ${o.model.id} (displayList 0)` : `level model ${o.model.part} of bank 0x04`],
          ['Position', xyz(o.pos)],
          ['Rotation', `${xyz(o.rot)}°`],
          ['Scale', o.scale.map(num).join(', ')],
          ['At load', o.drawn ? 'drawn' : (o.hidden ?? o.skipped ?? 'not drawn')],
          ...(o.zoneCulled
            ? ([['Zone culling', 'effectFlags 0x100: hidden from a camera when the zone-tree leaf at the object lacks the view bit (zone_isPointHiddenFromView; the Zone culling option)']] as [string, string][])
            : []),
          ...(o.cpuTransformed
            ? ([['Vertices', 'state bit 0: moved on the CPU at load (level_prepareObjects), drawn with an identity matrix; normals stay in model space']] as [string, string][])
            : []),
          ['Behaviour', o.behavior === null ? 'a function address' : `${o.behavior}: ${o.behaviorName || 'none'}`],
          ['Collision', o.collides ? (o.staticCollision ? 'map 2, static (viewFlags 0x80)' : 'map 2, moved by its behaviour') : 'none (object_status & 0x60 = 0x20)'],
          ['Unique id', o.id ? String(o.id) : '0 (picked at load)'],
          ['object_status', hex(o.objectStatus, 2)],
          ['state', `${hex(o.state, 2)}${o.groupSize ? ` (culled with the next ${o.groupSize})` : ''}`],
          ['effectFlags', hex(o.effectFlags, 4)],
          ['Draw distance', String(o.drawDistance)],
          ['Cull radius', `${o.cullRadiusXZ} / ${o.cullRadiusY} (view_testCylinderInView; level_setObjectCullRadius computes it from the vertices when the record has none)`],
          ['Settings from', o.settingsFrom],
        ],
      };
    }
    case 'character': {
      const c = v.characters[index];
      if (!c) break;
      const open: [string, string][] = [];
      if (c.asset) open.push(['Model', c.asset]);
      if (c.pose.clip) open.push(['Spawn clip', c.pose.clip]);
      if (c.gamePose?.clip && c.gamePose.clip !== c.pose.clip) open.push(['After-spawn clip', c.gamePose.clip]);
      if (c.record >= 0) open.push(['Spawn records (0x0E)', p.records]);
      else if (c.player) open.push(['Spawn points (0x0C/6)', p.spawns]);
      return {
        title,
        open,
        rows: [
          ['Type', `${hex(c.type, 2)} ${c.typeName}`],
          ['Position', xyz(c.pos)],
          ['Facing', `theta ${Math.round(c.theta * 10) / 10}°`],
          ['Scale', `${num(c.scale[0])} (x, z) / ${num(c.scale[1])} (y)`],
          ['Spawn', c.why],
          ['Spawn pose', c.pose.note],
          ...(c.gamePose ? ([['After spawn', c.gamePose.note]] as [string, string][]) : []),
          ...(c.cull
            ? ([
                [
                  'Culling',
                  `body cylinder ${c.cull.bodyRadius} at +${c.cull.bodyHeight}; fades out past ${c.cull.cullDistance || 'no limit'}; hidden closer than ${num(c.cull.nearCull)}${c.cull.zoneCulled ? '; zone-culled (objFlags 0x800000)' : ''} (actor_updateCulling)`,
                ],
                ...(new Set(c.cull.lods).size > 1
                  ? ([['LOD models', `${c.cull.lods.map((m) => hex(m, 2)).join(', ')}: by the eye's distance, 500 / 730 / 1500 / 2000 (actor_selectLod; with Game draw distance the view draws the one for its camera)`]] as [string, string][])
                  : []),
              ] as [string, string][])
            : []),
          ['Actor type', c.interaction],
          ...(c.partSet ? ([['Part set', `${hex(c.partSet, 2)} ${c.partSetName}`]] as [string, string][]) : []),
          ...(c.parts?.parts.map((q, k) => [
            `Part ${k + 1}`,
            `${q.kind === 'child' ? 'child object (bank 01)' : 'attachment (bank 09)'} ${hex(q.model, 2)} at bone ${q.bone}${q.follows ? `, following set ${hex(q.follows.set, 2)}` : ''}${q.anim ? `, anim ${q.anim.id}` : ''}: ${q.shown ? 'shown' : 'removed'}${q.notes.length ? ` (${q.notes.join('; ')})` : ''}`,
          ] as [string, string]) ?? []),
          ['Unique id', String(c.uniqueId)],
          ['Flags', hex(c.flags, 4)],
        ],
      };
    }
    case 'zone': {
      const z = v.zones[index];
      if (!z) break;
      return {
        title,
        open: [['Trigger zones (0x0C/5)', p.zones]],
        rows: [
          ['Type', `${z.type} ${z.typeName}`],
          ['Shape', `${z.area} ${z.areaName}`],
          ['Position', xyz(z.pos)],
          ['Size', xyz(z.size)],
          ['Pitch / yaw', `${z.pitch}° / ${z.yaw}°`],
          ['Inactive', String(z.inactive)],
          ['data1-3', z.data.map((d) => hex(d, 8)).join(' ')],
        ],
      };
    }
    case 'aim': {
      const a = v.aimPoints[index];
      if (!a) break;
      return { title, open: [['Aim points (0x0C/3)', p.aim]], rows: [['Position', xyz(a.pos)], ['Radius', String(a.radius)]] };
    }
    case 'link': {
      const g = v.linkGroups[index];
      if (!g) break;
      return { title, open: [['Link groups (0x0C/4)', p.links]], rows: g.members.map((m, i) => [`Member ${i}`, `${m.kindName} ${m.index}${m.pos ? ` at ${xyz(m.pos)}` : ''}`]) };
    }
    case 'spawn': {
      const s = v.spawnPoints[index];
      if (!s) break;
      return { title, open: [['Spawn points (0x0C/6)', p.spawns]], rows: [['Position', xyz(s.pos)], ['Facing', `${s.facing} (${Math.round((s.facing * 360) / 256)}°)`], ['Tilt', String(s.tilt)], ['Camera eye', xyz(s.eye)]] };
    }
    case 'camera': {
      const c = v.camPoses[index];
      if (!c) break;
      return { title, open: [['Camera poses (0x0C/8)', p.cameras]], rows: [['Position', xyz(c.pos)], ['Pitch / yaw / roll', `${c.pitch}° / ${c.yaw}° / ${c.roll}°`]] };
    }
    case 'cylinder': {
      const c = v.cylinders[index];
      if (!c) break;
      return { title, open: [['Cylinder sets (0x0C/9)', p.cylinders]], rows: [['Base', xyz([c.x, c.y, c.z])], ['Height', String(c.h)], ['Radius', String(c.radius)], ['Keep-out', c.keepOut ? 'yes (radius bit 15)' : 'no']] };
    }
    case 'pathNode': {
      const n = v.pathGraph?.nodes[index];
      if (!n || !v.pathGraph) break;
      const links = v.pathGraph.edges.filter(([a, b]) => a === index || b === index).map(([a, b]) => (a === index ? b : a));
      return { title, open: [['Path graph (0x19)', v.pathGraph.asset]], rows: [['Position', xyz(n.pos)], ['Layer', String(n.layer)], ['Id', String(n.id)], ['Type', String(n.type)], ['Links', links.join(', ') || 'none']] };
    }
    case 'spawnPath': {
      const sp = v.spawnPaths.find((s) => s.record === index);
      if (!sp) break;
      return { title, open: [['Spawn paths (0x10)', p.paths], ['Spawn records (0x0E)', p.records]], rows: [['Centre', xyz(sp.points[0])], ['Waypoints', String(sp.points.length - 1)]] };
    }
    case 'mesh': {
      const m = v.meshes[index];
      return { title, open: v.geometry ? [['Level geometry', v.geometry]] : [], rows: m ? [['Role', m.role]] : [] };
    }
    case 'map2': {
      const o = v.collision.map2?.objects[index];
      const ob = o !== undefined ? v.objects[o] : undefined;
      return {
        title,
        open: ob?.model.asset ? [['Object model', ob.model.asset]] : [],
        rows: ob ? [['Object', pickLabel(v, 'object', ob.index)], ['Collision', ob.staticCollision ? 'static: transformed once at load (viewFlags 0x80)' : 'moved by its behaviour; shown at its spawn matrix']] : [],
      };
    }
    case 'collision': {
      const w = v.collision.map0?.materials?.[index];
      return { title, open: v.geometry ? [['Level geometry', v.geometry]] : [], rows: [['Material word', w === undefined ? 'none' : hex(w, 8)], ['Surface type', w === undefined ? '' : String(w & 0x1f)]] };
    }
  }
  return { title, rows: [], open: [] };
}
