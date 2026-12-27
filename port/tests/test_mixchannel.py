"""The volume channel of the shadow mix (ADR 0022).

The launcher sends the Music, Effects and Speech volumes only in ordinary play. This test covers the parts that run
without a game: the launcher's end of the channel (front_control.MixChannel and MenuControl), and the paths that run
the game for a check. port/launcher/play/tests/compare_play.py runs both launchers with a fake game, in ordinary play
and in --record, --replay and --recover. tests/test_oracleenv.c proves that the game itself ignores the channel in
every replay (host_getenv).
"""
from contextlib import redirect_stderr
from io import StringIO
from pathlib import Path
import re
import socket
import subprocess
import sys
import threading
import unittest

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "port/oracle"))
sys.path.insert(0, str(ROOT / "port/tools"))
import check_attract  # noqa: E402
from front_control import MIX_KEYS, MenuControl, MixChannel, mix_volume  # noqa: E402

# The only files that may name the shadow's own check option: the game's reader, its unit test and the documents.
CHECK_OPTION_FILES = {"port/src/audio/mixshadow.c", "port/src/replay/oracle.c", "port/include/port/mixshadow.h", "port/tests/test_mixshadow.c", "port/tests/test_mixchannel.py",
                      "port/tools/frontcheck.py"}
# The game's end of the volume channel, the two launchers, their fake game and their tests.
CHANNEL_FILES = {"port/src/audio/mixshadow.c", "port/include/port/mixshadow.h", "port/src/platform/host_win32.c", "port/include/port/host.h",
                 "port/tests/test_mixshadow.c", "port/tests/test_oracleenv.c", "port/tests/test_mixchannel.py",
                 "port/tests/test_livechannels.c",
                 "port/tools/frontcheck.py", "port/tools/play", "port/tools/front_control.py",
                 "port/launcher/play/launch.cpp", "port/launcher/play/menu.h",
                 "port/launcher/play/tests/fake_game.cpp", "port/launcher/play/tests/compare_play.py"}


class MixChannelTest(unittest.TestCase):
    def pair(self):
        a, b = socket.socketpair(socket.AF_UNIX, socket.SOCK_SEQPACKET)
        b.settimeout(1)
        self.addCleanup(a.close)
        self.addCleanup(b.close)
        return a, b

    def test_volume_text(self):
        for text, value in (("0", 0), ("7", 7), ("100", 100), ("30", 30)):
            self.assertEqual(mix_volume(text), value)
        for text in (None, "", "101", "007", "-1", " 5", "5 ", "abc", "1e2", 30):
            self.assertEqual(mix_volume(text), 100, text)

    def test_sends_only_a_change(self):
        launcher, game = self.pair()
        mix = MixChannel(launcher)
        mix.send({"audio.volume": "40"})  # all 100: the game starts there
        mix.send({"audio.music": "100", "audio.effects": "30"})
        mix.send({"audio.music": "100", "audio.effects": "30", "audio.speech": "100"})
        mix.send({"audio.speech": "0", "audio.effects": "30"})
        mix.send({})
        self.assertEqual([game.recv(64) for _ in range(3)], [b"100 30 100", b"100 30 0", b"100 100 100"])
        game.settimeout(.05)
        with self.assertRaises(TimeoutError):
            game.recv(64)

    def test_a_closed_game_stops_the_channel(self):
        launcher, game = self.pair()
        mix = MixChannel(launcher)
        game.close()
        with redirect_stderr(StringIO()) as said:
            mix.send({"audio.music": "0"})
        self.assertIn("Cannot send the volumes to the game:", said.getvalue())
        self.assertIsNone(mix.channel)

    def menu(self, mix, settings=None):
        view, presenter = self.pair()
        renderer = type("Renderer", (), {"poll": lambda self: None, "wait": lambda self, timeout: 0})()
        return view, MenuControl(presenter, None, renderer=renderer, replay=mix is None, settings=settings, mix=mix)

    def test_menu_of_the_presenter(self):
        launcher, game = self.pair()
        view, menu = self.menu(MixChannel(launcher))
        for message in (b"open", b"mix 40 100 100", b"mix 40 100 100", b"mix 40 0 7", b"close"):
            view.sendall(message)
        self.assertTrue(menu.wait(None))
        self.assertEqual([game.recv(64) for _ in range(2)], [b"40 100 100", b"40 0 7"])
        for bad in (b"mix 1 2", b"mix 1 2 3 4", b"mix "):
            view.sendall(bad)
            with self.assertRaisesRegex(ValueError, "Unrecognized menu command"):
                menu.wait(None)

    def test_a_full_channel_never_blocks_the_menu(self):
        # The game reads the channel only when an audio task starts, and it runs none while its menu is open. A slider
        # that moves for a long time fills the channel: the menu must still take Close, and the latest volumes must
        # reach the game after it reads again.
        launcher, game = self.pair()
        mix = MixChannel(launcher)
        view, menu = self.menu(mix)
        changes = [f"mix {n % 101} {(n * 7) % 101} {(n * 13) % 101}".encode() for n in range(1, 2001)]
        result = []

        def presenter():
            for message in (b"open", *changes, b"close"):
                view.sendall(message)

        sender = threading.Thread(target=presenter, daemon=True)
        worker = threading.Thread(target=lambda: result.append(menu.wait(None)), daemon=True)
        sender.start()
        worker.start()
        worker.join(20)
        self.assertFalse(worker.is_alive(), "the menu blocked on the full volume channel")
        self.assertEqual(result, [True])
        game.settimeout(0)
        received = []
        while True:
            try:
                received.append(game.recv(64))
            except BlockingIOError:
                break
        self.assertLess(len(received), len(changes))  # the channel was full
        self.assertTrue(menu.wait(None))  # the next pad boundary sends the latest volumes
        self.assertEqual(game.recv(64), changes[-1][4:])

    def test_menu_of_a_replay_sends_nothing(self):
        # A replay has no channel (mix=None): the menu takes the message and sends nothing.
        view, menu = self.menu(None)
        for message in (b"open", b"mix 0 0 0", b"close"):
            view.sendall(message)
        self.assertTrue(menu.wait(None))

    def test_keys(self):
        self.assertEqual(MIX_KEYS, ("audio.music", "audio.effects", "audio.speech"))
        table = (ROOT / "port/front/options.cpp").read_text(encoding="utf-8")
        for key in MIX_KEYS:
            section, name = key.split(".")
            self.assertRegex(table, rf'\{{"{section}", "{name}", "\w+", &Options::\w+, Type::Integer, 100,\s*'
                                    r'\{\}, 0, 100, Process::Mix, true, false, false, "%d%%", false, false, false, true\}')


class SilentInChecksTest(unittest.TestCase):
    """Each path that runs the game for a check or a gate leaves the shadow off."""

    def test_check_attract_drops_the_channel_and_the_check_option(self):
        env = check_attract.replay_environment({"PORT_LIVE_MIX_FD": "5", "PORT_ORACLE_MIX": "0,0,0,force",
                                                "PORT_ORACLE_MIX_OUT": "x", "PATH": "/bin"})
        self.assertEqual(env, {"PATH": "/bin"})

    def test_no_tool_or_check_names_the_channel(self):
        """Only the launchers open the channel, and only the evidence of the shadow names the check option. So the
        repository's gates and checks (rt64gate.py, check_attract.py, check_campaign.py, orccompare.py, the Wine
        tests, the replays of the tests) run the game without both."""
        files = subprocess.run(["git", "-C", str(ROOT), "ls-files", "--cached", "--others", "--exclude-standard", "port",
                                "tools", "docs"], check=True,
                               capture_output=True, text=True).stdout.split()
        named = {"PORT_ORACLE_MIX": set(), "PORT_LIVE_MIX_FD": set()}
        for name in files:
            path = ROOT / name
            if path.suffix in (".md", ".txt") or not path.is_file() or path.is_symlink():
                continue
            try:
                text = path.read_text(encoding="utf-8")
            except UnicodeDecodeError:
                continue
            for option, found in named.items():
                if re.search(rf"\b{option}", text):
                    found.add(name)
        self.assertLessEqual(named["PORT_ORACLE_MIX"], CHECK_OPTION_FILES)
        self.assertLessEqual(named["PORT_LIVE_MIX_FD"], CHANNEL_FILES)
        for gate in ("port/tools/rt64gate.py", "port/oracle/check_attract.py", "port/oracle/check_campaign.py",
                     "port/toolchain/windows/wine-tests.sh"):
            self.assertNotIn(gate, named["PORT_LIVE_MIX_FD"] | named["PORT_ORACLE_MIX"])

    def test_play_opens_the_channel_in_ordinary_play_only(self):
        """Both launchers open the channel under the predicate of ordinary play (sound_on), and not with --frames:
        not in a replay, not in a recovery (a replay too), not with --record and not in a run of a fixed length.
        compare_play.py runs these cases."""
        play = (ROOT / "port/tools/play").read_text(encoding="utf-8")
        start = play.index('env["PORT_LIVE_MIX_FD"]')
        self.assertIn("if mixes:", play[start - 200:start])
        self.assertIn("mixes = bool(args.audio and not replay and (not args.record or default_record) and "
                      "not args.frames)", play)
        native = (ROOT / "port/launcher/play/launch.cpp").read_text(encoding="utf-8")
        start = native.index('env.set("PORT_LIVE_MIX_FD"')
        self.assertIn("if (mixes) {", native[start - 200:start])
        self.assertIn("const bool mixes = *args_.audio && ordinary && !(args_.frames && *args_.frames);", native)
        self.assertIn("const bool ordinary = !replay && (!args_.record || default_record);", native)


if __name__ == "__main__":
    unittest.main()
