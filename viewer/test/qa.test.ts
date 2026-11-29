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
