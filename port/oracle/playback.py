"""Validate original or native CPS1 playback, including unread DMA bytes at the final VI."""
from collections import deque
from dataclasses import dataclass
import hashlib
from itertools import zip_longest
from pathlib import Path
import struct

import avcapture


HEADER = struct.Struct(">8I")
SPAN, TAIL, END = 1, 2, 255


@dataclass(frozen=True)
class Tick:
    kind: str
    vi: int
    logic: int
    reads: int
    dispatches: int
    tasks: int
    value: int


def timing_rows(path):
    with Path(path).open(encoding="ascii") as stream:
        if stream.readline() != "CPT1\n":
            raise ValueError("missing CPT1 timing header")
        previous = (0, 0, 0, 0, 0)
        for ordinal, line in enumerate(stream):
            fields = line.split()
            if len(fields) != 7 or any(not x.isascii() or not x.isdecimal() for x in fields[1:]):
                raise ValueError(f"invalid AI timing row {ordinal}")
            row = Tick(fields[0], *map(int, fields[1:]))
            counters = row.vi, row.logic, row.reads, row.dispatches, row.tasks
            if any(x > 0xffffffff for x in (*counters, row.value)) or any(x < y for x, y in zip(counters, previous)):
                raise ValueError(f"invalid AI timing counter at {ordinal}")
            if row.tasks != previous[-1] + (row.kind == "task"):
                raise ValueError(f"invalid audio task count at {ordinal}")
            if row.kind == "end":
                if row.value != ordinal or row.vi <= previous[0] or stream.read(1):
                    raise ValueError("invalid AI timing footer")
                yield row
                return
            previous = counters
            if row.kind == "span":
                if not 0 < row.value <= 0x40000 or row.value % 8:
                    raise ValueError("invalid AI consumption size")
            elif row.kind not in ("poll", "submit", "retire", "task") or row.value:
                raise ValueError(f"invalid AI timing event {ordinal}")
            yield row
    raise ValueError("missing AI timing footer")


@dataclass(frozen=True)
class Record:
    kind: int
    index: int
    vi: int
    logic: int
    address: int
    offset: int
    size: int
    length: int
    pcm: bytes


def records(path):
    with avcapture.open_capture(Path(path)) as stream:
        if stream.read(4) != b"CPS1":
            raise ValueError("missing CPS1 header")
        spans = pairs = tails = 0
        previous_vi = 0
        while True:
            raw = stream.read(HEADER.size)
            if len(raw) != HEADER.size:
                raise ValueError("truncated CPS1 record or missing footer")
            kind, index, vi, logic, address, offset, size, length = HEADER.unpack(raw)
            pcm = b""
            if vi < previous_vi:
                raise ValueError("out-of-order playback VI")
            previous_vi = vi
            if kind == END:
                if (address, offset, size, length) != (spans, pairs, tails, 0) or stream.read(1):
                    raise ValueError("invalid CPS1 footer")
            elif kind in (SPAN, TAIL):
                if (not 0 < length <= 0x40000 or not size or offset + size > length or
                        (offset | size | length) % 8 or address % 4 or address + length > 0x800000):
                    raise ValueError(f"invalid playback DMA range at {index}")
                if kind == SPAN:
                    if tails:
                        raise ValueError("playback span follows pending tail")
                    pcm = stream.read(size)
                    if len(pcm) != size:
                        raise ValueError("truncated playback samples")
                    spans += 1
                    pairs += size//4
                else:
                    tails += 1
                    if tails > 2 or offset + size != length:
                        raise ValueError("invalid pending playback range")
            else:
                raise ValueError(f"unknown playback event {kind}")
            yield Record(kind, index, vi, logic, address, offset, size, length, pcm)
            if kind == END:
                return


@dataclass
class Stats:
    spans: int
    played_pairs: int
    played_sha256: str
    pending_ranges: tuple
    different_pairs: int


@dataclass
class Differences:
    changed_buffers: int
    first_changed_buffer: int


def accepted_events(path):
    vi = last_logic = 0
    with avcapture.open_capture(Path(path)) as stream:
        for event in avcapture.events(stream):
            if event.kind == avcapture.AUDIO:
                yield vi, event.frame, event
            else:
                vi += 1
                last_logic = event.frame
    yield vi, last_logic, None


def next_record(rows, kind):
    row = next(rows, None)
    if row is None or row.kind != kind:
        raise ValueError(f"missing or disordered playback record of kind {kind}")
    return row


@dataclass
class QueueEntry:
    accepted: avcapture.Event
    offset: int = 0

    def check(self, row, tick):
        e = self.accepted
        if ((row.index, row.address, row.offset, row.length, row.vi, row.logic) !=
                (e.ordinal, e.address, self.offset, len(e.payload), tick.vi, tick.logic)):
            raise ValueError(f"playback DMA {e.ordinal} address, offset, length or clock differs")


def verify(accepted_path, playback_path, clock_path, native=False):
    """Check CPS1 against CAV1 and the independent CPT1 device timeline."""
    accepted = accepted_events(accepted_path)
    played = records(playback_path)
    queue = deque()
    digest = hashlib.sha256()
    count = pairs = different = spans = 0
    pending = []
    allow_submit = False
    try:
        for tick in timing_rows(clock_path):
            if tick.kind == "poll":
                if allow_submit:
                    raise ValueError("accepted AI poll never submitted")
                allow_submit = len(queue) < 2
            elif tick.kind == "submit":
                if not allow_submit or len(queue) >= 2:
                    raise ValueError("AI submit without a successful poll")
                allow_submit = False
                vi, logic, e = next(accepted)
                if e is None or (vi, logic) != (tick.vi, tick.logic):
                    raise ValueError(f"accepted DMA {count} clock differs")
                if native and (e.address >> 29) in (4, 5):
                    e.address &= 0x1fffffff
                count += 1
                queue.append(QueueEntry(e))
            elif tick.kind == "span":
                row = next_record(played, SPAN)
                if not queue or tick.value != row.size:
                    raise ValueError("playback span differs from hardware timing")
                head = queue[0]
                head.check(row, tick)
                expected = head.accepted.payload[head.offset:head.offset+row.size]
                if row.pcm != expected:
                    different += sum(a != b for a, b in zip(struct.iter_unpack(">I", expected),
                                                             struct.iter_unpack(">I", row.pcm)))
                head.offset += row.size
                spans += 1
                pairs += row.size//4
                digest.update(row.pcm)
            elif tick.kind == "retire":
                if not queue or queue[0].offset != len(queue[0].accepted.payload):
                    raise ValueError("hardware retired a DMA before its last sample")
                queue.popleft()
            elif tick.kind == "end":
                if next(accepted) != (tick.vi, tick.logic, None):
                    raise ValueError("accepted capture and playback end at different VIs")
                for head in queue:
                    if head.offset == len(head.accepted.payload):
                        continue
                    row = next_record(played, TAIL)
                    head.check(row, tick)
                    pending.append((row.index, row.offset, row.size))
                end = next_record(played, END)
                if (end.index, end.vi, end.logic) != (count, tick.vi, tick.logic):
                    raise ValueError("playback footer horizon or accepted DMA count differs")
    finally:
        accepted.close()
        played.close()
    return Stats(spans, pairs, digest.hexdigest(), tuple(pending), different)


def compare(reference_path, candidate_path, stock_control=False):
    """Check every interval, pending range and sample. Stock may differ only in PCM."""
    changed = set()
    for ref, other in zip_longest(records(reference_path), records(candidate_path)):
        if ref is None or other is None:
            raise ValueError("playback event counts differ")
        if ref == other:
            continue
        if (ref.kind, ref.index, ref.vi, ref.logic, ref.address, ref.offset, ref.size, ref.length) != (
                other.kind, other.index, other.vi, other.logic, other.address, other.offset, other.size, other.length):
            raise ValueError(f"playback DMA {ref.index}, VI {ref.vi}: metadata differs")
        if stock_control:
            changed.add(ref.index)
        else:
            pos = next(i for i, (a, b) in enumerate(zip(ref.pcm, other.pcm)) if a != b)
            channel = ("left", "right")[pos % 4 // 2]
            expected = struct.unpack_from(">h", ref.pcm, pos & ~1)[0]
            actual = struct.unpack_from(">h", other.pcm, pos & ~1)[0]
            raise ValueError(f"playback DMA {ref.index}, VI {ref.vi}: stereo pair {(ref.offset + pos) // 4}, "
                             f"{channel}, expected {expected}, got {actual}")
    return Differences(len(changed), min(changed, default=-1))
