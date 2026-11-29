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
have to drop it again after a reload. **Forget ROM** deletes it (and the scratch files that **Export all**
uses in Firefox and Safari; each is also deleted 10 minutes after its download, or at the next start).

The model view shows models as the game draws them by default: the eye, expression and swap textures,
the level texture animations and scrolls, the render mode table, colours and lights come from the game's
own logic (`src/runtime/`, spec in [`docs/formats/runtime.md`](../docs/formats/runtime.md)). The **Parts**
tab has the controls (expression, eye state, blinking, look, alpha, render modes, lights, slot textures),
and **Play** runs the game's per-frame logic.

A character model also plays its animations: the **Anims** tab lists them (the model's anim table and its
bank 02 clips), and the bar under the view plays, scrubs and slows them on the textured model (Space plays
and pauses). **glTF with animations and morphs** exports the model with one skin, every clip at 30 Hz and the
vertex morphs as morph targets ([`docs/formats/animation.md`](../docs/formats/animation.md)).
## Browsers
Current desktop Chrome (and Edge), Firefox and Safari, with WebGL2. Phones and tablets are not supported.
The QA report, with what was checked in each browser, is [`docs/explorer-qa.md`](../docs/explorer-qa.md).
- **Export all** asks where to save the zip in Chrome and Edge. Firefox and Safari have no save dialog for
  scripts: there the zip is written to the browser's private storage first and then downloaded.
- In a private window the browser may give the page no storage. The ROM is then not kept, and you drop it
  again after a reload.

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
- `node scripts/e2e.ts`: the end-to-end tour in Chromium, Firefox and WebKit (Playwright). It drops the ROM
  on the page, opens one asset of each kind (model with a .glb export, the largest level, texture, sound,
  voice, sequence through the game synth, animation, text, script, plot, cutscene, code listing), opens the
  big trees, runs Export all, checks the console and an accessibility lint, and reloads to check that the
  ROM comes back from storage. It prints timings and memory, and writes screenshots and a JSON report to
  `--out` (default: the OS temp folder; keep it out of the repository, the pictures are game data).
  Options: `--browsers chromium,firefox,webkit`, `--themes light,dark`, `--rom us`, `--steps model,code,…`,
  `--prod` (test a production build and report the bundle sizes), `--coverage` (also run **Measure
  coverage** in each browser: its time, the frame gaps meanwhile and the worker's memory high-water mark),
  `--url <server>` or `--port <n>`, `--out <dir>` (screenshots; default `conker-e2e` in the OS temp folder),
  `--json <file>` (the whole report; default `<out>/e2e-report.json`) and `--a11y-lax` (report accessibility
  findings without failing the run). It exits 1 when a check fails, an accessibility finding included, and
  0 with a message when the ROM is missing. The numbers in `docs/explorer-qa.md` come from
  `node scripts/e2e.ts --prod --coverage`. Install the browsers once with
  `npx playwright install chromium firefox webkit`. On a Linux that is not Ubuntu, WebKit also needs
  `bash scripts/webkit-deps.sh` (two Ubuntu libraries, fetched into `~/.cache`, no root). Run it through
  `scripts/heavy.sh` on a shared machine.

How the code is organized, and the rules for adding a format, are in [AGENTS.md](AGENTS.md).
Format specs are in [`docs/formats/`](../docs/formats/).
- [Code: MIPS and RSP](../docs/formats/code.md): disassembly of init, game code, `.data`, the
  debugger and the RSP microcodes, with linker-map symbols for US.
