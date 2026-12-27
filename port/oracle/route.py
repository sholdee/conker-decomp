"""US route recipes and the manifests of their normal-boot recordings."""
import argparse
import hashlib
import json
from pathlib import Path
import re
import struct
import sys
import zlib

import orc

# orarun imports the container's /dyntrace copy. On the host use the same scheduler from this tree.
sys.path.insert(0, str(Path(__file__).resolve().parent / "../../tools/dyntrace"))
import inputs  # noqa: E402

US_SHA1 = "4cbadd3c4e0729dec46af64ad018050eada4f47a"
BLANK_SHA256 = hashlib.sha256(b"\xff" * 2048).hexdigest()
ID = re.compile(r"[a-z0-9]+(?:-[a-z0-9]+)*")
SHA256 = re.compile(r"[0-9a-f]{64}")
HOLD = re.compile(r"([0-9]+)-([0-9]+):([A-Z]+)")


def read_json(path):
    def unique(pairs):
        result = {}
        for key, value in pairs:
            if key in result:
                raise ValueError(f"{path}: duplicate key {key}")
            result[key] = value
        return result
    return json.loads(Path(path).read_text(), object_pairs_hook=unique)


def recipe_sha256(recipe):
    canonical = json.dumps(recipe, sort_keys=True, separators=(",", ":"), ensure_ascii=True, allow_nan=False)
    return hashlib.sha256(canonical.encode("ascii")).hexdigest()


def require_keys(obj, keys, what):
    if not isinstance(obj, dict) or set(obj) != set(keys.split()):
        raise ValueError(f"{what} requires these fields: {keys}")


def load_recipe(path):
    path = Path(path)
    recipe = read_json(path)
    if not isinstance(recipe, dict) or type(recipe.get("version")) is not int or recipe["version"] not in (1, 2):
        raise ValueError(f"{path}: unknown route version")
    require_keys(recipe, "version id rom_sha1 start port_mask frames input entry end", "route")
    route_id = recipe["id"]
    if not isinstance(route_id, str) or not ID.fullmatch(route_id) or path.name != f"{route_id}.json":
        raise ValueError(f"{path}: route ID {route_id!r} must match the recipe filename")
    if recipe["rom_sha1"] != US_SHA1:
        raise ValueError(f"{path}: expected the US ROM SHA-1")
    start = recipe["start"]
    session = isinstance(start, dict) and start.get("kind") == "movie-session"
    parent_key = "parent_movie_sha256" if session else "producing_route"
    require_keys(start, f"kind {parent_key} seed_sha256", "start")
    parent, digest = start[parent_key], start["seed_sha256"]
    if start["kind"] == "blank":
        if parent is not None or digest != BLANK_SHA256:
            raise ValueError("a blank seed requires 2,048 FF bytes and no producing route")
    elif session:
        if recipe["version"] != 2 or not all(isinstance(d, str) and SHA256.fullmatch(d) for d in (parent, digest)):
            raise ValueError("invalid movie session start")
    elif start["kind"] == "earned":
        if not isinstance(parent, str) or not ID.fullmatch(parent) or parent == route_id:
            raise ValueError("an earned seed requires a distinct producing route ID")
        if not isinstance(digest, str) or not SHA256.fullmatch(digest):
            raise ValueError("invalid earned seed SHA-256")
    else:
        raise ValueError("unknown start kind")
    if type(recipe["port_mask"]) is not int or not 1 <= recipe["port_mask"] <= 15:
        raise ValueError("invalid physical port mask")
    frames = recipe["frames"]
    if type(frames) is not int or not 0 < frames <= 0xffffffff:
        raise ValueError("invalid rendered callback horizon")
    if recipe["version"] == 2:
        require_keys(recipe["input"], "kind timebase", "input")
        if recipe["input"] != {"kind": "controller-movie", "timebase": "controller-poll"}:
            raise ValueError("version 2 requires a controller-poll movie")
    else:
        check_authored_input(recipe["input"], frames)
    for key in ("entry", "end"):
        condition = recipe[key]
        if not isinstance(condition, dict) or not isinstance(condition.get("description"), str) or not condition["description"].strip():
            raise ValueError(f"{key} requires a description of the observed condition")
    recipe_sha256(recipe)  # also rejects non-finite values in measured observations
    return recipe


def check_authored_input(authored, frames):
    require_keys(authored, "kind timebase holds sha256", "input")
    if authored["kind"] != "authored" or authored["timebase"] != "rendered-callback":
        raise ValueError("version 1 requires authored rendered-callback inputs")
    holds = authored["holds"]
    if not isinstance(holds, list):
        raise ValueError("holds must be an array")
    for hold in holds:
        match = HOLD.fullmatch(hold) if isinstance(hold, str) else None
        if not match or int(match[2]) >= frames:
            raise ValueError(f"invalid hold or callback outside route horizon: {hold!r}")
    spec = ",".join(holds)
    try:
        expanded = inputs.expand(spec)
    except SystemExit as error:
        raise ValueError(str(error)) from error
    if holds != expanded or authored["sha256"] != hashlib.sha256(spec.encode("ascii")).hexdigest():
        raise ValueError("expected canonical input holds and matching input SHA-256")


def load_recipes(paths):
    recipes = {}
    for path in paths:
        recipe = load_recipe(path)
        if recipe["id"] in recipes:
            raise ValueError(f"duplicate route ID {recipe['id']}")
        recipes[recipe["id"]] = recipe
    return recipes


def verify_seed(recipe, image):
    if len(image) != 2048 or hashlib.sha256(image).hexdigest() != recipe["start"]["seed_sha256"]:
        raise ValueError(f"{recipe['id']}: EEPROM seed size or SHA-256 differs")


def recording_recipe(path):
    recipe = load_recipe(path)
    if recipe["start"]["kind"] == "earned":
        raise ValueError("earned seed loading requires verified parent save support")
    # A controller movie (version 2) fills ports 1 to N (live_movie.PORT_MASKS). The authored holds of version 1 drive
    # the keyboard plugin on port 1 only.
    if recipe["port_mask"] not in ((1, 3, 7, 15) if recipe["version"] == 2 else (1,)):
        raise ValueError("the rendered-callback recorder drives physical port 1 only, and a controller movie ports 1 to N")
    return recipe


def recording_manifest(recipe, data, replay=False, decoded=None):
    """Bind the recipe to the full, strictly decoded ORC including its actual ordered pad polls."""
    h, _, records = decoded or orc.decode(data)
    if h["capture_version"] != orc.CAPTURE_VERSION:
        raise ValueError("normal recording lacks the verified raw stream and build metadata (capture_version)")
    digest = recipe_sha256(recipe)
    if orc.recipe_digest(h) != digest:
        raise ValueError("recording belongs to a different recipe")
    if (h["scenario"], h["game_version"], h["level"], h["spawn"], h["save_type"], h["mode"]) != (
            orc.NORMAL, 0, 0xffffffff, 0, 1, int(replay)):
        raise ValueError("expected a complete normal-boot US EEPROM 16K recording of the selected mode")
    if not replay:
        if h["frames_requested"] != recipe["frames"] or not 0 < h["frames_run"] <= recipe["frames"]:
            raise ValueError("recording has different callback bounds from the recipe")
        if recipe["version"] == 1 and h["frames_run"] != recipe["frames"]:
            raise ValueError("recording has different callback bounds from the recipe")
    if records[-1][2][0] != h["frames_run"]:
        raise ValueError("END callback differs from the recording header")
    holds = recipe["input"].get("holds", [])
    if h["input_crc"] != zlib.crc32(",".join(holds).encode("ascii")):
        raise ValueError("recording input CRC differs from the route holds")
    pads = hashlib.sha256()
    polls = 0
    for kind, _, payload in records:
        if kind == orc.PADS:
            pads.update(struct.pack("<5I", *payload))
            polls += 1
    if not polls or not any(kind == orc.STATE and thread == orc.MAIN_THREAD for kind, thread, _ in records):
        raise ValueError("normal route requires both main-thread STATE and PADS records")
    result = {"version": recipe["version"], "route_id": recipe["id"], "recipe_sha256": digest,
              "orc_sha256": hashlib.sha256(data).hexdigest()}
    if recipe["version"] == 1:
        result["authored_input_sha256"] = recipe["input"]["sha256"]
    result.update(captured_pads={"polls": polls, "sha256": pads.hexdigest()},
                  build_commit="".join(f"{h[f'build_commit{i}']:08x}" for i in range(5)),
                  tree_diff_crc=h["tree_diff_crc"], rom_crc=h["rom_crc"], code_crc=h["code_crc"],
                  state_crc=h["state_crc"], state_table_crc=h["state_table_crc"])
    return result


def compare_manifest(expected, manifest_path):
    actual = read_json(manifest_path)
    if actual != expected:
        raise ValueError(f"{manifest_path}: manifest differs from recording or recipe")
    return expected


def verify_manifest(recipe, orc_path, manifest_path):
    return compare_manifest(recording_manifest(recipe, Path(orc_path).read_bytes()), manifest_path)


def check_build(header, types, records, rom_crc, code_crc, table_crc, stamp=None, gen=None):
    wanted = {"rom_crc": rom_crc, "code_crc": code_crc}
    if header["scenario"] == orc.NORMAL:
        wanted["state_table_crc"] = table_crc
    if stamp is not None:
        actual_commit = "".join(f"{header[f'build_commit{i}']:08x}" for i in range(5))
        if stamp["commit"] != actual_commit:
            raise ValueError("build commit differs from original")
        wanted["tree_diff_crc"] = stamp["diff_crc"]
    if gen is not None:
        difference = orc.site_difference(orc.sites(records), orc.generated_sites(gen))
        if difference:
            raise ValueError(difference)
        wanted["state_crc"] = gen["state_crc"]
        if types != [orc.TYPES[e["type"]] for e in gen["state"]]:
            raise ValueError("state types differ from original")
    for field, value in wanted.items():
        if header[field] != value:
            raise ValueError(f"{field} differs from original")


def replay_source(data, recipe, manifest_path, rom_crc, code_crc, table_crc, stamp=None, gen=None):
    decoded = orc.decode(data)
    header, types, records = decoded
    if header["mode"] != 0 or (header["scenario"] == orc.NORMAL) != (recipe is not None):
        raise ValueError("source scenario or mode differs from requested replay")
    if recipe is not None:
        compare_manifest(recording_manifest(recipe, data, decoded=decoded), manifest_path)
    check_build(header, types, records, rom_crc, code_crc, table_crc, stamp, gen)
    return header, records


def build_files(root):
    build = root / "build"
    def crc(path):
        return zlib.crc32(path.read_bytes())
    gen = read_json(root / "gen/gen.json")
    # SITES encodes each site but omits the OS routine it calls. Check that part against the archived source.
    from oracle import find_sites
    for file_index, path in enumerate(gen["files"], 1):
        calls = [(s["line"], s["call"]) for s in gen["sites"] if s["file"] == file_index]
        source = (build / "tree/conker/src" / path).read_text(errors="replace")
        if calls != sorted(find_sites(source)):
            raise ValueError(f"SITES calls in {path} differ from archived source")
    return (crc(build / "test.z64"), crc(build / "load/trace.bin"), crc(build / "load/state_tab.bin"),
            read_json(build / "stamp.json"), gen)


def check_archive(root):
    # The Phase 4 fixture predates state_table_crc. Resolve its table again from the compiled object and ELF.
    from oracle import check_trace, elf_index, state_table
    original = root / "attract.orc"
    if not original.is_file():
        original = root / "normal.orc"
    data = original.read_bytes()
    h, types, records = orc.decode(data)
    if h["mode"] != 0 or h["game_version"] != 0 or h["scenario"] not in (0, orc.NORMAL):
        raise ValueError("reference build requires an original US attract or normal recording")
    if h["scenario"] == orc.NORMAL:
        if h["capture_version"] != orc.CAPTURE_VERSION:
            raise ValueError("reference normal recording lacks capture-time identity")
        manifest = read_json(original.with_suffix(".manifest.json"))
        if (manifest.get("orc_sha256"), manifest.get("recipe_sha256")) != (hashlib.sha256(data).hexdigest(),
                                                                          orc.recipe_digest(h)):
            raise ValueError("reference manifest belongs to another ORC or recipe")
    assets = build_files(root)
    check_build(h, types, records, *assets)
    if h["scenario"] == 0:
        from check_attract import reference_counts
        reference_counts(original)  # require the qualified US attract horizon, state list and compared reads
        build = root / "build"
        _, funcs, _ = check_trace(build)
        symbols = dict(elf_index(build / "tree/conker/build/conker.us.elf")[2])
        symbols.update(funcs)
        words = state_table(build / "state_tab.o", assets[-1]["state"], symbols)
        if struct.pack(f">{len(words)}I", *words) != (build / "load/state_tab.bin").read_bytes():
            raise ValueError("loaded state table differs from the archived compiled table")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    sub = parser.add_subparsers(dest="cmd", required=True)
    frames = sub.add_parser("frames", help="check a recordable recipe and print its callback horizon")
    frames.add_argument("recipe", type=Path)
    frames.add_argument("--rom", type=Path)
    verify = sub.add_parser("verify", help="verify an original ORC and its manifest before replay")
    verify.add_argument("recipe", type=Path)
    verify.add_argument("recording", type=Path)
    replay = sub.add_parser("replay-frames", help="check the original and selected build, then print the replay limit")
    replay.add_argument("recording", type=Path)
    replay.add_argument("archive", type=Path)
    replay.add_argument("scenario")
    replay.add_argument("--route", type=Path)
    replay.add_argument("--input", default="")
    archive = sub.add_parser("check-archive", help="verify the reference build before reusing its read-only assets")
    archive.add_argument("archive", type=Path)
    args = parser.parse_args()
    try:
        if args.cmd == "frames":
            recipe = recording_recipe(args.recipe)
            if args.rom and hashlib.sha1(args.rom.read_bytes()).hexdigest() != recipe["rom_sha1"]:
                raise ValueError("selected ROM SHA-1 differs from recipe")
            print(recipe["frames"])
        elif args.cmd == "check-archive":
            check_archive(args.archive)
        elif args.cmd == "replay-frames":
            recipe = recording_recipe(args.route) if args.route else None
            h, _ = replay_source(args.recording.read_bytes(), recipe, args.recording.with_suffix(".manifest.json"),
                                 *build_files(args.archive))
            scenario = orc.SCENARIO.get(h["scenario"])
            if scenario == "level":
                scenario = f"L{h['level']}" + (f"s{h['spawn']}" if h["spawn"] else "")
            requested = re.sub(r"^(L[0-9]+)s0$", r"\1", args.scenario)
            if requested != scenario:
                raise ValueError("source scenario differs from requested replay")
            if recipe is None and h["input_crc"] != zlib.crc32(args.input.encode()):
                raise ValueError("source input differs from requested replay")
            print(2 * h["frames_run"] + 600)
        else:
            verify_manifest(load_recipe(args.recipe), args.recording, args.recording.with_suffix(".manifest.json"))
    except (OSError, ValueError, orc.FormatError) as error:
        parser.exit(1, f"route: {error}\n")


if __name__ == "__main__":
    main()
