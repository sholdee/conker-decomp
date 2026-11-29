# Conker Explorer

An in-browser viewer and extractor for the assets of Conker's Bad Fur Day. You bring your own ROM. It
is read locally in your browser and is never uploaded.

**Supported ROMs:** US and EU retail, the Oct 2000 debug prototype and the Aug 2000 ECTS prototype,
in any byte order (.z64, .v64, .n64). The tool identifies the version by SHA-1.

## Use
```
cd viewer
npm install
npm run dev        # http://localhost:5173
```
Drop the ROM onto the page. The browser keeps the ROM in its private storage (OPFS), so you do not
have to drop it again after a reload. **Forget ROM** deletes it.

The model view shows models as the game draws them by default: the eye, expression and swap textures,
the level texture animations and scrolls, the render mode table, colours and lights come from the game's
own logic (`src/runtime/`, spec in [`docs/formats/runtime.md`](../docs/formats/runtime.md)). The **Parts**
tab has the controls (expression, eye state, blinking, look, alpha, render modes, lights, slot textures),
and **Play** runs the game's per-frame logic.

A cutscene opens on its **Playback** tab: the level, the actors with their animations and faces, the
cutscene camera, the subtitles in the ROM's font, the voice clips and the music through the game synth,
on one clock at the game's frame rate (Space plays, `,` and `.` step a frame, `C` switches to a free
camera, `L` loops). The **Timeline** tab shows the tracks, keys and events
([`docs/formats/cutscene.md`](../docs/formats/cutscene.md)).

## Develop
- `npm test`: unit tests plus full decodes of the local ROMs. It looks for `../baserom.<ver>.z64` or
  `$CONKER_ROM_DIR/baserom.<ver>.z64`. It skips a version when it does not find the ROM.
- `npm run coverage`: decodes everything and writes `coverage.json`, which holds numbers only.
- `npm run gen`: regenerates `src/gen/` from the decomp's headers and linker map. Build the US ROM
  first (`make` in `conker/`): gen fails when the map names source files that no longer exist.
- `npm run build:wasm`: builds `src/wasm/conker_audio.wasm`, the game synth (the game's audio C and an
  RSP interpreter). It downloads a pinned wasi-sdk into `~/.cache/conker-explorer` the first time. Run it
  once before `npm test`, `npm run dev` or `npm run build`; without it the audio engine tests skip and
  the "Play with game synth" buttons report that the module is missing.
- `npm run build`: typechecks and builds the static site into `dist/`.

How the code is organized, and the rules for adding a format, are in [AGENTS.md](AGENTS.md).
Format specs are in [`docs/formats/`](../docs/formats/).
- [Code: MIPS and RSP](../docs/formats/code.md): disassembly of init, game code, `.data`, the
  debugger and the RSP microcodes, with linker-map symbols for US.
