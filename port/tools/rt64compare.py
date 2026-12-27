#!/usr/bin/env python3
"""Compare RT64's shown frames with the software core's on a recorded segment (ADR 0020, oracle plan step 1).

    rt64compare.py run --ref REF_DIR --out OUT [--handoff inproc|pipe|both] [--scale 1|2|both] [--frames N] ...
    rt64compare.py reads SOFTWARE_LOG OUT/reads.bin
    rt64compare.py report OUT [--threshold T] [--gap N] [--panels N]

The bar is "no artifacts, not exact pixels". So the tool reports regions over a threshold for a person to judge.

By default, run compares the 64-bit GBI play path in process and over the pipe.
It compares their game memory reads with a third replay on the same 64-bit software game.
Use --handoff inproc or --handoff pipe for one of these. An explicit --feed
selects the original pipe comparison. Use --feed both to run GBI and RDP over the pipe.
With --scale both, repeat at twice the resolution under OUT/2x. Use --save-states FIRST LAST
to save pairs of frames for specific STATE records, even under the threshold.
Use --play to continue the RT64 feed through a software stop, as in conker-rt64.

Each replay uses the segment in REF_DIR (reference-prefix.orc, audio.bin, calls.bin, seed.eep and, if
present, heap-refusals.bin), as the replay gate runs it. The software core draws every frame into
game memory. In process, RT64 receives each latched buffer through updateScreen. On a swap, both paths
compare the same target with the software frame. RT64 draws with the original aspect and no interpolation.
The harness reads the color target back and compares the two frames in tiles
(port/rt64/live_compare.h). After the replay, orccompare.py checks the game state against the reference.

report: reads OUT and writes report.md, episodes.tsv and a PNG panel (software, RT64, difference) of the worst
frame of each of the worst episodes. It runs at the end of run, and again with other thresholds at or above the
floor of the run.

Terms:
- Tile score: the largest difference of the mean red, green or blue of one tile (8 x 8 pixels by default), 0 to
  255. A mean hides the edge, dither and filtering differences of single pixels.
- Region: 4-connected tiles at or over the threshold. A frame is over when its largest region has at least
  MIN_TILES tiles (default 3), or when one tile reaches twice the threshold. Edges and sub-pixel shifts give
  single tiles near 32 to 48 (calibration on w3), so one tile at the threshold is not a finding.
- Episode: frames over the threshold with gaps of at most GAP shown frames.
- Hard findings: a crash or a hang of either process, a missing frame (RT64 has no target at the shown address), a
  black frame (RT64 lit under 0.1% of the frame where the software frame lit over 1%), a failed state check, and a
  dropped task. A limit of the pipe (port/src/picture/live_rdp.c: command words, texture uploads, an image that maps to no
  slot) stops the game by name, as in the play mode, so it shows as a crash. Only in RDP mode without --play, a tile load
  without a GPU surface drops its task (RT64 gets a full sync alone) and the comparison goes on.
- State check: orccompare.py must match every STATE record. A run with --frames under the recording's length
  uses copies of the audio timing and calls through that STATE in OUT. It passes when the port stopped
  complete at exactly that count ("prefix"). Any other difference is a failure.
- Run and report return 1 if the state check fails, a process crashes or hangs, the feed does not finish,
  or a run requests frames and records none. Other hard findings are in the report, with status 0.
- Expected differences, labelled per episode by the game's flags (FLAGS):
  - "cpu": the CPU changed a picture. The pipe skips CPU edits. In process, updateScreen can apply
    edits to the latched buffer after the software task finishes.
  - "stopped": a software task stopped, so the reference frame itself can be incomplete.
  - "dropped": a task that RT64 did not draw (a load tile without a GPU surface). "reused" (flag 16) is only in runs
    of an older version, in which a fifth extra image took the slot of another.
  A frame is flagged for a kind if it, or one of the 8 shown frames before it, has that flag. An episode gets the
  label of a kind only if at least half of its frames over the threshold are flagged for it (in the order dropped,
  reused, stopped, cpu). So a long episode with a few flagged frames stays unexplained.

Run port/rt64/build.sh from the worktree root. For --feed, also build the original comparison game.

    port/toolchain/run.sh bash -c 'cmake -S port -B port/build/cmake-clang-release-rt64compare -G Ninja \\
        -DCMAKE_C_COMPILER=clang -DCMAKE_BUILD_TYPE=Release -DPORT_RT64_COMPARE=ON && \\
        cmake --build port/build/cmake-clang-release-rt64compare --target conker'

The run needs a Vulkan device and a desktop session (X11 or Wayland). conker-live draws into a hidden window, so it
shows nothing: its static SDL has no Vulkan in the offscreen driver. Run at most two at a time.
Outputs are captures of game frames: keep OUT out of git.
"""
import argparse
from collections import Counter
import ctypes
import gzip
from itertools import zip_longest
import json
import os
from pathlib import Path
import re
import shutil
import signal
import struct
import subprocess
import sys
import time
import zlib

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "port/oracle"))
import audiotiming
import orc
import stale

GAME = ROOT / "port/build/cmake-clang-release-rt64compare/conker"
RT64 = ROOT / "port/build/rt64/conker-live"
PLAY = ROOT / "port/build/rt64/game/conker-play-check"
SOFTWARE = ROOT / "port/build/rt64/game/conker-reads"
LIBRARY = ROOT / "port/build/rt64/libconker-gpu.so"
GRID_MAGIC = 0x31444947
GRID_FLOOR = 12  # Default in rt64/live_compare.h.
FRAME_FIELDS = ("frame field fields state task address vi_black flags level frontend missing black max over "
                "region mean ref_lit rt64_lit ref_hash rt64_hash").split()
# Frame flags from port/src/picture/live_rdp.c.
FLAGS = {1: "cpu-shown", 2: "cpu-surface", 4: "stopped", 8: "dropped", 16: "reused"}
CPU_FLAGS = 1 | 2
CPU_LOOKBACK = 8
# Labels explained by flags, in order, with their flag bits.
KINDS = (("dropped", 8), ("reused", 16), ("stopped", 4), ("cpu", CPU_FLAGS))


def read_frames(path, *, strict=False):
    """The rows of frames.tsv as dicts of ints (mean as float, address as hex)."""
    rows = []
    with open(path, newline="") as f:
        header = f.readline().rstrip("\r\n").split("\t")
        if strict and header != FRAME_FIELDS:
            raise ValueError("expected the full frame header")
        for number, line in enumerate(f, start=2):
            parts = line.rstrip("\r\n").split("\t")
            # Both hashes are unpadded decimal uint64s. Only the newline
            # distinguishes a short last hash from one cut off mid-write.
            if strict and (not line.endswith("\n") or len(parts) != len(header)):
                raise ValueError(f"incomplete row at line {number}")
            if len(parts) != len(header):
                break  # A row cut by a crash.
            row = {}
            for key, value in zip(header, parts):
                row[key] = float(value) if key == "mean" else int(value, 16) if key == "address" else int(value)
                if strict and key in ("ref_hash", "rt64_hash"):
                    if not 0 <= row[key] < 2**64 or str(row[key]) != value:
                        raise ValueError(f"invalid {key} at line {number}")
            rows.append(row)
    return rows


def read_grids(path, wanted, *, strict=False):
    """Read the requested grids. Only the gate requires a complete capture."""
    grids = {}
    if not strict and not path.exists():
        return grids
    data = path.read_bytes()
    if strict and not data.startswith(struct.pack("<I", GRID_MAGIC)):
        raise ValueError("missing grid header")
    at, columns, rows, tile = 0, 0, 0, 0
    while at + 4 <= len(data):
        word, = struct.unpack_from("<I", data, at)
        if word == GRID_MAGIC:
            if strict and at + 24 > len(data):
                raise ValueError(f"incomplete grid header at byte {at}")
            _, width, height, tile, columns, rows = struct.unpack_from("<6I", data, at)
            if strict and (not width or not height or not tile or columns != (width + tile - 1) // tile
                           or rows != (height + tile - 1) // tile):
                raise ValueError(f"invalid grid dimensions at byte {at}")
            at += 24
            continue
        size = columns * rows
        if at + 4 + size > len(data):
            if strict:
                raise ValueError(f"incomplete grid for frame {word}")
            break
        if strict and (word not in wanted or word in grids):
            raise ValueError(f"unexpected grid for frame {word}")
        if word in wanted:
            grids[word] = (columns, rows, tile, data[at + 4:at + 4 + size])
        at += 4 + size
    if strict and at != len(data):
        raise ValueError(f"incomplete grid record at byte {at}")
    return grids


def regions(columns, rows, scores, threshold):
    """Connected groups (4-neighbour) of tiles at or over threshold: [(tiles, max score, (x0, y0, x1, y1))] in
    tile units, largest first."""
    seen = set()
    found = []
    for start in range(columns * rows):
        if scores[start] < threshold or start in seen:
            continue
        stack, members = [start], []
        seen.add(start)
        while stack:
            i = stack.pop()
            members.append(i)
            x, y = i % columns, i // columns
            for nx, ny in ((x - 1, y), (x + 1, y), (x, y - 1), (x, y + 1)):
                j = ny * columns + nx
                if 0 <= nx < columns and 0 <= ny < rows and j not in seen and scores[j] >= threshold:
                    seen.add(j)
                    stack.append(j)
        xs = [i % columns for i in members]
        ys = [i // columns for i in members]
        found.append((len(members), max(scores[i] for i in members), (min(xs), min(ys), max(xs), max(ys))))
    found.sort(key=lambda r: (-r[0], -r[1]))
    return found


def is_hard(row):
    """Set by mark(): a black frame that differs visibly (one tile at the threshold: a fade to near black is not a
    finding), or a missing one after the first task (before it, the boot screen is the CPU's)."""
    return row["hard"]


def mark(rows, grids, threshold, min_tiles):
    """Set each row's "region" (largest region at threshold) and "is_over"."""
    for row in rows:
        grid = grids.get(row["frame"])
        if grid and row["max"] >= threshold:
            found = regions(grid[0], grid[1], grid[3], threshold)
            row["region"] = found[0][0] if found else 0
        else:
            row["region"] = 0
        row["hard"] = bool((row["black"] and row["max"] >= threshold) or (row["missing"] and row["task"]))
        row["is_over"] = not row["vi_black"] and (is_hard(row) or row["region"] >= min_tiles or
                                                  row["max"] >= 2 * threshold)


def episodes(rows, gap):
    """Group the frames that mark() put over. Each episode: first, last, frames, worst row, the flags of its
    frames and of the CPU_LOOKBACK shown frames before each one ("flags"), and for each kind of KINDS the number
    of its frames flagged for it ("flagged")."""
    found, current, last_frame = [], None, None
    for index, row in enumerate(rows):
        if not row["is_over"]:
            continue
        if current is not None and row["frame"] - last_frame > gap:
            found.append(current)
            current = None
        window, j = row["flags"], index - 1
        while j >= 0 and rows[j]["frame"] >= row["frame"] - CPU_LOOKBACK:
            window |= rows[j]["flags"]
            j -= 1
        if current is None:
            current = {"first": row, "last": row, "frames": 0, "worst": row, "flags": 0, "hard": 0,
                       "flagged": {kind: 0 for kind, _ in KINDS}}
        current["last"] = row
        current["frames"] += 1
        current["flags"] |= window
        for kind, bits in KINDS:
            current["flagged"][kind] += bool(window & bits)
        current["hard"] += is_hard(row)
        worst = current["worst"]
        if (is_hard(row), row["region"], row["max"]) > (is_hard(worst), worst["region"], worst["max"]):
            current["worst"] = row
        last_frame = row["frame"]
    if current is not None:
        found.append(current)
    return found


def label(episode):
    """The kind of an episode: hard, or the first kind of KINDS that flags at least half of its frames, or
    unexplained."""
    if episode["hard"]:
        return "hard"
    for kind, _ in KINDS:
        if 2 * episode["flagged"][kind] >= episode["frames"]:
            return kind
    return "unexplained"


def state_verdict(rc, first_line, frames):
    """match, prefix (all STATE records of a run shorter than the recording match) or mismatch."""
    if rc == 0:
        return "match"
    end = re.match(r"first difference: STATE record (\d+): the port stopped \(complete\) after (\d+) STATE "
                   r"records; the recording has (\d+)$", first_line)
    if rc == 1 and end and int(end[1]) == int(end[2]) == frames and int(end[3]) > frames:
        return "prefix"
    return "mismatch"


def state_of(meta):
    """The verdict of a run's state check, or None if it was skipped."""
    if meta.get("state"):
        return meta["state"]
    check = re.match(r"orccompare rc (-?\d+): (.*)", meta.get("state_check") or "")
    return state_verdict(int(check[1]), check[2], meta.get("frames")) if check else None


def describe_flags(value):
    return ",".join(name for bit, name in FLAGS.items() if value & bit) or "-"


def panel(out, frame, grid, threshold, scale=2):
    """PNG of the saved software and RT64 images of one frame and their difference, with the tiles over the
    threshold boxed. Returns the PNG path, or None if PIL or the images are missing."""
    try:
        from PIL import Image, ImageChops, ImageDraw
    except ImportError:
        return None
    saved = out / "saved"
    ref_path, rt64_path = saved / f"{frame:07d}-ref.ppm", saved / f"{frame:07d}-rt64.ppm"
    if not ref_path.exists() or not rt64_path.exists():
        return None
    ref, rt64 = Image.open(ref_path).convert("RGB"), Image.open(rt64_path).convert("RGB")
    diff = ImageChops.difference(ref, rt64).split()
    heat = ImageChops.lighter(ImageChops.lighter(diff[0], diff[1]), diff[2]).point(lambda v: min(255, v * 4))
    heat = Image.merge("RGB", (heat, heat.point(lambda v: v // 3), Image.new("L", ref.size)))
    width, height = ref.size
    sheet = Image.new("RGB", (width * 3 * scale + 8, height * scale), (40, 40, 40))
    for index, image in enumerate((ref, rt64, heat)):
        sheet.paste(image.resize((width * scale, height * scale), Image.NEAREST), (index * (width * scale + 4), 0))
    if grid:
        columns, rows, tile, scores = grid
        draw = ImageDraw.Draw(sheet)
        for i, score in enumerate(scores):
            if score >= threshold:
                x, y = (i % columns) * tile * scale, (i // columns) * tile * scale
                for panel_x in (0, width * scale + 4, 2 * (width * scale + 4)):
                    draw.rectangle((panel_x + x, y, panel_x + x + tile * scale - 1, y + tile * scale - 1),
                                   outline=(255, 0, 255))
    path = saved / f"{frame:07d}.png"
    sheet.save(path)
    return path


def contact_sheet(paths, target, columns=3, width=438):
    try:
        from PIL import Image
    except ImportError:
        return
    if not paths:
        return
    thumbs = []
    for path in paths:
        image = Image.open(path)
        thumbs.append(image.resize((width, max(1, image.height * width // image.width)), Image.LANCZOS))
    height = max(t.height for t in thumbs)
    rows = (len(thumbs) + columns - 1) // columns
    sheet = Image.new("RGB", (columns * (width + 4), rows * (height + 4)), (20, 20, 20))
    for index, thumb in enumerate(thumbs):
        sheet.paste(thumb, ((index % columns) * (width + 4), (index // columns) * (height + 4)))
    sheet.save(target)


def log_lines(path, needle, limit=None):
    """Lines of a game log (plain or .gz) that contain needle."""
    if not path.exists():
        path = path.with_name(path.name + ".gz")
    if not path.exists():
        return []
    opener = gzip.open if path.suffix == ".gz" else open
    found = []
    with opener(path, "rt", errors="replace") as f:
        for line in f:
            if needle in line:
                found.append(line.rstrip("\n"))
                if limit and len(found) >= limit:
                    break
    return found


def stopped_tasks(path):
    """Software picture tasks that stopped (not at the end of their list).

    The stale memory trap's arm notice (staletrap.c) says "a picture task stopped" once per
    run. It is not a stopped task, so it is not counted."""
    return [line for line in log_lines(path, "picture task ")
            if ": end at" not in line and "first change" not in line and "stale picture memory" not in line]


def report(out, threshold=None, gap=None, panels=12, min_tiles=None):
    out = Path(out)
    meta = json.loads((out / "run.json").read_text()) if (out / "run.json").exists() else {}
    threshold = threshold or meta.get("threshold", 32)
    floor = meta.get("floor", GRID_FLOOR)
    if threshold < floor:
        raise SystemExit(f"threshold {threshold} is under the run's floor {floor}: grids below it were not kept")
    gap = gap if gap is not None else meta.get("gap", 30)
    min_tiles = min_tiles or meta.get("min_tiles", 3)
    rows = read_frames(out / "frames.tsv") if (out / "frames.tsv").exists() else []
    grids = read_grids(out / "grids.bin", {r["frame"] for r in rows if r["max"] >= threshold})
    mark(rows, grids, threshold, min_tiles)
    shown = [r for r in rows if not r["vi_black"]]
    over = [r for r in shown if r["is_over"]]
    found = episodes(rows, gap)
    by_label = {}
    for episode in found:
        by_label.setdefault(label(episode), []).append(episode)
    game_log = out / "game.log"
    limits = log_lines(game_log, "rt64 compare:")
    drops = [line for line in limits if "dropped" in line]
    reuses = [line for line in limits if "reuses the slot" in line]
    stops = log_lines(game_log, ": software stopped at ") if meta.get("play") else stopped_tasks(game_log)
    hard = []
    state = state_of(meta)
    if state == "mismatch":
        hard.append(f"the state check failed: {meta.get('state_check')}")
    for name in ("game", "rt64"):
        rc = meta.get(f"{name}_rc")
        if rc not in (0, None):
            reason = ""
            if name == "game" and rc == -signal.SIGABRT:
                fatal = log_lines(game_log, "; stopped: ")
                if fatal:
                    reason = " (" + fatal[-1].split("; stopped: ", 1)[1] + ")"
            hard.append(f"{name} exited with {rc}{reason}")
    if meta.get("hang"):
        hard.append(f"hang: no progress for {meta['hang']} s, both processes stopped")
    if meta.get("frames") and not rows:
        hard.append("No frames were recorded")
    completion = log_lines(out / "rt64.log", "RT64 complete tasks=")
    feed = meta.get("feed")
    if feed and (rows or meta.get("frames")) and not any(f"feed={feed} " in line for line in completion):
        hard.append(f"No completed {feed} stream")
    failed = len(hard)  # The findings above make the exit status 1.
    missing = sum(r["missing"] and r["task"] > 0 for r in shown)
    startup = sum(r["missing"] and r["task"] == 0 for r in shown)
    black = sum(r["black"] and r["max"] >= threshold for r in shown)
    if missing:
        hard.append(f"{missing} missing frames (RT64 had no target at the shown address)")
    if black:
        hard.append(f"{black} black frames")
    if limits:
        first_limit = limits[0].split("rt64 compare: ")[-1]
        hard.append(f"the play mode would stop here, at the first pipe limit: `{first_limit}`")
    if drops:
        hard.append(f"RT64 dropped {len(drops)} task{'s' if len(drops) > 1 else ''} because a load tile had no GPU surface")
    if reuses:
        hard.append(f"{len(reuses)} extra images took the slot of another (RT64 lost the older image)")
    rt64_error = log_lines(out / "rt64.log", "RT64 preview:")
    hard += rt64_error
    gbi_errors = log_lines(out / "rt64.log", "Conker GBI:")
    if gbi_errors:
        hard.append(f"The Conker GBI rejected {len(gbi_errors)} commands. First error: {gbi_errors[0]}")

    with open(out / "episodes.tsv", "w") as f:
        f.write("label\tfirst\tlast\tframes\tstate_first\tstate_last\tlevel\tfrontend\tworst\tworst_state\tmax\tregion"
                "\tflags\tregions\n")
        for e in found:
            w = e["worst"]
            grid = grids.get(w["frame"])
            parts = []
            if grid:
                columns, rows_, tile, scores = grid
                for tiles, top, (x0, y0, x1, y1) in regions(columns, rows_, scores, threshold)[:3]:
                    parts.append(f"{x0 * tile},{y0 * tile}-{(x1 + 1) * tile - 1},{(y1 + 1) * tile - 1}"
                                 f":{tiles}t:{top}")
            e["regions"] = " ".join(parts) or "-"
            f.write(f"{label(e)}\t{e['first']['frame']}\t{e['last']['frame']}\t{e['frames']}\t{e['first']['state']}"
                    f"\t{e['last']['state']}\t{w['level']}\t{w['frontend']}\t{w['frame']}\t{w['state']}\t{w['max']}"
                    f"\t{w['region']}\t{describe_flags(e['flags'])}\t{e['regions']}\n")

    ranked = sorted(found, key=lambda e: (label(e) not in ("hard", "dropped", "unexplained"),
                                          -e["worst"]["region"], -e["worst"]["max"]))
    images = []
    for e in ranked:
        if len(images) >= panels:
            break
        path = panel(out, e["worst"]["frame"], grids.get(e["worst"]["frame"]), threshold)
        if path:
            images.append((e, path))
    contact_sheet([p for _, p in images], out / "worst.png")

    name = meta.get("name", out.name)
    lines = [f"# RT64 frame comparison: {name} ({meta.get('scale', 1)}x)", ""]
    if meta.get("handoff"):
        lines.append(f"- Handoff: {meta['handoff']}.")
    if meta.get("play"):
        lines.append("- The walker uses the RT64 play rules for software stops.")
    lines.extend(f"- {line}" for line in completion)
    lines += [f"- Reference: `{meta.get('ref', '?')}`, {meta.get('frames', '?')} STATE records.",
              f"- Threshold {threshold} (tile score, 0 to 255), tile {meta.get('tile', 8)} pixels, regions of"
              f" {min_tiles} tiles or one tile at {2 * threshold}, episode gap {gap} shown frames.",
              f"- Game state: {state or 'not checked'}: {meta.get('state_check', 'not checked')}.",
              f"- Shown frames: {len(rows)}; compared {len(shown)}; VI black {len(rows) - len(shown)}; boot frames"
              f" before the first task {startup}.",
              f"- Frames over the threshold: {len(over)} ({100 * len(over) / max(1, len(shown)):.2f}%).",
              f"- Episodes: {len(found)}: " +
              (", ".join(f"{k} {len(v)}" for k, v in sorted(by_label.items())) or "none") + ".",
              f"- Software tasks that stopped: {len(stops)}.", ""]
    lines += ["## Hard findings", ""]
    lines += [f"- {h}" for h in hard] or ["- None."]
    lines += ["", "## Worst episodes", "",
              "| Label | Frames | STATE | Level | Worst frame (STATE) | Max | Region | Flags |"
              " Regions (x0,y0-x1,y1:tiles:max) |",
              "|---|---|---|---:|---|---:|---:|---|---|"]
    for e in ranked[:40]:
        w = e["worst"]
        lines.append(f"| {label(e)} | {e['first']['frame']}-{e['last']['frame']} ({e['frames']}) | "
                     f"{e['first']['state']}-{e['last']['state']} | {w['level']} | {w['frame']} ({w['state']}) | "
                     f"{w['max']} | {w['region']} | {describe_flags(e['flags'])} | {e['regions']} |")
    if images:
        lines += ["", "Panels (software, RT64, difference; tiles over the threshold boxed): " +
                  ", ".join(f"`saved/{p.name}`" for _, p in images) + ". Contact sheet: `worst.png`."]
    if limits:
        lines += ["", "## Pipe limits (first 20)", ""] + [f"- `{d}`" for d in limits[:20]]
    (out / "report.md").write_text("\n".join(lines) + "\n")
    summary = {"name": name, "threshold": threshold, "min_tiles": min_tiles, "shown": len(rows),
               "compared": len(shown),
               "over": len(over), "episodes": {k: len(v) for k, v in by_label.items()}, "hard": hard,
               "stopped_tasks": len(stops), "state": state, "state_check": meta.get("state_check"),
               "failed": bool(failed)}
    (out / "summary.json").write_text(json.dumps(summary, indent=1) + "\n")
    return summary


def sha256(path):
    import hashlib
    with open(path, "rb") as f:
        return hashlib.file_digest(f, "sha256").hexdigest()


def states_of(ref):
    """The STATE count of a reference folder: the 'states' of its pack files, if they agree."""
    found = set()
    for path in ref.glob("*.json"):
        try:
            value = json.loads(path.read_text()).get("states")
        except (ValueError, AttributeError):
            continue
        if value:
            found.add(int(value))
    if len(found) != 1:
        raise SystemExit(f"{ref}: give --frames (pack files say {sorted(found) or 'nothing'})")
    return found.pop()


def run_directories(ref, out):
    ref, out = Path(ref).resolve(), Path(out).resolve()
    if out.is_relative_to(ref):
        raise ValueError(f"--out must be outside the reference directory {ref}")
    return ref, out


def check_inputs(args):
    # Check every requested replay before creating the shared audio files.
    programs = [args.game]
    files = [args.rom]
    if args.handoff != "inproc":
        programs.append(args.rt64)
    if args.handoff in ("inproc", "both"):
        files.append(LIBRARY)
    if args.handoff == "both":
        programs.append(args.software_game)
    for path in programs + files:
        if not path.is_file():
            raise SystemExit(f"missing {path}: see the build commands in this file's header")
    for path in programs:
        if not os.access(path, os.X_OK):
            raise SystemExit(f"{path} is not executable")


def audio_paths(ref, out, frames):
    """Keep the original recording and its CRC. Only the two audio files end at --frames."""
    ref, out = run_directories(ref, out)
    timing, calls = ref / "audio.bin", ref / "calls.bin"
    if frames is None:
        return timing, calls
    recording = (ref / "reference-prefix.orc").read_bytes()
    _, _, records = stale.walk(recording)
    states = [at for at, kind, thread, _ in records if kind == orc.STATE and thread == orc.MAIN_THREAD]
    if not 1 <= frames <= len(states):
        raise ValueError(f"requested {frames} STATE records, recording has {len(states)}")
    last = states[frames - 1]
    crc = zlib.crc32(recording)
    data = timing.read_bytes()
    magic, timing_crc, count, inputs = struct.unpack_from("<4I", data)
    start = 16 + 8 * count
    if magic != audiotiming.MAGIC or timing_crc != crc or len(data) != start + 8 * inputs:
        raise ValueError("invalid A542 timing for this recording")
    # Only the normal boundary equals the word offset. Startup markers have phase bits set.
    for n, (position, work) in enumerate(struct.iter_unpack("<II", data[16:start]), 1):
        if position == last:
            break
    else:
        raise ValueError(f"no audio boundary at STATE count {frames}")
    if n == count:
        return timing, calls
    if not 0 < work <= inputs:
        raise ValueError(f"invalid audio input count at STATE count {frames}")

    events = calls.read_bytes()
    version, call_crc, total = struct.unpack_from("<3I", events)
    if call_crc != crc or len(events) != 12 + 16 * total:
        raise ValueError("invalid audio calls for this recording")
    # Calls carry zero-based frame numbers. Keep their recorded dispatch counts unchanged.
    kept = next((i for i, (_, frame, _, _) in enumerate(struct.iter_unpack("<4I", events[12:]))
                 if frame >= frames), total)
    if not kept:
        raise ValueError(f"no audio calls before STATE count {frames}")
    out.mkdir(parents=True, exist_ok=True)
    audio, calls = out / "prefix-audio.bin", out / "prefix-calls.bin"
    with audio.open("xb") as f:
        f.write(struct.pack("<4I", magic, crc, n, work))
        f.write(data[16:16 + 8 * n])
        f.write(data[start:start + 8 * work])
    with calls.open("xb") as f:
        f.write(struct.pack("<3I", version, crc, kept))
        f.write(events[12:12 + 16 * kept])
    return audio, calls


class Stopped(Exception):
    pass


def stop_signal(number, frame):
    raise Stopped(f"stopped by signal {number}")


def die_with_parent():
    """In the child: SIGTERM when this tool dies, even by SIGKILL (Linux prctl PR_SET_PDEATHSIG)."""
    ctypes.CDLL(None, use_errno=True).prctl(1, signal.SIGTERM, 0, 0, 0)


def stop(processes):
    for process in processes:
        if process.poll() is None:
            process.send_signal(signal.SIGTERM)
    for process in processes:
        try:
            process.wait(30)
        except subprocess.TimeoutExpired:
            process.kill()
            process.wait()


def loaded_library(game, env, seconds=10):
    """The libconker-gpu.so that the process loaded, or None. LD_LIBRARY_PATH can select another one than LIBRARY, and
    libconker-gpu.so can be a link to a file with another name."""
    folders = [Path(folder) for folder in env.get("LD_LIBRARY_PATH", "").split(":") if folder] + [LIBRARY.parent]
    files = {(folder / LIBRARY.name).resolve() for folder in folders}
    end = time.time() + seconds
    while time.time() < end and game.poll() is None:
        try:
            for line in Path(f"/proc/{game.pid}/maps").read_text().splitlines():
                path = line.split(maxsplit=5)[5:]
                if path and (Path(path[0]) in files or Path(path[0]).name == LIBRARY.name):
                    return Path(path[0])
        except OSError:  # the process ended
            break
        time.sleep(0.01)
    return None


def run(args):
    ref, out = run_directories(args.ref, args.out)
    inproc = args.handoff == "inproc"
    software = args.handoff == "software"
    pipe = not (inproc or software)
    renderer_path = LIBRARY if inproc else args.rt64
    if (out / "frames.tsv").exists() or (out / "reads.bin").exists():
        raise SystemExit(f"{out} holds a run already")
    frames = args.frames or states_of(ref)
    out.mkdir(parents=True, exist_ok=True)
    meta = {"name": args.name or out.name, "ref": str(ref), "feed": args.feed, "states": args.save_states,
            "frames": frames, "scale": args.scale, "play": args.play, "threshold": args.threshold,
            "floor": args.floor, "tile": args.tile, "gap": args.gap, "min_tiles": args.min_tiles,
            "game": str(args.game), "game_sha256": sha256(args.game),
            "handoff": args.handoff,
            "started": time.strftime("%Y-%m-%d %H:%M:%S")}
    if pipe:
        meta.update(rt64=str(renderer_path), rt64_sha256=sha256(renderer_path))
    eeprom = out / "game.eep"
    shutil.copyfile(ref / "seed.eep", eeprom)
    # conker-live draws into a hidden window of the desktop's video driver. Its static SDL has no Vulkan in the
    # offscreen driver, so a run needs a desktop session (X11 or Wayland), but it shows nothing.
    render_env = dict(os.environ, CONKER_LIVE_COMPARE=str(out),
                      CONKER_COMPARE_SCALE=args.scale,
                      CONKER_COMPARE_STATES=" ".join(str(n) for pair in args.save_states for n in pair),
                      CONKER_COMPARE_THRESHOLD=str(args.threshold), CONKER_COMPARE_FLOOR=str(args.floor),
                      CONKER_COMPARE_TILE=str(args.tile), CONKER_COMPARE_KEEP=str(args.keep),
                      CONKER_COMPARE_GAP=str(args.gap), CONKER_COMPARE_MIN_TILES=str(args.min_tiles))
    game_env = {k: v for k, v in os.environ.items() if not k.startswith("PORT_")}
    game_env.update(PORT_PICTURE="1", PORT_AUDIO_MIXER="1", PORT_ORACLE_REPLAY=str(ref / "reference-prefix.orc"),
                    PORT_ORACLE_AUDIO_TIMING=str(args.timing), PORT_ORACLE_AUDIO_CALLS=str(args.calls),
                    PORT_ORACLE_FRAMES=str(frames), PORT_ORACLE_EEPROM=str(eeprom),
                    PORT_ORACLE_OUT=str(out / "game.orc"))
    if args.handoff:
        game_env["PORT_READ_LOG"] = str(out / "reads.bin")
    if inproc:
        game_env.update({k: v for k, v in render_env.items() if k.startswith("CONKER_")})
    elif pipe:
        read_end, write_end = os.pipe()
        game_env["PORT_RT64_COMPARE_FD"] = str(write_end) + (":rdp" if args.feed == "rdp" else "")
    if args.play:
        game_env["PORT_RT64_COMPARE_PLAY"] = "1"
    refusals = ref / "heap-refusals.bin"
    if refusals.exists():
        game_env["PORT_ORACLE_HEAP_REFUSALS"] = str(refusals)
    nice = ["nice", "-n", str(args.nice)]
    start = time.time()
    previous = {number: signal.signal(number, stop_signal) for number in (signal.SIGTERM, signal.SIGINT)}
    processes = []
    try:
        with open(out / "rt64.log", "wb") as rt64_log, open(out / "game.log", "wb") as game_log:
            if pipe:
                renderer = subprocess.Popen(nice + [str(renderer_path)], stdin=read_end, stdout=rt64_log, stderr=rt64_log,
                                            env=render_env, cwd=out, preexec_fn=die_with_parent)
                processes.append(renderer)
                os.close(read_end)
            game = subprocess.Popen(nice + [str(args.game), str(args.rom)], stdout=game_log, stderr=game_log,
                                    env=game_env, pass_fds=[write_end] if pipe else [], cwd=ROOT,
                                    preexec_fn=die_with_parent)
            processes.append(game)
            if pipe:
                os.close(write_end)
            else:
                renderer = game
            meta.update(game_pid=game.pid, rt64_pid=renderer.pid)
            if inproc:
                library = loaded_library(game, game_env)
                meta.update(rt64=library and str(library), rt64_sha256=sha256(library) if library else None)
            (out / "run.json").write_text(json.dumps(meta, indent=1) + "\n")
            watched = [out / "frames.tsv", out / "game.log", out / "rt64.log"]
            progress, last = None, time.time()
            while game.poll() is None or renderer.poll() is None:
                time.sleep(5)
                now = tuple(p.stat().st_size if p.exists() else 0 for p in watched)
                if now != progress:
                    progress, last = now, time.time()
                elif time.time() - last > args.hang:
                    meta["hang"] = args.hang
                    break
                if game.poll() is not None and renderer.poll() is None and time.time() - last > 120:
                    # The game ended and the companion drains no more: let it see the end of its input.
                    renderer.send_signal(signal.SIGTERM)
    finally:
        # A hang, an error or a signal to this tool: stop both processes, so that none stays behind.
        stop(processes)
        for number, handler in previous.items():
            signal.signal(number, handler)
    meta.update(game_rc=game.returncode, rt64_rc=renderer.returncode, seconds=round(time.time() - start))
    orc = out / "game.orc"
    if orc.exists() and not args.no_state_check:
        command = [sys.executable, "-B", str(ROOT / "port/tools/orccompare.py"), str(ref / "reference-prefix.orc"),
                   str(orc)]
        if refusals.exists():
            command += ["--heap-refusals", str(refusals)]
        result = subprocess.run(command, capture_output=True, text=True)
        (out / "orccompare.txt").write_text(result.stdout + result.stderr + f"orccompare rc={result.returncode}\n")
        first = (result.stdout.strip().splitlines() or ["?"])[0]
        meta["state_check"] = f"orccompare rc {result.returncode}: {first}"
        meta["state"] = state_verdict(result.returncode, first, frames)
    orc.unlink(missing_ok=True)
    eeprom.unlink(missing_ok=True)
    game_log = out / "game.log"
    if inproc:
        with game_log.open("rb") as src, (out / "rt64.log").open("wb") as dst:
            for line in src:
                if not line.startswith(b"conker: "):
                    dst.write(line)
    with open(game_log, "rb") as src, gzip.open(out / "game.log.gz", "wb") as dst:
        shutil.copyfileobj(src, dst)
    meta["oracle"] = [line for line in log_lines(game_log, "oracle:")][-3:]
    game_log.unlink()
    (out / "run.json").write_text(json.dumps(meta, indent=1) + "\n")
    if software:
        return {"failed": bool(game.returncode or meta.get("hang") or meta.get("state") == "mismatch"),
                "state": meta.get("state"), "state_check": meta.get("state_check")}
    return report(out, panels=args.panels)


READ = struct.Struct("<16s4IQ")


def compare_reads(first, second):
    """Compare the ordered observations without loading a whole campaign into memory."""
    counts = Counter()
    with open(first, "rb") as a, open(second, "rb") as b:
        while True:
            left, right = a.read(READ.size), b.read(READ.size)
            if not left and not right:
                break
            if left != right or len(left) != READ.size:
                def describe(record):
                    if len(record) != READ.size:
                        return "end or short record"
                    site, state, task, arg, size, digest = READ.unpack(record)
                    return f"{site.rstrip(bytes(1)).decode()} STATE {state} task {task} {arg} {size} {digest:x}"
                raise ValueError(f"read mismatch at {sum(counts.values())}: {describe(left)} vs {describe(right)}")
            counts[left[:16].rstrip(bytes(1)).decode()] += 1
    for site in ("field", "audio", "task", "done"):
        if not counts[site]:
            raise ValueError(f"missing {site} observations")
    return dict(counts)


def compare_handoffs(folder):
    control = folder / "pipe"
    counts = compare_reads(folder / "reads.bin", control / "reads.bin")
    with (folder / "tasks.tsv").open() as a, (control / "tasks.tsv").open() as b:
        number = 0
        for number, (left, right) in enumerate(zip_longest(a, b), 1):
            if left != right or not left.startswith(f"{number}\t"):
                raise ValueError(f"task inputs differ at task {number}")
        if number != counts["task"]:
            raise ValueError("task count differs from software")
    different = 0
    for i, (left, right) in enumerate(zip_longest(read_frames(folder / "frames.tsv"),
                                                   read_frames(control / "frames.tsv"))):
        keys = ("frame", "field", "fields", "task", "state", "address", "vi_black", "level", "frontend",
                "flags", "ref_hash")
        if not left or not right or any(left[k] != right[k] for k in keys):
            raise ValueError(f"frame pairing or software changed at frame {i}")
        different += left["rt64_hash"] != right["rt64_hash"]
    return f"Matched task inputs and ordered observations {counts}. GPU hashes differ on {different} frames."


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    sub = parser.add_subparsers(dest="command", required=True)
    one = sub.add_parser("run", help="replay one segment with the comparison")
    one.add_argument("--ref", required=True, help="reference folder of the segment")
    one.add_argument("--out", required=True, help="new output folder (captures: keep it out of git)")
    one.add_argument("--name", help="segment name for the report (default: the output folder's name)")
    source = one.add_mutually_exclusive_group()
    source.add_argument("--handoff", choices=("inproc", "pipe", "both"),
                        help="64-bit GBI with the play walker (default: both paths)")
    source.add_argument("--feed", choices=("gbi", "rdp", "both"),
                        help="original pipe comparison, with both feeds or just one")
    one.add_argument("--scale", choices=("1", "2", "both"), default="1",
                     help="RT64 resolution multiplier (default 1). With both, repeat at 2x in OUT/2x")
    one.add_argument("--play", action="store_true", help="use the RT64 play walker through software stops")
    one.add_argument("--frames", type=int, help="STATE records to replay (default: 'states' of the pack files)")
    one.add_argument("--save-states", type=int, nargs=2, action="append", default=[], metavar=("FIRST", "LAST"),
                     help="save every shown pair in this inclusive STATE range, even below threshold (repeatable)")
    one.add_argument("--threshold", type=int, default=32, help="tile score that puts a frame over (default 32)")
    one.add_argument("--floor", type=int, default=GRID_FLOOR, help="smallest tile score whose grid is kept (default 12)")
    one.add_argument("--tile", type=int, default=8, help="tile size in pixels (default 8)")
    one.add_argument("--min-tiles", type=int, default=3, help="smallest region that puts a frame over (default 3)")
    one.add_argument("--gap", type=int, default=30, help="shown frames that end an episode (default 30)")
    one.add_argument("--keep", type=int, default=40, help="episodes whose worst images are kept (default 40)")
    one.add_argument("--panels", type=int, default=12, help="PNG panels in the report (default 12)")
    one.add_argument("--hang", type=int, default=600, help="seconds without progress that make a hang")
    one.add_argument("--nice", type=int, default=10)
    one.add_argument("--no-state-check", action="store_true", help="skip orccompare.py")
    one.add_argument("--game", type=Path)
    one.add_argument("--software-game", type=Path, default=SOFTWARE,
                     help="software reference with read probes for --handoff both")
    one.add_argument("--rt64", type=Path, default=RT64)
    one.add_argument("--rom", type=Path, default=ROOT / "baserom.us.z64")
    reads = sub.add_parser("reads", help="compare ordered observations with a software replay")
    reads.add_argument("first")
    reads.add_argument("second")
    again = sub.add_parser("report", help="report an output folder again")
    again.add_argument("out")
    again.add_argument("--threshold", type=int)
    again.add_argument("--gap", type=int)
    again.add_argument("--min-tiles", type=int)
    again.add_argument("--panels", type=int, default=12)
    args = parser.parse_args(argv)
    if args.command == "reads":
        try:
            print(json.dumps(compare_reads(args.first, args.second)))
            return 0
        except (OSError, ValueError) as error:
            raise SystemExit(str(error))
    if args.command == "run":
        if not args.feed and not args.game:
            args.handoff = args.handoff or "both"
        if args.handoff:
            args.play, args.feed = True, "gbi"
            args.game = args.game or PLAY
        else:
            args.feed = args.feed or "both"
            args.game = args.game or GAME
        if any(not 0 <= first <= last <= 0xffffffff for first, last in args.save_states):
            parser.error("--save-states needs two unsigned 32-bit counts with FIRST <= LAST")
        try:
            out = Path(args.out)
            # The game runs in ROOT and the pipe renderer runs in the output directory.
            args.game = args.game.resolve()
            args.software_game = args.software_game.resolve()
            args.rt64 = args.rt64.resolve()
            args.rom = args.rom.resolve()
            check_inputs(args)
            args.timing, args.calls = audio_paths(args.ref, out, args.frames)
            feeds = ("gbi", "rdp") if args.feed == "both" else (args.feed,)
            scales = ("1", "2") if args.scale == "both" else (args.scale,)
            summary = None
            for scale in scales:
                folder = out if scale == scales[0] else out / "2x"
                paths = (("gbi", "inproc"), ("gbi", "pipe")) if args.handoff == "both" else [
                    (feed, args.handoff) for feed in feeds]
                for index, (feed, handoff) in enumerate(paths):
                    dest = folder if not index else folder / (handoff or feed)
                    result = run(argparse.Namespace(**(vars(args) | dict(out=dest, scale=scale, feed=feed,
                                                                        handoff=handoff))))
                    if summary is None:
                        summary = result
                    else:
                        with (out / "report.md").open("a") as f:
                            f.write("\n" + (dest / "report.md").read_text())
                        key = (handoff or feed) + ("" if scale == scales[0] else "_2x")
                        summary[key] = result
                        summary["failed"] |= result["failed"]
                if args.handoff == "both":
                    baseline = out / "software"
                    if scale == scales[0]:
                        summary["software"] = run(argparse.Namespace(**(vars(args) | dict(
                            out=baseline, scale="1", feed=None, handoff="software", play=False, game=args.software_game))))
                    try:
                        if summary["software"]["failed"]:
                            raise ValueError(f"software replay failed: {summary['software']}")
                        evidence = compare_handoffs(folder)
                        compare_reads(folder / "reads.bin", baseline / "reads.bin")
                        evidence += f" Software observations match. {summary['software']['state_check']}"
                    except (ValueError, OSError) as error:
                        summary["failed"] = True
                        evidence = f"Handoff comparison failed: {error}"
                    with (out / "report.md").open("a") as f:
                        f.write("\n" + evidence + "\n")
        except (OSError, ValueError, orc.FormatError, struct.error) as error:
            raise SystemExit(f"rt64compare: {error}")
        except Stopped as stopped:
            raise SystemExit(f"rt64compare: {stopped}; both processes stopped, the output folder is incomplete")
    else:
        summary = report(args.out, args.threshold, args.gap, args.panels, args.min_tiles)
    print(json.dumps(summary))
    return 1 if summary["failed"] else 0


if __name__ == "__main__":
    sys.exit(main())
