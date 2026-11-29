// The one keymap of the app. ACTIONS lists every shortcut (the `?` overlay and the button tooltips are
// generated from it). Views do not listen for keys themselves: they push a scope of handlers with
// useKeyScope(), and dispatch() offers each key press to the scopes from the top (the active
// viewport) down to the app's own scope. A handler that returns false passes the key on.
// Keys are ignored while the user types in an input, except the bindings marked `whileTyping`.

import { useLayoutEffect, useRef } from 'preact/hooks';

export type ActionId =
  | 'search'
  | 'escape'
  | 'help'
  | 'prev'
  | 'next'
  | 'play'
  | 'fit'
  | 'reset'
  | 'zoomIn'
  | 'zoomOut'
  | 'panLeft'
  | 'panRight'
  | 'panUp'
  | 'panDown'
  | 'front'
  | 'back'
  | 'right'
  | 'left'
  | 'top'
  | 'bottom'
  | 'opposite'
  | 'ortho'
  | 'fly';

export interface Action {
  id: ActionId | string;
  /** Key specs: modifiers joined by '+', then a key name (see comboOf). The first is shown in tooltips. */
  keys: string[];
  label: string;
  group: 'General' | 'Viewport' | '3D view' | 'Fly mode' | 'Mouse and touch';
  /** Also fires while focus is in a text field. */
  whileTyping?: boolean;
  /** Not taken from a focused button, link, checkbox or summary (Space activates those). */
  notOnControls?: boolean;
  /** Listed in the overlay only; the key is handled elsewhere (fly mode movement, mouse gestures). */
  docOnly?: boolean;
}

export const ACTIONS: Action[] = [
  { id: 'search', keys: ['/'], label: 'Focus the search box', group: 'General' },
  { id: 'escape', keys: ['Escape'], label: 'Leave fly mode, close the overlay, or clear the search and go back to the tree', group: 'General', whileTyping: true },
  { id: 'prev', keys: ['['], label: 'Open the previous asset in the tree', group: 'General' },
  { id: 'next', keys: [']'], label: 'Open the next asset in the tree', group: 'General' },
  { id: 'play', keys: ['Space'], label: 'Play or pause (audio, animation, playback)', group: 'General', notOnControls: true },
  { id: 'help', keys: ['?'], label: 'Show this list of shortcuts', group: 'General' },
  { id: 'frameBack', keys: [','], label: 'One game frame back (cutscene playback)', group: 'General' },
  { id: 'frameNext', keys: ['.'], label: 'One game frame forward (cutscene playback)', group: 'General' },
  { id: 'loop', keys: ['l'], label: 'Loop on / off (cutscene playback)', group: 'General' },
  { id: 'cutsceneCamera', keys: ['c'], label: 'Cutscene camera / free camera (cutscene playback)', group: '3D view' },

  { id: 'fit', keys: ['f'], label: 'Fit the content in the view', group: 'Viewport' },
  { id: 'reset', keys: ['0'], label: '100% (2D) or reset the camera (3D)', group: 'Viewport' },
  { id: 'zoomIn', keys: ['+', '='], label: 'Zoom in', group: 'Viewport' },
  { id: 'zoomOut', keys: ['-'], label: 'Zoom out', group: 'Viewport' },
  { id: 'panLeft', keys: ['ArrowLeft'], label: 'Pan left', group: 'Viewport' },
  { id: 'panRight', keys: ['ArrowRight'], label: 'Pan right', group: 'Viewport' },
  { id: 'panUp', keys: ['ArrowUp'], label: 'Pan up', group: 'Viewport' },
  { id: 'panDown', keys: ['ArrowDown'], label: 'Pan down', group: 'Viewport' },

  { id: 'front', keys: ['1'], label: 'Front view', group: '3D view' },
  { id: 'back', keys: ['ctrl+1', 'shift+1'], label: 'Back view', group: '3D view' },
  { id: 'right', keys: ['3'], label: 'Right view', group: '3D view' },
  { id: 'left', keys: ['ctrl+3', 'shift+3'], label: 'Left view', group: '3D view' },
  { id: 'top', keys: ['7'], label: 'Top view', group: '3D view' },
  { id: 'bottom', keys: ['ctrl+7', 'shift+7'], label: 'Bottom view', group: '3D view' },
  { id: 'opposite', keys: ['9'], label: 'View from the opposite side', group: '3D view' },
  { id: 'ortho', keys: ['5'], label: 'Toggle perspective / orthographic', group: '3D view' },
  { id: 'fly', keys: ['shift+f'], label: 'Fly mode on / off', group: '3D view' },

  { id: 'fly.move', keys: ['w', 'a', 's', 'd'], label: 'Move forward, left, back, right (or the arrow keys)', group: 'Fly mode', docOnly: true },
  { id: 'fly.updown', keys: ['q', 'e'], label: 'Move down, up', group: 'Fly mode', docOnly: true },
  { id: 'fly.fast', keys: ['Shift'], label: 'Hold to move faster', group: 'Fly mode', docOnly: true },
  { id: 'fly.look', keys: ['Mouse'], label: 'Look around (drag when the pointer cannot be locked)', group: 'Fly mode', docOnly: true },
  { id: 'fly.speed', keys: ['Wheel'], label: 'Change the speed', group: 'Fly mode', docOnly: true },
  { id: 'fly.exit', keys: ['Escape'], label: 'Leave fly mode', group: 'Fly mode', docOnly: true },

  { id: 'm.drag', keys: ['Drag'], label: 'Rotate (3D), pan (2D), scroll (timelines)', group: 'Mouse and touch', docOnly: true },
  { id: 'm.pan', keys: ['Right-drag', 'shift+Drag'], label: 'Pan (3D)', group: 'Mouse and touch', docOnly: true },
  { id: 'm.wheel', keys: ['Wheel'], label: 'Zoom toward the cursor (time axis on timelines)', group: 'Mouse and touch', docOnly: true },
  { id: 'm.dbl', keys: ['Double-click'], label: 'Orbit around the point under the cursor (3D)', group: 'Mouse and touch', docOnly: true },
  { id: 'm.pinch', keys: ['Pinch'], label: 'Zoom (trackpad and touch)', group: 'Mouse and touch', docOnly: true },
  { id: 'm.two', keys: ['Two fingers'], label: 'Pan (trackpad and touch)', group: 'Mouse and touch', docOnly: true },
];

const BY_ID = new Map(ACTIONS.map((a) => [a.id, a]));

// ---- key names ----------------------------------------------------------------------------------

/** The parts of a KeyboardEvent that the keymap reads (so tests can pass plain objects). */
export interface KeyLike {
  key: string;
  code?: string;
  ctrlKey?: boolean;
  metaKey?: boolean;
  altKey?: boolean;
  shiftKey?: boolean;
  target?: unknown;
  defaultPrevented?: boolean;
  repeat?: boolean;
}

/**
 * The normalized combo of a key press: 'ctrl+', 'alt+', 'shift+' (in that order) and a key name.
 * Digits come from `code`, so the top row, the numpad with or without NumLock, and Shift+digit all
 * give '1'…'9'. Letters are lower case. Shift is kept only for letters, digits and named keys:
 * '?' and '+' already imply it.
 */
export function comboOf(e: KeyLike): string {
  let name = e.key;
  const code = e.code ?? '';
  const m = /^(?:Digit|Numpad)(\d)$/.exec(code);
  if (m) name = m[1];
  else if (code === 'NumpadAdd') name = '+';
  else if (code === 'NumpadSubtract') name = '-';
  else if (name === ' ' || code === 'Space') name = 'Space';
  else if (name.length === 1) name = name.toLowerCase();
  const printable = name.length === 1 && !/[a-z0-9]/.test(name);
  const mods = (e.ctrlKey || e.metaKey ? 'ctrl+' : '') + (e.altKey ? 'alt+' : '') + (e.shiftKey && !printable ? 'shift+' : '');
  return mods + name;
}

/** The key spec as people read it: 'ctrl+1' -> 'Ctrl+1', 'ArrowLeft' -> '←'. */
export function keyLabel(spec: string): string {
  const NAMES: Record<string, string> = { ArrowLeft: '←', ArrowRight: '→', ArrowUp: '↑', ArrowDown: '↓', Escape: 'Esc', Space: 'Space' };
  return spec
    .split('+')
    .filter((p, i, a) => p !== '' || i === a.length - 1)
    .map((p) => (p === '' ? '+' : (NAMES[p] ?? (p.length === 1 ? p.toUpperCase() : p[0].toUpperCase() + p.slice(1)))))
    .join('+');
}

/** Splits a spec at '+' but keeps a trailing '+' key ('ctrl++'). */
function normSpec(spec: string): string {
  return spec.endsWith('++') ? spec.slice(0, -1) + '+' : spec;
}

/** The action a combo is bound to (skipping docOnly entries). */
export function actionOf(combo: string): Action | undefined {
  for (const a of ACTIONS) if (!a.docOnly && a.keys.some((k) => normSpec(k) === combo)) return a;
  return undefined;
}

/** "Fit (F)" for a tooltip: the label (or `text`) and the first key of the action. */
export function tip(id: string, text?: string): string {
  const a = BY_ID.get(id);
  if (!a) return text ?? id;
  return `${text ?? a.label} (${keyLabel(a.keys[0])})`;
}

/** title, aria-label and aria-keyshortcuts for a button bound to an action. */
export function keyProps(id: string, text?: string): { title: string; 'aria-label': string; 'aria-keyshortcuts'?: string } {
  const a = BY_ID.get(id);
  const label = text ?? a?.label ?? id;
  if (!a) return { title: label, 'aria-label': label };
  const aria = a.keys.map((k) => keyLabel(k).replace('Ctrl', 'Control').replace('Esc', 'Escape').replace('←', 'ArrowLeft').replace('→', 'ArrowRight').replace('↑', 'ArrowUp').replace('↓', 'ArrowDown'));
  return { title: tip(id, label), 'aria-label': label, 'aria-keyshortcuts': aria.join(' ') };
}

// ---- dispatch ------------------------------------------------------------------------------------

export type Handler = (e: KeyLike) => boolean | void;
export type Handlers = Partial<Record<ActionId | string, Handler>>;

interface Scope {
  handlers: () => Handlers;
  seq: number;
  /** A modal scope (a dialog) keeps every key from the scopes below it. */
  modal: boolean;
}

let seq = 0;
let scopes: Scope[] = [];

/** True when the key goes to a text field (inputs that are not buttons, textareas, selects, contenteditable). */
export function isTyping(target: unknown): boolean {
  const t = target as { tagName?: string; type?: string; isContentEditable?: boolean } | null | undefined;
  if (!t || typeof t !== 'object') return false;
  if (t.isContentEditable) return true;
  const tag = (t.tagName ?? '').toUpperCase();
  if (tag === 'TEXTAREA' || tag === 'SELECT') return true;
  if (tag === 'INPUT') return !['button', 'checkbox', 'radio', 'range', 'submit', 'reset', 'color', 'file'].includes((t.type ?? 'text').toLowerCase());
  return false;
}

/** True for a focused control that Space or Enter activates. */
export function isControl(target: unknown): boolean {
  const t = target as { tagName?: string; type?: string; getAttribute?: (n: string) => string | null } | null | undefined;
  if (!t || typeof t !== 'object') return false;
  const tag = (t.tagName ?? '').toUpperCase();
  if (tag === 'BUTTON' || tag === 'A' || tag === 'SUMMARY') return true;
  if (tag === 'INPUT') return ['button', 'checkbox', 'radio', 'submit', 'reset', 'file', 'color'].includes((t.type ?? '').toLowerCase());
  const role = t.getAttribute?.('role');
  return role === 'button' || role === 'checkbox' || role === 'switch' || role === 'tab';
}

/** Adds a scope on top of the stack (`modal`: the scopes below get no keys). Returns { remove, promote }. */
export function pushScope(handlers: () => Handlers, modal = false): { remove: () => void; promote: () => void } {
  const s: Scope = { handlers, seq: ++seq, modal };
  scopes.push(s);
  return {
    remove: () => {
      scopes = scopes.filter((x) => x !== s);
    },
    promote: () => {
      // Nothing goes above an open dialog.
      if (scopes.some((x) => x.modal && x !== s)) return;
      s.seq = ++seq;
      scopes.sort((a, b) => a.seq - b.seq);
    },
  };
}

/**
 * Offers a key press to the scopes, top first. Returns the action id that handled it (and the caller
 * should preventDefault), or undefined.
 */
export function dispatch(e: KeyLike): string | undefined {
  if (e.defaultPrevented) return undefined;
  const a = actionOf(comboOf(e));
  if (!a) return undefined;
  if (!a.whileTyping && isTyping(e.target)) return undefined;
  if (a.notOnControls && isControl(e.target)) return undefined;
  for (let i = scopes.length - 1; i >= 0; i--) {
    const h = scopes[i].handlers()[a.id];
    if (h && h(e) !== false) return a.id;
    if (scopes[i].modal) break;
  }
  return undefined;
}

/** For tests: drop every scope. */
export function resetScopes() {
  scopes = [];
}

let installed = false;
/** Listens on window once (App calls this). */
export function installKeymap() {
  if (installed || typeof window === 'undefined') return;
  installed = true;
  window.addEventListener('keydown', (e) => {
    if (dispatch(e)) e.preventDefault();
  });
}

/**
 * Registers handlers while the component is mounted. The latest handlers are read on each key press,
 * so the object can be rebuilt on every render. Call `promote` (for example on pointerenter or focus)
 * to put this scope on top when a page has several viewports. A `modal` scope (a dialog) keeps the
 * keys from every scope below it while it is mounted.
 */
export function useKeyScope(handlers: Handlers, enabled = true, modal = false): () => void {
  const ref = useRef(handlers);
  ref.current = handlers;
  const scope = useRef<{ remove: () => void; promote: () => void } | null>(null);
  // A layout effect: the scope is live as soon as the component is in the DOM. With a plain effect (run after
  // the next paint) an Esc pressed right after ? went to the app's scope, and the overlay stayed open.
  useLayoutEffect(() => {
    if (!enabled) return;
    const s = pushScope(() => ref.current, modal);
    scope.current = s;
    return () => {
      s.remove();
      scope.current = null;
    };
  }, [enabled]);
  return () => scope.current?.promote();
}

/** Space plays and pauses: a view registers its toggle (pass undefined when there is nothing to play). */
export function usePlayPause(toggle: (() => void) | undefined) {
  useKeyScope({ play: toggle ? () => (toggle(), true) : () => false });
}
