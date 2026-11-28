# dyntrace: see what code runs

Static reading does not always show what a function does. dyntrace builds a test ROM with trace code in
it, boots it in an emulator and records which functions run, how often, and from where. A probe can
also log values (for example a field of an object) every time a function runs.

It never changes your working tree, and it never writes the ROM, RAM dumps or screenshots to the
repository. All of them contain game data. They stay in the output directory (`build/dyntrace` by default,
which git ignores).

## What it needs

- Your US ROM at `baserom.us.z64` and the submodules (README.md, Building).
- Podman or Docker. The script uses the toolchain image (`conker`, or set `TOOLCHAIN_IMAGE`) and builds
  the emulator image `conker-emu-dyntrace` from `Containerfile` (mupen64plus 2.6.0 and python3).
  If the build fails because `/opt/ido` is missing, your toolchain image is old: add `--rebuild`.
- python3 on the host: `report.py` reads the results there.

## How to run it

```sh
tools/dyntrace/dyntrace.sh attract L4 L28              # the intro, then two levels
tools/dyntrace/dyntrace.sh --input walk L0             # walk around in level 0
tools/dyntrace/dyntrace.sh --funcs my.txt --probes my.tsv --input walk L4
tools/dyntrace/dyntrace.sh --stub func_X --raw 3000 L4 L4+stub   # ablation
```

A scenario is `attract` (the normal boot) or `L<n>` (start in level n, see `enum LevelId` in
`conker/include/conker/game.h`). `--help` lists the options. One run of 3000 frames takes about
15 seconds, and the build takes about 10 seconds.

## Rerun a probe

```sh
tools/dyntrace/dyntrace.sh --probes tools/dyntrace/probes.tsv --input walk L4
```

A probe file has one probe per line. The fields are separated by tabs:

```
function    where    tag    expressions
```

- `where` is `entry` (the start of the function), `before:TEXT` or `after:TEXT`. TEXT is in the first
  line of the function's body that contains it.
- `tag` is a number from 0 to 255. It marks the probe's rows in the output.
- `expressions` are up to 4 C expressions, separated by `;`. They can use the function's parameters,
  globals, and `dyn_peek8(p, off)` and `dyn_peek32(p, off)` for pointers that can be bad.
- A tag of `-` inserts the expression as a plain statement (`before:` or `after:` only). The census and
  focus modes use such rows.
- Lines that start with `#` are comments. In `probes.tsv`, the `# run:` comment above each probe
  gives the exact command of each pilot observation.

The values go to `OUT/events.tsv`, one row per call, with the probe's tag in the `tag` column. Each
row also has the game tick, the frame and the level. `--shot-on-tag T` saves screenshots just after
the first events of tag T.

## Census and focus: which actor is which

```sh
tools/dyntrace/dyntrace.sh --census --input walk --frames 4600 L4 L4s1 L4s2
tools/dyntrace/dyntrace.sh --focus 0x5A,0x58 --frames 3000 L4
```

`--census` (and `--focus`) hook no candidate functions unless `--funcs` is given: with all 174 entry
hooks as well, the game code is larger than the 0x1FC000 bytes that the page-fault handler pages in, and
the link fails. `--census` adds one hook to `actor_updateAll` (`census.tsv`). It runs after
`collision_trySpawnRecords` and the parity flip, before the actor loop. Once per frame, `dyn_frame`
(`runtime.c`) looks at the 26 actor slots. It keeps a table of each distinct (level, `Actor.type`,
`character_type`) that it sees, and it logs a tag 252 event when the type or the character_type of a slot
changes. After the runs, `census.py` writes `OUT/census/`:

- `seen.tsv`: per run, the table, with the number of frames, the first and last frame, and the unique_id,
  slot, drawtype and position of the first sighting. A frame counts once, however many slots hold the same
  (level, type, character_type). Census outputs made before this change (the first version of the census
  in PR #65) count actor-frames in the `frames` column instead: a frame with three such actors counts 3,
- `transitions.tsv`: the slot changes. The probe tag 252 keeps at most 3000 events per run; when it reaches
  the cap, the file and `census.py` say so,
- `live.tsv`: the live actors at the end of the run,
- `spawns.tsv`: the spawn records of the level (model id, `Actor.type` at the spawn, unique_id, position).
  Most of them are marked removed until a script spawns them,
- `spawnpoints.tsv`: the number of spawn points of the level, so you know which `L<n>s<m>` exist.

`--focus LIST` also adds the hooks of `focus.tsv`. From frame 1400 (`--focus-start`), for each
character_type of the list, the runtime looks for the first actor of that type. If there is none, it puts
back the first spawn record of that type (also a removed one) and moves the player there. Then it points
the camera at the actor from four sides. At each side it takes one screenshot with the actor and one
without it (`actor_drawPass` leaves it out). `OUT/census/focus.tsv` lists the events and the files.
`OUT/census/focus/*_diff.png` marks in red the pixels that change when the actor is left out. Thus a
reviewer can see which thing on the screen the type is. An actor that a spawn record shows stands there
without its script, so its pose can be odd. A type that no record spawns must be live when the focus
starts: set `--focus-start` to a frame where the census saw it. Or add `--focus-borrow`: then a removed
spawn record of `Actor.type` 2 gets the type as its model id (and no part set), so the model shows with
the common update. Some models hang the game this way (the run stalls), so give such a run one type.
`--focus-wait N` (default 200) is the number of frames that the runtime waits for an actor of a type. Then
it logs "not found" and goes to the next type. The focus types are 0 to 0xFF, and `--focus-start` and
`--focus-wait` are below 65536 (the mailbox words have 16 bits).

A rerun gives the same focus events (`focus.tsv`: the frames, slots, spawn records and `Actor.type`), but the
screenshots and the diff percentages can differ a little between runs and hosts. So evidence should cite the
events, and use the screenshots to show what the type looks like.

```sh
tools/dyntrace/animtables.py --entries build/animentries.tsv > build/animstates.tsv
tools/dyntrace/animtables.py --rom /path/to/your.z64 > build/animstates.tsv   # another copy of the US ROM
```

`animtables.py` needs no run. It reads the anim table of each model from your ROM (the same data that
`model_loadAnimTable` loads) and lists, for each `gAnimStateProcs` index, the models and anim entries that
use it and the anim that its proc starts. `--entries FILE` also writes every anim entry (model, entry,
anim asset, state, proc). Inside the repository, put the file under `build/`. The output holds only numbers.

## What it writes (in the output directory)

- `report.tsv`: one row per hooked function. It gives the scenarios where the function ran, the hits,
  the first game tick and the levels. It also gives the callers (function+offset of the call) and up to
  8 distinct first arguments. The last column is the `character_type` of an actor. When the first
  argument is an `Actor *`, it is that actor. In other cases it is `gCurrentActor`, marked c.
- `events.tsv`: the values that the probes logged, with the game tick and the level.
- `scenarios.tsv`: the level and the game tick at the end of each run.
- `runs/<scenario>/`: the RAM dumps, screenshots and the emulator log.

## How it works

1. `dyntrace.sh` copies the tracked files to `OUT/base` and extracts your ROM there.
2. `instrument.py` edits a copy of that tree (`OUT/tree`):
   - It adds `int dyn_t_ = dyn_hit(ID, ARG, FLAGS);` as the first declaration of each hooked function.
   - It adds the probes (`dyn_log`) and the stub switches.
   - It points entry 3 of `gFrontEndStateHandlers` at `dyn_menuPagesHook` (`warp.c`). This hook starts
     a game in the requested level, the same way the menu starts a saved game.
   - It switches off the seven anti-tamper checks (see below).
   - It appends `runtime.c` and `warp.c` to the last C file and `runtime.s` to the last asm file of the
     game segment.

   `levelpatch.py` makes the warp and anti-tamper edits. `instrument.py` calls it, and so do the level
   scenarios of the shift test (`tools/shifttest/shift_test.sh --levels`).
3. The ROM is built with `NON_MATCHING=1`, because the added code moves the game code.
4. `m64run.py` runs the ROM in mupen64plus. It writes the level number into the RAM, sends the button
   presses and, at the end, copies the RAM to a file.
5. `report.py` reads the trace from the RAM copy.

The trace buffer is in the upper 4 MB of RAM (0x80400000). The game uses only the lower 4 MB, and the
emulator has 8 MB. `runtime.c` describes the layout.

## Things to know

- The mupen64plus 2.6.0 release core has no debugger: breakpoints and memory-read calls return
  "unsupported". Only the RAM pointer works. This is why the trace code is built into the ROM.
- **Anti-tamper checks.** Seven places in the game add up a range of code (or read the ROM). When the
  sum is wrong, they damage the game. Two examples are `save_checkCodeTamper` and the check in `effect_spawnAttachedBursts`. When code moves,
  the `jal` targets in that range change, so the sums are wrong. Then the game crashes on the first frame
  of a level. The attract mode does not run these checks. The shift test's level runs (`--levels`)
  switch them off, the same as dyntrace.
  `levelpatch.py` switches them off in the copy. The level scenarios of the shift test use the same edit.
- The warp waits for the front end, so a level starts at about frame 1000. Before frame 1300 the
  player cannot move.
- A first argument that is a float is not recorded (0).
- With `--stub F`, F's body gets a new name and a wrapper keeps the name F. The entry hook is in the
  wrapper, so the hits and the callers of F stay correct in the `+stub` runs.
- The script exits with 1 when a run fails or stalls. The traces of the other runs are still in the
  report.
- An emulator run that renders no frame for 30 seconds is stopped. Its log says `STALLED`.

## Files

| File | What it does |
| --- | --- |
| `dyntrace.sh` | the driver: copy, edit, build, run, report |
| `instrument.py` | the edits to the copy of the tree |
| `levelpatch.py` | the warp and anti-tamper edits only (instrument.py and the shift test use it) |
| `runtime.c`, `runtime.s` | the trace code that goes into the test ROM |
| `warp.c` | the warp hook that goes into the test ROM |
| `m64run.py` | a small mupen64plus front end (Python ctypes) |
| `report.py` | reads the trace from the RAM dumps |
| `compare.py` | compares raw frames numerically (for ablation) |
| `census.tsv`, `focus.tsv` | the hooks of `--census` and `--focus` (statement rows: tag `-`) |
| `census.py` | writes `OUT/census/` from the census and focus runs |
| `animtables.py` | the models and anim entries of each anim-state proc, from the ROM's anim tables |
| `candidates.txt` | the functions that static review left unnamed |
| `probes.tsv` | the probes of the pilot |
| `Containerfile` | the emulator image |
