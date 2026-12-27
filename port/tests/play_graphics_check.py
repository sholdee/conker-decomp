"""Exercise tools/play and the in-process startup policy without a GPU, SDL or a ROM."""
import configparser
from contextlib import redirect_stderr
from io import StringIO
import os
from pathlib import Path
import runpy
import subprocess
import sys
from types import SimpleNamespace
import unittest
from unittest.mock import Mock, patch

PORT = Path(__file__).resolve().parents[1]
PLAY = runpy.run_path(str(PORT / "tools/play"))
SAVED = PORT / "front/tests/nondefaults.ini"  # interpolation off, widescreen on: neither is the default
ON = SAVED.read_text().replace("frame_interpolation = false", "frame_interpolation = true")
assert ON != SAVED.read_text()
assert "frame_rate_match_display = true" in ON  # so the game gets --frame-rate=display, and the probe no rate
PROBE = sys.argv[1]
RATE = " rate=60"  # the probe's form of the default frame rate
SAVED_AA = " msaa=4 supersample=2"  # the probe's form of the saved 4x multisampling and 2x supersampling
assert "msaa = 4x\nsupersampling = 2x\n" in ON
SAVED_RES = " resolution=5"  # the probe's form of the saved 5x resolution
assert "resolution = 5x\n" in ON


def rate(on):
    return RATE if on else ""


class Launched(Exception):
    """Stop at the game command, before the controller loop."""


class Graphics(unittest.TestCase):
    def launch(self, mode, settings, view=None, presenter=SAVED, **options):
        launch = PLAY["launch"]
        movie = mode in ("record", "automatic", "replay", "recover")
        replay = dict(version=2 if view else 1, samples=[], **(dict(view_aspect=view) if view else {})) \
            if mode in ("replay", "recover") else None
        directory = Path("movie") if movie else None
        args = SimpleNamespace(renderer="software" if mode == "software" else "rt64",
                               pipe=mode == "pipe", rdp_words=mode == "rdp", rom="rom",
                               record=None if replay else directory, default_record=mode == "automatic",
                               audio=False, frames=None, fast=False, trace=False, **options)
        xbox = Mock(handle=True)
        commands = []

        def vulkan(command, *unused, **kwargs):
            if command[0] == PLAY["PLAY"]:
                commands.append(command)
                if mode == "fallback":
                    raise OSError("no Vulkan")
                raise Launched
            return Mock()

        def start(command, **kwargs):
            if command[0] in (PLAY["NATIVE"], PLAY["NATIVE_RT64"]):
                commands.append(command)
                raise Launched
            return Mock()

        # Stand in for presenter --settings. Only the presenter parses the file.
        with patch.dict(launch.__globals__, PRESENTER=presenter, start_vulkan=vulkan), \
                patch.object(subprocess, "check_output", return_value=settings), \
                patch.object(subprocess, "Popen", start), patch.object(os, "access", return_value=True), \
                redirect_stderr(StringIO()) as self.report, self.assertRaises(Launched):
            launch(args, directory, None, replay, bytes(2048), xbox, None, None, None,
                   render=PLAY["select_renderer"](args), recovering=mode == "recover", stop_requested=None)
        return commands

    def probe(self, options, **env):
        result = subprocess.run([PROBE, "rom", *options], env={"PORT_LIVE_PAD_FD": "3", **env},
                                check=True, text=True, stdout=subprocess.PIPE)
        return result.stdout.strip()

    def test_free_play(self):
        for i, w in ((0, 0), (0, 1), (1, 0), (1, 1)):
            with self.subTest(interpolation=i, widescreen=w):
                settings = (f"[video]\nframe_interpolation = {str(bool(i)).lower()}\n"
                            f"widescreen = {str(bool(w)).lower()}\n")
                command, = self.launch("free", settings)
                self.assertEqual(self.probe(command[2:]), f"{i} {w}{rate(i)}")
        # Interpolation is on by default, at 4:3 and in widescreen (ADR 0023, step 7). Widescreen is off by default.
        # The frame rate is 60 by default.
        self.assertEqual(self.launch("free", ""), [[PLAY["PLAY"], "rom", "--interpolation", "--frame-rate=60"]])
        for settings, expected in (("", "1 0" + RATE), ("[video]\nwidescreen = true\n", "1 1" + RATE),
                                   ("[video]\nwidescreen = false\n", "1 0" + RATE)):
            for mode in ("free", "record", "automatic"):
                with self.subTest(settings=settings, mode=mode):
                    command, = self.launch(mode, settings)
                    self.assertEqual(self.probe(command[2:]), expected)
        # The game itself has no default: without an option it draws no in-between pictures. The gates, the
        # replays of the oracle and the comparisons start it so. It has no frame rate either: with --interpolation
        # alone it shows every refresh of the display.
        self.assertEqual(self.probe([]), "0 0")
        self.assertEqual(self.probe(["--interpolation"]), "1 0")

    def test_defaults_without_the_saved_values(self):
        from front_control import play_frame_rate, play_graphics

        self.assertEqual(play_graphics(Path("missing"), SimpleNamespace()), ["interpolation"])
        self.assertEqual(play_frame_rate(Path("missing"), SimpleNamespace()), 60)
        # A settings file that configparser cannot read (configparser.Error) also gives the defaults.
        for error in (OSError("no presenter"), subprocess.TimeoutExpired("presenter", 5), UnicodeError("bytes"),
                      configparser.Error("damaged file")):
            with self.subTest(error=error), patch.object(subprocess, "check_output", side_effect=error), \
                    redirect_stderr(StringIO()) as report:
                self.assertEqual(play_graphics(SAVED, SimpleNamespace()), ["interpolation"])
                self.assertIn("Using defaults.", report.getvalue())
                self.assertEqual(play_frame_rate(SAVED, SimpleNamespace()), 60)
                self.assertEqual(report.getvalue().count("Using defaults."), 1)  # one line for both

    def test_options_are_stronger_than_saved_values(self):
        for saved in (False, True):
            # Without a presenter program there are no saved values, and the options still work.
            for presenter in (SAVED, Path("missing")):
                for i in (None, False, True):
                    for w in (None, False, True):
                        with self.subTest(saved=saved, presenter=presenter, interpolation=i, widescreen=w):
                            on = str(saved).lower()
                            settings = f"[video]\nframe_interpolation = {on}\nwidescreen = {on}\n"
                            # Without the presenter, the defaults: interpolation on, widescreen off.
                            default = (saved, saved) if presenter == SAVED else (True, False)
                            expected = [int(d if choice is None else choice) for d, choice in zip(default, (i, w))]
                            for mode in ("free", "record", "automatic"):
                                command, = self.launch(mode, settings, presenter=presenter,
                                                       interpolation=i, widescreen=w)
                                self.assertEqual(self.probe(command[2:]),
                                                 "%d %d" % tuple(expected) + rate(expected[0]))
                            self.launch("software", settings, presenter=presenter, interpolation=i, widescreen=w)
                            # Interpolation is on by default, so N64 mode names it only for --interpolation.
                            names = [name for name, on in zip(("interpolation", "widescreen"), expected)
                                     if on and (name != "interpolation" or i)]
                            line = f"Ignored graphics settings: {', '.join(names)}."
                            self.assertEqual(line in self.report.getvalue(), bool(names))
                            self.assertEqual(self.report.getvalue().count("gnored"), bool(names))

    def test_old_interpolation_value_is_ignored(self):
        # Earlier versions saved false without a choice by the player. It must not turn off the default.
        self.assertEqual(self.launch("free", "[video]\ninterpolation = false\n"),
                         [[PLAY["PLAY"], "rom", "--interpolation", "--frame-rate=60"]])

    def test_best_model(self):
        # Only the native launcher gives it (launcher/play/tests/best_model_play.py). A wrong argument beside
        # it turns it off with the others.
        self.assertEqual(self.probe(["--best-model"]), "0 0 best-model")
        self.assertEqual(self.probe(["--widescreen", "--best-model", "--resolution=2"]), "0 1 resolution=2 best-model")
        for options in ([], ["--best-model=1"], ["--best-model", "--wrong"], ["--wrong", "--best-model"]):
            with self.subTest(options=options):
                self.assertEqual(self.probe(options), "0 0")

    def test_option_never_changes_the_view_of_a_replay(self):
        for mode in ("replay", "recover"):
            for view in (None, [16, 9]):
                for wide in (False, True):
                    with self.subTest(mode=mode, view=view, wide=wide):
                        command, = self.launch(mode, "", view, interpolation=True, widescreen=wide)
                        self.assertEqual(command[2:], ["--interpolation", "--frame-rate=60"] +
                                         (["--widescreen=16:9"] if view else []))
                        self.assertEqual(self.report.getvalue().count("widescreen setting is ignored"),
                                         int(wide != bool(view)))

    def test_command_line(self):
        import argparse
        import oschannel

        parser = argparse.ArgumentParser()
        oschannel.render_options(parser, Path(__file__))
        for line, expected in (([], (None, None)), (["--interpolation", "--no-widescreen"], (True, False)),
                               (["--no-interpolation", "--widescreen"], (False, True))):
            args = parser.parse_args(line)
            self.assertEqual((args.interpolation, args.widescreen), expected)
        for line, expected in (([], None), (["--frame-rate", "60"], 60), (["--frame-rate=31"], 31),
                               (["--frame-rate", "1000"], 1000), (["--frame-rate", "display"], "display")):
            self.assertEqual(parser.parse_args(line).frame_rate, expected)
        for bad in ("30", "0", "1001", "-60", "60.5", "60fps", "", "Display", "match"):
            with self.subTest(bad=bad), redirect_stderr(StringIO()) as report, self.assertRaises(SystemExit):
                parser.parse_args(["--frame-rate", bad])
            self.assertIn("31 to 1000 or display", report.getvalue())
        with patch.object(oschannel, "WINDOWS", True):
            parser = argparse.ArgumentParser()
            oschannel.render_options(parser, Path(__file__))
            args = parser.parse_args([])
            self.assertEqual(parser.parse_args(["--frame-rate", "display"]).frame_rate, "display")
        self.assertEqual((args.interpolation, args.widescreen, args.frame_rate), (None, None, None))

    def test_one_snapshot(self):
        from front_control import play_antialiasing, play_frame_rate, play_graphics, play_resolution, preferences

        args = SimpleNamespace(record=None, replay=None, recover=None, renderer="rt64", audio=True)
        with patch.object(subprocess, "check_output", return_value=SAVED.read_text()) as query:
            preferences(SAVED, args)
            self.assertEqual(play_graphics(SAVED, args), ["widescreen"])  # a saved false turns off the default
            self.assertEqual(play_frame_rate(SAVED, args), "display")
            self.assertEqual(play_antialiasing(SAVED, args), ["--msaa=4", "--supersample=2"])
            self.assertEqual(play_resolution(SAVED, args), ["--resolution=5"])
            query.assert_called_once()

    def test_saved_on(self):
        saved = ON
        free, = self.launch("free", saved)
        self.assertEqual(self.probe(free[2:]), "1 1" + SAVED_AA + SAVED_RES)
        software = [PLAY["NATIVE"], "rom"]
        self.assertEqual(self.launch("fallback", saved), [free, software])
        self.assertEqual(self.launch("software", saved), [software])
        for mode in ("pipe", "rdp"):
            self.assertEqual(self.launch(mode, saved), [[PLAY["NATIVE_RT64"], "rom"]])
        for mode in ("record", "automatic"):
            command, = self.launch(mode, saved)
            self.assertEqual(self.probe(command[2:], PORT_LIVE_MOVIE="1"), "1 1" + SAVED_AA + SAVED_RES)
            self.assertEqual(self.report.getvalue().count("ignored"), 0)

        # Even a caller that forwards the saved switches directly must get neither.
        for env in (dict(PORT_ORACLE_REPLAY="replay"), dict(PORT_ORACLE_AV_OUT="capture"),
                    dict(PORT_ORACLE_REPLAY="replay", PORT_RT64_REPLAY_FD="4"),
                    dict(PORT_RT64_REPLAY_FD="4"), dict(PORT_RT64_COMPARE_FD="4"),
                    dict(PORT_RT64_COMPARE_PLAY="1"), dict(PORT_LIVE_MOVIE="1", PORT_ORACLE_REPLAY="replay"),
                    dict(PORT_LIVE_RDP_FD="4:rdp"), dict(PORT_LIVE_VIDEO_FD="4")):
            with self.subTest(env=env):
                self.assertEqual(self.probe(free[2:], **env), "0 0")
                self.assertEqual(self.probe(["--widescreen=16:9"], **env), "0 0")
                self.assertEqual(self.probe(["--interpolation", "--frame-rate=60"], **env), "0 0")
                self.assertEqual(self.probe(["--interpolation", "--frame-rate=display"], **env), "0 0")
                self.assertEqual(self.probe(["--msaa=4", "--supersample=2"], **env), "0 0")
                self.assertEqual(self.probe(["--resolution=4"], **env), "0 0")
                self.assertEqual(self.probe(["--best-model"], **env), "0 0")

    def test_replay_uses_the_recorded_view(self):
        for mode in ("replay", "recover"):
            for view, expected in ((None, ""), ([146, 81], " 146:81"), ([16, 9], " 16:9"), ([1280, 800], " 1280:800")):
                for interpolation in (False, True):
                    for wide in (False, True):
                        with self.subTest(mode=mode, view=view, interpolation=interpolation, wide=wide):
                            settings = (f"[video]\nframe_interpolation = {str(interpolation).lower()}\n"
                                        f"widescreen = {str(wide).lower()}\n")
                            command, = self.launch(mode, settings, view)
                            self.assertEqual(self.probe(command[2:], PORT_LIVE_MOVIE="1"),
                                             f"{int(interpolation)} {int(bool(view))}{expected}{rate(interpolation)}")
                            # One line, only when the recording overrides the saved setting.
                            self.assertEqual(self.report.getvalue().count("widescreen setting is ignored"),
                                             int(wide != bool(view)))

    def test_frame_rate(self):
        """The saved rate or Match refresh rate reaches the game with --interpolation only. The launcher
        option is stronger than the saved value and is never saved. A replay uses the player's choice."""
        for settings, option, expected in (
                ("", None, RATE), ("[video]\nframe_rate = 144\n", None, " rate=144"),
                ("[video]\nframe_rate = 144\nframe_rate_match_display = true\n", None, ""),
                ("[video]\nframe_rate_match_display = true\n", None, ""),
                ("[video]\nframe_rate = 144\n", 60, RATE), ("[video]\nframe_rate = 144\n", "display", ""),
                ("[video]\nframe_rate_match_display = true\n", 120, " rate=120"),
                # The presenter turns a value out of range into the default. The launcher does the same.
                ("[video]\nframe_rate = 30\nframe_rate_match_display = maybe\n", None, RATE),
                ("[video]\nframe_rate = sixty\n", None, RATE)):
            for mode in ("free", "record", "automatic", "replay", "recover"):
                for presenter in (SAVED, Path("missing")):
                    with self.subTest(settings=settings, option=option, mode=mode, presenter=presenter):
                        with patch.object(subprocess, "run") as run:
                            command, = self.launch(mode, settings, presenter=presenter, frame_rate=option)
                        wanted = expected if presenter == SAVED or option is not None else RATE
                        self.assertEqual(self.probe(command[2:], PORT_LIVE_MOVIE="1"), "1 0" + wanted)
                        self.assertFalse([c for c in run.call_args_list if "--set" in c.args[0]])  # never saved
                        self.assertNotIn("gnored", self.report.getvalue())
        # Without interpolation the game gets no rate.
        for option in (None, 60, "display"):
            command, = self.launch("free", "[video]\nframe_rate = 120\n", interpolation=False, frame_rate=option)
            self.assertEqual(command[2:], [])

    def test_game_takes_a_rate_only_with_interpolation(self):
        for options, expected in ((["--interpolation", "--frame-rate=60"], "1 0" + RATE),
                                  (["--frame-rate=60", "--interpolation"], "1 0" + RATE),
                                  (["--interpolation", "--frame-rate=31"], "1 0 rate=31"),
                                  (["--interpolation", "--frame-rate=1000", "--widescreen"], "1 1 rate=1000"),
                                  (["--interpolation", "--frame-rate=display"], "1 0"),
                                  (["--frame-rate=60"], "0 0"), (["--frame-rate=display"], "0 0"),
                                  (["--widescreen", "--frame-rate=60"], "0 1")):
            with self.subTest(options=options):
                self.assertEqual(self.probe(options), expected)
        # An unknown form turns every option off, as an unknown argument does.
        for bad in ("30", "0", "1001", "-60", "60x", "", "6O", "display2", "Display", " 60", "0x3c"):
            with self.subTest(bad=bad):
                self.assertEqual(self.probe(["--interpolation", "--widescreen", f"--frame-rate={bad}"]), "0 0")
        self.assertEqual(self.probe(["--interpolation", "--frame-rate", "60"]), "0 0")

    def test_antialiasing(self):
        """The saved multisampling and supersampling reach the game in RT64 play, a replay included, and
        nothing else. They are off by default. Other modes ignore them without a line, as a saved frame rate."""
        from front_control import play_antialiasing

        self.assertEqual(play_antialiasing(Path("missing"), SimpleNamespace()), [])
        for error in (OSError("no presenter"), configparser.Error("damaged file")):
            with patch.object(subprocess, "check_output", side_effect=error):
                self.assertEqual(play_antialiasing(SAVED, SimpleNamespace()), [])
        for settings, expected in (
                ("", ""), ("[video]\nmsaa = off\nsupersampling = off\n", ""),
                ("[video]\nmsaa = 2x\n", " msaa=2"), ("[video]\nmsaa = 8x\n", " msaa=8"),
                ("[video]\nsupersampling = 3x\n", " supersample=3"),
                ("[video]\nmsaa = 4x\nsupersampling = 4x\n", " msaa=4 supersample=4"),
                # The presenter turns an unknown value into off. The launcher does the same.
                ("[video]\nmsaa = 16x\nsupersampling = 8x\n", ""), ("[video]\nmsaa = 4\n", "")):
            for mode in ("free", "record", "automatic", "replay", "recover"):
                with self.subTest(settings=settings, mode=mode):
                    command, = self.launch(mode, settings)
                    self.assertEqual(self.probe(command[2:], PORT_LIVE_MOVIE="1"), "1 0" + RATE + expected)
                    self.assertNotIn("gnored", self.report.getvalue())
                    command, = self.launch(mode, settings, presenter=Path("missing"))
                    self.assertEqual(self.probe(command[2:], PORT_LIVE_MOVIE="1"), "1 0" + RATE)
            # Without interpolation the options still reach the game.
            command, = self.launch("free", "[video]\nframe_interpolation = false\n" + settings.replace("[video]\n", ""))
            self.assertEqual(self.probe(command[2:]), "0 0" + expected)
            for mode in ("software", "pipe", "rdp"):
                with self.subTest(settings=settings, mode=mode):
                    command, = self.launch(mode, settings)
                    self.assertFalse([a for a in map(str, command[2:]) if "msaa" in a or "supersample" in a])
                    self.assertNotIn("gnored", self.report.getvalue())

    def test_game_takes_each_antialiasing_form(self):
        for options, expected in ((["--msaa=2"], "0 0 msaa=2"), (["--msaa=4"], "0 0 msaa=4"),
                                  (["--msaa=8", "--interpolation"], "1 0 msaa=8"),
                                  (["--supersample=2"], "0 0 supersample=2"), (["--supersample=4"], "0 0 supersample=4"),
                                  (["--widescreen", "--supersample=3", "--msaa=2"], "0 1 msaa=2 supersample=3")):
            with self.subTest(options=options):
                self.assertEqual(self.probe(options), expected)
        # An unknown form turns every option off, as an unknown argument does.
        for bad in ("--msaa=", "--msaa=1", "--msaa=3", "--msaa=16", "--msaa=4x", "--msaa=04", "--msaa= 4",
                    "--supersample=1", "--supersample=5", "--supersample=2x", "--supersample=", "--msaa", "--supersample"):
            with self.subTest(bad=bad):
                self.assertEqual(self.probe(["--interpolation", "--widescreen", bad]), "0 0")

    def test_resolution(self):
        """The saved resolution reaches the game in RT64 play, a replay included, and nothing else. Auto is
        the default and gives no option. Other modes ignore it without a line, as a saved frame rate."""
        from front_control import play_resolution

        self.assertEqual(play_resolution(Path("missing"), SimpleNamespace()), [])
        for error in (OSError("no presenter"), configparser.Error("damaged file")):
            with patch.object(subprocess, "check_output", side_effect=error):
                self.assertEqual(play_resolution(SAVED, SimpleNamespace()), [])
        for settings, expected in (
                ("", ""), ("[video]\nresolution = auto\n", ""), ("[video]\nresolution = 1x\n", " resolution=1"),
                ("[video]\nresolution = 3x\n", " resolution=3"), ("[video]\nresolution = 7x\n", " resolution=7"),
                # The presenter turns an unknown value into auto. The launcher does the same.
                ("[video]\nresolution = 8x\n", ""), ("[video]\nresolution = 0x\n", ""),
                ("[video]\nresolution = 4\n", ""), ("[video]\nresolution = 4X\n", "")):
            for mode in ("free", "record", "automatic", "replay", "recover"):
                with self.subTest(settings=settings, mode=mode):
                    command, = self.launch(mode, settings)
                    self.assertEqual(self.probe(command[2:], PORT_LIVE_MOVIE="1"), "1 0" + RATE + expected)
                    self.assertNotIn("gnored", self.report.getvalue())
                    command, = self.launch(mode, settings, presenter=Path("missing"))
                    self.assertEqual(self.probe(command[2:], PORT_LIVE_MOVIE="1"), "1 0" + RATE)
            # Without interpolation the option still reaches the game.
            command, = self.launch("free", "[video]\nframe_interpolation = false\n" + settings.replace("[video]\n", ""))
            self.assertEqual(self.probe(command[2:]), "0 0" + expected)
            for mode in ("software", "pipe", "rdp"):
                with self.subTest(settings=settings, mode=mode):
                    command, = self.launch(mode, settings)
                    self.assertFalse([a for a in map(str, command[2:]) if "resolution" in a])
                    self.assertNotIn("gnored", self.report.getvalue())

    def test_game_takes_each_resolution(self):
        for n in range(1, 8):
            with self.subTest(n=n):
                self.assertEqual(self.probe([f"--resolution={n}"]), f"0 0 resolution={n}")
        self.assertEqual(self.probe(["--widescreen", "--interpolation", "--frame-rate=display", "--resolution=2"]),
                         "1 1 resolution=2")
        # An unknown form turns every option off, as an unknown argument does.
        for bad in ("--resolution=", "--resolution=0", "--resolution=8", "--resolution=4x", "--resolution=04",
                    "--resolution= 4", "--resolution=auto", "--resolution", "--resolution=-1", "--resolution=10"):
            with self.subTest(bad=bad):
                self.assertEqual(self.probe(["--interpolation", "--widescreen", bad]), "0 0")

    def test_ignored_settings_are_reported_once(self):
        for mode in ("software", "pipe", "rdp", "fallback"):
            with self.subTest(mode=mode):
                self.launch(mode, ON, interpolation=True)
                self.assertEqual(self.report.getvalue().count("Ignored graphics settings: interpolation, widescreen."), 1)
                self.launch(mode, "[video]\nframe_interpolation = false\nwidescreen = false\n")
                self.assertNotIn("gnored", self.report.getvalue())

    def test_default_interpolation_is_not_reported(self):
        """Interpolation is on by default. N64 mode, the pipe and the fallback name it only for --interpolation, so
        their output stays as it was before the default."""
        for mode in ("software", "pipe", "rdp", "fallback"):
            for settings in ("", "[video]\nframe_interpolation = true\nwidescreen = false\n"):
                for presenter in (SAVED, Path("missing")):
                    with self.subTest(mode=mode, settings=settings, presenter=presenter):
                        self.launch(mode, settings, presenter=presenter)
                        self.assertNotIn("gnored", self.report.getvalue())
                        self.launch(mode, settings, presenter=presenter, interpolation=None)
                        self.assertNotIn("gnored", self.report.getvalue())
                        self.launch(mode, settings, presenter=presenter, interpolation=True)
                        self.assertEqual(self.report.getvalue().count("Ignored graphics settings: interpolation."), 1)
            with self.subTest(mode=mode, settings="widescreen"):
                self.launch(mode, ON)
                self.assertEqual(self.report.getvalue().count("Ignored graphics settings: widescreen."), 1)
            # A saved rate prints nothing. The launcher option names it, as --interpolation does.
            for option in (60, "display"):
                with self.subTest(mode=mode, frame_rate=option):
                    self.launch(mode, "[video]\nframe_rate = 120\n")
                    self.assertNotIn("gnored", self.report.getvalue())
                    self.launch(mode, "", frame_rate=option)
                    self.assertEqual(self.report.getvalue().count("Ignored graphics settings: frame rate."), 1)
                    self.launch(mode, ON, interpolation=True, frame_rate=option)
                    self.assertEqual(self.report.getvalue().count(
                        "Ignored graphics settings: interpolation, frame rate, widescreen."), 1)

    def test_wide_replay_never_runs_at_4_3(self):
        require = PLAY["require_view"]
        require([16, 9], None)
        require(None, ["software"])
        with self.assertRaisesRegex(ValueError, "uses widescreen, which needs RT64"):
            require([16, 9], ["software"])
        launch = PLAY["launch"]
        args = SimpleNamespace(renderer="rt64", pipe=False, rdp_words=False, rom="rom", record=None, audio=False,
                               frames=None, fast=False, trace=False)
        replay = dict(version=2, samples=[], view_aspect=[16, 9])

        def play(result):
            with patch.dict(launch.__globals__, PRESENTER=Path("missing"), start_play=Mock(side_effect=result)), \
                    patch.object(subprocess, "Popen", side_effect=AssertionError("started 4:3 play")), \
                    redirect_stderr(StringIO()):
                launch(args, Path("movie"), None, replay, bytes(2048), Mock(handle=True), None, None, None,
                       render=None, recovering=False, stop_requested=None)

        with self.assertRaisesRegex(ValueError, r"no Vulkan.*uses widescreen"):
            play(OSError("no Vulkan"))
        game = Mock()
        game.poll.return_value = game.wait.return_value = 0
        for view, started in ((None, "4:3"), ([1280, 800], r"widescreen \(shape 1280:800\)")):
            with self.subTest(view=view), self.assertRaisesRegex(
                    ValueError, rf"^the game started in {started}, but this recording uses widescreen \(shape 16:9\)$"):
                play([(game, view)])

    def test_name_of_a_view(self):
        """Only the shape of a 16:9 window has numbers. Any other one can come from two kinds of movie."""
        name = PLAY["view_name"]
        for view, text in ((None, "4:3"), ([146, 81], "16:9 widescreen"), ([73, 45], "widescreen"),
                           ([16, 9], "widescreen"), ([65535, 36377], "widescreen")):
            with self.subTest(view=view):
                self.assertEqual(name(view), text)

    def test_game_reports_its_view(self):
        start = PLAY["start_play"]
        program = ("import os, struct; "
                   "os.write(int(os.environ['CONKER_READY_FD']), b'1' + struct.pack('<ii', %s))")
        for options, reported, view in (([], "1, 1", None), (["--interpolation"], "1, 1", None),
                                        (["--widescreen"], "292, 216", None), (["--widescreen"], "16, 9", [16, 9]),
                                        (["--widescreen=1280:800"], "1280, 800", [1280, 800])):
            with self.subTest(options=options, reported=reported), PLAY["socket_pair"]() as (ready, child):
                game, actual = start([sys.executable, "-c" + program % reported, *options], dict(os.environ), (),
                                     ready, child)
                game.wait(timeout=10)
                self.assertEqual(actual, view)
        with PLAY["socket_pair"]() as (ready, child), self.assertRaisesRegex(OSError, "reported its view"):
            start([sys.executable, "-cimport os; os.write(int(os.environ['CONKER_READY_FD']), b'1abc')",
                   "--widescreen"], dict(os.environ), (), ready, child)


if __name__ == "__main__":
    unittest.main(argv=sys.argv[:1])
