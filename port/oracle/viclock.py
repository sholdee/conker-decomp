#!/usr/bin/env python3
"""Pack independent VI and CPU timing, then clock native display requests and AI buffers."""
import argparse
from dataclasses import dataclass
from itertools import zip_longest
from pathlib import Path
import struct
import zlib

import avcapture

READY, MODE, BLACK, SWAP, CLEAR_BEGIN, CLEAR_END, AI, STATE, GFX_DONE = range(1, 10)
# Only the campaign AV check's journals have these (port/src/replay/avout.c): the start of the drain at a cut, and with
# PORT_ORACLE_AV_PLAYED the audio tasks and their writes (native_played.py).
DRAIN, AUDIO_TASK, AUDIO_WRITE = 10, 11, 12
END, VI = 255, 16
NATIVE = struct.Struct(">8I")
TICK = struct.Struct(">4I")
PROGRESS = 0xffffffff
DISPLAY = (READY, MODE, BLACK, SWAP, CLEAR_BEGIN, CLEAR_END, GFX_DONE)


def measured_ticks(path):
    """Use CPU control calls, VI interrupts, AI_LEN reads and CPU clear-loop counters."""
    ready = mode = clearing = False
    reads = progress = 0
    clear_pc = None
    with path.open() as stream:
        for line in stream:
            fields = line.split()
            if fields[:2] == ["#", "clear"]:
                clear_pc = int(fields[2], 16)
                progress = int(fields[3])
                continue
            if not fields or fields[0] == "#":
                continue
            kind, frame, _, initialized = fields[:4]
            if bool(int(initialized)) and not ready:
                ready = True
                yield READY, 0, 0, 0
            if kind == "entered_mode":
                mode = True
                yield MODE, 0, 0, 0
            elif kind == "endgfx":
                yield GFX_DONE, 0, 0, 0
            elif kind == "entered_black":
                yield BLACK, 0, 0, 0
            elif kind == "entered_swap":
                yield SWAP, 0, 0, 0
            elif mode and kind == "entered_bootclear":
                if clearing:
                    raise ValueError("nested framebuffer clear")
                clearing = True
                yield CLEAR_BEGIN, 0, 0, 0
            elif mode and kind == "returned_bootclear":
                if not clearing:
                    raise ValueError("unsolicited framebuffer clear return")
                clearing = False
                yield CLEAR_END, 0, 0, 0
            elif kind == "ai_len_read":
                if int(fields[11]) != 4:
                    raise ValueError("unexpected AI_LEN reader")
                reads += 1
            elif kind == "VI":
                done = PROGRESS
                if clearing:
                    if clear_pc not in (0x10003b30, 0x10003ba8):
                        raise ValueError("unknown CPU location during visible framebuffer clear")
                    # Store a buffer selector and an offset, independent of the pixels.
                    done = progress | (0x80000000 if clear_pc == 0x10003ba8 else 0)
                yield VI, int(frame), reads, done
                clear_pc = None
    if not (ready and mode) or clearing:
        raise ValueError("incomplete VI timing trace")


def trace_rows(path):
    with path.open("rb") as src:
        if src.read(4) != b"VIT1":
            raise ValueError("invalid VI timing magic")
        checksum = src.read(4)
        if len(checksum) != 4:
            raise ValueError("truncated VI timing header")
        yield int.from_bytes(checksum, "big")
        while data := src.read(TICK.size):
            if len(data) != TICK.size:
                raise ValueError("truncated VI clock")
            yield TICK.unpack(data)


def pack(recording, first, repeat, out, logic_frames=None):
    """Write the VI clock of RECORDING from two independent clock captures, which must give the same ticks.

    Without logic_frames: the US attract clock, which must hold the whole 2,400-frame run. With logic_frames N (a
    campaign segment, port/oracle/campaign_av.py): the clock ends at the last VI field of logic frame N or before.
    The captures must have a field of a later frame. A comparison that ends inside a capture drains the native at
    this cut (graphics_completions). Return the counts of the clock: fields, tail_fields (the
    fields of logic frame N) and gfx_completions (graphics tasks that complete before the last field)."""
    raw = recording.read_bytes()
    if raw[:4] != b"ORC1":
        raise ValueError("expected an ORC1 recording")
    if first.samefile(repeat):
        raise ValueError("two independent timing captures are required")
    if logic_frames is not None and logic_frames < 1:
        raise ValueError("a campaign VI clock needs at least one logic frame")
    steps = bytearray()
    horizon = 0
    fields = completions = eligible_completions = tail = last_frame = measured = 0
    for a, b in zip_longest(measured_ticks(first), measured_ticks(repeat)):
        if a != b:
            raise ValueError(f"two independent clock measurements differ after {measured} fields")
        if a[0] == VI:
            if a[1] < last_frame:
                raise ValueError(f"VI field {measured} goes back to logic frame {a[1]}")
            last_frame = a[1]
            measured += 1
        if logic_frames is not None and last_frame > logic_frames:
            continue
        steps.extend(TICK.pack(*a))
        if a[0] == GFX_DONE:
            completions += 1
        if a[0] == VI:
            fields += 1
            tail += a[1] == logic_frames
            horizon = len(steps)
            eligible_completions = completions
    if logic_frames is None:
        if fields != 6127:
            raise ValueError(f"incomplete US attract VI trace ({fields} fields)")
        # One more original task completes after the last measured retrace.
        if eligible_completions != 2400:
            raise ValueError(f"expected 2400 graphics completions through the last VI, got {eligible_completions}")
    elif last_frame <= logic_frames:
        # Only a field of a later frame shows that logic frame N is complete in the captures.
        raise ValueError(f"the clock captures end at logic frame {last_frame}, with no field after logic frame "
                         f"{logic_frames}")
    out.write_bytes(b"VIT1" + struct.pack(">I", zlib.crc32(raw)) + steps[:horizon])
    return {"fields": fields, "tail_fields": tail, "gfx_completions": eligible_completions}


def graphics_completions(timing):
    """The graphics completions of a clock, all before its last field: the count that the native drains to at a cut
    (PORT_ORACLE_FINAL_GFX)."""
    ticks = trace_rows(timing)
    next(ticks)
    return sum(kind == GFX_DONE for kind, _, _, _ in ticks)


def tail_fields(timing, logic_frames):
    ticks = trace_rows(timing)
    next(ticks)
    return sum(kind == VI and frame == logic_frames for kind, frame, _, _ in ticks)


@dataclass
class Native:
    kind: int
    seq: int
    frame: int
    arg: int
    address: int
    width: int
    height: int
    size: int
    position: int

    def data(self, stream):
        stream.seek(self.position)
        data = stream.read(self.size)
        if len(data) != self.size:
            raise ValueError(f"truncated native payload at {self.seq}")
        return data


def index_native(stream, development=False, drain=None):
    """Return the display operations, accepted AI buffers and STATE frames of a native journal.

    A journal of the campaign AV check can drain at its cut (port/src/platform/os.c): after DRAIN, the
    native runs until its graphics completions reach the DRAIN count, and the journal ends at that completion.
    The display operations up to it are returned and compared. The AI buffers after DRAIN are not: they come after
    the last compared field (run checks it). They go to drain["audio"], with drain["target"] and drain["start"] (the
    completions when the drain started) and drain["audio_tasks"] (the AUDIO_TASK rows after DRAIN). The audio task
    rows (AUDIO_TASK, AUDIO_WRITE) are for native_played.py, which uses the drain's too."""
    # A development replay (port/src/replay/devreplay.h) writes NVD1. Only a
    # development run reads it, so its fields never pass as a strict result.
    magic = stream.read(4)
    if magic == b"NVD1" and not development:
        raise ValueError("native AV journal of a development replay; the strict check refuses it")
    if magic != (b"NVD1" if development else b"NVO1"):
        raise ValueError("invalid native AV header")
    display, audio, states = [], [], [0]
    seq = completions = last_dispatch = 0
    target = None
    drained = []
    drain_tasks = 0
    while True:
        h = stream.read(NATIVE.size)
        if len(h) != NATIVE.size:
            raise ValueError("native AV recording ends before footer")
        e = Native(*NATIVE.unpack(h), stream.tell())
        if e.seq != seq:
            raise ValueError("native AV event sequence differs")
        if e.kind == END:
            if e.size or stream.read(1):
                raise ValueError("invalid native AV footer")
            if target is not None and completions != target:
                raise ValueError(f"the drain at the cut ends with {completions} of {target} graphics completions")
            if drain is not None and target is not None:
                drain.update(target=target, start=start, audio=drained, audio_tasks=drain_tasks)
            return display, audio, states
        if target is not None and completions == target:
            raise ValueError(f"native AV event {seq} follows the drained completion")
        if e.kind == DRAIN:
            if target is not None or e.arg <= completions or e.width != completions or e.size:
                raise ValueError("invalid native drain")
            target, start = e.arg, completions
        elif e.kind == STATE:
            if target is not None:
                raise ValueError("native STATE in the drain at the cut")
            if e.frame != len(states) or e.size:
                raise ValueError("out-of-order native STATE")
            states.append(e.frame)
        elif e.kind == AI:
            if not e.arg or e.arg <= last_dispatch or not 0 < e.size <= 0x40000 or e.size % 8:
                raise ValueError("invalid native accepted AI buffer")
            last_dispatch = e.arg
            (audio if target is None else drained).append(e)
        elif e.kind == AUDIO_TASK:
            if e.size:
                raise ValueError("unexpected native audio task payload")
            drain_tasks += target is not None
        elif e.kind == AUDIO_WRITE:
            if not e.size or e.size % 8:
                raise ValueError("invalid native audio write")
        elif e.kind in DISPLAY:
            if e.kind in (SWAP, CLEAR_BEGIN, CLEAR_END, GFX_DONE):
                if not (0 < e.width <= 1024 and 0 < e.height <= 1024 and e.size == 4 * e.width * e.height):
                    raise ValueError("invalid native framebuffer extent")
                if e.kind == GFX_DONE and e.arg & ~(3 if development else 0):
                    raise ValueError("invalid native framebuffer marks")
                completions += e.kind == GFX_DONE
            elif e.size:
                raise ValueError("unexpected native control payload")
            display.append(e)
        else:
            raise ValueError(f"unknown native AV event {e.kind}")
        stream.seek(e.size, 1)
        seq += 1


def run(recording, timing, source, out, development=False, drain=None):
    """Write the native fields in CAV1 form. In a development replay, the cursor word of a picture is
    avcapture.DEVELOPMENT, with bit 0 set when a marked graphics task drew into the framebuffer that it shows
    (the GFX_DONE argument). A DRAIN dict gets the journal's drain (index_native); every AI buffer of the drain must
    come after the last field."""
    ticks = trace_rows(timing)
    if next(ticks) != zlib.crc32(recording.read_bytes()):
        raise ValueError("VI clock was measured for another recording")
    with source.open("rb") as native, out.open("wb") as dst:
        drained = {}
        ops, audio, states = index_native(native, development, drained)
        if drain is not None:
            drain.update(drained)
        marks = 0
        dst.write(b"CAV1")
        d = n = vi = 0
        ready, black, latched_black = 0, True, True
        selected = pending = None
        width, frame, dispatches = 0, 0, 0
        surfaces = {}
        clear = None

        def write(kind, seq, logic, address, a, b, data=b"", cursor=0):
            dst.write(avcapture.HEADER.pack(kind, seq, ready, logic, cursor, address, a, b, len(data)))
            dst.write(data)

        for kind, clock_frame, reads, progress in ticks:
            if kind in DISPLAY:
                if d >= len(ops) or ops[d].kind != kind:
                    raise ValueError(f"native display operation {d}: expected {kind}")
                op = ops[d]
                d += 1
                if kind == READY:
                    ready = 1
                elif kind == MODE:
                    black = (op.arg & 0x3ff) == 0
                    width = op.width
                elif kind == BLACK:
                    black = bool(op.arg)
                elif kind in (SWAP, GFX_DONE):
                    data = op.data(native)
                    split = op.size // 2
                    for slot in (0, 1):
                        addr = surfaces[slot][0] if slot in surfaces else 0
                        if kind == SWAP and slot == op.arg:
                            addr = op.address
                        surfaces[slot] = (addr, op.width, op.height, data[slot * split:(slot + 1) * split])
                    if kind == GFX_DONE:
                        marks = op.arg
                    if kind == SWAP:
                        if op.arg not in (0, 1):
                            raise ValueError("native swap uses unknown framebuffer slot")
                        pending = op.arg
                elif kind == CLEAR_BEGIN:
                    if d >= len(ops) or ops[d].kind != CLEAR_END or (op.width, op.height) != (ops[d].width, ops[d].height):
                        raise ValueError("incomplete or resized framebuffer clear")
                    clear = (op, op.data(native), ops[d].data(native))
                    marks = 0  # the CPU fills both framebuffers: a field during the clear is not marked
                elif kind == CLEAR_END:
                    if clear is None:
                        raise ValueError("native framebuffer clear end without entry")
                    split = op.size // 2
                    for slot, (address, w, h, _) in surfaces.items():
                        surfaces[slot] = (address, w, h, clear[2][slot * split:(slot + 1) * split])
                    clear = None
                continue
            if kind != VI or clock_frame < frame or clock_frame >= len(states) or reads < dispatches:
                raise ValueError("invalid VI timing input")
            frame, dispatches = states[clock_frame], reads
            # Each native acceptance identifies its independently timed CPU
            # AI_LEN read. The original queue write has no intervening VI.
            while n < len(audio) and audio[n].arg <= reads:
                e = audio[n]
                write(avcapture.AUDIO, n, e.frame, e.address, e.width, e.height, e.data(native))
                n += 1
            if latched_black or selected is None:
                write(avcapture.BLANK, vi, frame, 0, 0, 0)
            else:
                address, w, h, data = surfaces[selected]
                if w != width:
                    raise ValueError("VI mode and native surface width differ")
                if clear is not None:
                    op, before, after = clear
                    pixels = op.width * op.height
                    if progress == PROGRESS or (progress & 0x7fffffff) > pixels or (w, h) != (op.width, op.height):
                        raise ValueError("invalid VI interrupt during CPU clear")
                    done = (progress >> 31) * pixels + (progress & 0x7fffffff)
                    origin = selected * 2 * pixels
                    cut = origin + max(0, min(pixels, done - selected * pixels)) * 2
                    data = after[origin:cut] + before[cut:origin + 2 * pixels]
                write(avcapture.PICTURE, vi, frame, address, w, h, data,
                      avcapture.DEVELOPMENT | (marks >> selected & 1) if development else 0)
            selected, latched_black = pending, black
            vi += 1
        if (d, n, frame) != (len(ops), len(audio), len(states) - 1) or clear is not None:
            raise ValueError("unused native display, audio or logic events")
        if any(e.arg <= dispatches for e in drained.get("audio", ())):
            raise ValueError("a native AI buffer of the drain belongs to a compared field")
        write(avcapture.END, vi + n, frame, 0, vi, n)
        return sum(op.kind == GFX_DONE for op in ops)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    sub = parser.add_subparsers(dest="command", required=True)
    for key, args in (("pack", ("recording","first","repeat","out")), ("run", ("recording","timing","source","out"))):
        cmd = sub.add_parser(key)
        for arg in args:
            cmd.add_argument(arg, type=Path)
        if key == "pack":
            cmd.add_argument("--logic-frames", type=int,
                             help="a campaign clock: end at the last VI field of this logic frame or before")
        if key == "run":
            cmd.add_argument("--development", action="store_true",
                             help="read the NVD1 journal of a development replay and mark its fields")
    args = vars(parser.parse_args())
    action = args.pop("command")
    try:
        (pack if action == "pack" else run)(**args)
    except (ValueError, OSError) as e:
        parser.exit(1, f"VI clock: {e}\n")


if __name__ == "__main__":
    main()
