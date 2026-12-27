#!/usr/bin/env python3
"""Record or replay a controller movie in the visible original US game."""
import argparse
import hashlib
import os
import shlex
from pathlib import Path
import shutil

import live_movie
import native_bridge
import oracle
import orarun
import orc
import route

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent.parent


def private_output(path):
    path = path.resolve()
    if not path.is_relative_to(ROOT / "build"):
        raise ValueError("choose a new output directory under this worktree's ignored build directory")
    return path


def recording_recipe(frames, parent=None, seed=None, port_mask=live_movie.PORT_MASK):
    start = {"kind": "blank", "producing_route": None, "seed_sha256": route.BLANK_SHA256}
    entry = "Normal US cold boot with blank EEPROM"
    if parent is not None:
        start = {"kind": "movie-session", "parent_movie_sha256": parent, "seed_sha256": live_movie.sha256(seed)}
        entry = "Normal US cold boot with the parent movie's final EEPROM"
    return {"version": 2, "id": "controller-movie", "rom_sha1": route.US_SHA1,
            "start": start,
            "port_mask": port_mask, "frames": frames,
            "input": {"kind": "controller-movie", "timebase": "controller-poll"},
            "entry": {"description": entry},
            "end": {"description": "Clean stop at the movie's rendered callback"}}


def final_eeprom(directory):
    image = (directory / "final.eep").read_bytes()
    if len(image) != 2048:
        raise ValueError(f"expected 2048 bytes in {directory / 'final.eep'}, found {len(image)}")
    return image


def incomplete_translation(report, end):
    if end["reason"] != "stop":
        return (f"frame limit reached with {report['original_pad_count']} of "
                f"{report['native_pad_count']} native pads")
    if report["first_pad_difference"] is not None or report["original_pad_count"] != report["native_pad_count"]:
        return f"guest PADS differ: {report['first_pad_difference']}"
    observed = report["original_last_state"]
    if observed is None or observed["pad_count"] != report["native_pad_count"]:
        return "original has no STATE at the native endpoint"
    return None


def pack_reference(out, movie, pack):
    """Run pack, which makes OUT/reference.orc. If pack refuses the run (oracle.cmd_pack exits after it prints the
    checks that refused it), say that the stream and the movie stay in OUT, then exit as pack did."""
    try:
        pack()
    except SystemExit:
        print(f"movie: no reference.orc. The stream ({out / 'stream.bin'}) and the movie ({movie}) are kept, "
              f"with run.json, in {out}")
        raise


def run(args):
    source = args.reference.resolve()
    rom = args.rom.resolve()
    m64p = args.m64p.resolve()
    if hashlib.sha1(rom.read_bytes()).hexdigest() != route.US_SHA1:
        raise ValueError("the selected cartridge image is not the verified US ROM")
    route.check_archive(source)
    build, gen = source / "build", source / "gen"
    if args.capture_av:
        core = (m64p / "libmupen64plus.so.2").read_bytes()
        if not all(name + b"\0" in core for name in (b"CONKER_AV_CAPTURE", b"CONKER_AV_CLOCK")):
            raise ValueError("--capture-av requires the pinned VI and queued-audio observer core")
    out = private_output(args.out)
    movie = out / "movie.json"
    seed = None
    native = guest = None
    if args.command == "from-native":
        from native_movie import PLAYER_SAVE, load_session, port1_samples
        native = load_session(args.session)
        # The original plays one controller in port 1. A version 7 movie of one controller gives its pads.
        native["samples"] = port1_samples(native)
        if "view_aspect" in native:
            raise ValueError("this native movie was recorded in widescreen, which the original game does not have")
        if native["parent_movie_sha256"] == PLAYER_SAVE:
            raise ValueError("this native movie starts from a player's save, which no verified recording produced")
        seed = (args.session / "start.eep").read_bytes()
        if live_movie.sha256(seed) != native["seed_sha256"]:
            raise ValueError("native starting EEPROM changed")
        guest = native_bridge.GuestInput(native["samples"])
        recipe = recording_recipe(args.frames, native["parent_movie_sha256"], seed)
        movie_args = ["--movie-record"]
    elif args.command == "record":
        parent = None
        if args.from_session is not None:
            receipt = check_receipt(args.from_session)[0]
            seed = (args.from_session / "final.eep").read_bytes()
            if len(seed) != 2048 or live_movie.sha256(seed) != receipt["final_eeprom_sha256"]:
                raise ValueError("parent EEPROM size or digest differs")
            parent = receipt["movie_sha256"]
        controllers = args.controller or []
        recipe = recording_recipe(args.frames, parent, seed, live_movie.port_mask_for(len(controllers) or 1))
        movie_args = ["--movie-record"]
        for index in controllers:
            movie_args.extend(["--controller", str(index)])
    else:
        source_movie = live_movie.Movie.load(args.movie)
        recipe = recording_recipe(source_movie.frame_limit, source_movie.parent, source_movie.seed,
                                  source_movie.port_mask)
        movie_args = ["--movie-replay", str(movie)]
    refusals = getattr(args, "heap_refusals", None)
    out.mkdir(mode=0o700, parents=True, exist_ok=False)
    if args.command == "replay":
        shutil.copyfile(args.movie, movie)
        if refusals is not None:
            # the movie's heap refusal list (orc.py, HEAP_REFUSALS): pack checks it, and check_receipt reads this copy
            refusals = out / orc.HEAP_REFUSALS_NAME
            shutil.copyfile(args.heap_refusals, refusals)
    recipe_path = out / "controller-movie.json"
    recipe_path.write_bytes(live_movie.canonical_json(recipe))
    if args.capture_av:
        os.environ.update(CONKER_AV_CAPTURE=str(out / "original.av.gz"), CONKER_AV_CLOCK=str(out / "events.tsv"))
    if orarun.main([str(build / "test.z64"), "--m64p", str(m64p), "--low-level",
                    "--frames", str(recipe["frames"]), "--out", str(out), "--route", str(recipe_path),
                    "--build-stamp", str(build / "stamp.json"), "--gen", str(gen / "gen.json"),
                    "--load", f"0x80410000:{build / 'load/trace.bin'}",
                    "--load", f"0x80420000:{build / 'load/state_tab.bin'}",
                    "--guard", str(build / "load/guard.json"), *movie_args], movie_seed=seed, guest_input=guest):
        if args.command == "record" and (out / live_movie.RECOVERY_MOVIE).is_file():
            command = [str(HERE / "play-movie"), "replay", str(out / live_movie.RECOVERY_MOVIE),
                       "--out", str(out.with_name(out.name + "-replay")), "--reference", str(source),
                       "--rom", str(rom), "--m64p", str(m64p)]
            print("movie: preserved controller input through the last validated rendered callback.")
            print(f"movie: replay into a fresh session with {shlex.join(command)}")
        raise ValueError(f"emulation stopped before completing the movie. See {out / 'run.json'}")
    result = out / "reference.orc"
    pack_reference(out, movie, lambda: oracle.cmd_pack(argparse.Namespace(
        gen=gen, stamp=build / "stamp.json", run=out, route=recipe_path, level=-1, spawn=0, input="", out=result,
        base=build / "tree/conker/src", tree=build / "tree/conker/src", frames=recipe["frames"],
        rom=build / "test.z64", code=build / "load/trace.bin", heap_refusals=refusals)))
    complete = live_movie.Movie.load(movie)
    check_boot_answer(orc.read(result, heap_refusals=refusals), complete.port_mask)
    manifest = route.read_json(result.with_suffix(".manifest.json"))
    try:
        original_final = final_eeprom(out)
    except (OSError, ValueError) as error:
        (out / "movie-error.json").write_bytes(live_movie.canonical_json({"error": str(error)}))
        raise
    receipt = {"version": 1, "movie_sha256": complete.digest, "end": complete.end,
               "orc_sha256": manifest["orc_sha256"], "game_pads": manifest["captured_pads"],
               "final_eeprom_sha256": live_movie.sha256(original_final)}
    if refusals is not None:
        receipt["heap_refusals_sha256"] = live_movie.sha256(refusals.read_bytes())
    print(f"movie: {complete.end['poll_count']} controller polls ending at callback "
          f"{complete.end['rendered_callback']}. Files in {out}")
    if native is not None:
        guest.write_requests(out / "physical-input-epochs.tsv")
        decoded = orc.read(result)
        names = [e["name"] for e in route.read_json(gen / "gen.json")["state"]]
        report = native_bridge.bridge_report(native, decoded, names, original_final, complete.digest)
        native_final = (args.session / "final.eep").read_bytes()
        if live_movie.sha256(native_final) != native["final_sha256"]:
            raise ValueError("native final EEPROM changed")
        different = [i for i, (left, right) in enumerate(zip(native_final, original_final)) if left != right]
        report["different_eeprom_bytes"] = len(different)
        report["first_different_eeprom_offset"] = different[0] if different else None
        report["incomplete_reason"] = incomplete_translation(report, complete.end)
        report_path = out / "native-comparison.json"
        report_path.write_bytes(live_movie.canonical_json(report))
        print(f"native comparison: {report_path}")
        if report["incomplete_reason"]:
            raise ValueError(report["incomplete_reason"])
        print(f"native endpoint: {report['endpoint_comparison']['status']}")
        if report["first_state_difference"]:
            print(f"first observed state difference: {report['first_state_difference']}")
        if report["native_final_sha256"] != report["original_final_sha256"]:
            print("final EEPROM differs. Both sessions retain their own copy")
    if args.capture_av and not all((out / file).is_file() for file in ("original.av.gz", "events.tsv")):
        raise ValueError("the requested VI and queued-audio sidecars are missing")
    tmp = out / ".movie-receipt.tmp"
    tmp.write_bytes(live_movie.canonical_json(receipt))
    tmp.rename(out / "movie-receipt.json")


def check_boot_answer(decoded, port_mask):
    """The movie's port_mask is the original's boot answer (live_movie.PORT_MASK). The port reads it back from the
    error bytes of the first main-thread PADS record (port/src/platform/cont.c, osContInit). So every PADS record of the main
    thread must have the error bytes of the mask: 0 for a port with a controller, NO_RESPONSE for one without."""
    expected = live_movie.pad_errors(port_mask)
    for index, (_, _, payload) in enumerate(r for r in decoded[2] if r[0] == orc.PADS and r[1] == orc.MAIN_THREAD):
        if payload[4] != expected:
            raise ValueError(f"PADS record {index} has the error bytes 0x{payload[4]:08x}, and port mask {port_mask} "
                             f"gives 0x{expected:08x}: the reference does not show the movie's controllers")


def check_receipt(directory):
    receipt = route.read_json(directory / "movie-receipt.json")
    if type(receipt.get("version")) is not int or receipt["version"] != 1:
        raise ValueError(f"unsupported movie receipt version in {directory}")
    movie = live_movie.Movie.load(directory / "movie.json")
    if (movie.digest, movie.end) != (receipt["movie_sha256"], receipt["end"]):
        raise ValueError(f"movie and receipt differ in {directory}")
    data = (directory / "reference.orc").read_bytes()
    if (live_movie.sha256(data) != receipt["orc_sha256"] or
            live_movie.sha256(final_eeprom(directory)) != receipt["final_eeprom_sha256"]):
        raise ValueError(f"recorded ORC or EEPROM digest differs in {directory}")
    comparison = directory / "native-comparison.json"
    if comparison.exists():
        report = route.read_json(comparison)
        if reason := incomplete_translation(report, movie.end):
            raise ValueError(reason)
    recipe = route.recording_recipe(directory / "controller-movie.json")
    route.verify_seed(recipe, movie.seed)
    if recipe["start"].get("parent_movie_sha256") != movie.parent:
        raise ValueError(f"movie and recipe parent differ in {directory}")
    if recipe["port_mask"] != movie.port_mask:
        raise ValueError(f"movie and recipe port masks differ in {directory}")
    refusals = directory / orc.HEAP_REFUSALS_NAME
    refusals = refusals.read_bytes() if refusals.exists() else None
    if receipt.get("heap_refusals_sha256") != (None if refusals is None else live_movie.sha256(refusals)):
        raise ValueError(f"heap refusal list and receipt differ in {directory}")
    decoded = orc.decode(data, heap_refusals=refusals)
    check_boot_answer(decoded, movie.port_mask)
    h = decoded[0]
    if (h["frames_run"], h["frames_requested"]) != (movie.end["rendered_callback"], movie.frame_limit):
        raise ValueError(f"movie and ORC callback bounds differ in {directory}")
    manifest = route.recording_manifest(recipe, data, decoded=decoded)
    if manifest["captured_pads"] != receipt["game_pads"]:
        raise ValueError(f"PADS receipt differs from the ORC in {directory}")
    return receipt, decoded


def compare(first, second):
    left, left_orc = check_receipt(first)
    right, right_orc = check_receipt(second)
    for field in ("movie_sha256", "end", "game_pads", "final_eeprom_sha256"):
        if left[field] != right[field]:
            raise ValueError(f"{field} differs between recordings")
    if left_orc[1] != right_orc[1]:
        raise ValueError("state tables differ")
    for kind in (orc.PADS, orc.STATE, orc.END):
        lr, rr = ([r for r in decoded[2] if r[0] == kind] for decoded in (left_orc, right_orc))
        if len(lr) != len(rr):
            raise ValueError(f"{orc.KINDS[kind][0]} count differs: {len(lr)} vs {len(rr)}")
        for index, (l, r) in enumerate(zip(lr, rr)):
            if l != r:
                raise ValueError(f"{orc.KINDS[kind][0]} record {index} differs")
        print(f"{len(lr)} {orc.KINDS[kind][0]} records match")


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    sub = parser.add_subparsers(dest="command", required=True)
    sub.add_parser("controllers", help="list the SDL game controllers available for recording")
    record = sub.add_parser("record", help="play and record a new movie")
    record.add_argument("--from-session", type=Path, help="boot from this verified movie session's final EEPROM")
    record.add_argument("--controller", type=int, action="append",
                        help="SDL device index from the controllers command. Give it once for each port, in port "
                             "order: the first is port 1, the second port 2, up to 4")
    record.add_argument("--frames", type=int, default=216000, help="maximum rendered callbacks")
    replay = sub.add_parser("replay", help="play a recorded input movie from its starting EEPROM")
    replay.add_argument("movie", type=Path)
    replay.add_argument("--heap-refusals", type=Path,
                        help="the movie's heap refusal list: pack accepts exactly the listed heap_alloc failures")
    native = sub.add_parser("from-native", help="replay native game reads on the original and compare the trace")
    native.add_argument("session", type=Path)
    native.add_argument("--frames", type=int, default=216000, help="maximum rendered callbacks")
    for command in (record, replay, native):
        command.add_argument("--reference", type=Path, default=os.getenv("CONKER_MOVIE_REFERENCE"),
                             help="read-only original oracle reference build (or CONKER_MOVIE_REFERENCE)")
        command.add_argument("--rom", type=Path, default=ROOT / "baserom.us.z64", help="original US .z64 ROM")
        command.add_argument("--m64p", type=Path, default=os.getenv("CONKER_MOVIE_M64P", "/opt/m64p"),
                             help="pinned emulator runtime with the movie input bridge")
        command.add_argument("--out", type=Path, required=True, help="new output directory under build")
        command.add_argument("--capture-av", action="store_true", help="capture original VI and AI on observer cores")
    check = sub.add_parser("compare", help="compare original replay PADS, STATE, endpoint and EEPROM")
    check.add_argument("first", type=Path)
    check.add_argument("second", type=Path)
    args = parser.parse_args(argv)
    try:
        if args.command == "controllers":
            found = live_movie.Xbox().controllers()
            if not found:
                raise ValueError("no SDL game controllers found. Connect the Xbox controller and run controllers again")
            for index, name in found.items():
                print(f"{index}  {name}")
        elif args.command == "compare":
            compare(args.first, args.second)
        else:
            if args.reference is None:
                raise ValueError("select an original oracle reference build with --reference")
            if args.command in ("record", "from-native") and not 0 < args.frames <= 0xffffffff:
                raise ValueError("--frames must be in 1..4294967295")
            run(args)
    except (OSError, ValueError, orc.FormatError, KeyError) as error:
        parser.exit(1, f"movie: {error}\n")


if __name__ == "__main__":
    main()
