import json
from pathlib import Path
import tempfile
import unittest

from story_original import collect_intervals, compare_case, verify_launches


class StoryOriginalTests(unittest.TestCase):
    def setUp(self):
        # Each STATE holds callback, runtime map, task, then the state and time for each slot.
        self.states = [(3, 4, 141, 0, 0, 0, 0), (4, 4, 141, 0, 0, 1, 2),
                       (5, 4, 141, 0, 0, 1, 2), (6, 4, 141, 0, 0, 1, 5)]
        self.events = [('load', 12, 1, 4, 37, 37, 7, 1, 0),
                       ('finish', 18, 2, 5, 4, 0, 7, 1, 16),
                       ('load', 19, 2, 5, 4, 4, 3, 1, 0)]

    def test_generic_file_and_immediate_handoff(self):
        intervals = collect_intervals(self.events, self.states, 0)
        self.assertEqual(intervals[0]['file'], [37, 7])
        self.assertEqual(intervals[0]['level'], 4)
        self.assertEqual(intervals[0]['slot'], 1)
        self.assertEqual(intervals[0]['finish'], [18, 2, 5])
        self.assertEqual(intervals[1]['file'], [4, 3])
        self.assertIsNone(intervals[1]['finish'])

    def test_skip_is_never_a_natural_finish(self):
        self.events[1] = (*self.events[1][:-1], 15)
        with self.assertRaisesRegex(ValueError, 'skipped.*37/7'):
            collect_intervals(self.events, self.states, 0)

    def test_wrong_slot_or_missing_finish(self):
        self.events[1] = (*self.events[1][:-2], 0, 16)
        with self.assertRaisesRegex(ValueError, 'slot'):
            collect_intervals(self.events, self.states, 0)
        with self.assertRaisesRegex(ValueError, 'already playing'):
            collect_intervals(self.events[::2], self.states, 0)

    def test_truncated_handoff_with_matching_last_field(self):
        complete = collect_intervals(self.events, self.states, 0)
        clipped = complete[:1]
        with self.assertRaisesRegex(ValueError, 'natural finishes or handoffs'):
            compare_case({'fields': 23, 'intervals': complete}, {'fields': 23, 'intervals': clipped})

    def test_zero_track_load_and_finish_in_one_update(self):
        events = [('load', 10, 0, 4, 28, 28, 1, 0, 0), ('finish', 10, 0, 4, 28, 0, 1, 0, 16)]
        idle = [(4, 28, 141, 0, 0, 0, 0)]
        scene, = collect_intervals(events, idle, 0)
        self.assertEqual((scene['start'], scene['finish'], scene['after']), ([10, 0, 4], [10, 0, 4], [28, 141, 0, 0]))
        with self.assertRaisesRegex(ValueError, 'active STATE'):
            collect_intervals(events[:1], idle, 0)
        with self.assertRaisesRegex(ValueError, 'skipped file'):
            collect_intervals([events[0], (*events[1][:-1], 15)], idle, 0)

    def test_same_update_missing_successor(self):
        with self.assertRaisesRegex(ValueError, 'missing load'):
            collect_intervals(self.events[:2], self.states, 0)


class StoryLaunchTests(unittest.TestCase):
    def setUp(self):
        scratch = tempfile.TemporaryDirectory()
        self.addCleanup(scratch.cleanup)
        self.files = [Path(scratch.name, role, 'normal.orc') for role in ('first', 'repeat', 'control')]
        self.images = {'observed': 'a' * 64, 'ordinary': 'b' * 64}
        self.digest = 'c' * 64
        for i, recording in enumerate(self.files):
            self.write_receipt(recording, str(i) * 64, self.images['ordinary' if i == 2 else 'observed'])

    def write_receipt(self, recording, container, image):
        run = recording.parent / 'runs' / recording.stem
        run.mkdir(parents=True, exist_ok=True)
        (run / 'container.id').write_text(container)
        (run / 'launch.json').write_text(json.dumps({'version': 1, 'container_id': container,
                                                     'image_id': image, 'orc_sha256': self.digest}))

    def check(self):
        verify_launches(self.files[:2], self.files[2], self.digest, self.images)

    def test_three_receipts_or_missing_control(self):
        self.check()
        (self.files[2].parent / 'runs/normal/launch.json').unlink()
        with self.assertRaisesRegex(ValueError, 'missing launch receipt'):
            self.check()

    def test_roles_require_different_images(self):
        self.images['ordinary'] = self.images['observed']
        with self.assertRaisesRegex(ValueError, 'different images'):
            self.check()

    def test_copied_observed_runs(self):
        self.write_receipt(self.files[1], '0' * 64, self.images['observed'])
        with self.assertRaisesRegex(ValueError, 'same container'):
            self.check()

    def test_observer_as_control_and_wrong_orc(self):
        self.write_receipt(self.files[2], '2' * 64, self.images['observed'])
        with self.assertRaisesRegex(ValueError, 'launch identity'):
            self.check()
        self.write_receipt(self.files[2], '2' * 64, self.images['ordinary'])
        self.digest = 'd' * 64
        with self.assertRaisesRegex(ValueError, 'launch identity'):
            self.check()
