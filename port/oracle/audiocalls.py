#!/usr/bin/env python3
"""Pack measured CPU producer-call and AI register read timing for an A542 replay.

Each capture directory contains the original oracle stream.bin and the debugger
events.tsv. The twelve columns include the logic frame, raw stream cursor, two
call arguments, count of completed n_alAudioFrame calls and current thread ID.

A clock observer that writes "# calls sequencer" also logs the music calls of seqplayer.c that come from
other files (av-observer/clock.inc). Their argument is the call's number << 8 | the player. The packer then
writes an ACP2 file, and the port pins these calls too (port/src/replay/audiocalls.h).

A clock observer that also writes "# calls sound_stop" logs each call of sound_stop, with the handle,
before its voice-pointer test. The packer then writes an ACP3 file: the ACP2 calls and the sound_stop calls.

A clock observer that also writes "# calls release_banks" logs each store of gReleaseRawBanksPending in
game_loadLevel, with t4 (the value 1) and at (0x80040000, the base of the store's address) as its
two arguments. The packer then writes an ACP4 file: the ACP3 calls and the stores, with argument 0.

A clock observer that also writes "# calls sound_queue" logs the masked sections of the sound player:
each n_alEvtqPostEvent on the sound player's queue, with the event type and the flags, each audio_allocSoundState,
with the record taken and the sound index, and the outer masked section of audio_stopSoundsWithFlags (1, the flags)
and of audio_setSoundGroupVolume (2, the group << 16 | the volume), whose loops post. Each row is logged under the
interrupt mask, so no dispatch can run between the row and the section. The packer then writes an ACP5 file: the
ACP4 calls, the main-thread allocations (kind 8, argument the sound index), the main-thread posts (kind 9, argument
the event type) and the main-thread loops (kind 10, argument the number << 24 | the value). It leaves out the rows of
the audio thread, as for the other kinds.

A clock observer that also writes "# calls is_playing" logs each return of sound_isPlaying to the game, after its
VALUE 2 record commits, with the value and the handle. The site is in the
trace code, so another trace build can move it. So the packer pairs the rows, in order, with the main-thread VALUE 2
records of the recording: the same count, the same frame and value, and no main-thread record between the record and
the row. The packer then writes an ACP6 file: the ACP5 calls and the returns of 1 (kind 11, argument the handle).
"""
import argparse
from collections import defaultdict
from pathlib import Path
import struct
import sys
import zlib

import audiotiming
import orc

(LEVEL_MUSIC, OUTPUT_MODE, PLAY_SOUND, DISPATCH_PREFIX, SEQUENCER, SOUND_STOP, RELEASE_BANKS, SOUND_ALLOC,
 SOUND_POST, SOUND_LOOP, IS_PLAYING) = range(1, 12)
ACP1, ACP2, ACP3, ACP4, ACP5, ACP6 = 0x31504341, 0x32504341, 0x33504341, 0x34504341, 0x35504341, 0x36504341
IS_PLAYING_SOURCE = 2  # the VALUE source of sound_isPlaying (README.md, "Values that other threads write")
AUDIO_THREAD = 4
# The store `sw t4,-0x1c7c(at)` of gReleaseRawBanksPending (0x8003E384) in game_loadLevel, US: t4 is 1 and at is
# 0x80040000 there.
RELEASE_STORE = (1, 0x80040000)
SEQUENCER_CALLS = 21  # port/src/replay/audiocalls.h
KINDS = {"entered_music": (LEVEL_MUSIC, None), "entered_output_mode": (OUTPUT_MODE, 7),
         "entered_play_sound": (PLAY_SOUND, 8)}


def measurements(path):
    calls = []
    reads = []
    sequencer = sound_stop = release_banks = sound_queue = is_playing = False
    for line in (path / "events.tsv").read_text().splitlines():
        fields = line.split()
        if fields == ["#", "calls", "sequencer"]:
            sequencer = True
            continue
        if fields == ["#", "calls", "sound_stop"]:
            sound_stop = True
            continue
        if fields == ["#", "calls", "release_banks"]:
            release_banks = True
            continue
        if fields == ["#", "calls", "sound_queue"]:
            sound_queue = True
            continue
        if fields == ["#", "calls", "is_playing"]:
            is_playing = True
            continue
        if fields[:1] == ["returned_is_playing"]:
            # A return of sound_isPlaying. Every row is kept, with its value as a sixth field: pack() pairs the rows
            # with the VALUE 2 records and keeps the returns of 1.
            if not is_playing or len(fields) != 12:
                raise ValueError(f"{path}: returned_is_playing row without its observer header")
            frame, cursor, ready = map(int, fields[1:4])
            started, dispatch, thread = int(fields[5]), int(fields[10]), int(fields[11])
            value, handle = int(fields[7], 16), int(fields[8], 16)
            if ready != 1:
                continue
            if thread != orc.MAIN_THREAD:
                raise ValueError(f"{path}: sound_isPlaying return on thread {thread} in frame {frame}")
            if handle > 0xFFFF:
                raise ValueError(f"{path}: sound_isPlaying handle {handle:#x} in frame {frame}")
            if started != dispatch:
                raise ValueError(f"{path}: sound_isPlaying return inside audio dispatch {dispatch} in frame {frame}")
            calls.append((IS_PLAYING, frame, handle, dispatch, cursor, value))
            continue
        if fields[:1] in (["entered_sound_alloc"], ["entered_sound_post"], ["entered_sound_loop"]):
            # A masked section of the sound player. Rows of the audio thread are left out. A row of
            # another thread, an unmasked post (flags without 2) and a row inside a dispatch stop the pack.
            alloc, loop = fields[0] == "entered_sound_alloc", fields[0] == "entered_sound_loop"
            if not sound_queue or len(fields) != 12:
                raise ValueError(f"{path}: {fields[0]} row without its observer header")
            frame, cursor, ready = map(int, fields[1:4])
            started, dispatch, thread = int(fields[5]), int(fields[10]), int(fields[11])
            first, second = int(fields[7], 16), int(fields[8], 16)
            name = ("sound-state allocation" if alloc else f"sound player loop {first}" if loop
                    else f"sound player post of type {first:#x}")
            if ready != 1 or thread == AUDIO_THREAD:
                continue
            if thread != orc.MAIN_THREAD:
                raise ValueError(f"{path}: {name} on thread {thread} in frame {frame}")
            if alloc:
                argument = second & 0xFFFF  # the sound index, an s16
            elif loop:
                if first not in (1, 2) or second > (0xFF if first == 1 else 0xFFFFFF):
                    raise ValueError(f"{path}: {name} with value {second:#x} in frame {frame}")
                argument = first << 24 | second
            else:
                if first > 0xFFFF or not second & 2:
                    raise ValueError(f"{path}: {name} with flags {second:#x} (no interrupt mask) in frame {frame}")
                argument = first
            if started != dispatch:
                raise ValueError(f"{path}: {name} inside audio dispatch {dispatch} in frame {frame}")
            calls.append((SOUND_ALLOC if alloc else SOUND_LOOP if loop else SOUND_POST, frame, argument, dispatch,
                          cursor))
            continue
        if fields[:1] == ["entered_release_banks"]:
            if not release_banks or len(fields) != 12:
                raise ValueError(f"{path}: release_banks row without its observer header")
            frame, cursor, ready = map(int, fields[1:4])
            started, dispatch, thread = int(fields[5]), int(fields[10]), int(fields[11])
            if ready != 1:
                continue
            if (int(fields[7], 16), int(fields[8], 16)) != RELEASE_STORE:
                raise ValueError(f"{path}: release_banks row in frame {frame} is not the store of "
                                 "gReleaseRawBanksPending")
            if thread != orc.MAIN_THREAD:
                raise ValueError(f"{path}: release_banks store on thread {thread} in frame {frame}")
            if started != dispatch:
                raise ValueError(f"{path}: release_banks store inside audio dispatch {dispatch} in frame {frame}")
            calls.append((RELEASE_BANKS, frame, 0, dispatch, cursor))
            continue
        if fields[:1] == ["entered_sound_stop"]:
            if not sound_stop or len(fields) != 12:
                raise ValueError(f"{path}: sound_stop row without its observer header")
            frame, cursor, ready = map(int, fields[1:4])
            started, dispatch, thread = int(fields[5]), int(fields[10]), int(fields[11])
            handle = int(fields[7], 16)
            if ready != 1 or thread != orc.MAIN_THREAD:
                continue
            if handle > 0xFFFF:
                raise ValueError(f"{path}: sound_stop handle {handle:#x} in frame {frame}")
            if started != dispatch:
                raise ValueError(f"{path}: sound_stop call inside audio dispatch {dispatch} in frame {frame}")
            calls.append((SOUND_STOP, frame, handle, dispatch, cursor))
            continue
        if fields[:1] == ["entered_sequencer"]:
            if not sequencer or len(fields) != 12:
                raise ValueError(f"{path}: sequencer row without its observer header")
            frame, cursor, ready = map(int, fields[1:4])
            started, dispatch, thread = int(fields[5]), int(fields[10]), int(fields[11])
            player, number = int(fields[7], 16), int(fields[8], 16)
            if ready != 1 or thread != orc.MAIN_THREAD:
                continue
            if not 1 <= number <= SEQUENCER_CALLS or player > 0xFF:
                raise ValueError(f"{path}: unknown sequencer call {number} in frame {frame}")
            if started != dispatch:
                raise ValueError(f"{path}: sequencer call {number} inside audio dispatch {dispatch} in frame {frame}")
            calls.append((SEQUENCER, frame, number << 8 | player, dispatch, cursor))
            continue
        if not fields or fields[0] not in (*KINDS, "ai_len_read"):
            continue
        if len(fields) != 12:
            raise ValueError(f"{path}: incomplete observer row")
        frame, cursor, ready = map(int, fields[1:4])
        dispatch, thread = map(int, fields[10:12])
        if ready != 1:
            continue
        if fields[0] == "ai_len_read" and thread == 4:
            if dispatch != len(reads):
                raise ValueError(f"{path}: missing AI register read at dispatch {len(reads)}")
            reads.append((frame, cursor))
        elif fields[0] in KINDS and thread == orc.MAIN_THREAD:
            kind, column = KINDS[fields[0]]
            argument = int(fields[column], 16) if column else 0
            calls.append((kind, frame, argument, dispatch, cursor))
    if sound_stop and not sequencer:
        raise ValueError(f"{path}: a sound_stop observer without the sequencer calls")
    if release_banks and not sound_stop:
        raise ValueError(f"{path}: a release_banks observer without the sound_stop calls")
    if sound_queue and not release_banks:
        raise ValueError(f"{path}: a sound_queue observer without the release_banks calls")
    if is_playing and not sound_queue:
        raise ValueError(f"{path}: an is_playing observer without the sound_queue calls")
    return calls, reads, (ACP6 if is_playing else ACP5 if sound_queue else ACP4 if release_banks else ACP3 if sound_stop
                          else ACP2 if sequencer else ACP1)


def pair_returns(calls, value_reads):
    """Pairs the returns of sound_isPlaying (rows of IS_PLAYING with their value) with the main-thread VALUE 2 records,
    in order, and gives the calls with only the returns of 1 (kind IS_PLAYING, argument the handle). A row pairs with
    its record when it has the record's frame and value, and its cursor lies between the end of the record and the
    next main-thread record: other threads can commit records in between."""
    returns = [call for call in calls if call[0] == IS_PLAYING]
    if len(returns) != len(value_reads):
        raise ValueError(f"{len(returns)} sound_isPlaying returns for {len(value_reads)} VALUE 2 records")
    for (_, frame, handle, dispatch, cursor, value), (end, read_frame, read_value, limit) in zip(returns, value_reads):
        if frame != read_frame or value != read_value or not end <= cursor <= limit:
            raise ValueError(f"sound_isPlaying return of {value} in frame {frame} at byte {cursor} is not the return of "
                             f"the VALUE 2 record of {read_value} in frame {read_frame} that ends at byte {end}")
    return [call[:5] for call in calls if call[0] != IS_PLAYING or call[5] == 1]


def pack(recording, timing, capture, repeat, heap_refusals=None):
    """heap_refusals: None, or the path of the recording's heap refusal list (orc.py, HEAP_REFUSALS)."""
    saved = recording.read_bytes()
    refusals = None if heap_refusals is None else Path(heap_refusals).read_bytes()
    header, _, records = orc.decode(saved, heap_refusals=refusals)
    if header["mode"] != 0 or header["game_version"] != 0:
        raise ValueError("expected an original US recording")
    raw = (capture / "stream.bin").read_bytes()
    if capture.resolve() == repeat.resolve() or raw != (repeat / "stream.bin").read_bytes():
        raise ValueError("two equal, independent original streams are required")
    logged = measurements(capture)
    if logged != measurements(repeat):
        raise ValueError("original CPU measurements differ")
    calls, reads, version = logged
    data = timing.read_bytes()
    magic, crc, bounds, inputs = struct.unpack_from("<4I", data)
    if magic != audiotiming.MAGIC or crc != zlib.crc32(saved) or len(data) != 16 + 8*(bounds + inputs):
        raise ValueError("invalid A542 timing for this recording")
    if not calls or not inputs or len(reads) < inputs:
        raise ValueError("missing original CPU measurements")
    boundary = dict(struct.iter_unpack("<II", data[16:16+8*bounds]))
    original = iter(orc.split_stream([w for w, in struct.iter_unpack("<I", raw)], header["state_count"]))
    sites = orc.sites(records)
    state_work = []
    # Each raw record position: (the STATE records before it, the previous frame if the main thread's last record
    # there is a STATE, else None). As in audiotiming.pack: dyn_orSync commits STATE and enables interrupts before
    # it increments the frame, so until the main thread writes again, another thread can still see the old frame.
    raw_positions = {}
    # The main-thread VALUE 2 records (sound_isPlaying): [the byte after the record, its frame, its value, the byte of
    # the next main-thread record].
    value_reads = []
    offset = frame = 0
    previous_frame = None
    at = header["header_words"]
    for record in records:
        kind, thread, payload = record
        if kind not in orc.HOST_KINDS:
            measured = next(original, None)
            if measured is None or not audiotiming.same_record(record, measured, sites):
                raise ValueError(f"original stream differs at byte {offset}")
            raw_positions[offset] = (frame, previous_frame)
            if thread == orc.MAIN_THREAD:
                if value_reads and value_reads[-1][3] is None:
                    value_reads[-1][3] = offset
                if kind == orc.VALUE and payload[0] == IS_PLAYING_SOURCE:
                    value_reads.append([offset + 4*(1 + len(payload)), frame, payload[1], None])
            offset += 4*(1 + len(payload))
            if thread == orc.MAIN_THREAD:
                previous_frame = frame if kind == orc.STATE else None
            frame += kind == orc.STATE
        if kind == orc.STATE and at in boundary:
            state_work.append(boundary[at])
        at += 1 + len(payload)
    raw_positions[offset] = (frame, previous_frame)
    if offset != len(raw) or not state_work or state_work[-1] != inputs:
        raise ValueError("expected a boot-to-STATE A542 schedule")
    if value_reads and value_reads[-1][3] is None:
        value_reads[-1][3] = offset
    if version == ACP6:
        calls = pair_returns(calls, value_reads)
    checkpoints = defaultdict(list)
    for kind, frame, argument, dispatch, cursor in calls:
        if cursor not in raw_positions:
            raise ValueError(f"call between original records at byte {cursor}")
        if frame < len(state_work):
            checkpoints[frame].append((kind, frame, argument, dispatch))
    for dispatch, (observed, cursor) in enumerate(reads[:inputs]):
        # The audio thread reads AI_LEN. The observer labels the read with the frame that it sees. That label must be
        # the frame of the read's stream position, or the previous frame in the window just after a STATE commit
        # (the race between threads of audiotiming.check_measurements). The packer keeps the label. One exception:
        # if the read outpaces the synth work of the labelled frame, and it lies in that window, the label cannot
        # be right, so the read takes the frame of its position. This is a second read in the window, after a
        # dispatch that started and ended there. Barn to Cog needed it once: frame 37,507, dispatch 43,264. A read
        # that also outpaces the work of its position frame is still refused below. The test that the label fits the
        # position or the window is new with that exception (the old packer took any frame number): it is the same
        # test as audiotiming.check_measurements, and no packed reference or fixture fails it.
        if cursor not in raw_positions or observed not in raw_positions[cursor]:
            raise ValueError(f"invalid AI register read at dispatch {dispatch}")
        frame, window = observed, raw_positions[cursor]
        if not 0 <= frame < len(state_work):
            raise ValueError(f"invalid AI register read at dispatch {dispatch}")
        if dispatch > state_work[frame] and observed == window[1]:
            frame = window[0]
            if not frame < len(state_work):
                raise ValueError(f"AI register reads outpace synth work in frame {observed}")
        if dispatch > state_work[frame]:
            raise ValueError(f"AI register reads outpace synth work in frame {frame}")
        if dispatch == state_work[frame]:
            # AI_LEN was read, but this dispatch's synth call was unfinished at STATE.
            checkpoints[frame].append((DISPATCH_PREFIX, frame, 0, dispatch))
    rows = [row for frame in sorted(checkpoints) for row in checkpoints[frame]]
    if not rows or any(a[3] > b[3] for a, b in zip(rows, rows[1:])):
        raise ValueError("invalid order of CPU audio work")
    return struct.pack("<3I", version, crc, len(rows)) + b"".join(struct.pack("<4I", *row) for row in rows)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("recording", "timing", "capture", "repeat", "output"):
        parser.add_argument(name, type=Path)
    parser.add_argument("--heap-refusals", type=Path, help="the recording's heap refusal list (orc.py)")
    args = parser.parse_args()
    try:
        data = pack(args.recording, args.timing, args.capture, args.repeat, args.heap_refusals)
        args.output.write_bytes(data)
    except (ValueError, OSError, struct.error, orc.FormatError) as error:
        print(f"audio calls: {error}", file=sys.stderr)
        return 1
    print(f"{(len(data)-12)//16} measured CPU checkpoints")
    return 0


if __name__ == "__main__":
    sys.exit(main())
