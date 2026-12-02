# hud_drawMultiplayerHud (debug), closeout round 2, F6 (2026-12-02): 6448 -> 1804

File: playeroverlay.c.form-1804 (whole file; the function holds the debug form with `#if VERSION >= VERSION_US`).

Found:
1. Debug's `icon` has its home at 0x254(sp) (7th local), where US has iconH. The form swaps the two declarations.
2. Tank block rectangle: debug does not strength-reduce x * 4. `x << 2` as the macro's xl argument gives that
   (IDO reduces a multiply of an induction variable, not a shift). This removes the t0..t4 register shift of the
   whole function (the extra induction variable took t0 from n).

Open (62 diff rows):
- The context value (`h = player->mv->context_b`) is in v0 in the ROM, s1 in the form. A8/A10 gave the race lap
  value to h, so h crosses calls. The lap value is in s3 in the ROM. Find the lap variable that leaves h in v0.
- 0x14 block: the ROM has `or t3` (packed step) before `move s1,zero` (j = 0); the form has the reverse.
  Moving `j = 0` in the source does not change it (uopt places it). Idea: another variable than j there.
- Tank block: ROM order of the loop invariants is packed texS/texT (a1), &gHudIconRowHeights[icon] (a2),
  (y * 4) & 0xfff (a3); the form has rowHeights, y, packed. The ROM also has `texS << 16` with no `& 0xffff`.
- Packed step temp slot: ROM 0x58(sp), form 0x50(sp) (one more temp before it in the ROM).
- Rows 1202-1323 (later block): t4/t1, t3/t4 register names.
