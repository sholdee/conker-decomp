// View of the audio microcode regions: what the microcode data says about the text, and a console for the
// game synth that runs it.

import { useState } from 'preact/hooks';
import { PlayWithGameSynth, useGameSynth } from '../../audio/PlayWithGameSynth.tsx';
import { OUTPUT_HEADPHONES, OUTPUT_MONO, OUTPUT_STEREO, OUTPUT_SURROUND } from '../../audio/engine.ts';
import type { ViewProps } from '../../ui/views.ts';
import { COMMANDS, type AudioUcode } from './index.ts';

const hex = (n: number, w = 4) => '0x' + n.toString(16).toUpperCase().padStart(w, '0');

function Num(props: { value: number; max: number; onChange: (n: number) => void; min?: number }) {
  return (
    <input
      class="gs-num"
      type="number"
      min={props.min ?? 0}
      max={props.max}
      value={props.value}
      onInput={(e) => {
        const n = Number((e.target as HTMLInputElement).value);
        if (Number.isInteger(n) && n >= (props.min ?? 0) && n <= props.max) props.onChange(n);
      }}
    />
  );
}

function SynthConsole(props: ViewProps<AudioUcode>) {
  const [synth, state] = useGameSynth(props.client);
  const [sequence, setSequence] = useState(1);
  const [sound, setSound] = useState(0);
  const [program, setProgram] = useState(1);
  const [key, setKey] = useState(60);
  const [muted, setMuted] = useState(0);
  const [mode, setMode] = useState(OUTPUT_STEREO);
  const info = state.info;
  const st = state.status;
  const toggle = (ch: number) => {
    const bit = 1 << ch;
    synth.setChannelsEnabled(bit, (muted & bit) !== 0);
    setMuted(muted ^ bit);
  };
  const setOutput = (m: number) => {
    setMode(m);
    synth.setOutputMode(m);
  };
  return (
    <div class="gs-card">
      <h3>Game synth</h3>
      <p>
        The game's own sequence player and synthesizer (the decompiled C, compiled to WebAssembly) build each frame's audio
        command list, and this microcode runs it on an RSP interpreter. Samples, instruments and sequences load from your ROM
        on demand, as on the console.
      </p>
      <div class="gs-row">
        <label>Sequence</label>
        <Num value={sequence} max={(info?.sequenceCount ?? 150) - 1} onChange={(n) => (setSequence(n), setMuted(0))} />
        <PlayWithGameSynth client={props.client} what={{ sequence, mutedChannels: muted }} label="Play" name={`sequence_${sequence}`} />
      </div>
      <div class="gs-row">
        <label>Channels</label>
        <span class="gs-chans">
          {Array.from({ length: 16 }, (_, ch) => (
            <button
              key={ch}
              class={`gs-chan${st && st.channels & (1 << ch) ? ' used' : ''}${muted & (1 << ch) ? ' muted' : ''}`}
              title={`MIDI channel ${ch + 1}: click to ${muted & (1 << ch) ? 'unmute' : 'mute'}`}
              onClick={() => toggle(ch)}
            >
              {ch + 1}
            </button>
          ))}
        </span>
      </div>
      <div class="gs-row">
        <label>Sound</label>
        <Num value={sound} max={(info?.soundCount ?? 1762) - 1} onChange={setSound} />
        <PlayWithGameSynth client={props.client} what={{ sound }} label="Play" name={`sound_${sound}`} />
      </div>
      <div class="gs-row">
        <label>Instrument</label>
        <Num value={program} min={1} max={(info?.instrumentCount ?? 170) - 1} onChange={setProgram} />
        <span class="fine">key</span>
        <Num value={key} max={127} onChange={setKey} />
        <PlayWithGameSynth client={props.client} what={{ note: { program, key, seconds: 1 } }} label="Play note" name={`instrument_${program}_key_${key}`} />
      </div>
      <div class="gs-row">
        <label>Output</label>
        <div class="seg">
          {([[OUTPUT_MONO, 'Mono'], [OUTPUT_STEREO, 'Stereo'], [OUTPUT_HEADPHONES, 'Headphones'], [OUTPUT_SURROUND, 'Surround']] as const).map(([m, name]) => (
            <button key={m} aria-pressed={mode === m} onClick={() => setOutput(m)}>
              {name}
            </button>
          ))}
        </div>
      </div>
      <div class="gs-row">
        <label>Level</label>
        <span class="gs-meter">
          <span style={{ width: `${state.running && st ? Math.min(100, (100 * st.peak) / 32767) : 0}%` }} />
        </span>
        <span class="gs-stat">
          {info ? `${info.sampleRate} Hz · ` : ''}
          {state.running && st
            ? `${st.commands} commands, ${st.rspInstructions.toLocaleString()} RSP instructions per frame · ${st.loadedBanks} instruments and sounds loaded`
            : state.phase === 'ready'
              ? 'idle'
              : state.phase === 'loading'
                ? 'loading…'
                : state.phase === 'error'
                  ? ''
                  : 'not started'}
        </span>
      </div>
    </div>
  );
}

import CodeView from '../code/View.tsx';
import type { CodeListing } from '../code/types.ts';

export default function AudioUcodeView(props: ViewProps<AudioUcode>) {
  const v = props.decoded.value;
  return (
    <div class="gs-page">
      <SynthConsole {...props} />
      {v.part !== 'data' && (
        <div class="gs-card">
          <h3>{v.part === 'boot' ? 'rspboot' : 'Microcode text'}</h3>
          <p>
            {v.part === 'boot'
              ? 'The SDK boot microcode. The audio task starts here: it copies the first 0xF80 bytes of the microcode text to IMEM 0x1080 and 0x800 bytes of its data to DMEM, then jumps to the text.'
              : 'RSP instructions, longer than the 4 KB of IMEM: the table in the microcode data splits it into two parts, and the microcode loads the second over the end of the first for the MP3 commands.'}{' '}
            {v.words?.toLocaleString()} instruction words.
          </p>
        </div>
      )}
      {v.part === 'data' && (
        <div class="gs-card">
          <h3>Microcode data</h3>
          <p>
            {hex(props.asset.rom.end - props.asset.rom.start)} bytes, the same in every version of the game. rspboot copies the
            first 0x0800 to DMEM: they start with the two tables below. Sequences and sounds render the same with the other
            0x0350 bytes cleared, so only the MP3 commands can use those.
          </p>
        </div>
      )}
      {v.overlays && (
        <div class="gs-card">
          <h3>Parts of the text</h3>
          <table class="gs-table">
            <thead>
              <tr>
                <th>Part</th>
                <th>Offset in the text</th>
                <th>Size</th>
                <th>IMEM address</th>
              </tr>
            </thead>
            <tbody>
              {v.overlays.map((o, i) => (
                <tr key={i}>
                  <td>{i === 0 ? '0 (loaded by rspboot)' : `${i} (loaded on demand)`}</td>
                  <td class="num">{hex(o.offset)}</td>
                  <td class="num">{hex(o.size)}</td>
                  <td class="num">{hex(o.address)}</td>
                </tr>
              ))}
            </tbody>
          </table>
        </div>
      )}
      {v.dispatch && (
        <div class="gs-card">
          <h3>Command dispatch table</h3>
          <table class="gs-table">
            <thead>
              <tr>
                <th>Command</th>
                <th>Handler</th>
                <th>Name</th>
                <th>What the game uses it for</th>
              </tr>
            </thead>
            <tbody>
              {v.dispatch.map((a, i) => (
                <tr key={i}>
                  <td class="num">{hex(i, 2)}</td>
                  <td class="num">{hex(a)}</td>
                  <td>{COMMANDS[i].name}</td>
                  <td>{COMMANDS[i].note}</td>
                </tr>
              ))}
            </tbody>
          </table>
        </div>
      )}
      {props.decoded.value.listing && (
        <div class="gs-listing">
          <h3>Disassembly</h3>
          <CodeView {...(props as unknown as ViewProps<CodeListing>)} decoded={{ ...props.decoded, value: props.decoded.value.listing }} />
        </div>
      )}
    </div>
  );
}
