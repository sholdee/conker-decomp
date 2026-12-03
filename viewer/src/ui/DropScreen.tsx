import { useRef, useState } from 'preact/hooks';
import type { ThemeChoice } from './theme.ts';
import { REPO } from './links.ts';

export function DropScreen(props: {
  busy: string | null;
  error: string | null;
  /** The chosen file; the worker reads it (the page keeps no copy of the ROM). */
  onFile: (f: Blob) => void;
  theme: ThemeChoice;
  setTheme: (t: ThemeChoice) => void;
}) {
  const [over, setOver] = useState(false);
  const input = useRef<HTMLInputElement>(null);
  const take = (f: File | undefined) => {
    if (f) props.onFile(f);
  };
  return (
    <div class="drop">
      <div class="drop-card">
        <h1>Conker Explorer</h1>
        <p>View and extract every asset of Conker&rsquo;s Bad Fur Day, from your own ROM.</p>
        <p>
          Conker Explorer is part of the <a href={REPO}>Conker&rsquo;s Bad Fur Day decompilation</a> on GitHub.
        </p>
        <div
          class={`dropzone${over ? ' over' : ''}`}
          role="button"
          tabIndex={0}
          onClick={() => input.current?.click()}
          onKeyDown={(e) => (e.key === 'Enter' || e.key === ' ') && input.current?.click()}
          onDragOver={(e) => {
            e.preventDefault();
            setOver(true);
          }}
          onDragLeave={() => setOver(false)}
          onDrop={(e) => {
            e.preventDefault();
            setOver(false);
            take(e.dataTransfer?.files[0]);
          }}
        >
          {props.busy ? (
            <strong role="status">{props.busy}</strong>
          ) : (
            <>
              <strong>Drop a ROM here</strong>
              <div class="fine">or click to choose a file (.z64, .v64, .n64)</div>
            </>
          )}
        </div>
        <input
          ref={input}
          type="file"
          accept=".z64,.v64,.n64,.rom,.bin"
          hidden
          onChange={(e) => take((e.currentTarget as HTMLInputElement).files?.[0])}
        />
        {props.error && (
          <p class="error" role="alert">
            {props.error}
          </p>
        )}
        <p class="fine">
          Supports the US and EU retail ROMs and the Oct 2000 debug and Aug 2000 ECTS prototypes. Your ROM is read
          in this browser tab and kept only in this browser&rsquo;s private storage. It is never uploaded.
        </p>
        <div class="seg" role="group" aria-label="Theme" style={{ marginTop: '10px' }}>
          {(['system', 'light', 'dark'] as ThemeChoice[]).map((t) => (
            <button aria-pressed={props.theme === t} onClick={() => props.setTheme(t)} key={t}>
              {t[0].toUpperCase() + t.slice(1)}
            </button>
          ))}
        </div>
      </div>
    </div>
  );
}
