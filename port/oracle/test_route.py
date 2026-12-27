"""ROM-free route identity, emulator launch and packing tests."""
import hashlib
import json
import os
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import unittest
import zlib

import orc

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
BLANK = "d0ff1b294b5288d1ae1421eadf5b2d38a8752b76d472ff30bed9028e25b1c5b8"
INPUT = "88eefd977373f8836d3761f0f0dda92a62b92a8f68982d83d9da4afaf0161afd"
PAD = [0x10000000, 0, 0, 0, 0x08080800]
STATE_RECORD = struct.pack("<4I", (3 << 24) | (3 << 8) | orc.STATE, 0, 1, 0)


def recipe():
    return {"version": 1, "id": "test-menu", "rom_sha1": "4cbadd3c4e0729dec46af64ad018050eada4f47a",
            "start": {"kind": "blank", "seed_sha256": BLANK, "producing_route": None},
            "port_mask": 1, "frames": 12,
            "input": {"kind": "authored", "timebase": "rendered-callback", "holds": ["2-5:START", "7-9:A"],
                      "sha256": INPUT},
            "entry": {"description": "Synthetic cold boot"}, "end": {"description": "Synthetic player action"}}


class RouteTest(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        self.path = self.root / "test-menu.json"
        self.data = recipe()
        self.store()

    def store(self):
        self.path.write_text(json.dumps(self.data))

    def test_record_cli_validates_recipe_before_build(self):
        self.data["version"] = 9
        self.store()
        run = subprocess.run([HERE / "record.sh", "normal", "--route", self.path,
                              "--out", ROOT / "build/phase5/test-route"], text=True, capture_output=True)
        self.assertNotEqual(run.returncode, 0)
        self.assertIn("version", run.stderr)

    def test_wrong_recipe_fields(self):
        import route
        changes = (("version", 2), ("rom_sha1", "0" * 40), ("port_mask", 0), ("frames", 5),
                   ("id", "test-other"), ("start", {"kind": "blank", "seed_sha256": "0" * 64, "producing_route": None}),
                   ("input", dict(self.data["input"], sha256="0" * 64)),
                   ("input", dict(self.data["input"], kind="captured")),
                   ("input", dict(self.data["input"], timebase="poll")),
                   ("input", dict(self.data["input"], holds=["walk"])),
                   ("input", dict(self.data["input"], holds=["7-9:A", "2-5:START"])),
                   ("input", dict(self.data["input"], holds=["2-5:A", "4-9:A"])),
                   ("entry", {}), ("end", ""))
        for key, value in changes:
            with self.subTest(key=key, value=value):
                self.data = dict(recipe(), **{key: value})
                self.store()
                with self.assertRaises(ValueError):
                    route.load_recipe(self.path)

    def test_duplicate_route_ids_and_earned_seed(self):
        import route
        with self.assertRaisesRegex(ValueError, "duplicate"):
            route.load_recipes([self.path, self.path])
        earned = bytes(range(256)) * 8
        self.data["start"] = {"kind": "earned", "producing_route": "test-parent",
                              "seed_sha256": hashlib.sha256(earned).hexdigest()}
        self.store()
        chosen = route.load_recipe(self.path)
        route.verify_seed(chosen, earned)
        for image in (earned[:-1], earned + b'x', bytes(2048)):
            with self.assertRaisesRegex(ValueError, "seed"):
                route.verify_seed(chosen, image)
        for invalid_parent in (None, "test-menu", "../parent"):
            self.data["start"]["producing_route"] = invalid_parent
            self.store()
            with self.assertRaises(ValueError):
                route.load_recipe(self.path)

    def test_normal_boot_supplies_only_authored_holds(self):
        sys.path.insert(0, str(ROOT / "tools/dyntrace"))
        self.addCleanup(sys.path.pop, 0)
        import orarun
        holds, pokes, identity = orarun.boot_inputs(self.path, [], [])
        self.assertEqual((holds, pokes), (["2-5:START", "7-9:A"], []))
        import route
        self.assertEqual(identity, route.recipe_sha256(route.load_recipe(self.path)))
        for holds, pokes in ((["1-3:B"], []), ([], ["0x80400010=0x4459"])):
            with self.assertRaises(ValueError):
                orarun.boot_inputs(self.path, holds, pokes)
        self.assertEqual(orarun.boot_inputs(None, ["1-3:B"], ["0x80400010=0x4459"]),
                         (["1-3:B"], ["0x80400010=0x4459"], None))
        self.data["port_mask"] = 3
        self.store()
        with self.assertRaisesRegex(ValueError, "port"):
            orarun.boot_inputs(self.path, [], [])

    def test_normal_blank_seed_uses_a_private_device_file(self):
        sys.path.insert(0, str(ROOT / "tools/dyntrace"))
        self.addCleanup(sys.path.pop, 0)
        import orarun
        first, second = self.root / "first", self.root / "second"
        first.mkdir()
        second.mkdir()
        for cfg in (first, second):
            orarun.seed_eeprom(cfg)
        device = "Conker oracle test ROM.eep"
        self.assertEqual((first / device).read_bytes(), bytes([255]) * 2048)
        (first / device).write_bytes(bytes(2048))
        self.assertEqual((second / device).read_bytes(), bytes([255]) * 2048)
        with self.assertRaises(FileExistsError):
            orarun.seed_eeprom(first)

    def pack(self, extra, run_digest=None, stream_copy=None, generated=None, **runtime):
        stream = struct.pack("<6I", (3 << 24) | (5 << 8) | orc.PADS, *PAD) + STATE_RECORD
        (self.root / "stream.bin").write_bytes(stream if stream_copy is None else stream_copy)
        (self.root / "gen.json").write_text(json.dumps(generated or {"state": [], "files": [], "sites": [], "state_crc": 789}))
        (self.root / "stamp.json").write_text(json.dumps({"commit": "12345678" * 5, "diff_crc": 123}))
        run = {"status": 0, "frames_run": 12, "emumode": 2, "randomize_interrupt": 0, "drops": 0,
               "code_crc": zlib.crc32(b"trace"), "save_type": 1}
        if run_digest is not None:
            run.update(recipe_sha256=run_digest, rom_crc=zlib.crc32(b"test-ROM"), state_table_crc=zlib.crc32(b"table"),
                       bytes=len(stream), stream_sha256=hashlib.sha256(stream).hexdigest(),
                       build_stamp_sha256=hashlib.sha256((self.root / "stamp.json").read_bytes()).hexdigest(),
                       gen_sha256=hashlib.sha256((self.root / "gen.json").read_bytes()).hexdigest())
        run.update(runtime)
        (self.root / "run.json").write_text(json.dumps(run))
        (self.root / "rom").write_bytes(b"test-ROM")
        (self.root / "code").write_bytes(b"trace")
        (self.root / "state_tab.bin").write_bytes(b"table")
        return subprocess.run([sys.executable, "-B", HERE / "oracle.py", "pack", "--gen", self.root,
                               "--base", self.root, "--tree", self.root, "--run", self.root, "--stamp",
                               self.root / "stamp.json", "--out", self.root / "run.orc", "--frames", "12",
                               "--rom", self.root / "rom", "--code", self.root / "code", *extra],
                              capture_output=True, text=True)

    def test_pack_binds_whole_recording_and_detects_swaps(self):
        import route
        chosen = route.load_recipe(self.path)
        result = self.pack(["--route", self.path], route.recipe_sha256(chosen))
        self.assertEqual(result.returncode, 0, result.stderr + result.stdout)
        recording = self.root / "run.orc"
        sidecar = self.root / "run.manifest.json"
        manifest = route.verify_manifest(chosen, recording, sidecar)
        self.assertEqual(manifest["captured_pads"], {"polls": 1, "sha256": hashlib.sha256(struct.pack("<5I", *PAD)).hexdigest()})
        self.assertEqual(manifest["orc_sha256"], hashlib.sha256(recording.read_bytes()).hexdigest())
        self.assertEqual(manifest["build_commit"], "12345678" * 5)
        self.assertEqual(manifest["tree_diff_crc"], 123)
        self.assertEqual(manifest["rom_crc"], zlib.crc32(b"test-ROM"))
        self.assertEqual(manifest["code_crc"], zlib.crc32(b"trace"))
        self.assertEqual(manifest["state_crc"], 789)
        self.assertEqual(manifest["state_table_crc"], zlib.crc32(b"table"))
        original = recording.read_bytes()
        h, types, records = orc.decode(original)
        self.assertEqual((h["scenario"], h["level"], h["spawn"]), (2, 0xFFFFFFFF, 0))
        self.assertEqual(h.get("capture_version"), 1)
        for field in ("status", "drops", "mode", "state_crc", "code_crc", "rom_crc", "input_crc", "build_commit3",
                      "frames_run", "recipe_sha256_7", "capture_version"):
            with self.subTest(field=field):
                orc.write(recording, dict(h, **{field: h[field] ^ 1}), types, records)
                with self.assertRaises((ValueError, orc.FormatError)):
                    route.verify_manifest(chosen, recording, sidecar)
        changed = [(k, t, [0, *p[1:]] if k == orc.PADS else p) for k, t, p in records]
        orc.write(recording, h, types, changed)
        with self.assertRaises(ValueError):
            route.verify_manifest(chosen, recording, sidecar)
        recording.write_bytes(original)
        other = dict(chosen, id="test-other")
        with self.assertRaisesRegex(ValueError, "recipe"):
            route.verify_manifest(other, recording, sidecar)
        sidecar.write_text(json.dumps(dict(manifest, code_crc=0)))
        with self.assertRaises(ValueError):
            route.verify_manifest(chosen, recording, sidecar)

    def test_pack_rejects_a_different_runtime_rom_or_state_table(self):
        import route
        digest = route.recipe_sha256(route.load_recipe(self.path))
        for field in ("rom_crc", "state_table_crc"):
            with self.subTest(field=field):
                result = self.pack(["--route", self.path], digest, **{field: 0})
                self.assertNotEqual(result.returncode, 0)
                self.assertIn(field, result.stderr)
                self.assertFalse((self.root / "run.manifest.json").exists())

    def test_packer_rejects_altered_raw_stream_before_publication(self):
        import route
        digest = route.recipe_sha256(route.load_recipe(self.path))
        altered = struct.pack("<6I", (3 << 24) | (5 << 8) | orc.PADS, 0, *PAD[1:]) + STATE_RECORD
        for raw in (b"", altered):
            with self.subTest(length=len(raw)):
                result = self.pack(["--route", self.path], digest, stream_copy=raw)
                self.assertNotEqual(result.returncode, 0)
                self.assertIn("stream", result.stderr)
                self.assertFalse((self.root / "run.orc").exists())

    def test_pack_rejects_stamp_and_state_metadata_from_another_build(self):
        import route
        digest = route.recipe_sha256(route.load_recipe(self.path))
        other = self.root / "other-build"
        other.mkdir()
        (other / "stamp.json").write_text(json.dumps({"commit": "fedcba98" * 5, "diff_crc": 123}))
        (other / "gen.json").write_text(json.dumps({"state": [], "files": [], "sites": [], "state_crc": 788}))
        for args, key in ((["--stamp", other / "stamp.json"], "stamp"), (["--gen", other], "gen")):
            with self.subTest(key=key):
                run = self.pack(["--route", self.path, *args], digest)
                self.assertNotEqual(run.returncode, 0)
                self.assertIn(key, run.stderr)
                self.assertFalse((self.root / "run.orc").exists())

    def test_pack_rejects_normal_capture_missing_game_state_or_input(self):
        import route
        digest = route.recipe_sha256(route.load_recipe(self.path))
        pads_only = struct.pack("<6I", (3 << 24) | (5 << 8) | orc.PADS, *PAD)
        for raw in (b"", STATE_RECORD, pads_only):
            with self.subTest(length=len(raw)):
                result = self.pack(["--route", self.path], digest, stream_copy=raw, bytes=len(raw),
                                   stream_sha256=hashlib.sha256(raw).hexdigest())
                self.assertNotEqual(result.returncode, 0)
                self.assertIn("STATE", result.stderr)
                self.assertFalse((self.root / "run.orc").exists())

    def test_replay_preflight_and_checker_reject_wrong_source(self):
        import route
        digest = route.recipe_sha256(route.load_recipe(self.path))
        result = self.pack(["--route", self.path], digest)
        self.assertEqual(result.returncode, 0, result.stderr)
        original = self.root / "run.orc"
        h, types, records = orc.read(original)
        rep = self.root / "replay.orc"
        replay_h = dict(h, mode=1, replay_of_crc=zlib.crc32(original.read_bytes()))
        for key in ("scenario", "recipe_sha256_1", "state_table_crc"):
            with self.subTest(checker=key):
                orc.write(rep, dict(replay_h, **{key: h[key] ^ 1}), types, records)
                checked = subprocess.run([sys.executable, "-B", HERE / "dump.py", "--replay-check", original, rep],
                                         capture_output=True, text=True)
                self.assertNotEqual(checked.returncode, 0)
                self.assertIn(key, checked.stderr + checked.stdout)

        archive = self.root / "archive"
        build = archive / "build"
        (build / "load").mkdir(parents=True)
        (archive / "gen").mkdir()
        for target, source in (("build/test.z64", "rom"), ("build/load/trace.bin", "code"),
                               ("build/load/state_tab.bin", "state_tab.bin"), ("build/stamp.json", "stamp.json"),
                               ("gen/gen.json", "gen.json")):
            (archive / target).write_bytes((self.root / source).read_bytes())
        def invoke(scenario, *args):
            return subprocess.run([HERE / "record.sh", scenario, "--out", archive,
                                   "--replay", original, *args], env=dict(os.environ, CONTAINER_ENGINE="/bin/false"),
                                  capture_output=True, text=True)
        legacy = invoke("attract")
        self.assertNotEqual(legacy.returncode, 0)
        self.assertIn("scenario", legacy.stderr)
        self.assertFalse((archive / "runs").exists())
        (build / "load/state_tab.bin").write_bytes(b"table" + bytes(4))
        # The helper used by the shell can validate a build entirely from synthetic fixtures.
        checked = subprocess.run([sys.executable, "-B", HERE / "route.py", "replay-frames", original, archive,
                                  "normal", "--route", self.path], capture_output=True, text=True)
        self.assertNotEqual(checked.returncode, 0)
        self.assertIn("state_table_crc", checked.stderr)
        (build / "load/state_tab.bin").write_bytes(b"table")
        passed = subprocess.run(checked.args, capture_output=True, text=True)
        self.assertEqual((passed.returncode, passed.stdout.strip()), (0, "624"), passed.stderr)

    def test_read_only_normal_archive_requires_its_recorded_manifest(self):
        import route
        digest = route.recipe_sha256(route.load_recipe(self.path))
        result = self.pack(["--route", self.path], digest)
        self.assertEqual(result.returncode, 0, result.stderr)
        build = self.root / "build"
        (build / "load").mkdir(parents=True)
        (self.root / "gen").mkdir()
        for target, source in (("normal.orc", "run.orc"), ("build/test.z64", "rom"), ("build/load/trace.bin", "code"),
                               ("build/load/state_tab.bin", "state_tab.bin"), ("build/stamp.json", "stamp.json"),
                               ("gen/gen.json", "gen.json")):
            (self.root / target).write_bytes((self.root / source).read_bytes())
        with self.assertRaises((ValueError, OSError)):
            route.check_archive(self.root)
        document = json.loads((self.root / "run.manifest.json").read_text())
        manifest = self.root / "normal.manifest.json"
        manifest.write_text(json.dumps(dict(document, orc_sha256="0" * 64)))
        with self.assertRaisesRegex(ValueError, "manifest"):
            route.check_archive(self.root)
        manifest.write_text(json.dumps(document))
        route.check_archive(self.root)

    def test_generated_and_replayed_sites_include_unused_entries(self):
        import route
        digest = route.recipe_sha256(route.load_recipe(self.path))
        source = self.root / "sample.c"
        source.write_text("void setup(void) {\n    osGetCount();\n    osGetTime();\n}\n")
        sites = [{"path": source.name, "file": 1, "function": "setup", "line": 2, "ordinal": 0, "call": "osGetCount"},
                 {"path": source.name, "file": 1, "function": "setup", "line": 3, "ordinal": 1, "call": "osGetTime"}]
        gen = {"state": [], "files": [source.name], "sites": sites, "state_crc": 789}
        packed = self.pack(["--route", self.path], digest, generated=gen)
        self.assertEqual(packed.returncode, 0, packed.stderr)
        archive = self.root / "assets"
        (archive / "build/load").mkdir(parents=True)
        (archive / "gen").mkdir()
        (archive / "build/tree/conker/src").mkdir(parents=True)
        for dest, src in (("normal.orc", "run.orc"), ("normal.manifest.json", "run.manifest.json"),
                          ("build/test.z64", "rom"), ("build/load/trace.bin", "code"),
                          ("build/load/state_tab.bin", "state_tab.bin"), ("build/stamp.json", "stamp.json"),
                          ("build/tree/conker/src/sample.c", source.name)):
            (archive / dest).write_bytes((self.root / src).read_bytes())
        path = archive / "gen/gen.json"
        path.write_text(json.dumps(gen))
        route.check_archive(archive)
        for key, value in (("function", "other"), ("ordinal", 3), ("line", 4), ("path", "wrong.c"),
                           ("file", 2), ("call", "osGetCount")):
            with self.subTest(changed=key):
                path.write_text(json.dumps(dict(gen, sites=[sites[0], dict(sites[1], **{key: value})])))
                with self.assertRaisesRegex(ValueError, "SITES"):
                    route.check_archive(archive)
                run = subprocess.run([sys.executable, "-B", HERE / "route.py", "replay-frames", archive / "normal.orc",
                                      archive, "normal", "--route", self.path], capture_output=True, text=True)
                self.assertNotEqual(run.returncode, 0)
                self.assertIn("SITES", run.stderr)
        h, types, records = orc.read(archive / "normal.orc")
        replay_h = dict(h, mode=1, replay_of_crc=zlib.crc32((archive / "normal.orc").read_bytes()))
        table = records[0][2]
        changes = {"missing last": table[:4], "duplicate last": table + table[4:], "reordered": table[4:] + table[:4]}
        for word in range(4, 8):
            changed = list(table)
            changed[word] ^= 1
            changes[f"word {word}"] = changed
        for label, changed in changes.items():
            with self.subTest(replay_change=label):
                replay = self.root / "out.orc"
                orc.write(replay, dict(replay_h, site_count=len(changed) // 4), types,
                          [(orc.SITES, 0, changed)] + records[1:])
                result = subprocess.run([sys.executable, "-B", HERE / "dump.py", "--replay-check",
                                         archive / "normal.orc", replay], capture_output=True, text=True)
                self.assertNotEqual(result.returncode, 0)
                self.assertIn("SITES", result.stderr + result.stdout)

    def test_legacy_packer_keeps_edited_source_line_in_site_code(self):
        source = self.root / "sample.c"
        source.write_text("void setup(void) {\n    osGetCount();\n}\n")
        edited = self.root / "edited"
        edited.mkdir()
        (edited / source.name).write_text("/* instrumentation */\n" + source.read_text())
        gen = {"state": [], "files": [source.name], "state_crc": 789,
               "sites": [{"path": source.name, "file": 1, "line": 2, "function": "setup", "ordinal": 0,
                          "call": "osGetCount"}]}
        packed = self.pack(["--level", "4", "--tree", edited], generated=gen)
        self.assertEqual(packed.returncode, 0, packed.stderr)
        h, _, records = orc.read(self.root / "run.orc")
        self.assertEqual(h["scenario"], 1)
        self.assertEqual(orc.sites(records), [(zlib.crc32(b"sample.c"), zlib.crc32(b"setup"), 0, (1 << 16) | 3)])

    def test_dump_rejects_two_matching_obsolete_normal_headers(self):
        import route
        digest = route.recipe_sha256(route.load_recipe(self.path))
        packed = self.pack(["--route", self.path], digest)
        self.assertEqual(packed.returncode, 0, packed.stderr)
        original = self.root / "run.orc"
        h, types, records = orc.read(original)
        replay = self.root / "out.orc"
        for version in (0, orc.CAPTURE_VERSION + 1):
            with self.subTest(version=version):
                header = dict(h, capture_version=version)
                orc.write(original, header, types, records)
                orc.write(replay, dict(header, mode=1, replay_of_crc=zlib.crc32(original.read_bytes())), types, records)
                result = subprocess.run([sys.executable, "-B", HERE / "dump.py", "--replay-check", original, replay],
                                        capture_output=True, text=True)
                self.assertNotEqual(result.returncode, 0)
                self.assertIn("capture_version", result.stdout + result.stderr)

    def test_normal_trial_reserves_fresh_output_before_build(self):
        # The check precedes ROM access so ROM-free CI can prove archive preservation.
        work = ROOT / "build/phase5"
        work.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(dir=work) as name:
            trial = Path(name)
            archive = trial / "normal.orc"
            build = trial / "build"
            build.mkdir()
            marker = build / "test.z64"
            marker.write_bytes(b"archived build")
            archive.write_bytes(b"archived recording")
            run = subprocess.run([HERE / "record.sh", "normal", "--route", self.path, "--out", trial],
                                 env=dict(os.environ, CONTAINER_ENGINE="/bin/false"), capture_output=True, text=True)
            self.assertNotEqual(run.returncode, 0)
            self.assertIn("fresh trial", run.stderr)
            self.assertEqual(archive.read_bytes(), b"archived recording")
            self.assertEqual(marker.read_bytes(), b"archived build")
            self.assertEqual({p.name for p in trial.iterdir()}, {"normal.orc", "build"})

    def test_pack_rejects_mislabeled_run_and_keeps_legacy_encoding(self):
        result = self.pack(["--route", self.path], "0" * 64)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("recipe", result.stderr)
        self.assertFalse((self.root / "run.manifest.json").exists())
        result = self.pack([], "0" * 64)
        self.assertNotEqual(result.returncode, 0)
        for args, want in (([], (0, 0xFFFFFFFF, 0, 0)),
                           (["--level", "4", "--spawn", "2", "--input", "2-5:B"],
                            (1, 4, 2, zlib.crc32(b"2-5:B")))):
            result = self.pack(args)
            self.assertEqual(result.returncode, 0, result.stderr + result.stdout)
            data = (self.root / "run.orc").read_bytes()
            h = orc.decode(data)[0]
            self.assertEqual(tuple(h[k] for k in ("scenario", "level", "spawn", "input_crc")), want)
            self.assertEqual(data[38 * 4:48 * 4], bytes(40))
            self.assertFalse((self.root / "run.manifest.json").exists())


if __name__ == "__main__":
    unittest.main()
