// On-screen controls that every viewport shares (2D, 3D, timelines): pan arrows, zoom +/-, Fit,
// 100% or Reset, and the screenshot button. Each is a real <button> with an aria-label, and its
// tooltip names its hotkey (from ui/keys.ts).

import type { ComponentChildren } from 'preact';
import { useState } from 'preact/hooks';
import { saveBlob } from './download.ts';
import { keyProps } from './keys.ts';

const SHOT_KEY = 'conker-explorer.shot2x';

function load2x(): boolean {
  try {
    return localStorage.getItem(SHOT_KEY) === '1';
  } catch {
    return false;
  }
}

/** Saves a PNG of the viewport at 1x or 2x the screen resolution. */
export function ShotButton(props: { shot: (scale: number) => Promise<Blob>; name: string }) {
  const [x2, setX2] = useState(load2x);
  const [busy, setBusy] = useState(false);
  const run = async () => {
    setBusy(true);
    try {
      const k = x2 ? 2 : 1;
      saveBlob(`${props.name}${k === 2 ? '@2x' : ''}.png`, await props.shot(k), 'image/png');
    } finally {
      setBusy(false);
    }
  };
  return (
    <div class="seg vp-seg" role="group" aria-label="Screenshot">
      <button onClick={run} disabled={busy} title={`Save the view as a PNG at ${x2 ? 'twice' : 'the'} screen resolution`} aria-label="Save a screenshot as PNG">
        {busy ? '…' : 'PNG'}
      </button>
      <button
        aria-pressed={x2}
        aria-label="Screenshot at twice the screen resolution"
        title="2x: render the screenshot again at twice the resolution (not upscaled)"
        onClick={() => {
          setX2(!x2);
          try {
            localStorage.setItem(SHOT_KEY, !x2 ? '1' : '0');
          } catch {
            /* private mode */
          }
        }}
      >
        2x
      </button>
    </div>
  );
}

export interface NavProps {
  /** Pans by a fraction of the viewport: +x looks further right, +y looks further up. */
  pan?: (fx: number, fy: number) => void;
  /** Zooms by k (> 1 zooms in). */
  zoom: (k: number) => void;
  fit: () => void;
  /** The 0 key: 100% in 2D, Reset view in 3D. */
  reset?: { label: string; text: string; run: () => void };
  shot?: (scale: number) => Promise<Blob>;
  shotName?: string;
  /** Extra controls placed before the zoom buttons. */
  children?: ComponentChildren;
  /** CSS class for placement ('vp-nav' floats over a viewport, 'vp-bar' sits in a toolbar). */
  class?: string;
}

/** The common navigation buttons. */
export function NavButtons(p: NavProps) {
  const step = 1.5;
  return (
    <div class={p.class ?? 'vp-nav'} role="toolbar" aria-label="View controls">
      {p.children}
      {p.pan && (
        <div class="seg vp-seg vp-pan" role="group" aria-label="Pan">
          <button {...keyProps('panLeft')} onClick={() => p.pan!(-1, 0)}>
            ◀
          </button>
          <button {...keyProps('panUp')} onClick={() => p.pan!(0, 1)}>
            ▲
          </button>
          <button {...keyProps('panDown')} onClick={() => p.pan!(0, -1)}>
            ▼
          </button>
          <button {...keyProps('panRight')} onClick={() => p.pan!(1, 0)}>
            ▶
          </button>
        </div>
      )}
      <div class="seg vp-seg" role="group" aria-label="Zoom">
        <button {...keyProps('zoomOut')} onClick={() => p.zoom(1 / step)}>
          −
        </button>
        <button {...keyProps('zoomIn')} onClick={() => p.zoom(step)}>
          +
        </button>
      </div>
      <div class="seg vp-seg" role="group" aria-label="Framing">
        <button {...keyProps('fit')} onClick={p.fit}>
          Fit
        </button>
        {p.reset && (
          <button {...keyProps('reset', p.reset.label)} onClick={p.reset.run}>
            {p.reset.text}
          </button>
        )}
      </div>
      {p.shot && <ShotButton shot={p.shot} name={p.shotName ?? 'view'} />}
    </div>
  );
}
