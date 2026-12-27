#!/usr/bin/env python3
"""Compare ordered US VI surfaces and interleaved stereo AI buffers in CAV1 files."""
import argparse
import sys
from dataclasses import dataclass
import gzip
import hashlib
from itertools import zip_longest
from pathlib import Path
import struct

HEADER = struct.Struct(">9I")
BLANK, PICTURE, AUDIO, END = 1, 2, 3, 255
# The cursor word of a native picture of a development replay (viclock.run): DEVELOPMENT, or
# DEVELOPMENT | 1 for a marked field. A strict comparison refuses both.
DEVELOPMENT = 0x44455600


@dataclass
class Event:
    kind: int
    ordinal: int
    ready: int
    frame: int
    cursor: int
    address: int
    a: int
    b: int
    payload: bytes


@dataclass
class Counts:
    video: int = 0
    pictures: int = 0
    buffers: int = 0
    samples: int = 0
    nonzero_buffers: int = 0
    changed_buffers: int = 0
    first_changed_buffer: int = -1
    picture_sha256: str = ""
    pcm_sha256: str = ""
    marked_fields: int = 0
    marked_differences: int = 0
    first_marked_difference: int = -1


def events(stream):
    if stream.read(4) != b"CAV1":
        raise ValueError("missing CAV1 header")
    video = audio = 0
    while True:
        header = stream.read(HEADER.size)
        if len(header) != HEADER.size:
            raise ValueError("truncated event header or missing footer")
        kind, ordinal, ready, frame, cursor, address, a, b, size = HEADER.unpack(header)
        if kind == END:
            if (ordinal, a, b, size) != (video + audio, video, audio, 0) or stream.read(1):
                raise ValueError("invalid footer counts or trailing bytes")
            return
        if ready not in (0, 1):
            raise ValueError("invalid oracle ready flag")
        if kind == AUDIO:
            if ordinal != audio:
                raise ValueError(f"AI buffer ordinal {ordinal}, expected {audio}")
            if not 1 <= a <= 192000 or b != 2 or not 0 < size <= 0x40000 or size % 4:
                raise ValueError(f"invalid AI buffer format or size at {ordinal}")
            audio += 1
        elif kind in (PICTURE, BLANK):
            if ordinal != video:
                raise ValueError(f"VI ordinal {ordinal}, expected {video}")
            if kind == PICTURE and (not 0 < a <= 1024 or not 0 < b <= 1024 or size != 2 * a * b):
                raise ValueError(f"invalid VI surface size at {ordinal}")
            if kind == BLANK and (a or b or size):
                raise ValueError(f"unexpected data on blank VI {ordinal}")
            video += 1
        else:
            raise ValueError(f"unknown event kind {kind}")
        data = stream.read(size)
        if len(data) != size:
            raise ValueError(f"truncated payload at event {kind}/{ordinal}")
        yield Event(kind, ordinal, ready, frame, cursor, address, a, b, data)


def compare(reference, candidate, native=False, stock_control=False, development=False, kinds=None):
    """Raise ValueError at the first difference. With development, a native field whose
    cursor word is DEVELOPMENT | 1 is marked: a marked field that differs is counted, not raised. With KINDS, only
    the events of those kinds are compared (the campaign check compares the VI fields and the AI buffers apart)."""
    stats = Counts()
    pixels, pcm = hashlib.sha256(), hashlib.sha256()
    left_events, right_events = events(reference), events(candidate)
    if kinds is not None:
        left_events = (e for e in left_events if e.kind in kinds)
        right_events = (e for e in right_events if e.kind in kinds)
    for left, right in zip_longest(left_events, right_events):
        if left is None or right is None:
            raise ValueError("different number of recorded events")
        prefix = f"logic frame {left.frame}, event {left.kind}/{left.ordinal}"
        for field in ("kind", "ordinal", "ready", "frame", "a", "b"):
            expected, actual = getattr(left, field), getattr(right, field)
            if expected != actual:
                label = field
                if field in ("a", "b"):
                    label = (("sample rate", "channels") if left.kind == AUDIO else ("width", "height"))[field == "b"]
                raise ValueError(f"{prefix}: {label}, expected {expected}, got {actual}")
        if len(left.payload) != len(right.payload):
            raise ValueError(f"{prefix}: expected {len(left.payload)} payload bytes, got {len(right.payload)}")
        address = right.address
        # Native graphics and audio allocations live in N64 RAM. The capture
        # can carry its physical address or its cached or uncached CPU alias.
        if native and right.kind != BLANK and (address >> 29) in (4, 5):
            address &= 0x1fffffff
        if left.address != address:
            raise ValueError(f"{prefix}: buffer address, expected {left.address:#010x}, got {right.address:#010x}")
        if not native and left.cursor != right.cursor:
            raise ValueError(f"{prefix}: reference stream cursor differs")
        if native and right.kind == PICTURE and (right.cursor & ~1) == DEVELOPMENT and not development:
            raise ValueError(f"{prefix}: a field of a development replay; the strict comparison refuses it")
        marked = development and native and right.kind == PICTURE and right.cursor == DEVELOPMENT | 1
        stats.marked_fields += marked
        if marked and left.payload != right.payload:
            if stats.marked_differences == 0:
                stats.first_marked_difference = left.ordinal
            stats.marked_differences += 1
            stats.video += 1
            stats.pictures += 1
            pixels.update(right.payload)
            continue
        if left.payload != right.payload and stock_control and left.kind == AUDIO:
            if stats.changed_buffers == 0:
                stats.first_changed_buffer = left.ordinal
            stats.changed_buffers += 1
        elif left.payload != right.payload:
            pos = next(i for i, (x, y) in enumerate(zip(left.payload, right.payload)) if x != y) // 2
            if left.kind == AUDIO:
                channel = ("left", "right")[pos % 2]
                location = f"stereo sample {pos // 2}, {channel}"
                signed = True
            else:
                location = f"pixel ({pos % left.a}, {pos // left.a})"
                signed = False
            values = [int.from_bytes(x.payload[2 * pos:2 * pos + 2], "big", signed=signed) for x in (left, right)]
            raise ValueError(f"{prefix}: {location}, expected {values[0]}, got {values[1]}")
        if left.kind == AUDIO:
            pcm.update(right.payload)
            stats.buffers += 1
            stats.samples += len(left.payload) // 4
            stats.nonzero_buffers += bool(left.payload.strip(b"\0"))
        else:
            stats.video += 1
            stats.pictures += left.kind == PICTURE
            pixels.update(right.payload)
    stats.picture_sha256 = pixels.hexdigest()
    stats.pcm_sha256 = pcm.hexdigest()
    return stats


def open_capture(path):
    with path.open("rb") as stream:
        compressed = stream.read(2) == b"\x1f\x8b"
    return gzip.open(path, "rb") if compressed else path.open("rb")


def require_attract(stats):
    counts = (stats.video, stats.pictures, stats.buffers, stats.samples, stats.nonzero_buffers)
    if counts != (6127, 6115, 3052, 2242224, 2503):
        raise ValueError(f"incomplete or changed US attract output counts {counts}")
    if stats.picture_sha256 != "a2898cf81f149dea9ea7fc2778b7352e7503ece78e8372f5b0a23f79221210a8":
        raise ValueError("US attract visible framebuffer digest differs")
    if stats.pcm_sha256 != "e893ad848640e1ce9e9ca4016f0928efc1846267e61c27c99c052c8180c6aeaa":
        raise ValueError("US attract corrected PCM digest differs")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("reference", type=Path)
    parser.add_argument("candidate", type=Path)
    parser.add_argument("--native", action="store_true", help="compare physical RAM addresses and omit the host-specific trace cursor")
    parser.add_argument("--stock-control", action="store_true",
                        help="compare a stock CPU capture with the corrected CPU, allowing only PCM differences")
    parser.add_argument("--attract", action="store_true", help="require the measured full US attract counts")
    parser.add_argument("--development", action="store_true",
                        help="report, not raise, differences in the marked fields of a development replay")
    args = parser.parse_args()
    try:
        with open_capture(args.reference) as left, open_capture(args.candidate) as right:
            stats = compare(left, right, args.native, args.stock_control, args.development)
        if args.attract:
            require_attract(stats)
            if args.stock_control and (stats.first_changed_buffer, stats.changed_buffers) != (571, 2479):
                raise ValueError("stock CPU audio control differs from the qualified US capture")
        if not stats.pictures or not stats.nonzero_buffers:
            raise ValueError("run contains no pictures or no non-silent audio buffers")
    except (ValueError, OSError, EOFError) as error:
        parser.exit(1, f"output comparison failed: {error}\n")
    if args.stock_control:
        print(f"Stock CPU control: {stats.video} VI fields and all DMA headers match, "
              f"{stats.changed_buffers} AI buffers differ, first at {stats.first_changed_buffer}")
        return
    if args.development:
        print(f"DEVELOPMENT REPLAY, NOT STRICT: {stats.marked_fields} marked VI fields, {stats.marked_differences} "
              f"of them differ (first {stats.first_marked_difference}). Every other event matches")
    print(f"{stats.video} VI events ({stats.pictures} visible), {stats.buffers} AI buffers, "
          f"{stats.samples} stereo sample pairs ({stats.nonzero_buffers} non-silent buffers) match"
          + (" or are marked" if args.development else ""))
    if args.development:
        # Like orccompare.py: a development result is never a strict pass, so a full match exits with 3.
        print("development replay, not a strict result")
        sys.exit(3)


if __name__ == "__main__":
    main()
