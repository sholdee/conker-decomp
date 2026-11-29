// View for the text banks: context (hint) texts with their voice clips, and the front-end string banks.
// Strings are drawn with the ROM's own font (font/TextCanvas.tsx) next to a markup line that shows every
// control code.

import { useMemo, useState } from 'preact/hooks';
import type { ViewProps } from '../../ui/views.ts';
import { TextCanvas, useFont } from '../font/TextCanvas.tsx';
import type { FontValue } from '../font/index.ts';
import type { Rgb } from '../font/render.ts';
import { textCodes, type TextCodes } from './codes.ts';
import type { ContextTextValue, LangRef, MenuTextValue, TextValue } from './index.ts';
import { Tokens } from './Tokens.tsx';
import './text.css';

type Colours = 'theme' | 'game';

/** The text box colours: context text is black on the light bubble (no TEXTBOX_WHITE_TEXT / DARK in
 * text_openContextText's flags); front-end strings are printed light on the dark menu. */
const GAME = {
  context: { ink: [0, 0, 0] as Rgb, bg: '#f1ede2' },
  menu: { ink: [0xff, 0xff, 0xff] as Rgb, bg: '#101010' },
};

function Bar(props: {
  languages: LangRef[];
  lang: number;
  open: (id: string) => void;
  colours: Colours;
  setColours: (c: Colours) => void;
  zoom: number;
  setZoom: (z: number) => void;
  children?: preact.ComponentChildren;
}) {
  return (
    <div class="tx-bar">
      {props.languages.length > 1 && (
        <>
          <span class="lbl">Language</span>
          <div class="seg">
            {props.languages.map((l) => (
              <button key={l.lang} aria-pressed={l.lang === props.lang} onClick={() => props.open(l.id)} title={l.id}>
                {l.name}
              </button>
            ))}
          </div>
        </>
      )}
      <span class="lbl">Colours</span>
      <div class="seg">
        <button aria-pressed={props.colours === 'theme'} onClick={() => props.setColours('theme')}>
          Theme
        </button>
        <button aria-pressed={props.colours === 'game'} onClick={() => props.setColours('game')}>
          Game
        </button>
      </div>
      <span class="lbl">Zoom</span>
      <div class="seg">
        {[1, 2, 3].map((z) => (
          <button key={z} aria-pressed={props.zoom === z} onClick={() => props.setZoom(z)}>
            {z}×
          </button>
        ))}
      </div>
      {props.children}
    </div>
  );
}

function ContextView(props: { v: ContextTextValue; font: FontValue | null; codes: TextCodes; open: (id: string) => void }) {
  const { v, font, codes } = props;
  const [colours, setColours] = useState<Colours>('theme');
  const [zoom, setZoom] = useState(2);
  const g = colours === 'game' ? GAME.context : undefined;
  const voiceId = (s: number) => `t/${v.voiceBank}/${s}`;
  const extra = v.sounds.slice(v.pages.length);
  return (
    <div class="tx-page">
      <Bar languages={v.languages} lang={v.lang} open={props.open} colours={colours} setColours={setColours} zoom={zoom} setZoom={setZoom} />
      <p class="tx-note">
        Text 0x{v.textId.toString(16).toUpperCase()} · {v.pages.length} page{v.pages.length === 1 ? '' : 's'} · {v.sounds.length} voice id
        {v.sounds.length === 1 ? '' : 's'} (one is played as each page is shown){v.note ? ` · ${v.note}` : ''}
      </p>
      <div class="tx-list">
        {v.pages.map((p, i) => (
          <div class="tx-item" key={i}>
            <div class="idx">p{i + 1}</div>
            <div class="body">
              {p.voice !== undefined && (
                <div class="head">
                  {p.voice ? (
                    <button class="btn small" onClick={() => props.open(voiceId(p.voice!))} title={voiceId(p.voice)}>
                      ▶ voice {p.voice}
                    </button>
                  ) : (
                    <span class="badge">no voice</span>
                  )}
                </div>
              )}
              {font && (
                <div class="tx-canvas">
                  <TextCanvas font={font} bytes={p.bytes} codes={codes} zoom={zoom} center ink={g?.ink} bg={g?.bg} />
                </div>
              )}
              <Tokens tokens={p.tokens} />
            </div>
          </div>
        ))}
        {extra.length > 0 && (
          <p class="tx-note">
            Voice ids past the last page:{' '}
            {extra.map((s) => (
              <button key={s} class="btn small" onClick={() => props.open(voiceId(s))}>
                {s}
              </button>
            ))}
          </p>
        )}
      </div>
    </div>
  );
}

function MenuView(props: { v: MenuTextValue; font: FontValue | null; codes: TextCodes; open: (id: string) => void }) {
  const { v, font, codes } = props;
  const [colours, setColours] = useState<Colours>('theme');
  const [zoom, setZoom] = useState(2);
  const [filter, setFilter] = useState('');
  const g = colours === 'game' ? GAME.menu : undefined;
  const q = filter.trim().toLowerCase();
  const shown = useMemo(
    () => v.strings.filter((s) => !q || s.tokens.some((t) => t.k === 'text' && t.s.toLowerCase().includes(q)) || String(s.index) === q),
    [v, q],
  );
  // Credits: lines up to a line starting with '*' form one page; its first line is red
  // (src: src/game/Hud/HudOverlay/hudoverlay.c:hud_drawFadingMessage).
  const creditTitle = useMemo(() => {
    const t = new Set<number>();
    if (!v.credits) return t;
    let start = true;
    for (const s of v.strings) {
      const marker = s.bytes[0] === 0x2a || s.bytes[0] === 0x3d;
      if (start && !marker) t.add(s.index);
      start = marker;
    }
    return t;
  }, [v]);
  return (
    <div class="tx-page">
      <Bar languages={v.languages} lang={v.lang} open={props.open} colours={colours} setColours={setColours} zoom={zoom} setZoom={setZoom}>
        <input class="search" style={{ maxWidth: '220px' }} aria-label="Filter strings" placeholder="Filter strings…" value={filter} onInput={(e) => setFilter((e.target as HTMLInputElement).value)} />
      </Bar>
      <p class="tx-note">
        {v.title} · file {v.file} · {v.strings.length} strings
        {v.gameReads && v.gameReads > v.strings.length ? ` · the game indexes ${v.gameReads}; the last ${v.gameReads - v.strings.length} point past the file` : ''}
        {v.credits ? ' · a line starting with * ends a credits page, one starting with = ends the credits' : ''}
        {v.nested ? ` · rzip-packed twice: decoded from the ${v.nested.size.toLocaleString()}-byte inner file (offsets are in it)` : ''}
      </p>
      <div class="tx-list">
        {shown.map((s) => {
          const marker = v.credits && (s.bytes[0] === 0x2a || s.bytes[0] === 0x3d);
          const title = creditTitle.has(s.index);
          return (
            <div class="tx-item compact" key={s.index}>
              <div class="idx" title={`offset 0x${s.offset.toString(16)}`}>
                {s.index}
              </div>
              <div class="body">
                {marker ? (
                  <span class="tx-gap">{s.bytes[0] === 0x2a ? 'end of credits page (not drawn)' : 'end of credits'}</span>
                ) : (
                  font && (
                    <div class="tx-canvas">
                      <TextCanvas font={font} bytes={s.bytes} codes={codes} zoom={zoom} ink={title ? [0xff, 0, 0] : g?.ink} bg={g?.bg} />
                    </div>
                  )
                )}
                <Tokens tokens={s.tokens} />
              </div>
            </div>
          );
        })}
      </div>
    </div>
  );
}

export default function TextView(props: ViewProps<TextValue>) {
  const v = props.decoded.value;
  const { font, error } = useFont(props.client);
  const codes = useMemo(() => textCodes(v.version), [v.version]);
  return (
    <>
      {error && <div class="tx-page tx-note">Font not available: {error}</div>}
      {v.kind === 'context' ? (
        <ContextView v={v} font={font} codes={codes} open={props.open} />
      ) : (
        <MenuView v={v} font={font} codes={codes} open={props.open} />
      )}
    </>
  );
}
