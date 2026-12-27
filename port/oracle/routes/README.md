# Normal-boot routes

Keep each version 1 recipe in `<id>.json`. The ID uses lowercase letters, digits and single hyphens between words. A
recipe contains metadata, authored inputs and the observations that identify its entry and end. Commit a gameplay recipe
after measuring the route on the original.

The example below is a synthetic scheduler test. Its end condition has no gameplay significance.

```json
{
  "version": 1,
  "id": "test-menu",
  "rom_sha1": "4cbadd3c4e0729dec46af64ad018050eada4f47a",
  "start": {
    "kind": "blank",
    "seed_sha256": "d0ff1b294b5288d1ae1421eadf5b2d38a8752b76d472ff30bed9028e25b1c5b8",
    "producing_route": null
  },
  "port_mask": 1,
  "frames": 12,
  "input": {
    "kind": "authored",
    "timebase": "rendered-callback",
    "holds": ["2-5:START", "7-9:A"],
    "sha256": "88eefd977373f8836d3761f0f0dda92a62b92a8f68982d83d9da4afaf0161afd"
  },
  "entry": {"description": "Synthetic cold boot"},
  "end": {"description": "Synthetic callback 12"}
}
```

- A blank seed contains 2,048 bytes of `FF`. An earned start uses `kind: "earned"`, the producing route's ID and the
  SHA-256 of its checked raw EEPROM. The current recorder supports blank starts.
- Bit 0 of `port_mask` means physical port 1. Bits 1 through 3 are ports 2 through 4. The callback recorder currently
  drives port 1 with the other ports disconnected.
- `frames` is the rendered callback at which the run stops. The recorder presses the button at the first callback of
  each hold and releases it at the last. Both callbacks must precede the stop. Use the expanded, sorted holds from
  `tools/dyntrace/inputs.py`. Hash their comma-separated ASCII text with SHA-256, without a final newline. An empty list
  hashes the empty string.
- Give `entry` and `end` a description. Store measured callback bounds, logic frame ordinals and game field observations
  as additional JSON fields inside those objects.
- The recipe digest covers the entire JSON object. It uses SHA-256 over Python's ASCII JSON with sorted keys, escaped
  non-ASCII characters and separators `,` and `:`, with no trailing newline.

Record from the repository root using a fresh trial directory. The first recipe uses this command:

```sh
port/oracle/record.sh normal --route port/oracle/routes/us-hungover-birdy.json --out build/try-1
python3 -B port/oracle/route.py verify port/oracle/routes/us-hungover-birdy.json build/try-1/normal.orc
```

To use an existing reference build, pass `--reference-build DIR` to the same command. DIR contains `build/`, `gen/` and
an original `attract.orc` or `normal.orc`. The recorder checks the binaries, stamp and state metadata against that ORC
before reserving a fresh output directory. For the older attract archive it also resolves the state table from the
compiled object and ELF. To replay, add `--replay path/to/normal.orc`, keep the original manifest next to it and select
a new output directory.

The normal recorder checks the retail ROM SHA-1, starts a new process with its own EEPROM, then drives the controller
through the front end. The recorder's mode word enables tracing. Only level diagnostics write the warp mailbox.

As the runner drains the ring it counts the bytes and hashes them with SHA-256. It records that digest and the hashes of
the selected `stamp.json` and `gen.json` in `run.json`. Packing checks those three files and both binary load identities
before publishing a normal ORC. ORC header word 47 identifies captures that passed these checks. Each route needs at
least one STATE and one PADS record.

`normal.manifest.json` binds the recipe and the complete `normal.orc`. It includes the full ORC SHA-256, the build
commit and tree difference CRC, and the CRCs for the patched ROM, trace code, state list and loaded binary state table.
`captured_pads` gives the number of actual polls and their SHA-256. Hash all five little-endian words of every PADS
record, in order, including the four controller error bytes. Each replay reads the original ORC and its adjacent
manifest. Archive the checked reference files read-only. Give each trial its own writable save and scratch directory. Keep
ROMs, game data, recordings, captured tracks, save images, pictures, audio and logs in ignored build storage.

## US chapter selection

The US Chapters menu has 62 entries across nine chapters. The unlock sweep starts each entry from blank EEPROM.
Controller 1 enters the unlock cheat on the Cheats keyboard, leaves the keyboard, opens Chapters and selects one row.
Keep these saves apart from story saves. For a menu entry, record its zero-based category and row along with the
manifest task, level and spawn. Multiple entries can load the same level and spawn.

The catalog command reads the English chapter names and row titles from the supplied US ROM. It joins each row of the
chapter resource table to the task manifest that the game uses. Install the viewer dependencies using its README, then
run these commands from the repository root.

```sh
mkdir -p build/chapter-select
node port/oracle/chapter_select.mts baserom.us.z64 > build/chapter-select/us-menu.json
node port/oracle/chapter_select.mts baserom.us.z64 --inputs 8 3
node port/oracle/chapter_select.mts baserom.us.z64 --probe 3 0 \
    > build/chapter-select/us-chapter-select-3-0-probe.json
```

`--inputs` prints the menu identity, the select callback and the exact controller holds through selection. `--probe`
also adds a short forward movement and a stopping callback. Record the generated recipe to observe what that entry
actually does. A route for a full comparison needs a measured gameplay action or cutscene milestone. A generated probe
has only descriptions until those observations are written into its recipe.

```sh
reference_build=build/oracle
route_file=build/chapter-select/us-chapter-select-3-0-probe.json
trial_parent=$(mktemp -d "$PWD/build/chapter-select/entry-3-0.XXXXXXXX")
run_dir="$trial_parent/normal"
EMU_IMAGE=localhost/conker-emu-output:signed-div \
ORARUN_ARGS=--low-level port/oracle/record.sh normal --route "$route_file" \
    --reference-build "$reference_build" --repeat 2 --out "$run_dir"
```

For a direct check of the selected item in the example above, add `--dump 1791:/out/menu.ram` to `ORARUN_ARGS`. Three
callbacks after the select tap, the US game has front-end state 7. The bytes at offsets `0x8FF00` and `0x8FF04` in the
big-endian RAM dump contain category 3 and row 0. The word at `0xE9D00` has bit `0x8000` set.

`build/oracle` is a US reference build that `port/oracle/record.sh attract` made. The emulator image is built as in
[the capture of picture and sound](../README.md#capture-us-attract-picture-and-sound). Each original trial starts in a
fresh emulator with its own blank 2,048-byte save. Use a new output directory for each recipe. The full comparison uses
the reference clock. It checks logic, controller reads, video, queued and played audio, and the final save on the native
builds.

Three example recipes have measured original witnesses. `us-chapter-select-heist-ending` starts the ending cutscene at
task 199, level 64, spawn 0. `us-chapter-select-locked-control` omits the tap that submits the cheat. The same later
selection then starts training on level 41. `us-chapter-select-windy-mrs-bee` enters Windy from its first row and
records player movement after control starts.

### Reproduce the measured 62-entry sweep

In a checkout with the US ROM and the viewer dependencies installed, use `--status` to show the measured status beside
each ROM title. `--recipe CATEGORY ROW` prints the recorded route. `--materialize DIR` writes the 62 routes using their
original recipe IDs. The two named examples keep their frozen recipes. The locked control is a separate tracked recipe.
The generator accepts an identical existing recipe and stops if the same filename contains different content.

```sh
node port/oracle/chapter_select.mts baserom.us.z64 --status
node port/oracle/chapter_select.mts baserom.us.z64 --materialize port/oracle/routes
```

Use a separate checkout for the materialized files. The US catalog identifies the selected row by its category, row and
manifest task, even if another entry starts in the same level. At selection the recording observes the transition out of
the menu and the physical A poll. The loaded runtime task and respawn checkpoint come from the original game and can
differ from the menu manifest. It's War row 12 starts at level 4, spawn 0, and immediately installs a respawn checkpoint
on level 19, spawn 2.

To reproduce the recorded original for one entry, give the normal recorder its own output directory. It starts a new
emulator process and resets its EEPROM for each repetition. The final command checks the measured recipe fingerprint,
both original ORCs and the actual controller polls against the checked-in original fingerprints.

```sh
route_file=port/oracle/routes/us-chapter-select-3-0.json
reference_build=build/oracle
mkdir -p build/chapter-select
trial_parent=$(mktemp -d "$PWD/build/chapter-select/3-0.XXXXXXXX")
run_dir="$trial_parent/normal"
EMU_IMAGE=localhost/conker-emu-output:signed-div ORARUN_ARGS=--low-level \
    port/oracle/record.sh normal --route "$route_file" --reference-build "$reference_build" \
    --repeat 2 --out "$run_dir"
python3 -B port/oracle/check_chapter_original.py "$route_file" \
    "$run_dir/normal.1.orc" "$run_dir/normal.2.orc"
```

The original fingerprints use one fixed reference build, the same as the attract recording, and an emulator image with
the corrected CPU core, cxd4 and serial angrylion-plus. The recording includes the build identity in its header. A
reference build of another commit gives other fingerprints, so the check of a new recording against these fingerprints
passes only with that build.

For rows with a paired movement witness, `--neutral` prints the measured control recipe. Its only input change is the
omission of the final forward hold. Give this additional recording a fresh output directory.

```sh
node port/oracle/chapter_select.mts baserom.us.z64 --neutral 3 0 \
    > build/chapter-select/us-chapter-select-3-0-neutral.json
```

The programs that compared picture, sound and final EEPROM of these short routes are not in this repository. The native
check uses both Clang builds, and the GCC results are information
([ADR 0019](../../docs/adr/0019-clang-for-replay-gates.md)). The later full comparisons of chapters use longer
recordings of play ([docs/testing.md](../../docs/testing.md)).

The original-only fingerprints in `port/oracle/chapter_select_originals.tsv` are keyed by category and row. They cover
the complete measured ORC and all physical polls. The recipe SHA uses the normal route canonicalization. The generator
reads numerical observations from `chapter_select_us.json`. Each row has the manifest destination (task, level, spawn),
menu selection (logic frame, callback, physical A poll) and loaded state (logic frame, callback, runtime task,
checkpoint level, checkpoint spawn). The remaining samples use the ordinary route schema. Raw game assets, recordings,
save images, pictures and audio belong under ignored build storage.

The short recordings establish 28 player actions and the Heist ending cutscene. The `original_status` column describes
the evidence at the short recording horizon. The `status` and `milestone` columns show the latest per-row result. A
playable entry needs a paired input that changes player state. A cutscene entry needs an identified scene and a measured
cue. Each entry needs its own full comparison.

| Status | Rows | Remaining witness work |
| --- | ---: | --- |
| `player-action` | 28 | The forward input changed position or animation relative to the paired neutral run. Use the recorded action in the full comparison. |
| `cutscene` | 1 | Heist 8/3 records three camera positions during the ending. Use that cue in the full comparison. |
| `opening-cue` | 26 | Follow the active cutscene through its exit. If control returns, record an action and its neutral control. For a cutscene-only entry, confirm its identity and transition. |
| `opening-unclassified` | 1 | Bats Tower 2/4 retains the same camera and actor state at the sampled times. Extend the recording to a visible cue or to player control. |
| `needs-action` | 6 | In 0/0, 1/5 and 1/6, deliver input after the opening releases control. In 2/1, 2/2 and 2/3, the short stick input produced no player-state difference against the neutral run. Test a later control window or a different action. |

The 26 `opening-cue` entries, grouped as `category: rows`, are `1: 1,2`, `2: 0,7,8`, `3: 1,3,5,6`, `4: 0,1`,
`5: 3,6,7,8`, `6: 0,1`, `7: 0,3,4,5,6,9,12` and `8: 1,2`. For titles and the matching menu tasks, use `--status` with
the US ROM.

Every `--probe` input schedule was also run twice on fresh blank-save original processes. The `probe_raw_sha256` column
is the hash of each identical pair of raw event streams. To reproduce it, record the `--probe CATEGORY ROW` recipe with
`--repeat 2` and hash `runs/normal.1/stream.bin` and `runs/normal.2/stream.bin`. The named ending recipe follows the
camera through callback 1,999. Its generic menu probe uses the shorter, uniform discovery schedule.

The first loaded game STATE is recorded during its rendered callback. The emulator's RAM dump reads memory at entry to a
callback. For all 62 menu probes, the first dump showing the loaded level used the STATE sample's rendered callback plus
one. Barn Boys 3/0 records its first loaded STATE at callback 1,832. The RAM dump at 1,832 still contains front-end
state 7, level 29, task 200 and checkpoint 24/0. At 1,833 it contains front-end state 0, level 12, task 58 and
checkpoint 12/0.

```sh
trial_parent=$(mktemp -d "$PWD/build/chapter-select/launch-3-0.XXXXXXXX")
EMU_IMAGE=localhost/conker-emu-output:signed-div \
ORARUN_ARGS="--low-level --dump 1832:/out/before.ram --dump 1833:/out/launch.ram" \
    port/oracle/record.sh normal --route port/oracle/routes/us-chapter-select-3-0.json \
    --reference-build "$reference_build" --out "$trial_parent/normal"
```

The dumps are under `$trial_parent/normal/runs/normal/`. Read the big-endian word at `0xBE9F0` for the loaded level and
byte `0xDD2C0` for the first player spawn. Bytes `0xBE3DF` and `0xBE3E0` contain the game's current respawn checkpoint.
The independent repeat observed the launch level and first spawn for all 62 selections.

To repeat all 62 originals, run this from the same separate checkout after materializing the recipes. On the measured
host, a short original produced roughly 3 MiB of raw events before packing.

```sh
set -e
reference_build=build/oracle
mkdir -p build/chapter-select
sweep_dir=$(mktemp -d "$PWD/build/chapter-select/sweep.XXXXXXXX")
export EMU_IMAGE=localhost/conker-emu-output:signed-div ORARUN_ARGS=--low-level
awk 'NR > 1 {print $3}' port/oracle/chapter_select_originals.tsv |
while IFS= read -r route_id; do
    recipe="port/oracle/routes/$route_id.json"
    trial="$sweep_dir/$route_id"
    port/oracle/record.sh normal --route "$recipe" --reference-build "$reference_build" \
        --repeat 2 --out "$trial"
    python3 -B port/oracle/check_chapter_original.py "$recipe" \
        "$trial/normal.1.orc" "$trial/normal.2.orc"
done
```


### Compare a later player action

Keep the zero-based category and row as the coverage key. `--status` reports the short original recipe, the milestone
recipe and the stopping callback for each on that row. A longer milestone uses a distinct ID ending in `-action` or
`-cutscene`. The short recipe and its recording fingerprints retain their established IDs. A row with a measured action
already in the short recipe uses that same ID for both columns.

```sh
node port/oracle/chapter_select.mts baserom.us.z64 --status
node port/oracle/chapter_select.mts baserom.us.z64 --materialize port/oracle/routes
node port/oracle/chapter_select.mts baserom.us.z64 --materialize-milestones port/oracle/routes
node port/oracle/chapter_select.mts baserom.us.z64 --milestone-neutral 2 1 \
    > port/oracle/routes/us-chapter-select-2-1-action-neutral.json
```

`--milestone CATEGORY ROW` prints the positive recipe for a single row. `--milestone-neutral CATEGORY ROW` prints its
paired controller schedule when a measured neutral control exists. Each upgraded recipe starts from blank EEPROM and
takes the original route through the Cheats and Chapters menus. A cutscene recipe observes its scripted sequence without
further input. When a chapter opening supports it, both trials send the same ordinary L trigger to advance the cutscene.
The positive trial adds a single stick or button hold after player control begins. The witnesses identify the physical
poll, the player state before that input and the later state at the same logic frame in both trials.

To reproduce the original pair, use separate fresh outputs for the positive and neutral routes. The checker verifies
each route against its own measured original and controller polls. The recorder keeps each emulator run and its manifest
in the trial directory.

```sh
set -e
reference_build=build/oracle
mkdir -p build/chapter-select
trial_parent=$(mktemp -d "$PWD/build/chapter-select/2-1-action.XXXXXXXX")
export EMU_IMAGE=localhost/conker-emu-output:signed-div ORARUN_ARGS=--low-level
for route_id in us-chapter-select-2-1-action us-chapter-select-2-1-action-neutral; do
    recipe="port/oracle/routes/$route_id.json"
    trial="$trial_parent/$route_id"
    port/oracle/record.sh normal --route "$recipe" --reference-build "$reference_build" \
        --repeat 2 --out "$trial"
    python3 -B port/oracle/check_chapter_original.py "$recipe" "$trial/normal.1.orc" "$trial/normal.2.orc"
done
```

Use the milestone route ID for its original picture, queued and played samples, final EEPROM and Clang-build comparison.
Each row needs its own comparison, even when its start level, spawn, or first player animation matches another row.

The uninterrupted story sequence following It's War 7/12 has six observed natural finishes and a seventh sequence still
active at the end of the longer recording. [Natural US cutscene chain and reproducer](../chapter_select_war_chain.md)


The US originals cover all 62 row milestones, with 60 player actions and two cutscene routes. Each of the 32 later
player-action routes has at least two independent recordings per role. Each action and neutral pair agrees through the
events before the first different physical controller poll. The full comparison of a route is separate.

Barn Boys 3/6 uses a 41-callback delay before menu confirmation. Both roles send the same three L holds and reach level
16, task 68, with both scene slots idle before the action. The first different ordered record is physical poll 2,153.
Port 1 stick Y reads 80 in the action and zero in the neutral. The other port values agree. At STATE 2,153, callback
2,149, the action changes the player's X/Z from 39.3812/249.9296 to 38.3842/250.0058. The neutral keeps its earlier X/Z.

The older reference core sometimes diverged during the load after STATE 1,930, before the controller action. The game
divided zero by zero in a height calculation. The old recompiler used stale host register contents and could start two
extra voices. The corrected core uses the cached signed `DIV` handler for all signed word divisions. Three fresh
independent launches per role matched byte for byte on that core. The short load and natural story routes keep their own
evidence. [Barn Boys story evidence](../story/README.md#barn-boys-category-3-row-6)

Run these commands from the root of the repository to repeat the Barn Boys pair with the corrected image.

```sh
set -e
reference_build=build/oracle
mkdir -p build/chapter-select
trial_parent=$(mktemp -d "$PWD/build/chapter-select/3-6-action.XXXXXXXX")
export EMU_IMAGE=localhost/conker-emu-output:signed-div ORARUN_ARGS=--low-level
node port/oracle/chapter_select.mts baserom.us.z64 --milestone 3 6 \
    > "$trial_parent/us-chapter-select-3-6-action.json"
node port/oracle/chapter_select.mts baserom.us.z64 --milestone-neutral 3 6 \
    > "$trial_parent/us-chapter-select-3-6-action-neutral.json"
for role in action action-neutral; do
    recipe="$trial_parent/us-chapter-select-3-6-$role.json"
    trial="$trial_parent/$role"
    port/oracle/record.sh normal --capture-provenance --route "$recipe" --reference-build "$reference_build" \
        --repeat 3 --out "$trial"
    python3 -B port/oracle/check_chapter_original.py "$recipe" \
        "$trial/normal.1.orc" "$trial/normal.2.orc" "$trial/normal.3.orc"
done
```

| Chapter row | Short stop | Extended stop | Original witness |
| --- | ---: | ---: | --- |
| 0/0 | 1925 | 2459 | The unskippable opening releases control at 2395. Forward motion changes the measured state at 2426. |
| 1/5 and 1/6 | 2006 and 2015 | 2060 and 2069 | After the respective openings, forward input changes player position at 2027 and 2036. |
| 2/1, 2/2 and 2/3 | 2006, 2015 and 2024 | 2124, 2133 and 2142 | Pressing B changes the respective player's animation from 209 to 206 at 2112, 2121 and 2130. |
| 2/4 | 2033 | 2087 | The original starts level 18 task 75, advances to task 76 on that level and responds to forward input at 2054. |
| 3/6 | 2087 | 2204 | After the shared L holds, forward input changes the player's position at callback 2149. |
| 7/12 | 2105 | 2723 | Two level 4 cutscenes finish without further input and the following cutscene begins on level 19. |

Natural story-cutscene completion uses an uninterrupted start, final active tick and exit for each map/sequence. The
L-assisted player-action recordings establish player control. Their skipped opening scenes still require a separate
natural recording for story-cutscene coverage.
