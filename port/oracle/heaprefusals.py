#!/usr/bin/env python3
"""heaprefusals.py: make the heap refusal list of a recording (orc.py, HEAP_REFUSALS)
from the logs of a heap observer, and show a list.

    heaprefusals.py make --run RUN --observer DIR --observer DIR2 --out FILE
    heaprefusals.py show FILE

RUN is the recorded run (run.json and stream.bin; it is only read). Each DIR is a replay of the same movie on the heap
observer core: run.json, and heap.txt.gz or heap.txt, the observer's log. The observer is not in this tree (see
port/oracle/README.md, "Heap refusals"). Its lines start with the kind, the logic frame (the trace code's count of
STATE records) and the running thread (the N64 address of its OSThread):

    A frame thread ra size tag align fromEnd mode outer   the entry of the trace code's heap_alloc wrapper
    R frame thread result                                 its return
    N frame thread stream caller outer mode lastSize lastTag lastAlign lastFromEnd lastMode largest ...
                                                          right after an R line with result 0
    S, F, T and I lines                                   not read here

All numbers are hexadecimal except the frame and the stream cursor. An R line belongs to the last A line of its
thread. The observer misses the first call of each hook, so the log's first R line can have no A line.

make refuses (exit 1, with the reason) unless all of these hold:
- each observer run has the recorded run's stream sha256, status 0, no drops and its heap_alloc_failures;
- the logs give the same rows;
- each NULL result is of the main thread (MAIN_THREAD), of mode 1, and refused at the threshold test: its N line
  follows at once and shows a largest free block under 0x7800 bytes;
- no row is in logic frame 0, and the number of rows is the recorded run's heap_alloc_failures.
The binding words come from the recorded run: frames_run and recipe_sha256 from run.json, and pads_crc from
stream.bin. orc.check_heap_refusals checks the same words against the packed recording.
"""
import argparse
import gzip
import hashlib
import json
from pathlib import Path
import struct
import sys
import zlib

import orc

MAIN_THREAD = 0x80031AE0  # the main thread's OSThread in the US build: thread id 3 (orc.MAIN_THREAD)
THRESHOLD = 0x7800        # heap_alloc refuses a mode 1 call when the largest free block is smaller


class LogError(Exception):
    pass


def stream_pads_crc(data):
    """orc.pads_crc of the records of a raw stream (the game's ring words). Each record holds its own length, so the
    walk needs no state list."""
    if len(data) % 4:
        raise LogError("the stream is not whole words")
    words = memoryview(data).cast("I") if sys.byteorder == "little" else None
    if words is None:
        raise LogError("heaprefusals.py needs a little-endian host")
    crc, i = 0, 0
    while i < len(words):
        w = words[i]
        length = (w >> 8) & 0xFFFF
        if i + 1 + length > len(words):
            raise LogError("the stream ends inside a record at word %d" % i)
        if w & 0xFF == orc.PADS and w >> 24 == orc.MAIN_THREAD:
            crc = zlib.crc32(data[4 * i:4 * (i + 1 + length)], crc)
        i += 1 + length
    return crc


def rows_from_log(lines):
    """The rows of the heap refusal list from the lines of one observer log: (frame, ordinal, size, tag, align,
    fromEnd, caller, outer) for each NULL result. Raises LogError where a NULL is not a main-thread mode 1 refusal
    at the threshold, or where the log is not well formed."""
    pending = {}   # thread -> (frame, key, size, tag, align, fromEnd, caller, outer) of its open A line
    ordinal = {}   # frame -> the main thread's mode 1 calls so far
    rows, expect_n, first_r = [], None, True
    for number, line in enumerate(lines, 1):
        t = line.split()
        if not t:
            continue
        kind = t[0]
        if expect_n is not None:
            if kind != "N" or (int(t[1]), int(t[2], 16)) != expect_n[:2]:
                raise LogError("line %d: a NULL result without its N line" % number)
            if int(t[12], 16) >= THRESHOLD:
                raise LogError("line %d: a NULL result in frame %d with a largest free block of 0x%X: not a refusal "
                               "at the threshold test" % (number, expect_n[0], int(t[12], 16)))
            rows.append(expect_n[2])
            expect_n = None
            continue
        if kind == "A":
            if len(t) != 10:
                raise LogError("line %d: an A line with %d fields" % (number, len(t)))
            frame, thread, mode = int(t[1]), int(t[2], 16), int(t[8], 16)
            key = None
            if thread == MAIN_THREAD and mode == 1:
                key = (frame, ordinal.get(frame, 0))
                ordinal[frame] = key[1] + 1
            if thread in pending:
                raise LogError("line %d: an A line while thread %08x has an open call" % (number, thread))
            pending[thread] = (frame, key, int(t[4], 16), int(t[5], 16), int(t[6], 16), int(t[7], 16),
                               int(t[3], 16), int(t[9], 16), mode)
        elif kind == "R":
            frame, thread, result = int(t[1]), int(t[2], 16), int(t[3], 16)
            call = pending.pop(thread, None)
            if call is None:
                # the observer misses the first hit of each hook, so only the first R line, in frame 0, can lack its A
                if not first_r or result == 0 or frame != 0:
                    raise LogError("line %d: an R line without its A line" % number)
                first_r = False
                continue
            first_r = False
            if result != 0:
                continue
            a_frame, key, size, tag, align, from_end, caller, outer, mode = call
            if key is None:
                raise LogError("line %d: a NULL result of thread %08x, mode %d, in frame %d: only main-thread mode 1 "
                               "refusals can be listed" % (number, thread, mode, a_frame))
            if key[0] == 0:
                raise LogError("line %d: a refusal in logic frame 0, where the observer misses calls" % number)
            if tag > 0xFF or align > 4 or from_end > 1:
                raise LogError("line %d: tag, align or fromEnd out of range" % number)
            expect_n = (frame, thread, (key[0], key[1], size, tag, align, from_end, caller, outer))
    if expect_n is not None:
        raise LogError("the log ends after a NULL result without its N line")
    return rows


def read_log(directory):
    for name, opener in (("heap.txt.gz", gzip.open), ("heap.txt", open)):
        if (directory / name).is_file():
            with opener(directory / name, "rt") as f:
                return rows_from_log(f)
    raise LogError(f"{directory}: no heap.txt.gz or heap.txt")


def make(run_dir, observers):
    """(binding words, rows) for the recorded run in run_dir, from the observer runs. Raises LogError."""
    if len(observers) < 2 or len({d.resolve() for d in observers}) != len(observers):
        raise LogError("two or more different observer runs are needed")
    run = json.loads((run_dir / "run.json").read_text())
    stream = (run_dir / "stream.bin").read_bytes()
    if hashlib.sha256(stream).hexdigest() != run["stream_sha256"]:
        raise LogError("the recorded stream.bin differs from its run.json")
    if run["status"] != 0 or run["drops"] != 0 or run["sound_alloc_failures"] != 0:
        raise LogError("the recorded run is incomplete for another reason than heap_alloc failures")
    found = None
    for d in observers:
        info = json.loads((d / "run.json").read_text())
        for field in ("stream_sha256", "frames_run", "heap_alloc_failures", "recipe_sha256"):
            if info.get(field) != run[field]:
                raise LogError(f"{d}: {field} differs from the recorded run")
        if info["status"] != 0 or info["drops"] != 0:
            raise LogError(f"{d}: the observer run is incomplete")
        rows = read_log(d)
        if found is not None and rows != found:
            raise LogError(f"{d}: the log gives other rows than {observers[0]}")
        found = rows
    if len(found) != run["heap_alloc_failures"]:
        raise LogError("%d refusals in the logs, and %d heap allocations failed" % (len(found),
                                                                                    run["heap_alloc_failures"]))
    recipe = orc.recipe_fields(run["recipe_sha256"])
    binding = [run["frames_run"], stream_pads_crc(stream)] + [recipe[f] for f in orc.RECIPE_FIELDS]
    return binding, found


def show(data):
    binding, rows = orc.decode_heap_refusals(data)
    lines = ["# heap refusal list: %d rows; frames_run %d, pads_crc 0x%08X, recipe_sha256 %s"
             % (len(rows), binding[0], binding[1], struct.pack(">8I", *binding[2:]).hex()),
             "# frame ordinal size tag align fromEnd caller outer"]
    for frame, ordinal, size, tag, align, from_end, caller, outer in rows:
        lines.append("%d %d 0x%X %d %d %d %08x %08x" % (frame, ordinal, size, tag, align, from_end, caller, outer))
    return "\n".join(lines) + "\n"


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = parser.add_subparsers(dest="command", required=True)
    m = sub.add_parser("make")
    m.add_argument("--run", type=Path, required=True)
    m.add_argument("--observer", type=Path, action="append", required=True)
    m.add_argument("--out", type=Path, required=True)
    s = sub.add_parser("show")
    s.add_argument("file", type=Path)
    args = parser.parse_args(argv)
    try:
        if args.command == "make":
            binding, rows = make(args.run, args.observer)
            data = orc.encode_heap_refusals(binding, rows)
            with args.out.open("xb") as f:
                f.write(data)
            sys.stdout.write(show(data))
        else:
            sys.stdout.write(show(args.file.read_bytes()))
    except (OSError, KeyError, ValueError, LogError, orc.FormatError) as error:
        print(f"heaprefusals: {error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
