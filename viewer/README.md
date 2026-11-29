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

## Model review sheet
`scripts/model-sheet.ts` makes a review sheet of the character models whose id has no name in
`enum CharacterType`. The maintainer names models from these renders, and a view link from the sheet is
the evidence that `tools/RENAMING.md` ("Character and model names") accepts.
```
scripts/heavy.sh node scripts/model-sheet.ts --out ~/conker-ws/model-sheet [--rom us] [--port 5484]
```
- For each id it renders the model view in its default run-time state (light theme) from the front, the
  side, the back and above, plus a close-up of the head when the model has eye or swap texture slots.
  Each render has its view link (`#/a/t/1/<id>?cam=...`).
- It collects facts: triangles, bones, the `ModelDef` (bank 11), the anim table (bank 0F) and clips
  (bank 02), the textures (thumbnails), the models that share textures or the skeleton, and where the
  id is used: the base spawn tables that every level loads first (`basespawns.c`) and the spawn records
  of each level, cutscene tracks (type 2, through the spawn ids; generic cutscenes only through the base
  table, because they play in any level) and the C lines that test the id (also through a local that
  holds the type). A render that shows only the background is marked empty.
- It writes `index.html` (works offline; type proposed names and download them as a CSV),
  `model-sheet.csv` (an empty `proposed_name` column) and `facts.json`. Models are ordered in clusters
  of shared textures or skeletons, the most used first.
- The output is game data. `--out` must be outside the repository: the script refuses a directory
  inside any git checkout. Without the ROM it prints a note and exits.
- It starts its own Vite server on `--port`, or uses `--url` of a running one. `--ids 8,0x1B` limits
  the ids, `--no-shots` rewrites the page and keeps the renders and view links of an earlier run, and
  `--notes notes.json` (`{"0x1B": "..."}`) adds a description under an id. Keep notes to what the
  render shows: the summary line carries the counts.

How the code is organized, and the rules for adding a format, are in [AGENTS.md](AGENTS.md).
Format specs are in [`docs/formats/`](../docs/formats/).
- [Code: MIPS and RSP](../docs/formats/code.md): disassembly of init, game code, `.data`, the
  debugger and the RSP microcodes, with linker-map symbols for US.
