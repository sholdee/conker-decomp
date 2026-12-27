#!/usr/bin/env python3
"""Make the picture and sound reference of a campaign segment for the AV check (check_campaign.py).

The strict replay of a segment replays N STATE records of its prefix recording. The
reference of its picture and sound comes from two independent original captures of the segment's movie with the
output observer (av-observer/: CONKER_AV_CLOCK and CONKER_AV_CAPTURE), which must be byte-identical, as the two
captures of the attract reference are. Two more captures with the playback observer (CONKER_AI_TIMING and
CONKER_AI_PLAYBACK, av-observer/playback.inc) give the spans that the audio interface consumed (ADR 0015); they
must be byte-identical too.

The comparison ends at the last VI field of logic frame N (viclock.pack). Question 76 (port/docs/questions.md): a
comparison that ends inside a capture drains the native at the cut. After the fields of logic frame N, the native runs
its game threads, RSP, timers and retraces until it has the clock's count of completed graphics tasks
(check_campaign.py, PORT_ORACLE_FINAL_GFX; port/src/platform/os.c, port_drainGraphics), and nothing after the drained
completion is compared. The captures can run on past that field: the reference keeps the events before it and the AI
buffers that were accepted before it. The played spans stop
at the same field. The bytes still queued there are the pending ranges (ADR 0015: "account for bytes still
queued at the stopping field").

    campaign_av.py reference --refs DIR --frames N --av A B [--played P Q] --out OUT

writes OUT/vi-clock.bin, OUT/output.gz (CAV1 through the last field), OUT/played.bin and OUT/ai.tsv (the played
spans and their device timing through the same field) and OUT/counts.json: the counts and SHA-256 digests that
check_campaign.py freezes for the segment (the counts file of port/oracle/campaign/)."""
import argparse
from collections import deque
import gzip
import hashlib
import json
from pathlib import Path

import avcapture
import playback
import viclock

COUNTS_VERSION = 1
# The end of the comparison of a counts file.
# A counts file holds this text, and the check compares it. A change of it makes each existing file invalid.
END_RULE = ("question 76: the last VI field of logic frame logic_frames; at the cut the native drains, with retraces "
            "and timers, to the clock's graphics completions, and nothing after the drained completion is compared")


def sha256(path):
    digest = hashlib.sha256()
    with Path(path).open("rb") as stream:
        while chunk := stream.read(1 << 20):
            digest.update(chunk)
    return digest.hexdigest()


class gzip_writer(gzip.GzipFile):
    """A gzip file with no time stamp, so that the same content gives the same file digest."""
    def __init__(self, path):
        self.raw = Path(path).open("wb")
        super().__init__(filename="", mode="wb", compresslevel=1, fileobj=self.raw, mtime=0)

    def close(self):
        super().close()
        self.raw.close()


def content_sha256(path):
    """The digest of a capture's decompressed content: it pins every event header, not only the payloads."""
    digest = hashlib.sha256()
    with avcapture.open_capture(Path(path)) as stream:
        while chunk := stream.read(1 << 20):
            digest.update(chunk)
    return digest.hexdigest()


def same_files(first, repeat, names):
    """Raise unless each named file of the two capture directories is byte-identical. Return their digests."""
    if first.resolve() == repeat.resolve():
        raise ValueError("two independent captures are required")
    digests = {}
    for name in names:
        left, right = sha256(first / name), sha256(repeat / name)
        if left != right:
            raise ValueError(f"the two captures differ in {name}")
        digests[name] = left
    return digests


def cut_cav(source, fields, out):
    """Write the CAV1 events of SOURCE before its field FIELDS (the first FIELDS VI events, with the AI buffers
    accepted before the last of them) and a new footer. Return the last field's logic frame."""
    if fields < 1:
        raise ValueError("a cut needs at least one VI field")
    video = audio = 0
    logic = None
    with avcapture.open_capture(source) as src, gzip_writer(out) as dst:
        dst.write(b"CAV1")
        for event in avcapture.events(src):
            dst.write(avcapture.HEADER.pack(event.kind, event.ordinal, event.ready, event.frame, event.cursor,
                                            event.address, event.a, event.b, len(event.payload)))
            dst.write(event.payload)
            if event.kind == avcapture.AUDIO:
                audio += 1
                continue
            video += 1
            logic = event.frame
            if video == fields:
                break
        if video != fields:
            raise ValueError(f"the capture has {video} VI fields, fewer than {fields}")
        dst.write(avcapture.HEADER.pack(avcapture.END, video + audio, 0, 0, 0, 0, video, audio, 0))
    return logic


def clock_fields(events):
    """(logic frame, AI reads, completed dispatches) of each VI row of a clock capture's events.tsv."""
    rows = []
    with Path(events).open() as stream:
        for line in stream:
            words = line.split()
            if words and words[0] == "VI":
                rows.append((int(words[1]), int(words[5]), int(words[10])))
    return rows


def cut_played(cav, timing, played, events, fields, timing_out, played_out):
    """Write the device timing (CPT1) and played spans (CPS1) of a playback capture through its VI field FIELDS - 1,
    in the form that the observer writes at its own last field (av-observer/playback.inc): the rows and spans before
    that field, then the pending range of each DMA that is still queued, and the footers. CAV is the accepted
    capture already cut at the same field (cut_cav). EVENTS is the playback capture's clock events.tsv, which gives
    the logic frame, AI reads and dispatches of that field."""
    vis = clock_fields(events)
    if not 1 <= fields <= len(vis):
        raise ValueError(f"the playback capture has {len(vis)} VI fields, not {fields}")
    logic, reads, dispatches = vis[fields - 1]
    accepted = (e for _, _, e in playback.accepted_events(cav) if e is not None)
    queue = deque()
    rows = tasks = spans = pairs = submitted = 0
    with Path(timing).open() as src, Path(timing_out).open("w") as dst:
        if src.readline() != "CPT1\n":
            raise ValueError("missing CPT1 timing header")
        dst.write("CPT1\n")
        for line in src:
            words = line.split()
            if words[0] == "end" or int(words[1]) >= fields:
                break
            dst.write(line)
            rows += 1
            tasks = int(words[5])
            if words[0] == "submit":
                event = next(accepted, None)
                if event is None:
                    raise ValueError("a submission after the last accepted buffer of the cut capture")
                queue.append([event.ordinal, event.address, 0, len(event.payload)])
                submitted += 1
            elif words[0] == "span":
                if not queue:
                    raise ValueError("a span with no queued buffer")
                queue[0][2] += int(words[6])
            elif words[0] == "retire":
                if not queue or queue[0][2] != queue[0][3]:
                    raise ValueError("a retirement before the last span of its buffer")
                queue.popleft()
        if next(accepted, None) is not None:
            raise ValueError("an accepted buffer of the cut capture has no submission in the timing")
        dst.write(f"end {fields} {logic} {reads} {dispatches} {tasks} {rows}\n")
    header = playback.HEADER.pack
    with avcapture.open_capture(Path(played)) as src, gzip_writer(played_out) as dst:
        if src.read(4) != b"CPS1":
            raise ValueError("missing CPS1 header")
        dst.write(b"CPS1")
        while True:
            raw = src.read(playback.HEADER.size)
            if len(raw) != playback.HEADER.size:
                raise ValueError("truncated CPS1 record")
            kind, index, vi, _, _, _, size, _ = playback.HEADER.unpack(raw)
            if kind != playback.SPAN or vi >= fields:
                break
            data = src.read(size)
            if len(data) != size:
                raise ValueError("truncated playback samples")
            dst.write(raw + data)
            spans += 1
            pairs += size // 4
        tails = [entry for entry in queue if entry[2] < entry[3]]
        for index, address, offset, length in tails:
            dst.write(header(playback.TAIL, index, fields, logic, address, offset, length - offset, length))
        dst.write(header(playback.END, submitted, fields, logic, spans, pairs, len(tails), 0))


def output_counts(path):
    with avcapture.open_capture(path) as left, avcapture.open_capture(path) as right:
        stats = avcapture.compare(left, right)
    return {"fields": stats.video, "pictures": stats.pictures, "buffers": stats.buffers, "samples": stats.samples,
            "nonzero_buffers": stats.nonzero_buffers, "picture_sha256": stats.picture_sha256,
            "pcm_sha256": stats.pcm_sha256}


def played_counts(stats):
    return {"spans": stats.spans, "pairs": stats.played_pairs, "sha256": stats.played_sha256,
            "pending": [list(r) for r in stats.pending_ranges],
            "pending_pairs": sum(size // 4 for _, _, size in stats.pending_ranges),
            "pairs_unlike_queued": stats.different_pairs}


def reference(refs, frames, av, played, out):
    prefix = refs / "reference-prefix.orc"
    out.mkdir(parents=True, exist_ok=True)
    sources = {"av": same_files(*av, ("output.gz", "events.tsv", "stream.bin", "final.eep"))}
    clock = viclock.pack(prefix, av[0] / "events.tsv", av[1] / "events.tsv", out / "vi-clock.bin", frames)
    logic = cut_cav(av[0] / "output.gz", clock["fields"], out / "output.gz")
    if logic != frames and clock["tail_fields"]:
        raise ValueError(f"the last field is in logic frame {logic}, not {frames}")
    counts = {"version": COUNTS_VERSION, "end": END_RULE, "logic_frames": frames, **clock,
              "refs": {name: sha256(refs / name) for name in
                       ("reference-prefix.orc", "audio.bin", "calls.bin", "seed.eep")},
              "vi_clock_sha256": sha256(out / "vi-clock.bin"), "output": output_counts(out / "output.gz"),
              "content_sha256": {"output.gz": content_sha256(out / "output.gz")}}
    if not played:
        print("campaign AV reference: no playback captures, so the counts file has no played audio")
    if played:
        sources["played"] = same_files(*played, ("played.bin", "ai.tsv", "events.tsv", "stream.bin", "final.eep"))
        if sources["played"]["events.tsv"] != sources["av"]["events.tsv"]:
            raise ValueError("the playback captures have another clock than the output captures")
        cut_played(out / "output.gz", played[0] / "ai.tsv", played[0] / "played.bin", played[0] / "events.tsv",
                   clock["fields"], out / "ai.tsv", out / "played.bin")
        stats = playback.verify(out / "output.gz", out / "played.bin", out / "ai.tsv")
        counts["played"] = played_counts(stats)
        counts["played"]["queued_pairs_minus_played"] = counts["output"]["samples"] - stats.played_pairs
    counts["captures"] = sources
    (out / "counts.json").write_text(json.dumps(counts, indent=1) + "\n")
    return counts


def read_counts(path):
    counts = json.loads(Path(path).read_text())
    if counts.get("version") != COUNTS_VERSION:
        raise ValueError(f"{path}: unknown counts file version")
    if counts.get("end") != END_RULE:
        raise ValueError(f"{path}: the counts file has no end or an unknown end")
    return counts


def require_output(stats, counts, keys=None):
    """Raise unless the compared output has the frozen counts and digests of the segment (as require_attract).
    With KEYS, only those: the check compares the VI fields and the AI buffers apart."""
    found = {"fields": stats.video, "pictures": stats.pictures, "buffers": stats.buffers, "samples": stats.samples,
             "nonzero_buffers": stats.nonzero_buffers, "picture_sha256": stats.picture_sha256,
             "pcm_sha256": stats.pcm_sha256}
    if set(counts["output"]) != set(found):
        raise ValueError(f"the counts file's output keys are {sorted(counts['output'])}, not {sorted(found)}")
    for key, value in counts["output"].items():
        if keys is not None and key not in keys:
            continue
        if found[key] != value:
            raise ValueError(f"output {key} {found[key]}, the segment's counts file has {value}")


def require_played(stats, counts):
    """Raise unless the native played audio (playback.verify of the native CPS1) has the frozen counts of the
    segment's played audio."""
    for key, value in played_counts(stats).items():
        if counts["played"][key] != value:
            raise ValueError(f"played {key} {value}, the segment's counts file has {counts['played'][key]}")


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = parser.add_subparsers(dest="command", required=True)
    cmd = sub.add_parser("reference")
    cmd.add_argument("--refs", type=Path, required=True,
                     help="the segment's strict references: reference-prefix.orc, audio.bin, calls.bin, seed.eep")
    cmd.add_argument("--frames", type=int, required=True, help="the STATE records of the strict replay")
    cmd.add_argument("--av", type=Path, nargs=2, required=True, help="the two output captures")
    cmd.add_argument("--played", type=Path, nargs=2, help="the two playback captures")
    cmd.add_argument("--out", type=Path, required=True)
    args = parser.parse_args()
    try:
        counts = reference(args.refs, args.frames, args.av, args.played, args.out)
    except (OSError, ValueError, EOFError) as error:
        parser.exit(1, f"campaign AV reference: {error}\n")
    print(json.dumps({k: v for k, v in counts.items() if k != "captures"}, indent=1))


if __name__ == "__main__":
    main()
