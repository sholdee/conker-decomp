"""Calls of conker-gbi-probe, which port/rt64/build.sh builds. port/tools/rt64gate.py runs this file too."""
import os
from pathlib import Path
import pty
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
PROBE = ROOT / "port/build/rt64/conker-gbi-probe"
ROM = ROOT / "baserom.us.z64"
CALL = "Call: conker-gbi-probe --groups baserom.us.z64\n"


def run(*args, stdin=subprocess.DEVNULL, timeout=20, **options):
    # 254 in each new allocation shows a field that the sample path leaves unset.
    return subprocess.run([PROBE, *args], stdin=None if "input" in options else stdin, capture_output=True, text=True,
                          timeout=timeout, env=dict(os.environ, MALLOC_PERTURB_="254"), **options)


class ProbeTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        # The build needs the host's libraries, which the container of port/ci.sh does not have.
        # The RT64 gate fails if a case is skipped.
        if not (PROBE.is_file() and ROM.is_file()):
            raise unittest.SkipTest("needs conker-gbi-probe and baserom.us.z64")
        if run().returncode == 127:
            raise unittest.SkipTest("conker-gbi-probe does not start on this system")

    def refused(self, reason, *args):
        result = run(*args)
        self.assertEqual((result.returncode, result.stdout), (2, ""))
        self.assertEqual(result.stderr, f"conker-gbi-probe: {reason}. {CALL}")

    def test_groups_run_to_the_end(self):
        # The menu, mouse, settings and texture pack cases wait in real time: about 56 seconds on a quiet computer.
        result = run("--groups", ROM, timeout=240)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(result.stdout.splitlines()[-1], "all groups cases passed")

    def test_wrong_options(self):
        self.refused("--groups needs the US ROM and no other argument", "--groups")
        self.refused("--groups needs the US ROM and no other argument", "--groups", ROM, "more")
        self.refused("unknown option --group", "--group", ROM)
        self.refused(f"unknown option {ROM}", ROM)

    def test_wrong_rom(self):
        with tempfile.TemporaryDirectory(dir=ROOT / "port/build") as name:
            work = Path(name)
            self.refused(f"cannot read {work / 'missing'}", "--groups", work / "missing")
            self.refused(f"cannot read {work}", "--groups", work)
            part = work / "part"
            with ROM.open("rb") as rom:
                # The microcode, which the cases read, is complete in this part.
                part.write_bytes(rom.read(0x100000))
            self.refused(f"{part} is not the US ROM", "--groups", part)

    def test_tasks_from_standard_input(self):
        result = run(input="")
        self.assertEqual((result.returncode, result.stdout, result.stderr), (0, "", ""))
        result = run(input="task 0 0 0 0\n")
        self.assertEqual((result.returncode, result.stdout, result.stderr), (0, "build -1\nend\n", ""))
        self.assertEqual(run(input="other\n").returncode, 1)

    def test_terminal_says_what_it_waits_for(self):
        terminal, stdin = pty.openpty()
        try:
            os.write(terminal, b"\x04")  # end of input
            result = run(stdin=stdin)
        finally:
            os.close(terminal)
            os.close(stdin)
        self.assertEqual(result.returncode, 0)
        self.assertEqual(result.stderr, "conker-gbi-probe: waiting for tasks on standard input. "
                                        "For the cases, call: conker-gbi-probe --groups baserom.us.z64\n")


if __name__ == "__main__":
    unittest.main()
