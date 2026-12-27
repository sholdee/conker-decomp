# Natural cutscenes after US chapter 7, row 12

The route starts from a blank EEPROM, enters the unlock cheat, opens Chapters and selects category 7, row 12. The final
A hold is at rendered callbacks 1,860–1,862. The original receives it on controller polls 1,864–1,866. All later
controller polls in this observation are neutral. The real menu starts level 4, spawn 0, task 141 and installs the 19/2
respawn checkpoint.

The table follows one uninterrupted original for 4,660 rendered callbacks. Each pair of frame numbers gives the logic
STATE ordinal and its rendered callback. The last active tick is the game's cutscene timer in its final observed active
STATE. The end tick is the scheduled end from the running script.

| Level | Task | Sequence | First active STATE / callback | Last active STATE / callback | Last active tick / end tick | Observed boundary |
| ---: | ---: | ---: | --- | --- | --- | --- |
| 4 | 141 | 4 | 1908 / 1904 | 2096 / 2092 | 597 / 600 | Sequence 3 starts on the next STATE. |
| 4 | 141 | 3 | 2097 / 2093 | 2717 / 2713 | 2049 / 2050 | The active flag clears on STATE 2718. The next map starts its sequence on STATE 2720. |
| 19 | 160 | 16 | 2720 / 2715 | 3880 / 3875 | 3999 / 4000 | Sequence 15 starts on the next STATE. |
| 19 | 160 | 15 | 3881 / 3876 | 4296 / 4291 | 949 / 950 | The state flag changes to 2 on STATE 4297. Level 27 starts on STATE 4299. |
| 27 | 160 | 5 | 4299 / 4293 | 4374 / 4368 | 199 / 200 | The flag changes to 2 on STATE 4375. Level 4 starts on STATE 4377. |
| 4 | 160 | 15 | 4377 / 4370 | 4424 / 4417 | 198 / 200 | The flag changes to 2 on STATE 4425. Level 19 starts on STATE 4427. |
| 19 | 160 | 17 | 4427 / 4419 | 4667 / 4659 | 1003 / 1200 | The recording stops with this sequence active. Its natural finish still needs a longer original. |

The measurement reads the running game's sequence ID from US RAM byte `0xC35E8`, the active flag from byte `0xC35EA`,
the current tick from the big-endian word at `0xC35B0` and the scheduled end at `0xC3640`. The game's sequence
implementation assigns the ID and end tick when it starts a sequence. An emulator RAM dump at callback entry sees a
completed STATE one callback later. For example, RAM callback 2,094 first sees sequence 3 and 2,716 first sees level 19,
sequence 16. See [the sequence implementation](../../conker/src/game/Cutscene/Sequence/sequence.c) and
[the US oracle state fields](state.us.tsv).

The independent ordinary normal-recorder run reproduced all 69,064 raw game events and 4,668 logic STATEs. Packing adds
the SITES and END records, giving 69,066 ORC records. The raw event stream SHA-256 is
`49c8df27132162048b5c5cc81c04d37124160f4b88c96005f02be97805a4c2e5`. It uses US ROM SHA-1
`4cbadd3c4e0729dec46af64ad018050eada4f47a`, one fixed oracle build, and an emulator image with the corrected CPU core,
cxd4 and serial angrylion-plus ([US chapter selection](routes/README.md#us-chapter-selection)). The short
`us-chapter-select-7-12-cutscene` recipe ends after the first two natural finishes and the first STATE on level 19. A
comparison of picture, sound and save must state the last callback that it covers. This Chapter Select route uses a
blank save and a cheat through the real menus. The earned-save campaign has its own route and provenance.

To reproduce the 4,660-callback observation, use the same controller schedule as the measured cutscene route and
increase its stopping callback. The recorder creates its own new output folder. `build/oracle` is a reference build that
`port/oracle/record.sh attract` made.

```sh
set -e
reference_build=build/oracle
mkdir -p build/chapter-select
trial_parent=$(mktemp -d "$PWD/build/chapter-select/war-chain.XXXXXXXX")
node port/oracle/chapter_select.mts baserom.us.z64 --milestone 7 12 > "$trial_parent/short.json"
python3 - "$trial_parent" <<'PY'
import json
from pathlib import Path
import sys

root = Path(sys.argv[1])
recipe = json.loads((root / "short.json").read_text())
recipe["id"] = "us-chapter-select-7-12-natural-chain"
recipe["frames"] = 4660
(root / (recipe["id"] + ".json")).write_text(json.dumps(recipe, indent=2) + "\n")
PY
EMU_IMAGE=localhost/conker-emu-output:signed-div ORARUN_ARGS=--low-level \
    port/oracle/record.sh normal --route "$trial_parent/us-chapter-select-7-12-natural-chain.json" \
    --reference-build "$reference_build" --out "$trial_parent/normal"
sha256sum "$trial_parent/normal/runs/normal/stream.bin"
```
