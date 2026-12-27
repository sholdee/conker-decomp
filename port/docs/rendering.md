# The software picture

The port draws the display lists of the game in two ways.

- The software renderer (`port/src/picture`) draws into the game's memory, as the N64 did. N64 mode and the checks show
  and compare its picture.
- RT64 draws the picture of RT64 play on the graphics card ([RT64](../rt64/README.md), [RT64 play](rt64.md)).

The game also reads parts of the software picture. So the software renderer runs in RT64 play too. This page is about
that case and about the threads of the software renderer.

## What RT64 play leaves out

In RT64 play the player sees the picture of RT64, and the game reads only the depth of the software picture. So the
program draws the depth and the coverage (how much of a pixel a face fills), and leaves out each color that nobody
reads. `port/src/picture/need_only.h` holds these rules.

### Pictures that stay full

Some pictures of RT64 play need the color:

- while the game is paused or asks for the pause
- with a screen effect: lens, grey screen or mosaic
- in a cutscene that can start the grey screen or the mosaic
- if the display list reads a framebuffer, uses the frame copy (tint, frame echo) or uses the carried memory color
- if the display list draws into both framebuffers or into none of them
- if it draws into a target that the task before left and that is not one of the two framebuffers
- if it draws with a depth image that is not the one of the game

These programs and runs draw every picture in full: N64 mode, the strict program, an oracle replay, a comparison with
RT64, an AV capture, and a run with `PORT_PICTURE_HASH` or `PORT_LIVE_VIDEO_FD`.

### How a missing color comes back

A picture without color keeps an older color in the game's memory. A part of it can stay visible in the next picture,
where that one paints nothing or blends. So the color must be available later.

1. Before each task without color, the program copies all that the task reads. It keeps three copies of about 9 MB each
   (`port/src/picture/redraw.h`).
2. Before a full picture or a screen effect needs the color, the software renderer draws the task again from its copy.
3. The redraw must end as its task did: the same noise word, answers and last command. If it does not, the task is drawn
   a second time from the same copy, with each pixel. The log says so, and each later picture is full.

A redraw leaves out the pixels outside the box of the lost ones. It does so only if no other draw of the task can depend
on them (`redraw.h`, "The clip").

Each copy needs 4 GB of addresses, but only a small part has memory. If the system does not give these addresses, each
picture is full.

If the CPU of the game changes a part of a picture without color, or if such a task loads a framebuffer, the log says so
once. The comment at the top of `need_only.h` lists the known limits.

### Compare and test

| Setting or test | Use |
|---|---|
| `CONKER_FULL_PICTURE=1` | Play draws every picture in full |
| `CONKER_FULL_PICTURE=0` | An oracle replay of the RT64 program leaves out the color too. It works only with a test library in place of RT64, because the real one needs a comparison for a replay |
| `CONKER_LIVE_COMPARE=FOLDER` | A [comparison](../rt64/README.md#frame-comparison) writes its measurements into this folder. It needs the color, so the game stops with an error if `CONKER_FULL_PICTURE=0` is set too |
| `PORT_NEED_GUARD` | The test programs compare each redraw with the first draw |
| `test_play_need random SEED STEPS` | Draws random tasks both ways |
| `test_play_need boxes SEED STEPS` | Draws each random task again with random boxes and without a box. Both must leave the same |

Two tables count the places that these rules depend on. `port/tests/framebuffer_uses.tsv` lists the lines that name a
framebuffer. `port/tests/picture_reads.tsv` counts the accesses of the software picture to the memory of the game. If a
change adds a line or an access, read the rules in `need_only.h` and `redraw.h` before you change the table.

## Threads

`PORT_RASTER_THREADS=N` (1 to 16, default 1) lets up to N threads draw the rows of one large triangle
(`port/src/picture/raster_threads.h`). The pictures, the STATE records and the stale-memory marks are the same for every
N.

The threads wait actively for a short time before they sleep. So the option uses more CPU time for less wall time. Use
it for a single replay on an idle machine. If many games run at once, as in the gates, leave it at 1.

A triangle stays on one thread if one of its rows can read what another row left (`bandable` in
`port/src/picture/raster.c`). These draws do that:

- noise dither
- the carried memory color
- the combined color in the first cycle of the color combiner
- a texture sample that marks unknown bytes
- the 8-bit target
- a development replay
- a draw mode that nobody measured on the reference emulator
- a clip that is wider than a row of the image
- a depth image that overlaps the color image

The CTest `picture_raster_table` draws every case of the table with 1 and with 2 to 4 threads. It compares the images
and the callbacks.
