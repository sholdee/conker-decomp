---
status: accepted (2026-12-06)
---
# Use earned saves to link playable routes

Chapter selection constructs progress, and attract playback supplies its own input. Neither proves that a player could
reach the next objective in normal play. Start the US story on blank EEPROM, select a new file and play through all nine
chapters to the ending, including required revisits. A route must show an action and its effect in the game.

Split the campaign where the game can save and resume. Record which checked route earned each starting save and the
digest of its raw image. For every route, including multiplayer, read the full 2,048-byte image independently from each
side at the end. Compare every byte even when the game left the save unchanged. Before a successor uses that save, cold
boot each side from its own image and verify the resumed progress. If progress between objectives does not survive a
save, replay the input prefix from the last earned save, or from blank at the beginning. This keeps long routes
reproducible within the capture limits.

After the story, finish a match in each of the seven multiplayer menu groups with at least two independently driven
controllers. Include selected three- and four-player matches in supported groups. Compare each route with two
independent reference runs. Match state, reads, fields and stereo samples on the native replay.

Run `port/ci.sh`, the US attract check and the affected routes for every change. The full suite grows with play time, so
run every route at each completed chapter and at each multiplayer milestone. ADR 0019 gives the builds that count.
[How the port is tested](../testing.md) · [Oracle decision](0002-oracle-defines-faithful.md)

Later, story cutscenes and short tests of play came first. The late campaign replay and the last multiplayer check keep
the order above. [Updated work order](0017-story-cutscenes-and-campaign-signoff.md)
