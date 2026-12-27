"""Verify original US story observations against an archived controller movie."""
import argparse
from dataclasses import dataclass
import hashlib
import json
from pathlib import Path
import struct

import oracle
import orc
import play_movie
import route
import story_original


CATALOG = Path(__file__).resolve().parent / "story/movies/catalog.json"


@dataclass(frozen=True)
class Snapshot:
    callback: int
    level: int
    task: int
    frontend: int
    multiplayer: int
    slots: tuple
    times: tuple
    camera: int | None
    player: int


def snapshots(decoded):
    header, types, records = decoded
    entries, crc = oracle.read_state(story_original.HERE / "state.us.tsv")
    if crc != header["state_crc"] or types != [orc.TYPES[e["type"]] for e in entries]:
        raise ValueError("original uses another state list")
    columns = {e["name"]: i for i, e in enumerate(entries)}
    names = ("level", "gCurrentTaskId", "gFrontEndState", "gIsMultiplayer",
             "gCutsceneStates[0]", "gCutsceneStates[1]", "gCutsceneTimes[0]", "gCutsceneTimes[1]",
             "camera.Mode", "player.character_type")
    indices = [columns[name] for name in names]
    result = []
    for kind, thread, p in records:
        if (kind, thread) != (orc.STATE, orc.MAIN_THREAD):
            continue
        if p[0] != len(result) or (result and p[1] < result[-1].callback):
            raise ValueError(f"missing or out-of-order STATE {len(result)}")
        values = [None if p[3 + len(types) + i // 32] & (1 << (i % 32)) else orc.decode_value(types[i], p[3 + i])
                  for i in indices]
        if None in values[:8] or values[-1] is None:
            raise ValueError(f"missing scene context in STATE {p[0]}")
        level, task, frontend, multiplayer, slot0, slot1, time0, time1, camera, player = values
        result.append(Snapshot(p[1], level, task, frontend, multiplayer, (slot0, slot1), (time0, time1),
                               camera, player))
    return result


def event_sample(stamp, runtime, state):
    return dict(at=stamp, level=runtime, task=state.task, frontend=state.frontend, multiplayer=state.multiplayer)


def end_sample(stamp, runtime, state):
    return dict(event_sample(stamp, runtime, state), state_level=state.level,
                slots=[list(pair) for pair in zip(state.slots, state.times)], camera=state.camera, player=state.player)


def scene_context(file, state):
    if file == [33, 1] and state.frontend:
        return "boot"
    if state.multiplayer:
        return "multiplayer"
    return "menu" if state.frontend else "story"


def collect_intervals(events, states):
    """Pair successful file loads and broadcasts in original call order, independently per slot."""
    intervals = []
    active = {}
    event_index = 0
    for logic, state in enumerate(states):
        while event_index < len(events) and events[event_index][2] == logic:
            event, field, _, callback, level, file_map, seq, slot, reason = events[event_index]
            event_index += 1
            if slot not in (0, 1) or not 0 <= callback <= state.callback:
                raise ValueError(f"invalid slot or callback at field {field}")
            stamp = [field, logic, callback]
            if event == "load":
                if reason or file_map != level:
                    raise ValueError(f"invalid load at field {field}")
                runtime = state.level if file_map == 37 else level
                if slot in active:
                    active[slot].update(end_kind="replaced", end=end_sample(stamp, runtime, state))
                file = [file_map, seq]
                interval = dict(file=file, slot=slot, context=scene_context(file, state),
                                start=event_sample(stamp, runtime, state), end_kind="open", end=None)
                intervals.append(interval)
                active[slot] = interval
            else:
                interval = active.pop(slot, None)
                if interval is None or interval["file"][1] != seq or file_map:
                    raise ValueError(f"unmatched finish in slot {slot} at field {field}")
                if reason not in (15, 16):
                    raise ValueError(f"unknown finish reason {reason} in slot {slot} at field {field}")
                interval.update(end_kind="natural" if reason == 16 else "skip", end=end_sample(stamp, level, state))
        for slot, status in enumerate(state.slots):
            if status == 1 and slot not in active:
                raise ValueError(f"missing load for playing slot {slot} at STATE {logic}")
            if status != 1 and slot in active:
                # A map reset can clear the slot without calling the finish broadcast.
                # STATE gives the first observed inactive update, with no measured VI.
                stamp = [None, logic, state.callback]
                active.pop(slot).update(end_kind="cleared", end=end_sample(stamp, state.level, state))
    if event_index != len(events):
        raise ValueError(f"missing STATE {events[event_index][2]} for story event")
    return intervals


def raw_stream_sha256(records):
    """Reconstruct the drained stream's digest from the verified ORC records."""
    site_codes = [site[3] for site in orc.sites(records)]
    digest = hashlib.sha256()
    for kind, thread, payload in records:
        if kind in orc.HOST_KINDS:
            continue
        if kind in (orc.COUNT, orc.TIME):
            payload = [site_codes[payload[0]], *payload[1:]]
        word = kind | (len(payload) << 8) | (thread << 24)
        digest.update(struct.pack(f"<{len(payload) + 1}I", word, *payload))
    return digest.hexdigest()


def file_sha256(path):
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def verify_observed(recordings, image, evidence, archived_ids=()):
    identities = []
    for path in recordings:
        container = (path / "launch-id").read_text().strip()
        launch = path / "launch.json"
        if not route.SHA256.fullmatch(container):
            raise ValueError(f"{path}: invalid container launch identity")
        if launch.is_file():
            expected = dict(version=1, container_id=container, image_id=image, **evidence)
            if route.read_json(launch) != expected:
                raise ValueError(f"{path}: launch identity or evidence differs")
        elif container not in archived_ids:
            raise ValueError(f"{path}: launch identity is absent from the archived evidence")
        if container in identities:
            raise ValueError(f"{path}: same container supplied twice")
        identities.append(container)
    return identities


def verify_run(path, expected, end_reason, evidence):
    run = route.read_json(path / "run.json")
    for name, value in dict(expected, movie_end_reason=end_reason, stream_sha256=evidence["stream_sha256"]).items():
        if run.get(name) != value:
            raise ValueError(f"{path}: unexpected {name} in the run record")
    raw = path / "stream.bin"
    if run.get("bytes") != raw.stat().st_size or file_sha256(raw) != evidence["stream_sha256"]:
        raise ValueError(f"{path}: raw game stream differs from the ordinary ORC")
    eeprom = path / "final.eep"
    if eeprom.stat().st_size != 2048 or file_sha256(eeprom) != evidence["final_eeprom_sha256"]:
        raise ValueError(f"{path}: final EEPROM differs from the ordinary movie")


def measure(ordinary, recordings, image, archived_ids=(), parent=None):
    for name in ("stream.bin", "run.json", "final.eep"):
        files = [(directory / name).stat() for directory in (ordinary, *recordings)]
        if len({(st.st_dev, st.st_ino) for st in files}) != 3:
            raise ValueError(f"supply three separate {name} files")
    first, second = (p / "story.tsv" for p in recordings)
    if first.samefile(second) or (ordinary / "story.tsv").exists():
        raise ValueError("supply two separate observation traces and an ordinary control")
    if parent is not None:
        parent_receipt = play_movie.check_receipt(parent)[0]
    receipt, decoded = play_movie.check_receipt(ordinary)
    recipe = route.recording_recipe(ordinary / "controller-movie.json")
    start = recipe["start"]
    if start["kind"] == "movie-session":
        if parent is None or (parent_receipt["movie_sha256"], parent_receipt["final_eeprom_sha256"]) != (
                start["parent_movie_sha256"], start["seed_sha256"]):
            raise ValueError("supply the verified parent movie and its final EEPROM")
    elif parent is not None:
        raise ValueError("a blank seed has no parent movie")
    data = (ordinary / "reference.orc").read_bytes()
    manifest = route.recording_manifest(recipe, data, decoded=decoded)
    route.compare_manifest(manifest, ordinary / "reference.manifest.json")
    event_digest = file_sha256(first)
    if event_digest != file_sha256(second):
        raise ValueError("the two observed event streams differ")
    evidence = dict(stream_sha256=raw_stream_sha256(decoded[2]),
                    final_eeprom_sha256=receipt["final_eeprom_sha256"], events_sha256=event_digest)
    identities = verify_observed(recordings, image, evidence, archived_ids)
    end = receipt["end"]
    header = decoded[0]
    normal = dict(status=0, recipe_sha256=manifest["recipe_sha256"], frames_run=end["rendered_callback"],
                  movie_polls=end["poll_count"], emumode=header["emu_mode"])
    for key in ("mode", "drops", "rom_crc", "code_crc", "state_table_crc", "save_type", "count_per_op",
                "rdram_bytes", "randomize_interrupt", "heap_alloc_failures", "sound_alloc_failures"):
        normal[key] = header[key]
    verify_run(ordinary, normal, end["reason"], evidence)
    for path in recordings:
        # Replay already knows the endpoint chosen by the original player.
        verify_run(path, normal, "limit", evidence)
    fields, events = story_original.read_trace(first)
    states = snapshots(decoded)
    if not events:
        raise ValueError("no scene events in the observed movie")
    intervals = collect_intervals(events, states)
    last = states[-1]
    return identities, dict(movie_sha256=receipt["movie_sha256"], recipe_sha256=manifest["recipe_sha256"],
                            orc_sha256=receipt["orc_sha256"], seed_sha256=start["seed_sha256"],
                            parent_movie_sha256=start.get("parent_movie_sha256"), **evidence,
                            fields=fields, end=end, last_state=end_sample([fields, len(states) - 1, last.callback],
                                                                          last.level, last),
                            intervals=intervals)


def verify(case, movie, recordings, observer, parent=None):
    _, actual = measure(movie, recordings, observer["image_id"], case["archived_launch_ids"], parent)
    expected = {key: value for key, value in case.items() if key not in ("id", "archived_launch_ids")}
    if expected.keys() != actual.keys():
        raise ValueError("movie story catalog fields differ")
    story_original.compare_case(expected, actual)
    return actual


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("id", help="story movie case ID")
    parser.add_argument("movie", type=Path, help="ordinary archived movie directory")
    parser.add_argument("first", type=Path, help="first observed launch directory")
    parser.add_argument("second", type=Path, help="second observed launch directory")
    parser.add_argument("--parent", type=Path, help="ordinary parent movie for a saved session")
    parser.add_argument("--measure", action="store_true", help="print a candidate case from two fresh observations")
    args = parser.parse_args()
    try:
        if not route.ID.fullmatch(args.id):
            raise ValueError("invalid story movie case ID")
        catalog = route.read_json(CATALOG)
        if catalog["version"] != 1:
            raise ValueError("unsupported movie story catalog version")
        if args.measure:
            identities, result = measure(args.movie, (args.first, args.second), catalog["observer"]["image_id"],
                                         parent=args.parent)
            print(json.dumps(dict(id=args.id, archived_launch_ids=identities, **result), indent=2))
            return
        matches = [case for case in catalog["cases"] if case["id"] == args.id]
        if len(matches) != 1:
            raise ValueError(f"expected one measured story movie for {args.id}")
        result = verify(matches[0], args.movie, (args.first, args.second), catalog["observer"], args.parent)
        story = [i for i in result["intervals"] if i["context"] == "story"]
        print(f"{args.id}: {sum(i['end_kind'] == 'natural' for i in story)} natural story finishes, "
              f"{len(story)} story intervals, {result['fields']} VI fields, "
              "two observed launches and ordinary movie verified")
    except (OSError, ValueError, KeyError, IndexError, orc.FormatError) as error:
        parser.exit(1, f"story movie: {error}\n")


if __name__ == "__main__":
    main()
