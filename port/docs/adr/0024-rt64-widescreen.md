---
status: accepted (2026-12-16)
---
# Widen the game view in RT64 play

Widescreen shows more of the world at the left and at the right, up to 16:9. The game itself uses the wider camera, so
it draws and updates what the player sees there. This ADR says how the camera, the software renderer and RT64 agree on
one width, and where each part of the HUD goes.

## The problem

The game draws a picture of 292 x 216 pixels, about 4:3. It leaves out each object that its camera does not see. A
renderer that only widens the finished picture shows holes at the sides. So the view of the game must become wider
before the game rejects objects.

That changes the game. A wider view decides which objects move, which effects take random numbers and when some objects
appear. So widescreen is off by default.

## The decision

- The camera of the game is wider in RT64 play. The software renderer and RT64 draw the same camera.
- Link wrappers in the play target change the view. No file under `conker/` changes for it.
- The software picture keeps its 292 x 216 pixels. In wide play it holds the wide view, narrowed. The game reads depth
  from it ([ADR 0020](0020-rt64-gpu-renderer.md)). No result of RT64 goes back to the game.
- RT64 draws the wide view with square pixels. It gets a placement for each part of the HUD, so that nothing is
  stretched.
- Interpolation ([ADR 0023](0023-rt64-matrix-interpolation.md)) is a separate choice. All four combinations work.

| Kind of run | View |
|---|---|
| RT64 play with "Widescreen" | The shape of the window at the start, 4:3 to 16:9 |
| Replay or recovery of a native movie | The shape that the movie stores |
| N64 mode, the pipe, strict replay, oracle replay, comparisons | Always the original view |

The row "Widescreen" of the menu holds the choice (`widescreen` in `[video]`). `--widescreen` and `--no-widescreen` are
stronger for one run. If Vulkan does not start, the launcher starts N64 mode without widescreen and keeps the saved
choice.

[RT64 play](../rt64.md) tells how a placement reaches RT64, and how to test and look at a wide picture.

## One horizontal scale

One number describes the width. The game and RT64 compute it with the same functions (`src/play/widescreen_math.c`).

- The shape is width divided by height of all 292 columns. The original shape is 292:216.
- K is the shape divided by 292:216. K is 1 in the original view and 4 / 3 at 16:9.
- The shape comes from the first usable window size and stays for the session. A resize or fullscreen changes only the
  resolution and the place in the window. The game always has a picture in work, so a new shape during play gives two
  buffers with different cameras.
- RT64 draws the screen at K times M in width and M in height. M is the resolution scale. A larger M never changes the
  view. The shadow map and the other images that are not the screen keep square pixels.
- K = 1 uses the original code path.

### The picture reaches the borders of the window

The game clips every view to the columns 2 to 290 of 292. If all 292 columns fill the window, a black bar of 0.7 percent
stays at each side. So the window shows only the 288 columns between them, at 4:3 too. The outer columns lie outside of
the window.

- The shape of all 292 columns is therefore 73 x width : 72 x height of the window. It goes from 292:216 for a 4:3
  window to 146:81 for a 16:9 window. The camera is 1.4 percent wider than it is without this rule (292 / 288).
- A window wider than 16:9 gets black side bars. A window narrower than 4:3 gets bars above and below.
- `wide_target` reduces the two numbers but keeps the factor 73 in the width. The factor marks the shape of a window. A
  shape from an older movie does not have it, for example 16:9, and it replays with its old bars.
- One case stays open. If 73 divides the window width of an older recording, such as 1460 x 900, the recording counts as
  new. Its picture can then move by one pair of columns.
- `wide_viewport` and `presentArea` fit the 288 columns into the window with one scale for both axes. `wideColumns` in
  `rt64/wide_present.h` takes one more pair of columns if the clip leaves a dark pixel at the border. It does so only
  for a shape with the factor 73.
- A comparison has no shape, so it shows and compares all 292 columns.

## Change the view before the game rejects objects

These wrappers in `src/play/widescreen_views.c` change the view for one to four players.

- Projection. After `guPerspectiveF` the wrapper divides element `[0][0]` by K. It does so only for the projection of a
  player view, never for the HUD or a shadow, and only once for each new result. The vertical angle and the depth stay.
  The new angle is 2 atan(K tan(old angle / 2)).
- Side planes. After `view_buildFrustumPlanes` the wrapper divides the X part of the two side planes by K and makes
  their length 1 again. Then the radius of a cylinder test keeps its unit. The top and the bottom stay.
- Slope. After `view_setFrustumSlopes` it divides the horizontal slope by K.
- Sky. A tiled sky needs more tiles in a wide view. `env_drawSky` writes them into guarded memory of the port, 1728
  vertices for each view and buffer. The game's own array holds 304 for some levels. The free camera uses this memory at
  4:3 too.

The rest of the game then follows with its own code: the culling of actors, objects, reflections and level geometry, a
spawn that waits until no player sees its place, and a swarm member that ends outside the view.

Two rules for a change of this code:

- The sun uses half of the view width, and the sprites use half of the width plus five.
- The extra full-screen view of a split screen must never be an index into an array of four players.

### Side bars for the castle tower

Before some scenes in the throne room, the camera looks at the castle tower. The castle and the sky are one flat picture
that is only wide enough for the original view. Wide play keeps the original width for this shot, with black bars at the
sides. This is the only exception.

- `wide_towerShot` is true in level 24 while a scene plays, the scene has a track for object 247, and camera track 0 is
  active. These are parts of the scenes 2, 11, 21 and 22. All 160 camera shots of level 24 were drawn from the data of
  the game at nine moments each, and only these four show an empty area.
- The rule reads the live scene for each picture and keeps no state. A skip, a restart and a pause need no extra case.
- `wide_drawSideBars` puts two fills after the last draw of the display list.

## Tell RT64 what each draw means

A display list does not say what a rectangle is for. The wrappers in `src/play/widescreen_hud.c` run while the caller
still knows the player and the point. They write a placement for each draw into the side list of the task. A placement
does not change a command, and the software renderer does not see it. Only a few wrappers change or add commands: the
sky, the tint, the circle wipe, the side bars and a dialogue box past an edge.

- World. The matrices already hold the wider view, so RT64 must not correct their width a second time.
- Fixed art. A point x with the anchor A goes to K x A + (x - A), before the resolution scale. A is an edge or the
  center of the player's view, or a projected point. All parts of one picture use the same A, so tiles stay together and
  keep their size. The clip of the view scales by itself.
- Coverage. A fade, a tint or a background covers the view to both edges. RT64 does this by itself for a rectangle that
  covers the clip of the whole picture. In a split screen, the fade and the flash of one player's view do not cover it.
  So `wide_viewFill` gives them a placement, which also clips them to the columns of this view.
- Offscreen images. They keep their own coordinates and scale.

### Proposed anchors

The code uses these anchors today. The name stays because code cites it. Left, center and right belong to the view of
each player.

| Draws | Placement |
|---|---|
| Health blocks and their debris | Left |
| Clock, water, air bubbles | Right |
| Fixed pause pose, pause counters and models | Center, as one unit |
| Multiplayer: stat digits, left bars, lap and last lap | Left |
| Multiplayer: score, name, rank, race time | Center |
| Multiplayer: held items, right bars, grenades, map, radar | Right. The dots move with their panel. The game places each map from the right edge of view 0. The placement moves it to the right edge of the view of its own player |
| Shared scoreboard, results, credits | Center, with the spacing inside kept |
| Title cards, menus of the game, slot panels, cursor | Center. The background fills to both edges |
| A line of text with its icons and shadow | The anchor of its caller. Free captions are at the center, diagnostic text at the left |
| Dialogue box of a scene | Center |
| Dialogue box of a speaker in the world | It follows the speaker. The body stays in the view and the tail stays attached |
| Moving picture strips | Center, as one composition |
| Sight, rings, gauges, crossbars | Center |
| Side panels of the sight | Left and right |
| Outer strips of the scope | They repeat their outer texel to the edge. The opening stays round |
| Aiming dot of the modern controls | Its projected point |
| World sprites and particles | Their projected center. The size stays |
| Square of an eliminated player | Center of that player's view |
| Circle wipe | See [The circle wipe](#the-circle-wipe) |
| Fades, flashes, letterbox bars, tint, echo, pause picture | The whole width of the view |
| Lens flares | Their own center, which moves with the light. Each flare stays round and keeps its size. In the view of a split screen, a flare keeps its distance from the center of the picture |
| Multiplayer overlay, soft edges of the letterbox | No placement of their own (below) |
| Shadow map | Unchanged |

The wrappers of the overlay and the letterbox give them only a name. RT64's own rule for rectangles then places them. No
test measures the place.

### The circle wipe

When a level opens, when a player dies and in four cutscenes, the game draws a black picture with a round hole. In wide
play the hole stays round and keeps its size, and the rest is black up to both edges. `wide_iris` gives the pieces of
the game a placement and puts four black fills in front of them. The side fills overlap the square around the hole by
1/256 of a column, so that rounding leaves no gap.

| Source of the hole | Place |
|---|---|
| A point of the world: the start of a level and a death | It moves away from the center by K, like a world sprite, because the game projects the point with the wide camera |
| The script of a cutscene (`gCutsceneIrisOn`) | It keeps its distance from the center, because the script gives a share of the original width |

### The red view

In two scenes the player looks through a red eye, and the sights of multiplayer are green. The game loads the finished
picture in strips and draws each strip again in the color (`screen_drawTintEffect`). It gives each tile one column and
one row more than it loaded. RT64 uses its own copy of the picture only if the texture memory holds the whole tile, so
it found no copy. The red then ended at 88 percent of the width.

In wide play, `tintTiles` gives each tile the size of its load. The rectangles have that size too, so the same texels
appear. Only the tint wrapper changes tiles.

### The tint at 4:3

At 4:3 the display list must keep the words of the game. So the repair is inside RT64 (`readsOwnPicture` and
`rectangleTexels` in `rt64/wide_present.h`).

- If RT64 finds no copy, it looks once more at the texels that the rectangle reaches, not at the tile. It does so only
  for a rectangle that reads its own picture with the point filter.
- RT64 moves the edge of a rectangle that lies within one pixel of the scissor onto the scissor. So the last strip of a
  bottom view reads one row more than its load. Above 1x, RT64 draws this row apart (`addedRow`). The other rows then
  use the copy. The added row still comes from texture memory. The original does not draw it, but the port keeps the row
  that RT64 draws.

## Movies

The view changes the game, so a movie must store it. The game sends the two numbers of its shape to the launcher at the
start, and the movie holds them as `view_aspect`. A replay passes them as `--widescreen=W:H`. The saved choice has no
effect on a replay.

A movie of the original view has no such field. A wide replay needs RT64 in the window of the game. Without it, the
replay stops before the game starts. The launcher compares the shape at the start, because the position of the player
and the last save can match at the wrong shape. [Movie versions](../replay.md#movie-versions) lists the versions.

## The steps of the work

The code cites these steps by number.

1. Play target. The strict program holds none of this code.
2. Side list and draw census. The census (`src/play/draw_census.c`) gives each rectangle, scissor and projection a role.
   A role `unknown` is an error of the tests.
3. View wrappers and sky. [Change the view](#change-the-view-before-the-game-rejects-objects).
4. Wide target and presentation. [One horizontal scale](#one-horizontal-scale).
5. HUD, cards, sprites and text. [Proposed anchors](#proposed-anchors).
6. Wipes, tint, echo and changes by the CPU. The CPU of the game changes the software picture for the lens, the grey
   screen and the mosaic. RT64 takes these changes over the whole width.
7. Lens flares at both sides. Their depth reads use the software picture. The test `widescreen_views` measures the place
   and the size of each flare.
8. Menu row and launcher options.

## Answers (2026-12-16)

1. The view gets as wide as 16:9 at most. A wider display shows the picture in the center with side bars.
2. The switch counts from the next start. The shape of the start stays through a resize and fullscreen.
3. Recording and replay use a wide view only with a movie format that stores it. That format came on 2026-12-18.

## Rejected options

- Widen only the finished picture. The game leaves out objects at the sides.
- Follow each resize with a new camera. The game can have a picture in work with the old camera.
- Fill the window without a wider camera. This cuts 1.4 percent off the top and the bottom, or stretches the picture.
- Open the clip of RT64 to all 292 columns. Sprites, fades and the tint cover only the view, so their edges show.
- Guess the role of a rectangle from its X coordinate. A moving icon has no fixed place.
- Take missing sky tiles from the drawn triangles. The game has already removed them.
- Leave out the row that RT64 adds to the tint. That changes a row of the picture at 4:3.

## Dates

- 2026-12-16: accepted, with the three answers.
- 2026-12-18: the launcher options, the movie format with the view (version 2), the side bars for the castle tower, the
  circle wipe.
- 2026-12-19: the red view and the tint at 4:3. Movie version 3 for a repair of the music timing.
- 2026-12-24: the picture reaches the borders of the window. Before, all 292 columns filled it, and K was 384 / 292 at
  16:9.
- 2026-12-26: the lens flares move with their light, and the fade and the flash of a view in a split screen reach the
  edges of the view.
