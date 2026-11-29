// Cross-browser fixes from the QA pass (docs/explorer-qa.md) that can be checked in Node.

import { afterEach, describe, expect, it } from 'vitest';
import { installSafariPinch, pinchDelta } from '../src/ui/safaripinch.ts';
import { wheelZoom } from '../src/ui/view2d.ts';

/** Node has Event and EventTarget but no WheelEvent and no GestureEvent: stand-ins with the fields used. */
class FakeWheel extends Event {
  deltaY: number;
  deltaX = 0;
  deltaMode: number;
  ctrlKey: boolean;
  clientX: number;
  clientY: number;
  constructor(t: string, init: { deltaY: number; deltaMode: number; ctrlKey: boolean; clientX: number; clientY: number; bubbles?: boolean; cancelable?: boolean }) {
    super(t, init);
    this.deltaY = init.deltaY;
    this.deltaMode = init.deltaMode;
    this.ctrlKey = init.ctrlKey;
    this.clientX = init.clientX;
    this.clientY = init.clientY;
  }
}
const gesture = (type: string, scale: number) => Object.assign(new Event(type, { cancelable: true }), { scale, clientX: 10, clientY: 20 });

describe('Safari trackpad pinch', () => {
  const g = globalThis as Record<string, unknown>;
  afterEach(() => {
    delete g.GestureEvent;
    delete g.WheelEvent;
  });

  it('maps a scale ratio to the ctrl+wheel delta that zooms by that ratio', () => {
    for (const r of [0.5, 0.9, 1, 1.25, 3]) expect(wheelZoom({ deltaX: 0, deltaY: pinchDelta(r), deltaMode: 0, ctrlKey: true })).toBeCloseTo(r, 9);
  });

  it('does nothing outside Safari', () => {
    const t = new EventTarget();
    const off = installSafariPinch(t);
    const e = gesture('gesturestart', 1);
    t.dispatchEvent(e);
    expect(e.defaultPrevented).toBe(false);
    off();
  });

  it('turns gesturechange into ctrl+wheel on a viewport, and leaves other targets to the page zoom', () => {
    g.GestureEvent = class {};
    g.WheelEvent = FakeWheel;
    const root = new EventTarget();
    const seen: number[] = [];
    let viewport = true;
    // A viewport's wheel handler: it takes ctrl+wheel (preventDefault) and zooms.
    root.addEventListener('wheel', (e) => {
      if (!viewport) return;
      e.preventDefault();
      const w = e as FakeWheel;
      expect(w.ctrlKey).toBe(true);
      expect([w.clientX, w.clientY]).toEqual([10, 20]);
      seen.push(wheelZoom(w));
    });
    const off = installSafariPinch(root);
    const s = gesture('gesturestart', 1);
    root.dispatchEvent(s);
    expect(s.defaultPrevented).toBe(true);
    for (const k of [1.1, 1.21, 1.21, 0.605]) root.dispatchEvent(gesture('gesturechange', k));
    root.dispatchEvent(gesture('gestureend', 0.605));
    // The probe (factor 1), then 1.1, 1.1, (no event for an unchanged scale), 0.5.
    expect(seen.map((x) => Number(x.toFixed(6)))).toEqual([1, 1.1, 1.1, 0.5]);

    viewport = false;
    const s2 = gesture('gesturestart', 1);
    root.dispatchEvent(s2);
    const c2 = gesture('gesturechange', 2);
    root.dispatchEvent(c2);
    expect(s2.defaultPrevented).toBe(false);
    expect(c2.defaultPrevented).toBe(false);
    off();
  });
});

describe('row lists: roving tabindex', () => {
  /** A row stand-in with the DOM members rowNav uses. */
  const rows = (n: number, onClick: (i: number) => void) => {
    const parent = { children: [] as unknown[] };
    let focused = -1;
    const list = Array.from({ length: n }, (_, i) => ({
      tabIndex: -1,
      parentElement: parent,
      hasAttribute: (a: string) => a === 'data-row' && i !== 1, // row 1 is a detail row: not part of the list
      focus: () => (focused = i),
      scrollIntoView: () => undefined,
      click: () => onClick(i),
    }));
    parent.children = list;
    return { list, focused: () => focused };
  };
  const key = (target: unknown, k: string) => {
    let prevented = false;
    return { e: { key: k, target, currentTarget: target, preventDefault: () => (prevented = true) } as unknown as KeyboardEvent, prevented: () => prevented };
  };

  it('makes one tab stop and moves it with the arrows, skipping rows that are not in the list', async () => {
    const { rowNav } = await import('../src/ui/rows.ts');
    const clicked: number[] = [];
    const r = rows(4, (i) => clicked.push(i));
    const props = [0, 1, 2, 3].map((i) => rowNav(i === 0, () => clicked.push(100 + i)));
    expect(props.map((p) => p.tabIndex)).toEqual([0, -1, -1, -1]);
    r.list[0].tabIndex = 0;
    const down = key(r.list[0], 'ArrowDown');
    props[0].onKeyDown(down.e);
    expect(down.prevented()).toBe(true);
    expect(r.focused()).toBe(2);
    expect([r.list[0].tabIndex, r.list[2].tabIndex]).toEqual([-1, 0]);
    expect(clicked).toEqual([2]); // the selection follows the focus through the row's click
    props[2].onKeyDown(key(r.list[2], 'End').e);
    expect(r.focused()).toBe(3);
    props[3].onKeyDown(key(r.list[3], 'Enter').e);
    expect(clicked).toEqual([2, 3, 103]);
  });

  it('without follow, a move only focuses; keys from inside the row are left alone', async () => {
    const { rowNav } = await import('../src/ui/rows.ts');
    const clicked: number[] = [];
    const r = rows(3, (i) => clicked.push(i));
    const p = rowNav(true, () => clicked.push(-1), false);
    p.onKeyDown(key(r.list[0], 'ArrowDown').e);
    expect(r.focused()).toBe(2);
    expect(clicked).toEqual([]);
    const inner = { ...key({}, 'Enter').e, currentTarget: r.list[0] } as unknown as KeyboardEvent;
    p.onKeyDown(inner);
    expect(clicked).toEqual([]);
  });
});
