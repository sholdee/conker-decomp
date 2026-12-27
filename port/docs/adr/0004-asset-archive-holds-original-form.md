---
status: accepted (2026-12-04)
---
# The asset archive is an O2R file that holds files in their original form

Note of 2026-12-25: this archive does not exist in the code. The port reads the ROM file at each start. The text below
is the design for a later version, and only its rule is in force: the project distributes no data of the game.

Amended on 2026-12-11: the archive holds each file in its packed ROM form, plus the rest of the ROM image, in place of
each file decompressed.

Amended on 2026-12-11 (a modified archive): an archive with a replaced file runs in free play with a notice. Strict
replay and the native recordings refuse it.

On the first run the port reads the user's ROM and writes an asset archive on the user's computer. Later runs read the
archive and need no ROM. The archive is an O2R file (a zip container), but its content is our own layout: each file in
its packed ROM form, and the rest of the ROM image, with the ROM's byte order and layout. At load the port rebuilds the
ROM image from them and converts to host form in memory, as it does for a ROM. We do not use libultraship's resource
types, so one conversion path serves the ROM and the archive, and the oracle tests the same code in both cases.

The game DMAs each packed file and unpacks it itself. The packed bytes are part of the game's state. The work area of
inflate is the memory of the shadow face flags. The DMA also leaves packed bytes in heap blocks that the game reads
before it writes them. A port that packs the files again does not give Rare's bytes. So only the packed form lets a run
from the archive equal a run from the ROM.

The archive is stamped with the ROM's sha1 and a layout version, and the port rebuilds it from the ROM when the stamp
does not match. Only these two values decide a rebuild. It also holds the data that the matching build takes from the
ROM (game text tables, fonts, the resource manifest). The project never distributes an archive: the user always supplies
the assets.

## Consequences

Other libultraship tools can open the container but cannot read the content.

A modified archive: a user can replace a file with one in the same packed form. Then the rebuilt image does not have the
ROM's sha1. Such an archive still runs in free play, with a notice. Strict replay and the native recordings (record,
replay, recover) refuse it with a clear message.
