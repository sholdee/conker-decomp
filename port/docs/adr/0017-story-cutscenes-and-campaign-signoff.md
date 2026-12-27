---
status: accepted (2026-12-06)
---
# Compare story cutscenes first and keep one campaign replay for the end

The replay tests start with every reachable US single-player story cutscene and short gameplay tests. Identify triggers,
find reproducible inputs and investigate the first difference. Reuse each input recording across the original and native
builds.

The US ROM contains 483 sequence files in bank 06, addressed by level and sequence number. Inventory these files and
link them to normal story triggers. Include in-level sequences and reachable optional story branches. Record the
evidence for menu-only, multiplayer-only or unused entries. Keep uncertain entries open. A chapter menu row can play
several sequences. [US file inventory](../../../docs/formats/cutscene.md) ·
[Script triggers](../../../docs/formats/script.md)

For a story case, start before its trigger and let the sequence finish with normal input. Record its level, sequence,
slot, first field, natural finish, and next sequence or first return to gameplay. The original finish routine
distinguishes a skip from a natural finish and may start the next sequence immediately. Verify the handoff. A short
chapter-load witness supplies a starting point. Give full credit only to the intervals actually observed and compared.
One route can cover several scenes. [Game finish routine](../../../conker/src/game/Cutscene/Sequence/sequence.c)

Use two independent original runs and compare all four native builds across the full interval (ADR 0019 makes the two
Clang builds the gate; GCC results are information). Compare game state, controller and device reads, every video field,
queued and played stereo samples, and final EEPROM. Record the first failure and share it across affected cases.
Continue the 62-entry Chapters menu sweep and the seven multiplayer groups with the controllers that ADR 0014 names.
[Chapter-select gate](0016-chapter-select-sweep.md) · [Audio gate](0015-queued-and-played-audio.md)

Choose short gameplay tests that prove player actions, objectives or boss outcomes, chapter transitions, and checkpoint
or save/reload behavior. For the late campaign gate, require one continuous chain of ordinary play from blank EEPROM
through all nine chapters to the ending. Use a recorded player input stream, or replay segments linked by saves earned
on the preceding verified segment. Verify the raw save on both sides and its reload. If no recording covers a
transition, record that transition. [Earned-save rules](0014-routes-and-earned-saves.md)
