"""Compare both software presenters on the host after port/front/build.sh.

Set CONKER_PORT_ROM to include the 3,000-frame virtual controller run.
"""
import configparser
import os
from pathlib import Path
import re
import struct
import subprocess
import sys
import tempfile
from types import SimpleNamespace
import unittest
import zlib

PORT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(PORT / "oracle"))
sys.path.insert(0, str(PORT / "tools"))
import front_control  # noqa: E402

BUILD = PORT / "build/front"
CPP = [BUILD / "presenter"]
PYTHON = [sys.executable, PORT / "tools/live_video.py"]
MAGIC = 0x31574653


def header(field=0, width=2, height=1, blank=0, magic=MAGIC):
    return struct.pack("<5I", magic, field, width, height, blank)


def stream(command, data, trace="1", fullscreen="0", mode=""):
    env = dict(os.environ, SDL_VIDEODRIVER="dummy", CONKER_FULLSCREEN=fullscreen,
               CONKER_LIVE_TRACE=trace, CONKER_PLAY_MODE=mode)
    result = subprocess.run(command, input=data, stderr=subprocess.PIPE, env=env, timeout=15)
    return result.returncode, result.stderr.decode().splitlines()


class PresenterTest(unittest.TestCase):
    def setUp(self):
        config = tempfile.TemporaryDirectory(dir=BUILD)
        self.addCleanup(config.cleanup)
        self.config = Path(config.name)
        previous = os.environ.get("XDG_CONFIG_HOME")
        os.environ["XDG_CONFIG_HOME"] = config.name
        if previous is None:
            self.addCleanup(os.environ.pop, "XDG_CONFIG_HOME")
        else:
            self.addCleanup(os.environ.__setitem__, "XDG_CONFIG_HOME", previous)

    def test_the_rom_path_is_kept_and_the_dialog_needs_a_display(self):
        rom = "/home/Jörg 日本/my ROM.z64"
        subprocess.run(CPP + ["--set", f"rom.path={rom}"], check=True, timeout=5)
        # The first ROM of a new player: the file gets no defaults, so a later release can change them.
        file = self.config / "sloprano64/settings.ini"
        self.assertEqual(file.read_text(encoding="utf-8"), f"[rom]\npath = {rom}\n")
        query = subprocess.run(CPP + ["--settings"], capture_output=True, text=True, check=True, timeout=5)
        settings = configparser.ConfigParser(interpolation=None)
        settings.read_string(query.stdout)
        self.assertEqual(settings["rom"]["path"], rom)
        refused = subprocess.run(CPP + ["--set", "rom.path=relative.z64"], capture_output=True, text=True, timeout=5)
        self.assertEqual(refused.returncode, 2)
        env = {name: value for name, value in os.environ.items() if name not in ("DISPLAY", "WAYLAND_DISPLAY")}
        dialog = subprocess.run(CPP + ["--choose-rom"], capture_output=True, text=True, env=env, timeout=10)
        self.assertEqual((dialog.returncode, dialog.stdout, dialog.stderr), (3, "", "No display for a file dialog\n"))

    def test_settings(self):
        path = self.config / "sloprano64/settings.ini"
        path.parent.mkdir()
        original = "[video]\nfullscreen = true\nscaling = integer\nextra = future\n[audio]\nvolume = -5\n"
        path.write_text(original)
        query = subprocess.run(CPP + ["--settings"], capture_output=True, text=True, check=True)
        settings = configparser.ConfigParser()
        settings.read_string(query.stdout)
        self.assertNotIn("extra", settings["video"])
        self.assertEqual(settings.getint("audio", "volume"), 100)
        self.assertIn("video.extra", query.stderr)
        self.assertIn("audio.volume", query.stderr)
        status, lines = stream(CPP + ["--window"], header(width=200, height=1, blank=1), fullscreen="1")
        self.assertEqual(status, 0)
        self.assertIn("viewport=876x648 fit=38,322,800,4", lines[-2])
        self.assertEqual(path.read_text(), original)

    def test_set(self):
        path = self.config / "sloprano64/settings.ini"
        command = CPP + ["--set", "video.widescreen=true", "audio.volume=40"]
        self.assertEqual(subprocess.run(command, capture_output=True, text=True).returncode, 0)
        settings = configparser.ConfigParser()
        settings.read(path)
        self.assertEqual((settings["video"]["widescreen"], settings["audio"]["volume"]), ("true", "40"))
        # The file keeps only what was set, so a later release can change a default. --settings gives the defaults.
        keys = {key for section in settings.sections() for key in settings[section]}
        self.assertEqual(keys, {"widescreen", "volume"})
        query = subprocess.run(CPP + ["--settings"], capture_output=True, text=True, check=True, timeout=5)
        settings = configparser.ConfigParser()
        settings.read_string(query.stdout)
        self.assertEqual(settings["video"]["frame_interpolation"], "true")  # the default
        # The frame rate: 60 with Match refresh rate off by default, and a menu change saves either.
        rate = settings["video"]["frame_rate"], settings["video"]["frame_rate_match_display"]
        self.assertEqual(rate, ("60", "false"))
        command = CPP + ["--set", "video.frame_rate=144", "video.frame_rate_match_display=true"]
        self.assertEqual(subprocess.run(command, capture_output=True, text=True).returncode, 0)
        self.assertEqual(front_control.play_frame_rate(CPP[0], SimpleNamespace()), "display")
        self.assertEqual(subprocess.run(CPP + ["--set", "video.frame_rate_match_display=false"]).returncode, 0)
        self.assertEqual(front_control.play_frame_rate(CPP[0], SimpleNamespace()), 144)
        # Anti-aliasing: off by default, and a menu change saves either.
        self.assertEqual((settings["video"]["msaa"], settings["video"]["supersampling"]), ("off", "off"))
        self.assertEqual(front_control.play_antialiasing(CPP[0], SimpleNamespace()), [])
        command = CPP + ["--set", "video.msaa=8x", "video.supersampling=3x"]
        self.assertEqual(subprocess.run(command, capture_output=True, text=True).returncode, 0)
        self.assertEqual(front_control.play_antialiasing(CPP[0], SimpleNamespace()), ["--msaa=8", "--supersample=3"])
        # The resolution: auto by default, and a menu change saves 1x to 7x.
        self.assertEqual(settings["video"]["resolution"], "auto")
        self.assertEqual(front_control.play_resolution(CPP[0], SimpleNamespace()), [])
        self.assertEqual(subprocess.run(CPP + ["--set", "video.resolution=6x"]).returncode, 0)
        self.assertEqual(front_control.play_resolution(CPP[0], SimpleNamespace()), ["--resolution=6"])
        path.write_text("[video]\nextra = future\nfilter = linear\n")
        self.assertEqual(subprocess.run(CPP + ["--set", "video.renderer=software"]).returncode, 0)
        settings = configparser.ConfigParser()
        settings.read(path)
        self.assertEqual([settings["video"][key] for key in ("extra", "filter", "renderer")],
                         ["future", "linear", "software"])
        # One bad change keeps the file as it is.
        before = path.read_bytes()
        for bad in ("video.widescreen=1", "video.extra=past", "audio.volume=101", "widescreen=true", "",
                    "video.frame_rate=30", "video.frame_rate=display", "video.frame_rate_match_display=1",
                    "video.msaa=16x", "video.supersampling=1x", "video.resolution=8x", "video.resolution=4"):
            result = subprocess.run(CPP + ["--set", "audio.volume=5", bad], capture_output=True, text=True)
            self.assertEqual(result.returncode, 2)
            self.assertEqual(path.read_bytes(), before)
        path.unlink()
        path.symlink_to("missing.ini")
        result = subprocess.run(CPP + ["--set", "audio.volume=5"], capture_output=True, text=True)
        self.assertEqual(result.returncode, 1)
        self.assertTrue(path.is_symlink())

    def test_old_interpolation_key_is_ignored(self):
        path = self.config / "sloprano64/settings.ini"
        path.parent.mkdir()
        # Earlier versions saved false without a choice by the player. It must not turn off the default.
        original = "[video]\ninterpolation = false\nwidescreen = true\n"
        path.write_text(original)
        query = subprocess.run(CPP + ["--settings"], capture_output=True, text=True, check=True)
        settings = configparser.ConfigParser()
        settings.read_string(query.stdout)
        self.assertEqual(settings["video"]["frame_interpolation"], "true")
        self.assertEqual(settings["video"]["widescreen"], "true")
        self.assertNotIn("interpolation", settings["video"])
        self.assertEqual(query.stderr, "")
        self.assertEqual(path.read_text(), original)

    def test_launcher_defaults_match(self):
        """Without a settings file the launcher gets the defaults of the presenter. Without the presenter, or if it
        fails, the launcher uses its own copy of them. Both have interpolation on and widescreen off."""
        query = subprocess.run(CPP + ["--settings"], capture_output=True, text=True, check=True)
        settings = configparser.ConfigParser()
        settings.read_string(query.stdout)
        self.assertEqual((settings["video"]["frame_interpolation"], settings["video"]["widescreen"]), ("true", "false"))
        self.assertFalse((self.config / "sloprano64").exists())
        saved = front_control.play_graphics(CPP[0], SimpleNamespace())
        self.assertEqual(saved, ["interpolation"])
        self.assertEqual(front_control.play_graphics(BUILD / "missing", SimpleNamespace()), saved)
        rate = settings["video"]["frame_rate"], settings["video"]["frame_rate_match_display"]
        self.assertEqual(rate, ("60", "false"))
        self.assertEqual(front_control.play_frame_rate(CPP[0], SimpleNamespace()), 60)
        self.assertEqual(front_control.play_frame_rate(BUILD / "missing", SimpleNamespace()), 60)

    def test_settings_pipe_does_not_block_video(self):
        path = self.config / "sloprano64/settings.ini"
        path.parent.mkdir()
        os.mkfifo(path)
        data = b"".join(header(i, blank=1) for i in range(50))
        for mode in ("", "Recording", "Replay"):
            with self.subTest(mode=mode):
                status, lines = stream(CPP, data, mode=mode)
                self.assertEqual(status, 0)
                self.assertIn("settings.ini", lines[0])
                self.assertIn("fields=50 ", lines[-1])
        query = subprocess.run(CPP + ["--settings"], capture_output=True, text=True, check=True, timeout=5)
        self.assertIn("volume = 100", query.stdout)
        self.assertIn("settings.ini", query.stderr)
        self.assertTrue(path.is_fifo())

    def test_oversized_settings_use_defaults(self):
        path = self.config / "sloprano64/settings.ini"
        path.parent.mkdir()
        original = "[audio]\nvolume = 30\n#" + "x" * 65536
        path.write_text(original)
        query = subprocess.run(CPP + ["--settings"], capture_output=True, text=True, check=True, timeout=5)
        self.assertIn("volume = 100", query.stdout)
        self.assertIn("settings.ini", query.stderr)
        self.assertEqual(path.read_text(), original)

    def test_invalid_packets(self):
        for data, error in [
            (b"SFW", "truncated software VI header"),
            (header() + b"xx", "truncated software VI pixels"),
            *((packet, "invalid software VI header") for packet in (
                header(magic=0), header(width=0), header(width=1025),
                header(height=0), header(height=513), header(blank=2))),
        ]:
            with self.subTest(data=data):
                self.assertEqual(stream(CPP, data), (1, [error]))
        self.assertEqual(stream(CPP, b""), (0, []))

    def test_standard_trace(self):
        data = header(31) + struct.pack("<2H", 0xf800, 0x003f)
        expected = (0, ["Software VI field=31 2x1 blank=0 viewport=876x648 fit=0,105,876,438",
                        "Software video: fields=1 shown=1"])
        self.assertEqual(stream(PYTHON, data), expected)
        self.assertEqual(stream(CPP + ["--window"], data, fullscreen="1"), expected)

    def test_latest_field(self):
        # Any number can be skipped while the window draws. Only the last is guaranteed.
        data = b"".join(header(i, blank=1) for i in range(1000))
        status, lines = stream(CPP, data)
        self.assertEqual(status, 0)
        shown = [int(re.match(r"Software VI field=(\d+) ", line)[1]) for line in lines[:-1]]
        self.assertEqual(shown, sorted(set(shown)))
        self.assertEqual(shown[-1], 999)
        self.assertEqual(lines[-1], f"Software video: fields=1000 shown={len(shown)}")

    def test_hash_trace(self):
        pixels = bytes(range(256)) * 4096
        data = header(1, 1024, 512) + pixels + header(2, blank=1) + header(3, 16, 3) + pixels[:96]
        status, lines = stream(CPP, data, "hash")
        self.assertEqual(status, 0)
        self.assertEqual(lines[-1], "Software video: fields=3 shown=3")
        for line, raw in zip(lines[:-1], (pixels, b"", pixels[:96]), strict=True):
            self.assertTrue(line.endswith(f" hash={zlib.crc32(raw):08x}"), line)
        self.assertEqual(stream(PYTHON, data, "hash"), (status, lines))

    @unittest.skipUnless(os.environ.get("CONKER_PORT_ROM"), "set CONKER_PORT_ROM for the virtual pad run")
    def test_virtual_pad(self):
        env = dict(os.environ, SDL_VIDEODRIVER="dummy", CONKER_LIVE_TRACE="hash")
        env.setdefault("CONKER_NATIVE", str(PORT / "build/cmake-clang-release/conker"))
        traces = []
        for presenter in ("python", "cpp"):
            log = BUILD / f"{presenter}.log"
            with log.open("wb") as output:
                result = subprocess.run([PORT / "tools/play", "--rom", env["CONKER_PORT_ROM"],
                                         "--renderer", "software", "--presenter", presenter,
                                         "--virtual", "neutral", "--frames", "3000", "--fast"],
                                        env=env, stderr=output)
            self.assertEqual(result.returncode, 0, str(log))
            # The game and launcher share stderr. A game log prefix can precede a trace.
            text = log.read_text()
            trace = re.findall(r"Software VI field=\d+ \d+x\d+ blank=[01] viewport=\d+x\d+ "
                               r"fit=\d+,\d+,\d+,\d+ hash=[0-9a-f]{8}", text)
            self.assertTrue(any("blank=0" in line for line in trace), str(log))
            self.assertEqual(text.count("Software VI field="), len(trace), str(log))
            self.assertIn(f"Software video: fields={len(trace)} shown={len(trace)}", text)
            traces.append(trace)
        for left, right in zip(*traces, strict=True):
            self.assertEqual(left, right)
        print(f"Both presenters showed {len(traces[0])} fields with identical traces.")


if __name__ == "__main__":
    unittest.main()
