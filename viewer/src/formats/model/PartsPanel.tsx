// The part sets of a character model in the model view: which sets the ROM gives this model (spawn records,
// cutscene events, its own anim events), a selector, a switch, and the parts the selected sets resolve to in the
// owner's current anim (runtime/attachments.ts). The parts follow the animated skeleton: the viewer calls back with
// every pose (render/viewer.ts:onPose) and the rig skins them on it (render/parts.ts). The link keeps the sets (`ps`)
// and the switch (`pt`).
//
// src: src/game/Collision/Spawn/spawn.c:collision_createPartSet; src/game/Event/TimedEvent/timedevent.c:event_createPartSet

import { useEffect, useMemo, useRef, useState } from 'preact/hooks';
import { resolveParts, type ResolvedParts } from '../../runtime/attachments.ts';
import { PartLoader, PartRig, partAsset } from '../../render/parts.ts';
import type { ModelViewer, PoseInfo } from '../../render/viewer.ts';
import type { Client } from '../../ui/client.ts';
import { currentParams, decodeFlag, decodeList, encodeFlag, encodeList, writeParams } from '../../ui/hashstate.ts';
import type { DecodedModel } from './common.ts';
import { PART_SETS_ASSET, type PartSetsValue } from '../partsets/index.ts';

const hex = (n: number) => `0x${n.toString(16).toUpperCase()}`;

/** The sets an anim's timed events create and remove by frame `frame` (event_createPartSet, event_removePartSet). */
export function animEventSets(v: DecodedModel, anim: number | null, frame: number): { on: number[]; off: number[] } {
  const a = anim === null ? undefined : v.anims?.anims.find((x) => x.anim === anim);
  const on = new Set<number>();
  const off = new Set<number>();
  for (const e of a?.events ?? []) {
    if (e.time > frame) continue;
    if (e.proc === 'event_createPartSet') {
      on.add(e.parameter);
      off.delete(e.parameter);
    } else if (e.proc === 'event_removePartSet') {
      on.delete(e.parameter);
      off.add(e.parameter);
    }
  }
  return { on: [...on], off: [...off] };
}

/** Every set an anim event of the model creates, with the anims. */
function eventSets(v: DecodedModel): Map<number, number[]> {
  const out = new Map<number, number[]>();
  for (const a of v.anims?.anims ?? []) for (const e of a.events) if (e.proc === 'event_createPartSet' && a.anim !== null) out.set(e.parameter, [...(out.get(e.parameter) ?? []), a.anim]);
  return out;
}

export function PartsPanel(props: { v: DecodedModel; type: number; client: Client; assetId: string; viewer: () => ModelViewer | null; ready: unknown; open: (id: string) => void; visible: boolean }) {
  const { v, type } = props;
  const [data, setData] = useState<PartSetsValue | null>(null);
  const [error, setError] = useState<string | null>(null);
  const [sets, setSets] = useState<number[]>(() => decodeList(currentParams().ps) ?? []);
  const [shown, setShown] = useState(() => decodeFlag(currentParams().pt, true));
  const [resolved, setResolved] = useState<ResolvedParts | null>(null);
  const [rig, setRig] = useState<PartRig | null>(null);
  const lastHidden = useRef(0);
  const poseRef = useRef<PoseInfo>({ anim: null, frame: 0 });
  const [poseGen, setPoseGen] = useState(0);

  useEffect(() => {
    let alive = true;
    props.client
      .decode(PART_SETS_ASSET)
      .then((d) => alive && setData(d.value as PartSetsValue))
      .catch((e) => alive && setError((e as Error).message));
    return () => {
      alive = false;
    };
  }, [props.client]);

  // The sets this model carries in the ROM.
  const uses = useMemo(() => {
    const m = new Map<number, { spawn: number; cutscene: number; anims: number[] }>();
    for (const u of data?.uses ?? []) {
      if (u.type !== type) continue;
      const e = m.get(u.set) ?? { spawn: 0, cutscene: 0, anims: [] };
      e[u.kind]++;
      m.set(u.set, e);
    }
    for (const [s, anims] of eventSets(v)) {
      const e = m.get(s) ?? { spawn: 0, cutscene: 0, anims: [] };
      e.anims = anims;
      m.set(s, e);
    }
    return [...m].sort((a, b) => a[0] - b[0]);
  }, [data, type, v]);

  // The rig lives with the viewer.
  useEffect(() => {
    const vw = props.viewer();
    if (!data || !vw) return;
    const r = new PartRig(new PartLoader(props.client, data));
    setRig(r);
    const off = vw.addAddon(r);
    const offPose = vw.onPose((m, info) => {
      const changed = info.anim !== poseRef.current.anim || events(info.anim, info.frame) !== events(poseRef.current.anim, poseRef.current.frame);
      poseRef.current = info;
      if (changed) setPoseGen((g) => g + 1);
      r.pose({ owner: m, hiddenBones: lastHidden.current, ownerFrame: info.frame, ownerScale: [1, 1], age: () => info.frame });
    });
    return () => {
      offPose();
      off();
      vw.setHiddenBones(0);
      r.dispose();
      setRig(null);
    };
  }, [data, props.ready]);

  const events = (anim: number | null, frame: number) => {
    const e = animEventSets(v, anim, frame);
    return `${e.on.join(',')}/${e.off.join(',')}`;
  };

  // Resolve: the chosen sets plus what the current anim's events have created, in the owner's current anim.
  useEffect(() => {
    const r = rig;
    const vw = props.viewer();
    if (!data || !r || !vw) return;
    const info = poseRef.current;
    const ev = animEventSets(v, info.anim, info.frame);
    const active = shown ? [...sets.filter((s) => !ev.off.includes(s)), ...ev.on] : [];
    const res = resolveParts(data.table, active, { type, drawtype: data.drawTypes[type] ?? 0, anim: info.anim ?? undefined, frame: info.frame }, { usModel: (m) => data.usIds[m], version: data.version });
    setResolved(res);
    let alive = true;
    r.setParts(res.parts).then(() => {
      if (!alive) return;
      lastHidden.current = res.ownerHiddenBones;
      vw.setHiddenBones(res.ownerHiddenBones);
      const p = vw.currentPose();
      r.pose({ owner: p.matrices, hiddenBones: res.ownerHiddenBones, ownerFrame: p.info.frame, ownerScale: [1, 1], age: () => p.info.frame });
      vw.requestRender();
    });
    return () => {
      alive = false;
    };
  }, [data, sets, shown, poseGen, rig]);

  useEffect(() => {
    writeParams(props.assetId, { ps: sets.length ? encodeList(sets) : '', pt: encodeFlag(shown, true) });
  }, [sets, shown]);

  if (!props.visible) return null;
  const toggleSet = (s: number) => setSets(sets.includes(s) ? sets.filter((x) => x !== s) : [...sets, s]);
  if (error) return <p class="fine warn">Part sets: {error}</p>;
  if (!data) return <p class="fine">Loading the part sets…</p>;
  const setRow = (s: number, meta: string) => (
    <label class="mv-row" key={s} title={data.table.sets[s - 1]?.parts.map((p) => `${p.type === 0 ? 'child object' : 'attachment'} model ${hex(p.model)} at bone ${p.bone}`).join('; ')}>
      <input type="checkbox" checked={sets.includes(s)} onChange={() => toggleSet(s)} />
      <span class="lbl">
        {hex(s)} {data.names[s] ? <code>{data.names[s]}</code> : null}
      </span>
      <span class="meta">{meta}</span>
    </label>
  );
  // The sets the ROM gives the model, and the other sets that are selected.
  const own = new Set([...uses.map(([s]) => s), ...sets]);
  const extra = sets.filter((s) => !uses.some(([u]) => u === s) && data.table.sets[s - 1]).sort((a, b) => a - b);
  return (
    <div class="mv-parts">
      <h4>Part sets</h4>
      <label class="mv-row">
        <input type="checkbox" checked={shown} onChange={() => setShown(!shown)} />
        <span class="lbl">Show parts</span>
        <span class="meta">{resolved ? `${resolved.parts.filter((p) => p.shown).length} drawn` : ''}</span>
      </label>
      {resolved && resolved.parts.length > 0 && (
        <>
          {resolved.parts.map((p) => {
            const id = partAsset(data, p);
            return (
              <div class="mv-row mv-slot" key={`${p.set}:${p.index}`} title={p.notes.join('\n')}>
                <span class="lbl">
                  {id ? (
                    <a
                      href="#"
                      onClick={(e) => {
                        e.preventDefault();
                        props.open(id);
                      }}
                    >
                      {p.kind === 'child' ? 'child' : 'attachment'} {hex(p.model)}
                    </a>
                  ) : (
                    `${p.kind} ${hex(p.model)} (no asset)`
                  )}{' '}
                  <span class="fine">set {hex(p.set)}</span>
                </span>
                <span class={`meta${p.shown ? '' : ' warn'}`}>
                  {p.shown ? `bone ${p.bone}${p.follows ? ` → set ${hex(p.follows.set)} matrix ${p.follows.mtx}` : ''} · ${p.mode}${p.anim ? ` · anim ${p.anim.bank === 0x0a ? `0A/${p.anim.set}` : 'own'} #${p.anim.id}` : ''}` : 'removed'}
                </span>
                {p.notes.length > 0 && <span class="fine">{p.notes.join('; ')}</span>}
              </div>
            );
          })}
          {resolved.ownerHiddenBones !== 0 && <p class="fine">The parts hide owner bones {hex(resolved.ownerHiddenBones)} (attach_applyOwnerEffects: bone_collapseMaskedBones zeroes those matrices).</p>}
          {resolved.missing.length > 0 && <p class="fine warn">Not in gPartSets: {resolved.missing.map(hex).join(', ')}.</p>}
        </>
      )}
      <h4>Sets</h4>
      {uses.length ? (
        uses.map(([s, u]) =>
          setRow(s, [u.spawn ? `${u.spawn} spawn` : '', u.cutscene ? `${u.cutscene} cutscene` : '', u.anims.length ? `anim ${u.anims.map(hex).slice(0, 3).join(', ')}${u.anims.length > 3 ? '…' : ''}` : ''].filter(Boolean).join(' · ')),
        )
      ) : (
        <p class="fine">The ROM gives this model no part set in a spawn record, a cutscene or an anim event.</p>
      )}
      {extra.map((s) => setRow(s, data.table.sets[s - 1].parts.map((p) => hex(p.model)).join(' ')))}
      <details>
        <summary class="fine">Every part set ({data.table.sets.length})</summary>
        {data.table.sets.filter((s) => !own.has(s.id)).map((s) => setRow(s.id, s.parts.map((p) => hex(p.model)).join(' ')))}
      </details>
      <p class="fine">
        Parts resolve for the anim that plays (attach_hookHeldProp picks a held prop's anim from it) and follow its skeleton. Sets created by the anim's own events (event_createPartSet) are added at their frame.
      </p>
    </div>
  );
}
