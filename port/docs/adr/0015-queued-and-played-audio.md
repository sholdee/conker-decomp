---
status: accepted (2026-12-06)
---
# Compare queued audio and played audio

During the Scaredy Birdy route, the original audio microcode writes to a buffer that the audio interface has already
accepted. At logic frame 9,476, after 29,064 video fields, the next 356 stereo pairs differ from their values when the
game queued the buffer. Both stock and corrected CPU runs show the overwrite.

For each route, compare every accepted DMA buffer and every span that the audio interface consumes through the last
measured video field. Preserve the buffer ordinal, span offset, length, order and sample values. Account for bytes still
queued at the stopping field. The reference and native runs each supply their own samples. The native run can use
measured device timing to locate a playback observation.

Freeze separate sample counts and SHA-256 digests for the two streams. A change to either stream fails the route and
identifies its first differing sample. Keep the released attract checks, including the comparison between submitted and
consumed samples for that recording.
