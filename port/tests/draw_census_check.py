"""Compare the actual play packets and match each row to its final command."""
import os
import struct
import subprocess
import sys


def run(binary, enabled, *args):
    env = {k: v for k, v in os.environ.items() if not k.startswith("PORT_")}
    # The program looks at the color of the software picture, which play leaves out (need_only.h).
    env.update(CONKER_DRAW_CENSUS=str(enabled), CONKER_FULL_PICTURE="1")
    drop = args == ("drop",)
    if drop:
        env["PORT_ORACLE_REPLAY"] = "fixture"
    result = subprocess.run([binary, *args], env=env, capture_output=True)
    log = result.stderr.decode()
    assert result.returncode == (2 if args and not drop else 0), log
    rows = [dict(part.split("=") for part in line.split()[2:])
            for line in log.splitlines() if line.startswith("conker: draw ")]
    if args and not drop:
        reason = "microcode" if args[0] == "switch" else "texture rectangle"
        assert reason + " continuation" in log, log
    return result.stdout, rows


def packets(data):
    offset = 0
    result = {}
    while offset < len(data):
        magic, task, words, payload, _, _ = struct.unpack_from("<6I", data, offset)
        assert magic == 0x31494247 and task == len(result) + 1
        offset += 24
        result[task] = struct.unpack_from(f"<{words}I", data, offset)
        offset += words * 4 + payload
    assert offset == len(data)
    return result


binary = sys.argv[1]
control, silent = run(binary, 0)
data, rows = run(binary, 1)
assert not silent and data == control
flat = packets(data)
assert len(flat) == 4
expected = [(3, "depth"), (4, "depth"),
            (8, "world"), (9, "world"), (11, "screen-clip"), (12, "color-fill"), (13, "unknown"),
            (18, "world"), (19, "world"), (21, "screen-clip"), (22, "color-fill"), (23, "unknown")]
for task in (1, 2):
    group = [r for r in rows if int(r["task"]) == task]
    for row in group:
        assert row["slot"] == row["buffer"] == str(task - 1)
    assert [(r["kind"], r["view"]) for r in group[-2:]] == [("scissor", "2"), ("scissor", "0")]
    del group[-2:]
    overlay = group.pop()
    assert overlay["kind"] == "texture" and overlay["role"] == "unknown", overlay
    assert [(int(r["flat"]), r["role"]) for r in group] == expected, group
    assert all(row["view"] == "-1" for row in group[:2])
    group = group[2:]
    matrices = [(r["why"], r["view"]) for r in group if r["kind"] == "projection"]
    assert matrices == [("gViews.projectionMtx", "0"), ("gViewMtxBuffers", "0"),
                        ("gViews.projectionMtx", "1"), ("gViewMtxBuffers", "1")], matrices
    for i, row in enumerate(group):
        assert row["view"] == ("0" if i < 5 else "1")
        assert row["ucode"] == ("0" if i < 5 else "5")
        if row["kind"] != "projection":
            assert row["calls"].endswith("/80003000") and row["calls"].count("/") == 2
    assert group[2]["pc"] == group[7]["pc"] == "80004000" and group[2]["calls"] != group[7]["calls"]
    assert group[0]["operand"] == group[5]["operand"] == "03000000"
    assert group[0]["matrix"] != group[5]["matrix"]
assert len(rows) == 32
assert [rows[-2][key] for key in ("task", "slot", "flat", "role", "view", "ucode", "calls")] == [
    "3", "0", "0", "unknown", "-1", "0", "root"]
assert rows[-1]["role"] == "unknown" and rows[-1]["why"] == "task-buffer-conflict"
for row in rows:
    words = flat[int(row["task"])]
    start = 2 * int(row["flat"])
    length = 6 if row["kind"] == "texture" else 2
    assert row["bytes"] == "".join(f"{x:08x}" for x in words[start:start + length])
    assert row["why"]
for case in ("short", "wrong", "switch"):
    prefix, complete = run(binary, 1, case)
    assert (prefix, complete) == (data[:len(prefix)], rows[:-2])
    assert len(packets(prefix)) == 2
dropped, complete = run(binary, 1, "drop")
assert complete == rows[:-2] and packets(dropped)[3] == (0xe9000000, 0, 0xdf000000, 0)
