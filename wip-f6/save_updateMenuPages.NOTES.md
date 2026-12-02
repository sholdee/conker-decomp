# save_updateMenuPages (debug), closeout round 2, F6 (2026-12-02): 1092 -> 821

File: frontend.c.form-821 (whole file, base = closeout2-f6-fe; the function holds the debug form).
Found: the two roster reset loops at the end use a third local `s32 k`, declared in the slot of US's `s16 unused`.
(Sweep of all loop-variable choices with i, j, k: scratch sweep, best 821 for "roster loop j / index i, pad loop i,
reset loops k" and its symmetric forms.)

Open:
- Pad loop: ROM i = a0, stick value = a1, 2*i = a3, cont = t0; form i = a1, stick = a0, 2*i = t0, cont = a3.
  Constant 1: ROM a1, form a3.
- The ROM reads gMenuState->menu into v0 for the switch and reads it again for music_postEvent on every path.
  The form keeps the switch's value in a1 for the call on the default path. This is likely the root: a1 is
  then not free for the constant 1.
- Tried without gain: `j = gMenuState->menu; switch (j)` (1481), the call in both arms (1489), `default: break;`,
  a final `return;`.
- Permuter with fakes (34k iterations): 755 (output-755-1), fakes only.
