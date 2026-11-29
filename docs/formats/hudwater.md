# HUD water-stage shape (bank 0x18)

Decoder: `viewer/src/formats/hudwater/index.ts`. Format `hudwater`. Source:
`src/game/Hud/PlayerOverlay/playeroverlay.c:hud_updateWaterSurface`.

When the player has been under water for a while, the HUD draws a water surface over the screen
(`gHudWaterStage`, `include/structs.h:WaterStage`). The first time, `hud_updateWaterSurface` loads model
0xB9 with `attach_loadModel` (bank 0x09), copies its vertices into `shapes[0]` (the rest shape) and
loads `shapes[1]` with `rom_loadPathTo(&gHudWaterStage.shapes[i], 2, 0x18, i - 1)` for `i = 1`, so
bank 0x18 has one file. Each frame every vertex position is
`shapes[0] + (shapes[1] - shapes[0]) * blend`, where `blend` swings around `blendCentre` (the time under
water / 720).

The file is an array of `WaterBase {s16 ob[3]; u8 cn[4];}` (0xA bytes), one per vertex of model 0xB9
(232 vertices). The colours of `shapes[1]` are never read: the vertex colours come from `shapes[0]`,
tinted by the time under water (vertices below 208 scaled, 208-219 and 220 on set to fixed values).

## Views and exports

Front (X/Y) and top (X/Z) plots of the target positions and the vertex table. Exports: JSON, CSV, OBJ
(points). The asset links model 0xB9.

## Versions

One 2320-byte file on every ROM (debug: bank 0x19, ECTS: bank 0x1A). Fully covered.
