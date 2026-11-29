// The on-screen controls, hotkeys and URL state of a 3D viewport (the camera itself is
// render/camera.ts). Put <Viewport3DControls> inside the element that holds the canvas (it must be
// position: relative), and call restoreCamera() once after creating the rig.

import { useEffect, useRef, useState } from 'preact/hooks';
import type { CameraRig } from '../render/camera.ts';
import { currentParams, decodeCamera, decodePresetOnly, encodeCamera, parseHash, PRESETS, writeParams, type Preset } from './hashstate.ts';
import { keyProps, useKeyScope } from './keys.ts';
import { NavButtons } from './ViewportControls.tsx';

/** Applies the camera of the link (#…?cam=… or ?pre=top[&o=1]). Returns true when there was one. */
export function restoreCamera(rig: CameraRig, params = currentParams()): boolean {
  const c = decodeCamera(params);
  if (c) {
    rig.setState(c);
    return true;
  }
  const p = decodePresetOnly(params);
  if (p) {
    rig.setOrtho(p.ortho);
    rig.preset(p.preset);
    rig.fit();
    return true;
  }
  return false;
}

const LABEL: Record<Preset, string> = { front: 'Front', back: 'Back', left: 'Left', right: 'Right', top: 'Top', bottom: 'Bottom' };

export function Viewport3DControls(props: {
  rig: CameraRig | null;
  /** The asset whose link keeps the camera. */
  assetId: string;
  shot?: (scale: number) => Promise<Blob>;
  shotName?: string;
}) {
  const { rig } = props;
  const hovered = useRef(false);
  const near = () => {
    const el = rig?.controls.domElement;
    return hovered.current || (!!el && document.activeElement === el);
  };
  const [ui, setUi] = useState({ ortho: false, preset: undefined as Preset | undefined, flying: false });

  useEffect(() => {
    if (!rig) return;
    const sync = () => {
      const n = { ortho: rig.ortho, preset: rig.currentPreset(), flying: rig.flying };
      setUi((o) => (o.ortho === n.ortho && o.preset === n.preset && o.flying === n.flying ? o : n));
    };
    const write = () => {
      sync();
      // Not while flying: the link keeps the orbit camera the flight ends with.
      if (rig.flying) return;
      writeParams(props.assetId, { cam: '', pre: '', o: '', ...(rig.moved ? encodeCamera(rig.getState()) : {}) });
    };
    const offs = [rig.onChange(write), rig.onFlyChange(write)];
    sync();
    // A link pasted for the same asset: follow it.
    const onHash = () => {
      const p = parseHash(location.hash);
      if (p.route === '/a/' + props.assetId) restoreCamera(rig, p.params);
    };
    addEventListener('hashchange', onHash);
    return () => {
      offs.forEach((f) => f());
      removeEventListener('hashchange', onHash);
    };
  }, [rig, props.assetId]);

  const promote = useKeyScope(
    rig
      ? {
          fit: () => rig.fit(),
          reset: () => rig.reset(),
          zoomIn: () => rig.zoom(1.5),
          zoomOut: () => rig.zoom(1 / 1.5),
          // The arrows pan only while the pointer or the focus is on the view (else they scroll the page).
          panLeft: () => near() && (rig.panStep(-1, 0), true),
          panRight: () => near() && (rig.panStep(1, 0), true),
          panUp: () => near() && (rig.panStep(0, 1), true),
          panDown: () => near() && (rig.panStep(0, -1), true),
          front: () => rig.preset('front'),
          back: () => rig.preset('back'),
          left: () => rig.preset('left'),
          right: () => rig.preset('right'),
          top: () => rig.preset('top'),
          bottom: () => rig.preset('bottom'),
          opposite: () => rig.opposite(),
          ortho: () => rig.setOrtho(!rig.ortho),
          fly: () => rig.setFly(!rig.flying),
          // Esc leaves fly mode first; otherwise it goes on to the app (clear the search).
          escape: () => (rig.flying ? (rig.setFly(false), true) : false),
        }
      : {},
  );
  useEffect(() => {
    // The canvas is the rig's element: hovering or focusing it puts these keys on top.
    const el = rig?.controls.domElement as HTMLElement | null | undefined;
    if (!el) return;
    const enter = () => {
      hovered.current = true;
      promote();
    };
    const leave = () => (hovered.current = false);
    el.addEventListener('pointerenter', enter);
    el.addEventListener('pointerleave', leave);
    el.addEventListener('focus', promote);
    return () => {
      el.removeEventListener('pointerenter', enter);
      el.removeEventListener('pointerleave', leave);
      el.removeEventListener('focus', promote);
    };
  }, [rig]);

  if (!rig) return null;
  return (
    <>
      <div class="vp-view3d" role="toolbar" aria-label="Camera">
        <div class="seg vp-seg" role="group" aria-label="View from">
          {PRESETS.map((p) => (
            <button key={p} aria-pressed={ui.preset === p} {...keyProps(p, `${LABEL[p]} view`)} onClick={() => rig.preset(p)}>
              {LABEL[p]}
            </button>
          ))}
        </div>
        <div class="seg vp-seg" role="group" aria-label="Projection">
          <button aria-pressed={!ui.ortho} {...keyProps('ortho', 'Perspective projection')} onClick={() => rig.setOrtho(false)}>
            Persp
          </button>
          <button aria-pressed={ui.ortho} {...keyProps('ortho', 'Orthographic projection')} onClick={() => rig.setOrtho(true)}>
            Ortho
          </button>
        </div>
        <div class="seg vp-seg">
          <button aria-pressed={ui.flying} {...keyProps('fly', 'Fly mode: WASD or arrows move, Q/E down/up, Shift faster, mouse looks, Esc leaves')} onClick={() => rig.setFly(!rig.flying)}>
            Fly
          </button>
        </div>
      </div>
      {ui.flying && (
        <div class="vp-fly" role="status">
          Fly: <kbd>W</kbd>
          <kbd>A</kbd>
          <kbd>S</kbd>
          <kbd>D</kbd> move · <kbd>Q</kbd>
          <kbd>E</kbd> down/up · <kbd>Shift</kbd> faster · wheel: speed · <kbd>Esc</kbd> leaves
        </div>
      )}
      <NavButtons
        pan={(x, y) => rig.panStep(x, y)}
        zoom={(k) => rig.zoom(k)}
        fit={() => rig.fit()}
        reset={{ label: 'Reset view (default camera)', text: 'Reset', run: () => rig.reset() }}
        shot={props.shot}
        shotName={props.shotName}
      />
    </>
  );
}
