# US story cutscene inventory and original observations

The index contains all 483 parseable bank-06 files across 50 file maps. Its key is the file map and sequence number. The
original reached 139 files through a story trigger and finished each naturally. Another 24 files have known boot, menu
or multiplayer triggers. The remaining 320 files have unresolved story reachability. Zero files are proven unused.
[Inventory](us.tsv)

The script column names a bank-14 task, hexadecimal instruction offset and command opcode. A zone index names the
cutscene trigger in bank 0C, subfile 5 of that level. An incoming chain names a sequence with command 0x1E. Together
these columns provide leads for 366 files. A menu candidate names a chapter category and row whose measured runtime task
contains the command. The command can depend on a later action or an optional branch. Follow the branch on the original
to resolve its reachability. The route column names the measured interval for that file.
[Script commands](../../../docs/formats/script.md) · [Zone handler](../../../conker/src/game/Zone/ZoneState/zonestate.c)
· [Sequence commands](../../../conker/src/game/Cutscene/SeqEvents/seqevents.c) ·
[Multiplayer cue tables](../../../conker/src/game/Save/FrontEnd/frontend.c) ·
[Chapter observations](../chapter_select_us.json)

## Archived controller movies

Two original replays of each Xbox controller movie used the same pinned story observer. Each pair used distinct Podman
launch IDs and produced the same event stream. Each raw game trace and 2,048-byte final EEPROM matched the corresponding
ordinary recording byte for byte. The second movie starts from the first movie's final EEPROM. The third starts from the
final EEPROM of a converted recording of the Barn. [Movie measurements](movies/catalog.json)

| Case | Stop callback | Video fields | Natural story finishes | Distinct files with a natural finish |
| --- | ---: | ---: | ---: | ---: |
| New Game through Hungover to Windy | 30,023 | 71,514 | 23 | 23 |
| Earned Windy save through Barn Boys | 77,118 | 188,964 | 60 | 55 |
| Earned Barn save through Cog Land | 124,643 | 305,734 | 59 | 54 |

The first two movies play startup logo 33/1 and skip pub menu 29/1. The first movie plays 29/3, 29/4 and 29/2 with the
front end inactive. Those are story intervals on the same map. The second movie naturally finishes 16/10, 16/13 and
16/14. It skips all three files on each of three later passes. Its final menu interval, 24/3, clears at STATE 77,017 on
the change from level 24 to 29. The observer records no finish broadcast for that interval.

The third movie adds 54 distinct natural story finishes to the inventory, with 59 natural finishes and 24 skips across
its 83 story intervals. It finishes Barn scenes 12/13, 12/14 and 12/15 at fields 6,547, 8,638 and 9,764. In Cog Land it
finishes 11/1 and 11/3 at fields 290,635 and 291,988. It ends in the pub front end with both slots idle.

Each movie witness in the index includes the load field after `@`. In the measurement, `at` contains the next zero-based
video field, logic STATE ordinal and rendered callback. `natural` and `skip` are finish reasons 16 and 15. `replaced`
means another file loaded into the same slot before a finish. `open` means the slot was still active at cutoff.
`cleared` means STATE first showed the slot inactive without a finish. Its field is null. The end sample records both
slot states and timers, the synchronized level, camera mode and player character type. Use the event order and end
sample to check same-update chains and handoffs. The last-state entry carries the total field count.

This evidence covers original scene calls, game state, device reads and final EEPROM for the two movies. The full
comparison of picture and audio, the native replay and the campaign through the ending are separate checks
([docs/testing.md](../../docs/testing.md)). The inventory records no RT64 comparisons.

### Verify the archived observations

The recordings are not in this repository, because they hold data of the game. If you have them, run these commands from
the root of the repository with your own paths.

```sh
observer=/path/to/observer-runs
intro=/path/to/recordings/new-game
barn=/path/to/recordings/windy-barn
python3 -B port/oracle/story_movie.py us-movie-new-game "$intro" "$observer/intro-2" "$observer/intro-3"
python3 -B port/oracle/story_movie.py us-movie-windy-barn "$barn" "$observer/barn-1" "$observer/barn-3" --parent "$intro"

campaign=/path/to/recordings/barn-cog-land
parent=/path/to/recordings/barn-parent
python3 -B port/oracle/story_movie.py us-movie-barn-cog-land "$campaign" \
  "$campaign/checks/observer-first" "$campaign/checks/observer-second" --parent "$parent"
```

The verifier checks the ordinary movie receipt, recipe and ORC manifest. It reconstructs the raw game stream digest from
the ORC. It checks both observed run records, traces, EEPROMs and launch IDs against the ordinary recording and the
catalog.

### Record fresh observations

Use the observer image that the catalog names and the original movie's reference build and stock emulator bundle. The
recorder checks that the runtime differs from the movie's runtime by the pinned observer core alone. Each invocation
creates a separate engine launch and writes its receipt only after the raw trace and final EEPROM match. If an emulator
startup fails, use a fresh output directory for the next attempt.

```sh
reference=build/live-movie/reference
stock_runtime=build/live-movie/runtime
mkdir -p build/story-movie
run=$(mktemp -d "$PWD/build/story-movie/new-game.XXXXXXXX")
port/oracle/story_movie_record.sh "$intro" "$reference" "$stock_runtime" "$run/first"
port/oracle/story_movie_record.sh "$intro" "$reference" "$stock_runtime" "$run/second"
python3 -B port/oracle/story_movie.py us-movie-new-game "$intro" "$run/first" "$run/second"
```

For the Barn movie, record from `"$barn"` in a fresh directory. Verify with case `us-movie-windy-barn` and add
`--parent "$intro"`. For a new case, use `--measure` with a new ID and two fresh launches. Review the candidate before
adding it to the catalog. Keep the movies, raw streams, EEPROMs and emulator logs out of Git.

## Chapter 7, row 12

From blank EEPROM, the normal route unlocks the Chapters menu, selects row 12 and releases A. The selection reaches
physical polls 1,864–1,866. Every later poll is neutral. The short case observes 4/4 and 4/3 finishing naturally, then
opens 19/16. It stops after 8,251 VI fields with the slot active at tick 22 of 4,000. Its ordinary ORC has SHA-256
`e48195367226c1d0a1172f004165ae4b3b5b4e4f7c780d646208122601d34325`. The original chapter case keeps its own recipe and
ID. [Interval measurements](war.json)

The extended recipe uses the same input and continues for 5,200 rendered callbacks. The game naturally finishes eight
files in slot 0. The earlier 4,660-callback diagnostic stopped during 19/17. On the extension, 19/17 finishes and starts
19/18 in the same logic update. When 19/18 finishes at STATE 5,051, the camera mode changes from 0x40000 to 1, the
player character type changes from 0 to 1 and both scene slots are idle. The original stays on level 19, task 160. It
finishes the recording after 16,615 fields and 5,208 logic updates. The chapter selection supplies this recording's
trigger. Campaign progress through earned saves is a separate check.
[Extended recipe](../routes/us-story-war-handoff.json)

| File | First VI after file load | First VI after natural finish | Following file or state |
| --- | ---: | ---: | --- |
| 4/4 | 5,077 | 5,802 | 4/3 |
| 4/3 | 5,806 | 7,914 | Slot clears, then 19/16 |
| 19/16 | 8,133 | 12,227 | 19/15 |
| 19/15 | 12,230 | 13,176 | Map change to 27/5 |
| 27/5 | 13,333 | 13,614 | Map change to 4/15 |
| 4/15 | 13,744 | 14,054 | Map change to 19/17 |
| 19/17 | 14,268 | 15,590 | 19/18 |
| 19/18 | 15,592 | 16,266 | Gameplay camera and player restored |

For each case two fresh original processes agreed on the whole ORC and event trace. The ordinary original with the
observer disabled produced the same ORC. The normal recorder can preserve the container engine's launch ID, the
immutable image ID used in the run command and the resulting ORC digest. The story check requires three distinct launch
IDs and the two reference images listed in the measurement file. Each interval records the file key from a successful
load, the runtime level from the synchronized STATE, the current task, and its scene slot. A generic file belongs to
file map 37 even when the game plays it on another level. The finish tap reads the reason supplied to the game's event
broadcast. Reason 16 means natural completion and 15 means skip. A zero-track scene can finish in the update that loaded
it. The checker pairs calls in that update before checking the final slot state. The boot prefix also plays file 33/1
and skips front-end 29/1 before Chapter selection. Their story status is independent of the eight selected intervals.
[Game finish and generic chaining](../../../conker/src/game/Cutscene/Sequence/sequence.c) ·
[US observation sites](observer.inc)

In the measurement file, `start` and `finish` contain the next zero-based VI field, logic STATE ordinal and rendered
callback. These time the original game calls. A displayed image can lag the game call. A null finish means the file was
still open at the cutoff. The `after` tuple comes from the first STATE following the finish and contains runtime level,
task, slot state and slot timer. The `last_state` tuple contains the final ordinal, callback, level, task and each
slot's state and timer. The final handoff records camera mode, player character type and front-end state before and
after the final finish.

## Barn Boys, category 3, row 6

The game loads level 16, task 68, after the blank EEPROM route through Cheats and Chapters. Controller 1 selects the row
at physical polls 1,846–1,848 and stays neutral thereafter. Two fresh observed launches and an ordinary control produced
the same ORC. The two observed launches also produced the same event trace.
[Recipe](../routes/us-story-barn-handoff.json) · [Interval measurements](barn.json)

The separate full-reference check stopped on its two ordinary runs of the same 4,545-callback recipe. All 4,549 physical
polls matched. The first different record was 24,964, after STATE 1,889 and callback 1,886. One run recorded
`sound_startVoice(16)` and the other recorded `mp3_getPlayState(0)`. The three matching launches establish the observed
scene transitions. The full picture, queued and played audio, and save comparison for this recipe remains open.

| File | Load field | Natural finish field | Following file |
| --- | ---: | ---: | --- |
| 16/10 | 5,038 | 7,718 | 16/13 loads at field 7,720 in STATE 3,165. |
| 16/13 | 7,720 | 10,115 | 16/14 loads at field 10,115 in STATE 4,352. |
| 16/14 | 10,115 | Open at cutoff | Slot 0 is active at tick 419. |

The checked recording ends after 4,545 rendered callbacks and 10,534 video fields. It establishes the first two natural
finishes and the start of 16/14. The 5,200-callback diagnostic observed 16/14 finish and return to player control at
callback 4,976 in two launches. The ordinary run differed at the earlier level load, after STATE 1,889. The longer
chapter-menu route still needs a repeatable ordinary control. The Barn movie observes the natural finish of 16/14 at
field 139,810 through earned progress. A separate chapter route with the corrected signed division reaches a repeatable
player action. All six fresh action and neutral originals agree before controller poll 2,153.
[Chapter coverage](../routes/README.md#compare-a-later-player-action)

For the negative input control, add `1907-1910:L` to a copy of the recipe and stop at callback 1,960. Give the copy a
new ID and recompute the input digest. The original emits reason 15 for 16/10 at field 5,205, and `--measure` rejects
it. For the trace control, remove the 16/14 load from a copy of `story.tsv` and keep the footer. The checker rejects the
missing load even though the finish of 16/13 is present.

## Reproduce the chapter-menu observations

Run from the root of the repository with the viewer's Node dependencies and your US ROM. Keep capture files under the
ignored `build` directory. `build/oracle` is a reference build that `port/oracle/record.sh attract` made. The
measurement files name the image IDs that made their receipts. Those images corrected only the rounding of the CPU core,
and used cxd4 and serial angrylion-plus. For new receipts, build the observer image with
`--build-arg CLOCK_OBSERVER=story/observer.inc`, and use the ordinary output image as the control.
[Reference build configuration](../README.md#capture-us-attract-picture-and-sound)

```sh
set -e
mkdir -p build/story
trial=$(mktemp -d "$PWD/build/story/war.XXXXXXXX")
node port/oracle/story/index.mts baserom.us.z64 > "$trial/us.tsv"
cmp "$trial/us.tsv" port/oracle/story/us.tsv
recipe=port/oracle/routes/us-story-war-handoff.json
reference_build=build/oracle
observer_image=your-observer-image
output_image=localhost/conker-emu-output:signed-div
export ORARUN_ARGS=--low-level
EMU_IMAGE="$observer_image" \
    port/oracle/record.sh normal \
    --capture-provenance --route "$recipe" --reference-build "$reference_build" --repeat 2 --out "$trial/observed"
EMU_IMAGE="$output_image" \
    port/oracle/record.sh normal \
    --capture-provenance --route "$recipe" --reference-build "$reference_build" --out "$trial/control"
python3 -B port/oracle/story_original.py "$recipe" "$trial/observed/normal.1.orc" \
    "$trial/observed/normal.2.orc" --control "$trial/control/normal.orc"
```

Use `--control` to compare two observed captures with an independent ordinary run. For archives recorded before launch
receipts, `--compare-files-with CONTROL.orc` checks the exact ORCs and event measurements. That mode reports content
agreement only.

Use `recipe=port/oracle/routes/us-story-barn-handoff.json` in the same commands to reproduce Barn Boys. Use a fresh
trial directory.

To repeat the short case, materialize `us-chapter-select-7-12-cutscene.json` with the chapter milestone tool,
`node port/oracle/chapter_select.mts baserom.us.z64 --milestone 7 12`. Use that recipe in the same commands with a fresh
trial directory. For a new chapter-menu observation, `story_original.py RECIPE OBSERVED.orc --measure` prints candidate
measurements for review.

The skip control adds `1950-1953:L` after selection on the short route. The game then emits reason 15 for 4/4 before VI
5,381, and the checker rejects it. Removing the 19/16 load from the short event trace also fails, even with both natural
finishes and the original 8,251-field footer intact. Run
`python3 -B -m unittest discover -s port/oracle -p 'test_story_original.py'` for the ROM-free controls.

These measurements establish original game behavior. The full comparison of the native builds with a recording is
separate. It covers state and device reads in order, video fields, queued and played audio, and the final EEPROM
([docs/testing.md](../../docs/testing.md)).
