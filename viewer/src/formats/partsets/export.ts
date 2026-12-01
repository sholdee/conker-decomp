// The character .glb with its parts: every part set the ROM gives the model (spawn records, cutscenes, its anim
// events), each part a node under the joint it follows. Runs in the worker (pure writer, render/gltf.ts).
//
// The parts are posed on the bind pose with the owner in its spawn state (anim 0: Actor.animseq.uh after
// collision_allocAnimState), as the level scene shows them; an animated part (an AnimInstance prop, a child object)
// is baked at that frame. The vertices are stored in the joint's space, so a player that animates the joints moves
// the parts with them. A part that follows another set (parentSet) hangs from the joint its parent follows.

import type { ExportFile } from '../../core/asset.ts';
import type { Explorer } from '../../core/explorer.ts';
import { modelGlb, type GlbOptions, type GltfAttachment } from '../../render/gltf.ts';
import { resolveParts, type ResolvedPart } from '../../runtime/attachments.ts';
import type { AnimClipValue } from '../anim/index.ts';
import { evalBones } from '../anim/character.ts';
import { bindTranslations, skin } from '../cutscene/skin.ts';
import type { DecodedModel } from '../model/common.ts';
import { decodePartSets, type PartSetsValue } from './index.ts';
import { partClipRef, poseParts, slotCount, type PartClip } from './pose.ts';

/** The sets the ROM gives character `type`: its spawn records, cutscene events and the anim events of `v`. */
export function setsOfModel(data: PartSetsValue, type: number, v: DecodedModel): number[] {
  const out = new Set<number>();
  for (const u of data.uses) if (u.type === type) out.add(u.set);
  for (const a of v.anims?.anims ?? []) for (const e of a.events) if (e.proc === 'event_createPartSet') out.add(e.parameter);
  return [...out].filter((s) => data.table.sets[s - 1]).sort((a, b) => a - b);
}

/** The bind pose as world matrices (translations by the summed offsets), 16 floats per slot. */
function bindSlots(v: DecodedModel): Float32Array {
  const n = v.bones.reduce((m, b) => Math.max(m, b.matrix + 1), 1);
  const out = new Float32Array(n * 16);
  for (let i = 0; i < n; i++) out.set([1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1], i * 16);
  for (const b of v.bones) out.set([...b.world, 1], b.matrix * 16 + 12);
  return out;
}

/** The parts of the model's sets as glTF attachments (posed, in their joints' space). */
export async function partAttachments(ex: Explorer, v: DecodedModel, type: number, sets?: number[]): Promise<{ attachments: GltfAttachment[]; extras: Record<string, unknown> }> {
  const data = ex.memo('partsets:value', (ex) => decodePartSets(ex));
  const want = sets ?? setsOfModel(data, type, v);
  const owner = bindSlots(v);
  const drawtype = data.drawTypes[type] ?? 0;
  const jointOf = new Map(v.bones.map((b, i) => [b.matrix, i]));
  const models = new Map<string, DecodedModel | null>();
  const model = async (id: string | undefined) => {
    if (!id) return null;
    if (!models.has(id)) models.set(id, await ex.decode(id).then((d) => d.value as DecodedModel).catch(() => null));
    return models.get(id)!;
  };
  const clips = new Map<string, PartClip | null>();
  const attachments: GltfAttachment[] = [];
  const listed: Record<string, unknown>[] = [];
  for (const s of want) {
    // A set whose parts follow another set needs that set on the owner too (attach_updateAll frees them otherwise).
    const parents = [...new Set(data.table.sets[s - 1].parts.map((p) => p.parentSet).filter((x) => x && x !== s))];
    const r = resolveParts(data.table, [...parents, s], { type, drawtype, anim: 0 }, { usModel: (m) => data.usIds[m], version: data.version });
    const assetOf = (p: ResolvedPart) => (p.kind === 'child' ? data.childAssets[p.model] : data.attachAssets[p.model]);
    const loaded = new Map<ResolvedPart, DecodedModel | null>();
    for (const p of r.parts) {
      loaded.set(p, await model(assetOf(p)));
      const ref = partClipRef(data, p);
      if (ref && !clips.has(ref.header)) {
        const c = await ex.decode(ref.header).then((d) => d.value as AnimClipValue).catch(() => null);
        clips.set(ref.header, c ? { header: c.header, frames: c.frames, numFrames: c.numFrames, sine: c.sine } : null);
      }
    }
    const posed = poseParts(r.parts, {
      owner,
      hiddenBones: r.ownerHiddenBones,
      ownerFrame: 0,
      ownerScale: [1, 1],
      age: () => 0,
      model: (p) => {
        const m = loaded.get(p);
        return m ? { bones: evalBones(m.bones), slots: slotCount(m.mesh.matrixIds) } : undefined;
      },
      clip: (p) => {
        const ref = partClipRef(data, p);
        return (ref && clips.get(ref.header)) || undefined;
      },
    });
    posed.forEach((pp) => {
      const p = pp.part;
      if (p.set !== s) return;
      const m = loaded.get(p);
      const extras = { partSet: p.set, partSetName: data.names[p.set] ?? null, index: p.index, kind: p.kind, model: p.model, asset: assetOf(p) ?? null, bone: p.bone, mode: p.mode, follows: p.follows ?? null, anim: p.anim ?? null, shownAtSpawn: p.shown, notes: p.notes, hidesOwnerBones: p.hidesOwnerBones };
      listed.push(extras);
      if (!m || !pp.matrices) return;
      // The joint it hangs from: its bone, or the bone of the set it follows.
      // (attach_find(owner, parentSet, 0): the newest attachment of that set, as poseParts takes it.)
      const parent = p.follows ? [...r.parts].reverse().find((q) => q.kind === 'attachment' && q.set === p.follows!.set && q.shown) : undefined;
      const slot = parent ? parent.bone : p.bone;
      const joint = jointOf.get(slot);
      if (joint === undefined) return;
      const positions = new Float32Array(m.mesh.positions.length);
      const normals = new Float32Array(m.mesh.normals.length);
      skin({ positions: m.mesh.positions, normals: m.mesh.normals, matrixIds: m.mesh.matrixIds, bind: bindTranslations(m.bones) }, pp.matrices, pp.matrices.subarray(0, 16), positions, normals);
      const w = v.bones[joint].world;
      for (let i = 0; i < positions.length; i += 3) {
        positions[i] -= w[0];
        positions[i + 1] -= w[1];
        positions[i + 2] -= w[2];
      }
      attachments.push({
        name: `part set 0x${p.set.toString(16)} ${p.kind} 0x${p.model.toString(16)} #${p.index}`,
        bone: joint,
        model: { ...m, bones: [], mesh: { ...m.mesh, positions, normals } },
        extras: { ...extras, joint, posedAt: 'bind pose, owner anim 0 (spawn); an animated part at its frame then' },
      });
    });
  }
  return { attachments, extras: { partSets: want, parts: listed } };
}

/** The character .glb (bind pose) with every part set of the model. */
export async function characterPartsGlb(ex: Explorer, v: DecodedModel, type: number, name: string, opts: GlbOptions = {}): Promise<ExportFile[]> {
  const { attachments, extras } = await partAttachments(ex, v, type);
  return [{ name: `${name}_parts.glb`, mime: 'model/gltf-binary', data: modelGlb(v, name, { ...opts, attachments, extras: { ...(opts.extras ?? {}), ...extras } }) }];
}
