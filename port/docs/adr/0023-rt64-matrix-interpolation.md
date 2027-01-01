---
status: accepted (2026-12-16)
---
# Interpolate matrices between US game pictures in RT64 play

RT64 play draws more pictures than the game makes. An in-between picture shows the camera and the objects between their
places in two pictures of the game. This ADR says how the port finds the two places, when it does not move an object,
and when each picture appears.

## The problem

The game makes about 30 pictures per second. A display shows 60 or more. So the camera and the objects move in visible
steps. The game keeps its own rate. It counts time in fields: a field is 1/60 of a second, the time of one picture of
the original video signal.

## The decision

- RT64 draws the in-between pictures from two pictures that the game already made. It never predicts the next one. The
  cost is some display latency and more work for the graphics card.
- The game does not notice it. There is no extra controller read, game step, sound or message, and no in-between picture
  reaches the memory of the game. No file under `conker/` changes for it.
- The software renderer still draws each task into the game's memory ([ADR 0020](0020-rt64-gpu-renderer.md)). A task is
  one display list that the game sends to be drawn.
- If the port cannot prove that two draws are the same object, the object holds. Hold means that each in-between picture
  uses the value of the current picture. A wrong hold costs one step of motion. A wrong pair pulls an object across the
  picture.
- Interpolation is on by default in RT64 play. Widescreen is a separate choice ([ADR 0024](0024-rt64-widescreen.md)),
  and all four combinations work.

[The RT64 renderer](../../rt64/README.md#matrix-groups-and-cuts) has the logs, the tests and the measurements. [RT64
play](../rt64.md) tells how the display lists reach RT64.

## Where it runs

| Kind of run | Interpolation |
|---|---|
| RT64 play, also a recording, a replay or a recovery of play | On, unless the player turns it off |
| N64 mode, the pipe to a second process (`--pipe`) | Never |
| Strict replay, oracle replay, attract checks, comparisons | Never |

- The row "Frame interpolation" of the menu holds the choice (`frame_interpolation` in `[video]`). It counts from the
  next start. `--interpolation` and `--no-interpolation` are stronger for one run, and the launcher does not save them.
- The name of the key is not `interpolation`. Early files can hold that name with a value that no player chose, so the
  program ignores it.
- The game program has no default. It draws in-between pictures only with the argument `--interpolation`, and it ignores
  this argument in the environments of the checks (`src/play/play_graphics.c`).
- A native movie does not store the choice, because it does not change the game.
- The code that observes the game is in a play target of its own in `CMakeLists.txt`. The strict program does not
  contain it.

## One side list per graphics task

RT64 sees only a display list. It does not know which object a matrix belongs to. So the game thread writes a side list
for each task (`rt64/side_list.h`).

1. Link wrappers in `src/play` observe the calls of the game that make, move and draw objects. When the game sends a
   task, they save the camera, the layout and the owners of the live matrices.
2. The software renderer walks the display list with all its calls and makes one flat list. For each matrix command it
   records the original address before the copy, and the index in the flat list.
3. The records freeze with the task. No thread of the renderer follows a pointer into the memory of the game.

A linker wrapper does not see a call inside the file that defines the function. Such a draw gets its owner from the
command span, the bound memory segment and the called part of the model. If the owner stays unknown, the draw holds, and
the log gives the reason.

## Which matrices belong together

`src/play/play_groups.c` compares the matrices of two shown pictures and gives equal ones the same number. RT64 moves
the pairs with the same number.

- The key of a matrix has the level, the lifetimes of the object and of its memory, the player, the viewport, the pass,
  the parent, the model, the part and the bone. All fields must be equal. A hash alone never decides.
- An address, a matrix value, the draw order or the number of the draw buffer does not name an object. The game uses
  slots, blocks and numbers again.
- Number 0 skips every component, so the draw holds. A new number starts a new history.
- Repeated uses of one model pair in their order. Repeated setups of one camera share the first projection. Two draws
  with the same key and different matrices hold.
- History moves on only when the display shows the expected buffer. A task without a new picture does not count.

| Object | Rule |
|---|---|
| World camera | One camera for each player and shot, with shake and roll. The lens (field of view) moves apart from the rotation |
| Sky | Only its rotation moves. The combined matrix must split into the rotation and the known lens. If it does not, the sky holds. The gradient, the star field and the background fills hold |
| Level geometry | It does not move. It follows the camera |
| Actor | Each bone is a pair by its place in the model. If only the detail level changes and the skeleton stays the same, the bones still pair. If a shown part has no partner in that picture, the actor and its children hold. Without a change of the detail level, only the new part holds |
| Attachment | It follows its owner, and its key holds the chain of parents |
| Object of the level, effect, particle with a model | The key has the lifetime of its memory block and its part |
| Reflection | The key has the mirror. It never pairs with the direct draw. If the height of a level mirror changes by more than 8 units per field, or if the handedness changes, it holds |
| Flat shadow | It belongs to its owner and the floor. If the floor changes, it holds |
| Real-time shadow | RT64 draws the silhouette again for each in-between picture, so the shadow moves with the bones. The light and the ground keep the current value. It holds in split screen, if the actor stands or holds, if a new light draws the actor, or if the feet move more than 12 of the 64 texels |
| Afterimage, HUD, fixed screen art | They hold. They move at the rate of the game |

## Cuts and teleports

A cut starts a new history. The picture after a cut shows the new place at once.

These events cut the whole view:

- the first picture, a black picture, a pause and its end
- a new level, layout, viewport or player
- a camera reset, a new camera mode or target, the snap flag or the snap timer of the camera
- a scene that starts, ends, restarts, jumps in time or changes its camera track
- a free camera that goes to the other side of a wall
- a missing task, or a gap of 0 or more than 6 fields

These events cut one object and all that hangs on it: a spawn, a removal, a slot swap, a new model or parent, a
teleport, and a picture in which it was not visible.

A scene can also put an object at another place with two neighbor keys one tick apart. The game never shows a place
between them. The object holds if it goes more than 32 units and at least 8 times as far as in the picture before
(`sceneSteps` in `src/play/play_ranges.c`). The second limit keeps a step that is part of a fast movement.

Limits catch the jumps that no event marks. All of them are per field:

| Value | Limit |
|---|---|
| Way of the eye | 64 units |
| Turn of the view, each of the three axes | 12 degrees |
| Lens | 1.25 degrees |
| Way of an object | 64 units |
| Turn of an actor | 22.5 degrees |

The limit for the way of the eye does not count the part that the look input explains, if this input is at most 12
degrees per field. The limit for the turn counts the whole turn, also with the look input (`cameraCut` in
`src/play/play_groups.c`).

[Motion limits](../../rt64/README.md#motion-limits) has the measurements behind them.

## How RT64 draws an intermediate picture

An in-between picture has a weight between 0 and 1. Weight 0 is the previous picture of the game, and weight 1 is the
current one.

- RT64 walks the current task again with moved matrices. The vertices, colors and textures are those of the current
  picture.
- A matrix splits into place, rotation and scale. The rotation takes the short way. The eye of the camera moves on a
  straight line.
- A matrix that has no inverse, or a change of handedness, holds. The game hides a bone with zeros in the 3x3 part of
  its matrix. If the bone is hidden in both pictures, only its place moves, because faces of other bones can end in it.
- The walk computes the clipping, the corners and the depth of each face again from the original triangles. It never
  uses the clipped faces of the current picture. A face that the current picture clips away can be visible in between.
- Weight 1 uses the exact matrices of the game.
- The result goes to targets of its own. It never changes the picture that later tasks read.
- If a walk fails or is too late, the complete current picture stays. A picture never misses single draws.

### World sprites

Bees, dust, smoke and sparkles are rectangles. The CPU of the game computes their place on the screen, so no matrix
moves them.

- `src/play/play_sprites.c` records the world position, the size rule and the owner of each draw. `rt64/sprite_rule.h`
  holds the steps from the position to the commands. The game side computes the commands with these steps, and they must
  equal those of the game. The renderer computes them again with its own camera, and the edges must agree within one N64
  pixel. If not, the sprite holds.
- A pair needs the same owner, the same kind of draw, the same view and a step of at most 64 units per field.
- A sprite without a pair keeps its place in the world and follows the camera. After a camera cut it holds.
- The animation frame, the color and the draw order are those of the current picture. The place stays on whole N64
  pixels, so a sprite does not shake against the pictures of the game.

### Corner points

Ropes, small quads and trails have no matrix that moves. The CPU writes their corner points in world space.

- `src/play/play_points.c` records these vertex loads. A load counts only if the final list holds it one time, unchanged
  and in order. `rt64/conker/rt64_conker_points.h` computes the corners of an in-between picture.
- A rope end that is tied to a bone follows the bone of the in-between picture. The difference fades to nothing at the
  other end. If the model holds, the end holds with it.
- A quad that turns by more than 45 degrees, or has a side that turns around, keeps its form and moves with its center.
- A new row of a trail comes out of the old first row. The code moves the trails with the draw functions 1, 5, 8, 10,
  11, 13 and 16. Other trails and lightning hold.
- An object holds if it is new, if it changes its form, if a corner moves more than 64 units per field, after a camera
  cut and in a pause. If an object draws two times in one view, the second draw holds.

### Sliding textures

The game moves the texture of a stream or a waterfall with the place of its tile. A tile is the part of the texture
memory that a draw reads.

- `src/play/play_slides.c` finds the same draw in the previous picture. The object, the place in a fixed list, the
  texture bytes, the size and the wrap must be equal.
- The step takes the short way around the period of the texture. It must be at most 4 texels per field and less than a
  quarter of the period. A step of more than one texel must continue the movement of the picture before.
- A film is a texture that shows another picture each time. It moves only if its pattern does not move by itself. The
  code measures this: the new picture must fit the old one clearly better at the same place than one texel beside it (at
  most 3/4 of the difference), and equally well on both sides (within 1/8). The film must have 16 colors, at most 64 x
  64 texels, and be the only such draw in both pictures. All other films hold.
- A draw of two cycles names two tiles. The second one counts only if the color combiner reads it.
- RT64 adds the step to the texture coordinates in the shader. The texture memory, its hash and a texture pack picture
  stay the same.
- A texture holds if it is new, in rectangles, after a camera cut, in a pause, and if its image comes from the screen.

### Pictures that read a picture

Two effects read an image that the renderer drew: the frame echo, which mixes in the picture before, and the tint, which
draws the picture again in red or green. `rt64/feedback.h` knows the exact form of these two. A task with any other such
read holds, for example the blur of a pause.

- Game picture n is `(1-a) W(n) + a C(n-1)`. W is the drawn scene, C the copy of a picture, and a the strength. At
  weight t, an in-between picture is `(1-a) W(t) + a ((1-t) C(n-2) + t C(n-1))`. At t = 0 and t = 1 this equals the
  pictures of the game. With C(n-1) alone, the trail changes its strength 30 times per second.
- An in-between picture never writes the copy. So the trail does not depend on the frame rate or on a late picture.
- RT64 makes everything that the effect needs before the picture starts. If something is missing or does not fit into
  the memory of the card, the effect holds until it ends, and the log has one line.
- The echo also holds in its first two pictures, because its new copy counts as a write of the CPU. Both effects hold
  after a camera cut. An echo holds if it reads a copy that the same task wrote.

## Two clocks

The game counts fields, and the display counts refreshes. The clock of the renderer joins them
(`rt64/conker/rt64_conker_clock.h`). [Display timing](../../rt64/README.md#display-timing) has the details.

- RT64 waits for the second picture of a pair. The number of fields between the two pictures is then known.
- The clock keeps the fraction that remains after an interval. At 120 Hz and a gap of two fields, the weights are 1/4,
  1/2, 3/4 and 1. At 144 Hz the fraction carries over to the next interval.
- The same picture for more fields makes its interval longer.
- A late in-between picture is left out. In a slow scene, where one after the other is late, late ones show, or no
  in-between picture would be left. If each refresh has a picture, a late one that shows takes the place of the next
  one. The picture of the game always stays complete for later reads, also when no refresh falls on it.
- A resize, a new display rate, an unknown display rate or one out of range, or a long gap restarts the clock and shows
  the current picture.
- The clock counts with a whole refresh rate, but a display of "240 Hz" can really run at 239.89 Hz. Then the two drift, and
  pictures are lost in bursts. On Windows, RT64 measures the refreshes and moves the time of each in-between picture by less than one
  refresh. The times of the game and of its sound do not change. So once in each round of the drift, one refresh shows a picture
  twice or leaves one out. Without regular refreshes, for example with variable refresh, the whole rate counts as before. Linux has
  no measurement, because only single pictures were lost there.

### The frame rate setting

- RT64 shows a picture on every k-th refresh of the display. So the steps are even, with and without variable refresh.
- k is the number whose real rate, refresh / k, lies nearest to the chosen rate. Only real rates above 30 count. At an
  equal distance the higher rate wins (`front/frame_rate.h`). At 240 Hz a choice of 60 gives k = 4. At 144 Hz it gives
  72 pictures per second.
- The default is 60 with "Match refresh rate" off (`frame_rate`, 31 to 1000, and `frame_rate_match_display`).
  `--frame-rate N` or `--frame-rate display` is stronger for one run.
- Both rows of the menu change play when the menu closes.
- A free rate on a display with variable refresh was put off until after version 1. The code does not have it.
- With a modern control, play outside a replay shows every refresh, whatever the saved rate is, because the view must
  follow the hand. `--frame-rate` still counts then ([modern controls](../controls.md#modern-controls-version-8)).

[The late look](../../rt64/README.md#late-look) turns the camera of an in-between picture by newer input. It uses the
same pictures and the same clock.

## The steps of the work

The code cites these steps by number. All are done.

1. In-process renderer. RT64 runs in the process of the game and presents through its own swap chain.
2. Play target and settings. The strict program holds none of this code, and the checks refuse the option.
3. Side lists. Each matrix load has an owner or a reason why it has none.
4. Groups and cuts. [Which matrices belong together](#which-matrices-belong-together) and [Cuts and
   teleports](#cuts-and-teleports).
5. Geometry of a sample. [How RT64 draws an intermediate picture](#how-rt64-draws-an-intermediate-picture). A sample is
   one in-between picture.
6. Queues and pacing. [Two clocks](#two-clocks).
7. On by default. Interpolation starts on in RT64 play. A file that a player saved with `false` keeps it off.

## Answers (2026-12-16)

The four questions of this ADR have these answers. The code cites them by number.

1. The switch counts from the next start. The frame rate setting of 2026-12-19 replaced the second part of this answer,
   which was "follow the display rate, no manual rate".
2. RT64 waits for the second picture of a pair and skips late in-between pictures. The change of 2026-12-26 replaced a
   part of this answer: in a slow scene, late ones show ([Two clocks](#two-clocks)).
3. HUD animation and saved effects stay at the rate of the game. Sprites that the CPU places also did so in version 1.
   They move now ([World sprites](#world-sprites)).
4. If motion is unclear, or if a draw reads an earlier picture, the renderer shows the current picture and logs the
   reason. The one exception is the exact form of the two effects in [Pictures that read a
   picture](#pictures-that-read-a-picture).

## Rejected options

- Pair by address, matrix value, draw order or buffer number. The game uses each of them again for another object.
- RT64's automatic matching. It can join two shots across a cut, and it can reuse one projection for a whole scene.
- Tags in the display list of the game. They change the list, its size limits and the software renderer.
- Move only the final corners of the current picture. At another pose, the clipped faces and the depth of small faces
  and decals are then wrong.
- Interpolate vertices, colors and tiles of all draws. Only corner points and sliding textures move, each with a proof
  for the draw.
- A list of names for films that can move. The code measures the pattern, so no list can be out of date.

## Dates

- 2026-12-16: accepted, with the four answers.
- 2026-12-18: the launcher options, the key `frame_interpolation`. After that, on by default (step 7).
- 2026-12-19: the frame rate setting. It replaced a part of answer 1.
- 2026-12-22: a new frame rate counts when the menu closes, not at the next start.
- 2026-12-23: in-between pictures of the frame echo and the tint. Before, these tasks held.
- After version 1: world sprites, corner points and sliding textures move. Before, they held.
