"""Check the bounded no-recording boot and its failure diagnostics."""
import io
import tempfile
import unittest
from contextlib import redirect_stdout
from pathlib import Path
from unittest.mock import patch

import romdata_boot_check as boot

ASAN_52 = """==1==ERROR: AddressSanitizer: global-buffer-overflow on address 0x809e349c
0x809e349c is located 0 bytes after global variable 'gParticleSlotResources' defined in 'x.c' (0x809e3460)
SUMMARY: AddressSanitizer: global-buffer-overflow /a/romdma.c:181 in rom_copyUncached
"""
ASAN_OTHER = ASAN_52.replace("gParticleSlotResources", "gSomethingElse")
UBSAN = "x.c:12:5: runtime error: shift exponent 40 is too large\nSUMMARY: UndefinedBehaviorSanitizer: undefined-behavior x.c:12:5\n"
STUB = "conker: ROM: 0x4000000 bytes\nconker: trap stub: anim_buildBoneMatrices\n"
CODETREE_STUB = "conker: trap stub: func_150183D0\n"
COMPLETE = "conker: completed 2403 logic frames without a recording\n"
# The stop of the Debug builds before the dead loads of bonematrices.c were skipped: a read of a dead stack frame in
# be64 (closed)
ASAN_STACK ="""==5==ERROR: AddressSanitizer: stack-use-after-return on address 0xea8ba921 at pc 0x0891be21 bp 0xeb63e518 sp 0xeb63e508
SUMMARY: AddressSanitizer: stack-use-after-return /a/port/src/asm/bonematrices.c:173 in be64
"""
# A named stop: a decode that takes bits from frame data that the loader did not load. No run
# reaches it now
FRAME_CHECK = ("conker: check: anim_buildBoneMatrices: channel 0 takes 12 bits of frame data that actor_loadAnimFrames"
               " did not load (frameRom 0x00000001, frame size 0): the N64 reads an old stack frame there\n")
# The stop before mp3imdctlong.s had its C version
OLD_LONG_STUB = "conker: trap stub: mp3_imdctLong\n"
# The stop before mp3huffman.s and mp3imdctshort.s had their C versions
OLD_MP3_STUB = "conker: trap stub: mp3_getBits\n"
OLD_SHORT_STUB = "conker: trap stub: mp3_imdctShort\n"
# The stop before col of shadow_renderSilhouette had its fourth word (closed)
OLD_COL_CHECK = ("conker: check: actor_emitModel: shadow_renderSilhouette passes col[3], and actor_getDrawColours reads"
                 " colour[3] past it\n")
# The stop before the audio bank's data had a converter rule (closed)
OLD_BANK_CHECK = ("conker: check: audio_updateBanks: bank data: a DMA of 0x180 bytes from ROM 0x29ECAA8 (bank 0x17 file 1"
             " +0x3CD70) has no converter rule\n")
# The stop before verts had its 32nd entry (closed)
OLD_CHECK = ("conker: check: collision_addDlTris: G_VTX 15 of display list 0x80135980 loads 32 vertices; verts[] has 31"
             "\n")
# The stop of the Release builds before collision_getTriHeightAt had its C version
OLD_STUB = "conker: trap stub: collision_getTriHeightAt\n"
OTHER_STUB = "conker: trap stub: collision_gatherActorGroundTris\n"
# An old stop, which the N64 layout of the bank loader's variables closed (port/include/port/banklayout.h)
ASAN_63 = """==1==ERROR: AddressSanitizer: global-buffer-overflow on address 0x80a2f950
0x80a2f950 is located 15 bytes after global variable 'gBankListsReady' defined in 'audiomgr.c:170:11' (0x80a2f940) of size 1
SUMMARY: AddressSanitizer: global-buffer-overflow /a/audiomgr.c:875 in audio_updateBanks
"""
# An old stop, which the N64 layout of the .bss of hand-written assembly closed
ASAN_62 = ASAN_63.replace("gBankListsReady", "gCullFarZ")
FAULT = "conker: segmentation fault at 0x00000000 (instruction 0x00000000)\n"


class StopTest(unittest.TestCase):
    def test_reasons(self):
        self.assertEqual(boot.stop_reason(ASAN_52), "AddressSanitizer global-buffer-overflow after gParticleSlotResources")
        self.assertEqual(boot.stop_reason(STUB), "trap stub anim_buildBoneMatrices")
        self.assertEqual(boot.stop_reason(ASAN_63), "AddressSanitizer global-buffer-overflow after gBankListsReady")
        self.assertEqual(boot.stop_reason(FAULT), "fault: segmentation fault at 0x00000000")
        self.assertIn("shift exponent", boot.stop_reason(UBSAN))
        self.assertEqual(boot.stop_reason(CODETREE_STUB), "trap stub func_150183D0")
        self.assertEqual(boot.stop_reason(ASAN_STACK), "AddressSanitizer stack-use-after-return")
        self.assertEqual(boot.stop_reason(FRAME_CHECK), "check anim_buildBoneMatrices")
        self.assertEqual(boot.stop_reason(OLD_LONG_STUB), "trap stub mp3_imdctLong")
        self.assertEqual(boot.stop_reason(OLD_MP3_STUB), "trap stub mp3_getBits")
        self.assertEqual(boot.stop_reason(OLD_COL_CHECK), "check actor_emitModel")
        self.assertEqual(boot.stop_reason(OLD_BANK_CHECK), "check audio_updateBanks")
        self.assertEqual(boot.stop_reason(OLD_CHECK), "check collision_addDlTris")
        self.assertEqual(boot.stop_reason("conker: ROM: 0x4000000 bytes\n"), "no stop")

    def test_exact_frame_count_and_clean_exit(self):
        self.assertIsNone(boot.check_stop(0, COMPLETE))
        for out in ("", COMPLETE.replace("2403", "2402"), COMPLETE.replace("2403", "2404"),
                    "conker: oracle: 2403 STATE records, 5 equal VALUE reads\n"):
            with self.subTest(out=out):
                self.assertIsNotNone(boot.check_stop(0, out))
        for code in (1, -11):
            self.assertIsNotNone(boot.check_stop(code, COMPLETE))

    def test_other_stops_fail_even_with_a_completion_message(self):
        for out in (ASAN_52, ASAN_62, ASAN_63, ASAN_OTHER, ASAN_STACK, UBSAN, "AddressSanitizer:DEADLYSIGNAL\n",
                    "x.c:7: runtime error: overflow\n",
                    STUB, OLD_STUB, OTHER_STUB, OLD_CHECK, OLD_BANK_CHECK, OLD_COL_CHECK, OLD_MP3_STUB, OLD_SHORT_STUB,
                    OLD_LONG_STUB, FRAME_CHECK, CODETREE_STUB, "conker: trap stub: collision_findLedge\n",
                    "conker: trap stub: shadow_projectPropFaces\n", FAULT):
            with self.subTest(out=out):
                self.assertIsNotNone(boot.check_stop(0, COMPLETE + out))

    def test_a_missing_bank_record_fails(self):
        line = "conker: audio_fetchBank: no free bank record for ROM reference 0x5369B79F, so the sound waits\n"
        self.assertIn("bank record", boot.check_stop(0, line + COMPLETE) or "")

    def test_bounded_run_requires_unchanged_objects_and_the_extract_sample(self):
        sample = "conker: ROM data sample: testWord width 2 bytes bf00ffff\n"
        intact = "conker: ROM data check: 0 of 296 read-only objects changed after loading\n"
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            asm = root / "conker" / "asm" / "data" / "sample.s"
            asm.parent.mkdir(parents=True)
            asm.write_text("glabel testWord\n/* 0 0 00BFFFFF */\n")
            with (patch.object(boot, "REPO", root), patch.object(boot.subprocess, "run") as run,
                  patch.dict(boot.os.environ, CONKER_PORT_ROM=str(asm), PORT_ORACLE_REPLAY="ambient.orc",
                             PORT_ORACLE_AV_OUT="ambient.nvo", PORT_LIVE_PAD_FD="7", PORT_LIVE_RDP_FD="8",
                             PORT_LIVE_AUDIO_FD="9", PORT_LIVE_VIDEO_FD="10", PORT_LIVE_STATE="ambient.state",
                             PORT_REALTIME="1", PORT_PICTURE="1", PORT_AUDIO_MIXER="1", PORT_HEAPCHECK="1"),
                  patch.object(boot.sys, "argv", ["romdata_boot_check.py", "conker", "GNU-Release"]),
                  redirect_stdout(io.StringIO())):
                run.return_value.returncode = 0
                for output, expected in ((sample + intact, 0), (intact, 1), (sample, 1),
                                         (sample + intact.replace("0 of", "1 of"), 1),
                                         (sample.replace("bf00ffff", "00bfffff") + intact, 1)):
                    with self.subTest(output=output):
                        run.return_value.stderr = COMPLETE + output
                        self.assertEqual(boot.main(), expected)
                env = run.call_args.kwargs["env"]
                self.assertEqual(env["PORT_ORACLE_FRAMES"], "2403")
                self.assertEqual(env["PORT_HEAPCHECK"], "1")
                for option in ("PORT_ORACLE_REPLAY", "PORT_ORACLE_AV_OUT", "PORT_LIVE_PAD_FD", "PORT_LIVE_RDP_FD",
                               "PORT_LIVE_AUDIO_FD", "PORT_LIVE_VIDEO_FD", "PORT_LIVE_STATE", "PORT_REALTIME",
                               "PORT_PICTURE", "PORT_AUDIO_MIXER"):
                    self.assertFalse(option in env, f"inherited {option}")

    def test_boot_uses_only_the_us_extract(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            region = root / "conker" / "asm" / "eu" / "data" / "sample.s"
            region.parent.mkdir(parents=True)
            region.write_text("glabel testWord\n/* 0 0 00BFFFFF */\n")
            us = root / "conker" / "asm" / "data" / "unrelated.s"
            us.parent.mkdir(parents=True)
            us.write_text("glabel otherWord\n/* 0 0 00000000 */\n")
            with (patch.object(boot, "REPO", root), patch.object(boot.subprocess, "run") as run,
                  patch.dict(boot.os.environ, CONKER_PORT_ROM=str(region)),
                  patch.object(boot.sys, "argv", ["romdata_boot_check.py", "conker", "GNU-Release"])):
                run.return_value.returncode = 0
                run.return_value.stderr = (COMPLETE + "conker: ROM data sample: testWord width 2 bytes bf00ffff\n"
                                           "conker: ROM data check: 0 of 296 read-only objects changed after loading\n")
                with self.subTest("US extract exists without the sample"), redirect_stdout(io.StringIO()):
                    self.assertEqual(boot.main(), 1)
                us.unlink()
                with self.subTest("only European data exists"), redirect_stdout(io.StringIO()) as out:
                    self.assertEqual(boot.main(), 0)
                    self.assertIn("Not compared", out.getvalue())


if __name__ == "__main__":
    unittest.main()
