"""The RT64 present queue tests scratch expiry after the draw fence (port/rt64/patches, PresentQueue::threadPresent).
No ROM, no GPU and no RT64 tree.

The probe in port/rt64/conker/test/gbi_probe.cpp tests the expiry predicate, SampleRun::accept. This test checks
where the patch calls it. The draw of the VI picture ends with a wait on the draw fence, and the pacing waits follow.
A late GPU can pass the deadline in any of them, so the last call to accept must come after all of them and right
before the swap chain present. The test reads the line numbers of the patched file from the hunks. The draw fence
lies between the draw block and the notification that the first render target is done.

A scratch sample can also find no color target at its VI address. The draw then only clears the image, so the
first present decision must also require a target, and the queue logs the skip. Otherwise the screen shows a black
picture. The order of accept and the target check does not matter: the thread loop records a resize before and after
the present. A scratch present has no RAM copy, so it must not take the RAM upload branch.

RT64's own frame matching compares the IDs of tile copies, and equal IDs can name copies of different images. The
render thread must skip that matching for every workload of interpolated play.

A new window size alone keeps all targets (conker/rt64_conker_rescale.h). The resize of CONKER_SAMPLE_RESIZE must also
report new targets, as a new picture scale does. Otherwise interpolation_play.py does not test that they go."""
from pathlib import Path
import re
import unittest

PATCHES = sorted((Path(__file__).resolve().parents[1] / "rt64" / "patches").glob("*.patch"))
PATCH = "".join(patch.read_text() for patch in PATCHES)  # several topics change the present queue
FILE = "src/hle/rt64_present_queue.cpp"
LATE = "if (tick.scratch && !conkerRun.accept(tick, ext.swapChain->needsResize(), Conker::Clock::now())) {"


def patched_lines(patch, name):
    """Yield (line number in the patched file, text) for the context and added lines of one file."""
    inside = False
    number = 0
    for line in patch.splitlines():
        if line.startswith("diff --git "):
            inside = line.endswith(f" b/{name}")
            continue
        if not inside or line.startswith(("--- ", "+++ ")):
            continue
        if match := re.match(r"@@ -\d+(?:,\d+)? \+(\d+)(?:,\d+)? @@", line):
            number = int(match[1])
        elif line.startswith((" ", "+")):
            yield number, line[1:].strip()
            number += 1


def present_order(patch):
    marks = {
        "draw": "if (colorTarget != nullptr && (!tick.scratch || !tick.expired(Conker::Clock::now()))) {",
        "fence done": "if (i == 0 && !tick.scratch && !tick.trace) {",
        "pacing": "Conker::waitUntil(present.conker.due);",
        "late check": LATE,
        "present": "swapChainValid = ext.swapChain->present(swapChainIndex, &waitSemaphore, 1);",
    }
    found = {}
    for number, text in patched_lines(patch, FILE):
        for key, mark in marks.items():
            if text == mark:
                if key in found:
                    raise ValueError(f"{key} occurs twice")
                found[key] = number
    missing = marks.keys() - found.keys()
    if missing:
        raise ValueError(f"missing {sorted(missing)}")
    order = [found[key] for key in marks]
    if order != sorted(order):
        raise ValueError(f"present queue order changed: {found}")
    # Only the retained-image branch, the wait semaphore and the timestamp lie between.
    if found["present"] - found["late check"] > 8:
        raise ValueError("work between the late check and the present")
    return found


ACCEPT = "conkerRun.accept(tick, ext.swapChain->needsResize(), Conker::Clock::now())"
ACCEPTED = f"const bool accepted = (i < framesToPresent) && swapChainValid && (!tick.scratch || {ACCEPT});"
SKIP = ("if (accepted && tick.scratch && colorTarget == nullptr) {",
        'fprintf(stderr, "Conker skip task=%u weight=%.8f reason=no-target\\n", tick.task, tick.weight);')
GATE = "const bool presentFrame = accepted && (!tick.scratch || colorTarget != nullptr);"
RAM = "else if (!present.conker.scratch) {"


def scratch_gate(patch):
    """Check that a scratch tick with no color target is logged and not presented."""
    texts = [text for _, text in patched_lines(patch, FILE) if not text.startswith("//")]
    statements, current = [], ""
    for text in texts:
        current = f"{current} {text}".strip()
        if text.endswith((";", "{", "}")) or not text:
            statements.append(current)
            current = ""
    if ACCEPTED not in statements or GATE not in statements:
        raise ValueError("scratch present without accept and a color target")
    index = statements.index(GATE)
    if statements[index - 3:index - 1] != list(SKIP) or statements.index(ACCEPTED) > index:
        raise ValueError("no log for a scratch tick skipped for no target")
    if RAM not in statements:
        raise ValueError("scratch present can take the RAM upload branch")
    return GATE


def no_live_matching(patch):
    """Check that the render thread never matches the workloads of interpolated play."""
    for name, line in (
            ("src/hle/rt64_state.cpp", "workload.conkerPaced = rsp->conkerScreen && "
             "ext.userConfig->refreshRate == UserConfiguration::RefreshRate::Display;"),
            ("src/hle/rt64_workload_queue.cpp", "const bool requiresFrameMatching = !workload.conkerPaced && "
             "((workloadConfig.targetRate > 0) || workloadConfig.raytracingEnabled);")):
        if [text for _, text in patched_lines(patch, name)].count(line) != 1:
            raise ValueError(f"{name} can match the frames of interpolated play")


def planted_resize(patch):
    """Check that the planted resize reports a new window and new targets, under one lock."""
    texts = [text for _, text in patched_lines(patch, FILE)]
    start = texts.index("if (testResize && tick.trace && tick.task >= 120) {")
    body = texts[start + 1:texts.index("}", start)]
    if not body[0].startswith("std::scoped_lock lock(ext.sharedResources->configurationMutex)"):
        raise ValueError("planted resize without the lock")
    for name in ("swapChainSizeChanged", "fbConfigChanged"):
        if not any(text.startswith(f"ext.sharedResources->{name} = true;") for text in body):
            raise ValueError(f"planted resize without {name}")


class PresentFence(unittest.TestCase):
    def test_planted_resize_reports_new_targets(self):
        patch = PATCH
        planted_resize(patch)
        for name in ("swapChainSizeChanged", "fbConfigChanged"):
            line = f"+                        ext.sharedResources->{name} = true;"
            self.assertEqual(patch.count(line), 1)
            with self.assertRaisesRegex(ValueError, name):
                planted_resize(patch.replace(line, "+                        (void)0;", 1))

    def test_no_live_matching(self):
        patch = PATCH
        no_live_matching(patch)
        with self.assertRaisesRegex(ValueError, "workload_queue"):
            no_live_matching(patch.replace("!workload.conkerPaced && ", "", 1))

    def test_late_check_follows_the_fence(self):
        found = present_order(PATCH)
        self.assertLess(found["fence done"], found["late check"])

    def test_scratch_needs_a_target(self):
        patch = PATCH
        scratch_gate(patch)
        # The old condition presented a cleared image for an empty target.
        old = "+            const bool presentFrame = accepted;"
        with self.assertRaisesRegex(ValueError, "accept and a color target"):
            scratch_gate(patch.replace(f"+            {GATE}", old, 1))
        with self.assertRaisesRegex(ValueError, "no log"):
            scratch_gate(patch.replace(f"+                {SKIP[1]}", "+                (void)0;", 1))
        with self.assertRaisesRegex(ValueError, "RAM upload"):
            scratch_gate(patch.replace(f"+            {RAM}", "+            else {", 1))

    def test_order_is_checked(self):
        patch = PATCH
        # Drop the pacing wait, then the late check, then present before the late check.
        moved = patch.replace("+                    Conker::waitUntil(present.conker.due);",
                              "+                    std::this_thread::yield();", 1)
        with self.assertRaisesRegex(ValueError, "pacing"):
            present_order(moved)
        early = patch.replace(f"+                {LATE}", "+                if (false) {", 1)
        with self.assertRaisesRegex(ValueError, "late check"):
            present_order(early)
        # Renumber the hunk of the present so that it starts before the late check.
        start = patch.index(f"b/{FILE}")
        end = patch.index("swapChainValid = ext.swapChain->present(", start)
        header = list(re.finditer(r"^@@ -(\d+),(\d+) \+(\d+),(\d+) @@", patch[start:end], re.M))[-1]
        early = f"@@ -{header[1]},{header[2]} +{int(header[3]) - 30},{header[4]} @@"
        moved = patch[:start + header.start()] + early + patch[start + header.end():]
        with self.assertRaisesRegex(ValueError, "order changed"):
            present_order(moved)


if __name__ == "__main__":
    unittest.main()
