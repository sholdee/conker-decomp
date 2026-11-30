// View of one animation clip (bank 02 or 0A, header or frames entry): its header, who plays it, and the skeleton.

import { useMemo, useState } from 'preact/hooks';
import type { ViewProps } from '../../ui/views.ts';
import { ANIM_FPS } from './export.ts';
import { ANIM_FLAG_END_TURN, ANIM_FLAG_QUAT_LERP, ANIM_FLAG_ROOT_MOTION, ANIM_FLAG_TRANSLATIONS } from './header.ts';
import type { AnimClipValue } from './index.ts';
import { SkeletonPlayer } from './SkeletonPlayer.tsx';

export const flagNames = (f: number) =>
  [
    f & ANIM_FLAG_TRANSLATIONS && 'bone translations',
    f & ANIM_FLAG_ROOT_MOTION && 'root motion',
    f & ANIM_FLAG_END_TURN && 'end turn',
    f & ANIM_FLAG_QUAT_LERP && 'quaternion lerp',
  ]
    .filter(Boolean)
    .join(', ') || 'none';

const sec = { display: 'flex', flexDirection: 'column', gap: '12px', padding: '16px' } as const;
const table = { borderCollapse: 'collapse', fontSize: '13px', fontVariantNumeric: 'tabular-nums' } as const;
const cell = { padding: '2px 10px 2px 0', borderBottom: '1px solid var(--line)', textAlign: 'left', verticalAlign: 'top' } as const;

export function ClipSummary({ v }: { v: AnimClipValue }) {
  const h = v.header;
  return (
    <dl class="kv">
      <dt>Owner</dt>
      <dd>{v.ownerName}</dd>
      <dt>Clip</dt>
      <dd>
        {v.clip} (entries {v.clip * 2} and {v.clip * 2 + 1})
      </dd>
      <dt>Frames</dt>
      <dd>
        {v.numFrames} at {ANIM_FPS} fps ({(v.numFrames / ANIM_FPS).toFixed(2)} s); {v.storedFrames} stored, one every {h.step}
        {v.playedFrames !== v.storedFrames ? `; the game reads ${v.playedFrames}` : ''}
      </dd>
      <dt>Bones</dt>
      <dd>
        {h.numBones}, {h.translated.filter(Boolean).length} with translations
      </dd>
      <dt>Channels</dt>
      <dd>
        {v.animatedChannels} of {v.totalChannels} vary; {h.frameBytes} of {h.frameSize} bytes per frame ({h.frameBits} bits)
      </dd>
      <dt>Flags</dt>
      <dd>
        0x{h.flags.toString(16).toUpperCase().padStart(2, '0')}: {flagNames(h.flags)}
        {h.rootMotionEnd !== undefined ? `; root ends at Z ${(h.rootMotionEnd / 32).toFixed(1)}` : ''}
        {h.endTurn !== undefined ? `; end turn ${h.endTurn}` : ''}
      </dd>
      {h.layout === 'early' && (
        <>
          <dt>Layout</dt>
          <dd>early header (no bytes 8-9): step 1, descriptors from 0x8</dd>
        </>
      )}
      {v.dead.length > 0 && (
        <>
          <dt>Never read (padding)</dt>
          <dd>{v.dead.join('; ')}</dd>
        </>
      )}
    </dl>
  );
}

export function ClipUses({ v }: { v: AnimClipValue }) {
  if (!v.uses.length) return null;
  return (
    <table style={table}>
      <thead>
        <tr>
          <th style={cell}>Anim</th>
          <th style={cell}>State proc (at the end)</th>
          <th style={cell}>Timed events</th>
        </tr>
      </thead>
      <tbody>
        {v.uses.map((u) => (
          <tr>
            <td style={cell}>0x{u.anim.toString(16).toUpperCase()}</td>
            <td style={cell}>
              <code>{u.stateProc || `#${u.state}`}</code>
            </td>
            <td style={cell}>
              {u.events
                .filter((e) => e.time < 900)
                .map((e) => (
                  <div>
                    <span class="fine">{e.time.toFixed(1)}</span> <code>{e.proc || `#${e.id}`}</code> <span class="fine">{e.parameter}</span>
                  </div>
                ))}
            </td>
          </tr>
        ))}
      </tbody>
    </table>
  );
}

export default function ClipView({ decoded, client, open }: ViewProps<AnimClipValue>) {
  const v = decoded.value;
  const cands = v.skeleton?.candidates;
  const [pick, setPick] = useState(v.skeleton?.source ?? '');
  const bones = useMemo(() => (cands?.[pick] ?? v.skeleton?.bones) || null, [v, pick]);
  return (
    <div style={sec}>
      <ClipSummary v={v} />
      {v.skeleton && bones ? (
        <>
          <div class="fine">
            Skeleton:{' '}
            {cands ? (
              <select value={pick} onChange={(e) => setPick((e.target as HTMLSelectElement).value)}>
                {Object.keys(cands).map((s) => (
                  <option value={s}>{s}</option>
                ))}
              </select>
            ) : (
              <a href="#" onClick={(e) => (e.preventDefault(), open(v.skeleton!.source))}>
                {v.skeleton.source}
              </a>
            )}{' '}
            ({bones.length} bones{v.skeleton.inferred ? '; no model is paired with this set in the C, picked by bone count' : ''})
          </div>
          <SkeletonPlayer clip={v} bones={bones} client={client} source={pick} />
        </>
      ) : (
        <div class="empty">No skeleton for this clip.</div>
      )}
      <ClipUses v={v} />
    </div>
  );
}
