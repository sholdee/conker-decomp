"""Measure original cutscene intervals and verify them against two observed normal runs and an ordinary ORC."""

import argparse
import hashlib
import json
from itertools import groupby, zip_longest
from pathlib import Path

import oracle
import orc
import route


HERE = Path(__file__).resolve().parent
HEADER = "event next_field state callback level file_map sequence slot reason".split()


def read_trace(path):
    rows = [line.split("\t") for line in path.read_text().splitlines()]
    if not rows or rows[0] != HEADER or len(rows[-1]) != 2 or rows[-1][0] != "end":
        raise ValueError(f"{path}: incomplete cutscene trace")
    fields = int(rows[-1][1])
    events = []
    previous = (0, 0, 0)
    for row in rows[1:-1]:
        if len(row) != len(HEADER) or row[0] not in ("load", "finish"):
            raise ValueError(f"{path}: invalid observation {row}")
        event = (row[0], *map(int, row[1:]))
        stamp = event[1:4]
        if not 0 < stamp[0] <= fields or any(a > b for a, b in zip(previous, stamp)):
            raise ValueError(f"{path}: events out of order at {stamp}")
        previous = stamp
        events.append(event)
    return fields, events


def collect_intervals(events, states, entry):
    """Pair successful file loads with the finish broadcast for the same slot after the menu trigger."""
    intervals = []
    active = {}
    for logic, updates in groupby(events, key=lambda row: row[2]):
        if logic < entry:
            continue
        if logic >= len(states):
            raise ValueError(f"missing STATE {logic}")
        state = states[logic]
        touched = set()
        for event, field, _, callback, level, file_map, seq, slot, reason in updates:
            if slot not in (0, 1):
                raise ValueError(f"invalid slot or STATE at field {field}")
            if state[0] < callback:
                raise ValueError(f"STATE {logic} precedes event at callback {callback}")
            touched.add(slot)
            stamp = [field, logic, callback]
            if event == "load":
                if slot in active:
                    raise ValueError(f"slot {slot} already playing at field {field}")
                if reason or level != file_map:
                    raise ValueError(f"file map or runtime level differs at field {field}")
                runtime_level = state[1] if file_map == 37 else file_map
                interval = dict(file=[file_map, seq], level=runtime_level, task=state[2], slot=slot,
                                start=stamp, finish=None)
                intervals.append(interval)
                active[slot] = interval
            else:
                interval = active.pop(slot, None)
                if interval is None or interval["file"][1] != seq or file_map != 0:
                    raise ValueError(f"unmatched finish in slot {slot} at field {field}")
                if reason == 15:
                    raise ValueError(f"skipped file {interval['file'][0]}/{seq} in slot {slot} at field {field}")
                if reason != 16:
                    raise ValueError(f"unexpected finish reason {reason} at field {field}")
                interval["finish"] = stamp
                if level != interval["level"]:
                    interval["finish_level"] = level
                # The first synchronized STATE following this call may already see the next scene.
                interval["after"] = [state[1], state[2], state[3 + slot * 2], state[4 + slot * 2]]
        # A zero-track file can load and finish before this STATE. A chained
        # successor can also start in this update. The STATE sees the last event.
        for slot in touched:
            slot_state = state[3 + slot * 2]
            if slot in active:
                if slot_state != 1 or active[slot]["level"] != state[1]:
                    raise ValueError(f"missing active STATE at level {active[slot]['level']} in slot {slot} at STATE {logic}")
            elif slot_state not in (0, 2):
                raise ValueError(f"missing load for playing slot {slot} at STATE {logic}")
    return intervals


def measure(recipe, recording):
    data = recording.read_bytes()
    decoded = orc.decode(data)
    manifest = route.recording_manifest(recipe, data, decoded=decoded)
    route.compare_manifest(manifest, recording.with_suffix(".manifest.json"))
    header, types, records = decoded
    names, crc = oracle.read_state(HERE / "state.us.tsv")
    if crc != header["state_crc"] or types != [orc.TYPES[e["type"]] for e in names]:
        raise ValueError("original uses another state list")
    indices = {e["name"]: i for i, e in enumerate(names)}
    wanted = ["level", "gCurrentTaskId", "gCutsceneStates[0]", "gCutsceneTimes[0]",
              "gCutsceneStates[1]", "gCutsceneTimes[1]"]
    states = []
    cameras = []
    pads = []
    for kind, thread, p in records:
        if kind == orc.STATE and thread == orc.MAIN_THREAD:
            if p[0] != len(states):
                raise ValueError(f"missing STATE {len(states)}")
            states.append((p[1], *(p[3 + indices[col]] for col in wanted)))
            cameras.append([p[3 + indices[col]] for col in ("camera.Mode", "player.character_type", "gFrontEndState")])
        elif kind == orc.PADS:
            pads.append(p)
    path = recording.parent / "runs" / recording.stem / "story.tsv"
    fields, events = read_trace(path)
    # The first entry sample still shows the chapter menu, before the game loads this row.
    entry = recipe["entry"]["samples"][0]["logic_frame"]
    intervals = collect_intervals(events, states, entry)
    if not intervals:
        raise ValueError("no cutscene after the menu trigger")
    poll = recipe["entry"]["poll"]["ordinal_zero_based"]
    select = [0x80000000, 0, 0, 0, 0x08080800]
    neutral = [0, 0, 0, 0, 0x08080800]
    if pads[poll] != select:
        raise ValueError("missing physical A poll at the chapter selection")
    released = poll + 1
    while released < len(pads) and pads[released] == select:
        released += 1
    later_inputs = sum(p != neutral for p in pads[released:])
    handoff = None
    last = intervals[-1]
    if last["finish"] and last["after"][2] == 0:
        logic = last["finish"][1]
        handoff = {"before": cameras[logic - 1] if logic else None, "after": cameras[logic]}
    return dict(id=recipe["id"], recipe_sha256=manifest["recipe_sha256"], orc_sha256=manifest["orc_sha256"],
                events_sha256=hashlib.sha256(path.read_bytes()).hexdigest(), fields=fields,
                selection_polls=[poll, released - 1], later_non_neutral_polls=later_inputs,
                last_state=[len(states) - 1, *states[-1]], final_handoff=handoff, intervals=intervals)


def compare_case(expected, actual):
    for i, (wanted, got) in enumerate(zip_longest(expected["intervals"], actual["intervals"]), start=1):
        if wanted != got:
            raise ValueError(f"natural finishes or handoffs differ at interval {i}: expected {wanted}, got {got}")
    for key, wanted in expected.items():
        if actual.get(key) != wanted:
            raise ValueError(f"cutscene {key}: expected {wanted}, got {actual.get(key)}")


def verify_launches(recordings, control, digest, images):
    if images["ordinary"] == images["observed"]:
        raise ValueError("story observer and ordinary control require different images")
    containers = set()
    for recording in (*recordings, control):
        image = images["ordinary" if recording == control else "observed"]
        run = recording.parent / "runs" / recording.stem
        try:
            receipt = route.read_json(run / "launch.json")
            container = (run / "container.id").read_text().strip()
        except FileNotFoundError as error:
            raise ValueError(f"{run}: missing launch receipt; --compare-files-with compares archived content") from error
        expected = {"version": 1, "container_id": container, "image_id": image, "orc_sha256": digest}
        if not route.SHA256.fullmatch(container) or receipt != expected:
            raise ValueError(f"{run}: launch identity differs from the expected image, container ID or ORC")
        if container in containers:
            raise ValueError(f"{run}: same container supplied twice")
        containers.add(container)


def find_case(route_id):
    matches = []
    for path in sorted((HERE / "story").glob("*.json")):
        catalog = route.read_json(path)
        if catalog["version"] != 1:
            raise ValueError(f"{path}: unsupported story measurement version")
        matches.extend((case, catalog["images"]) for case in catalog["cases"] if case["id"] == route_id)
    if len(matches) != 1:
        raise ValueError(f"expected one measured story case for {route_id}")
    return matches[0]


def verify(recipe, recordings, control, *, compare_files_only=False):
    case, images = find_case(recipe["id"])
    if len({(p.stat().st_dev, p.stat().st_ino) for p in (*recordings, control)}) != 3:
        raise ValueError("supply three separate recording files")
    first_trace, second_trace = (p.parent / "runs" / p.stem / "story.tsv" for p in recordings)
    if first_trace.samefile(second_trace):
        raise ValueError("supply two separate event trace files")
    if not compare_files_only:
        verify_launches(recordings, control, case["orc_sha256"], images)
    for recording in recordings:
        compare_case(case, measure(recipe, recording))
    control_run = control.parent / "runs" / control.stem
    info = route.read_json(control_run / "run.json")
    if (info.get("status"), info.get("frames_run"), info.get("recipe_sha256")) != (
            0, recipe["frames"], case["recipe_sha256"]):
        raise ValueError("control run does not match the recipe")
    if (control_run / "story.tsv").exists():
        raise ValueError("ordinary control used the cutscene observer")
    manifest = route.verify_manifest(recipe, control, control.with_suffix(".manifest.json"))
    if manifest["orc_sha256"] != case["orc_sha256"]:
        raise ValueError("observed recordings differ from the ordinary original")
    return case


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("recipe", type=Path)
    parser.add_argument("recording", type=Path, nargs="+")
    group = parser.add_mutually_exclusive_group(required=True)
    group.add_argument("--control", type=Path, help="ordinary original ORC recorded without the cutscene observer")
    group.add_argument("--compare-files-with", type=Path, metavar="CONTROL", help="compare archived content only")
    group.add_argument("--measure", action="store_true", help="print one proposed measurement for review")
    args = parser.parse_args()
    try:
        recipe = route.load_recipe(args.recipe)
        if args.measure and len(args.recording) == 1:
            print(json.dumps(measure(recipe, args.recording[0]), indent=2))
        elif len(args.recording) == 2 and (args.control or args.compare_files_with):
            case = verify(recipe, args.recording, args.control or args.compare_files_with,
                          compare_files_only=bool(args.compare_files_with))
            evidence = ("archived ORC and event content agrees" if args.compare_files_with else
                        "two observed launches and one ordinary launch verified")
            print(f"{case['id']}: {sum(i['finish'] is not None for i in case['intervals'])} natural finishes, "
                  f"{case['fields']} VI fields, {evidence}")
        else:
            parser.error("measure takes one observed ORC, verification takes two")
    except (OSError, ValueError, KeyError, IndexError) as error:
        parser.exit(1, f"{error}\n")


if __name__ == "__main__":
    main()
