// The `?` overlay: every shortcut, generated from the keymap (ui/keys.ts), so it cannot drift.

import { Fragment } from 'preact';
import { useEffect, useRef } from 'preact/hooks';
import { ACTIONS, keyLabel, useKeyScope, type Action } from './keys.ts';

export function HelpOverlay(props: { onClose: () => void }) {
  const close = useRef<HTMLButtonElement>(null);
  const back = useRef<Element | null>(null);
  const dialog = useRef<HTMLDivElement>(null);
  // Modal: the keys of the views behind it do nothing while it is open.
  useKeyScope({ escape: () => (props.onClose(), true), help: () => (props.onClose(), true) }, true, true);
  // Tab and Shift+Tab cycle inside the dialog (a focus trap).
  const trap = (e: KeyboardEvent) => {
    if (e.key !== 'Tab' || !dialog.current) return;
    const f = [...dialog.current.querySelectorAll<HTMLElement>('button, [href], input, select, textarea, [tabindex]:not([tabindex="-1"])')].filter((el) => !el.hasAttribute('disabled'));
    if (!f.length) return;
    const first = f[0];
    const last = f[f.length - 1];
    const inside = dialog.current.contains(document.activeElement);
    if (e.shiftKey && (document.activeElement === first || !inside)) {
      e.preventDefault();
      last.focus();
    } else if (!e.shiftKey && (document.activeElement === last || !inside)) {
      e.preventDefault();
      first.focus();
    }
  };
  useEffect(() => {
    back.current = document.activeElement;
    close.current?.focus();
    return () => (back.current as HTMLElement | null)?.focus?.();
  }, []);
  const groups = new Map<string, Action[]>();
  for (const a of ACTIONS) groups.set(a.group, [...(groups.get(a.group) ?? []), a]);
  return (
    <div class="help-back" onClick={(e) => e.target === e.currentTarget && props.onClose()}>
      <div class="help" ref={dialog} role="dialog" aria-modal="true" aria-labelledby="help-title" onKeyDown={trap}>
        <div class="help-head">
          <h2 id="help-title">Keyboard and mouse</h2>
          <span class="spacer" />
          <button ref={close} class="btn small" onClick={props.onClose} aria-label="Close the list of shortcuts" title="Close (Esc)">
            Close
          </button>
        </div>
        <div class="help-cols">
          {[...groups].map(([g, list]) => (
            <section key={g}>
              <h3>{g}</h3>
              <table>
                <tbody>
                  {list.map((a) => (
                    <tr key={a.id}>
                      <td class="help-keys">
                        {a.keys.map((k, i) => (
                          <Fragment key={k}>
                            {i > 0 && <span class="fine"> </span>}
                            <kbd>{keyLabel(k)}</kbd>
                          </Fragment>
                        ))}
                      </td>
                      <td>{a.label}</td>
                    </tr>
                  ))}
                </tbody>
              </table>
            </section>
          ))}
        </div>
        <p class="fine">
          The digit keys work on the number pad and on the top row. Some browsers keep Ctrl+digit for switching tabs: use Shift+digit then. Keys do nothing while you type in a text field, except Esc. Each button's tooltip names its key.
        </p>
      </div>
    </div>
  );
}
