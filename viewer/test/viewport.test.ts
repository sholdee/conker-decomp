// The shared viewport toolkit: keymap dispatch, the URL view state, the 2D zoom math, the timeline
// window and the wheel rules. Pure code; no ROM needed.

import { afterEach, describe, expect, it } from 'vitest';
import { ACTIONS, comboOf, dispatch, isTyping, keyLabel, keyProps, pushScope, resetScopes, tip } from '../src/ui/keys.ts';
import { decodeCamera, decodeFlag, decodeList, decodePresetOnly, decodeView2D, encodeCamera, encodeFlag, encodeList, encodeView2D, formatHash, num, parseHash, type CameraState } from '../src/ui/hashstate.ts';
import { actualSize, fitView, panBy, snappedOrigin, toScreen, toWorld, WheelGesture, wheelKind, zoomAt, type View2D } from '../src/ui/view2d.ts';
import { clampWin, panWin, timeAt, xAt, zoomWin } from '../src/ui/timewin.ts';

const key = (k: string, more: Record<string, unknown> = {}) => ({ key: k, ...more });

describe('keymap', () => {
  afterEach(resetScopes);

  it('normalizes key presses', () => {
    expect(comboOf(key('f'))).toBe('f');
    expect(comboOf(key('F', { shiftKey: true }))).toBe('shift+f');
    expect(comboOf(key('?', { shiftKey: true, code: 'Slash' }))).toBe('?');
    expect(comboOf(key('+', { shiftKey: true, code: 'Equal' }))).toBe('+');
    // Numpad with and without NumLock, and the top row, all give the digit.
    expect(comboOf(key('1', { code: 'Numpad1' }))).toBe('1');
    expect(comboOf(key('End', { code: 'Numpad1' }))).toBe('1');
    expect(comboOf(key('1', { code: 'Digit1' }))).toBe('1');
    expect(comboOf(key('1', { code: 'Digit1', ctrlKey: true }))).toBe('ctrl+1');
    expect(comboOf(key('7', { code: 'Numpad7', metaKey: true }))).toBe('ctrl+7');
    expect(comboOf(key('+', { code: 'NumpadAdd' }))).toBe('+');
    expect(comboOf(key(' ', { code: 'Space' }))).toBe('Space');
  });

  it('dispatches to the top scope first and falls through on false', () => {
    const log: string[] = [];
    pushScope(() => ({ fit: () => void log.push('app fit'), escape: () => void log.push('app esc') }));
    pushScope(() => ({ fit: () => void log.push('view fit'), escape: () => false }));
    expect(dispatch(key('f'))).toBe('fit');
    expect(dispatch(key('Escape'))).toBe('escape');
    expect(log).toEqual(['view fit', 'app esc']);
  });

  it('promotes a scope to the top', () => {
    const log: string[] = [];
    const a = pushScope(() => ({ zoomIn: () => void log.push('a') }));
    pushScope(() => ({ zoomIn: () => void log.push('b') }));
    dispatch(key('+'));
    a.promote();
    dispatch(key('='));
    expect(log).toEqual(['b', 'a']);
  });

  it('ignores keys while typing, except Escape', () => {
    const log: string[] = [];
    pushScope(() => ({ search: () => void log.push('search'), escape: () => void log.push('esc'), play: () => void log.push('play') }));
    const input = { tagName: 'INPUT', type: 'search' };
    expect(dispatch(key('/', { target: input }))).toBeUndefined();
    expect(dispatch(key(' ', { target: { tagName: 'TEXTAREA' } }))).toBeUndefined();
    expect(dispatch(key(' ', { target: { tagName: 'DIV', isContentEditable: true } }))).toBeUndefined();
    expect(dispatch(key('Escape', { target: input }))).toBe('escape');
    // A checkbox or a button is not a text field, but Space activates it: Space is left to it.
    expect(dispatch(key(' ', { target: { tagName: 'INPUT', type: 'checkbox' } }))).toBeUndefined();
    expect(dispatch(key(' ', { target: { tagName: 'BUTTON' } }))).toBeUndefined();
    expect(dispatch(key(' ', { target: { tagName: 'CANVAS' } }))).toBe('play');
    expect(dispatch(key('/', { target: { tagName: 'BUTTON' } }))).toBe('search');
    expect(log).toEqual(['esc', 'play', 'search']);
    expect(isTyping({ tagName: 'SELECT' })).toBe(true);
  });

  it('a modal scope keeps the keys from the scopes below it', () => {
    const log: string[] = [];
    const view = pushScope(() => ({ fit: () => void log.push('view fit'), escape: () => void log.push('view esc') }));
    const dlg = pushScope(() => ({ escape: () => void log.push('dialog esc') }), true);
    expect(dispatch(key('f'))).toBeUndefined();
    // Hovering the view behind the dialog does not lift it above the dialog.
    view.promote();
    expect(dispatch(key('Escape'))).toBe('escape');
    dlg.remove();
    expect(dispatch(key('f'))).toBe('fit');
    expect(log).toEqual(['dialog esc', 'view fit']);
  });

  it('skips events already handled and unbound keys', () => {
    pushScope(() => ({ fit: () => true }));
    expect(dispatch(key('f', { defaultPrevented: true }))).toBeUndefined();
    expect(dispatch(key('x'))).toBeUndefined();
    // Bound but nobody handles it.
    expect(dispatch(key('['))).toBeUndefined();
  });

  it('does not bind 0 to anything but reset, and lists every key once', () => {
    const seen = new Map<string, string>();
    for (const a of ACTIONS.filter((x) => !x.docOnly))
      for (const k of a.keys) {
        expect(seen.has(k), `${k} bound twice`).toBe(false);
        seen.set(k, String(a.id));
      }
    expect(seen.get('0')).toBe('reset');
    expect(seen.get('1')).toBe('front');
    expect(seen.get('ctrl+7')).toBe('bottom');
    // Browsers may keep Ctrl+digit (tab switching): Shift+digit is the alternative.
    expect(seen.get('shift+7')).toBe('bottom');
    expect(comboOf(key('End', { code: 'Numpad1', shiftKey: true }))).toBe('shift+1');
  });

  it('generates tooltips and labels from the keymap', () => {
    expect(tip('fit')).toBe('Fit the content in the view (F)');
    expect(tip('back', 'Back view')).toBe('Back view (Ctrl+1)');
    expect(keyLabel('ArrowLeft')).toBe('←');
    expect(keyLabel('+')).toBe('+');
    expect(keyProps('zoomIn')['aria-keyshortcuts']).toBe('+ =');
    expect(keyProps('panLeft')['aria-keyshortcuts']).toBe('ArrowLeft');
  });
});

describe('hash state', () => {
  it('splits the route from the params', () => {
    expect(parseHash('#/a/tex/12')).toEqual({ route: '/a/tex/12', params: {} });
    expect(parseHash('#/a/t/1/0?cam=1,2,3,4,5,6&pre=top')).toEqual({ route: '/a/t/1/0', params: { cam: '1,2,3,4,5,6', pre: 'top' } });
    expect(parseHash('#/a/x%20y?v=1')).toEqual({ route: '/a/x y', params: { v: '1' } });
    expect(formatHash('/a/t/1/0', { pre: 'top', cam: '1,2', f: '' })).toBe('#/a/t/1/0?cam=1,2&pre=top');
  });

  it('round-trips a perspective and an orthographic camera', () => {
    const p: CameraState = { pos: [12.3456, -0.0012345, 1234.56], target: [0, 52.043, -83.259], ortho: false, preset: 'front' };
    const back = decodeCamera(parseHash(formatHash('/a/t/1/0', encodeCamera(p))).params)!;
    expect(back.ortho).toBe(false);
    expect(back.preset).toBe('front');
    back.pos.forEach((x, i) => expect(x).toBeCloseTo(p.pos[i], 1));
    back.target.forEach((x, i) => expect(x).toBeCloseTo(p.target[i], 2));
    const o: CameraState = { pos: [1, 2, 3], target: [4, 5, 6], ortho: true, height: 256.661, zoom: 2.5 };
    const ob = decodeCamera(encodeCamera(o))!;
    expect(ob).toEqual({ ...o, preset: undefined });
  });

  it('rejects broken cameras and reads a preset-only link', () => {
    expect(decodeCamera({ cam: '1,2,3' })).toBeNull();
    expect(decodeCamera({ cam: '1,2,x,4,5,6' })).toBeNull();
    expect(decodeCamera({})).toBeNull();
    expect(decodePresetOnly({ pre: 'top', o: '1' })).toEqual({ preset: 'top', ortho: true });
    expect(decodePresetOnly({ pre: 'sideways' })).toBeNull();
  });

  it('round-trips the 2D view', () => {
    const v = { x: 31.5, y: -8.25, s: 1 / 1.5 };
    const back = decodeView2D(encodeView2D(v))!;
    expect(back.x).toBeCloseTo(v.x, 3);
    expect(back.y).toBeCloseTo(v.y, 3);
    expect(back.s).toBeCloseTo(v.s, 4);
    expect(decodeView2D({ v: '1,2,0' })).toBeNull();
    expect(decodeView2D(encodeView2D(v, 'v2'), 'v2')).not.toBeNull();
  });

  it('writes numbers short and lists as ranges', () => {
    expect(num(1.0)).toBe('1');
    expect(num(-1e-10)).toBe("0");
    expect(Number(num(1.5e-7))).toBeCloseTo(1.5e-7, 12);
    expect(num(2660.4999)).toBe('2660.5');
    expect(encodeList([5, 1, 2, 3, 9, 10])).toBe('1-3,5,9,10');
    expect(decodeList('1-3,5,9,10')).toEqual([1, 2, 3, 5, 9, 10]);
    expect(decodeList('-')).toEqual([]);
    expect(decodeList('3-1')).toBeNull();
    expect(encodeFlag(true, true)).toBe('');
    expect(decodeFlag(encodeFlag(false, true), true)).toBe(false);
  });
});

describe('2D view math', () => {
  const size = { w: 800, h: 600 };

  it('zooms toward the cursor: the world point under it stays put', () => {
    const v: View2D = { x: 10, y: 20, s: 3 };
    for (const [px, py, k] of [[100, 50, 2], [700, 590, 0.4], [400, 300, 7]] as const) {
      const before = toWorld(v, size, px, py);
      const z = zoomAt(v, size, k, px, py);
      expect(z.s).toBeCloseTo(v.s * k);
      const after = toWorld(z, size, px, py);
      expect(after[0]).toBeCloseTo(before[0], 9);
      expect(after[1]).toBeCloseTo(before[1], 9);
    }
  });

  it('pans with the drag', () => {
    const v: View2D = { x: 0, y: 0, s: 4 };
    const p = panBy(v, 40, -8);
    expect(toScreen(p, size, 0, 0)).toEqual([440, 292]);
  });

  it('100% is one texel per device pixel', () => {
    for (const dpr of [1, 1.5, 2, 3]) {
      const a = actualSize({ x: 5, y: 6, s: 9 }, dpr);
      expect(a.s * dpr).toBeCloseTo(1);
      expect([a.x, a.y]).toEqual([5, 6]);
    }
  });

  it('fits the content, with whole device pixels per texel for pixel art', () => {
    const b = { x0: 0, y0: 0, x1: 64, y1: 16 };
    const f = fitView(b, size, { margin: 0 });
    expect(f).toEqual({ x: 32, y: 8, s: 12.5 });
    const pa = fitView(b, size, { margin: 0, pixelArt: true, dpr: 1.5 });
    expect(Number.isInteger(pa.s * 1.5)).toBe(true);
    expect(pa.s * 1.5).toBe(18);
    // Smaller than one device pixel per texel: no rounding.
    const big = fitView({ x0: 0, y0: 0, x1: 4000, y1: 100 }, size, { margin: 0, pixelArt: true, dpr: 2 });
    expect(big.s).toBeCloseTo(0.2);
    // The origin lands on a device pixel.
    const [ox, oy] = snappedOrigin({ x: 0.3, y: 0.7, s: 3 }, size, 2);
    expect(Number.isInteger(ox * 2) && Number.isInteger(oy * 2)).toBe(true);
  });
});

describe('timeline window', () => {
  it('zooms around a point and stays inside the axis', () => {
    const w = zoomWin({ t0: 0, t1: 1000 }, 1000, 4, 0.5, 10);
    expect(w).toEqual({ t0: 375, t1: 625 });
    const edge = zoomWin({ t0: 0, t1: 1000 }, 1000, 2, 0, 10);
    expect(edge).toEqual({ t0: 0, t1: 500 });
    expect(zoomWin(w, 1000, 1000, 0.5, 10).t1 - zoomWin(w, 1000, 1000, 0.5, 10).t0).toBe(10);
    expect(zoomWin(w, 1000, 0.001, 0.5, 10)).toEqual({ t0: 0, t1: 1000 });
  });

  it('scrolls and clamps', () => {
    expect(panWin({ t0: 100, t1: 200 }, 1000, 950, 1)).toEqual({ t0: 900, t1: 1000 });
    expect(panWin({ t0: 100, t1: 200 }, 1000, -500, 1)).toEqual({ t0: 0, t1: 100 });
    expect(clampWin({ t0: -5, t1: 5000 }, 1000, 1)).toEqual({ t0: 0, t1: 1000 });
  });

  it('maps time and x both ways', () => {
    const w = { t0: 200, t1: 600 };
    expect(xAt(w, 400, 800)).toBe(400);
    expect(timeAt(w, xAt(w, 333, 800), 800)).toBeCloseTo(333);
  });
});

describe('wheel', () => {
  it('tells a mouse wheel, a trackpad scroll and a pinch apart', () => {
    expect(wheelKind({ deltaX: 0, deltaY: 100, deltaMode: 0, wheelDeltaY: -120 })).toBe('zoom');
    expect(wheelKind({ deltaX: 0, deltaY: 3, deltaMode: 1 })).toBe('zoom');
    expect(wheelKind({ deltaX: 0, deltaY: 4, deltaMode: 0, wheelDeltaY: -12 })).toBe('pan');
    expect(wheelKind({ deltaX: 6, deltaY: 1, deltaMode: 0 })).toBe('pan');
    expect(wheelKind({ deltaX: 6, deltaY: 1, deltaMode: 0, ctrlKey: true })).toBe('zoom');
  });

  it('keeps the kind for the rest of a gesture', () => {
    const g = new WheelGesture();
    expect(g.classify({ deltaX: 5, deltaY: 0, deltaMode: 0 }, 0)).toBe('pan');
    expect(g.classify({ deltaX: 0, deltaY: 20, deltaMode: 0 }, 100)).toBe('pan');
    // A pinch in between is a zoom and does not end the scroll.
    expect(g.classify({ deltaX: 0, deltaY: 2, deltaMode: 0, ctrlKey: true }, 150)).toBe('zoom');
    expect(g.classify({ deltaX: 0, deltaY: 20, deltaMode: 0 }, 200)).toBe('pan');
    expect(g.classify({ deltaX: 0, deltaY: 100, deltaMode: 0 }, 900)).toBe('zoom');
  });
});
