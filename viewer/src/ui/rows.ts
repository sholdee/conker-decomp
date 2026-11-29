// Keyboard support for a list of selectable rows, with a roving tabindex: the whole list is one tab stop.
// The row that is the tab stop (the selected row, else the first one) has tabIndex 0, the others -1.
// Up and Down, Home and End move the focus between the rows that share a parent element; Enter or Space
// activates the focused row. Spread the result on each row element:
//
//   <tr {...rowNav(k === sel || (sel < 0 && k === 0), () => setSel(k))} onClick={() => setSel(k)}>
//
// With `follow` (the default) a move also activates the new row (the selection follows the focus), through
// the row's own click handler. Pass false when the action is heavy or leaves the view (play a clip, open
// another asset): the focus then moves alone and Enter does the action.

export interface RowNavProps {
  tabIndex: number;
  'data-row': '';
  onKeyDown: (e: KeyboardEvent) => void;
}

export function rowNav(tabStop: boolean, activate: () => void, follow = true): RowNavProps {
  return {
    tabIndex: tabStop ? 0 : -1,
    'data-row': '',
    onKeyDown: (e: KeyboardEvent) => {
      const el = e.currentTarget as HTMLElement;
      // Keys on a button or a field inside the row are theirs.
      if (e.target !== el || e.altKey || e.ctrlKey || e.metaKey) return;
      if (e.key === 'Enter' || e.key === ' ') {
        e.preventDefault();
        activate();
        return;
      }
      const rows = [...(el.parentElement?.children ?? [])].filter((c) => c.hasAttribute('data-row')) as HTMLElement[];
      const k = rows.indexOf(el);
      const to = e.key === 'ArrowDown' ? k + 1 : e.key === 'ArrowUp' ? k - 1 : e.key === 'Home' ? 0 : e.key === 'End' ? rows.length - 1 : null;
      if (to === null) return;
      // The arrows also pan a viewport (keys.ts): a row list keeps them.
      e.preventDefault();
      const t = rows[Math.max(0, Math.min(rows.length - 1, to))];
      if (!t || t === el) return;
      el.tabIndex = -1;
      t.tabIndex = 0;
      t.focus();
      t.scrollIntoView({ block: 'nearest' });
      if (follow) t.click();
    },
  };
}
