#!/usr/bin/env python3
"""Pack an A542 sidecar from matching oracle streams and their audio measurements.

Each capture directory holds stream.bin, run.json, and audio-capture.json. A new capture declares its
audio_dispatch_layout in run.json. It can be ai-length (start byte, end byte, samples, AI words) or
frame-and-ai-length (the same rows with the logic frame before AI words). Both runs need the trace
code CRC, recording mode, and the initialization and allocation-failure counters. Capture dispatches
before and after the requested interval so that both ends of the timing data can be checked.
"""
import argparse
from bisect import bisect_left, bisect_right
from collections import deque
import json
from pathlib import Path
import struct
import sys
import zlib

import orc

MAGIC = 0x32343541
STARTUP_ENTRY, STARTUP_TABLES, STARTUP_RETURN = 2, 4, 3
PHASES = {STARTUP_ENTRY: 0x80000000, STARTUP_TABLES: 0x40000000}
FIRST_CLIENT = 0xC0000000
POSITION_MASK = 0x3FFFFFFF
VALUE_SOURCES = (1, 2, 3, 4, 5, 10, 11, 12)  # port/src/replay/oraclevalue.c
MAIN_THREAD, AUDIO_THREAD = 3, 4  # the OSThread ids of boot_mainThread and audio_threadMain

# The archived readers of the experiment on the buffer lengths predate the audio_dispatch_layout field. Their trace code
# CRCs identify the two measured row layouts. Earlier traces used four words but stored a logic frame in word four.
ARCHIVED_LAYOUTS = {0x332DB0B4: "ai-length", 0xBA92D8E0: "frame-and-ai-length"}
DISPATCH_WIDTHS = {"ai-length": 4, "frame-and-ai-length": 5}
CORE_SETTINGS = (
    ("emumode", "emu_mode"),
    ("randomize_interrupt", "randomize_interrupt"),
    ("save_type", "save_type"),
    ("count_per_op", "count_per_op"),
    ("rdram_bytes", "rdram_bytes"),
    ("sched_inframe_writes", "sched_inframe_writes"),
    ("unhooked_init_calls", "unhooked_init_calls"),
)


def read_capture(path, heap_failures=0):
    """heap_failures: the recording's heap_alloc_failures when it has a heap refusal list (the capture then has the
    same refused calls), else 0."""
    raw = (path / "stream.bin").read_bytes()
    measurement = (path / "audio-capture.json").read_bytes()
    run = json.loads((path / "run.json").read_bytes())
    if (not isinstance(run, dict) or run.get("status") != 0 or run.get("drops") != 0 or
            run.get("bytes") != len(raw) or len(raw) % 4):
        raise ValueError(f"{path}: incomplete recording or inconsistent capture metadata")
    for field in ("mode", "heap_alloc_failures", "sound_alloc_failures"):
        expected = heap_failures if field == "heap_alloc_failures" else 0
        if type(run.get(field)) is not int or run[field] != expected:
            raise ValueError(f"{path}: {field} must be present and "
                             + (f"{expected}, the recording's" if expected else "zero"))
    code_crc = run.get("code_crc")
    if type(code_crc) is not int or not 0 < code_crc <= 0xFFFFFFFF:
        raise ValueError(f"{path}: invalid trace code CRC")
    unhooked = run.get("unhooked_init_calls")
    if type(unhooked) is not int or not 0 <= unhooked <= 0xFFFFFFFF:
        raise ValueError(f"{path}: invalid unhooked_init_calls")
    return raw, measurement, run


def check_core_settings(run, header):
    for capture_field, recording_field in CORE_SETTINGS:
        if run.get(capture_field) != header[recording_field]:
            raise ValueError(f"capture {capture_field} differs from the recording")


def dispatch_width(run):
    archived = ARCHIVED_LAYOUTS.get(run["code_crc"])
    layout = run.get("audio_dispatch_layout", archived)
    if not isinstance(layout, str) or layout not in DISPATCH_WIDTHS or (archived and layout != archived):
        raise ValueError("unknown audio dispatch layout for this capture")
    return DISPATCH_WIDTHS[layout]


def measurement_rows(data, key, widths):
    rows = data.get(key) if isinstance(data, dict) else None
    if not isinstance(rows, list) or any(
        not isinstance(row, list) or len(row) not in widths or any(type(field) is not int for field in row)
        for row in rows
    ):
        raise ValueError(f"invalid {key} measurements")
    if rows and any(len(row) != len(rows[0]) for row in rows):
        raise ValueError(f"inconsistent {key} row widths")
    return rows


def check_measurements(data, offsets, width):
    dispatch = measurement_rows(data, "dispatch", (width,))
    startup = measurement_rows(data, "startup", (4, 5))
    previous_end = previous_frame = 0
    for index, (start, end, samples, *rest) in enumerate(dispatch):
        # At a shared cursor the observed frame can advance, but it cannot go backwards.
        frame = rest[0] if width == 5 else None
        if (start < previous_end or end < start or start not in offsets or end not in offsets or
                (frame is not None and (frame < previous_frame or frame not in offsets[start])) or samples <= 0 or
                not 0 <= rest[-1] <= 0xFFFFFFFF // 4):
            raise ValueError(f"invalid dispatch {index}: {dispatch[index]}")
        previous_end = end
        if frame is not None:
            previous_frame = frame

    ends = [row[1] for row in dispatch]
    previous_offset = previous_work = 0
    previous_phase = STARTUP_RETURN
    next_phases = {
        STARTUP_RETURN: (STARTUP_ENTRY,),
        STARTUP_ENTRY: (STARTUP_TABLES, STARTUP_RETURN),
        STARTUP_TABLES: (STARTUP_RETURN,),
    }
    for index, (offset, completed, frame, phase, *thread) in enumerate(startup):
        # A row without a thread is from an older capture, of the main thread. The main thread's ordered offset
        # fixes its frame exactly. A sequence can also start a stream on the audio thread, inside a synth
        # dispatch (controller 0x1A, audio_ctrlMp3Start). Its frame can be the old one, as for a dispatch.
        # Startup can return before the tables are ready. The return has no replay hook, so its work must
        # match the last entry or table boundary that replay can reach.
        thread = thread[0] if thread else MAIN_THREAD
        if (offset not in offsets or thread not in (MAIN_THREAD, AUDIO_THREAD) or
                (offsets[offset][0] != frame if thread == MAIN_THREAD else frame not in offsets[offset]) or
                offset < previous_offset or
                completed < previous_work or not bisect_left(ends, offset) <= completed <= bisect_right(ends, offset) or
                phase not in next_phases[previous_phase] or (phase == STARTUP_RETURN and completed != previous_work)):
            raise ValueError(f"invalid startup event {index}: {startup[index]}")
        previous_offset, previous_work, previous_phase = offset, completed, phase
    if previous_phase != STARTUP_RETURN:
        raise ValueError("startup measurements end inside an MP3 startup")
    return dispatch, startup


def same_record(expected, actual, sites):
    # STATE's rendered frame number is the only field that observers can count differently.
    kind, thread, data = expected
    if kind == orc.STATE:
        other_kind, other_thread, other_data = actual
        return (kind, thread, data[:1], data[2:]) == (other_kind, other_thread, other_data[:1], other_data[2:])
    if kind in (orc.COUNT, orc.TIME):
        # oracle.py pack stores the index. The raw stream still has the build's site code.
        expected = (kind, thread, [sites[data[0]][3], *data[1:]])
    return expected == actual


def timing_boundary(record):
    kind, thread, payload = record
    return thread == orc.MAIN_THREAD and (
        kind in (orc.MSG, orc.STATE) or kind == orc.VALUE and payload[0] in VALUE_SOURCES)


def check_boundary(bounds, position, work):
    # At one recording word the phase bits go down: FIRST_CLIENT, START, TABLES, then the normal boundary. The game
    # can start more than one MP3 stream before its next main-thread record (seg11, logic frame 21,915). So a START
    # can also follow a START or a TABLES of the same word, and the startups keep the order of the measurement.
    previous, previous_work = bounds[-1] if bounds else (0, 0)
    restart = (position & ~POSITION_MASK == PHASES[STARTUP_ENTRY] and
               previous & ~POSITION_MASK in (PHASES[STARTUP_ENTRY], PHASES[STARTUP_TABLES]))
    if (((position & POSITION_MASK) == (previous & POSITION_MASK) and position >= previous and not restart) or
            work < previous_work):
        raise ValueError(f"invalid audio work at recording word {position & POSITION_MASK}")
    bounds.append((position, work))


def pack(recording, capture, repeat, start_frame, frames, prior_capture=None, heap_refusals=None):
    """heap_refusals: None, or the path of the recording's heap refusal list (orc.py, HEAP_REFUSALS)."""
    if not 0 <= start_frame < frames:
        raise ValueError("the first timed frame must precede the requested STATE count")
    saved = recording.read_bytes()
    refusals = None if heap_refusals is None else Path(heap_refusals).read_bytes()
    header, _, records = orc.decode(saved, heap_refusals=refusals)
    if header["mode"] != 0 or header["game_version"] != 0:
        raise ValueError("saved reference must be an original US recording")
    _, end_thread, end_payload = records[-1]
    if end_thread != 0 or end_payload[0] != header["frames_run"]:
        raise ValueError("saved recording has an invalid END record")
    if header["code_crc"] == 0:
        raise ValueError("saved recording has no trace code CRC")
    sites = orc.sites(records)
    failures = header["heap_alloc_failures"] if refusals is not None else 0
    raw, measured, run = read_capture(capture, failures)
    duplicate_raw, duplicate_measured, duplicate_run = read_capture(repeat, failures)
    if capture.resolve() == repeat.resolve():
        raise ValueError("two independent captures are required")
    if raw != duplicate_raw:
        raise ValueError("duplicate capture streams differ")
    if measured != duplicate_measured:
        raise ValueError("duplicate capture audio measurements differ")
    if any(run.get(key) != duplicate_run.get(key) for key in ("frames_run", "code_crc", "audio_dispatch_layout")):
        raise ValueError("duplicate capture run settings differ")
    check_core_settings(run, header)
    check_core_settings(duplicate_run, header)
    width = dispatch_width(run)

    reference = orc.split_stream([word for word, in struct.iter_unpack("<I", raw)], header["state_count"])
    offsets = {}
    offset = frame = 0
    previous_frame = None
    for kind, thread, payload in reference:
        offsets[offset] = (frame, previous_frame)
        offset += (1 + len(payload)) * 4
        # dyn_orSync commits STATE and enables interrupts before it increments the frame.
        # Another thread can still see the old frame before the main thread writes again.
        if thread == orc.MAIN_THREAD:
            previous_frame = frame if kind == orc.STATE else None
        frame += kind == orc.STATE
    offsets[offset] = (frame, previous_frame)
    measurements = json.loads(measured)
    dispatch, startup_rows = check_measurements(measurements, offsets, width)

    if prior_capture is not None:
        prior_raw, prior_measurement, prior_run = read_capture(prior_capture, failures)
        check_core_settings(prior_run, header)
        prior = json.loads(prior_measurement)
        if (prior_raw != raw or [row[:3] for row in measurement_rows(prior, "dispatch", (4, 5))] !=
                [row[:3] for row in dispatch] or
                [row[:4] for row in measurement_rows(prior, "startup", (4, 5))] != [row[:4] for row in startup_rows]):
            raise ValueError("prior capture disagrees on the stream, dispatch work or startup timing")

    starts = [row[0] for row in dispatch]
    ends = [row[1] for row in dispatch]
    # Only a main-thread startup is a timing boundary. The replay meets an audio-thread startup
    # inside the dispatch that runs it, and the port's oracle passes over a startup off the main thread.
    startup = deque(row for row in startup_rows if row[3] in PHASES and row[4:] in ([], [MAIN_THREAD]))
    reference = iter(reference)
    bounds = []
    offset = frame = 0
    position = header["header_words"]
    initial = work = None
    for record in records:
        kind, _, payload = record
        if kind not in orc.HOST_KINDS:
            measured_record = next(reference, None)
            if measured_record is None:
                raise ValueError(f"capture ended after {frame} STATE records")
            if not same_record(record, measured_record, sites):
                raise ValueError(f"first record difference at logic frame {frame}, byte {offset}: "
                                 f"expected {orc.KINDS[kind][0]}, got {orc.KINDS[measured_record[0]][0]}")
            if frame >= start_frame and timing_boundary(record):
                if position > POSITION_MASK:
                    raise ValueError("recording word index does not fit the timing format")
                work = bisect_right(ends, offset)
                if bisect_right(starts, offset) != work:
                    raise ValueError(f"dispatch crosses a boundary at logic frame {frame}, byte {offset}")
                if initial is None:
                    # A matching raw trace can extend beyond the instrumented interval. Require
                    # dispatch measurements on both sides of the range used for replay.
                    if start_frame == 0:
                        client = measurements.get("first_client")
                        if not isinstance(client, list) or len(client) != 3 or any(type(x) is not int for x in client):
                            raise ValueError("boot timing requires the first synth client measurement")
                        cursor, completed, client_frame = client
                        if (not starts or starts[0] != 0 or cursor not in offsets or cursor > offset or
                                client_frame != 0 or offsets[cursor][0] != client_frame or
                                not bisect_left(starts, cursor) <= completed <= bisect_right(ends, cursor)):
                            raise ValueError("invalid first synth client measurement")
                        check_boundary(bounds, position | FIRST_CLIENT, completed)
                    elif work == 0 or ends[0] >= offset:
                        raise ValueError(f"audio measurements start after the first timing boundary at byte {offset}")
                    if startup and startup[0][0] <= offset:
                        raise ValueError("MP3 startup precedes the first timing boundary")
                    # At boot the synth clock starts at zero, including work before the first read.
                    initial = 0 if start_frame == 0 else work
                while startup and startup[0][0] <= offset:
                    _, completed, _, phase, *_ = startup.popleft()
                    if completed > work:
                        raise ValueError(f"startup work exceeds measured dispatch count at byte {offset}")
                    check_boundary(bounds, position | PHASES[phase], completed - initial)
                check_boundary(bounds, position, work - initial)
            if kind == orc.STATE:
                frame += 1
                if frame == frames:
                    if not starts or starts[-1] <= offset:
                        raise ValueError(f"audio measurements end before the last requested STATE at byte {offset}")
                    break
            offset += (1 + len(payload)) * 4
        position += 1 + len(payload)
    else:
        raise ValueError(f"recording ended after {frame} STATE records")

    if initial is None or work == initial:
        raise ValueError("no measured dispatches within the requested timing boundaries")
    if work - initial > len(saved) // 4:
        raise ValueError("too many dispatches for the size of the recording")
    inputs = [(row[-1] * 4, row[2]) for row in dispatch[initial:work]]
    countdown = 0
    for index, (length, expected) in enumerate(inputs):
        # audio_handleFrame shortens a frame at an AI length of at least 249 samples, then waits two dispatches.
        if length // 4 >= 249 and countdown == 0:
            samples = 552
            countdown = 2
        else:
            samples = 736
            countdown = max(0, countdown - 1)
        if samples != expected:
            raise ValueError(f"dispatch {index}: measured {expected} samples, cadence gives {samples} at "
                             f"AI length {length}")

    words = [MAGIC, zlib.crc32(saved), len(bounds), len(inputs)]
    words.extend(word for pair in bounds for word in pair)
    words.extend(word for pair in inputs for word in pair)
    return struct.pack(f"<{len(words)}I", *words), len(bounds), len(inputs)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("recording", type=Path, help="saved oracle recording")
    parser.add_argument("capture", type=Path, help="directory holding the measured stream and audio timing")
    parser.add_argument("repeat", type=Path, help="directory holding the duplicate capture")
    parser.add_argument("output", type=Path, help="A542 sidecar to write")
    parser.add_argument("--start-frame", type=int, default=440, help="first timed logic frame (default: 440)")
    parser.add_argument("--frames", type=int, required=True, help="number of STATE records to check")
    parser.add_argument("--prior-capture", type=Path, help="optional earlier capture to corroborate dispatch work")
    parser.add_argument("--heap-refusals", type=Path, help="the recording's heap refusal list (orc.py)")
    args = parser.parse_args()
    try:
        data, boundaries, dispatches = pack(args.recording, args.capture, args.repeat, args.start_frame,
                                           args.frames, args.prior_capture, args.heap_refusals)
        args.output.write_bytes(data)
    except (OSError, ValueError, orc.FormatError) as error:
        print(f"audio timing: {error}", file=sys.stderr)
        return 1
    print(f"{args.frames} STATE records checked, {boundaries} timing boundaries, {dispatches} measured dispatches")
    return 0


if __name__ == "__main__":
    sys.exit(main())
