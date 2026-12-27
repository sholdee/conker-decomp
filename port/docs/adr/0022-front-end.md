---
status: accepted (2026-12-11, 2026-12-14, 2026-12-19 and 2026-12-21)
---
# Keep the menu and settings outside the game program

Strict replay must give the same game state on every machine. A local preference for a controller or renderer must
never change that result.

## Decision

The launcher and the presenters own the settings and the menu. Each presenter owns its window and draws the menu.
The launcher maps controller input before it sends it to the game. The audio helper adjusts volume after the game
produces the samples. The Music, Effects and Speech volumes act in the shadow mix of the game process, which never
writes game memory (2026-12-21, below).

The game process never reads the settings file, looks up XDG directories or listens to the menu channel.
(Changed on 2026-12-19 for the window of RT64 play, see below.)
The oracle starts the game directly. It needs neither the launcher nor a presenter.

## Decisions of 2026-12-11

The name is Sloprano 64. The menu, window title, launch flow and handling of controller disconnects count as behavior of
the platform, so version 1 can have its own.

Esc and the Back button on the controller open the menu. The menu pauses play by default. During a native recording, Esc
ends the recording. Free play continues after a disconnect. A difference of one frame at boot is accepted when no
controller answers. Native recordings need not survive a disconnect.

The XDG directory is `sloprano64`. The archive is `sloprano64-us.o2r`
([ADR 0004](0004-asset-archive-holds-original-form.md), which the code does not have yet). The O2R archive uses a ZIP
container with a layout specific to the port. Its stamp records the SHA-1 of the ROM and the layout version. It holds
each file in its packed form and the rest of the ROM image. This lets both inputs use the same replay code. Free play
accepts a modified archive with a notice. Strict replay and native recording, replay and recovery refuse it.

The build fetches ImGui at a pinned commit. The file dialog uses the XDG portal without GTK. The AppImage targets
desktop Linux and SteamOS. The first Windows package uses ZIP. Note of 2026-12-25: the packages hold a C++ launcher
([the native launcher](../../launcher/README.md)) and no Python.

## Decisions of 2026-12-14

RT64 is the default for play. This replaces the play default in [ADR 0018](0018-play-renderers.md).
The settings menu offers N64 mode, the software renderer at the original 292 × 216 resolution.
A renderer change takes effect at the next start.
If RT64 cannot start, the player is told, and play starts in N64 mode.
Strict replay, the replay checks and the attract checks always use the software renderer regardless of the settings.

The title names the renderer in use. N64 mode shows `Sloprano 64 - N64 mode`. RT64 shows
`Sloprano 64 - <graphics API>`, which on Linux is `Sloprano 64 - Vulkan`.

## Decisions of 2026-12-19

RT64 play draws its window inside the game process, so its menu is there too. The rules are:

1. Only the launcher changes the settings file. It does this through the presenter program. The window never opens
   the file. It gets the values from the launcher and sends each change back.
2. The RT64 library can use the menu channel. The code of the game and of its host cannot. A recording, a replay and
   the oracle give the same game state with and without the menu.
3. The menu also opens during the automatic recording of ordinary play. The launcher holds the game at a controller
   read, so the recording has no sample for the pause. With `--record`, Esc ends the recording.
4. Interpolation and widescreen change at the next start, and the menu says so. The menu of N64 mode shows both as
   disabled. Since 2026-12-22, a row of `Process::Renderer` (port/front/options.h), today Frame rate, Match
   refresh rate, Supersampling and Multisampling (MSAA), changes at once. The window sends `set KEY=VALUE` as for any
   row, and RT64 takes the menu's values when the menu has closed and RT64 is idle, before the game goes on.
5. Ordinary play uses the saved Sound choice, also while it records. The options `--audio` and `--no-audio` are
   stronger. In version 1 the menu of RT64 play has a Sound row and no Renderer row. Since 2026-12-22, the game's sound
   path and the sound helper always run, unless `--no-audio`, `--silent` or `--fast` stop them. Sound off is a mute in
   the helper (`CONKER_AUDIO_MUTED=1` at its start, then `mute` and `unmute`), so the row changes at once in both play
   modes. Without the helper the launcher sets `CONKER_NEXT_START=audio.enabled` for the window, and the row says "(next
   start)".

On the menu channel, each message is one line of text:

| From the window | Meaning |
|---|---|
| `open`, `close` | The menu wants to open, or it closed. |
| `set input.invert_camera_x=true` or `false` | Swap C left and C right from the next controller read on, in the play that inverts: not in a replay or a recovery. In N64 mode the menu saved the file itself. |
| `quit`, `stop` | End the game, or the replay. |
| `volume N` | Change the volume now (N64 mode, which saves the file itself). |
| `mix M E S` | Change the Music, Effects and Speech volumes now (N64 mode). |
| `set audio.enabled=true` or `false` | Turn the sound on or off now. In N64 mode the menu saved the file itself. The launcher sends `unmute` or `mute` to the sound helper. |
| `set KEY=VALUE` | Change and save a setting (RT64 play), for example `set video.widescreen=true`. `set audio.volume=N` also changes the volume at once. In N64 mode the window sends only `set playerN.KEY=VALUE`, a change of the controls that it saved itself. |
| `key CODE 1`, `key CODE 0` | Player 1 pressed or released a key: its SDL scancode. Only while the menu is closed, never in a replay, never Escape, F11 or Alt+Enter (`front/keys.h`). |
| `mouse BUTTON 1`, `mouse BUTTON 0` | The same for a mouse button: its SDL button number. |
| `keys clear` | The window lost the focus: every key is up. |

| From the launcher | Meaning |
|---|---|
| `back` | The player pressed Back on the controller of port 1. While the menu opens or closes, the window ignores it, and the next press works again. |
| `set KEY=VALUE` | A saved value. The launcher sends all of them at the start (RT64 play). For a row that changes at once, a launcher option of this run (`--frame-rate`) gives the value in place of the saved one. With the sound helper, `audio.enabled` is the sound of the start: `true` after `--audio`, in a replay and with `--record`. If the sound helper runs without the volume channel (a replay, a recovery, `--record`, `--frames`), `audio.music`, `audio.effects` and `audio.speech` are 100. |
| `held` | The game waits at a controller read. The menu can open (RT64 play), and it takes the buttons of `pad` from now on (both menus). |
| `pad BITS` | The pressed buttons A, B, the left and right shoulders (they change the page of the menu) and the D-pad of the controller of port 1, as SDL button numbers in hexadecimal bits. Only during the pause. The first one comes before `held`, so a button that is already down does nothing in the menu. The menu of N64 mode also takes these buttons and reads no controller of its own, because the first controller that SDL lists in the presenter can be another player's. In a replay, and without the launcher, the presenter reads its first controller itself. |
| `saved`, `unsaved` | The result of the last changes (RT64 play). |

The window never waits for room in the channel. The launcher reads nothing while the game hangs, and on Linux the
channel then holds about 280 messages. After that, a key or a mouse button is lost, and `keys clear` follows when there
is room. Every other message goes later, in its order.

`tools/frontcheck.py` searches the RT64 library for the settings file and the game for the menu channel.

The native launcher keeps the state of the keys, clears it when the menu opens, and adds it to port 1's controller
word (`launcher/include/launcher/keyboard.h` states the rule). Python play takes these messages and leaves them.
With an explicit `--record`, RT64 play has no menu channel, so it reads controllers only. The presenter of N64 mode
always has its channel, so there the keyboard plays also with `--record`.

The controls are rows of the settings table in `[player1]` to `[player4]`, on a page of their own in
the menu. The native launcher maps with them (`launcher/include/launcher/controls.h`) and applies a change from the
menu at once. Python play keeps the fixed map and takes these messages and leaves them.

The Rumble setting and the modern controls (below) are the settings that reach the game. The launcher gives a Rumble Pak
to each controller that can rumble when the game starts, if the setting is on, as the pak mask `PORT_LIVE_PAKS`. It is a
fact about the controllers, as the boot mask `PORT_LIVE_PADS` is. A version 7 movie stores it, so a replay has the
recorded paks whatever the setting is now, and a strict replay hides it, as every `PORT_LIVE_` name. `--record` gives no
pak. The motors come back to the launcher on the pad channel, one byte before each controller read.

The modern controls reach the game in the same way. The launcher sets `PORT_LIVE_LOOK` only if one of them is on, in
ordinary RT64 play. A version 8 movie stores it, so a replay has the recorded controls whatever the settings are now,
and a strict replay hides it. The speeds go in the record after the pad words of each read, so a change in the menu
applies at the next read, and the movie has it at that read. The movement of the mouse does not use the menu channel:
the game takes it from its own window (`rt64/live_mouse.h`).

If the launcher is gone, RT64 play goes on without a menu. After any other error of the menu channel, the window closes
its end and play ends, because the launcher can hold the game for a menu that cannot come. The launcher sends `held`
again for 5 seconds if the channel is full, and then play ends too.
If a save fails, the menu says so. The launcher tries the change again at the next change and at the end of play.

## Decision of 2026-12-21: Music, Effects and Speech

The menu gets Music, Effects and Speech sliders, from 0 to 100, beside Volume. Their keys are `audio.music`,
`audio.effects` and `audio.speech`, and each is 100 by default. Volume stays in the audio helper. The three new volumes
act on parts of the game's mix, so they act in the game process, in the shadow mix (`src/audio/mixshadow.c`):

- The shadow mix is a second audio mixer. It runs each command of an audio task just before the real mixer runs it.
  It has its own DMEM and its own copy of each piece of RAM that the command reads or writes.
- Before each envelope command, the shadow scales the voice's input by the volume of the voice's kind. Speech is the
  voice of the MP3 stream (`gStreamVoice`), also a stream that music starts. Effects are the voices of the sound
  player's sound records. Music is every other voice. `src/audio/mixtags.c` finds the kinds and only reads game memory.
- The live bridge sends the shadow's audio buffer to the audio helper in place of the game's buffer, with the same
  size. The audio manager plays the buffer of a task after the next task ran (`audiomgr.c`). So the shadow keeps its
  copy of each task's output until that buffer plays, also when the shadow stops in the meantime.
- The real mixer (`src/audio/audiomixer.c`) does not change, and its buffers stay in game memory. At 100, 100 and 100
  the shadow mixer does not run. While the volume channel is open, the shadow still reads the voice lists and the task's
  commands in each task, and only reads them. So a voice that the sound player steals before a volume change keeps the
  kind of its old sound.

The launcher sends the volumes to the game on the volume channel, `PORT_LIVE_MIX_FD`. It is a channel of messages, like
the menu channel. Each message is the three volumes in percent: `MUSIC EFFECTS SPEECH`, for example `50 30 0`. The
launcher sends the saved volumes once after the game starts, if one of them is not 100. It then sends each change from
the menu (`mix M E S` in N64 mode, `set audio.music=N` and the like in RT64 play). A send never waits. The game reads
the channel only at the start of an audio task, and it runs none while its menu is open, so a long slider move can fill
the channel. The launcher then keeps only the latest volumes and sends them at a later pad boundary. The game ignores a
message that is not three numbers from 0 to 100, and it skips an empty message. A change moves over 736 samples (one
task of four frames), counted across the frames and the tasks, so that it does not click. A voice that the sound player
steals keeps the volume of its old sound until the new sound starts. So does a voice that a player frees and another
player takes again in the same frame. When all three volumes are back at 100, the game's reverb and filter history still
differ from the shadow's, because the game's built up at the full volumes. So the shadow runs on, and the sound moves
from the shadow's output to the game's over 4416 samples (200 ms). Then the shadow stops. A volume below 100 during this
move turns it back to the shadow's output by the end of the new 736-sample ramp.

The channel cannot reach compared state:

1. Its only reader is the shadow mix. The shadow writes its own memory and the bytes that the live bridge sends. It
   never writes game memory, and the game never reads the shadow's buffers.
2. The launchers open the channel in ordinary play only, also while it records by default. A replay, a recovery,
   `--record` and a run with `--frames` never get it, and the menu of a replay shows the three rows disabled.
   `launcher/play/tests/compare_play.py` checks this for both launchers. The automatic recording of ordinary play
   does not depend on the volumes: the shadow writes no game memory, and the heard buffer has the size of the game's
   buffer, so the audio helper's "ahead" byte, which feeds back into a native movie, sees the same sizes.
3. The oracle, the replay checks, `rt64gate.py` and the attract checks start the game without the launcher. They do
   not name the channel (`tests/test_mixchannel.py`), and `host_getenv` hides it in every replay of the oracle
   (`tests/test_oracleenv.c`).

`PORT_ORACLE_MIX=M,E,S[,force]` turns the shadow on in a strict replay, for the shadow's own evidence only. With
`PORT_ORACLE_MIX_OUT` and `PORT_ORACLE_MIX_REAL` it also writes the heard buffers and the game's buffers. No check sets
it. Strict replays with the shadow on showed that the recordings and the AV journal stay byte-identical.
