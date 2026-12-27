"""Exercise the play log comparison without a display."""
from pathlib import Path
import tempfile
import unittest

from interpolation_play import LatePictures, MAX_ENTERING, motion, play_reads
from rt64compare import READ


def present(task, weight=1, image=1):
    return (f"Conker present task={task} weight={weight} scratch={int(weight < 1)} "
            f"gpu={image:016x} black={int(image == 0)}")


class PlayLog(unittest.TestCase):
    def setUp(self):
        self.control = [present(task) for task in range(1, 5)]
        self.lines = [
            "group-cut task=11 view=0 reason=level",
            "Conker latch task=1 submission=11 visible=1", present(1),
            "Conker pose task=2 weight=0.5 camera id=1 axis=1 1 2 3 turn=0.5 deg=2",
            "Conker pose task=2 weight=0.5 actor id=2 axis=0 4 3 2",
            present(2, 0.5, 2), present(2),
            "Conker resize task=3", present(3),
            "Conker latch task=4 submission=14 visible=1",
        ]

    def test_visible_destinations(self):
        result = motion(self.lines + ["group-cut task=14 view=0 reason=lens", present(4),
                                      "group-cut task=15 view=all reason=black",
                                      "Conker latch task=5 submission=15 visible=0",
                                      "group-cut task=16 view=0 reason=level",
                                      "Conker unlatched submission=16"], self.control)
        self.assertEqual(result, {"originals": 4, "actor": 1, "camera": 1, "cuts": 2, "resize": 1, "entering": []})

    def test_camera_eye_and_turn(self):
        # A camera line gives its eye and its turn. The eye lies between its
        # ends, and over the shown pictures of a task the turn goes forward.
        def run(poses, samples):
            lines = list(self.lines)
            at = lines.index("Conker pose task=2 weight=0.5 camera id=1 axis=1 1 2 3 turn=0.5 deg=2")
            lines[at:at + 1] = poses
            lines[lines.index(present(2, 0.5, 2)):lines.index(present(2, 0.5, 2)) + 1] = samples
            return motion(lines + ["group-cut task=14 view=0 reason=lens", present(4)], self.control)
        samples = [present(2, 0.25, 3), present(2, 0.5, 2)]
        pose = "Conker pose task=2 weight={} camera id=1 axis=1 {} turn={} deg={}"
        forward = [pose.format(0.25, "1 1.5 3", 0.25, 2), pose.format(0.5, "1 2 3", 0.5, 2)]
        self.assertEqual(run(forward, samples)["camera"], 1)
        with self.assertRaisesRegex(ValueError, "unordered eye"):
            run([pose.format(0.25, "1 1.5 3", 0.25, 2), pose.format(0.5, "1 3.5 3", 0.5, 2)], samples)
        back = [pose.format(0.25, "1 1.5 3", 0.6, 2), pose.format(0.5, "1 2 3", 0.4, 2)]
        with self.assertRaisesRegex(ValueError, "camera 1 turns back in task 2"):
            run(back, samples)
        # RT64's middle view can pass a very small turn and come back.
        tiny = [pose.format(0.25, "1 1.5 3", 2.6, 0.0004), pose.format(0.5, "1 2 3", 1.3, 0.0004)]
        self.assertEqual(run(tiny, samples)["camera"], 1)
        # A camera can turn about a still eye. Its turn must go forward.
        still = [pose.format(0.25, "1 1 1.001", 0.25, 2), pose.format(0.5, "1 1 1.001", 0.5, 2)]
        self.assertEqual(run(still, samples)["camera"], 1)
        still_back = [pose.format(0.25, "1 1 1.001", 0.6, 2), pose.format(0.5, "1 1 1.001", 0.4, 2)]
        with self.assertRaisesRegex(ValueError, "camera 1 turns back in task 2"):
            run(still_back, samples)
        # A still eye stays within MIN_EYE_MOTION of its ends. A translation
        # row with the wrong sign puts the middle eye far from them.
        near = [pose.format(0.25, "1 1.009 1.001", 0.25, 2), pose.format(0.5, "1 0.992 1.001", 0.5, 2)]
        self.assertEqual(run(near, samples)["camera"], 1)
        with self.assertRaisesRegex(ValueError, "still eye moves in"):
            run([pose.format(0.25, "1 -1 1.001", 0.25, 2), pose.format(0.5, "1 1 1.001", 0.5, 2)], samples)
        # The bound is MIN_EYE_MOTION beyond either end: 1.0185 is within
        # 0.01 of the far end 1.009, and 1.0115 is just past 1.001 + 0.01.
        far = [pose.format(0.25, "1 1.0185 1.009", 0.25, 2), pose.format(0.5, "1 1.0185 1.009", 0.5, 2)]
        self.assertEqual(run(far, samples)["camera"], 1)
        # The same with the ends swapped: the middle is within 0.01 of the old end.
        back = [pose.format(0.25, "1.009 1.0185 1", 0.25, 2), pose.format(0.5, "1.009 1.0185 1", 0.5, 2)]
        self.assertEqual(run(back, samples)["camera"], 1)
        # A middle exactly MIN_EYE_MOTION past both ends is within the bound.
        edge = [pose.format(0.25, "0 0.01 0", 0.25, 2), pose.format(0.5, "0 0.01 0", 0.5, 2)]
        self.assertEqual(run(edge, samples)["camera"], 1)
        with self.assertRaisesRegex(ValueError, "still eye moves in"):
            run([pose.format(0.25, "1 1.0115 1.001", 0.25, 2), pose.format(0.5, "1 1 1.001", 0.5, 2)], samples)
        # A still eye with a nonfinite middle is not still: it fails the order.
        with self.assertRaisesRegex(ValueError, "unordered eye"):
            run([pose.format(0.25, "1 nan 1.001", 0.25, 2), pose.format(0.5, "1 1 1.001", 0.5, 2)], samples)
        # Actors have no still rule: a small move must still be in order.
        actor = "Conker pose task=2 weight=0.5 actor id=3 axis=0 1 1.005 1.001"
        with self.assertRaisesRegex(ValueError, "unordered translation"):
            run([pose.format(0.5, "1 2 3", 0.5, 2), actor], samples[1:])
        with self.assertRaisesRegex(ValueError, "unknown pose line"):
            run([pose.format(0.5, "1 2 3", 0.5, 2) + " extra"], samples[1:])
        # A line of a kind that the check does not know is an error.
        with self.assertRaisesRegex(ValueError, "unknown Conker line"):
            run([pose.format(0.5, "1 2 3", 0.5, 2), "Conker posem task=2 weight=0.5 0 1 2"], samples[1:])
        with self.assertRaisesRegex(ValueError, "unknown Conker line"):
            run([pose.format(0.5, "1 2 3", 0.5, 2), "Conker future task=2"], samples[1:])
        # Messages that are not trace lines are not checked here.
        self.assertEqual(run([pose.format(0.5, "1 2 3", 0.5, 2), "Conker GBI: clip polygon extent",
                              "Conker skip task=2 weight=0.75000000 reason=no-target",
                              "Conker workers task=2 uploads=0 fallbacks=0 early=0"], samples[1:])["camera"], 1)
        with self.assertRaisesRegex(ValueError, "camera pose without turn"):
            run(["Conker pose task=2 weight=0.5 camera id=1 axis=1 1 2 3"], samples[1:])

    def test_every_cut(self):
        for reason in ("lens", "viewport", "camera-change", "future-reason"):
            for samples in ([], [present(4, 0.5, 2), present(4)], [present(4, image=3)]):
                with self.subTest(reason=reason, samples=samples), self.assertRaisesRegex(ValueError, reason):
                    motion(self.lines + [f"group-cut task=14 view=0 reason={reason}"] + samples, self.control)

    def test_cpu_hold_shows_the_current_endpoint_once(self):
        update = "Conker cpu-update after-field=835 gpu=0000000000000003 black=0"
        control = self.control + [present(417), update, present(418, image=4)]
        before = self.lines + [present(4), present(417, 0.5, 2), present(417), update,
                               "Conker hold task=418 reason=cpu-surface detail=no moving groups",
                               "Conker latch task=418 submission=418 visible=1"]
        current = present(418, image=4)
        motion(before + [current], control)
        for tail in ([], [present(417), current], [present(418, 0.5, 2), current],
                     [current, current], [present(418, image=1)]):
            with self.subTest(tail=tail), self.assertRaises(ValueError):
                motion(before + tail, control)
        for change in ("", update.replace("835", "836"), update.replace("0003", "0004")):
            with self.subTest(change=change), self.assertRaisesRegex(ValueError, "CPU"):
                motion(before + [current], [change if line == update else line for line in control])

    def test_resize_requires_real_picture(self):
        self.lines.remove(present(3))
        with self.assertRaisesRegex(ValueError, "resize"):
            motion(self.lines + [present(3, image=0)], self.control)

    def test_every_original_picture_equals_the_control(self):
        # Task 2 has samples and no cut, hold or resize.
        self.lines[self.lines.index(present(2))] = present(2, image=3)
        with self.assertRaisesRegex(ValueError, r"1 original GPU pictures differ from the control: tasks \[2\]"):
            motion(self.lines + [present(4)], self.control)

    def test_every_original_picture_is_presented(self):
        tasks = range(5, 25)
        control = self.control + [present(task) for task in tasks]
        self.assertEqual(motion(self.lines + [present(task) for task in range(4, 25)], control)["originals"], 24)
        # Tasks 1 and 3 have a cut and a resize. They keep their own message.
        for name, kept in {"only the cut and the resize": set(), "every second one": set(tasks[::2]) | {4},
                           "without the last 10": set(range(4, 15))}.items():
            missing = [task for task in (4, *tasks) if task not in kept]
            message = rf"{len(missing)} of 24 original GPU pictures were not presented: tasks \[{missing[0]}, .*{missing[-1]}\]"
            for samples in (False, True):
                lines = list(self.lines)
                for task in (4, *tasks):
                    lines += [present(task, 0.5, 2)] * samples + [present(task)] * (task in kept)
                with self.subTest(name=name, samples=samples), self.assertRaisesRegex(ValueError, message) as caught:
                    motion(lines, control)
                # Only a picture with a shown sample can be late. No other loss asks for a repeat.
                self.assertIs(type(caught.exception), LatePictures if samples else ValueError)
                self.assertEqual("Repeat the run." in str(caught.exception), samples)
        lines = self.lines + [present(4), present(5, 0.5, 2)]
        with self.assertRaises(ValueError) as caught:
            motion(lines, control)  # One late picture does not excuse the others.
        self.assertIs(type(caught.exception), ValueError)

    def test_black_sample_only_after_black_picture(self):
        # Task 2's first samples are black. They may enter from black only when
        # the control shows a black task 1, and only before the nonblack samples.
        def run(first, samples, endpoint=1):
            lines = ["group-cut task=11 view=0 reason=level",
                     "Conker latch task=1 submission=11 visible=1", present(1, image=first),
                     "Conker pose task=2 weight=0.5 actor id=2 axis=0 4 3 2", *samples, present(2, image=endpoint),
                     "Conker resize task=3", present(3),
                     "Conker pose task=4 weight=0.5 camera id=1 axis=1 1 2 3 turn=0.5 deg=2",
                     "Conker pose task=4 weight=0.5 actor id=2 axis=0 4 3 2", present(4, 0.5, 2), present(4)]
            control = [present(1, image=first)] + [present(task) for task in range(2, 5)]
            return motion(lines, control)
        entering = [present(2, 0.25, 0), present(2, 0.5, 0), present(2, 0.75, 6)]
        self.assertEqual(run(0, entering)["entering"], [2])
        self.assertEqual(run(0, entering[2:])["entering"], [])
        with self.assertRaisesRegex(ValueError, "original GPU pictures differ from the control"):
            run(0, entering, endpoint=7)
        with self.assertRaisesRegex(ValueError, "blank GPU present for task 2"):
            run(5, entering)
        with self.assertRaisesRegex(ValueError, "blank GPU present for task 2"):
            run(0, [present(2, 0.25, 6), present(2, 0.5, 0)])

    def test_number_of_tasks_that_enter_from_black(self):
        def run(count):
            lines, control = [], []
            for task in range(10, 10 + 2 * count, 2):
                control += [present(task, image=0), present(task + 1)]
                lines += [present(task, image=0), present(task + 1, 0.5, 0), present(task + 1)]
            return motion(self.lines + [present(4)] + lines, self.control + control)
        self.assertEqual(MAX_ENTERING, 4)
        self.assertEqual(run(4)["entering"], [11, 13, 15, 17])
        with self.assertRaisesRegex(ValueError, "5 tasks enter from black, more than 4"):
            run(5)

    def test_motion_needs_gpu_pixels(self):
        self.lines.remove(present(2, 0.5, 2))
        self.lines.remove(present(2))
        for sample in (present(2, 0.5, 0), present(2, 0.5, 1), "Conker present task=2 weight=0.5 scratch=1"):
            with self.subTest(sample=sample), self.assertRaises(ValueError):
                motion(self.lines + [sample], self.control)


class PlayReads(unittest.TestCase):
    def compare(self, *events, rendered=None):
        entries = [(b"field", 0, 0), (b"audio", 0, 0), (b"task", 0, 1),
                   (b"done", 1, 1), (b"flare", 1, 1), (b"scan", 1, 1), *events]
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder) / "reads.bin"
            path.write_bytes(b"".join(READ.pack(site, state, task, 0, 0, 0) for site, state, task in entries))
            tasks = sum(site == b"task" for site, _, _ in entries)
            return play_reads(path, path, frames=3, rendered=rendered or (tasks, tasks))

    def test_final_frame_can_exit_with_one_task_pending(self):
        self.assertEqual(self.compare((b"task", 1, 2), (b"done", 2, 2))["done"], 2)
        counts = self.compare((b"task", 2, 2), (b"probe-color", 2, 2))
        self.assertEqual((counts["task"], counts["done"]), (2, 1))
        with self.assertRaisesRegex(ValueError, "RT64"):
            self.compare((b"task", 2, 2), rendered=(2, 1))

    def test_only_the_last_task_can_be_pending(self):
        for events in ([(b"task", 1, 2)], [(b"task", 2, 2), (b"field", 2, 2)],
                       [(b"task", 1, 2), (b"task", 2, 3)],
                       [(b"task", 1, 2), (b"task", 2, 3), (b"done", 2, 3)],
                       [(b"task", 1, 2), (b"done", 2, 1)], [(b"done", 2, 1)]):
            with self.subTest(events=events), self.assertRaises(ValueError):
                self.compare(*events)
