import hashlib
import json
from pathlib import Path
import struct
import tempfile
import unittest

import orc
from story_movie import Snapshot, collect_intervals, raw_stream_sha256, verify_observed, verify_run


class MovieIntervalTests(unittest.TestCase):
    def sample(self, callback, *, level=29, frontend=0, multiplayer=0, slots=(1, 0)):
        return Snapshot(callback, level, 200, frontend, multiplayer, slots, (3, 0), 1, 1)

    def test_story_in_menu_map_uses_mode_at_load(self):
        states = [self.sample(4, frontend=3), self.sample(5)]
        events = [('load', 10, 0, 4, 29, 29, 1, 0, 0),
                  ('finish', 12, 1, 5, 29, 0, 1, 0, 15),
                  ('load', 13, 1, 5, 29, 29, 3, 0, 0)]
        first, second = collect_intervals(events, states)
        self.assertEqual((first['context'], first['end_kind']), ('menu', 'skip'))
        self.assertEqual((second['context'], second['end_kind']), ('story', 'open'))

    def test_boot_and_multiplayer_are_separate_uses(self):
        states = [self.sample(4, level=33, frontend=1), self.sample(5, multiplayer=1)]
        events = [('load', 10, 0, 4, 33, 33, 1, 0, 0),
                  ('finish', 12, 1, 5, 33, 0, 1, 0, 16),
                  ('load', 13, 1, 5, 29, 29, 3, 0, 0)]
        boot, multiplayer = collect_intervals(events, states)
        self.assertEqual(boot['context'], 'boot')
        self.assertEqual(multiplayer['context'], 'multiplayer')

    def test_slot_replacement_preserves_nested_slot_and_handoff(self):
        states = [self.sample(4, slots=(1, 1)), self.sample(5, slots=(1, 0)),
                  self.sample(6, slots=(0, 0))]
        events = [('load', 10, 0, 4, 29, 29, 1, 0, 0),
                  ('load', 10, 0, 4, 37, 37, 1, 1, 0),
                  ('load', 11, 1, 5, 29, 29, 2, 0, 0),
                  ('finish', 12, 1, 5, 29, 0, 1, 1, 16),
                  ('finish', 13, 2, 6, 29, 0, 2, 0, 16)]
        previous, nested, next_scene = collect_intervals(events, states)
        self.assertEqual(previous['end_kind'], 'replaced')
        self.assertEqual(previous['end']['at'], next_scene['start']['at'])
        self.assertEqual((nested['file'], nested['start']['level']), ([37, 1], 29))
        self.assertEqual((nested['slot'], nested['end_kind']), (1, 'natural'))
        self.assertEqual(nested['end']['slots'], [[1, 3], [0, 0]])

    def test_missing_load_or_wrong_sequence_fails(self):
        state = self.sample(4, slots=(0, 0))
        events = [('load', 10, 0, 4, 29, 29, 3, 0, 0),
                  ('finish', 10, 0, 4, 29, 0, 3, 0, 16)]
        scene, = collect_intervals(events, [state])
        self.assertEqual(scene['start']['at'], scene['end']['at'])
        with self.assertRaisesRegex(ValueError, 'unmatched finish'):
            collect_intervals(events[1:], [state])
        with self.assertRaisesRegex(ValueError, 'unmatched finish'):
            collect_intervals([events[0], (*events[1][:6], 4, 0, 16)], [state])

    def test_missing_final_load_is_detected(self):
        states = [self.sample(4), self.sample(5, slots=(1, 1))]
        events = [('load', 10, 0, 4, 29, 29, 3, 0, 0)]
        with self.assertRaisesRegex(ValueError, 'slot 1'):
            collect_intervals(events, states)

    def test_map_change_clears_slot_without_a_finish_broadcast(self):
        states = [self.sample(4), self.sample(5, level=24, slots=(0, 0))]
        scene, = collect_intervals([('load', 10, 0, 4, 29, 29, 3, 0, 0)], states)
        self.assertEqual(scene['end_kind'], 'cleared')
        self.assertEqual(scene['end']['at'], [None, 1, 5])
        self.assertEqual(scene['end']['level'], 24)

    def test_unknown_finish_reason_is_rejected(self):
        states = [self.sample(4, slots=(0, 0))]
        events = [('load', 10, 0, 4, 29, 29, 3, 0, 0),
                  ('finish', 10, 0, 4, 29, 0, 3, 0, 17)]
        with self.assertRaisesRegex(ValueError, 'unknown finish reason'):
            collect_intervals(events, states)


class MovieEvidenceTests(unittest.TestCase):
    def setUp(self):
        scratch = tempfile.TemporaryDirectory()
        self.addCleanup(scratch.cleanup)
        self.first, self.second = [Path(scratch.name, name) for name in ('first', 'second')]
        self.ids = ['a' * 64, 'b' * 64]
        self.image = 'c' * 64
        self.evidence = dict(stream_sha256='d' * 64, final_eeprom_sha256='e' * 64, events_sha256='f' * 64)
        for directory, identity in zip((self.first, self.second), self.ids):
            directory.mkdir()
            (directory / 'launch-id').write_text(identity)

    def test_legacy_engine_ids_must_be_pinned_and_distinct(self):
        self.assertEqual(verify_observed((self.first, self.second), self.image, self.evidence, self.ids), self.ids)
        (self.second / 'launch-id').write_text(self.ids[0])
        with self.assertRaisesRegex(ValueError, 'same container'):
            verify_observed((self.first, self.second), self.image, self.evidence, self.ids)
        (self.second / 'launch-id').write_text('0' * 64)
        with self.assertRaisesRegex(ValueError, 'launch identity'):
            verify_observed((self.first, self.second), self.image, self.evidence, self.ids)

    def test_fresh_receipts_bind_image_and_artifacts(self):
        for directory, identity in zip((self.first, self.second), self.ids):
            (directory / 'launch.json').write_text(json.dumps(dict(
                version=1, container_id=identity, image_id=self.image, **self.evidence)))
        self.assertEqual(verify_observed((self.first, self.second), self.image, self.evidence), self.ids)
        with self.assertRaisesRegex(ValueError, 'launch identity'):
            verify_observed((self.first, self.second), '0' * 64, self.evidence)

    def test_raw_digest_restores_count_site_and_covers_non_input_records(self):
        records = [(orc.SITES, 0, [1, 2, 3, 4]), (orc.COUNT, 3, [0, 15]), (orc.TICKS, 0, [27]),
                   (orc.END, 0, [1, 0])]
        raw = struct.pack('<5I', 3 << 24 | 2 << 8 | orc.COUNT, 4, 15, 1 << 8 | orc.TICKS, 27)
        self.assertEqual(raw_stream_sha256(records), hashlib.sha256(raw).hexdigest())

    def test_run_rejects_changed_recipe_raw_stream_and_eeprom(self):
        raw, eeprom = self.first / 'stream.bin', self.first / 'final.eep'
        raw.write_bytes(b'raw')
        eeprom.write_bytes(b'\xff' * 2048)
        expected = dict(status=0, recipe_sha256='0' * 64, frames_run=5, movie_polls=20)
        evidence = dict(stream_sha256=hashlib.sha256(raw.read_bytes()).hexdigest(),
                        final_eeprom_sha256=hashlib.sha256(eeprom.read_bytes()).hexdigest())
        record = dict(expected, movie_end_reason='limit', stream_sha256=evidence['stream_sha256'], bytes=3)
        info = self.first / 'run.json'
        info.write_text(json.dumps(record))
        verify_run(self.first, expected, 'limit', evidence)
        info.write_text(json.dumps(dict(record, recipe_sha256='1' * 64)))
        with self.assertRaisesRegex(ValueError, 'recipe_sha256'):
            verify_run(self.first, expected, 'limit', evidence)
        info.write_text(json.dumps(record))
        raw.write_bytes(b'bad')
        with self.assertRaisesRegex(ValueError, 'raw game stream'):
            verify_run(self.first, expected, 'limit', evidence)
        raw.write_bytes(b'raw')
        eeprom.write_bytes(b'\xfe' + b'\xff' * 2047)
        with self.assertRaisesRegex(ValueError, 'final EEPROM'):
            verify_run(self.first, expected, 'limit', evidence)
