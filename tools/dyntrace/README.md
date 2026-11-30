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
tools/dyntrace/dyntrace.sh --hits --input mpfight --frames 6000 M3b7   # a deathmatch with 7 bots
```

`--append FILE.c` adds more trace code after `runtime.c`; probes can call its `s32 dyn_NAME(` functions.
`--build-only` stops when the test ROM is built and runs no scenario. `tools/fidelity` uses both.

A scenario is `attract` (the normal boot), `L<n>` (start in level n, see `enum LevelId` in
`conker/include/conker/game.h`) or `M<row>` (a multiplayer match, below). `--help` lists the options. One run
of 3000 frames takes about 15 seconds, and the build takes about 10 seconds.

## Input scripts

`--input` takes a list, separated by commas, of button items and named scripts:

- `FIRST-LAST:BUTTON` holds a button (A B Z START R L CU CD CL CR) or a stick direction (UP DOWN LEFT
  RIGHT) from frame FIRST to frame LAST. `FIRST-LAST:BUTTON*N/P` presses it N times, one press every P frames.
- `NAME` is a script of `inputs.tsv`. It starts at frame 1300, the first frame where the player can move
  after the warp. `NAME@F` starts it at frame F.

Two holds of one button must not overlap; two that touch (one ends where the next starts) become one hold.
`tools/dyntrace/inputs.py --list` lists the scripts: `walk` (the pilot's walk), `stand`, `jump`, `hover`,
`runjump`, `run`, `crouch`, `crouchwalk`, `attack`, `runattack`, `jumpattack`, `crouchattack`, `fire`,
`firehold`, `aimfire`, `reload`, `strafe`, `look`, `camera`, `swim`, `dive`, `combat` and `mpfight`. A script
is named after the buttons, not after what the game does with them: B is the context action, Z fires a
weapon, R holds the aim and A reloads (`actoractions.c`). Chain scripts to try several moves in one run:

```sh
tools/dyntrace/dyntrace.sh --actions --input stand@1300,jump@1900,hover@2300,attack@2800 --frames 3300 L4
```

The keyboard stick is always pushed all the way, so the player runs and never walks slowly.

## Multiplayer matches

`M<row>` starts a multiplayer match on the front end's first menu frame, the way the menu does: row `<row>`
(0-12) of the mode table `gModeEntries` (`frontend.c`; the map is its second field) with 3 computer players.
`M<row>b<n>` asks for n of them (1-15). The human player is controller 1, so `--input` drives it. The warp
(`warp.c`, and `dyn_mpWarpSetup`, which `levelpatch.py` adds to `frontend.c`) sets what the mode, join,
CPU-player and team pages set (the mode row, its saved settings, `gRoster`, the teams, `D_800E0B8C`), then fades
to `save_setupMatch`. It keeps the menu's limits, so the number of computer players can differ from n:

- A free-for-all row (`teamSetup` < 0) gets at most `gPlayerCountLimits` - 1 computer players: 9, or 7 for
  rows 1, 11 and 12. Player 1 gets the character of the join page, the bots the row's default.
- A team row (0, 2, 8, 9, 10) is filled as the team page fills it. The team size comes from n + 1 players,
  within the setup's `minSlots` and `maxSlots`. Team 1 is capped by `team1Max` (2 in rows 2 and 8). Player 1
  is on team 0. For example, `M8b7` makes 5 computer players (4 on team 0 with player 1, 2 on team 1).

The column `match_bots` of `scenarios.tsv` gives the number that the warp made. The match starts at about frame
1020. The rows with an intro cue (0, 1, 2, 8, 9 and 10: the team rows and the tank row) skip the mode intro that
the menu plays first (`save_playModeIntro`). That intro also sets `D_8008FD80`, which the results screen reads,
so the results screen of these matches differs from the menu's. A level scenario `L<n>` of a multiplayer map
does not start a match: the game goes back to the front end.

## Hit census and action probes

```sh
tools/dyntrace/dyntrace.sh --hits --actions --input combat --frames 4600 L20 M3b7
```

`--hits` probes the hit entry points (`hits.tsv`): `actor_applyHit` (the attack index, the `gHitReactionProcs`
handler and reaction, the attacker, the victim, their tables and owner, the anim and `ActorCtl` state of the
actor the hit comes from), `actor_resolveHit`, its rule-0xD handler call, `actor_hitScripted` (the flags, the
victim, the source) and `actor_runHitHandler` (the `gActorHitHandlers` index). `--actions` probes
(`actions.tsv`) the anims that the players start (with the `gAnimStateProcs` entry and the previous anim), the
changes of a player's `rt_context_b`, `weapon_status`, `Actor.type` and `character_type`, the timed events
(`gTimedEventProcs`), the anim commands, the script ops (`gObjScriptHandlers`), `effect_spawnFootprint` and the
13 texture pickers of `gKindSplatTexturePickers`. Most tables also give the caller of the probed function (`dyn_caller()`), so
a reader sees every call path: `hits_apply`, `hits_resolve`, `hits_scripted`, `hits_handler`, `anims`,
`animcmds`, `footprints` and `pickers`. `hits_source`, `hits_rule`, `states`, `events` (the timed events) and
`scriptops` have no caller column: their probe runs inside one dispatcher (or once per frame), so the caller
says nothing.

These probes count distinct events: `dyn_logu` keeps one entry per distinct (level, tag, values) with the
number of calls and the first and last frame, and logs only the first call in the event ring. A probe that
runs every frame therefore does not fill the ring. `tally.py` writes `OUT/tally/`: `distinct.tsv` (all
entries), and one decoded table per tag (`hits_apply.tsv`, `hits_source.tsv`, `hits_resolve.tsv`,
`hits_rule.tsv`, `hits_scripted.tsv`, `hits_handler.tsv`, `anims.tsv`, `states.tsv`, `events.tsv`,
`animcmds.tsv`, `scriptops.tsv`, `footprints.tsv`, `pickers.tsv`). A decoded row names the actors
(`Actor.type/character_type` and the enum names of `include/structs.h`), the table entries (with the function
name from the tree) and the caller, and gives the number of calls, the first frame and the `--input` buttons
held at that frame. Your own probe files can use the same helpers: a tag written `uNNN` calls `dyn_logu`, and
`dyn_caller()`, `dyn_actorKey(actor)`, `dyn_ctx(actor)` and the others of `runtime.c` can be expressions.

## Part-set gallery

```sh
tools/dyntrace/dyntrace.sh --gallery 1-25 --frames 2600 L4
```

From frame 1400 (`--gallery-start`), the runtime puts each part set (`gPartSets`, 1-based ids, the same as
`collision_createPartSet` takes) on the player, points the camera at the player from three sides (the facing
angle plus 0, 90 and 180 degrees), takes a screenshot at each, and takes the set off again. A first round
without a set gives the pictures to compare with. One set takes 45 frames. `OUT/tally/gallery.tsv` lists the
sets and their pictures (`OUT/tally/gallery/`). The player's idle sequences are held off during the gallery.
`--gallery`, `--hits`, `--actions` and `--probes` hook no `--funcs` functions unless you give `--funcs` (see
"The size of the game code").
A set that hangs the game stops its run; rarely, one hangs only after others: give it a run of its own.

## Rerun a probe

```sh
tools/dyntrace/dyntrace.sh --probes tools/dyntrace/probes.tsv --input walk --frames 4600 L4
```

With `--probes`, the run hooks no candidate functions unless `--funcs` is given (the game code has no room for
both), so `report.tsv` is empty and the results are in `events.tsv`.

A probe file has one probe per line. The fields are separated by tabs:

```
function    where    tag    expressions
```

- `where` is `entry` (the start of the function), `before:TEXT` or `after:TEXT`. TEXT is in the first
  line of the function's body that contains it.
- `tag` is a number from 0 to 255. It marks the probe's rows in the output.
- `expressions` are up to 4 C expressions, separated by `;`. They can use the function's parameters,
  globals, and `dyn_peek8(p, off)` and `dyn_peek32(p, off)` for pointers that can be bad.
- A tag of `-` inserts the expression as a plain statement. At the `entry`, the expression is the
  initializer of a new variable. The census, focus, gallery, hit and action modes use such rows. A tag
  written `uNNN` counts distinct events (see "Hit census and action probes").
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

`--census`, `--focus`, `--gallery`, `--hits`, `--actions` and `--probes` hook no candidate functions unless
`--funcs` is given: with all 174 entry hooks as well, the game code is larger than the 0x1FC000 bytes that the
page-fault handler pages in, and the link fails. `--census` adds one hook to `actor_updateAll` (`census.tsv`). It runs after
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
     a game in the requested level, the same way the menu starts a saved game, or a multiplayer match
     (`dyn_mpWarpSetup`, appended to `frontend.c`).
   - It switches off the seven anti-tamper checks (see below).
   - It appends `runtime.c` and `warp.c` to the last C file and `runtime.s` to the last asm file of the
     game segment.

   `levelpatch.py` makes the warp and anti-tamper edits. `instrument.py` calls it, and so do the level
   scenarios of the shift test (`tools/shifttest/shift_test.sh --levels`).
3. The ROM is built with `NON_MATCHING=1`, because the added code moves the game code.
4. `m64run.py` runs the ROM in mupen64plus. It writes the level number into the RAM, sends the button
   presses and, at the end, copies the RAM to a file.
5. `report.py` reads the trace from the RAM copy; `census.py` and `tally.py` read their tables from it.

The trace buffer is in the upper 4 MB of RAM (0x80400000). The game uses only the lower 4 MB, and the
emulator has 8 MB. `runtime.c` describes the layout.

## Things to know

- The mupen64plus 2.6.0 release core has no debugger: breakpoints and memory-read calls return
  "unsupported". Only the RAM pointer works. This is why the trace code is built into the ROM.
- **The size of the game code.** The page-fault handler pages in only 0x1FC000 bytes of game code, and the
  original leaves about 7.9 KB of room. The trace code, the probes and the entry hooks must fit in it, so
  `runtime.c` compiles only the parts of the modes that the run uses (`instrument.py --define`), and the hit and
  action probes call one helper each. Hooking all 174 candidates together with a mode or with `--probes` does
  not fit; a probe file gets the distinct-event code only if it uses a `uNNN` tag or one of its helpers.
- **No tables in the trace code.** The trace code is appended to `mp3frame.c`, whose `.rodata`
  `tools/rodata_extern.py` points at equal bytes in the ROM. A float literal works only if the ROM's rodata has
  the same bytes; if not, the reference points at address 0 and the build writes `mp3frame.c.o.notes`. A
  `switch` jump table or a constant array reads the wrong bytes (a `switch` hung the game). Initialized statics
  are not allowed either. Write `if` chains and arithmetic, and use only floats that are in the ROM. The trace
  code's zero-initialized statics move `game_data_BSS_END`; that is harmless.
- **Idle anims depend on the build.** The idle-sequence rows of `--actions` (the anims of `anim_updateIdle` while
  the player stands) change between builds of different sizes, for example with other probes. Compare such rows
  only between runs of one build.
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
| `census.tsv`, `focus.tsv`, `gallery.tsv` | the hooks of `--census`, `--focus` and `--gallery` (statement rows: tag `-`) |
| `hits.tsv`, `actions.tsv` | the probes of `--hits` and `--actions` |
| `inputs.tsv`, `inputs.py` | the input scripts of `--input`, and their expansion into button items |
| `tally.py` | writes `OUT/tally/` from the distinct events and the gallery screenshots |
| `census.py` | writes `OUT/census/` from the census and focus runs |
| `animtables.py` | the models and anim entries of each anim-state proc, from the ROM's anim tables |
| `candidates.txt` | the default `--funcs` set: the 174 functions that static review left unnamed on 2026-11-28 (some are named since) |
| `probes.tsv` | the probes of the pilot |
| `names-rt/` | the probe, funcs and `--append` files of the runtime-evidence commands of PR #84, each with its `# run:` command |
| `names-rt2/` | the same for the second runtime round (PR #85) |
| `Containerfile` | the emulator image |
