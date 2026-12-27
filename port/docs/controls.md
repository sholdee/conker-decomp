# Controllers, keyboard and modern controls

This page has the rules for the controllers, the keyboard and the mouse. The last two sections are for a person who
changes the code. [The menu](playing.md#controls-and-camera) has the rows and their defaults. [Record and
replay](replay.md) explains the recordings and the version numbers in the titles.

Python play (`port/tools/play`) reads one controller on port 1, with the default buttons, and it has no keyboard, no
rumble and no modern controls. The other rules on this page are for the native launcher (`sloprano64`), the launcher of
the packages.

## Controls

These are the defaults. The game reads N64 buttons, and the launcher makes them from your controller and keyboard.

| N64 input | Controller | Keyboard of player 1 |
|---|---|---|
| A, B | A, B | Space, F |
| Z | Left trigger | Left Shift |
| Start | Start (Menu) | Enter |
| L, R | Left and right shoulder | Q, E |
| C up, C down, C left, C right | Right stick | Arrow keys |
| D-pad up, down, left, right | D-pad | I, K, J, L |
| Stick up, left, down, right | Left stick | W, A, S, D |

To change them, open the menu, go to the Controls page and choose "Controls of each player". Each player has controls of
their own, and player 1 also has the keyboard and the mouse. A change counts at once. The page also has the dead zone of
the stick and "Reset to defaults". You cannot choose Escape, F11 or the Back button. The menu itself always uses the
same buttons. `--record`, a replay and a recovery use the defaults, but a recording holds the N64 buttons, so a change
of the controls never changes a replay.

### The camera buttons

C left and C right turn the camera. "Invert camera left/right" swaps them for all four players, also for the keyboard,
but only where these buttons turn the camera. Side steps, the gun of the tank and the menus keep the real button. In a
few places of the story, the same buttons turn the camera and make side steps. There the side step is right, and the
camera turns as without the row. Python play swaps the buttons everywhere.

### Classic layout and Modern layout

The two buttons are side by side on the Controls page of RT64 play. "Modern layout" sets these places at once, for all
players. Other inputs keep their places. If you moved another input to one of these places, that input gets its default
back. If a third input is in the place of that default, it gets its default back too, and so on.

| Input | Controller | Mouse of player 1 |
|---|---|---|
| R: aim, or look through Conker's eyes with no weapon in hand | Left trigger | Right button |
| Z: fire | Right trigger | Left button |
| C left, C right: turn the camera | Right stick to the left and right | |
| C up | Y | |
| C down | A press on the right stick | |
| L: skip a cutscene that you saw before, open a text | LB | |

If you gave RB and X no input of your own, they then have no function. The right stick up and down presses no C button.

"Classic layout" gives the same inputs their defaults: Z on the left trigger, L on LB, R on RB and the C buttons on the
right stick, for all players, and Z and R of player 1 on Left Shift and E. The rule for another input in one of these
places is the same. Everything else stays: your other moved inputs, the dead zone, and the settings of the camera and
the aim.

### The names in the settings file

The sections `[player1]` to `[player4]` of [settings.ini](playing.md#the-settings-file) hold the controls.
`port/front/options.cpp` has the tables.

- The keys are the N64 inputs: `a`, `b`, `z`, `start`, `l`, `r`, `c_up`, `c_down`, `c_left`, `c_right`, `d_up`,
  `d_down`, `d_left`, `d_right`, `stick_up`, `stick_down`, `stick_left`, `stick_right`.
- A value is a button (`a`, `b`, `x`, `y`, `start`, `leftstick`, `rightstick`, `leftshoulder`, `rightshoulder`, `dpup`,
  `dpdown`, `dpleft`, `dpright`), a direction of an axis (`-leftx`, `+leftx`, `-lefty`, `+lefty`, and the same for
  `rightx` and `righty`), `lefttrigger`, `righttrigger`, or `none`.
- `dead_zone` is 0, 5, 10, 12.5, 15, 20, 25 or 30 percent of the axis. The default is 12.5.
- In `[player1]`, `key_a` to `key_stick_right` hold a key name, a mouse button (`mouse_left`, `mouse_middle`,
  `mouse_right`, `mouse_x1`, `mouse_x2`), or `none`.

An axis direction presses a button beyond half of the axis. A stick direction from an axis grows from 0 at the dead zone
to 80 at the end of the axis. From a button or a key it is 0 or 80.

### The keyboard of player 1

The keyboard and the mouse buttons belong to port 1. They join at the first press of a key or mouse button that has an
N64 input, and stay joined. Then port 1 has the buttons of the controller and the keyboard together. While you hold a
key of the stick, the stick of the keyboard counts. Keys for opposite directions cancel each other. The menu and the
loss of the focus release every key.

A session that the keyboard plays alone is recorded only with a [modern control](#modern-controls-version-8). With
`--record`, RT64 play reads no keyboard, but N64 mode does.

### Four controllers (version 7)

Each controller plays one player. The launcher places them with these rules:

1. At the start, player 1 gets the controller that connected first, and the others follow in their order. On Windows,
   the order of the controllers that are there at the start is that of their XInput slots. A fifth controller waits
   until a port is free.
2. If a controller disconnects, its port stays empty, and the other players keep theirs. A controller that plays never
   changes its port.
3. If a controller connects, it takes the first empty port whose last controller was the same model.
4. If there is no such port and nobody has a controller, it takes port 1.
5. Otherwise it takes the first empty port that had no controller in this session, or else the first empty port.

So while player 2 plays, a controller of another model does not replace the one of player 1: it takes port 3. Connect a
controller of the same model. Two controllers of the same model can change ports if both disconnect.

If the controller of player 1 disconnects, a recording ends. Another player's controller can go and come, and the
recording goes on. Only the controller of player 1 opens the menu.

### Rumble Paks (version 7)

If the row Rumble is on, each controller that can rumble when the game starts gets a Rumble Pak. So connect it before
you start. The menu and the end of play stop the motors. `--record` gives no pak. A replay gives the game the paks of
the recording, and the controllers do not rumble.

### Modern controls (version 8)

"Free camera" and "Modern aiming" are rows on the Camera page. They change how the game plays, so both are off by
default, and a change counts at the next start. Only ordinary RT64 play has them. `--record`, N64 mode, strict replay
and the demo of the game never do. A session with one of them can be replayed only by the native launcher, in RT64 play.

#### Free camera

The right stick and the mouse turn the camera in every direction. The view goes the way that you push. C left and C
right keep their original directions, so C right turns the view to the left. If you give no input for 2 seconds, the
camera of the game comes back slowly while Conker walks. C down brings it back at once. The view goes from 35 degrees up
to 65 degrees down. If a wall, the ground or a ceiling is in the way, the camera comes nearer, goes higher or turns to a
free side.

There is no free camera in a room with a fixed camera, in a cutscene, on a ladder and after a death. Multiplayer levels
where C left and C right make side steps do not have it either. If the game's own camera can turn there, the right stick
still turns it the way that you push. The camera does not see characters, moving doors and things without collision.

#### Modern aiming

Hold R to aim, as always. The right stick and the mouse then turn the view, the body and the shot in the same frame,
without a delay. The limits up and down are those of the original game.

- Where the game lets Conker walk while he aims (multiplayer, and a few places of the story), the left stick walks. In
  other places it does nothing after your first look input of that aim.
- Where Conker makes side steps with a gun, the left stick makes them also without R, and the look input turns him.
- In a room with a fixed camera, a walk does not end the aim. In the original game it does.
- The look input also turns the turret and the gun of the tank.
- The aiming dot shows the point that a straight shot hits. A projectile that falls or flies slowly can hit another
  place.

#### Speeds and directions

At 100 percent, the full stick turns the free camera 200 degrees in a second, and an aim 72 degrees. If you hold it at
the left or right edge while you aim, the turn becomes faster after 0.1 seconds, up to 156 degrees in a second. Without
R, it turns a player with a gun 120 degrees. The mouse has no such boost.

"Invert camera left/right" turns the stick of the free camera too, each from its own default. No row turns an aim or the
mouse around to the left and right.

#### Effects on other rows

While the free camera or the modern aiming is on and Frame interpolation is on, play shows a picture at every refresh of
the display. So the rows Frame rate and Match refresh rate are disabled, and they keep your values. The option
`--frame-rate` still counts. The window holds the mouse only while you play: not in the title, a cutscene, a pause or
the menu.

With a modern control, a session can be recorded without a controller, and a controller can join and leave during the
recording.

## Controller timing

The game reads the controllers once for each picture that it makes. In ordinary play and in a replay in real time, it
waits before that read, so that a press reaches the screen about 7 to 10 ms sooner. It reads 4 ms, plus the longest work
after one of the last 64 reads, before it starts to draw that picture. It does the same work in the same order, so
recordings do not change. If the game falls behind, it reads at once. If 3 of 300 waits end more than 4 ms late, the
wait goes off for the rest of the session, and the log says so. To turn it off yourself, set `CONKER_LATE_PAD=0`.
`port/src/platform/cont.c` has the code.

## Rules for a change of the code

[Movie versions](replay.md#movie-versions) has the fields of the recordings, and [the test
page](testing.md#variables-of-the-launcher-and-for-debugging) has the variables.

`PORT_LIVE_PADS` holds the boot mask: a bit for each port with a controller at the start, port 1 always. With it, each
read takes four pad words in the order of the ports, and an absent port has `PORT_LIVE_PAD_ABSENT`. Without it, the game
answers port 1 alone and takes one word, as the recordings of versions 1 to 3 and 6 need.

`PORT_LIVE_PAKS` is the pak mask, inside the boot mask, and it is never 0. The game finds and drives a pak with its own
code (`osMotorInit`, `osMotorStart`, `osMotorStop`). With a pak, each read sends one byte first: bit i is the motor of
port i + 1. The launcher renews the rumble at each read for 250 ms, so a game that hangs stops it.

The window sends keys and mouse buttons on the menu channel while the menu is closed ([ADR 0022](adr/0022-front-end.md),
`front/keys.h`, `launcher/include/launcher/keyboard.h`).

The launcher sets `PORT_LIVE_LOOK` to `REVISION:FEATURES` only if a modern control is on: feature 1 is the free camera,
2 the modern aiming, 3 both. Without it, every byte between the game, the launcher and the recording is as without this
feature. With it, a record of 32 bytes follows the pad words of each read. In a recording or a replay, the game also
sends 28 bytes before the state of each read. `src/play/play_look.h` has both, and the history of the revisions.

- Each change of the rules that turn input into movement takes a new revision, in all three places:
  `PORT_LOOK_REVISION`, `look::REVISION` (`launcher/include/launcher/look.h`) and `LOOK_REVISION`
  (`oracle/native_movie.py`). A program replays only its own revision.
- These rules can use only the state that a replay also has. They never use the time of the host, the window or a
  setting that the record does not hold.
- `port_lookOwner` decides who uses the stick and the mouse: the aiming while a player aims, else the free camera. When
  this ends, the stick presses no C button until it rests. `port_lookAngle` has the speeds and the directions.
- In live play, the game takes the mouse movement from its own window at the read, not from the launcher. The window
  reads the mouse every 2 ms while it holds it. It lets the mouse go if the game reads no controller for one second or
  if the menu channel ends.

The free camera is in `src/play/play_freecam.c`, with the rules of the placement in its comments:

- The held angle changes only by look input, the C buttons and the return to the automatic camera. The place of the eye
  comes new in each picture from this angle and the room.
- The placement asks the collision of the game about 37 times in a picture, and never more than about 770 times.
  `QUESTIONS` limits each step of the search. A question near an object makes the game keep the corner points of the
  object in its heap for 3 pictures.
- A turn from look input is no camera cut for the pictures in between, up to 12 degrees for each field
  (`port_sideTurned` in `src/play/play_side.h`). A faster turn has no pictures in between, because the game did not draw
  that side of the level.

The aiming dot is in `src/play/play_reticle.c`. `PORT_LIVE_DOT=1` turns it on in ordinary play. A recording does not
name it, and a replay does not have it. It finds its point with the ray of the game, on copies of all that this ray
writes, so the state of the game does not change. `tests/test_play_reticle_scene.c` compares the memory before and after
the ray, and `LOOK_TRACE=1` of `test_side_replay` does so for each ray of a recording.

The launcher allows the row Fast camera response with `CONKER_FAST_CAMERA=1`, only in play that a person starts, with
interpolation and a modern control. [The late look](../rt64/README.md#late-look) explains it. With a modern control and
interpolation, but not in a replay or with `--frame-rate`, the launcher also gives the game `--frame-rate=display` and
sets `CONKER_EVERY_REFRESH=1`.

At 648 pixels, the smallest window without scrolling, the page Camera has no room for another row. Put a new row on
another page. `room()` in `front/tests/panel_test.cpp` measures the pages.

Without a graphics card, `test_side_replay` takes look input from the text file in `LOOK_SCRIPT`. `tests/look_script.c`
explains the file. `launcher/tests/compare_python.py` compares the readers of the two launchers.
