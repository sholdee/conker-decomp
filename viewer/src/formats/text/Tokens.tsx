// Shows tokenized game text with every control code as a visible chip.

import { CONTROL_COLORS, tokenMarkup, type Token } from './codes.ts';
import { iconLayout } from '../font/glyphs.ts';

const hex2 = (n: number) => n.toString(16).toUpperCase().padStart(2, '0');

function tip(t: Token): string {
  switch (t.k) {
    case 'ctl': {
      const c = CONTROL_COLORS[t.code];
      return `0x${hex2(t.code)}: ${t.code === 0xa1 ? 'reset colour, flashing and waving' : c ? `colour ${c.join(', ')}` : t.name}`;
    }
    case 'icon': {
      const l = iconLayout(t.code);
      return `0x${hex2(t.code)}: icon sprite, layout ${l.w}x${l.h}, scale ${l.scale}`;
    }
    case 'page':
      return 'page break';
    case 'esc':
      return `escape 0x${hex2(t.code)} with argument byte`;
    case 'fmt':
      return 'text_print format conversion';
    case 'raw':
      return `0x${hex2(t.code)}: ${t.why}`;
    case 'nl':
      return 'line break';
    default:
      return '';
  }
}

export function Tokens(props: { tokens: Token[] }) {
  return (
    <div class="tx-markup">
      {props.tokens.map((t, i) => {
        if (t.k === 'text') return <span key={i}>{t.s}</span>;
        if (t.k === 'nl')
          return (
            <span key={i}>
              <span class="tok nl" title={tip(t)}>
                ↵
              </span>
              {'\n'}
            </span>
          );
        return (
          <span key={i} class={`tok ${t.k}`} title={tip(t)}>
            {tokenMarkup(t).slice(1, -1)}
          </span>
        );
      })}
    </div>
  );
}
