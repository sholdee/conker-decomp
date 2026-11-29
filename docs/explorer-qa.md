# Conker Explorer: cross-browser QA and performance

This report covers the QA pass before the first public release of Conker Explorer (`viewer/`). The targets
are the current desktop Chrome, Firefox and Safari, with WebGL2. Phones and tablets are not targets.

Date of the measurements: 2026-11-29. ROM: US, unless the text names another ROM.

## How it was tested

`viewer/scripts/e2e.ts` drives three browsers through Playwright 1.65.1. The README tells how to run it.
For each browser and each theme (light, dark) it does these steps:

1. It opens the page, drops the ROM through the drop screen's file input, and waits for the asset index.
2. It opens one asset of each kind, waits until the view is ready, checks the console and the page for
   errors, runs an accessibility lint and takes a screenshot:
   - **model**: `t/1/0` (Conker). It waits for the first WebGL frame, then exports the `.glb` and checks the
     file's `glTF` magic. When the export comes as a zip, the zip must hold one `.glb` with that magic.
   - **level**: the largest level geometry asset (`t/4/60` on US). It orbits for 1.2 s and records the frame
     gaps, checks that the wheel does not scroll the page, and enters and leaves fly mode (pointer lock).
   - **texture**: `tex/1`.
   - **sound**: `snd/0`. It presses Play and waits for the Stop state.
   - **voice**: `t/22/1`. It waits for `decodeAudioData` (MP3), then plays the clip.
   - **sequence**: `seq/2`. It plays the sequence through the game synth (WebAssembly and the RSP
     interpreter in a worker) and checks that PCM buffers reach the `AudioContext`.
   - **anim**: `t/2/0/0`. It presses `]` until 30 clips were shown. A clip is two assets in the tree, its
     header and its frames, and both show the clip: this is 59 assets and 58 presses. After each press, the
     route must move to an asset that was not shown before, and the view must follow. The tour counts the
     WebGL contexts that the page makes: one for each view (58). One canvas is left at the end.
   - **text**, **script**, **plot**, **cutscene**: the first asset of each format.
   - **code**: `game/code` (560,218 rows). It scrolls from the top to the bottom in 40 frames and checks
     that the last row is reachable.
3. It opens the Library's Textures (7,816 rows) and Animations (6,721 rows) categories with one click each,
   and scrolls through the tree.
4. It runs **Export all** for the Fonts category, checks the zip, and checks that the OPFS scratch file has
   a name of its own (`export.<id>.part`).
5. With `--coverage` it runs **Measure coverage**: this decodes every asset in the worker. It records the
   frame gaps on the page during the run, and the memory after it.
6. It opens the `?` overlay and closes it with Esc. Then it opens the model again, reloads the page and
   checks that the ROM comes back from OPFS, that the route (with the camera) is the same, and that the
   model opens again.

A step fails on any of these checks. An accessibility finding also fails the run: a lint finding, or a `?`
dialog that does not open or close (`--a11y-lax` only reports them).

Each run uses a new browser profile, so OPFS starts empty. The numbers below come from a production build
(`--prod`: `vite build`, served by `vite preview`). This server sends COOP and COEP headers, because
`measureUserAgentSpecificMemory` needs them. The app itself does not need the headers.

| Browser in the test | Engine | Graphics in the test |
|---|---|---|
| Chromium 159.0.8154.6, new headless mode | Blink, as in Chrome 159 | SwiftShader (software GL, as `scripts/shot.ts` uses) |
| Firefox 159.0 (Playwright build), headless | Gecko | host GPU (Radeon R9 200 series) |
| WebKit 27.2 (Playwright WPE build for Linux), headless | WebKit, as in Safari | WebKit's GL in WPE |

**Limits of this method.** The WebKit build is the engine that Safari uses, but it is not Safari on macOS.
These macOS-only parts were not tested in a browser: trackpad gesture events, the real audio output device,
and the GPU process of Safari. The Linux host also needs two Ubuntu libraries for WebKit
(`scripts/webkit-deps.sh`). Headless browsers do not play sound to a device. The test checks the
`AudioContext` state and the scheduled buffers, not what a person hears. A person must still check a
real Safari on a Mac before the release (see "Still to check by hand").

## Results: browsers × checks

All checks pass in the three browsers, in both themes, on the US ROM (`--prod --coverage`, 6 runs). "ok"
means: the view was ready, there was no console error or warning and no error panel, and the step's own
check passed. The numbers in this report come from that run. Two more full runs passed again, with timings
within about 10% of these: one with the fly mode step and the first keyboard fixes, and one after the review
fixes (the stricter animation, reload and export checks, the accessibility findings that fail the run, the
row keyboard support and the scratch file names). In both, all three headless browsers granted pointer lock,
and the lint had no findings.

| Check | Chromium | Firefox | WebKit |
|---|---|---|---|
| WebGL2 context | ok | ok | ok |
| ROM drop through the file input, index | ok | ok | ok |
| ROM saved in OPFS; a reload opens it without a drop, on the same route | ok | ok | ok |
| Model: first frame, `.glb` export (download, `glTF` magic) | ok | ok | ok |
| Largest level: first frame, orbit, the wheel does not scroll the page | ok | ok | ok |
| Fly mode (pointer lock request; Esc leaves) | ok | ok | ok |
| Texture (2D viewport) | ok | ok | ok |
| Sound: Play (AudioContext `running`) | ok | ok | ok |
| Voice: `decodeAudioData` of the MP3 stream, Play | ok | ok | ok |
| Sequence through the game synth (WebAssembly in a worker, PCM scheduled) | ok | ok | ok |
| Animation: 30 clips (59 assets) in a row with `]`, the route moves each time | ok | ok | ok |
| Text, script, plot and cutscene views | ok | ok | ok |
| Code listing: scroll to the last of 560,218 rows | ok | ok | ok |
| Library trees: 7,816 and 6,721 rows, scroll | ok | ok | ok |
| Export all without a save dialog (OPFS scratch file of its own, then download) | ok | ok | ok |
| Measure coverage in the worker (96.62% identified, as in Node) | ok | ok | ok |
| The `?` overlay opens, and Esc closes it | ok | ok | ok |
| Accessibility lint (see below) | no findings | no findings | no findings |
| Light and dark theme screenshots | checked | checked | checked |

Other ROMs (Chromium, light theme, production build): EU and the debug ROM pass every step. The ECTS ROM
passes every step that it has assets for. It has no decoded models, levels or animation clips yet, so the
tour skips those three steps there. No step threw on any ROM.

The tour ignores these console messages on purpose:
- Firefox: "WebGL context was lost." when a 3D view closes. `ModelViewer.dispose()` calls
  `forceContextLoss()` to give the context back at once.
- Firefox: "This site appears to use a scroll-linked positioning effect". This is a hint about the
  virtualized lists (the tree and the code listing place their rows from the scroll position). The frame
  gaps below show no problem.
- Firefox: the deprecation warning for `WEBGL_debug_renderer_info`. Only the tour reads this extension, and
  the tour does not read it in Firefox.

## Timings

Milliseconds from opening the asset (setting the URL hash) to the ready view, production build. For a 3D
view, "ready" means its first WebGL frame. Each cell gives the light run, then the dark run.

| Step | Chromium | Firefox | WebKit |
|---|---|---|---|
| ROM drop to index (topbar shown) | 179 / 178 | 281 / 284 | 182 / 182 |
| Reload to index (ROM from OPFS) | 194 / 193 | 305 / 312 | 213 / 197 |
| Model `t/1/0`, first frame (the first 3D view also loads the three.js chunk) | 338 / 363 | 107 / 101 | 365 / 139 |
| `.glb` export of `t/1/0` | 187 / 159 | 84 / 68 | 51 / 49 |
| Largest level `t/4/60`, first frame | 584 / 588 | 168 / 144 | 711 / 176 |
| Texture `tex/1` | 211 / 215 | 203 / 203 | 193 / 192 |
| Sound `snd/0`; Play to playing | 31 / 30; 87 / 83 | 31 / 33; 56 / 55 | 37 / 35; 52 / 48 |
| Voice `t/22/1` (MP3 decode); Play to playing | 35 / 37; 34 / 34 | 26 / 30; 49 / 49 | 34 / 36; 46 / 44 |
| Sequence `seq/2`; first Play to playing (loads the wasm and the bank) | 36 / 36; 68 / 68 | 39 / 42; 82 / 80 | 38 / 38; 76 / 79 |
| Animation clip `t/2/0/0` | 99 / 102 | 60 / 57 | 139 / 106 |
| Text, script, plot, cutscene | 28 to 42 | 32 to 50 | 40 to 150 |
| Code listing `game/code` (unpacks the 507 code pages on first use) | 212 / 175 | 204 / 199 | 220 / 221 |
| Measure coverage (every asset decoded in the worker) | 7,106 / 7,106 | 7,610 / 7,708 | 7,135 / 7,134 |

The `.glb` files differ by a few KB between the browsers (248,236, 241,152 and 238,944 bytes), because each
browser's canvas encodes the embedded PNG textures in its own way. The model data is the same.

Chromium draws with SwiftShader, a software renderer, so its 3D numbers are slower than on a real GPU.

## Start-up

Milliseconds of each start-up phase in the explorer worker (the `timings` of the open call), light run.
The dark runs are within a few ms.

| Phase | Chromium | Firefox | WebKit |
|---|---|---|---|
| Read the File (64 MB) in the worker | 13 | 30 | 20 |
| Byte order (the US ROM is already z64) | 0 | 0 | 0 |
| SHA-1 (`crypto.subtle.digest`) | 40 | 63 | 36 |
| Game code block (page table and the compressed .data; the pages unpack later) | 5 | 4 | 3 |
| Asset table walk | 2 | 2 | 1 |
| Texture pool and microcode layout | 2 | 1 | 2 |
| Index (assets from the tables) | 11 | 12 | 10 |
| Format claims (`match`) | 18 | 16 | 16 |
| Derived assets and descriptions | 24 | 19 | 14 |
| **Worker total** | **115** | **149** | **104** |
| Save in OPFS (after the index, first visit only) | 12 | 13 | 11 |
| Library tree, ROM tree (build and copy to the page) | 7, 11 | 8, 14 | 13, 15 |

Before this pass, the game code phase took 25 to 35 ms, because it unpacked all 507 code pages (2 MB) at
start-up. Now `GameCode.code` unpacks them on first use (the code views and the animation sine table). In
runs made one after the other (before the file read moved into the worker), the worker total went from 114 to
96 ms in Chromium, from 146 to 119 ms in Firefox and from 115 to 83 ms in WebKit.

SHA-1 is now the largest phase. The version layout depends on the hash, so the index cannot start before
the hash is known. One possible change would guess the version from the ROM structure, build the index while
the digest runs, and check the hash at the end. This would save 36 to 63 ms at most. It was not done:
start-up is already under 0.3 s in every browser, and the change would add a second code path to
`core/rom.ts`.

## Memory

Chromium's `performance.measureUserAgentSpecificMemory()` gives the JavaScript and DOM memory of each realm,
ArrayBuffers included. Firefox and WebKit have no such API. **For Firefox and WebKit this report has no
memory figure from the browser.** The tour reads `Explorer.stats()` from the worker in every browser, but
those numbers are the sizes of the explorer's own buffers. They are the same in all three browsers, and they
are not heap or process measurements. Heap snapshots were not used: Playwright opens a Chrome DevTools
Protocol session (`newCDPSession`) only in Chromium, and its API has no heap snapshot call for Firefox or
WebKit. In Chromium, `measureUserAgentSpecificMemory` already gives the numbers per realm.

| When | Page (window) | Explorer worker | Synth worker | Total |
|---|---|---|---|---|
| After the ROM drop | 5.2 MB | 75.3 MB | not started | 81.2 MB |
| After the tour and Measure coverage | 8.1 MB | 146.5 MB | 22.1 MB | 181.8 MB |

What the explorer worker holds (`Explorer.stats()`):
- the ROM: 64 MB. This is the only copy in the page.
- the game .data: 185 KB. The game code: 2 MB, but only after a code view or the sine table needed it.
- the unpacked-asset LRU: 0.7 MB after the drop and 25.1 MB after coverage (the budget is 96 MB).
- the decoded-asset LRU: 256 entries at most. There are 153 memos after coverage.

The synth worker copies the slices of the ROM that the game's audio code reads. Most of them are the 21.7 MB
wave ROM.

Changes in this pass:
- Before, the worker sent a copy of the normalized ROM (64 MB) back to the page, so that the page could save
  it in OPFS. The page also read the dropped file itself (another 64 MB, then transferred to the worker).
  Now the worker reads the File (and the OPFS copy on a reload) and saves the ROM itself. The page never
  holds ROM bytes.

  Measured before and after, Chromium, production build, US ROM drop into a new profile, 3 runs each. "Before"
  is the explorer branch at `6258b305b`, "after" is this branch. The realm numbers come from
  `measureUserAgentSpecificMemory()` when the index shows and again after a forced GC (CDP
  `HeapProfiler.collectGarbage`). The peak is `VmHWM` (peak resident memory, from `/proc`) of the page's
  renderer process, which also holds the workers. The script was a one-off outside the repository; it builds
  each tree, serves it with the COOP and COEP headers and reads these values. The runs agreed within 3 MB.

  | | Before | After |
  |---|---|---|
  | Window realm when the index shows | 5.1 to 5.5 MB | 5.1 to 5.2 MB |
  | Explorer worker realm | 77.2 MB | 75.3 MB |
  | All realms after a GC | 83.1 MB | 81.0 MB |
  | Renderer process, peak resident memory during the drop | 366 to 369 MB | 268 to 269 MB |
  | Renderer process, resident memory 1 s after the index | 263 to 266 MB | 263 to 264 MB |

  The two 64 MB copies on the page were short-lived: the old page let them go once the save was done. So
  the gain is in the peak (about 100 MB less during the drop), not in the memory that stays. The worker is
  2 MB smaller because the game code pages now unpack on first use.
- Export all, without a save dialog (Firefox, Safari), collected the whole zip in memory before the
  download. Now it streams the zip into a scratch file in OPFS and downloads that file.
- The 3D views of the animation formats now release their WebGL context when they close, as the model view
  already did. In the tour (30 clips) no browser warned about too many contexts, with or without this
  change.

## Bundle

Production build (`vite build`). Sizes are without source maps; the gzip sizes are gzip -9, from the tour's
report.

| | Raw | gzip |
|---|---|---|
| All files (66) | 1.71 MB | 549 KB |
| Loaded at start: `index.html`, the entry chunk, the CSS and the explorer worker | 433 KB | 153 KB |
| of which the entry chunk | 61.3 KB | 22.3 KB |
| of which the explorer worker (every decoder) | 369 KB | 131 KB |

Everything heavy loads on first use:

| Chunk | Raw | gzip | Loads when |
|---|---|---|---|
| three.js renderer and OrbitControls | 373 KB | 88 KB | the first 3D view |
| three.js core | 192 KB | 51 KB | the first 3D view |
| Linker map symbols (US) | 312 KB | 88 KB | the first code view (in the worker) |
| Game synth (`conker_audio.wasm`) | 97 KB | 33 KB | the first Play through the game synth |
| Model view (with the 3D viewport and the render mode tables) | 58 KB | 19 KB | the first model |
| glTF exporter | 41 KB | 12 KB | the first `.glb` export |
| Code view | 22 KB | 9 KB | the first code asset |
| fflate (zip) | 12 KB | 6 KB | the first zip export (before this pass, it was in the entry chunk) |

Making fflate lazy cut the entry chunk from 71.6 KB (27.1 KB gzip) to 61.3 KB (22.3 KB gzip). The worker
keeps its own copy of fflate, because it needs the rzip decompression and the PNG encoder from the start.

## Responsiveness of large views

Frame gaps on the page: the time between `requestAnimationFrame` callbacks, in ms. A full 60 Hz frame is
16.7 ms.

| View and action | Chromium max / p95 | Firefox max / p95 | WebKit max / p95 |
|---|---|---|---|
| Code listing, 560,218 rows, top to bottom in 40 jumps | 17 / 17 | 17 / 17 | 17 / 16 |
| Library tree, 7,816 rows open, top to bottom | 17 / 17 | 17 / 17 | 16 / 16 |
| Largest level (7,221 triangles, 189 materials), orbit for 1.2 s | 382 / 17 | 17 / 17 | 21 / 16 |
| The page during Measure coverage (7 s of decoding in the worker) | 17 / 17 | 17 / 17 | 17 / 17 |

- The trees and the code listing are virtualized: the DOM holds about 50 rows at any time.
- Opening the Textures category (7,816 rows) takes 30 ms in Chromium and WebKit, and 46 ms in Firefox.
- In Chromium, the level's first orbit frame takes 300 to 400 ms. This is SwiftShader, which compiles the
  shader programs in software. Firefox and WebKit, on GPU drivers, show no long frame.
- Height limits: Firefox drops the height of an element taller than about 17.9 million px (the element
  becomes as short as its container). Chromium and WebKit cap the height at about 33.5 million px. The code
  listing uses 20 px rows. The longest listing is the debug ROM's game code: 578,578 rows, 11.6 million px.
  A listing with 55% more rows would not scroll to its end in Firefox.

## Accessibility

axe-core is not in `node_modules` or in the Playwright cache, and the project adds no dependencies. Thus the
tour runs its own lint on every view, in every browser and theme. The lint checks:

- buttons, form controls and canvases without an accessible name;
- `tabindex` values above 0, and clickable elements without a `tabindex`;
- duplicate ids, `role=tablist` without tabs, `<html lang>` and `<title>`;
- text contrast against the first opaque background (WCAG AA: 4.5:1, or 3:1 for large text);
- the `?` dialog opens, and Esc closes it.

After the fixes, the lint has no findings in any browser or theme. Before the fixes, it found these problems:
- the code view's symbol search, address field and region list had no labels;
- the text view's filter had no label;
- the model view's slot texture lists had no labels;
- the animation views' canvases had no labels;
- two `role=tablist` groups had no tabs (the sidebar switch and the animation table switch);
- Esc did not close the `?` overlay when Esc came right after `?`.

The contrast check found no text below AA in either theme, on any view of the tour. It does not check text
drawn on canvases or text in hover states.

Manual checklist (by reading the code and using the keyboard in the test browsers):

| Check | State |
|---|---|
| Each toolbar action is a `<button>`, with its key in the title and `aria-keyshortcuts` (`keyProps`) | yes |
| Visible focus ring in both themes (`:focus-visible` in `styles.css`) | yes |
| The drop zone works with Enter and Space | yes |
| The `?` overlay is a modal dialog with a focus trap, and Esc closes it | yes (fixed: see below) |
| Trees: `role=tree`, `treeitem`, `aria-expanded`, `aria-level`, `aria-activedescendant`, arrow keys | yes (level and active row added) |
| 3D and 2D canvases are focusable and have an `aria-label` | yes (the animation views were added) |
| Busy text, load errors and scan progress are announced | yes (`role=status` and `role=alert` added) |
| Lists of selectable rows are one tab stop each (a roving tabindex, `src/ui/rows.ts`): the selected row, else the first, takes the focus; Up, Down, Home and End move it; Enter or Space selects | yes (added): `datakit` tables, the sound bank, instrument, sequence track and sound lists, the level data layer tables, the voice cue list, the MP3 table list, the cutscene track labels and the animation table's clip list. In the sound list and the voice cues a move only focuses, because the row's action opens another asset or plays the clip; Enter does it. Elsewhere the selection follows the focus. Unit test: `test/qa.test.ts`. |
| Sortable `datakit` column headers | yes (added): a tab stop each, Enter or Space sorts, `aria-sort` |
| Script jump targets | yes (added): links (`<a>`), so Tab reaches them and Enter follows them |
| Texture animation frames | yes (added): buttons with `aria-pressed` |
| Cutscene lane blocks and marks, plot points, the code view's symbol header rows | **no**: mouse only. See "Known issues". |
| Text alternative for game text drawn with the ROM font | the same text is shown as text next to the picture; the picture is `aria-hidden` |
| `prefers-reduced-motion` | only one short colour transition exists (0.15 s); nothing moves by itself, except playback that the user starts |

## Fixes made in this pass

| Area | Problem | Fix |
|---|---|---|
| ROM storage | The page received a 64 MB copy of the ROM to save it, and it read the dropped file itself (another 64 MB) | The worker reads the File and the OPFS copy, and saves the ROM with `createSyncAccessHandle` (with `createWritable` as the fallback). Safari before 26 has no `createWritable`; every current browser has the sync handle in workers. |
| Export all | Without `showSaveFilePicker` (Firefox, Safari), the whole zip was in memory, and the button said "Choose file and export" | The zip streams into an OPFS scratch file, which then downloads. Each export has its own scratch file (`export.<id>.part`), so two tabs do not share one. The file is deleted 10 minutes after its download; what a closed tab left is deleted at the next start when it is an hour old, and Forget ROM deletes every one. The button says "Export" when there is no picker. |
| Bundle | fflate was in the entry chunk | It loads with the first zip. |
| Start-up | The 507 game code pages unpacked at start-up | They unpack on first use. |
| Safari | A trackpad pinch arrives as `gesture*` events, not as ctrl+wheel, so it zoomed the page, not the view | `src/ui/safaripinch.ts` turns the gesture into the ctrl+wheel event that the viewports read, at the same target. Away from a viewport, Safari zooms the page as before. Unit test: `test/qa.test.ts`. |
| Keys | `useKeyScope` registered its scope after the paint, so Esc right after `?` went to the app's scope | Key scopes register in a layout effect. |
| WebGL | The animation views did not release their context when they closed | `forceContextLoss()` after `dispose()`, as in `ModelViewer`. |
| Keyboard | The coverage meter was a clickable `div`; the selectable rows of the tables and lists were mouse only | The meter is a `button`. Each list of selectable rows is one tab stop, with Up and Down, Enter and Space (`src/ui/rows.ts`). Sort headers, script jump targets and texture frames work from the keyboard. |
| Screen readers | Controls had no names (see "Accessibility"); busy and error text was not announced; the tree did not expose the focused row | Labels added; `role=status` and `role=alert`; `aria-level` and `aria-activedescendant` on the tree. |
| Diagnostics | No numbers for the start-up or the worker memory | `Explorer.timings`, `LoadedRom.timings`, `Explorer.stats()` and a `stats()` worker call. The first 3D frame sets `data-rendered` on the canvas. `globalThis.conker` holds the client for the devtools console. |

## Known issues

- **Mouse only.** The cutscene lane blocks and marks, the points of the plots and the code view's symbol
  header rows do not take the keyboard focus. Other controls give the same result from the keyboard: the
  cutscene track labels and the time slider, the tables under the plots, and the code view's symbol search.
- **Firefox height limit.** The code listing has 35% headroom below Firefox's limit of 17.9 million px (see
  "Responsiveness"). A view that shows more rows must page or scale its scroll range.
- **Chromium software GL.** The 3D numbers for Chromium come from SwiftShader. Measure them again on a real
  GPU.
- **Synth memory.** The game synth's worker holds its own 22 MB copy of the audio data. To share the ROM
  buffer, the page needs `SharedArrayBuffer`, and thus COOP and COEP headers from the host. GitHub Pages
  cannot send them.
- **Private windows.** A browser can give a private window no OPFS. Then the ROM is not kept, and Export all
  collects the zip in memory.
- **The Export all scratch files** stay in OPFS for 10 minutes after their download. When the tab closes
  before that, the file stays until the next start of the explorer (when it is an hour old) or until Forget
  ROM. An export that another tab still writes is locked, so the sweep at the start leaves it alone (checked
  in the three browsers: `removeEntry` on a file with an open `createWritable` fails with
  `NoModificationAllowedError`, and the writer then closes its file normally).
- **No axe-core.** The accessibility checks are the tour's own lint and the manual checklist. They are not a
  full WCAG audit.

## Still to check by hand before the release

- Safari on a Mac: a trackpad pinch on the 2D and 3D views (the gesture shim has only a unit test), the sound
  output, fly mode with pointer lock, and Export all (the OPFS scratch file and the download).
- Chrome: Export all through the save dialog (`showSaveFilePicker`). A headless test cannot answer the
  dialog, so the tour removes the picker and tests the fallback.
- A real GPU in Chrome. The test uses software GL, so its 3D frame times are not those of a user.
