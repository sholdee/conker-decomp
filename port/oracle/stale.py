#!/usr/bin/env python3
"""stale.py: put the stale-value observer's rows into a recording as STALE records (README.md, "Stale stack values").

    stale.py add RECORDING ROWS OUT     RECORDING with one STALE record for each row, at the row's stream position
    stale.py strip RECORDING OUT        RECORDING without its STALE records
    stale.py check OLD NEW              NEW without its STALE records is byte for byte OLD

ROWS is the `stale.tsv` of a run of the stale-value observer (stale-observer/) on the recording's own input. Its
stream must be the recording's stream (orarun.py checks it), so each row's ring offset is a byte position in the
recording's stream. The add places the record before the record that the game wrote at that position. It checks
that the STATE records before it are the row's count, and refuses rows that the observer marks as unsafe. The
walk reads one header word per record, so a recording of 200 MB needs no record list.
"""
import struct
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import orc  # noqa: E402


class RowsError(Exception):
    pass


def read_rows(text):
    """The rows of a stale.tsv: a list of dicts. Raises RowsError when the observer lost rows, when a check of the
    bytes at the routine's read failed or found no row, or when a row is not on the main thread or not at a record
    boundary."""
    lines = text.splitlines()
    if not lines or not lines[0].startswith("# stale observer: "):
        raise RowsError("not a stale observer file")
    head = lines[0][len("# stale observer: "):].split()
    counts = dict(zip(head[0::2], (int(v) for v in head[1::2])))
    if set(counts) != {"reads", "rows", "checks", "mismatches", "unmatched"}:
        raise RowsError("bad header: %s" % lines[0])
    if counts["reads"] != counts["rows"]:
        raise RowsError("the observer lost rows: %d reads, %d rows" % (counts["reads"], counts["rows"]))
    if counts["mismatches"] or counts["unmatched"]:
        raise RowsError("%d checks at the read differ from the row and %d have no row: the site's PC is too early"
                        % (counts["mismatches"], counts["unmatched"]))
    rows = []
    for line in lines[1:]:
        if line.startswith("#"):
            continue
        f = line.split()
        if len(f) != 9 or f[0] != "S":
            raise RowsError("bad row: %s" % line)
        row = dict(site=int(f[1]), offset=int(f[2]), cursor=int(f[3]), states=int(f[4]), thread=int(f[5]),
                   sp=int(f[6], 16), ra=int(f[7], 16), data=bytes.fromhex(f[8]))
        if row["site"] not in orc.STALE_SITES or len(row["data"]) != orc.STALE_SITES[row["site"]][1]:
            raise RowsError("unknown site or wrong size: %s" % line)
        if row["thread"] != orc.MAIN_THREAD:
            raise RowsError("a read on thread %d: %s" % (row["thread"], line))
        if row["cursor"] != row["offset"] or row["offset"] % 4:
            raise RowsError("a read inside a record: %s" % line)
        if rows and row["offset"] < rows[-1]["offset"]:
            raise RowsError("rows out of order: %s" % line)
        rows.append(row)
    if len(rows) != counts["rows"]:
        raise RowsError("%d rows, the header says %d" % (len(rows), counts["rows"]))
    return rows


def stale_record(row):
    payload = [row["site"], len(row["data"])] + orc.bytes_payload(row["data"])
    return struct.pack("<%dI" % (len(payload) + 1), orc.STALE | len(payload) << 8 | orc.MAIN_THREAD << 24, *payload)


def walk(data):
    """(header, first body word, [(word index, kind, thread, length)]) of a recording's records, with the checks of
    orc.decode that the header words need."""
    if len(data) % 4 or len(data) < orc.FIXED_WORDS * 4:
        raise orc.FormatError("not a recording: %d bytes" % len(data))
    words = memoryview(data).cast("I") if sys.byteorder == "little" else None
    if words is None:
        raise orc.FormatError("stale.py needs a little-endian host")
    h = dict(zip(orc.HEADER_FIELDS, words[:orc.FIXED_WORDS]))
    if h["magic"] != orc.MAGIC or h["version"] != orc.VERSION:
        raise orc.FormatError("not a recording of format version %d" % orc.VERSION)
    first = h["header_words"]
    if first != orc.FIXED_WORDS + h["state_count"] or h["body_words"] != len(words) - first:
        raise orc.FormatError("header and size disagree")
    out = []
    at = first
    while at < len(words):
        w = words[at]
        length = (w >> 8) & 0xFFFF
        if at + 1 + length > len(words):
            raise orc.FormatError("record at word %d runs past the end" % at)
        out.append((at, w & 0xFF, w >> 24, length))
        at += 1 + length
    if len(out) != h["record_count"] or not out or out[-1][1] != orc.END:
        raise orc.FormatError("record count or END wrong")
    return h, first, out


def rebuild(data, h, pieces, records, body_words):
    head = bytearray(data[:h["header_words"] * 4])
    struct.pack_into("<I", head, orc.HEADER_FIELDS.index("record_count") * 4, records)
    struct.pack_into("<I", head, orc.HEADER_FIELDS.index("body_words") * 4, body_words)
    return bytes(head) + b"".join(pieces)


def add(data, rows):
    """(the recording with a STALE record for each row, rows placed, rows past the end of the recording)."""
    h, first, recs = walk(data)
    if any(kind == orc.STALE for _, kind, _, _ in recs):
        raise orc.FormatError("the recording has STALE records already")
    pieces, added, words, extra = [], 0, 0, 0
    offset = states = 0
    pending = list(rows)
    previous = first * 4
    for at, kind, thread, length in recs:
        if kind not in orc.HOST_KINDS or kind == orc.END:
            while pending and pending[0]["offset"] <= offset:
                row = pending.pop(0)
                if row["offset"] != offset:
                    raise orc.FormatError("row at stream byte %d is inside a record" % row["offset"])
                if row["states"] != states:
                    raise orc.FormatError("row at stream byte %d: %d STATE records before it, the observer counted %d"
                                          % (offset, states, row["states"]))
                pieces.append(data[previous:at * 4])
                previous = at * 4
                record = stale_record(row)
                pieces.append(record)
                added += 1
                extra += len(record) // 4
        if kind not in orc.HOST_KINDS:
            offset += 4 * (1 + length)
            states += kind == orc.STATE and thread == orc.MAIN_THREAD
        words = at + 1 + length
    pieces.append(data[previous:words * 4])
    out = rebuild(data, h, pieces, h["record_count"] + added, h["body_words"] + extra)
    return out, added, len(pending)


def strip(data):
    """(the recording without its STALE records, the records removed)."""
    h, first, recs = walk(data)
    pieces, removed, extra = [], 0, 0
    previous = first * 4
    for at, kind, _, length in recs:
        if kind == orc.STALE:
            pieces.append(data[previous:at * 4])
            previous = (at + 1 + length) * 4
            removed += 1
            extra += 1 + length
    pieces.append(data[previous:])
    return rebuild(data, h, pieces, h["record_count"] - removed, h["body_words"] - extra), removed


def main(argv):
    try:
        if len(argv) == 4 and argv[0] == "add":
            rows = read_rows(Path(argv[2]).read_text())
            out, added, past = add(Path(argv[1]).read_bytes(), rows)
            if len(out) < 64 << 20:
                orc.decode(out)  # the full reader too, where it is quick
            Path(argv[3]).write_bytes(out)
            print("stale.py: %d STALE records added, %d rows past the end of the recording" % (added, past))
            return 0
        if len(argv) == 3 and argv[0] == "strip":
            out, removed = strip(Path(argv[1]).read_bytes())
            Path(argv[2]).write_bytes(out)
            print("stale.py: %d STALE records removed" % removed)
            return 0
        if len(argv) == 3 and argv[0] == "check":
            old = Path(argv[1]).read_bytes()
            out, removed = strip(Path(argv[2]).read_bytes())
            if out != old:
                print("stale.py: %s without its %d STALE records is not %s" % (argv[2], removed, argv[1]))
                return 1
            print("stale.py: %s is %s with %d STALE records, and nothing else changed" % (argv[2], argv[1], removed))
            return 0
    except (OSError, orc.FormatError, RowsError) as e:
        print("stale.py: %s" % e)
        return 2
    sys.exit(__doc__.split("\n\n")[1].strip())


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
