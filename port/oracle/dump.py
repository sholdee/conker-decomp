#!/usr/bin/env python3
"""dump.py: print an oracle recording as text (README.md, "The recording file").

  dump.py FILE                    the header and every record, one line each
  dump.py FILE --kinds STATE,MSG  only these record kinds
  dump.py FILE --summary          the header and the number of records of each kind
  dump.py --diff A B              the first records where two recordings of one build differ
  dump.py --replay-check REC OUT  the replay test: the main thread's records of the replay OUT against the
                                  recording REC (README.md, "Replay")

The reader is strict: it stops on a file that is not a complete recording (orc.decode). --incomplete reads one
that a run did not complete (OUT/<name>.FAILED.orc) too. --diff and --replay-check refuse two files of different
builds (README.md, "One build").

The state entries are named from state.us.tsv (--state) when its CRC matches the header's; else they are
numbered. Call sites are named path:function#ordinal from the SITES table and the sources in --src (default
conker/src).
"""
import argparse
import signal
import sys
import zlib
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import orc  # noqa: E402
from oracle import enclosing_function, find_sites  # noqa: E402

THREADS = {1: "idle", 3: "main", 4: "audio", 0x14: "sched", 0x15: "prenmi", 0: "sdk"}
BUILD_FIELDS = ("rom_crc", "code_crc", "tree_diff_crc", "build_commit0", "build_commit1", "build_commit2",
                "build_commit3", "build_commit4", "state_crc")
REPLAY_ERRORS = {0x100: "the input record is of another kind or for another site or source",
                 0x200: "no input left", 0x300: "more than 8 messages waited for their turn"}


def state_names(path, header):
    """The entry names of state.us.tsv, or None when the file's CRC is not the header's."""
    try:
        lines = Path(path).read_text().splitlines()
    except OSError:
        return None
    canon = []
    names = []
    for line in lines:
        if not line.strip() or line.startswith("#"):
            continue
        f = [x.strip() for x in line.split("\t")]
        canon.append("\t".join(f))
        names.append(f[0])
    if zlib.crc32("\n".join(canon).encode()) != header["state_crc"] or len(names) != header["state_count"]:
        return None
    return names


def site_names(src, table):
    """The names of the SITES table: path:function#ordinal, found by the CRC32s in src/game."""
    want = {(p, f) for p, f, _, _ in table}
    found = {}
    root = Path(src)
    for p in sorted(root.rglob("*.c")) if root.is_dir() else []:
        rel = str(p.relative_to(root))
        if zlib.crc32(rel.encode()) not in {w[0] for w in want}:
            continue
        text = p.read_text(errors="replace")
        for n, _ in find_sites(text):
            func = enclosing_function(text, n) or "?"
            found[(zlib.crc32(rel.encode()), zlib.crc32(func.encode()))] = (rel, func)
    out = []
    for p, f, k, _ in table:
        rel, func = found.get((p, f), ("path 0x%08X" % p, "function 0x%08X" % f))
        out.append("%s:%s#%d" % (rel, func, k))
    return out


def signed(w):
    return w - (1 << 32) if w & 0x80000000 else w


class Printer:
    def __init__(self, header, types, records, names, src):
        self.h, self.types = header, types
        self.names = names or ["#%d" % i for i in range(len(types))]
        self.sites = site_names(src, orc.sites(records))

    def value(self, i, word):
        v = orc.decode_value(self.types[i], word)
        return "%.9g" % v if isinstance(v, float) else str(v)

    def site(self, s):
        return self.sites[s] if s < len(self.sites) else "site %d" % s

    def record(self, kind, thread, payload):
        name = orc.KINDS[kind][0]
        th = "host" if kind in (orc.END, orc.SITES) else THREADS.get(thread, "thread %d" % thread)
        if kind == orc.MSG:
            body = "type %d, gFrameTicks %d" % (payload[0], signed(payload[1]))
        elif kind == orc.PADS:
            pads = []
            for c in range(4):
                w = payload[c]
                err = (payload[4] >> (8 * c)) & 0xFF
                x, y = (w >> 8) & 0xFF, w & 0xFF
                pads.append("%04X %+d %+d%s" % (w >> 16, x - 256 if x & 0x80 else x, y - 256 if y & 0x80 else y,
                                                " err%d" % err if err else ""))
            body = " | ".join(pads)
        elif kind == orc.TICKS:
            body = "gFrameTicks %d" % payload[0]
        elif kind == orc.COUNT:
            body = "%s = 0x%08X" % (self.site(payload[0]), payload[1])
        elif kind == orc.TIME:
            body = "%s = 0x%08X%08X" % (self.site(payload[0]), payload[1], payload[2])
        elif kind == orc.VALUE:
            body = "%s = %d" % (orc.source_name(payload[0]), signed(payload[1]))
        elif kind == orc.DATA:
            body = "%s = %d, %d bytes %s" % (orc.source_name(payload[0]), signed(payload[1]), payload[2],
                                             "".join("%08X" % w for w in payload[3:]))
        elif kind == orc.TICKW:
            body = "gFrameTicks %d%s" % (signed(payload[0]), ", in a frame" if payload[1] else "")
        elif kind == orc.SITES:
            body = "%d call sites: %s" % (len(self.sites), " ".join(self.sites))
        elif kind == orc.STALE:
            name_, _ = orc.STALE_SITES.get(payload[0], ("site %d" % payload[0], 0))
            body = "%s: %d bytes %s" % (name_, payload[1], orc.payload_bytes(payload[2:], payload[1]).hex())
        elif kind == orc.STATE:
            n = len(self.types)
            vals, masks = payload[3:3 + n], payload[3 + n:]
            items = []
            for i, w in enumerate(vals):
                bad = masks[i // 32] >> (i % 32) & 1
                items.append("%s=%s" % (self.names[i], "-" if bad else self.value(i, w)))
            body = "frame %d (rendered %d, timing %d): %s" % (payload[0], payload[1], payload[2], " ".join(items))
        else:
            body = "frames run %d, status %s" % (payload[0], orc.STATUS.get(payload[1], payload[1]))
        return "%-5s %-6s %s" % (name, th, body)


def header_text(h):
    commit = "".join("%08x" % h["build_commit%d" % i] for i in range(5))
    lines = ["%s: format %d, %s, status %s" % ({0: "recording", 2: "DEVELOPMENT replay output (not strict)"}.get(h["mode"], "replay output"),
                                              h["version"],
                                              orc.SCENARIO.get(h["scenario"], "?"),
                                              orc.STATUS.get(h["status"], h["status"]))]
    if h["scenario"] == 1:
        lines[0] += ", level %d spawn %d" % (h["level"], h["spawn"])
    lines.append("frames %d of %d, %d records, %d state entries (list CRC 0x%08X), input CRC 0x%08X, %d call sites"
                 % (h["frames_run"], h["frames_requested"], h["record_count"], h["state_count"], h["state_crc"],
                    h["input_crc"], h["site_count"]))
    lines.append("build: commit %s%s, test ROM CRC32 0x%08X, trace code CRC32 0x%08X" % (
        commit, ", uncommitted changes CRC32 0x%08X" % h["tree_diff_crc"] if h["tree_diff_crc"] else "",
        h["rom_crc"], h["code_crc"]))
    lines.append("failed allocations: heap %d, sound state %d" % (h["heap_alloc_failures"],
                                                                   h["sound_alloc_failures"]))
    lines.append("emulator: R4300Emulator %d, RandomizeInterrupt %d, save type %s, CountPerOp %d, RDRAM %d MB; "
                 "ring drops %d; scheduler gFrameTicks writes in a frame %d; unhooked init-code reads %d"
                 % (h["emu_mode"], h["randomize_interrupt"], orc.SAVE_TYPES.get(h["save_type"], "?"),
                    h["count_per_op"], h["rdram_bytes"] >> 20, h["drops"], h["sched_inframe_writes"],
                    h["unhooked_init_calls"]))
    if h["mode"]:
        lines.append("replay of the recording with CRC32 0x%08X; first error 0x%X at input word %d"
                     % (h["replay_of_crc"], h["replay_error"], h["replay_error_at"]))
    return "\n".join(lines)


def same_build(ha, hb):
    """The header fields that name the build and differ between two files."""
    return [f for f in BUILD_FIELDS if ha[f] != hb[f]]


def state_diff(x, y, pa, n):
    out = []
    for j in range(3):
        if x[2][j] != y[2][j]:
            out.append("  %s: %d / %d" % (("logic frame", "rendered frame", "timing flag")[j], x[2][j], y[2][j]))
    for j in range(n):
        if x[2][3 + j] != y[2][3 + j]:
            out.append("  %s: %s / %s" % (pa.names[j], pa.value(j, x[2][3 + j]), pa.value(j, y[2][3 + j])))
    if x[2][3 + n:] != y[2][3 + n:]:
        out.append("  invalid masks: %s / %s" % (x[2][3 + n:], y[2][3 + n:]))
    return out


def diff(a, b, pa, pb, limit):
    ha, ta, ra = a
    hb, tb, rb = b
    out = []
    for f in orc.HEADER_FIELDS:
        if ha[f] != hb[f]:
            out.append("header %s: %d / %d" % (f, ha[f], hb[f]))
    shown = 0
    for i in range(max(len(ra), len(rb))):
        x = ra[i] if i < len(ra) else None
        y = rb[i] if i < len(rb) else None
        if x == y:
            continue
        out.append("record %d:" % i)
        if x is not None and y is not None and x[0] == y[0] == orc.STATE:
            out += state_diff(x, y, pa, len(ta))
        else:
            out.append("  A: %s" % (pa.record(*x) if x else "(none)"))
            out.append("  B: %s" % (pb.record(*y) if y else "(none)"))
        shown += 1
        if shown >= limit:
            out.append("(stopped after %d differing records)" % limit)
            break
    if not out:
        out.append("no difference")
    return out


def compared(records):
    """The records that a replay must give again, with their index: the main thread's, without TICKW and STALE
    (the observer's, not the test ROM's) and with the rendered-frame word of STATE set to 0 (the host's frame, which
    the timing decides)."""
    out = []
    for i, (kind, thread, payload) in enumerate(records):
        if thread != orc.MAIN_THREAD or kind == orc.TICKW or kind in orc.HOST_KINDS:
            continue
        if kind == orc.STATE:
            payload = payload[:1] + [0] + payload[2:]
        out.append((i, (kind, thread, payload)))
    return out


def input_record(records, at):
    """The index of the recording's record whose input words start at or hold input word at (orc.input_words)."""
    pos = 0
    for i, (kind, thread, payload) in enumerate(records):
        if kind not in orc.INPUT_KINDS or thread != orc.MAIN_THREAD:
            continue
        if at < pos + 1 + len(payload):
            return i
        pos += 1 + len(payload)
    return None


def replay_check(rec, out, pr, po, path_rec):
    """The replay test (README.md, "Replay"): (lines, passed)."""
    hr, tr, rr = rec
    ho, to, ro = out
    lines = []
    crc = zlib.crc32(Path(path_rec).read_bytes())
    if not ho["mode"] or ho["replay_of_crc"] != crc:
        return ["the second file is not a replay of the first (replay_of_crc 0x%08X, the recording's CRC32 0x%08X)"
                % (ho["replay_of_crc"], crc)], False
    identity = ["scenario", "level", "spawn", "input_crc"]
    if hr["scenario"] == orc.NORMAL:
        if hr["capture_version"] != orc.CAPTURE_VERSION or ho["capture_version"] != orc.CAPTURE_VERSION:
            return [f"normal original and replay require capture_version {orc.CAPTURE_VERSION}"], False
        identity.extend((*orc.RECIPE_FIELDS, "state_table_crc"))
    for field in identity:
        if hr[field] != ho[field]:
            return [f"replay {field} differs from original"], False
    difference = orc.site_difference(orc.sites(rr), orc.sites(ro))
    if difference:
        return [difference], False
    a, b = compared(rr), compared(ro)
    nstate = sum(1 for _, r in a if r[0] == orc.STATE)
    lines.append("replay: R4300Emulator %d, RandomizeInterrupt %d (recording: %d, %d); %d main-thread records, "
                 "%d logic frames" % (ho["emu_mode"], ho["randomize_interrupt"], hr["emu_mode"],
                                      hr["randomize_interrupt"], len(a), nstate))
    if ho["status"] != 0:
        err = ho["replay_error"]
        lines.append("the replay stopped: status %s, error 0x%X (%s)" % (
            orc.STATUS.get(ho["status"], ho["status"]), err, REPLAY_ERRORS.get(err & 0xF00, "?")))
        i = input_record(rr, ho["replay_error_at"])
        if i is not None:
            lines.append("  the recording's input record %d: %s" % (i, pr.record(*rr[i])))
    for k in range(len(a)):
        if k >= len(b) or a[k][1] != b[k][1]:
            i = a[k][0]
            lines.append("first difference at the recording's record %d (main-thread record %d):" % (i, k))
            if k < len(b) and a[k][1][0] == b[k][1][0] == orc.STATE:
                lines += state_diff(a[k][1], b[k][1], pr, len(tr))
            else:
                lines.append("  recording: %s" % pr.record(*rr[i]))
                lines.append("  replay:    %s" % (po.record(*ro[b[k][0]]) if k < len(b) else "(none)"))
            prev = [j for j, (kind, thread, _) in enumerate(rr[:i]) if kind in orc.INPUT_KINDS
                    and thread == orc.MAIN_THREAD]
            if prev:
                lines.append("  the input before it: %s" % pr.record(*rr[prev[-1]]))
            return lines, False
    if ho["status"] != 0:
        return lines, False
    lines.append("PASS: the replay gives the recording's %d main-thread records again (%d STATE records)"
                 % (len(a), nstate))
    return lines, True


def main():
    signal.signal(signal.SIGPIPE, signal.SIG_DFL)  # dump.py FILE | head
    ap = argparse.ArgumentParser()
    ap.add_argument("files", nargs="+")
    ap.add_argument("--state", default=str(HERE / "state.us.tsv"))
    ap.add_argument("--src", default=str(HERE.parent.parent / "conker/src"))
    ap.add_argument("--kinds", default="", help="record kinds to print, separated by commas (MSG PADS TICKS COUNT "
                                                 "TIME STATE VALUE DATA TICKW SITES STALE END)")
    ap.add_argument("--summary", action="store_true")
    ap.add_argument("--diff", action="store_true")
    ap.add_argument("--replay-check", action="store_true")
    ap.add_argument("--incomplete", action="store_true", help="read a recording that a run did not complete")
    ap.add_argument("--limit", type=int, default=10, help="--diff: the differing records to show")
    a = ap.parse_args()
    recs = []
    for k, path in enumerate(a.files):
        try:  # --replay-check reads a failed replay too, to report where it stopped
            h, types, records = orc.read(path, a.incomplete or (a.replay_check and k == 1))
        except (OSError, orc.FormatError) as e:
            sys.exit("dump: %s: %s" % (path, e))
        recs.append(((h, types, records), Printer(h, types, records, state_names(a.state, h), a.src)))
    if a.diff or a.replay_check:
        if len(recs) != 2:
            sys.exit("dump: --diff and --replay-check take two files")
        other = same_build(recs[0][0][0], recs[1][0][0])
        if other:
            sys.exit("dump: the files are recordings of different builds (%s): a recording belongs to one build "
                     "of the reference (README.md, \"One build\")" % ", ".join(other))
        if a.replay_check:
            lines, ok = replay_check(recs[0][0], recs[1][0], recs[0][1], recs[1][1], a.files[0])
        else:
            lines = diff(recs[0][0], recs[1][0], recs[0][1], recs[1][1], a.limit)
            ok = lines == ["no difference"]
        print("\n".join(lines))
        sys.exit(0 if ok else 1)
    want = {k.strip().upper() for k in a.kinds.split(",") if k.strip()}
    for (h, types, records), pr in recs:
        print(header_text(h))
        if a.summary:
            counts = {}
            for kind, _, _ in records:
                counts[orc.KINDS[kind][0]] = counts.get(orc.KINDS[kind][0], 0) + 1
            print(" ".join("%s %d" % kv for kv in sorted(counts.items())))
            values = {}
            for kind, thread, p in records:
                if kind in (orc.VALUE, orc.DATA):
                    src = "osEepromRead" if p[0] & 0xFF == 0x10 else orc.source_name(p[0])
                    key = "%s/%s" % (src, THREADS.get(thread, thread))
                    values[key] = values.get(key, 0) + 1
            if values:
                print("values: " + ", ".join("%s %d" % kv for kv in sorted(values.items())))
            continue
        for kind, thread, payload in records:
            if not want or orc.KINDS[kind][0] in want:
                print(pr.record(kind, thread, payload))


if __name__ == "__main__":
    main()
