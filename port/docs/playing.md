# Play

This page explains each option, each row of the menu, your save, the settings file and the texture packs. [The
README](../README.md) tells how to build and start the game. [The controls page](controls.md) has the controllers, the
keyboard, the camera and the aim. [The replay page](replay.md) has the recordings.

Two programs start the game:

- `port/tools/play` is the launcher of a checkout, written in Python. In this page it is "Python play".
- `sloprano64` is the launcher in the packages for players (`port/launcher`). In this page it is "the native launcher".
  Only this one has the keyboard, more than one controller, rumble, changed buttons, the modern controls with Fast
  camera response, texture packs, Sharper text and Conker's most detailed model. In Python play, the rows for these do
  nothing. The packages also hold a text for players: `port/package/README.txt` (Windows) and
  `port/package/README-linux.txt`.

RT64 play draws the game on the graphics card. N64 mode draws the original picture on the processor. The
[glossary](../GLOSSARY.md) explains the other terms.

## Start the game

Build the programs as [the README](../README.md#build-and-play-on-linux) tells, then run this command from the
repository root:

```sh
port/tools/play --rom /path/to/conker.us.z64
```

For Python play, `CONKER_ROM` can name the ROM in place of `--rom`. Both launchers accept only the US ROM in the
big-endian format.

Move with the left stick, select with A, and press Menu for Start. Escape opens [the menu](#the-menu) in RT64 play. F11
or Alt+Enter changes between full screen and a window. If SDL (the library for the window and the controllers) refuses
the change, the game prints a warning and goes on in the same window.

If RT64 cannot open its window and signal that it is ready within 30 seconds, the launcher gives the reason and starts
N64 mode. The same happens on a computer without a graphics card, because a software Vulkan driver does not count as
one. For a test, you can name such a driver in `VK_DRIVER_FILES` ([the RT64 page](../rt64/README.md)). If RT64 fails
later, play ends with an error.

### Options

`--help` lists the options of the program that you start. The native launcher leaves out `--record`, `--replay`,
`--replay-last` and the options for tests. An option counts for one start. It is stronger than the setting of the menu,
and it does not change that setting. The launchers accept no shortened option names.

| Option | Effect |
|---|---|
| `--rom FILE` | The ROM |
| `--renderer rt64`, `--renderer software` | RT64 play, or N64 mode |
| `--original` | Starts the preset Original, which is N64 mode, the same as `--renderer software`. If you give both options, the later one counts. The menu says about this preset: "Checked frame by frame against the original game running on a reference emulator." |
| `--window` | Starts in a window, also if Fullscreen is on in the menu: 864 × 648, 1152 × 648 with Widescreen, 876 × 648 in N64 mode |
| `--interpolation`, `--no-interpolation`, `--frame-rate N`, `--frame-rate display`, `--widescreen`, `--no-widescreen` | See [Frame interpolation and widescreen](#frame-interpolation-and-widescreen) |
| `--no-save` | Starts with an empty save and leaves yours as it is. It does not turn off the recording: add `--no-record` for that |
| `--record FOLDER`, `--no-record`, `--replay MOVIE`, `--recover FOLDER --out NEW_FOLDER` | See [Record and replay](replay.md). You can give only one of these four. `MOVIE` is `native-movie.json` or the folder of a session |
| `--message-window` | If the session fails, shows the reason in a window too. See [Errors and logs](#errors-and-logs) |
| `--frames N` | Ends after N logic frames of the game, for a test. It does not record |
| `--fast` | Runs without waiting for real time, for a test. The sound is off |
| `--trace` | Prints the state of the controllers and each shown picture. The log of the native launcher then ends with the rate of the pictures |
| `--stop-after-pads N` | Ends a recording after N controller reads |

Only the native launcher has these options:

| Option | Effect |
|---|---|
| `--texture-pack NAME`, `--texture-pack none` | Uses this [texture pack](#texture-packs), or none, for one start |
| `--best-model` | See [Conker's most detailed model](#conkers-most-detailed-model) |
| `--replay-last` | Replays the newest finished session |

Only Python play has these options:

| Option | Effect |
|---|---|
| `--save FILE` | Keeps the save in this file. See [Your save](#your-save) |
| `--audio`, `--no-audio`, `--silent` | Turns the sound on or off. With `--fast`, add `--audio` to hear it |
| `--controllers`, `--controller N` | Lists the controllers, or chooses one |
| `--from-session FOLDER` | With `--record`: starts from the final save of a recorded session |
| `--presenter cpp`, `--presenter python` | Chooses the presenter, the program that shows the window of N64 mode. The default is the C++ one if `port/front/build.sh` built it. Use it with `--renderer software` |
| `--pipe`, `--rdp-words` | Runs RT64 in a process of its own, as a control for tests. These need the build target `conker-rt64`. `--rdp-words` sends drawing commands of a lower level |
| `--virtual KIND` | Plays with a virtual controller, for a test |

You cannot use `--save` with a replay, a recovery or `--from-session`, or `--pipe` and `--rdp-words` with
`--renderer software`. The variables that name other game programs are in [the test
page](testing.md#variables-of-the-launcher-and-for-debugging).

### How the native launcher finds the ROM

It takes the first of these files that is the US ROM, and remembers a ROM that you gave or chose:

1. The file that you give with `--rom FILE`, or as the first word after the program. A last word with an ending of the
   third item also works. On Windows, you can drop the file on the .exe
2. The ROM of the last start (`[rom] path` in [settings.ini](#the-settings-file))
3. A file of 64 MiB with the ending `.z64`, `.n64`, `.v64`, `.rom` or `.bin` in the folder of the package
4. The file that you choose in the window that opens then. A test run opens no window

If you give or choose a file that is not the US ROM, the launcher says so and asks again. If it cannot open a window, or
if the file does not exist, the start ends with the reason. If you cancel, the start ends with a text that names the
folder and the SHA-1 of the right ROM.

### The monitor

Python play always opens the game on the main monitor. The native launcher opens it on the monitor where you last had
it, or on the main monitor if that one is not connected. It keeps the name, place and size of the monitor in the file
`monitor` ([Files and folders](#files-and-folders)). The window writes the file after 2 seconds on another monitor, or
at the end.

On Linux, the name is usually the connector, for example DP-1. If you move the cable, move the game to your monitor
again. Where SDL uses Wayland directly, only a full screen window opens on the chosen monitor, because the desktop
places a normal window.

## Your save

Ordinary play continues your save. The launcher prints its path at the start:

| System | File |
|---|---|
| Linux | `~/.local/share/sloprano64/sloprano64-us.eep`. If `XDG_DATA_HOME` is set, `$XDG_DATA_HOME/sloprano64/sloprano64-us.eep` |
| Windows | `%APPDATA%\sloprano64\sloprano64-us.eep` |

The first save creates the file. It holds the three save slots, the settings of the game itself and the multiplayer
settings. Close the game before you copy, move or replace the file.

`--record`, `--fast`, `--frames` and `--virtual` start with an empty save, unless you name a file with `--save`. A
replay, a recovery and `--from-session` have a starting save of their own. None of them changes yours.

### Use a save from an emulator

The file holds the save memory (EEPROM) of the cartridge: 2,048 bytes with no header. An emulator file of another size,
for example one file for several save types, does not work.

1. Close the game and the emulator.
2. If you already have a save here, copy it to a safe place.
3. Copy the emulator's EEPROM file to the file in the table, with the name `sloprano64-us.eep`.

To keep a save in another place, start Python play with `--save FILE`. If the file does not exist, the first save
creates it.

### Go back to the older copy

`sloprano64-us.eep.bak` is the save from before the last session that changed it.

1. Close the game.
2. Copy `sloprano64-us.eep` to a safe place. It is your newest save.
3. Copy `sloprano64-us.eep.bak` over `sloprano64-us.eep`.

If you named the file with `--save`, or if a link in the folder points to it, the older copy is `FILE.sloprano64.bak`.
The launcher never changes a `FILE.bak` or `FILE.tmp` of yours. To play an older copy with `--save`, copy it to another
name first. `--save` refuses the launcher's own copies, because the launcher replaces them. The empty file `FILE.lock`
beside each save makes sure that two games do not use one save.

### Start again with an empty save

Close the game, then move or delete both `sloprano64-us.eep` and `sloprano64-us.eep.bak`. If you remove only the first
one, the next start brings the older copy back, with a message.

### If something goes wrong

The launcher writes a new file and then gives it the name of the old one, so a crash or a power loss leaves a whole
save. It writes a quarter of a second after the last part of a save. If the power fails in that time, or if you close
the game while it saves, you can lose the newest save. The one before it stays.

- If the file is missing, does not have 2,048 bytes or has only zeros, the launcher starts with the older copy and tells
  you. It renames the damaged file to `sloprano64-us.eep.damaged-DATE-TIME`, and it deletes nothing.
- If no good copy is left, the game starts with an empty save. The launcher says so at each start until you save.
- The launcher never renames a file that you named with `--save` or that a link points to. If such a file is damaged,
  the game does not start. It also does not start if the link points to a folder that does not exist, for example on a
  drive that is not connected.
- If another game uses the save, or if the launcher cannot write there, the game does not start, and the launcher gives
  the reason.
- If the disk is full, the game goes on, and the launcher tries again every 5 seconds. If the last try fails too, the
  launcher says so and ends with an error. If a recording holds this save, the message names it.
- Ctrl+C does not stop the last write. If the disk does not answer for 5 seconds, the launcher says that the save is not
  written yet. Then Ctrl+C ends the launcher without this save.

## Frame interpolation and widescreen

Both need RT64 play. You can use them alone or together, also while the game records. These options are stronger than
the saved rows of the menu, for one start.

| Option | Effect |
|---|---|
| `--interpolation` | Draws more pictures between two pictures of the game. The game itself does not change. On by default |
| `--frame-rate N` | The number of pictures each second with interpolation, from 31 to 1000. The default is 60 |
| `--frame-rate display` | A picture at every refresh of the display |
| `--widescreen` | A wider view, up to 16:9. It also changes which objects the game updates, so a scene can go a little differently. Off by default |

The game makes about 30 pictures each second. To keep the motion even, RT64 shows a picture at every 1st, 2nd, 3rd or
later refresh of the display. So the real rate divides the refresh rate of the display: 60 becomes 72 at 144 Hz and 55
at 165 Hz. A higher rate uses more of the graphics card and the processor. The log names the rate, for example
`RT64 frame rate: 60 fps. Every 4th refresh of this 240 Hz display.`

Without these options, the saved rows of [the menu](#the-menu) count. With `--pipe` and in N64 mode, there is no
interpolation and no widescreen. If you gave an option for them, or if Widescreen is on, the launcher then prints one
line about it. A replay and a recovery always use [the view of the recording](replay.md#widescreen-recordings).

## Conker's most detailed model

The game has five models of Conker and draws a simpler one when the camera is farther away. `--best-model`, or the row
"Best Conker model" of the menu, keeps the most detailed one at every distance. It needs RT64 play and changes nothing
in multiplayer. Conker's special suits do not change.

The model is part of the state of the game, and a recording cannot carry this option. So the game does not record a
session with it, also with Record sessions on. `--record`, `--replay` and `--recover` do not accept the option, and they
ignore the row. Your save works as usual.

## Anti-aliasing

RT64 play can smooth the edges of shapes in two ways, with two rows on the Video page. You can use both together. Both
change only the picture.

| Row | Effect |
|---|---|
| Multisampling (MSAA) | Tests each pixel at 2, 4 or 8 places and mixes the colors at the edges of shapes. The textures stay sharp |
| Supersampling | Draws the whole picture at 2, 3 or 4 times the resolution in each direction, then makes it smaller. It also smooths the edges inside textures, and it costs the most. At 4x, the card draws 16 times as many pixels |

RT64 draws at most 32 times the original resolution. So in a large window, supersampling uses a smaller scale of the
window first. The menu shows a multisampling choice that your card cannot draw, but you cannot select it.

RT64 play estimates the memory of the graphics card for the resolution and both rows. It leaves a quarter of the card,
and at least 1 GiB, to the desktop and other programs, but it always uses up to 2 GiB. If the estimate does not fit, it
lowers supersampling for this session only. The row keeps your choice, and a line below it names the factor that runs.
The log has a line such as `RT64 card memory: supersampling 4x chosen, 2x runs`. If the line says
`Too little card memory, even when off.`, lower Multisampling or Resolution yourself. If RT64 does not know the size of
the card, it lowers nothing.

If the game stops or the picture freezes after a change of these rows, set `msaa = off`, `supersampling = off` and
`resolution = auto` in [settings.ini](#the-settings-file) and start again.

A replay uses your choice too. N64 mode, `--pipe` and the comparisons of the tests use neither. [The RT64
page](../rt64/README.md#anti-aliasing) explains how it works.

## The menu

Escape or the Back button of the controller opens and closes the menu. The game and its sound pause. Use the arrow keys
and Enter, the D-pad and A, or the mouse. LB and RB, or Q and E, change the page. After you resume, the game ignores
each button that is still down until you release it. Quit is on the Game page and asks you to confirm. If you close the
window, the game ends at once.

| Kind of session | What Escape does |
|---|---|
| RT64 play | Opens the menu, also while ordinary play records. The recording does not hold the pause. Quit keeps the recording and your save |
| N64 mode while it records | Ends the recording and the game. There is no menu. If the recording ended because the controller disconnected or the disk is full, there is one |
| N64 mode without a recording | Opens the menu, if `port/front/build.sh` built the presenter. For this, start with `--no-record` or without a controller, or turn Record sessions off |
| `--record FOLDER` | Ends the recording and the game |
| Replay or recovery | Opens the menu, where you can pause or choose Stop replay. In RT64 play, only the keyboard and the mouse work there |
| `--pipe`, or the Python presenter | Ends the game |

"Next start" in the tables means that a change counts when you start the game again. The menu then shows "(next start)".
The other rows change at once or when the menu closes. The key is the name of the value in
[settings.ini](#the-settings-file).

### Video

N64 mode shows the rows Frame interpolation, Frame rate, Match refresh rate and Widescreen disabled.

| Row | Key in `[video]` | Default | Effect |
|---|---|---|---|
| Preset (next start) | None | | Modern sets Widescreen, Frame interpolation and Match refresh rate on, and Resolution to Auto. After another change of these rows, it shows Custom. In N64 mode, the menu shows Original and you cannot choose another preset |
| Fullscreen | `fullscreen` | On | Full screen at the size of the desktop, or a window |
| Frame interpolation (next start) | `frame_interpolation` | On | See [above](#frame-interpolation-and-widescreen) |
| Frame rate | `frame_rate` | 60 | A slider over the rates of your display. On a display without your rate, the nearest one counts. It is disabled if Match refresh rate is on, if a [modern control](controls.md#modern-controls-version-8) is on with Frame interpolation, or if the display has only one rate |
| Match refresh rate | `frame_rate_match_display` | Off | A picture at every refresh of the display |
| Widescreen (next start) | `widescreen` | Off | See [above](#frame-interpolation-and-widescreen) |
| Resolution (next start) | `resolution` | `auto` | RT64 play only. The size at which RT64 draws: `1x` to `7x` the original picture (292 × 216). Auto takes the smallest whole multiple that fills the window, and follows the window. The row also shows the lines of the picture, for example "5x (1080 lines)" |
| Multisampling (MSAA) | `msaa` | `off` | RT64 play only: `off`, `2x`, `4x`, `8x`. See [Anti-aliasing](#anti-aliasing) |
| Supersampling | `supersampling` | `off` | RT64 play only: `off`, `2x`, `3x`, `4x` |
| Best Conker model (next start) | `best_model` | Off | RT64 play with the native launcher only. See [above](#conkers-most-detailed-model) |
| Scaling | `scaling` | `fit` | N64 mode only: `fit`, or `integer` for the largest whole multiple that fits |
| Filter | `filter` | `nearest` | N64 mode only: `nearest` or `linear` |
| Renderer (next start) | `renderer` | `rt64` | N64 mode only: `rt64` or `software`. It counts only for play that does not record, because a recording uses RT64. RT64 play does not have the row: to start N64 mode, use `--original` |

### Audio

| Row | Key in `[audio]` | Default | Effect |
|---|---|---|---|
| Sound | `enabled` | On | All sound on or off. After `--no-audio`, `--silent` or `--fast`, it changes at the next start |
| Volume | `volume` | 100 | The volume of all sound, 0 to 100 |
| Music | `music` | 100 | The music |
| Effects | `effects` | 100 | The sounds of the game, with its short voice clips |
| Speech | `speech` | 100 | The long spoken lines |

A change of Music, Effects or Speech is a short fade. A replay, a recovery and `--record` play the original mix of the
game, so these three rows are disabled in a replay. With Sound off, the game still computes its sound, because the sound
can change the game a little ([Audio inputs](replay.md#audio-inputs)). `--record`, a replay and a recovery start with
the sound on, but a recording without sound stays silent.

### Controls and Camera

| Row | Key in `[input]` | Default | Effect |
|---|---|---|---|
| Rumble (next start) | `rumble` | On | Gives a Rumble Pak to each controller that can rumble when the game starts |
| Classic layout, Modern layout, Controls of each player | `[player1]` to `[player4]` | | See [Controls](controls.md#controls) |
| Invert camera left/right | `invert_camera_x` | Off | Turns the camera the other way with C left and C right. See [the camera](controls.md#the-camera-buttons) |
| Invert camera up/down | `invert_camera_y` | Off | The same for the right stick up and down in the free camera |
| Camera stick speed | `camera_stick_speed` | 100 | The speed of the free camera with the right stick, 10 to 400 percent |
| Free camera (changes gameplay) (next start) | `free_camera` | Off | See [Modern controls](controls.md#modern-controls-version-8) |
| Modern aiming (changes gameplay) (next start) | `modern_aiming` | Off | See [Modern controls](controls.md#modern-controls-version-8) |
| Aim stick speed | `look_stick_speed` | 100 | The speed of an aim with the right stick, 10 to 400 percent |
| Invert aim up/down | `look_stick_invert_y` | Off | For the right stick in an aim |
| Mouse speed | `look_mouse_speed` | 100 | The speed of the mouse in the free camera and an aim, 10 to 400 percent |
| Invert mouse up/down | `look_mouse_invert_y` | Off | For the mouse everywhere |
| Fast camera response | `fast_camera_response` | On | The native launcher only. Each extra picture shows the newest movement of your hand. It needs Frame interpolation and a modern control. If play is slow, turn it off |
| Aiming dot (next start) | `aiming_dot` | Off | A dot at the point that you aim at, for two weapons without a sight. It needs Modern aiming |

N64 mode has only Rumble, Controls of each player and Invert camera left/right. In a replay, the rows of the modern
controls are disabled.

### Game

| Row | Key | Default | Effect |
|---|---|---|---|
| Pause on focus loss | `[menu] pause_on_focus_loss` | Off | Opens the menu when you change to another window |
| Show FPS | `[menu] show_fps` | Off | RT64 play only. Two numbers in the top right corner, for example "80 fps, game 30": the pictures that the display got in the last second, and the pictures that the game made. If the second number drops, the game itself is slow |
| Sharper text | `[menu] sharp_text` | Off | RT64 play with the native launcher only. See [below](#sharper-text) |
| Record sessions (next start) | `[menu] record_sessions` | `default` | Records each session of ordinary play. `default` is off in a release, and on in a test package and in a build from source. See [Record and replay](replay.md) |
| Texture pack | `[video] texture_pack` | None | RT64 play with the native launcher only. See [below](#texture-packs) |
| Text and menus only | `[video] texture_pack_text_only` | Off | RT64 play with the native launcher only. Uses only the pictures of the pack for text, menus and other pictures on the screen |

### The settings file

The menu saves its values in `$XDG_CONFIG_HOME/sloprano64/settings.ini`, normally `~/.config/sloprano64/settings.ini`,
and on Windows in `%APPDATA%\sloprano64\settings.ini`. The first change creates the file. You can edit it while the game
is closed. A switch is `true` or `false`. An unknown value counts as the default. The native launcher also keeps the
path of your ROM there (`[rom] path`), so do not delete the file to reset a row.

In RT64 play, the native launcher reads and writes the file itself. Python play does it through the presenter
(`port/front/build.sh`). Without the presenter, RT64 play from Python play starts with the defaults, and its menu says
that it cannot save. Both accept a regular file of up to 64 KiB, and no symbolic link. If they cannot read the file,
they log the reason, use the defaults and leave the file as it is. To see the values in use, run
`port/build/front/presenter --settings`.

### Texture packs

Only the native launcher uses texture packs, and only in RT64 play. A pack for RT64 is a folder with `rt64.json`
directly in it, or one `.rtz` file. Put it into the folder `texture-packs` ([Files and folders](#files-and-folders)), or
name another folder in `CONKER_TEXTURE_PACKS`. Then choose it in the row "Texture pack".

The menu also shows a pack for N64 emulators, `NAME.htc`, as "NAME (convert)". If you choose it, the launcher makes the
folder `NAME` from it while you play, and the pack starts by itself at the end. The menu shows the percent. If you quit
or choose another pack, the conversion stops. It goes on when you choose the pack again. The next start with another
pack deletes the unfinished work. The `.htc` file does not change. A test run (`--frames`, `--fast`,
`--stop-after-pads`), a replay and a recovery convert nothing.

A pack changes only the picture, never the state of the game. These limits hold:

- If a pack or a picture is broken, the original textures stay and the log gives the reason. The menu gives it only for
  a whole pack. To try the same pack again, choose it once more.
- The game can stand still for up to 20 seconds while it opens a pack. At the start of the game, it stops the opening
  after 10 seconds.
- A pack gets the card memory that the pictures of play leave, but at least 512 MiB, or its own size if that is smaller.
  If the card has too little for both, supersampling goes down. A picture that does not fit stays original.
- "Text and menus only" needs a pack with the names of hash version 5, the newest of RT64. The menu refuses an older one
  with this choice.

To make a pack, you need the RT64 name of each texture. `CONKER_TEXTURE_LIST=FILE` writes one line for each new texture:
its name, width and height. `port/textures/names.txt` has the known names. `port/rt64/screen_names.h` holds the names
for "Text and menus only". `port/tests/test_screen_names.py` compares the two lists.

### Sharper text

Sharper text draws the letters, the speech bubbles and the words, numbers and icons of the menus with smooth edges, at 8
times the original resolution. The game makes these pictures from your ROM each time, in memory. The program holds no
picture of them. If a texture pack has the same picture, the pack wins. Some pictures stay original because a smooth
edge makes them worse (`port/rt64/original_names.h`). If the game cannot read the font, the original letters stay and
the log says why. A replay shows the new pictures too. N64 mode and the comparisons of the tests never do.

## Known picture limits and differences

- In RT64 play with interpolation, a very small effect moves at the rate of the game, not at the rate of the extra
  pictures ([Sample geometry](../rt64/README.md#sample-geometry)).
- In RT64 play, a piece of the white sky was missing in one picture of a lightning flash in the level Windy, in one test
  recording. The cause is not known.
- When a laser beam appears, the faint glow at its start can be missing for a moment. The original reads a value there
  that it never sets. The tests found this in three pictures of one multiplayer match.
- In a corner of one water room, a turn of the camera can make the original hide parts of the level, because it reads
  the wrong memory. This program reads the right data, so those parts stay in the picture
  (`port/src/asm/propboxquery.c`).

## If the controller disconnects

The game goes on without a controller on that port and shows its own message. Connect the controller again, and play
goes on. [Four controllers](controls.md#four-controllers-version-7) tells which player a controller gets. A recording of
the session can end at that moment ([Partial sessions](replay.md#partial-sessions)).

## Errors and logs

Python play prints its messages in the terminal. The packages start the native launcher with `--message-window`. If a
session fails, it then shows the reason in a window. It says if the recording is saved, and if not, it shows the options
that get it back. The window also opens if RT64 cannot start, before N64 mode begins. Close it with the mouse, the
keyboard or a touch screen, because a controller does not work there. There is no window for a recovery, a test run
(`--fast`, `--frames`, `--virtual`, `--stop-after-pads`) and a replay, except for a failed `--replay-last`.

If the game reports an error but does not end, the launcher stops it after 5 seconds. If the game hangs without an
error, the launcher waits, and you must end the game yourself.

The native launcher writes a log at each start. If the game stops by itself, it also writes a crash report,
`sloprano64-crash.txt`, into the folder of the package. If it cannot write there, it uses the folder of the logs. The
older report stays as `sloprano64-crash-old.txt`. The report and the log hold folder names, which can show the name of
your account. Read them before you give them to somebody.

## Files and folders

| What | Linux | Windows |
|---|---|---|
| Settings, ROM path | `~/.config/sloprano64/settings.ini` | `%APPDATA%\sloprano64\settings.ini` |
| Save | `~/.local/share/sloprano64/sloprano64-us.eep` | `%APPDATA%\sloprano64\sloprano64-us.eep` |
| Recordings of a package | `~/.local/share/sloprano64/play-sessions` | `%LOCALAPPDATA%\Sloprano64\play-sessions` |
| Recordings of a checkout | `port/build/play-sessions` | |
| Texture packs | `~/.local/share/sloprano64/texture-packs` | `%LOCALAPPDATA%\Sloprano64\texture-packs` |
| Logs of the native launcher | `~/.local/state/sloprano64/logs` | `%LOCALAPPDATA%\Sloprano64\logs` |
| The last monitor | `~/.local/state/sloprano64/monitor` | `%LOCALAPPDATA%\Sloprano64\monitor` |

If you set `XDG_CONFIG_HOME`, `XDG_DATA_HOME` or `XDG_STATE_HOME`, the programs use that folder in place of `~/.config`,
`~/.local/share` or `~/.local/state`. `CONKER_SESSIONS` names another folder for the recordings. The launcher never
deletes a recording.
