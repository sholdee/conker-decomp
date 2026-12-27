"""Tests of port/toolchain/cilock.sh, the machine's lock of port/ci.sh."""
import os
import shlex
import subprocess
import tempfile
import time
import unittest
from pathlib import Path

LOCKER = Path(__file__).resolve().parents[1] / "toolchain" / "cilock.sh"


def start(env, script):
    return subprocess.Popen(["bash", str(LOCKER), "sh", "-c", script], env=env, stderr=subprocess.PIPE, text=True)


class CiLock(unittest.TestCase):
    def setUp(self):
        self.dir = tempfile.TemporaryDirectory()
        self.tmp = Path(self.dir.name)
        self.env = dict(os.environ, CONKER_PORT_CI_LOCK=str(self.tmp / "ci.lock"))
        self.log = self.tmp / "log"

    def tearDown(self):
        self.dir.cleanup()

    def wait_for(self, path):
        end = time.monotonic() + 20
        while not path.exists():
            self.assertLess(time.monotonic(), end, f"{path.name} never appeared")
            time.sleep(0.02)

    def test_second_run_waits(self):
        log, go = shlex.quote(str(self.log)), shlex.quote(str(self.tmp / "go"))
        first = start(self.env, f"echo first >> {log}; while [ ! -e {go} ]; do sleep 0.02; done; echo first-end >> {log}")
        self.wait_for(self.log)
        second = start(self.env, f"echo second >> {log}")
        self.assertIn("This run waits until the other run ends", second.stderr.readline())
        time.sleep(0.5)
        self.assertIsNone(second.poll())  # it still waits, and its command has not run
        self.assertEqual(self.log.read_text(), "first\n")
        (self.tmp / "go").touch()
        self.assertEqual(first.wait(20), 0)
        self.assertEqual(second.wait(20), 0)
        self.assertIn("This run starts now", second.stderr.read())
        self.assertEqual(first.stderr.read(), "")  # the first run took the lock at once
        self.assertEqual(self.log.read_text(), "first\nfirst-end\nsecond\n")
        first.stderr.close()
        second.stderr.close()

    def test_terminated_run_keeps_the_lock_until_its_command_ends(self):
        """A SIGTERM to the first run (from `timeout` or `kill`) goes on to its
        command. The second run still waits until that command has ended."""
        log, go = shlex.quote(str(self.log)), shlex.quote(str(self.tmp / "go"))
        first = start(self.env, f"trap 'echo first-term >> {log}' TERM; echo first >> {log}; "
                                f"while [ ! -e {go} ]; do sleep 0.02; done; echo first-end >> {log}")
        self.wait_for(self.log)
        second = start(self.env, f"echo second >> {log}")
        self.assertIn("This run waits until the other run ends", second.stderr.readline())
        first.terminate()
        end = time.monotonic() + 20
        while "first-term" not in self.log.read_text():  # the command got the signal
            self.assertLess(time.monotonic(), end)
            time.sleep(0.02)
        time.sleep(0.5)
        self.assertIsNone(first.poll())  # the holder waits for its command
        self.assertIsNone(second.poll())
        self.assertEqual(self.log.read_text(), "first\nfirst-term\n")
        (self.tmp / "go").touch()
        first.wait(20)
        self.assertEqual(second.wait(20), 0)
        self.assertEqual(self.log.read_text(), "first\nfirst-term\nfirst-end\nsecond\n")
        first.stderr.close()
        second.stderr.close()

    def test_status_of_the_command(self):
        p = start(self.env, "exit 3")
        p.communicate(timeout=20)
        self.assertEqual(p.returncode, 3)

    def test_killed_run_frees_the_lock(self):
        ready = self.tmp / "ready"
        first = start(self.env, f"touch {shlex.quote(str(ready))}; sleep 3")
        self.wait_for(ready)
        first.kill()  # SIGKILL of the locking shell: its command may run on, but holds no lock that stays
        first.wait(20)
        first.stderr.close()
        second = start(self.env, "true")
        _, err = second.communicate(timeout=20)
        self.assertEqual((second.returncode, err), (0, ""))


if __name__ == "__main__":
    unittest.main()
