# Display lists

The model and level files hold display lists for the game's RSP microcode. The microcode is F3DEX2
with changes by Rare. This file lists what the interpreter (`viewer/src/n64/dl.ts`,
`viewer/src/n64/gbi.ts`) does and where each difference from stock F3DEX2 comes from. Paths in
backticks are relative to `conker/` unless they start with `viewer/`.

The lighting and vertex rules below are checked against the microcode itself: the viewer runs the
game's microcodes from the ROM on its RSP interpreter and compares their output with the interpreter's
for every model display list. [gfx-ucode.md](gfx-ucode.md) has the method, the microcode addresses
("ucode 0x...") and the numbers.

The numbers below are from a walk of every display list in banks 01, 03, 04 and 09 of the US ROM:
232,093 triangles, no unknown command, no triangle that uses a vertex that was not loaded. The EU ROM
gives the same numbers.

## Commands

The command bytes are those of `PR/gbi.h` with `F3DEX_GBI_2`. The game checks its own display lists
against this table in debug builds, so the table is known from C:
`src/game/Debug/DlCheck/dlcheck.c` (`gDlCmdHandlers`, `debug_walkCheckDl`). It is stock F3DEX2 plus
commands 0x10 to 0x1F.

| command | used by the assets | notes |
|---|---|---|
| 0x01 `G_VTX` | yes | count in bits 12-19, `v0 + count` in bits 1-7 (`debug_isBadVtxCmd`). The address is always in segment 1 |
| 0x05 `G_TRI1`, 0x06 `G_TRI2` | yes | vertex index times 2 in each byte (`debug_isBadTri1Cmd`). The microcode draws the triangle of w1 before the one of w0 (ucode 0x1A68, as stock F3DEX2) |
| 0x07 `G_QUAD` | no | handled as two triangles |
| 0x10-0x1F | yes | **Rare.** Four triangles, see below |
| 0xD7 `G_TEXTURE` | yes | scale is 0xFFFF, or 0x0800/0x0400 with texture generation |
| 0xD9 `G_GEOMETRYMODE` | yes | cull, lighting, texture generation, fog and LOD bits |
| 0xDA `G_MTX` | bank 01 and attachments | always `0xDA380003`: load, no push, model view; address in segment 3 |
| 0xDC `G_MOVEMEM` | yes | only `0xDC38000E`: **Rare**, the vertex normals, see below |
| 0xDE `G_DL` | yes | only calls into segment 8, the render mode table |
| 0xDF `G_ENDDL` | yes | |
| 0xE6, 0xE7 sync | yes | no effect |
| 0xEF `G_RDPSETOTHERMODE` | yes | both other-mode words at once |
| 0xF0 `G_LOADTLUT` | yes | tile 6, TMEM 0x100, 16 or 256 colours |
| 0xF2 `G_SETTILESIZE`, 0xF5 `G_SETTILE` | yes | |
| 0xF3 `G_LOADBLOCK` | yes | tile 7, `uls` 0, `dxt` 0 always, see "Textures" |
| 0xFC `G_SETCOMBINE`, 0xFD `G_SETTIMG` | yes | |

No asset display list sets a prim, env, fog or blend colour, the convert constants, a light, a
segment or a matrix of its own, or uses `G_LOADTILE`, `G_SETOTHERMODE_L/H`, a texture rectangle or a
branch. The interpreter still handles the stock state commands. It counts 2D and frame buffer
commands as ignored and any byte outside the table as unknown; neither stops it.

## Differences from stock F3DEX2

### 1. Commands 0x10-0x1F: four triangles

The high nibble of the first word is 1. The other 60 bits are 12 vertex indices of 5 bits each
(indices, not indices times 2):

| triangle | index 0 | index 1 | index 2 |
|---|---|---|---|
| 1 | w1 bits 25-29 | w1 bits 20-24 | w1 bits 15-19 |
| 2 | w1 bits 10-14 | w1 bits 5-9 | w1 bits 0-4 |
| 3 | w0 bits 10-14 | w0 bits 5-9 | w0 bits 0-4 |
| 4 | w0 bits 23-27 | w0 bits 18-22 | w0 bits 15-17 (high 3 bits), w1 bits 30-31 (low 2 bits) |

Source: `src/game/Collision/QuadTree/quadtree.c:collision_buildVertexRuns`, which reads triangles out
of model display lists, and `src/game/Model/ModelLoad/modelload.c:model_countTris`, which counts four
triangles for these commands. A triangle with two equal indices fills an unused place; the
interpreter drops it (121 of them in the US ROM).

### 2. `G_MOVEMEM` index 14 sets the vertex normals

In stock F3DEX2 index 14 is `G_MV_MATRIX`. Here the command `0xDC38000E addr` copies 64 bytes of
vertex normals to DMEM 0x510, and it comes before the `G_VTX` loads that use them. A lit vertex gets
its normal like this (ucode 0x13E4-0x140C):

- x and y are two signed bytes at DMEM `0x510 + 2 * slot`, where `slot` is the vertex cache slot the
  vertex is loaded into;
- z is the low byte of `Vtx.flag` (signed);
- `Vtx.cn` stays the vertex colour (and alpha).

The normal is not normalised: its length (120 to 134 for 97.9 % of the vertices that have a normals
block) scales the light. A display list with `G_LIGHTING` and no `G_MOVEMEM` 14 still takes z from
`Vtx.flag`; its x and y are what the last draw left in DMEM, shown as 0 (`DlResult.hasNormals` is 0
for such a vertex).

The C agrees: the game relocates the address like a vertex address (`model_relocateDisplayList`,
`src/game/Level/LevelModels/levelmodels.c:level_relocateDl`,
`src/game/Effects/ObjectList/objectlist.c:effect_relocateDisplayList`), and in every file that has a
normals section (bank 01: `ModelHeader.unk20`; attachments: `AttachModelHeader.unk10`; model assets:
`ModelAsset.unk8`) every such address falls inside it (`viewer/test/models.test.ts`).

### 3. Lighting keeps the vertex colour

With `G_LIGHTING` the shade colour is the vertex colour times the light:

```
light = ambient + directional.colour * NL + sum over point lights(colour * min(1, radius * 2048 / d^2) * pf)
shade.rgb = colour.rgb * min(255, light) / 256        alpha = colour alpha
```

`NL` is (normal bytes . direction bytes) / 16384, 0 when negative. `viewer/src/n64/vertexlight.ts`
holds the rules, each with its microcode address, and [gfx-ucode.md](gfx-ucode.md) explains them:

- **Bit 7 of the high byte of `Vtx.flag`** keeps the vertex colour unlit (4.2 % of the US vertices,
  nearly all in level meshes). The other bits of that byte do nothing.
- **Geometry mode bit 0x400000** gives the point lights a factor `pf` = N.L with the direction the
  game computed for the object; without it `pf` is 1. The game sets the bit with `G_LIGHTING` for
  actors whose light mode is 8 and for world objects with status bit 2, and clears it for light mode
  0xC (`src/game/Actor/ObjectUpdate/objectupdate.c:actor_emitModel`,
  `src/game/Gfx/WorldObject/worldobject.c`).
- **The level meshes run on another microcode** ("BG", `gAltUcodeText`), which reads no normal:
  colour times (ambient + point lights), and no directional light.
- **Three levels use "BS" microcodes**, which add the lights to colour times ambient.
- A light is 0x30 bytes, not 0x18 (`PointLightGfx`); `G_MOVEWORD` index 0x10 loads the scale that
  turns clip coordinates back into view-space positions for the point lights (`light_beginView`).

A material records which microcode drew it (`DlMaterial.ucode`, from `DlInitialState.ucode`).

Two measurements stand behind these rules. The microcodes themselves, run on every vertex load of the
US models, give the per-vertex numbers ([gfx-ucode.md](gfx-ucode.md), "Results"). Whole frames of the
game from a low-level emulator confirm the result on the screen: `tools/fidelity`, 25 scenes, among
them lit level meshes and actors next to point lights (`tools/fidelity/README.md`).

### 4. Texture image addresses are texture ids

A `G_SETTIMG` address in segment 0 is not an address. Bits 0-21 are a texture pool id. Bit 22 set
means "the 256-colour palette at the end of this texture" (size - 0x200), bit 23 means "the 16-colour
palette at its end" (size - 0x20). The game replaces the word at load time
(`src/game/Texture/TextureLoad/textureload.c:texture_resolveDl`). A `G_SETTIMG` address in another
segment is a texture that game state binds, see "Runtime state"; its palette is at a literal offset
in the same segment (for example `0x06000800` after a 32 by 64 8-bit image at `0x06000000`).

### 5. Textures are loaded as one line and stored pre-swapped

Every `G_LOADBLOCK` has `dxt` 0, so the whole texture goes into TMEM as one line. The RDP normally
exchanges the two 32-bit words of each 64-bit word on odd rows while it loads row by row, and it
always reads odd rows that way. With one long line nothing is exchanged on load, so the stored
textures have their odd rows exchanged already. A decoder that reads a texture as rows must read the
byte at offset `o` of an odd row at `o ^ 4`. A 32-bit texture is split over the two halves of TMEM
(red and green in the low half, blue and alpha in the high half), so one TMEM word holds four of its
texels and the exchange moves texels in pairs: its odd-row bytes are at `o ^ 8`. Evidence: the images
are scrambled without this and correct with it, for every format in use
(`viewer/src/n64/texprovider.ts`). As a number: over the US model textures, the sum of the
differences between each texel and the texels above and below it is lowest with `o ^ 4` for 8-bit
and 16-bit textures (by 31 % and 33 % against no exchange) and with `o ^ 8` for the 134 distinct
32-bit textures (by 42 %; `o ^ 4` gains 3 %). The tile's `line` field gives the row length.

### 6. Tiles of palette textures say RGBA

Tiles that sample 4-bit and 8-bit palette textures have format 0 (RGBA), not `G_IM_FMT_CI`. The
palette is switched on by the other mode (`G_TT_RGBA16`, entries 4-7 and 16-19 of a render mode
table). With a palette enabled the RDP looks every texel up, whatever the tile's format says, so the
interpreter takes "is it a palette texture" from the other mode.

### 7. Mip-mapped textures

Materials with a `G_TEXTURE` level of 1 to 5 put the mip levels of one texture in the tiles after
the first (TMEM 0x20 to 0xE7, shifts 1 to 4) and call a render mode entry with the LOD bit (entries 12-23). One
`G_LOADBLOCK` loads all levels; a level's image starts at its tile's TMEM address inside that load.
The interpreter gives a material its first two tiles (`DlMaterial.tiles`) and, with the LOD bit, the tiles
of the further levels (`DlMaterial.mips`). In the US models 1,237 materials have a `G_TEXTURE` level of 2,
3 or 4 (99, 336 and 802 materials: three to five levels); 34 have the LOD bit with level 0 and one has it
with level 1. A `G_TD_DETAIL` material (34 of them, all with level 4) has its detail texture on the first
tile and the levels on the tiles after it. No material has `G_TD_SHARPEN`.
The renderer picks two neighbouring levels for each pixel ("From RDP state to a shader").

## Segments

| segment | bank 01 characters | attachments (bank 09) | world objects (bank 03, bank 04 models 4 and up) | level meshes (bank 04 models 0-3) |
|---|---|---|---|---|
| 0 | the file (offsets from its start) | the file | the model asset | the model asset |
| 1 | the actor's copy of the file, from the header on | a copy of the vertices | the object's vertices | made absolute at load; a runtime texture |
| 3 | bone matrices | bone matrices, or the attachment matrix | - | runtime texture |
| 6, 7 | eye textures | attachment textures | runtime texture | runtime texture |
| 10, 11 | swap textures | - | runtime texture | runtime texture |
| 8 | render mode table | render mode table | render mode table | runtime texture |
| 2, 4, 5, 9 | - | - | runtime texture | runtime texture |

Sources: `actor_emitModel` and `actor_bindSwapTextures` (characters),
`src/game/Attach/Attachment/attachment.c` (attachments), `src/game/Gfx/WorldObject/worldobject.c`
(world objects), `level_loadModels` (level meshes), `src/game/Effects/DynModel/dynmodel.c` and
`src/game/Particle/ModelParticle/modelparticle.c` (bank 09 model assets).

A `G_MTX` address in segment 3 is `matrix index * 0x40` (`collision_buildVertexRuns`).

### Render mode tables (segment 8)

`src/game/View/Views/views.c` holds tables of 24 two-command display lists, each a
`gsDPSetOtherMode(high, low)` and an end. A display list calls entry `n` with `G_DL 0x08000000 + n *
16`. The game binds one table per draw: the "Opa" table for an opaque object and the "Xlu" table for
a fading one. Entry `n` is:

- `n % 4`: surface kind: 0 opaque, 1 cut-out (coverage times alpha), 2 decal, 3 a second opaque kind;
- `(n / 4) % 3`: palette: none, RGBA16, IA16;
- `n / 12`: 1 adds the LOD bit (mip-mapping).

All entries are two-cycle modes. The first blender cycle of the model tables mixes the pixel with the
fog colour by the fog colour's alpha, which is how actors fade to a colour.
`viewer/scripts/gen.ts` copies the tables into `viewer/src/gen/rendermodes.ts`. The test checks that
the same bytes are in the game data of the US ROM; the EU and debug ROMs have them too, and the ECTS
prototype lacks the two `gEffect...NoZ` tables.

## Runtime state

These come from game state, not from the files. The interpreter reports each one that a display
list uses as a named runtime slot. `viewer/src/runtime/` ports the code that fills them and the model
view shows the game's default state, with controls for the rest: see [runtime.md](runtime.md). The
"default shown" column below is what the viewer shows when no game logic applies.

| slot | filled by | default shown |
|---|---|---|
| segment 6, 7: eye textures | `actor_bindSwapTextures`: `ModelDef.texture[slot][eye state]`, an index into the model's texture table | eye state 0 |
| segment 10, 11: swap textures | `actor_bindSwapTextures`: `Actor.swapTexture[0..1]`, set by expressions (`src/game/Face/Expression/expression.c:face_applyExpression`) | `ModelDef.eyeDefault[0..1]` |
| segment 6, 7 of attachments | `attachment.c`: `texture_getAddress(att->seg6Id / seg7Id)` | none (white) |
| texture segments of level and object display lists | `src/game/Texture/TextureUse/textureuse.c:texture_emitBindings` and the level effect code (`materialscroll.c`, `tintedobject.c`, `bouncerecords.c`, `flaglights.c`) | none (white) |
| segment 3: matrices | `src/game/Anim/BoneMatrices/bonematrices.s:anim_buildBoneMatrices` | the bind pose: bone offsets summed, no rotation |
| segment 8: render modes | the draw functions, by alpha | the opaque table |
| prim and env colour | `texture_setTintColors`, `actor_getDrawColours`: the level tint; env alpha is the object's alpha | 0, 0, 0 with the alphas the draw code uses |
| fog colour | `actor_getFogColour`, `actor_getFogAlpha` | alpha 255: no fade |
| blend colour | not set by the files | 0 |
| tile sizes of tiles 4 and 5 | `actor_setTextureScroll` (head yaw and pitch) | head turned straight ahead: `uls = ult = 2` and the size of a texture table entry |
| lights | `src/game/Lighting/PointLight/pointlight.c:light_pickLights`: level ambient zones, the nearest point lights and one directional light per player | `light_reset` (white ambient, no directional light); for a level file the level's ambient and its point lights; the earlier preview light (ambient 0.62, a directional light 0.5) is an option |
| geometry mode at entry | the draw functions | characters and attachments: lighting and bit 0x400000 on; world objects: lighting on; level meshes: lighting on, on the level's BG microcode (`gFrameSetupDL`, `env_drawSky`, `light_beginView`, `view_emitRspSetup`: 0x00A20405; the captured frames of 20 levels have 0x220405 at the first level triangle, which is the same without the microcode's own `G_CLIPPING`) |
| convert constant K5 | `gObjectPassBeginDL` (`objectupdate.c`): `gsDPSetConvert(0, 0, 0, 0, 0, 255)` | characters and attachments: 255. The untextured materials of the character models multiply by it |
| minimum level of detail | every draw path: `gDPSetPrimColor(gfx, 0xF2, 0, ...)` | 0xF2 (the RDP keeps 5 bits: 18/32) |
| fog range | `G_MW_FOG` (`gSPFogPosition`); no captured frame writes it | multiplier 0, offset 0: no fog |

## From RDP state to a shader

`viewer/src/n64/combiner.ts` builds one shader per material. A material is the full state at a
triangle: combine mode, both other-mode words, geometry mode, the four colours, the texture state and
two tile descriptors with their images.

- **Combiner.** Both cycles, every input. In one-cycle mode the combiner runs its second-cycle
  settings and `TEXEL1` reads the same texel as `TEXEL0`. In two-cycle mode the second cycle sees
  `TEXEL0` and `TEXEL1` exchanged. `COMBINED` in the first cycle is 0. `NOISE` is a screen-space hash,
  the key inputs are 0.
- **The RDP's arithmetic.** A cycle `(A - B) * C + D` is computed on bytes, as the RDP does it:
  `((A - B) * C + D * 256 + 128) >> 8`. The factor counts 256ths, so a factor of 255 (a white shade colour,
  K5) is not 1, and the input "1" is 0x100. The shade colour of a pixel is a whole byte (the microcode gives
  the RDP each vertex colour plus one half, and the RDP uses the whole part). The three-point filter has 5
  bits of each fraction and rounds. The uniform `uRdpMath` set to 0 gives real-number arithmetic for
  comparison. Measured on frames of the real RDP: `tools/fidelity/README.md`, "The RDP's arithmetic".
- **Level of detail.** With `G_TL_LOD`, `LOD_FRACTION` comes from the size of a texel on the screen
  (`lod`: texels of the unshifted tile per pixel). A `G_TD_DETAIL` material has a detail texture on its
  first tile and the texture itself on the second: where the texture is magnified the fraction is `lod`,
  not below the minimum level of the prim colour, and from `lod` 1 on it is 1. A `G_TD_CLAMP` material
  shows its first tile where it is magnified and blends its first two mip levels between `lod` 1 and 2.
  Without `G_TL_LOD` the fraction is 0. The RDP's fraction has 8 bits (255 of 256 at most).
- **Mip levels.** A material with further levels (`DlMaterial.mips`) takes the level from the whole part
  of log2(`lod`): `TEXEL0` is level l, `TEXEL1` level l + 1 and the fraction is `lod / 2^l - 1`. From the
  last level on both texels are the last level. With `G_TD_DETAIL` the levels start on the second tile.
  A scrolled texture moves each level by half of the level before it.
- **Shade.** The shade colour is interpolated across the screen in equal steps, without perspective
  correction, as the RDP does it.
- **Clipping.** The game's microcodes have no near plane. They cut a triangle at w = 0, at the far plane
  and at the guard band (three times the view) into a fan, and each triangle of the fan gets its own plane
  for the shade ([gfx-ucode.md](gfx-ucode.md), "The clipper"). The renderer does the same for each camera:
  the vertex shader marks the vertices that send a triangle to the clipper (`n64Flagged`), the fragment
  shader drops those triangles, and `viewer/src/render/n64clip.ts` clips them on the CPU with
  `viewer/src/n64/clip.ts` and draws the fans. Their vertex shader (`ShaderSource.vertexClipped`) lights
  the triangle's three vertices and mixes shade, texture coordinates and position with the corner's
  weights. A vertex nearer than the camera's near plane keeps the depth of that plane, so the surface is
  drawn and not cut away. A scene gets this with `installN64Clip(scene)`; without it, and with an
  orthographic camera or in wireframe, the materials draw every triangle whole, with the earlier
  approximation at the near plane.
- **Tiles.** Per texel, as the RDP does it: shift, subtract the tile origin, clamp (when the tile
  asks for it or has no mask), mirror on the mask bit, mask. GL cannot clamp and then mask, so the
  shader does it with `texelFetch`.
- **Filter.** By default the material's own filter from the other mode: one texel for `G_TF_POINT`,
  the N64's three-point filter for `G_TF_BILERP` (and for `G_TF_AVERAGE`, which is not emulated).
  Every asset material uses `G_TF_BILERP`. Plain bilinear and nearest are there for comparison.
- **Blender.** A first cycle that does not read the frame buffer runs in the shader. Its mix `P * A + M
  * (1 - A)` uses 5 bits of A, as the RDP does: `(P * a + M * (32 - a)) / 32`, and the result is a whole
  byte (the fraction is dropped). A cycle with B = 1 is, in every model display list of the US ROM, the
  pass cycle (P and M the pixel, A = 0): it leaves the pixel as it is. The last cycle
  becomes GL blending when `FORCE_BL` is set and it reads the frame buffer, and runs in the shader
  when `FORCE_BL` is set and it does not. Without `FORCE_BL` the last cycle blends only the
  anti-aliased edges, so the surface is opaque and gets the cycle's P input (normally the pixel). Depth compare, depth update and decal
  mode map to depth state and polygon offset.
- **Alpha.** Alpha compare against the blend colour's alpha, dither compare against noise, and for
  `CVG_X_ALPHA` surfaces a cut at alpha 1/8 (coverage that rounds to 0).
- **Lighting.** The vertex shader computes the rules of difference 3 for the material's microcode,
  in world space, with up to 48 point lights. The directional light's direction is given in view
  space, because the game's follows the camera.
- **Texture generation.** `s = 0.5 + 0.5 * N.right`, `t = 0.5 + 0.5 * N.up` with the camera's right
  and up vectors (the game's look-at vectors, `guLookAtReflectF`), times the texture scale. On a BG
  microcode the normal is `Vtx.cn`.
- **Fog.** With `G_FOG` the shade alpha is the fog factor: clip z / w times the `G_MW_FOG` multiplier
  plus its offset (stock F3DEX2; not compared with the microcode). No frame of 20 levels of the US
  ROM uses `G_FOG`, so the default range is no fog.

Not emulated: coverage and anti-aliasing, dithering, chroma key, YUV conversion.

`tools/fidelity` compares the renderer with frames of the real game. With the lights, the colours and the
level clock of a captured frame, the mean absolute difference is 2.4 to 4.5 of 255 in its 25 scenes
(`tools/fidelity/results.tsv`); the 5-bit frame buffer and its dither alone give 2.6. In the places of a
frame where the dither gives the RDP's 8-bit value away, the renderer is 0.07 above it in the mean. Its
README lists what is left.

## Open questions

- Stale normals: a lit display list without a `G_MOVEMEM` 14 takes the x and y of its normals from the
  draw before it. No world object of the US ROM is drawn with a light that has a direction unless its
  status bit 2 is set, so this shows only on such objects near a point light.
- Fog (`G_FOG`) and the texture rectangle commands were not compared with the microcode.
- `G_TD_SHARPEN` and a material with the LOD bit and one level were not checked against a frame: no model
  display list has the first, and the frames do not show the second where it is minified.
