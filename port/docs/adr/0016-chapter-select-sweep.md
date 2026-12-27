---
status: accepted (2026-12-06)
---
# Load every US chapter-select entry

The replay tests need a short replay of every selectable row in the US Chapters menu. Its nine category sizes include
one heading each. Subtracting those headings gives 62 scenes, including cutscenes. Rows that lead to the same level can
start different tasks or use different spawn points. Identify each case by its chapter and row.
[US front-end table](../../../conker/src/game/Save/FrontEnd/frontend.c)

Start with a blank EEPROM and use controller input to enter the unlock cheat on the Cheats screen. Record the game's
acknowledgement and show that a previously locked late entry becomes selectable. A shared recording prefix can be
replayed for each entry. Use the ordinary Chapters menu to launch every scene. Record the menu label and the task,
level, spawn and first observable milestone from the US original. For gameplay, perform one deliberate input and observe
its effect. For a cutscene, observe a reproducible cue or scripted transition. A held loading frame cannot satisfy
either condition.

Two independent original runs establish each case. Compare the four native builds through its milestone (ADR 0019 makes
the two Clang builds the gate; GCC results are information), including state, device reads, controller samples, video
fields, queued and played audio, and final EEPROM. Count each chapter/row exactly once and retain the first difference
for any failed or stalled case. All 62 must pass.

Note of 2026-12-25: 61 of the 62 entries pass. The replay of chapter 2, row 1 stops at STATE 6,561 of 7,530, because the
replay format does not hold the order of two sound events there. With the order of the original, set in a debugger, all
7,530 STATE records are equal. This is a known limit of the replay format.

Chapter selection initializes progress for the selected scene. The campaign therefore keeps its own blank start, earned
saves, transitions and ending. Keep chapter-select save files separate from campaign saves.
[Campaign decision](0014-routes-and-earned-saves.md)
