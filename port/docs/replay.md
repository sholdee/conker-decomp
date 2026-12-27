# Record and replay

The game can record your input and play it again. The recording is a native movie: the controller input that the game
read, and the state of the game at each read. A replay gives the game the same input. It compares the state at each read
and the final save, and it stops at the first difference.

For recordings of the original game, use [the reference recorder](../oracle/README.md).

## Record and replay native play

Ordinary play records if the row Record sessions of [the menu](playing.md#game) is on. By default it is off in a release
and on in every other build. `--no-record` turns it off for one start, and a run with `--frames` never records. Without
a controller at the start, a session is recorded only with a [modern control](controls.md#modern-controls-version-8).

Each session gets a new folder with the name of its start time, for example `port/build/play-sessions/20260101-120000/`.
The launcher prints the folder at the start. A second session in the same second gets the ending `-2`. [Files and
folders](playing.md#files-and-folders) has the places for the packages. `CONKER_SESSIONS` names another folder. The
launcher never deletes a session: remove the ones that you do not need. An hour takes about 35 MB, most of it for the
journal (18 MB) and the movie (13 MB). The native launcher also needs about 120 MB of memory for each hour of a
recording.

| File | What it holds |
|---|---|
| `native-movie.json` | The recording. The launcher writes it at the end of the session |
| `start.eep`, `final.eep` | The save at the start and at the end |
| `native-partial.jsonl` | The journal: one row for each read, written during play. See [Partial sessions](#partial-sessions) |
| `stalls.log` | Linux only: the waits of 50 ms or more, for the search for a slow part. A session without one keeps no file |

To choose the folder yourself, use `--record`:

```sh
port/tools/play --rom /path/to/conker.us.z64 --record build/barn-session
```

This session starts with an empty save. To start from the final save of a verified recording of the original game, add
`--from-session FOLDER`. End the session with Escape in the window or Ctrl+C in the terminal. The game ends at its next
read. If it does not answer, press Ctrl+C again. The journal then keeps the confirmed reads.

To replay a session, give the movie or its folder:

```sh
port/tools/play --rom /path/to/conker.us.z64 --replay build/barn-session/native-movie.json
```

A replay needs no controller. If you disconnect a controller during it, the replay ends. A replay and a recovery never
change your save.

A replay shows the extra pictures of frame interpolation too, with the saved values or the options of the start, because
they do not change the game. To see only the pictures of the game, add `--no-interpolation`.

In N64 mode, the software renderer leaves out the rest of a picture if the game uses a draw mode that it does not have.
The log then has a line `picture task N: ` with the reason.

What a replay proves: the level, the checkpoint, the cutscene phase, the place of the player and the final save were
equal. It does not compare the other characters or the random numbers. Some long sessions leave their recording for a
cause that is not known.

### Movie versions

The version says how the game behaved when it was recorded. A replay or a recovery gives the game the version in
`PORT_LIVE_MOVIE_VERSION`, and the game behaves as it did then. A recovery keeps the version of its session.

| Version | View | Game behavior |
|---|---|---|
| 1 | The original 4:3 view, no `view_aspect` | No wait for the old song at the start of a song |
| 2 | A widescreen `view_aspect` | As version 1 |
| 3 | Either | The old song stops before a new one starts, and after a play, stop or pause request the game reads the state that the request makes |
| 6 | Either | As version 3, with the [audio inputs](#audio-inputs) |
| 7 | Either | As version 6, with up to [four controllers](controls.md#four-controllers-version-7) and their Rumble Paks |
| 8 | Either | As version 7, with the look input of the [modern controls](controls.md#modern-controls-version-8) |

A new recording has version 7, or version 8 if a modern control is on. No reader takes versions 4 and 5, which no
released program wrote. A game without the variable behaves as version 1. A movie from before 2026-12-15 does not
replay. It stops at its first level load with "native state differs before pad N", because the game now waits there
([The bank release store](../oracle/README.md#the-bank-release-store)).

`oracle/native_movie.py` reads and checks every version, and `launcher/include/launcher/movie.h` does the same in the
native launcher. Python play replays every version except 8. These are the fields of the newer versions:

- `"boot_ports"` (7): a bit for each port that has a controller when the game starts. Port 1 (bit 0) is always set.
- `"paks"` (7): a bit for each port with a Rumble Pak, inside `"boot_ports"`. 0 is none.
- `"samples"`: the pads of each read. Versions 1 to 6 have one pad, `[buttons, x, y]`. Version 7 has a list of four, and
  `null` for a port that does not answer. The field `previous_pad` of the journal has the same form.
- The fifth entry of a sample (8): `null` without look input. Otherwise 14 numbers: x, y and the C buttons of the right
  stick of each port, and the mouse movement. If a speed changed at this read, the five speeds follow.
- `"look"` (8): the revision of the rules, the features (1 free camera, 2 modern aiming), and the five speeds at the
  start in percent: stick X of the free camera, the stick in an aim, mouse X, mouse Y, stick Y of the free camera. A
  negative speed is the other direction. A program replays only its own revision.
- `"view"` in each state (8): the eye and the direction of the camera of player 1. A replay compares it too.
- `"parent_movie_sha256"`: the recording that the starting save comes from. It is `"player-save"` for ordinary play,
  because no recording proves how you earned your save. `play-movie from-native` refuses such a movie.

### Audio inputs

The sound changes the game. Once in each audio frame, the game reads how many samples still wait, and makes a short
frame if there are many. The port computes this number from the samples that the game queued and from one byte of the
sound helper. The byte becomes 1 when the sound card holds more than 50 ms, and 0 when it holds less than 16.7 ms
(`launcher/audio/audio.cpp`, `tools/live_audio.py`). With more short frames, each sound ends a little earlier, and that
can change the random numbers and the characters.

Movies of version 6 or later record these inputs, so another sound card does not change a replay:

- `"audio"`: whether the game computed its sound (`PORT_AUDIO_MIXER`). Ordinary play always does, also with the row
  Sound off, which only mutes the helper. A session with `--no-audio`, `--silent` or `--fast` does not. A replay uses
  the recorded value, whatever the sound choice is now.
- `"device"`: each change of the byte that the game used, as `[read, ordinal]`. The ordinal counts the audio buffers
  from the start, and the change came before that read. A row of the journal holds `"device":[ordinal, ...]`, or no such
  key. A replay compares these changes too.

The byte is 0 until the first read. The readers refuse a change at read 0, and any change with `"audio":false`. At each
read, the game sends its changes after its state. The launcher answers with command 1 and the pad words in play, or with
command 3, the recorded changes until the next read and the pad words in a replay. If the game sends no changes at the
first read, the launcher stops after 5 seconds with a text that says to build `conker-play` again.

Movies of versions 1 to 3 hold no audio inputs, so their replay depends on the sound card of the computer.

### Widescreen recordings

Widescreen changes which objects the game updates. So the movie and the journal store the shape of the view, for example
`"view_aspect":[146,81]`. A 4:3 movie has no such field. The shape is that of all 292 columns of the picture. The window
shows 288 of them, so a 16:9 window gives 146:81 and a 16:10 window gives 73:45. Movies of version 1.0.1 or older of the
program store the shape of the window, such as `[16,9]`, and replay with thin black bars at the sides.

A replay and a recovery use the stored view in any window. If your setting differs, the launcher prints one line. A
widescreen movie needs RT64 play. The launcher refuses it in N64 mode, with `--pipe` and without Vulkan.
`play-movie from-native` refuses it too, because the original game has no widescreen.

### Partial sessions

If the game or the launcher stops early, the folder has no `native-movie.json`. Keep `native-partial.jsonl` and
`start.eep`. The launcher prints the path of the journal and the number of confirmed reads. The recovery plays the input
again and writes a complete movie into a new folder:

```sh
port/tools/play --rom /path/to/conker.us.z64 --recover port/build/play-sessions/20260101-120000 \
  --out port/build/play-sessions/20260101-120000-recovered
```

The new folder holds the movie, the final save and `recovery.json`, which names the recovered part. The old session
stays as it is. Use the renderer of the recording. The recovery checks each recorded state and stops at the last
confirmed read. It leaves out a last row that is not complete, and it does not run the frame in which the game stopped.
If it saves no movie, for example because the disk is full, the launcher removes the new folder, unless another program
put a file there.

A recording ends early in these cases:

- The controller of player 1 disconnects in ordinary play. The recording ends at the last confirmed read, and play goes
  on without one. With `--record`, the game ends too.
- The disk is full in ordinary play. Play goes on, and a window tells you so after the game.
- The game or the launcher stops by an error. If the game had already sent its whole final save, the launcher still
  saves the complete movie. Then it reports the error and ends with a status other than 0.

A thread of the native launcher writes the journal, and at most 32 rows (about one second) wait for the disk. Then the
game waits. The launcher writes these rows before it ends, also at Ctrl+C, an error, or the end of the desktop session
(SIGTERM and SIGHUP on Linux). At such a signal it writes the rows first and your save last. It waits at most 10
seconds, on Windows at most 3 seconds, because Windows ends it 5 seconds after a logoff. If you end the launcher by
force, you lose at most the last 32 reads. A power loss can lose more. Python play writes each row before the game goes
on.

### Development replay

This is a mode of [the strict software replay](testing.md#a-strict-software-replay) for a person who changes the
renderer. It is off by default. It finds the next difference in the state of the game while some draw modes are not yet
measured on the reference. It is never the proof that a change is right: every check of the port uses strict replay.

```sh
env PORT_ORACLE_DEVELOPMENT=1 PORT_PICTURE=1 PORT_AUDIO_MIXER=1 PORT_ORACLE_REPLAY=REFERENCE.orc \
    PORT_ORACLE_AUDIO_TIMING=TIMING.bin PORT_ORACLE_AUDIO_CALLS=CALLS.bin PORT_ORACLE_FRAMES=N \
    PORT_ORACLE_EEPROM=START.eep PORT_ORACLE_OUT=build/dev.orc port/build/cmake-clang-release/conker baserom.us.z64
python3 port/tools/orccompare.py REFERENCE.orc build/dev.orc    # exit 3: all equal, development
```

- `PORT_ORACLE_DEVELOPMENT` is `0` or `1`. Any other value stops the program, and so does `1` without
  `PORT_ORACLE_REPLAY` and `PORT_PICTURE=1`. The attract check removes every `PORT_ORACLE_*` variable of its caller, and
  `port/ci.sh` does not set this one.
- A triangle that the renderer refuses as not measured still draws through the general code. These refusals are
  "triangle cycle or combiner", "triangle K5 othermode" and the names of `port_rasterUnsupported`, for example "alpha
  compare" or "blender selectors". Features that the general code does not have are drawn as if they were off, so the
  picture can be wrong.
- These stops stay: "triangle copy or fill cycle", "triangle without shade coefficients", "8-bit target with depth",
  "triangle packet format", "triangle noise state", "triangle surface", every stop of `picture.c`, trap stubs, and every
  difference of the oracle.
- Each graphics task that drew such a triangle writes a line `development task N: ...` with each mode that is not
  measured and the framebuffers that it drew into. A task that stops is not marked. A video field is marked if a marked
  task drew the picture that it shows. The mark goes when a later task draws into that framebuffer or when the processor
  clears it. A marked draw into another image, such as a shadow texture, marks no field. So in doubt a field is not
  marked, and its difference counts.
- The state of the game, the VALUE reads, the sound, the save and the audio calls stay exact. The oracle does not
  compare the depth buffer in either mode. A wrong depth shows only through the game code that reads depth, for example
  the camera, the lens flares and the glows.
- The log starts with a line that names the development replay, and its last oracle line ends with "(development replay,
  not strict)". A line `development: ...` counts the marked tasks and fields. The output has header mode 2, and
  `tools/orccompare.py` ends with 3 where a strict output gives 0. The journal of pictures and sound starts with `NVD1`.
  The strict `viclock.py run` refuses it, and `viclock.py run --development` reads it. Then
  `avcapture.py --native --development` counts the differences in marked fields. It still stops at any other difference,
  and ends with 3 on a full match.
