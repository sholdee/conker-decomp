# Conker Explorer: agent brief

Conker Explorer (`viewer/`) shows and extracts every asset of the ROM in the browser. The user drops
their own ROM in. Nothing from the ROM goes into git or leaves the browser. Stack: TypeScript, Vite,
Preact 11, three.js, fflate and Vitest. Node is at `~/.local/bin/node` (v26). It runs `.ts` files
directly.

## Hard rules
- **No game data in git.** This means ROM bytes, extracted assets, game text and hashes of whole
  files that identify content. Tests read local ROMs at run time (`test/roms.ts`) and skip a missing
  ROM. Snapshot files can hold SHA-1 hashes of *decoded outputs* only.
- **Research our own decomp only.** Do not read or use DevOldSchool/conkers-bfd-decomp,
  sylas94/conker-asset-viewer, LuaxY/conker.wtf or other third-party Conker extractors. Get each
  format from the C in `conker/src` and `conker/include`, and from ROM evidence. When you are stuck,
  write this in your report. Do not search other sources for Conker formats.
- **Permitted general N64 code.** You can port code from magcius/noclip.website (MIT; see
  `src/Common/N64/` and its Rare game folders `BanjoKazooie`, `BanjoTooie`, `DonkeyKong64`) and from
  ares (ISC; the RSP in `ares/n64/rsp/`). Put a header comment on each ported file that names the
  source path and the license, and add the project to `THIRD_PARTY.md`. Do not copy or closely read
  GPL code (GLideN64, mupen64plus and others), because this repository is MIT.
- **Cite the C.** Put `// src: <path under conker/>:<function>` next to each piece of decoding logic.
  Use the struct and field names from the headers. When you find the meaning of a field, put it in
  your report as a rename candidate. Do not change C unless the task tells you to.
- **Report coverage honestly.** A `Decoded` has three byte lists. A false number makes the 100% goal
  worthless.
  - `covered`: only the bytes that your decoder interprets. They count as decoded.
  - `padding`: filler or proven-unused bytes whose content is known (zero fill that you checked, records
    that no code reads but that you decode). They are merged into covered and count as decoded.
  - `dead`: identified dead data. Use it only when both are true: a proof that the game never draws or
    uses the bytes (for textures, `loadVerdict(...).notDrawn`), and a reading that is guessed or not
    counted, so that the content is not known. The unread tail of a texture follows the same never-read rule:
    when every load path of a file reads only a prefix of it, with a proof (`Reading.tail`), the reading
    covers the prefix and the rest is dead. Rows of a reading that no use found reads, without such a
    proof, are in no list (`TexIndexEntry.unreadRows`). Dead bytes count as identified, never as decoded. The
    proofs come from the load census of each version (US and EU from the decomp, debug and ECTS from
    their own code), so each version has the dead data its proofs reach (`test/deaddata.test.ts`). The rule is in
    `docs/formats/textures.md`, "Guesses". Do not use it for any other case without the maintainer's
    decision.
  Bytes that you cannot explain stay out of all three lists.
- **Pure decoders.** `decode()` takes unpacked bytes and returns a structured-clone-able value. It
  does not use the DOM or globals. It runs in a Web Worker, and in Node for tests and coverage.

## Layout
- `src/core/` holds the shared code:
  - `rom.ts`: ROM intake.
  - `versions.ts`: the layout of each version.
  - `rzip.ts`: decompression.
  - `gamecode.ts`: the game code block. `ex.game.data` is the decompressed `.data` of the game. Its
    VRAM base is `ex.game.dataVram`.
  - `romtable.ts`: the ROM table tree. `texpool.ts`: the texture pool. `banks.ts`: what each bank holds.
  - `explorer.ts`: the `Explorer` class (index, caches, trees, coverage).
- `src/formats/<id>/` holds one format: `index.ts` (a `FormatModule`, see `src/core/format.ts`),
  helpers and an optional `View.tsx`. Add the module to `src/formats/index.ts` above `raw`. The first
  `match()` that accepts an asset wins, so order is important. Add the view to `src/ui/views.ts`.
- `src/n64/` holds the console-level code that formats share: `gbi.ts` (the microcode's commands and
  mode words), `dl.ts` (the display-list interpreter: display list in, renderer-neutral mesh and
  materials out), `combiner.ts` (RDP state to GLSL), `clip.ts` (the microcode's clipper) and
  `texprovider.ts` (the `TextureProvider` seam between the interpreter and the texel decoder). All of
  it is pure and runs in the worker.
- `src/render/` holds the three.js side: `scene.ts` builds meshes and N64 materials from a `DlResult`,
  `viewer.ts` is the viewport (renderer, toggles, screenshots), `camera.ts` the camera rig (see
  "Viewports, keys and links"), `gltf.ts` the .glb export, `n64clip.ts` the clipped pass. A new
  `THREE.Scene` that draws N64 materials calls `installN64Clip(scene)` once (and `dispose()` on what it
  returns): the game has no near plane, and this draws the triangles that reach behind the camera the
  way the microcode's clipper does. It finds the meshes by their material, so shared geometries and
  materials on several meshes work. Hide its meshes (`enabled = false`) for a pass that swaps the
  materials. A format
  that has geometry decodes to a `DecodedModel` (`src/formats/model/common.ts`) and reuses
  `src/formats/model/View.tsx`.
- `src/runtime/` holds the run-time state: pure ports of the game code that fills the runtime slots
  (eyes and expressions, attachment and level texture binds, texture scrolls, render mode tables,
  colours, lights). Inputs are decoded data plus a `RuntimeState`; the output is a `RuntimeFrame`
  (segment textures, tile offsets, colours, lights). The worker side that collects the inputs and
  decodes the slot variants is `src/formats/model/runtime.ts`. Spec: `docs/formats/runtime.md`.
- `src/audio/` holds the game synth (see below). `viewer/wasm/` holds its C: shims and the RSP interpreter.
- `src/gfxrsp/` runs the game's graphics microcodes from the ROM on the same RSP interpreter (module
  `src/wasm/conker_gfx.wasm`, C in `viewer/wasm/gfx/`) and compares their output with `n64/dl.ts`.
  `src/n64/vertexlight.ts` holds the lighting rules measured that way; the vertex shader in
  `combiner.ts` follows it. Spec: `docs/formats/gfx-ucode.md`. After a change to `dl.ts`, the lighting
  or a draw path's initial state, run `scripts/heavy.sh node scripts/gfx-ucode.ts` (4 seconds): it
  replays every model display list on the microcode and prints the per-vertex differences.
- `src/ui/` holds the app shell. `client.ts` is the worker RPC. Views get `ViewProps` (asset,
  decoded, client, open).
- `src/gen/` is made by `npm run gen` from the decomp headers and the linker map. Do not edit it by
  hand. To add an enum or a symbol, change `scripts/gen.ts`. The generator resolves `#if VERSION` blocks
  for each version (`scripts/versioncond.ts`) and stops on a conditional that it cannot evaluate. An enum
  that differs between versions gets a table per version (`<NAME>_BY_VERSION`, or `byVersion` in
  `scriptops.ts`): pick it with `ex.version.id`, never the US table for every ROM. `heldprop.ts` has a
  function per version of attach_hookHeldProp's switch (`heldPropChoice(version, ...)`, in US bank 09 ids;
  ECTS gets the branches that its VERSION selects, unproven).
  It finds each C file by the definition of a symbol (`locateDef`), not by its path, and reads only the parts
  that it needs (a table, a function) in the text of every version, so that a table defined twice under
  `#if VERSION` / `#else` is never read as one. It compares what it extracts from a part in every version
  (`same()`): a version conditional elsewhere in the file, or one that does not change the value, is ignored;
  one that changes a value of a table written once for every version stops it, and so does a conditional that it
  cannot evaluate in (or around) a part that it reads. `node scripts/gen.ts --check` writes nothing and fails
  when a committed file differs from what the C gives. CI runs it without a linker map, so it checks every file except `symbols.us.ts`, `map.us.ts` and
  `levelscroll.ts`. Two files are not like the others. `syms.other.ts` is not committed (`.gitignore`): every run writes
  it, and so do the npm scripts (`dev`, `build`, `typecheck`, `test`, `coverage`, through `gen.ts --uncommitted`) and
  CI. `map.us.ts` is committed, but only `gen.ts --map-refresh` writes it, from a build of master, in a pull request of
  its own; no other pull request commits it (CONTRIBUTING.md, "Pull requests"). `tools/rename.py`, `mvfile.py`, `cw.py land` and `mw.py land` regenerate `src/gen` and
  commit it with their change; after a hand edit of the C or `symbol_addrs.*.txt`, run `npm run gen` with a US build.
- `docs/formats/<id>.md` (repo root) is the format spec that you write with each decoder: struct
  layouts, field meanings with their C sources, differences between versions and open questions.

## The game synth (`src/audio/`)
Music and sound play through the game's own audio code: the decomp's C compiled to WebAssembly, and
Rare's audio microcode from the ROM on an RSP interpreter. The spec is `docs/formats/audio-engine.md`.
- Build the modules first: `npm run build:wasm` (outputs `src/wasm/conker_audio.wasm` and
  `src/wasm/conker_gfx.wasm`, gitignored). The C sources are `viewer/wasm/` and `conker/src`; the script
  pins the wasi-sdk by SHA-256.
- To let a view play something, embed the component. It shares one engine per page:
  ```tsx
  import { PlayWithGameSynth } from '../../audio/PlayWithGameSynth.tsx';
  <PlayWithGameSynth client={props.client} what={{ sequence: 12 }} />
  <PlayWithGameSynth client={props.client} what={{ sound: 40 }} seconds={3} />
  <PlayWithGameSynth client={props.client} what={{ note: { program: 5, key: 60, seconds: 1 } }} />
  ```
  `sequence` is an index into the sequence table, `sound` an index into the sound bank's instrument 0,
  `program` a bank instrument (1 and up). The second button renders offline and saves a WAV.
  A sequence can start with channels muted: `what={{ sequence: 12, mutedChannels: 0xff00 }}` (bit n is
  MIDI channel n). Give the mask there or in `playSequence(n, { mutedChannels })`, not in a separate call
  after the start: the game's start enables all 16 channels.
- For more control use `GameSynth.shared(client)` (`synth.ts`: play, stop, channel mutes, `render`) or,
  in Node and in workers, `AudioEngine` (`engine.ts`).
- The sequence view (`formats/audio/views/SequenceView.tsx`) plays through it already: `src/audio/register.ts`
  fills the view's `registerSequenceSynth` hook and is loaded with the view (`ui/views.ts`).
- The engine parses the bank and the sequences itself, in C. Do not feed it decoded data.
- For a WAV file use `writeWav` of `src/formats/audio/wav.ts` (`channels: 2` for the engine's stereo PCM).
- `viewer/wasm/` names game symbols and fields. `tools/rename.py` rewrites it; a field rename does not
  (see `tools/RENAMING.md`). `scripts/build-wasm.sh` stops when `audiomgr.c` loses the names that
  `wasm/audio/audiomgr_unit.c` redefines.
- `scripts/acmd-console.ts` checks the engine's command lists against the console's (a `tools/dyntrace`
  run). Run it again after a change to the shims or to the frame logic; the doc has the commands.
- `client.audioPack()` returns the ROM slices the engine reads. They are game data: keep them in memory.

## How a decoder gets data
- `ex.unpacked(asset)` returns decompressed bytes. `ex.asset(id)` finds an asset by id: `t/<path>`
  for table entries, `tex/<n>` for the texture pool, `fixed/<id>` and `game/<part>`.
- `ex.node([bank, i, ...])` does the same walk as `rom_findPath`. `fileTable(buf)` in `romtable.ts`
  does the same as `rom_relocateTable`, for files that are tables.
- The debug and ECTS ROMs number their banks differently (`banks` in `versions.ts`). Match an asset
  by `asset.bank`, the retail bank number that the C uses, not by `asset.path[0]`. Walk with
  `ex.retailNode([0x0f, i])` or `ex.retailAsset([0x0f, i])`; `ex.bank(key)` gives the bank's index in
  the loaded ROM.
- For a table in `.data`, add the symbol to `SYMBOLS` in `scripts/gen.ts` (US addresses come from
  `conker/build/conker.us.map`) and to `DataSymbol` in `versions.ts`. For the other versions, find
  the table with `findTable` (`core/signature.ts`) from the US table, record the address in
  `versions.ts` `symbols`, and add the search to `test/versions.test.ts`. Read it with
  `ex.dataSymbol(sym)`.
- For a function in the game code of another version, use `matchFunction` (`core/codesig.ts`): it finds a US
  function (address and size from `src/gen/map.us.ts`) in that version and lines the two up instruction by
  instruction. `callSites`, `addressRefs` and `linkConstants` list calls, address pairs and link-time constants.
  Record what you find where you use it, and repeat the search in a test, as
  `test/texture-evidence-census-proto.test.ts` does.
- To read what the code of a version without C does with a value, the tests have three helpers. They work on a
  `CodeView` (`test/iconargs.ts`: `pairingView` for US and EU, `protoView` for debug and ECTS). `valueReader` gives a
  register's value as an interval over every path of its function. `stateWriters` (`test/statewriters.ts`) lists
  every store to a range of static memory, also through pointers, and the places where a pointer leaves the
  function. `pairProto` (`test/protopair.ts`) says which prototype function is a US function, instruction for
  instruction. `test/texture-evidence-census-proto-icons.test.ts` uses all three. When a function is too long to
  read that way, run it: `Machine` (`test/mipsrun.ts`) runs a block of a build's code on a state that you choose,
  and records every store. Every register starts unknown: set what the path needs with `setR` and `setF`, because
  a read of another register, or a load of memory that the state does not give, stops the run.
- Return `links: [{ id, rel }]` (for example, the textures of a model). The inspector shows them as
  buttons that open the linked asset.
- For an asset that is inside the game's `.data` (a texture or a table, not a ROM region), add an
  entry to `DATA_ASSETS` in `src/core/dataassets.ts`. Its `locate()` returns the asset's byte range
  in `ex.game.data`: from a `SYMBOLS` address for US, otherwise from a signature search. The
  Explorer indexes the asset as `game/data/<id>` with `inData` set, an empty `rom` range and
  `compressed: false`. `ex.unpacked()` and `ex.stored()` return the `.data` slice, coverage paints no
  ROM bytes for it, and the UI shows its `.data` offset instead of a ROM address. Match the asset by
  its id in your format module. Example: `game/data/fixedfont`.

## Run-time state notes
- A runtime slot needs a source: `game` (ported logic), `default` (a labelled stand-in for gameplay
  state) or `none` (with a note that says why). `test/runtime.test.ts` sweeps every model and prints
  the counts; it fails when a used texture segment has no entry or a resolved one names no pool texture.
- Texture ids in .data are always read from the ROM, relative to `gLevelAssetList4`, the first word of `texturetables.c`
  (`src/runtime/tables.ts`), never copied from the C: they differ between versions.
- Code constants (scroll speeds, the static `gTexAnims` table) are copied from the C by `scripts/gen.ts`
  into `src/gen/levelscroll.ts`.
- A display list must not be re-run to show another state: the renderer swaps slot images
  (`ModelRuntime.variants`) and sets uniforms (`uTile0Off`, colours, lights). Only another render mode
  table rebuilds the materials (`withRenderModeTable`).

## Exports
- An exporter normally runs in the worker: add it to `FormatModule.exporters`.
- An export that needs browser APIs the worker does not have (a canvas, WebAudio) is a UI-side
  exporter: add a `UiExporter` to `UI_EXPORTERS` in `src/ui/exporters.ts`, keyed by format id. It gets
  the asset, its decoded value and the worker client, and returns `ExportFile`s. Import heavy
  libraries inside `run()` so that they load only on use. The inspector shows both kinds of button.
## Derived ("virtual") assets
A format can make parts of an asset addressable as their own assets, for example each sound in the
wave ROM (`snd/<k>`), each instrument blob (`inst/<n>`) or each sequence (`seq/<n>`).
- Add `derive(asset, ex): Asset[]` to the format module. It runs once for each uncompressed asset
  that the module claimed, after all claims and before `describe`.
- The parent must be uncompressed. For a compressed parent the Explorer does not call `derive` and
  records an issue. (A derived asset is a raw ROM range; slicing a parent's unpacked bytes is not
  supported yet.)
- Each derived asset must be uncompressed and lie inside its parent's ROM range. Its `id` must be
  unique among all assets, including other modules' derived assets. It must name a registered
  `format` directly: no `match()` pass is made for it. Give that format `match: () => false`. The
  Explorer sets `parent` to the claimed asset's id, and records an issue (it does not add the
  asset) when a rule is broken. A `derive` that throws also records an issue.
- `ex.unpacked(derived)` returns the ROM bytes in that range, which are the parent's bytes because
  the parent is uncompressed.
- Coverage skips derived assets. The parent's `decode` must report the covered bytes. Do not count
  them twice.
- The ROM tree shows derived assets under their parent. The Library lists them by `category`.
- `ex.children(id)` lists the ids derived from an asset.
- `ex.memo(key, fn)` keeps one parsed structure per ROM that many assets share (for example
  the sound bank). Use a key with your format's prefix (`'audio:bank'`).

## Working in a git worktree
A worktree has no `node_modules`, no ROMs and no build output. Set them up first:
```
cd <worktree>/viewer && ln -s /home/ethan/conker/viewer/node_modules node_modules
export CONKER_ROM_DIR=/home/ethan/conker CONKER_MAP=/home/ethan/conker/conker/build/conker.us.map
```
Do not add npm dependencies. When you think that you need one, write this in your report.
Commit your work on your worktree branch with a clear message. End the message with the
`Co-Authored-By` line that your session gives you.

## Memory
Many agents share one machine. The agents themselves use little memory, but each test or coverage
run loads all four ROMs and can use several GB. Run every `vitest`, `npm run coverage` and
`scripts/shot.ts` command through `scripts/heavy.sh`, for example
`scripts/heavy.sh npx vitest run test/models.test.ts`. The wrapper waits for one of 4 machine-wide
slots and stops the command if it uses more than 6 GB. Run only your own test files while you
iterate. Do not use a RAM disk.

## Large outputs
The session scratchpad and `/tmp` are a RAM-backed tmpfs on this machine. Keep them for small notes, screenshots and
reports. Write anything large (dyntrace runs and their builds, fidelity captures and comparison images, index dumps,
glb exports, more than about 100 MB in total) to disk: under `/home/ethan/conker-ws/<task>/` or a gitignored `build/`
folder of your worktree. Delete it when your task is done, unless the report names it as an artifact to keep.

## Commands (run in `viewer/`)
- `npx tsc --noEmit -p .` checks types. It must pass with no errors.
- `npx vitest run` runs the tests (each test worker loads every local ROM, so the config keeps the
  worker count at 2; while you iterate, run only your own file: `npx vitest run test/<format>.test.ts`). Add `test/<format>.test.ts`. It must decode **every** asset of
  your format on every local ROM with no errors and the expected coverage.
- `npm run coverage -- us` prints the coverage of the full ROM for each format. Put the line for
  your format in your report.
- `npx vite --port <port>` starts a dev server. Then `node scripts/shot.ts --url
  http://localhost:<port>/ --hash '/a/<id>' --out <png> [--theme dark]` takes a headless
  screenshot. Check your view in the two themes. Other agents can run servers at the same time, so
  use a free port.

## Renderer fidelity check
`tools/fidelity` compares the renderer with frames of the real game: a reference emulator runs the game's own
graphics microcode and a software rasterizer, and `scripts/fidelity/run.ts` renders the same asset with the same
camera and state. Use it when you change `src/n64/combiner.ts`, `src/n64/dl.ts`, `src/render/scene.ts` or the
run-time state: a change must not make the `state` rows of `tools/fidelity/results.tsv` worse.
The two checks cover different things. `scripts/gfx-ucode.ts` is exact for what a vertex gets (shade, texture
coordinates) and is the authority for the lighting rules: do not fit a lighting formula to the frames. The
fidelity check covers what a pixel gets (combiner, level of detail, blender, shade interpolation) and the
run-time state. Run both after a change to the lighting.
```
tools/fidelity/fidelity.sh --reuse                    # from the repository root: capture (about 2 minutes)
scripts/heavy.sh node scripts/fidelity/run.ts --results ../tools/fidelity/results.tsv
```
In a worktree, read the captures of another checkout instead of capturing again: add `--captures
<checkout>/build/fidelity --out ../build/fidelity/compare` to the second command.
The frames and the pictures of the comparison are game data: they stay under `build/fidelity`. Commit only
`results.tsv`. `tools/fidelity/README.md` explains the columns, the scene file and how to add a scene.
`scripts/fidelity/scale.ts` (20 seconds) prints the renderer's bias in the places where the dither gives the
RDP's 8-bit value away: use it for a change to the arithmetic of the combiner, the filter or the blender.
`run.ts` and `scale.ts` take `--clip 0` and `--rdp-math 0` to switch the clipped pass or the RDP's byte
arithmetic off for a comparison.
`scripts/fidelity/harness.ts` renders through `buildScene` and `applyRuntimeFrame`
(`src/formats/model/applyframe.ts`), the same calls as the model view: keep it that way.

## UI notes
- Preact 11 does **not** add `px` to numeric style values. Write `` `${n}px` ``.
- Use only the CSS variables in `src/ui/styles.css` for colors. Then the light and dark themes both
  work. A canvas gets the current theme from `effectiveTheme()` in `ui/theme.ts`.
- Load views lazily through `VIEWS`. Do heavy work in the worker (in `decode`), not in the view.

## Viewports, keys and links
Every view navigates the same way. Do not write your own pan, zoom, wheel or key code: use the toolkit.
- **2D content** (an image, a sheet, a plot): use `<Viewport2D>` (`src/ui/Viewport2D.tsx`). Give it
  `bounds` (the extent in world units, for Fit) and `draw(g, f)`. In `draw`, call `f.world(g)` to draw
  in world units, or use `f.toScreen(x, y)` to draw in CSS pixels. Read colours with `f.css('--name')`.
  Set `pixelArt` for texels (no smoothing, whole device pixels, the 100% button). Set
  `background="checker"` for images with alpha or `"bg"` for plots. Set `hashKey="v"` to keep the view
  in the link (a second viewport on the same page needs another key). `onHover` and `onClick` get the
  world position. The viewport gives drag, wheel, pinch, trackpad pan, double-click Fit, the buttons,
  the keys and the PNG button. For a plain raster, use `<RasterViewport raster={…}>`
  (`src/ui/RasterViewport.tsx`). For points, lines and circles in game X/Z, use `<Plot>`
  (`src/formats/datakit/Plot.tsx`), which is built on `Viewport2D`. The pure math is in `src/ui/view2d.ts`.
- **Timelines** (waveforms, rolls, cue and event lanes): call `const tl = useTimeline(length)`
  (`src/ui/Timeline.tsx`). Spread `{...tl.bind}` on the lane canvas. Map time to x with `tl.x(t, width)`
  and back with `tl.t(x, width)`. Draw only `tl.win.t0`…`tl.win.t1` and add both to the draw effect's
  dependencies. Put `<TimelineTools tl={tl} />` under the lane. A click handler that seeks must
  return early when `tl.wasDrag()` is true.
- **3D**: `ModelViewer` (`src/render/viewer.ts`) owns a `CameraRig` (`src/render/camera.ts`): orbit,
  pan, zoom to the cursor, presets, orthographic, fly mode, double-click pivot, fit and reset. A level
  scene passes its own bounds and pickable meshes to `new CameraRig(canvas, { bounds, pickables })`.
  In the view, put `<Viewport3DControls rig={…} assetId={…} shot={…} />` (`src/ui/Viewport3D.tsx`)
  inside the element that holds the canvas, and call `restoreCamera(rig)` once after you create the
  rig. Clip planes and the fly speed follow the size of the bounds.
- **Keys**: every shortcut is in `ACTIONS` in `src/ui/keys.ts`. The `?` overlay and the tooltips are
  made from it. To act on a key, call `useKeyScope({ fit: () => …, zoomIn: … })`. A handler that
  returns `false` passes the key to the scope below (the app). A dialog passes `modal` (`useKeyScope(handlers, true, true)`): the scopes below it get no keys while it is open. Keys do nothing while the focus is in a
  text field, except Esc. For Space (play and pause), call `usePlayPause(toggle)`. For a new key, add
  an entry to `ACTIONS` first and check that no other action uses that key (the test does). Give each
  button `{...keyProps('fit')}`: this sets its title (with the key), its aria-label and its
  aria-keyshortcuts.
- **Links**: the hash is `#/a/<id>?<params>`. App reads only the route. Write your view options with
  `writeParams(assetId, { key: value })` from `src/ui/hashstate.ts` (an empty value removes the key).
  It is throttled and uses `replaceState`, so it adds no history entries. Read the options with
  `currentParams()` when the view mounts or the asset changes. Keys in use: `cam`, `pre`, `o` (3D
  camera), `v`, `v2` (2D view), `f`, `l`, `w`, `sk`, `hp`, `sm` (model options), `clip`, `t` (the model view's
  anim and frame), `ps`, `pt` (the model view's part sets and its Show parts switch), `ll`, `lo`, `ls`, `ld`, `lb`, `lz`, `lp`
  (level scene layers, overlays, selection, draw distance, budget, zone culling, character pose), `at` (the code view's
  go-to address).
- **Screenshots**: `Viewport2D` draws itself again at 2x for the PNG button. A 3D view passes
  `shot={(k) => viewer.screenshot(k)}`, which renders again into an offscreen target. Do not scale up
  the screen image.
- **Accessibility**: use a `<button>` for every control. Give icon buttons an aria-label. Make a
  canvas focusable (`tabIndex={0}`) and give it an aria-label. The `:focus-visible` outline in
  `styles.css` works in both themes. Do not remove it. A list or table whose rows select something is one
  tab stop: spread `rowNav(isTabStop, select)` (`src/ui/rows.ts`) on each row, next to its `onClick`.
