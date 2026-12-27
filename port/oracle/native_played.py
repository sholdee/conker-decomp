"""The native side of the played audio of the campaign AV check (ADR 0015: queued and played audio).

The audio interface plays an accepted buffer later than the game queues it, from memory that an RSP audio task can
write after the buffer was accepted. The reference's played spans (CPS1, played.bin) hold the bytes that the
original played, and its device timing (CPT1, ai.tsv) gives each span's place: its VI, logic frame, AI reads,
dispatches and the count of audio tasks that had run. With PORT_ORACLE_AV_PLAYED, the native journal (NVO1,
port/src/replay/avout.c) has a row after each native audio task (AUDIO_TASK) and the bytes before and after of every
change to an AI buffer or audio output range (AUDIO_WRITE).

write_played places the native's spans at the measured times: for each span of the timing, it takes the native
buffer that the original played (the accepted buffers in order) and rolls the native's memory of it to the
original's audio task count at that span: forward with the writes of later tasks, or back with the bytes before
the writes of the tasks that the native had run before it accepted the buffer (the native runs each audio task at
once, so it has usually run one more task than the original at a submission). The result is a native CPS1 file in
the form of the reference's (av-observer/playback.inc and campaign_av.cut_played): the spans of the timing, the
pending range of each buffer still queued at the last field, and the footer. playback.compare then compares it
with the reference, span by span and sample by sample.

The AI buffers that the native accepts in the drain at the cut (after DRAIN) are not used: the original accepted
them after the last field. The audio tasks of the drain are used like any other: each span rolls its buffer to
the original's audio task count, and a task that the native ran in the drain can be one that the original ran
before the last field (Barn Boys: task 2,565). Tasks past the counts of the timing are not reached. A write by the
CPU between two audio tasks counts as a write of the next task (avout.c). The function memory does the roll."""
from collections import deque
from dataclasses import dataclass, field
from pathlib import Path

import playback
import viclock

KSEG = 0x1fffffff


@dataclass
class Accepted:
    ordinal: int
    address: int  # the native address (KSEG0); the AUDIO_WRITE rows have physical addresses
    tasks: int    # the native audio tasks that had run when the native accepted it
    data: bytes


@dataclass
class Journal:
    accepted: list = field(default_factory=list)
    writes: dict = field(default_factory=dict)  # task -> [(address, before, after)]
    tasks: int = 0
    drain_tasks: int = 0


def read_journal(path):
    """The accepted AI buffers before the drain (index_native's) and all audio tasks of a native journal, the
    drain's too. Journal.drain_tasks counts the audio tasks after DRAIN."""
    journal = Journal()
    with Path(path).open("rb") as stream:
        if stream.read(4) != b"NVO1":
            raise ValueError("invalid native AV header")
        drained = False
        while True:
            raw = stream.read(viclock.NATIVE.size)
            if len(raw) != viclock.NATIVE.size:
                raise ValueError("native AV recording ends before footer")
            kind, _, _, arg, address, _, _, size = viclock.NATIVE.unpack(raw)
            if kind == viclock.END:
                break
            if kind == viclock.DRAIN:
                drained = True
            elif kind == viclock.AUDIO_TASK:
                if arg != journal.tasks + 1:
                    raise ValueError(f"native audio task {arg} follows task {journal.tasks}")
                journal.tasks = arg
                journal.drain_tasks += drained
            elif kind == viclock.AUDIO_WRITE:
                data = stream.read(size)
                if arg != journal.tasks or len(data) != size or not size or size % 8:
                    raise ValueError(f"invalid native audio write of task {arg}")
                journal.writes.setdefault(arg, []).append((address, data[:size // 2], data[size // 2:]))
                continue
            elif kind == viclock.AI and not drained:
                data = stream.read(size)
                if len(data) != size:
                    raise ValueError("truncated native AI buffer")
                journal.accepted.append(Accepted(len(journal.accepted), address, journal.tasks, data))
                continue
            stream.seek(size, 1)
    if not journal.tasks:
        raise ValueError("the native journal has no audio task rows (PORT_ORACLE_AV_PLAYED)")
    return journal


def memory(journal, buffer, tasks, offset, size):
    """The native bytes [offset, offset + size) of BUFFER after TASKS audio tasks."""
    start = (buffer.address & KSEG) + offset
    result = bytearray(buffer.data[offset:offset + size])
    if tasks > journal.tasks:
        raise ValueError(f"the original played after audio task {tasks}, the native ran {journal.tasks}")
    forward = tasks >= buffer.tasks
    steps = range(buffer.tasks + 1, tasks + 1) if forward else range(buffer.tasks, tasks, -1)
    for task in steps:
        for address, before, after in (journal.writes.get(task, ()) if forward else
                                       reversed(journal.writes.get(task, ()))):
            data = after if forward else before
            lo, hi = max(start, address), min(start + size, address + len(data))
            if lo < hi:
                result[lo - start:hi - start] = data[lo - address:hi - address]
    return bytes(result)


def write_played(journal_path, timing, out):
    """Write the native CPS1 of the spans of TIMING (the reference's ai.tsv) to OUT. Return the journal."""
    journal = read_journal(journal_path)
    header = playback.HEADER.pack
    queue = deque()
    accepted = spans = pairs = 0
    with Path(out).open("wb") as dst:
        dst.write(b"CPS1")
        for tick in playback.timing_rows(timing):
            if tick.kind == "submit":
                if accepted == len(journal.accepted):
                    raise ValueError(f"the original submits AI buffer {accepted}, the native accepted "
                                     f"{len(journal.accepted)}")
                queue.append([journal.accepted[accepted], 0])
                accepted += 1
            elif tick.kind == "span":
                if not queue or queue[0][1] + tick.value > len(queue[0][0].data):
                    raise ValueError(f"span {spans} of the timing is past its native buffer")
                buffer, offset = queue[0]
                dst.write(header(playback.SPAN, buffer.ordinal, tick.vi, tick.logic, buffer.address & KSEG, offset,
                                 tick.value, len(buffer.data)))
                dst.write(memory(journal, buffer, tick.tasks, offset, tick.value))
                queue[0][1] += tick.value
                spans += 1
                pairs += tick.value // 4
            elif tick.kind == "retire":
                if not queue or queue[0][1] != len(queue[0][0].data):
                    raise ValueError("the timing retires a native buffer before its last span")
                queue.popleft()
            elif tick.kind == "end":
                tails = 0
                for buffer, offset in queue:
                    if offset < len(buffer.data):
                        dst.write(header(playback.TAIL, buffer.ordinal, tick.vi, tick.logic, buffer.address & KSEG,
                                         offset, len(buffer.data) - offset, len(buffer.data)))
                        tails += 1
                dst.write(header(playback.END, accepted, tick.vi, tick.logic, spans, pairs, tails, 0))
    return journal
