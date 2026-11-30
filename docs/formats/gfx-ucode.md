# The graphics microcodes

The game draws with Rare's own versions of the F3DEX2 microcode. They are in the ROM, not in the
decomp's C. This file says what they do where they differ from stock F3DEX2, and how that was found:
by running them. The viewer runs a microcode from the user's ROM on its RSP interpreter, gives it the
display list of a model and the state the game's draw code sets up, and compares the output with what
its own display-list interpreter computes. Paths in backticks are relative to `conker/` unless they
start with `viewer/`. "ucode 0x1234" is an IMEM address in microcode 0.

Code: `viewer/wasm/gfx/host.c` and `viewer/wasm/rsp/` (the machine), `viewer/src/gfxrsp/` (task setup,
replay, RDP decoder, comparison), `viewer/src/n64/vertexlight.ts` and `viewer/src/n64/clip.ts` (the rules
that came out of it).
Tests: `viewer/test/gfxucode.test.ts`. Sweep: `viewer/scripts/gfx-ucode.ts`.

## The eight microcodes

`gUcodeRomTable` (`src/game/Cutscene/Sequence/sequence.c`) lists eight. Offsets are from
`ucode_ROM_START`. The name is the one in the microcode's ID string (DMEM 0x138, "RSP Gfx ucode
F3DEX.NoN   fifo 2.08  Yoshitaka Yasumoto 1999 Nintendo.").

| index | name | text | data | drawn with it |
|---|---|---|---|---|
| 0 | `F3DEX.NoN` | 0x4560, 0x1510 bytes | 0x10460 | actors, attachments, world objects, effects |
| 1 | `F3DEXBS.NoN` | 0x6F80, 0x1530 | 0x111E0 | the same, in a level with `LevelHeader.ucode` 1 |
| 2 | `F3DEX` | 0x5A70, 0x1510 | 0x10B20 | not used: index 0 with near clipping |
| 3 | `F3DEXBS` | 0x84B0, 0x1530 | 0x118A0 | not used: index 1 with near clipping |
| 4 | `F3DEXBG.NoN` | 0x99E0, 0x14A0 | 0x11F60 | level meshes |
| 5 | `F3DEXBGBS.No` | 0xC320, 0x14A0 | 0x12CE0 | level meshes, `LevelHeader.ucode` 1 |
| 6 | `F3DEXBG` | 0xAE80, 0x14A0 | 0x12620 | not used: index 4 with near clipping |
| 7 | `F3DEXBGBS` | 0xD7C0, 0x14A0 | 0x133A0 | not used: index 5 with near clipping |

Each data part is 0x6C0 bytes. The block is byte-identical in the US, EU, debug and ECTS ROMs.

**Which two a level uses** (`cutscene_loadMicrocodes`): `ucode = gLevelHeader->ucode`; from 2 up,
`ucode -= 2` and the second microcode is the same as the first; otherwise the second is entry
`ucode + 4`. `gUcodeText` gets entry `ucode`, `gAltUcodeText` the second. `D_800BEB98 == 1` would add
2 (the variants with near clipping); no code sets it. In the US ROM every level has `ucode` 0, except
levels 14, 38 and 52 (1) and level 58 (2). `viewer/src/runtime/level.ts:levelUcodes` is this rule.

**Where a frame switches** (`src/game/View/Projection/projection.c:view_buildWorldDisplayList`,
`src/game/Game/MainLoop/mainloop.c:game_processMessage`): the world pass draws the level meshes. When
it took the culled path (`gCullLevelDisplayList && gMeshBuilt`) it sets `gStartWithMainUcode = 0`:
the task then starts on `gAltUcodeText`, and after the world pass the main loop writes
`gSPLoadUcode(gUcodeText, gUcodeData)` and sets the geometry mode, the identity matrix and the
look-at vectors again. Everything after that (objects, actors, effects, HUD) runs on `gUcodeText`.
Level 58 (`LEVEL_W5_BANK_END`) has its meshes drawn by the main microcode: every vertex of its level
mesh has a normal, which its 82 triangles with generated texture coordinates need (rule 8). The BS
levels are 14 (`LEVEL_W2_TANK_FACTORY`), 38 (`LEVEL_W2_MACHINEGUNNEST`) and 52 (`LEVEL_WMP_TUNNELS`).

### How the eight differ

Compared instruction by instruction (`viewer/src/n64/rsp.ts`):

- 0 and 2 (and 1/3, 4/6, 5/7): two instructions, the clip mask `0x70B0` against `0x7070`
  (ucode 0x1ADC, 0x1EFC), and three data words. That is stock F3DEX2 "NoN" (no near clipping) against
  the normal build.
- 0 and 4, 0 and 1, 4 and 5: only the lighting overlay (text offset 0x1188, loaded at IMEM 0x12D8;
  0x388, 0x3A0 and 0x318 bytes). Nothing else differs: the command table, the vertex and triangle
  code and the DMEM layout are the same in all eight.

### Layout, as far as the harness uses it

The text is longer than IMEM; the data holds the overlay table (`docs/formats/code.md`). In microcode
0: `{0x0F80, 0x98 bytes, IMEM 0x1000}` (task end, yield, `G_LOAD_UCODE`), `{0x1018, 0x170, 0x1000}`
(`G_DL`, `G_MOVEWORD`, `G_MOVEMEM`, matrix multiply), `{0x1188, 0x388, 0x12D8}` (lighting) and
`{0x0258, 0x400, 0x12D8}` (the text's own bytes back over the lighting overlay: the clipper).

| DMEM | contents |
|---|---|
| 0x000, 0x040, 0x080 | model matrix, projection matrix, their product |
| 0x0C0-0x0DF | scissor and other-mode commands, RDP half words, perspective normalisation (0x0DC) |
| 0x0E0 | viewport scale and translation |
| 0x0F0 | output position in the RDP buffer |
| 0x0F8 | segment table (16 words) |
| 0x138 | display list stack |
| 0x180 | clip ratios |
| 0x1D0-0x1FF | **Rare:** the light-space scale that `G_MOVEWORD` index 0x10 writes |
| 0x210, 0x220, 0x230 | constants (`$v31`, `$v30`, texture generation) |
| 0x239, 0x23C | "matrix product valid", "light directions valid" |
| 0x23E | `G_MW_NUMLIGHT` |
| 0x254 | geometry mode (0x00800000, `G_CLIPPING`, at start) |
| 0x260 | light table: look-at x, look-at y, lights; 0x30 bytes each |
| 0x510 | **Rare:** 64 bytes of vertex normals (x, y per cache slot), written by `G_MOVEMEM` index 14 |
| 0x550, 0x560 | `G_MOVEMEM` and `G_MOVEWORD` destination tables |
| 0x578-0x616 | command table: handler address for command bytes 0xD1-0xFF and 0x00-0x20 |
| 0x618 | address of each vertex cache slot |
| 0x6B8 | vertex buffer: 0x28 bytes per slot (stock F3DEX2 has it at 0x420) |
| 0xBB8 | input buffer: 0xA8 bytes of display list |

A vertex buffer entry, as the harness reads it: clip x, y, z, w as s16 integer parts (0x00) and u16
fractions (0x08); the shade colour r, g, b, a (0x10); s and t after the `G_TEXTURE` scale (0x14);
screen x and y in s13.2 and z (0x18). The command loop is at 0x1190-0x11BC; `lw $t9, 0xC60($k1)` at
0x1198 runs once before each command (and once more, with `$k1` 0, when the input buffer is empty).

## What the microcodes do differently from stock F3DEX2

Each rule names the instructions that make it and the test that measured it.

### 1. A lit vertex keeps its colour: shade = colour times light

With `G_LIGHTING`, stock F3DEX2 reads `Vtx.cn` as a normal and the shade colour is the light sum.
Here the normal comes from elsewhere (rule 2), `Vtx.cn` stays a colour, and the microcode multiplies:

```
light = ambient + directional.colour * NL(n, directional) + sum(point.colour * strength(point) * pf)
shade.rgb = colour.rgb * min(255, light) / 256          alpha = colour alpha
```

- ucode 0x13E0 `suv $v27, 0xD8($t5)` saves the two vertex colours (DMEM 0x258); 0x13F8 loads the
  ambient; 0x1464-0x1468 add the directional light; 0x1594-0x15B0 load the colours back,
  `vmulf $v29, $v29, $v27` multiplies, and `vmrg` after a `vne` on element 3 keeps the vertex alpha.
- The sum saturates at 0x7FFF (255). `VMULF` of two values that are bytes << 7 gives byte * byte / 256,
  so white light on colour 255 is 254.
- `NL` is `(normal bytes . direction bytes) / 16384`, 0 when negative. The normal is **not normalised**.
  The direction is: for each light the microcode rotates the direction bytes by the model matrix,
  normalises and stores three signed bytes (0x1300-0x13D4: `VRSQ`, times 0x100, `SPV`). Measured, those
  bytes are `floor(128 * unit vector)`, at most 127.
- **A normal longer than 127 can get no directional light.** When the product reaches 1 (bytes dot
  16384 or more), `VMULU`/`VMACU` saturate to 0xFFFF and the `VMACF` at 0x1468 reads that as -1/32768.
  Of the 97,291 vertices of the US models that have a normals block, 3,887 have a normal longer than
  127; they lose the directional light only when they face it head on.

### 2. Normals: `G_MOVEMEM` index 14 and the low byte of `Vtx.flag`

`G_MOVEMEM` index 14 has destination DMEM 0x510 in the table at 0x550 (stock: `G_MV_MATRIX`). The
command `0xDC38000E addr` copies 64 bytes. For a lit vertex the overlay reads (ucode 0x13E4-0x140C):

- z: `lb $v0, 0x7($t6)`, the low byte of `Vtx.flag`;
- x and y: `lh $a0, 0x510($a0)` with `$a0 = $t9 - $at`, twice the **cache slot** the vertex goes into;

writes them over the colour bytes of the input vertex and loads them with `LPV` as stock F3DEX2 loads
a normal. The z byte is read whether or not a `G_MOVEMEM` 14 came first: a lit vertex of a display
list without normals gets x and y from whatever the last draw left in DMEM. The viewer shows 0 for
those (`DlResult.hasNormals`).

### 3. The high byte of `Vtx.flag`: bit 7 means "not lit"

ucode 0x15BC-0x15DC: `lb $v0, 0x6($t6)`; when the byte is negative, `slv $v27[4], 0xC($t6)` puts the
saved vertex colour back over the lit one. Bits 0-6 do nothing. 12,843 of the 303,491 US vertices
have the bit (4.2 %), nearly all in level meshes: lava, lamps, windows and other surfaces that keep
their colour when the level's ambient is dark. The level meshes' microcode has the same test
(microcode 4, 0x1568-0x1584).

### 4. Geometry mode bit 0x400000: point lights get an N.L factor

ucode 0x154C `andi $v0, $a1, 0x40` (`$a1` is the upper half of the geometry mode). With the bit, a
point light's colour is multiplied by `NL(n, the light's own direction)` (0x1558-0x1590; the factor
is masked with 0x7FFF at 0x157C, so it stops at 1 where the directional light's wraps). Without it
the light adds colour times strength whatever the normal is (0x1640-0x1650). The direction is not
the direction from the vertex to the light: it is `PointLightGfx.dir`, which the game computes once
per object (`light_fillGfxLight`: the unit vector from the object to the light for an actor, (0, 0,
127) otherwise). The game sets the bit for actors in light mode 8 and objects with status bit 2.

### 5. Point lights: strength = min(1, radius * 2048 / d²)

ucode 0x1410-0x1460 gets the vertex position in view space back from its clip coordinates: plus the
vector at DMEM 0x1F0, times the 16.16 scale at 0x1D0/0x1E0. `light_beginView` loads those with
`G_MOVEWORD` index 0x10: one over the projection's diagonal, and minus its `[3][2]`. Only the integer
part is kept. Then per light (two at a time, which is why the game pads the count to even):
`d = vertex - light position` (0x147C), `d²` as 32 bits (0x1488-0x14DC), `VRCPH/VRCPL` (0x14E0-0x1504),
times `radius << 12` (0x1508-0x1528), times the colour, and `vlt` against the colour (0x1538): the
clamp to 1. The game's CPU copy, `light_getLitColourAt`, has the same formula (`radius * 2048.0f /
distSq`). Because the positions are whole numbers, the strength moves in steps close to a light.

The light record is 0x30 bytes (`PointLightGfx`): colour at 0x00, direction at 0x08, radius at 0x0C,
view-space position at 0x20; the microcode writes the rotated direction to 0x18. With `G_MW_NUMLIGHT`
N, the ambient is the record at table offset 0x60 + N, the directional light the one before it, the
point lights below that. N = 0 with a lit vertex never ends (the loop at 0x1474 counts down past its
end test), which is why `light_pickLights` writes at least 0x30 whenever it has a light buffer
(`maxLights` not 0; with 0 it writes `count * 0x30`, which can be 0).

### 6. The level mesh microcodes (BG) light without a normal

Microcode 4, 0x13E4-0x1554: no normal is read, there is no directional term, and a point light has no
N.L factor in either state of bit 0x400000:

```
shade.rgb = colour.rgb * min(255, ambient + sum(point.colour * strength)) / 256
```

`G_TEXTURE_GEN` there takes the normal from `Vtx.cn`, as stock F3DEX2 does (`lpv $v7, 0x8($t6)`);
412 level mesh triangles of level 24 are drawn that way. Of the 116,402 level mesh triangles of the
US ROM, 1,034 have `G_LIGHTING` cleared by their own display list; none sets bit 0x400000.

### 7. The BS microcodes add the lights

Microcode 1, 0x140C-0x1418 and 0x15B4-0x15C0: with bit 0x400000 clear, the ambient is multiplied by
the vertex colour first (`vmulu`), the lights are added, and the final multiply is skipped:

```
shade.rgb = min(255, colour.rgb * ambient / 256 + directional + point lights)
```

With the bit set it lights as microcode 0. Microcode 5 (BGBS, 0x13E8) always adds. Levels 14, 38 and
52 use these.

### 8. Texture generation: no flip

ucode 0x15E4-0x161C: `s = 0.5 + 0.5 * NL(n, look-at x)`, `t = 0.5 + 0.5 * NL(n, look-at y)`, as
fractions of 0x8000, times the `G_TEXTURE` scale. The game's look-at vectors are the camera's right
and up vectors (`src/game/Collision/Probe/probe.c:guLookAtReflectF`: `l[0]` right, `l[1]` up). So t
grows towards the top of the screen. The viewer had t flipped.

### 9. Confirmed as the viewer had them

- **Commands 0x10-0x1F** (ucode 0x1994-0x1A64): four triangles from twelve 5-bit indices, in the
  fields `docs/formats/displaylist.md` lists, drawn in that order. 51,615 of 51,615 such commands in
  the US models gave their RDP triangles in the listed order.
- **`G_TRI2` and `G_QUAD`** (ucode 0x1A68) draw the triangle of w1 first, then the one of w0, as
  stock F3DEX2 does (8,437 of 8,437). The viewer lists them w0 first; nothing depends on the order.
- **`G_VTX`**, the texture scale (applied when the vertex loads), `G_GEOMETRYMODE`, `G_MTX`, the
  segment table: as stock. The lighting and texture-generation bits never change between a vertex
  load and its triangles in any model display list, so one state per material is enough.
- Every triangle the viewer drops (two equal indices), the microcode drops too.
- **The RDP state.** The set commands the microcode passes on (other modes, among them the render
  mode table entries called through segment 8, the combiner, the prim, env, fog and blend colours, the
  prim colour's minimum level and fraction, the convert constants K4 and K5)
  leave the RDP, at each of the 231,971 triangles it drew, in the state the viewer's material has;
  each triangle command has texture coefficients exactly when the material has its texture on, and
  the material's tile and mip level count.

## The clipper: no near plane

The game runs the ".NoN" builds ("no near"). They do not cut a triangle at the near plane. This section says
what they do in its place, because the renderer must do the same: the RDP gives each triangle one plane for
its shade colour, so where the microcode cuts a triangle decides the colour of its pixels.

The clipper is the code that overlay 3 puts back at IMEM 0x12D8 (text offset 0x258). It is the same bytes in
all eight microcodes, apart from the mask and plane of the first cut (below).

**The flags of a vertex** (ucode 0x17F0-0x18E0). After the transform the microcode compares the clip
coordinates with `w` (`VCH` and `VCL` at 0x1828) and with `w` times the clip ratio (0x17F0 multiplies by
DMEM 0x186, 0x1880 compares). It stores the results as two 16-bit words at offset 0x24 of the vertex buffer
entry. The bits the clipper uses:

| mask (the 32-bit word at 0x24) | set when | plane (DMEM 0x180 + 8 n: x, y, z, w factors) |
|---|---|---|
| 0x00000080 | w < 0 | (0, 0, 0, 1) |
| 0x00004000 | z >= w: beyond the far plane | (0, 0, 1, -1) |
| 0x20000000 | y >= ratio * w | (0, 1, 0, -ratio) |
| 0x10000000 | x >= ratio * w | (1, 0, 0, -ratio) |
| 0x00200000 | y <= -ratio * w | (0, 1, 0, ratio) |
| 0x00100000 | x <= -ratio * w | (1, 0, 0, ratio) |

The masks are the table at DMEM 0x690, and DMEM 0x664 holds all six together (0x30304080). The game sets the
ratio to 3 (`view_emitRspSetup`: `gSPClipRatio(gfx++, FRUSTRATIO_3)`), so the last four planes are a guard
band of three times the view. The builds with near clipping (table entries 2, 3, 6 and 7, not used) have the
near plane in the first row: mask 0x40 (z <= -w) and plane (0, 0, 1, 1). That is the whole difference
between the two kinds of build: the reject mask at 0x1ADC and 0x1EFC (0x70B0 against 0x7070) and three
data words.

**A triangle** (ucode 0x1AC4-0x1B34). When the three vertices all have the same one of the bits 0x70B0 (x or y
outside the view itself, w below 0, or beyond the far plane), nothing is drawn. When any vertex has one of
the six bits above, the triangle goes to the clipper. Otherwise it goes to the RDP as it is: this includes a
triangle that is nearer than the near plane, as long as it is in front of the eye and inside the guard band.
The depth of a vertex is then not below 0 (0x191C: `VGE` with 0 on the screen z).

**The clipper** (ucode 0x12E4-0x16D0) walks the six planes in the order of the table above (it reads its
table from the end). For each plane it goes once round the polygon, each corner against the one before it,
starting with the last corner (0x1308-0x1684):

- where the two are on different sides, it makes a new corner on the plane: `t = d(inside) / (d(inside) -
  d(outside))` with `d` the plane's dot product, kept between 1/65536 and 65535/65536 (0x1350-0x1444), and
  the new corner is `outside * t + inside * (1 - t)` for the clip coordinates (0x1448-0x1458) and for the
  colour, alpha, s and t (0x145C-0x1460). The colour keeps whole bytes (`SUV` at 0x1660). The new corner then
  gets its screen position and its own flags like a loaded vertex (0x194C);
- then the corner itself goes out if it is inside.

So the first cut is at w = 0. Its corners have no place on the screen, but the cuts at the guard band that
follow take them away again, and what is left has w above 0 everywhere. After the last plane the clipper
draws the polygon as a fan around its **last** corner: corners p0 to pn-1 give the triangles (p0, p1, pn-1),
(p1, p2, pn-1) and so on (0x16A4-0x16C8). Each goes through the normal triangle code, with DMEM 0x664 set to
0 so that it is not clipped again. A triangle of the fan that is outside the view is not drawn.

**What this does to a picture.** The usual case is a floor polygon that reaches from far in front of the
camera to behind it. The microcode cuts it at the bottom guard band (y = -3 w), far below the screen. The
shade colour at the cut is the mix of the two vertex colours along the edge in clip space, and the RDP steps
the colour evenly on the screen from the far vertices to the cut. The colour of the vertex behind the camera
therefore counts much less near the camera than it would with a perspective-correct mix, or with a cut at
the near plane. A triangle that only leaves the guard band (all w above 0) changes too: its shade is linear
on the screen within each triangle of the fan, not over the whole triangle.

`viewer/src/n64/clip.ts` is the clipper as a function: the clip coordinates of a triangle in, the fan out,
each corner as weights of the three vertices. `viewer/src/gfxrsp/clipcase.ts` runs triangles through a
microcode with a projection like the game's and compares the RDP triangles with it at the points of a grid.
For 300 random triangles around the eye on each of microcodes 0 and 4 (`viewer/test/gfxucode.test.ts`; the
shade is on the 0-255 scale):

| | triangles clipped | sample points | shade: mean, max | covered by one side only |
|---|---|---|---|---|
| microcode 0, `clip.ts` | 258 of 300 | 243,615 | 0.40, 5.1 | 0.5 % |
| microcode 4, `clip.ts` | 262 of 300 | 280,152 | 0.52, 3.7 | 0.5 % |
| microcode 0, one plane over the whole triangle (the clipped triangles with every w above 0) | | | 6.3 | |
| microcode 4, the same | | | 4.7 | |

The mean of 0.4 to 0.5 is the whole bytes that the microcode keeps at each cut. The points that only one side
covers are at the edges: the RDP decoder gets a corner's x from the edge slopes. How the renderer uses the
clipper: `docs/formats/displaylist.md`, "From RDP state to a shader". What it does to whole frames:
`tools/fidelity/README.md`, "The clipper".

While this was measured, a mistake in the harness came out: `gbiw.ts:clipRatio` wrote minus the ratio as 32
bits. The macro writes 16 (`FR_POS_FRUSTRATIO_3` is 0x0000FFFD): the high half of that word is the plane's z
factor. The replays were not affected, because they fit every vertex into the view.

## The geometry mode at entry to the level display lists

From the C, in frame order: `gFrameSetupDL` (`src/init/View/SetupDl/setupdl.c`) clears everything and
sets `G_ZBUFFER | G_SHADE | G_SHADING_SMOOTH`; `env_drawSky` sets `G_CULL_BACK`; `light_beginView`
sets `G_LIGHTING`; `view_emitRspSetup` clears `G_LOD`. With the microcode's own `G_CLIPPING` that is
0x00A20405. So a level mesh is drawn **lit**, on a BG microcode: vertex colour times the ambient that
`light_pickLights` gives the world (`gAmbientColour`, or a local zone's), plus the ten point lights
nearest to the point 1000 units in front of the camera (`gViewGfxLightMax` 11, flags 0x25).

In the US ROM, 33 of the 60 levels with a zone table have a `LIGHT_CONTROL` ambient below 128 in every
channel (for example 20, 20, 20 in `LEVEL_W2_LIFTTUNNEL`, 33, 32, 27 in `LEVEL_W1_COG_LAND`); 15 keep
the white of `light_reset` (`LEVEL_W1_BULL_PADDOCK`, `LEVEL_THE_WINDMILL`, `LEVEL_W1_DINO_ARENA`, ...).
The dark ones get their light from point lights (zone type 9, up to 34 a level) and from the vertices
of rule 3. Nothing else changes the world's ambient at level start: `light_getAmbientAt` takes a local
ambient zone (type 15) only when the zone's mask has the caller's bit, and every type 15 zone of the US
ROM has mask 2 (actors) while the world asks with mask 1; the world pick's flags (0x25) have neither 2
nor 0x10, so no directional tint is mixed in. The viewer showed the level meshes with their vertex
colours alone, which is why the level views are now much darker.

## The harness

```
viewer/wasm/rsp/rsp.c    the RSP interpreter (ported from ares for the audio engine), now with the DP
                         command registers: a DPC_END write hands the new commands to a sink
viewer/wasm/gfx/host.c   8 MB of RDRAM, the capture buffer, osSpTaskLoad as a function
        -> viewer/src/wasm/conker_gfx.wasm (scripts/build-wasm.sh; 36 KB; no game code, no ROM data)
viewer/src/gfxrsp/
  machine.ts   GfxMachine: the ROM's rspboot and eight microcodes in RDRAM, the OSTask of
               cutscene_sendGfxTask, run to the end or to an IMEM address
  gbiw.ts      display-list commands and Mtx / Vp / light records as the game's macros encode them
  replay.ts    one draw on both sides (below)
  rdp.ts       RDP command stream -> triangles -> per-vertex position, shade, s, t, w, z
  compare.ts   the viewer's values for the same vertices and the error statistics
  sweep.ts     takes the runs a model decoder makes (formats/model/common.ts:runRecorder)
  clipcase.ts  single triangles with a projection like the game's, for the clipper (see "The clipper")
```

**The task** is the one `cutscene_sendGfxTask` builds: type `M_GFXTASK`, `rspbootTextStart` as boot
code, text and data of one table entry (the data right after the text, as `cutscene_loadMicrocodes`
reads them), a 0x400-byte stack, an RDP output buffer, the display list. `rspboot` runs as on the
console. The microcode's RDP output goes through its fifo code unchanged: the interpreter's DP
registers accept `DPC_START`/`DPC_END` and report "not busy".

**A replay** (`replay.ts`) takes what a decoder gives `runDisplayLists`: the segment table, the
initial state and the display lists. It then:

1. runs the viewer's interpreter with a trace of every vertex load and triangle;
2. puts the same segments into RDRAM (files, bone matrices as `Mtx`, render mode tables as display
   lists);
3. writes the commands the game's code emits before the lists: `view_emitRspSetup` (matrices,
   perspective normalisation, clip ratio), the look-at vectors, `light_beginView` (the light-space
   scale), `light_pickLights` (`G_MW_NUMLIGHT`, point lights, directional light, ambient), the
   segments, the geometry mode, and `G_LOAD_UCODE` where the microcode changes;
4. copies each list with a marker (`G_SETPRIMDEPTH`, which the microcode passes on) after each
   triangle command, and a projection before each `G_VTX` that fits that load's vertices into the
   view, so that nothing is clipped or too small;
5. runs the task with a stop at 0x1198 before each command, and reads the vertex buffer after each
   `G_VTX`;
6. splits the RDP stream at the markers and finds, for each RDP triangle, the triangle of the command
   that has the same three y values (they go into the RDP command unchanged), and keeps what the set
   commands before it add up to.

**The RDP decoder** evaluates a triangle's attribute planes at the screen positions of its vertices.
Against the microcode's own vertex buffer it is right to 0.06 of a colour unit and 5 units of s/t
(32 per texel) over 662,000 triangle corners, for triangles at least 3 pixels high and wide.
Thinner ones are left out of the triangle statistics (the vertex statistics cover them).

**What the replay changes**, and why it does not matter for what is measured: it clears the cull bits
(so both faces are drawn; `--cull` keeps them), it uses its own projection (a rotation and a scale,
w constant; vertex colours and texture coordinates do not depend on it, point lights get the
matching light-space scale), and it gives a display list with no normals address a block of zeros
where the game has the last draw's.

Speed: all 1,703 model display lists of the US ROM are 109 million RSP instructions, 3.5 seconds.

## Results

`scripts/heavy.sh node scripts/gfx-ucode.ts` (options in the script). US ROM, every display list of
banks 01, 03, 04 and 09; EU gives the same numbers, the debug ROM the same rates on 305,541 vertex
loads. The ECTS model banks are not mapped yet; its microcodes are the same bytes.

"Light set": `white` is the game's default (`light_reset`); `test` is ambient (96, 120, 144) and a
directional light (150, 130, 100) from an oblique direction; `points` adds two point lights near
the model. "Error" is the largest difference of r, g, b, on the 0-255 scale; the microcode truncates,
so 0.5 means the same byte. s and t are in S10.5 units (32 per texel).

| | vertex loads | shade: mean, max | within 2 | s, t: max | within 2 |
|---|---|---|---|---|---|
| rules, `test` | 303,491 | 0.35, 0.50 | 100 % | 1.00 | 100 % |
| rules, `white` | 303,491 | 0.39, 0.50 | 100 % | 1.00 | 100 % |
| rules, `points` | 303,491 | 0.44, 12.24 | 99.39 % | 1.00 | 100 % |
| rules, `points`, whole-number view space | 303,491 | 0.40, 1.10 | 100 % | 1.00 | 100 % |
| before this work, `white` | 303,491 | 0.50, 0.50 | 100 % | 23,186 | 98.69 % |
| before, `test` | 303,491 | 69.3, 159.5 | 30.33 % | 23,186 | 98.69 % |
| before, `points` | 303,491 | 91.3, 195.5 | 17.91 % | 23,186 | 98.69 % |

- With the game's default light the viewer was already right for the colours: white light times a
  colour is the colour. It was wrong as soon as a light was not white, most of all for level meshes
  and objects (level mesh, `test`: 9.4 % of the vertices within 2 before, 100 % now).
- The 1.3 % of vertices with generated texture coordinates had t flipped.
- `points` without the whole-number positions is what the renderer does: it has no fixed camera to
  round in. The difference is the microcode's rounding next to a light, largest on small models.
- Positions: 99.99 % within 1 pixel of a 640 by 480 view, at most 3.4 (16.16 matrices).
- Triangles: 232,214 asked for; 121 dropped by both sides; 231,971 of the other 232,093 drawn by the
  microcode (the rest have no area in the replay's projection); no RDP triangle without a match.
  Per triangle corner the RDP's shade is within 0.54 of the viewer's.
- Per kind (`test`): characters 67,842 vertex loads, attachments 10,235, world objects 5,062, level
  meshes 167,358, level objects 41,916, effect models 10,817, swarm models 261; shade max 0.50 in each.
- On the BS microcodes (`--bs`): the same.

These numbers are per vertex. What a pixel gets from them is measured by another tool:
`tools/fidelity` compares the renderer with whole frames that a low-level emulator made with the same
microcodes (`tools/fidelity/README.md`). With these rules in the shader, its 25 scenes are at a mean
difference of 4.18 of 255, and each one is closer than with the formula that tool first fitted to the
frames (4.28).

The test `viewer/test/gfxucode.test.ts` keeps these: hand-made vertices for each rule on microcodes
0, 1, 4 and 5, random vertices and lights, and the sweeps of US, EU and debug with the limits above.
It runs when the ROM is there (and in CI needs the built module).

## What changed in the viewer

- `n64/vertexlight.ts`: the rules as functions (`litShade`, `texgenSt`, `quantiseDirection`).
- `n64/clip.ts`: the clipper (`clipTriangle`, `clipFlagged`). `render/n64clip.ts` draws its fans for each camera,
  and the shaders of `n64/combiner.ts` drop the triangles it takes. The vertex shader also keeps the lit colour
  as whole bytes, as the microcode does (ucode 0x15B0: the sweep's "shade: mean 0.35" is that fraction).
- `n64/dl.ts`: `DlResult.normals` keeps the length of the normal bytes (/ 127) and has the z byte for
  every vertex; `unlit` (rule 3) and `hasNormals` per vertex; `DlInitialState.ucode` and
  `DlMaterial.ucode`: which microcode draws.
- `n64/combiner.ts`: the vertex shader lights by the rules, per microcode variant, in world space,
  with up to 48 point lights; no lighting test on "has a normal"; texture generation without the flip.
- `formats/model/common.ts`: `LEVEL_STATE` has `G_LIGHTING` and the level's BG microcode
  (`formats/modelasset`: from `LevelHeader.ucode`).
- `runtime/lights.ts`: the level's point lights (zone type 9); the level view lights the mesh with the
  ones that are on at level start. `runtime/level.ts:levelUcodes`.
- `render/gltf.ts`: normalises the normals it exports.
- `render/scene.ts`: `SceneLights.points` (`ScenePointLight`: position and direction in the mesh's
  world space). `tools/fidelity` feeds it the light table of a captured frame, with the positions
  taken from view space to world space.
- `gfxrsp/replay.ts`: the replay also writes the prim colour's minimum level and the convert constants
  of the draw path (`DlInitialState.primMinLevel`, `k4`, `k5`), and `compare.ts` checks them at each
  triangle.

## Limits and open questions

- The stop address, the vertex buffer address and its layout are those of these eight microcodes.
- The viewer gives every vertex of a level all the level's world lights; the game gives the mesh the
  ten nearest to the camera's target, and an object the same ten. Light callbacks (flicker, pulse:
  `light_runCallback`) and lights switched on by scripts are not run, and the lights that are not in
  the zone table are not made. What this costs is measured: the level view is as close to the game's
  frame as a render with the frame's own lights in `LEVEL_W2_OUTSIDE_MOLEHOLE` from the game's camera
  (2.9 of 255), and 10 to 22 away in `LEVEL_W2_LAB` and `LEVEL_W5_BANK` (`tools/fidelity/README.md`,
  "What is left", item 1).
- Local ambient and directional zones (types 15, 24) are not applied. For the level meshes this is
  exact (see "The geometry mode at entry to the level display lists"); for actors it is not.
- An actor's lights depend on where it stands (`light_pickLights` with mask 2); the model view has no
  level around a character and shows the default.
- Not looked at: fog (`G_FOG` puts the fog factor in alpha; stock code, 442 vertices), `G_BRANCH_Z`,
  `G_CULLDL`, `G_MODIFYVTX`, texture rectangles. No model display list uses the last four.
- The clipper's texture coordinates were not compared (only its positions and shade colours). They are mixed
  by the same two instructions as the colour, and a mix along an edge in clip space is what a GPU does too.
- What microcodes A, B and C of the block are for (`docs/formats/code.md`) is still not known. They
  were not run.

## Rename candidates for the C

| now | candidate | evidence |
|---|---|---|
| geometry mode bit `0x400000` (written as a number in `actor_emitModel`, `gfx_drawObject`, `attach_draw`, `gObjectPassBeginDL`) | `G_POINT_LIGHT_NL` or similar, in one header | rule 4 |
| `gUcodeText` / `gAltUcodeText` | keep; comment: the level meshes' "BG" microcode is the alt one | the ID strings |
| `LevelHeader.ucode` | `ucodeSet` with an enum: 0 F3DEX + F3DEXBG, 1 F3DEXBS + F3DEXBGBS, 2 and 3 the main one for both | `cutscene_loadMicrocodes`, the ID strings |
| `D_800BEB98` | `gUcodeNearClip` | `cutscene_loadMicrocodes` adds 2: the builds without ".NoN" |
| `G_MW_LIGHTSCALE` (0x10, `pointlight.c`) | keep; `gLightSpaceScale` is right | rule 5 |
| `PointLightGfx.padD[0x13]` | bytes 0x18-0x1F are written by the microcode (the rotated direction, twice) | rule 1 |
| `Vtx.flag` in model data | high byte bit 7: unlit; low byte: normal z | rules 2, 3 |
| `func_1515D5AC` (`pointlight.c`) | `light_createPointLightFromZone` | `light_applyZone` is its only caller |
| `light_applyZone` locals `strength`, `enabled`; `light_createPointLight` parameter `arg7` | `lightMask`, `disabled`; `lightMask` | they are stored in `PointLight.lightMask` and `PointLight.disabled`: bit 31 of `data1` set means the light starts off |
