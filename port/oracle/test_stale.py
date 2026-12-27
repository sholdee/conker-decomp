#!/usr/bin/env python3
"""Unit tests of stale.py and the STALE record (README.md, "Stale stack values"). Synthetic data only.
Run: python3 port/oracle/test_stale.py"""
import sys
import unittest
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import orc  # noqa: E402
import stale  # noqa: E402

TYPES = [orc.TYPES["u32"]]
HEAD = "# stale observer: reads %d rows %d checks %d mismatches %d unmatched %d\n# site offset cursor states ...\n"


def recording():
    """A recording: SITES, then the stream MSG (bytes 0-11), STATE (12-35), VALUE (36-47), STATE (48-71), END."""
    records = [(orc.SITES, 0, []), (orc.MSG, 3, [1, 2]), (orc.STATE, 3, [0, 0, 0, 5, 0]), (orc.VALUE, 3, [1, 0]),
               (orc.STATE, 3, [1, 1, 0, 6, 0]), (orc.END, 0, [2, 0])]
    return orc.encode({"frames_run": 2}, TYPES, records)


def rows(*items, mismatches=0, reads=None):
    lines = ["S 1 %d %d %d 3 80031618 1509ddac %s" % (offset, offset, states, data) for offset, states, data in items]
    n = len(items)
    return HEAD % (n if reads is None else reads, n, n, mismatches, 0) + "".join(line + "\n" for line in lines)


class StaleTest(unittest.TestCase):
    def test_add_places_each_record_at_its_stream_position(self):
        text = rows((12, 0, "be11929cbe7e75"), (36, 1, "03f824f0000000"), (72, 2, "00000000800317"))
        out, added, past = stale.add(recording(), stale.read_rows(text))
        self.assertEqual((added, past), (3, 0))
        h, _, records = orc.decode(out)
        self.assertEqual([orc.KINDS[k][0] for k, _, _ in records],
                         ["SITES", "MSG", "STALE", "STATE", "STALE", "VALUE", "STATE", "STALE", "END"])
        kind, thread, payload = records[2]
        self.assertEqual((thread, payload), (3, [1, 7, 0xBE11929C, 0xBE7E7500]))
        self.assertEqual(orc.payload_bytes(payload[2:], payload[1]).hex(), "be11929cbe7e75")
        # Nothing else changes: the strip gives the recording back byte for byte.
        self.assertEqual(stale.strip(out), (recording(), 3))
        # The stream that the packers compare with stream.bin leaves the host's records out.
        self.assertEqual([k for k, _, _ in records if k not in orc.HOST_KINDS],
                         [k for k, _, _ in orc.decode(recording())[2] if k not in orc.HOST_KINDS])

    def test_rows_past_the_end_are_left_out(self):
        out, added, past = stale.add(recording(), stale.read_rows(rows((12, 0, "00" * 7), (76, 2, "00" * 7))))
        self.assertEqual((added, past), (1, 1))

    def test_a_wrong_state_count_or_position_fails(self):
        with self.assertRaises(orc.FormatError):
            stale.add(recording(), stale.read_rows(rows((12, 1, "00" * 7))))
        with self.assertRaises(orc.FormatError):
            stale.add(recording(), stale.read_rows(rows((16, 1, "00" * 7))))
        out, _, _ = stale.add(recording(), stale.read_rows(rows((12, 0, "00" * 7))))
        with self.assertRaises(orc.FormatError):
            stale.add(out, [])

    def test_unsafe_observer_rows_are_refused(self):
        for text in (rows((12, 0, "00" * 7), mismatches=1), rows((12, 0, "00" * 7), reads=2),
                     rows((12, 0, "00" * 6)), rows((12, 0, "00" * 7)).replace(" 3 8003", " 4 8003"),
                     rows((36, 1, "00" * 7), (12, 0, "00" * 7))):
            with self.assertRaises(stale.RowsError):
                stale.read_rows(text)
        cursor = rows((12, 0, "00" * 7)).replace("S 1 12 12", "S 1 12 16")
        with self.assertRaises(stale.RowsError):
            stale.read_rows(cursor)

    def test_rope_byte_rows(self):
        # Site 2: one byte, with the observer's "# G" line that gives the rope's address.
        text = HEAD % (2, 2, 0, 0, 0) + ("S 2 12 12 0 3 800315c0 15124abc 00\n# G 2 800315c0 801a4800\n"
                                          "S 2 36 36 1 3 800315c0 15124abc 70\n# G 2 800315c0 8018d570\n")
        out, added, past = stale.add(recording(), stale.read_rows(text))
        self.assertEqual((added, past), (2, 0))
        payloads = [p for k, _, p in orc.decode(out)[2] if k == orc.STALE]
        self.assertEqual(payloads, [[2, 1, 0], [2, 1, 0x70000000]])
        self.assertEqual(stale.strip(out), (recording(), 2))
        with self.assertRaises(stale.RowsError):
            stale.read_rows(text.replace("S 2 12 12 0 3 800315c0 15124abc 00", "S 2 12 12 0 3 800315c0 15124abc 0000"))

    def test_capped_word_rows(self):
        # Site 3: the 4-byte word at 68($sp), with the observer's "# G" line that gives AvailableModes.
        text = HEAD % (2, 2, 0, 0, 0) + ("S 3 12 12 0 3 80031628 15122ac0 bed20a5d\n# G 3 80031628 00000016\n"
                                          "S 3 36 36 1 3 80031628 15122ac0 3f02a70b\n# G 3 80031628 01000012\n")
        out, added, past = stale.add(recording(), stale.read_rows(text))
        self.assertEqual((added, past), (2, 0))
        payloads = [p for k, _, p in orc.decode(out)[2] if k == orc.STALE]
        self.assertEqual(payloads, [[3, 4, 0xBED20A5D], [3, 4, 0x3F02A70B]])
        self.assertEqual(stale.strip(out), (recording(), 2))
        with self.assertRaises(stale.RowsError):
            stale.read_rows(text.replace("15122ac0 bed20a5d", "15122ac0 bed20a"))

    def test_pan_word_rows(self):
        # Site 4: the 4-byte word at 60($sp) of mp3_startTrackAt, with the "# G" line of the track id.
        text = HEAD % (2, 2, 0, 0, 0) + ("S 4 12 12 0 3 800315d8 1506bb98 bf673a91\n# G 4 800315d8 0000007d\n"
                                          "S 4 36 36 1 3 800315d8 1506bb98 bf2972f9\n# G 4 800315d8 0000007e\n")
        out, added, past = stale.add(recording(), stale.read_rows(text))
        self.assertEqual((added, past), (2, 0))
        payloads = [p for k, _, p in orc.decode(out)[2] if k == orc.STALE]
        self.assertEqual(payloads, [[4, 4, 0xBF673A91], [4, 4, 0xBF2972F9]])
        self.assertEqual(stale.strip(out), (recording(), 2))

    def test_drip_template_rows(self):
        # Site 5: subX, subZ and subY of the drip template of func_150B19E0, 3 bytes at 88($sp). A row
        # of another size is refused.
        text = HEAD % (2, 2, 2, 0, 0) + ("S 5 12 12 0 3 800315a0 150b1764 449689\n"
                                          "S 5 36 36 1 3 800315a0 150b1764 450c3c\n")
        out, added, past = stale.add(recording(), stale.read_rows(text))
        self.assertEqual((added, past), (2, 0))
        payloads = [p for k, _, p in orc.decode(out)[2] if k == orc.STALE]
        self.assertEqual(payloads, [[5, 3, 0x44968900], [5, 3, 0x450C3C00]])
        self.assertEqual(stale.strip(out), (recording(), 2))
        with self.assertRaises(stale.RowsError):
            stale.read_rows(text.replace("150b1764 449689", "150b1764 44968907"))

    def test_camera_probe_rows(self):
        # Site 6: character_type, drawtype, inwater and the word noshove of the wall probe of
        # camera_collide, 7 bytes at 120, 289 and 364($sp). A row of another size is refused.
        text = HEAD % (2, 2, 2, 0, 0) + ("S 6 12 12 0 3 800315a0 1512bc4c 00000000000000\n"
                                          "S 6 36 36 1 3 800315a0 1512bc4c 448400a0004e20\n")
        out, added, past = stale.add(recording(), stale.read_rows(text))
        self.assertEqual((added, past), (2, 0))
        payloads = [p for k, _, p in orc.decode(out)[2] if k == orc.STALE]
        self.assertEqual(payloads, [[6, 7, 0, 0], [6, 7, 0x448400A0, 0x004E2000]])
        self.assertEqual(stale.strip(out), (recording(), 2))
        with self.assertRaises(stale.RowsError):
            stale.read_rows(text.replace("448400a0004e20", "448400a0004e2000"))

    def test_swarm_sound_rows(self):
        # Site 8: the u16 sound field of a swarm actor's heap block, from swarm_spawnRing (with the "# G"
        # line of baseType) and swarm_spawnScattered. A row of another size is refused.
        text = HEAD % (2, 2, 0, 0, 0) + ("S 8 12 12 0 3 80031590 15183404 ddda\n# G 8 80031590 00000015\n"
                                          "S 8 36 36 1 3 800315a8 15183424 0000\n# G 8 800315a8 00000000\n")
        out, added, past = stale.add(recording(), stale.read_rows(text))
        self.assertEqual((added, past), (2, 0))
        payloads = [p for k, _, p in orc.decode(out)[2] if k == orc.STALE]
        self.assertEqual(payloads, [[8, 2, 0xDDDA0000], [8, 2, 0]])
        self.assertEqual(stale.strip(out), (recording(), 2))
        with self.assertRaises(stale.RowsError):
            stale.read_rows(text.replace("15183404 ddda", "15183404 ddda00"))

    def test_rope_sound_rows(self):
        # Site 9: the u16 soundHandle of a rope's heap block, which rope_create leaves unset. No "# G"
        # line. A row of another size is refused.
        text = HEAD % (1, 1, 1, 0, 0) + "S 9 12 12 0 3 800314a0 15156a1c ef16\n"
        out, added, past = stale.add(recording(), stale.read_rows(text))
        self.assertEqual((added, past), (1, 0))
        payloads = [p for k, _, p in orc.decode(out)[2] if k == orc.STALE]
        self.assertEqual(payloads, [[9, 2, 0xEF160000]])
        self.assertEqual(stale.strip(out), (recording(), 1))
        with self.assertRaises(stale.RowsError):
            stale.read_rows(text.replace("15156a1c ef16", "15156a1c ef1600"))

    def test_blood_strip_sound_rows(self):
        # Site 10: desc.sound, the u16 of a blood strip template that effect_spawnTaskPulse,
        # particle_attachBloodStrip, effect_attachBone8SegmentStrip or blood_attachMirroredStrips never writes. No "# G" line.
        # A row of another size is refused.
        text = HEAD % (1, 1, 1, 0, 0) + "S 10 12 12 0 3 800315f8 151aab00 0000\n"
        out, added, past = stale.add(recording(), stale.read_rows(text))
        self.assertEqual((added, past), (1, 0))
        payloads = [p for k, _, p in orc.decode(out)[2] if k == orc.STALE]
        self.assertEqual(payloads, [[10, 2, 0]])
        self.assertEqual(stale.strip(out), (recording(), 1))
        with self.assertRaises(stale.RowsError):
            stale.read_rows(text.replace("151aab00 0000", "151aab00 000000"))

    def test_stream_timer_rows(self):
        # Site 11: state.soundTimer, the u8 of a falling stream that effect_createFallingStream never
        # writes. No "# G" line. A row of another size is refused.
        text = HEAD % (1, 1, 1, 0, 0) + "S 11 12 12 0 3 80031568 150dc540 0c\n"
        out, added, past = stale.add(recording(), stale.read_rows(text))
        self.assertEqual((added, past), (1, 0))
        payloads = [p for k, _, p in orc.decode(out)[2] if k == orc.STALE]
        self.assertEqual(payloads, [[11, 1, 0x0C000000]])
        self.assertEqual(stale.strip(out), (recording(), 1))
        with self.assertRaises(stale.RowsError):
            stale.read_rows(text.replace("150dc540 0c", "150dc540 0c00"))

    def test_spawn_type_rows(self):
        # Site 12: the type of actor_startSpawnCutscene when player_getSpawnPoint did not write it. A
        # "# G" line (the address that the call wrote, 0 for none). A row of another size is refused.
        text = HEAD % (1, 1, 1, 0, 0) + "S 12 12 12 0 3 80031778 15008094 3eb1b6cd\n# G 12 80031778 00000000\n"
        out, added, past = stale.add(recording(), stale.read_rows(text))
        self.assertEqual((added, past), (1, 0))
        payloads = [p for k, _, p in orc.decode(out)[2] if k == orc.STALE]
        self.assertEqual(payloads, [[12, 4, 0x3EB1B6CD]])
        self.assertEqual(stale.strip(out), (recording(), 1))
        with self.assertRaises(stale.RowsError):
            stale.read_rows(text.replace("15008094 3eb1b6cd", "15008094 3eb1b6"))

    def test_path_after_rows(self):
        # Site 13: the afterBestDist of sound_computePathPanVolume when its loop did not set it. A "# G"
        # line (path << 16 | count << 8 | best - 1). A row of another size is refused.
        text = HEAD % (1, 1, 1, 0, 0) + "S 13 12 12 0 3 800315b0 100117bc 000017e7\n# G 13 800315b0 001a0907\n"
        out, added, past = stale.add(recording(), stale.read_rows(text))
        self.assertEqual((added, past), (1, 0))
        payloads = [p for k, _, p in orc.decode(out)[2] if k == orc.STALE]
        self.assertEqual(payloads, [[13, 4, 0x17E7]])
        self.assertEqual(stale.strip(out), (recording(), 1))
        with self.assertRaises(stale.RowsError):
            stale.read_rows(text.replace("100117bc 000017e7", "100117bc 0017e7"))

    def test_seq34_pan_rows(self):
        # Site 14: the pan of music_updateSeq34 when sound_getPanVolumeAt did not write it. A "# G" line
        # (the state, the word at 96($sp)). A row of another size is refused.
        text = HEAD % (1, 1, 1, 0, 0) + "S 14 12 12 0 3 80031680 1000d66c 0000000a\n# G 14 80031680 00000080\n"
        out, added, past = stale.add(recording(), stale.read_rows(text))
        self.assertEqual((added, past), (1, 0))
        payloads = [p for k, _, p in orc.decode(out)[2] if k == orc.STALE]
        self.assertEqual(payloads, [[14, 4, 0x0A]])
        self.assertEqual(stale.strip(out), (recording(), 1))
        with self.assertRaises(stale.RowsError):
            stale.read_rows(text.replace("1000d66c 0000000a", "1000d66c 00000a"))

    def test_billboard_fraction_rows(self):
        # Site 15: subX, subZ and subY of the billboard template of particle_spawnFallingParticle (a
        # "# G" line, kind << 16 | velY) and of particle_spawnWakePuff, 3 bytes. A row of another size is refused.
        text = HEAD % (2, 2, 2, 0, 0) + ("S 15 12 12 0 3 80031590 151b9dd4 151b99\n# G 15 80031590 00010050\n"
                                          "S 15 36 36 1 3 80031598 15054498 000001\n")
        out, added, past = stale.add(recording(), stale.read_rows(text))
        self.assertEqual((added, past), (2, 0))
        payloads = [p for k, _, p in orc.decode(out)[2] if k == orc.STALE]
        self.assertEqual(payloads, [[15, 3, 0x151B9900], [15, 3, 0x00000100]])
        self.assertEqual(stale.strip(out), (recording(), 2))
        with self.assertRaises(stale.RowsError):
            stale.read_rows(text.replace("151b9dd4 151b99", "151b9dd4 151b9900"))

    def test_spawn_flag_rows(self):
        # Site 16: spawnFlag of particle_updateActorEmitter at the call of particle_pickPaletteTexture,
        # 1 byte, with a "# G" line (the emitter). A row of another size is refused.
        text = HEAD % (2, 2, 2, 0, 0) + ("S 16 12 12 0 3 80031570 15167178 87\n# G 16 80031570 801828f0\n"
                                          "S 16 36 36 1 3 80031570 15167178 09\n# G 16 80031570 801828f0\n")
        out, added, past = stale.add(recording(), stale.read_rows(text))
        self.assertEqual((added, past), (2, 0))
        payloads = [p for k, _, p in orc.decode(out)[2] if k == orc.STALE]
        self.assertEqual(payloads, [[16, 1, 0x87000000], [16, 1, 0x09000000]])
        self.assertEqual(stale.strip(out), (recording(), 2))
        with self.assertRaises(stale.RowsError):
            stale.read_rows(text.replace("15167178 87", "15167178 8700"))

    def test_wobble_flag_rows(self):
        # Site 17: the flags of the SteamWobble of particle_spawnAreaSprites (165($sp)) and
        # particle_spawnAreaLargeSprites (157($sp)) at the memcpy into each particle, 1 byte. A row of another size,
        # such as the 4 bytes of the measuring pass, is refused.
        text = HEAD % (2, 2, 2, 0, 0) + ("S 17 12 12 0 3 80031668 15013d24 62\n"
                                          "S 17 36 36 1 3 80031670 15013d24 31\n")
        out, added, past = stale.add(recording(), stale.read_rows(text))
        self.assertEqual((added, past), (2, 0))
        payloads = [p for k, _, p in orc.decode(out)[2] if k == orc.STALE]
        self.assertEqual(payloads, [[17, 1, 0x62000000], [17, 1, 0x31000000]])
        self.assertEqual(stale.strip(out), (recording(), 2))
        with self.assertRaises(stale.RowsError):
            stale.read_rows(text.replace("15013d24 62", "15013d24 00620405"))

    def test_floor_other_mode_rows(self):
        # Site 19: othermodeH (132($sp)) then othermodeL (128($sp)) of particle_drawFloorSprite when
        # the cycle type is already current, 8 bytes in N64 memory order. A row of another size is refused.
        text = HEAD % (2, 2, 0, 0, 0) + ("S 19 12 12 0 3 800315d0 151678b8 0000000000504dd8\n# G 19 800315d0 00000001\n"
                                          "S 19 36 36 1 3 800315d0 151678b8 001000000c184b50\n# G 19 800315d0 00000004\n")
        out, added, past = stale.add(recording(), stale.read_rows(text))
        self.assertEqual((added, past), (2, 0))
        payloads = [p for k, _, p in orc.decode(out)[2] if k == orc.STALE]
        self.assertEqual(payloads, [[19, 8, 0x00000000, 0x00504DD8], [19, 8, 0x00100000, 0x0C184B50]])
        self.assertEqual(stale.strip(out), (recording(), 2))
        with self.assertRaises(stale.RowsError):
            stale.read_rows(text.replace("151678b8 0000000000504dd8", "151678b8 00504dd8"))
        # There is no site 18: the fade sprite cycleType is a constant edit.
        with self.assertRaises(stale.RowsError):
            stale.read_rows(HEAD % (1, 1, 0, 0, 0) + "S 18 12 12 0 3 80031480 1502604c 00\n")

    def test_quad_anchor_rows(self):
        # Site 20: the 6 bytes of gActorQuadAnchor (x, y, z) at the first model_placeActorQuadAnchor
        # after model_allocActorQuadVtx stored a view pointer over them, in N64 memory order; "# G" is gScreenLayout.
        # A row of another size is refused.
        text = HEAD % (2, 2, 0, 0, 0) + ("S 20 12 12 0 3 80031590 15036a48 8027a1e00000\n# G 20 80031590 00000001\n"
                                          "S 20 36 36 1 3 80031590 15036a48 80279c408028\n# G 20 80031590 00000003\n")
        out, added, past = stale.add(recording(), stale.read_rows(text))
        self.assertEqual((added, past), (2, 0))
        payloads = [p for k, _, p in orc.decode(out)[2] if k == orc.STALE]
        self.assertEqual(payloads, [[20, 6, 0x8027A1E0, 0x00000000], [20, 6, 0x80279C40, 0x80280000]])
        self.assertEqual(stale.strip(out), (recording(), 2))
        with self.assertRaises(stale.RowsError):
            stale.read_rows(text.replace("15036a48 8027a1e00000", "15036a48 8027a1e0"))

    def test_beam_sound_rows(self):
        # Site 21: the unset soundHandle2 of effect_spawnActorBeam, the
        # u16 at 298($sp), at the memcpy into the particle, 2 bytes. A row of another size is refused.
        text = HEAD % (2, 2, 2, 0, 0) + ("S 21 12 12 0 3 80031428 1509d278 00ff\n"
                                          "S 21 36 36 1 3 80031428 1509d278 00ff\n")
        out, added, past = stale.add(recording(), stale.read_rows(text))
        self.assertEqual((added, past), (2, 0))
        payloads = [p for k, _, p in orc.decode(out)[2] if k == orc.STALE]
        self.assertEqual(payloads, [[21, 2, 0x00FF0000], [21, 2, 0x00FF0000]])
        self.assertEqual(stale.strip(out), (recording(), 2))
        with self.assertRaises(stale.RowsError):
            stale.read_rows(text.replace("1509d278 00ff", "1509d278 00ff00"))

    def test_the_reader_checks_stale_records(self):
        good = (orc.STALE, 3, [1, 7, 0, 0])
        orc.check_record(*good[::2], 1)
        with self.assertRaises(orc.FormatError):
            orc.check_record(orc.STALE, [1, 9, 0, 0], 1)
        data = orc.encode({}, TYPES, [good, (orc.END, 0, [0, 0])])
        self.assertEqual(orc.decode(data)[2][0], good)
        with self.assertRaises(orc.FormatError):
            orc.decode(orc.encode({}, TYPES, [(orc.STALE, 4, [1, 7, 0, 0]), (orc.END, 0, [0, 0])]))
        # The test ROM's replay never reads a STALE record.
        self.assertEqual(orc.input_words([good]), [])


if __name__ == "__main__":
    unittest.main()
