#!/usr/bin/env python3
"""Compare the port's oracle output with a recording, and report the first difference.

    orccompare.py RECORDING PORT_OUTPUT [--heap-refusals FILE]

Both files are recordings (port/oracle/README.md, "The recording file"). The port writes PORT_OUTPUT when
PORT_ORACLE_REPLAY and PORT_ORACLE_OUT are set (port/src/replay/oracle.c). The command compares the main thread's
STATE records in order: the logic frame index, the flags, every state value and the invalid masks. It leaves
out the rendered frame, which only the emulator has. At the first difference it prints the logic frame and
each entry that differs, with both values. If one run has fewer STATE records, it says where that run
stopped. It also compares the STALE records (README.md, "Stale stack values"): in each logic frame that the port
finished, the port must have taken the recording's STALE records, in order, with the same site and bytes.
Exit status: 0 when every STATE record of the recording is matched, 1 on a difference, 2 on a bad file.
PORT_OUTPUT of a development replay (header mode 2, port/src/replay/devreplay.h) is never a strict result: the command
says so on its first and last lines, and it exits with 3 where a strict output would give 0.
--heap-refusals gives the recording's heap refusal list (orc.py, HEAP_REFUSALS). The recording is then read with the
list, so its listed heap_alloc failures do not make it incomplete. Without it, such a recording is a bad file.
"""
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent.parent / "oracle"))
import oracle  # noqa: E402
import orc  # noqa: E402


def states(records):
    return [p for kind, thread, p in records if kind == orc.STATE and thread == orc.MAIN_THREAD]


def stale_reads(records):
    """(logic frame, site, bytes) of each main-thread STALE record. The logic frame is the count of STATE records
    before it."""
    out, frame = [], 0
    for kind, thread, p in records:
        if thread != orc.MAIN_THREAD:
            continue
        if kind == orc.STATE:
            frame += 1
        elif kind == orc.STALE:
            out.append((frame, p[0], orc.payload_bytes(p[2:], p[1])))
    return out


def compare_stale(rrec, prec, frames):
    """0 when the port took each STALE record of the recording's first `frames` logic frames, else 1."""
    rs = [r for r in stale_reads(rrec) if r[0] < frames]
    ps = stale_reads(prec)
    for i, (r, p) in enumerate(zip(rs, ps)):
        if r != p:
            print(f"first difference: STALE read {i}: the recording has site {r[1]} in logic frame {r[0]}, bytes "
                  f"{r[2].hex()}; the port site {p[1]} in logic frame {p[0]}, bytes {p[2].hex()}")
            return 1
    if len(ps) < len(rs):
        r = rs[len(ps)]
        print(f"first difference: STALE read {len(ps)}: the port did not take site {r[1]} of logic frame {r[0]}")
        return 1
    return 0


def main():
    args = sys.argv[1:]
    refusals = None
    if len(args) == 4 and args[2] == "--heap-refusals":
        refusals = args[3]
        args = args[:2]
    if len(args) != 2:
        sys.exit(__doc__.split("\n\n")[1].strip())
    try:
        rh, rtypes, rrec = orc.read(args[0], heap_refusals=refusals)
        ph, ptypes, prec = orc.read(args[1], allow_incomplete=True)
    except (OSError, orc.FormatError) as e:
        print(f"orccompare: {e}")
        return 2
    if rh["state_crc"] != ph["state_crc"] or rtypes != ptypes:
        print("orccompare: the two files use different state lists (CRC 0x%08X and 0x%08X)"
              % (rh["state_crc"], ph["state_crc"]))
        return 2
    development = ph["mode"] == 2
    if development:
        print("orccompare: DEVELOPMENT REPLAY, NOT A STRICT RESULT: unmeasured raster modes can draw")
    status = compare(rh, rtypes, rrec, ph, ptypes, prec)
    if development:
        print("orccompare: development replay, not a strict result")
        return 3 if status == 0 else status
    return status


def compare(rh, rtypes, rrec, ph, ptypes, prec):
    entries, _ = oracle.read_state(Path(__file__).resolve().parent.parent / "oracle" / "state.us.tsv")
    names = [e["name"] for e in entries] if len(entries) == len(rtypes) else [str(i) for i in range(len(rtypes))]
    rs, ps = states(rrec), states(prec)
    n = len(rtypes)
    for i, (r, p) in enumerate(zip(rs, ps)):
        if r[0] == p[0] and r[2:] == p[2:]:
            continue
        print(f"first difference: STATE record {i} (logic frame {r[0]} of the recording, {p[0]} of the port)")
        if r[2] != p[2]:
            print(f"  flags: recording {r[2]}, port {p[2]}")
        for k in range(n):
            if r[3 + k] != p[3 + k]:
                print(f"  {names[k]}: recording {orc.decode_value(rtypes[k], r[3 + k])}, "
                      f"port {orc.decode_value(rtypes[k], p[3 + k])}")
        if r[3 + n:] != p[3 + n:]:
            print(f"  invalid masks: recording {r[3 + n:]}, port {p[3 + n:]}")
        return 1
    if compare_stale(rrec, prec, len(ps)):
        return 1
    if len(ps) < len(rs):
        end = [p for kind, _, p in prec if kind == orc.END]
        status = orc.STATUS.get(end[0][1], end[0][1]) if end else "no END record"
        print(f"first difference: STATE record {len(ps)}: the port stopped ({status}) after {len(ps)} STATE "
              f"records; the recording has {len(rs)}")
        return 1
    print(f"orccompare: {len(rs)} STATE records match" + (f" (the port wrote {len(ps)})" if len(ps) > len(rs) else ""))
    return 0


if __name__ == "__main__":
    sys.exit(main())
