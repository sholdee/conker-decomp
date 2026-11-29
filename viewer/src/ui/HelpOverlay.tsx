// The `?` overlay: every shortcut, generated from the keymap (ui/keys.ts), so it cannot drift.

import { useEffect, useRef } from 'preact/hooks';
import { ACTIONS, keyLabel, useKeyScope, type Action } from './keys.ts';

export function HelpOverlay(props: { onClose: () => void }) {
  const close = useRef<HTMLButtonElement>(null);
  const back = useRef<Element | null>(null);
  useKeyScope({ escape: () => (props.onClose(), true), help: () => (props.onClose(), true) });
  useEffect(() => {
    back.current = document.activeElement;
    close.current?.focus();
    return () => (back.current as HTMLElement | null)?.focus?.();
  }, []);
  const groups = new Map<string, Action[]>();
  for (const a of ACTIONS) groups.set(a.group, [...(groups.get(a.group) ?? []), a]);
  return (
    <div class="help-back" onClick={(e) => e.target === e.currentTarget && props.onClose()}>
      <div class="help" role="dialog" aria-modal="true" aria-labelledby="help-title">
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
                          <>
                            {i > 0 && <span class="fine"> </span>}
                            <kbd key={k}>{keyLabel(k)}</kbd>
                          </>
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
          The digit keys work on the number pad and on the top row. Keys do nothing while you type in a text field, except Esc. Each button's tooltip names its key.
        </p>
      </div>
    </div>
  );
}
