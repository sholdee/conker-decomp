---
status: accepted (2026-12-05)
---
# The port lives in the decompilation's repository

Platform code has its own directory, `conker/src` stays byte-matching, and port edits to game code are counted by a CI
limit. A port in a repository of its own drifts away from the matching source. The shared tree depends on the original
source staying readable. If that condition fails, an independent port repository can use the original tree unchanged.

The test of the condition (2026-12-04): a pilot ports the boot path up to the first pass of the main loop. A port edit
is a conditional on one macro with a `port:` comment at the site, and a CI check counts the sites against a limit file.
If a reviewer judges that the pilot's port edits make `conker/src` harder to read, the port moves to an independent
repository.

All four pilot builds matched the first STATE record and all 17 VALUE reads at the oracle's sync point.
The source review covered all 20 port edits, and 15 span ten lines or fewer. So the shared tree stays (2026-12-05).

Note of 2026-12-25: the port is part of the decompilation's repository. `port/tools/porteditcheck.py` counts the port
edits against `port/portedits_max.txt`.
