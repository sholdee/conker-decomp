---
status: accepted (2026-12-04)
---
# The first build is a 32-bit little-endian program; 64-bit comes before version 1

A compile probe finds 1,720 sites in 205 files that assume a 32-bit pointer, and 39 struct types are laid over file
bytes. A 32-bit build needs none of those sites changed, so the first milestone solves byte order only. Byte order is
handled by converters in the port's directory that run at load and follow `docs/formats`. The game's structs do not
change.

A 64-bit build is required for version 1. Its technique (8-byte pointers with a second struct set for file data, or game
memory below 4 GB with 32-bit pointer slots) is chosen after the first milestone by a measured pilot.

## Consequences

Until the 64-bit build exists, the port cannot run on macOS.
