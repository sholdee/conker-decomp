// The run-time state controls of the model view: eyes, expressions, look, level state, render mode
// table, colours and lights, and the runtime texture slots with what fills them.

import { withDaylight, withExpression, type ModelRuntime, type RuntimeState } from '../../runtime/model.ts';
import type { RuntimeFrame } from '../../runtime/model.ts';
import { lightDrivers } from '../../runtime/pointlights.ts';

import type { LightMode } from './applyframe.ts';
export type { LightMode };

const SOURCE: Record<string, string> = {
  game: 'game logic',
  default: 'labelled default',
  none: 'not bound',
};

export function RuntimePanel(props: {
  rt: ModelRuntime;
  state: RuntimeState;
  frame: RuntimeFrame;
  set: (s: RuntimeState) => void;
  lightMode: LightMode;
  setLightMode: (m: LightMode) => void;
}) {
  const { rt, state: s, set, frame } = props;
  const face = rt.face;
  const program = rt.level ? rt.level.levelId : -1;
  // An applied expression sets both eye codes to 10 + its eye textures; the eye state then has no effect.
  const exprEyes = !!s.face && s.face.eyeCode[0] >= 10 && s.face.eyeCode[1] >= 10;
  return (
    <div class="mv-rt">
      {face && s.face && (
        <>
          <h4>Face</h4>
          <label class="mv-row" title="face_requestExpression with priority 3 (expression 0 reverts: face_revertExpression)">
            <span class="lbl">Expression</span>
            <select value={String(s.face.expression)} onChange={(e) => set(withExpression(rt, s, Number((e.target as HTMLSelectElement).value)))}>
              {face.expressions.map((x, i) => (
                <option key={i} value={String(i)}>
                  {i}
                  {face.names[i] ? `: ${face.names[i]}` : ''} (eyes {x.eyeCode.join('/')}
                  {x.swapTexture[0] || x.swapTexture[1] ? `, swap ${x.swapTexture.join('/')}` : ''})
                </option>
              ))}
              {face.expressions.length === 0 && <option value="0">none (no expression table)</option>}
            </select>
          </label>
          <label
            class="mv-row"
            title={
              exprEyes
                ? 'face_applyExpression set Actor.eyeCode to the expression\'s eye textures + 10: actor_updateEyes and blinking leave them alone, so the game shows the expression\'s eyes whatever the eye state (actor_bindSwapTextures)'
                : 'Actor.eyeCode: 0 open, 1 half, 2 closed (ModelDef.texture[eye][state])'
            }
          >
            <span class="lbl">Eye state</span>
            {exprEyes ? (
              <span class="meta">set by the expression (texture table {s.face.eyeCode.map((c) => c - 10).join('/')})</span>
            ) : (
              <select value={String(s.eyeState)} onChange={(e) => set({ ...s, eyeState: Number((e.target as HTMLSelectElement).value) })}>
                <option value="-1">game ({s.face.eyeCode.join('/')})</option>
                <option value="0">open</option>
                <option value="1">half</option>
                <option value="2">closed</option>
              </select>
            )}
          </label>
          <label class="mv-row" title="face_updateBlink and actor_updateEyes, at 30 frames a second (gFrameTicks 2); press Play">
            <input type="checkbox" checked={s.blink} onChange={() => set({ ...s, blink: !s.blink, eyeState: -1 })} />
            <span class="lbl">Blink (game timing)</span>
            <span class="meta">timer {s.face.blinkTimer}</span>
          </label>
        </>
      )}
      {rt.look && (
        <>
          <label class="mv-row" title="aim_turnHead target, actor_setTextureScroll: tiles 4 and 5">
            <span class="lbl">Look yaw</span>
            <input type="range" min={-45} max={45} value={s.look.yaw} onInput={(e) => set({ ...s, look: { ...s.look, yaw: Number((e.target as HTMLInputElement).value) } })} />
            <span class="meta">{s.look.yaw}°</span>
          </label>
          <label class="mv-row">
            <span class="lbl">Look pitch</span>
            <input type="range" min={-15} max={30} value={s.look.pitch} onInput={(e) => set({ ...s, look: { ...s.look, pitch: Number((e.target as HTMLInputElement).value) } })} />
            <span class="meta">{s.look.pitch}°</span>
          </label>
        </>
      )}
      {rt.level && (
        <>
          <h4>Level state</h4>
          <p class="fine">
            setup {rt.level.header?.setupCallback ?? '?'}, update hook {rt.level.header?.updateCallback ?? '?'}, frame {s.frame}
            {s.level && rt.level.header?.updateCallback === 9 ? ` · bounce records ${s.level.bounce.map((r) => r.pos >> 8).join(' ')}` : ''}
            {s.level && rt.level.header?.updateCallback === 10 ? ` · flags ${s.level.flags.join('')}` : ''}
          </p>
          {program >= 0 && rt.slots.some((x) => x.note.includes('effect_bindMaterialTextures')) && (
            <label class="mv-row" title="effect_isMaterialZoneActive: gameplay state (default: inactive)">
              <input type="checkbox" checked={s.zonesActive[0]} onChange={() => set({ ...s, zonesActive: s.zonesActive[0] ? [false, false, false] : [true, true, true] })} />
              <span class="lbl">Material zones active</span>
            </label>
          )}
          {rt.tintPreset !== undefined && (
            <label class="mv-row" title="texture_updateTint runs only while the camera is under water (Camera.SpecialFlags bit 0)">
              <input type="checkbox" checked={s.underwater} onChange={() => set({ ...s, underwater: !s.underwater })} />
              <span class="lbl">Under water tint (preset {rt.tintPreset})</span>
            </label>
          )}
        </>
      )}
      {rt.renderModes.choices.length > 0 && (
        <>
          <h4>Draw state</h4>
          <label class="mv-row" title="The table bound to segment 8">
            <span class="lbl">Render modes</span>
            <select value={s.renderModeOverride} onChange={(e) => set({ ...s, renderModeOverride: (e.target as HTMLSelectElement).value })}>
              <option value="">game rule ({frame.renderModeTable})</option>
              {rt.renderModes.choices.map((c) => (
                <option key={c} value={c}>
                  {c}
                </option>
              ))}
            </select>
          </label>
          {rt.draw !== 'effect' && (
            <label class="mv-row" title="The object's alpha: env alpha, and below 255 the Xlu table">
              <span class="lbl">Alpha</span>
              <input type="range" min={0} max={255} value={s.alpha} onInput={(e) => set({ ...s, alpha: Number((e.target as HTMLInputElement).value) })} />
              <span class="meta">{s.alpha}</span>
            </label>
          )}
          {rt.draw === 'actor' && (
            <label class="mv-row" title="actor_getFogAlpha: the distance fade (255 near, 0 at the fog end); live camera state">
              <span class="lbl">Fog alpha</span>
              <input type="range" min={0} max={255} value={s.fogAlpha} onInput={(e) => set({ ...s, fogAlpha: Number((e.target as HTMLInputElement).value) })} />
              <span class="meta">{s.fogAlpha}</span>
            </label>
          )}
        </>
      )}
      <label class="mv-row" title="game: light_reset and the level light zones (light_pickLights), lit by the rules of the game's microcode; viewer: a fixed preview light (a level file: a white ambient, which shows the vertex colours)">
        <span class="lbl">Lights</span>
        <select value={props.lightMode} onChange={(e) => props.setLightMode((e.target as HTMLSelectElement).value as LightMode)}>
          <option value="game">game ({rt.lights.from.length ? 'level zones' : 'defaults'})</option>
          <option value="viewer">viewer preview</option>
        </select>
      </label>
      {rt.draw === 'level' && rt.lights.daylight && (
        <label
          class="mv-row"
          title={`light_setDaylight at level start follows a task bit of the story: day for a new game (the default), night later. Here it sets ${[rt.lights.daylight.dayAmbient || rt.lights.daylight.nightAmbient ? 'the ambient' : '', rt.lights.daylight.group !== undefined ? `light group ${rt.lights.daylight.group} (off by day)` : ''].filter(Boolean).join(' and ') || 'only the sky'}. Not shown: ${rt.lights.daylight.notPorted.join('; ')}.`}
        >
          <input type="checkbox" checked={s.daylight} disabled={props.lightMode !== 'game'} onChange={() => set(withDaylight(rt, s, !s.daylight))} />
          <span class="lbl">Daylight</span>
          <span class="meta">{s.daylight ? 'day (default: a new game)' : 'night'}</span>
        </label>
      )}
      {rt.draw === 'level' && rt.lights.points.length > 0 && (
        <>
          <label
            class="mv-row"
            title="The level's point lights: the light zones (type 9) and the lights of the level setup routine. The game gives the level mesh the ten nearest to the point 1000 units ahead of the camera (light_pickLights); they follow the camera. Their callbacks (flicker, pulse, jitter) run on the level clock: press Play."
          >
            <input type="checkbox" checked={s.pointLights} disabled={props.lightMode !== 'game'} onChange={() => set({ ...s, pointLights: !s.pointLights })} />
            <span class="lbl">
              Point lights ({frame.lights.picked?.length ?? frame.lights.points.length} of {rt.lights.points.length})
            </span>
            <span class="meta">
              frame {s.frame} · {(s.frame / 30).toFixed(1)} s
            </span>
          </label>
          <details>
            <summary class="fine">The lights and what drives them</summary>
            <ul class="fine">
              {lightDrivers(rt.lights).map((d, i) => {
                const p = rt.lights.points[i];
                const l = s.lights?.lights[i];
                return (
                  <li key={i} title={d.note}>
                    {frame.lights.picked?.includes(i) ? 'picked · ' : ''}
                    {p.source}: radius {l?.radius ?? p.radius} (made with {p.radius}), colour {(l?.colour ?? p.colour).join(', ')}, mask {p.mask}
                    {(l?.disabled ?? p.disabled) ? ', off' : ''} · {d.fn}: {d.status}
                    {d.note ? ` (${d.note})` : ''}
                  </li>
                );
              })}
            </ul>
          </details>
        </>
      )}
      <p class="fine">
        prim {Object.values(frame.colours.prim).join(', ')} · env {Object.values(frame.colours.env).join(', ')} · fog {Object.values(frame.colours.fog).join(', ')} · ambient{' '}
        {frame.lights.ambient.map((x) => Math.round(x * 255)).join(', ')} · directional {frame.lights.directional.map((x) => Math.round(x * 255)).join(', ')}
      </p>
      {rt.slots.length > 0 && <h4>Runtime textures</h4>}
      {rt.slots.map((sl) => (
        <div class="mv-row mv-slot" key={sl.segment} title={sl.note}>
          <span class="lbl">
            segment {sl.segment}: {sl.name}
          </span>
          <span class={`meta${sl.source === 'none' ? ' warn' : ''}`}>{SOURCE[sl.source]}</span>
          {sl.choices.length > 1 ? (
            <select
              aria-label={`Texture for segment ${sl.segment} (${sl.name})`}
              value={String(s.slotOverride[sl.segment] ?? '')}
              onChange={(e) => {
                const v = (e.target as HTMLSelectElement).value;
                const o = { ...s.slotOverride };
                if (v === '') delete o[sl.segment];
                else o[sl.segment] = Number(v);
                set({ ...s, slotOverride: o });
              }}
            >
              <option value="">game: texture {frame.textures[sl.segment] ?? 'none'}</option>
              {sl.choices
                .filter((c, i, a) => c.texture !== undefined && a.findIndex((d) => d.texture === c.texture) === i)
                .map((c) => (
                  <option key={c.texture} value={String(c.texture)}>
                    {c.texture} ({c.from}
                    {c.when ? `, ${c.when}` : ''})
                  </option>
                ))}
            </select>
          ) : (
            <span class="meta">texture {frame.textures[sl.segment] ?? 'none'}</span>
          )}
          <span class="fine note">
            {sl.note}
          </span>
        </div>
      ))}
    </div>
  );
}
