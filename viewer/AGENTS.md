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
  write this in your report. Do not search other sources.
- **Cite the C.** Put `// src: <path under conker/>:<function>` next to each piece of decoding logic.
  Use the struct and field names from the headers. When you find the meaning of a field, put it in
  your report as a rename candidate. Do not change C unless the task tells you to.
- **Report coverage honestly.** `Decoded.covered` lists only the bytes that your decoder interprets.
  Use `padding` only for bytes that you checked are filler or unused. A false number makes the 100%
  goal worthless.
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
- `src/ui/` holds the app shell. `client.ts` is the worker RPC. Views get `ViewProps` (asset,
  decoded, client, open).
- `src/gen/` is made by `npm run gen` from the decomp headers and the linker map. Do not edit it by
  hand. To add an enum or a symbol, change `scripts/gen.ts`.
- `docs/formats/<id>.md` (repo root) is the format spec that you write with each decoder: struct
  layouts, field meanings with their C sources, differences between versions and open questions.

## How a decoder gets data
- `ex.unpacked(asset)` returns decompressed bytes. `ex.asset(id)` finds an asset by id: `t/<path>`
  for table entries, `tex/<n>` for the texture pool, `fixed/<id>` and `game/<part>`.
- `ex.node([bank, i, ...])` does the same walk as `rom_findPath`. `fileTable(buf)` in `romtable.ts`
  does the same as `rom_relocateTable`, for files that are tables.
- For a table in `.data`, add the symbol to `SYMBOLS` in `scripts/gen.ts` (US addresses come from
  `conker/build/conker.us.map`) and to `DataSymbol` in `versions.ts`. For the other versions, find
  the table by a signature search, as `texpool.ts` does.
- Return `links: [{ id, rel }]` (for example, the textures of a model). The inspector shows them as
  buttons that open the linked asset.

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

## Commands (run in `viewer/`)
- `npx tsc --noEmit -p .` checks types. It must pass with no errors.
- `npx vitest run` runs the tests. Add `test/<format>.test.ts`. It must decode **every** asset of
  your format on every local ROM with no errors and the expected coverage.
- `npm run coverage -- us` prints the coverage of the full ROM for each format. Put the line for
  your format in your report.
- `npx vite --port <port>` starts a dev server. Then `node scripts/shot.ts --url
  http://localhost:<port>/ --hash '/a/<id>' --out <png> [--theme dark]` takes a headless
  screenshot. Check your view in the two themes. Other agents can run servers at the same time, so
  use a free port.

## UI notes
- Preact 11 does **not** add `px` to numeric style values. Write `` `${n}px` ``.
- Use only the CSS variables in `src/ui/styles.css` for colors. Then the light and dark themes both
  work. A canvas gets the current theme from `effectiveTheme()` in `ui/theme.ts`.
- Load views lazily through `VIEWS`. Do heavy work in the worker (in `decode`), not in the view.
