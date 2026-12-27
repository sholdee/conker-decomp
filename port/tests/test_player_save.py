"""The player's save through the launcher, with a stand-in for the game. No GPU, SDL, ROM or real profile."""
from contextlib import ExitStack, contextmanager, redirect_stderr
from datetime import datetime
import errno
import hashlib
from io import StringIO
import os
from pathlib import Path, PureWindowsPath
import re
import runpy
import shutil
import signal
import stat
import subprocess
import sys
import tempfile
import threading
import time
from types import SimpleNamespace
import unittest
from unittest.mock import Mock, patch

PORT = Path(__file__).resolve().parents[1]
play = runpy.run_path(str(PORT / "tools/play"))
native_movie = play["native_movie"]
import oschannel
import player_save
from player_save import BLANK, PlayerSave

# The game writes the blocks in TEST_BLOCKS, one in front of each controller read, as "number:byte" words.
GAME = """
import os, struct, sys, time
env = os.environ
os.write(int(env["CONKER_READY_FD"]), b"1")
path = env.get("PORT_LIVE_EEPROM")
image = bytearray(open(path, "rb").read() if path else bytes([255]) * 2048)
with open(env["TEST_GAME_LOG"], "wb") as log:
    log.write(image)
save = env.get("PORT_LIVE_SAVE_FD")
pads = int(env["PORT_LIVE_PAD_FD"])
movie = "PORT_LIVE_MOVIE" in env
blocks = [[int(n) for n in word.split(":")] for word in env["TEST_BLOCKS"].split()]
with os.fdopen(pads, "rb") as commands:
    read = 0
    while True:
        if read < len(blocks):
            block, value = blocks[read]
            image[block * 8:block * 8 + 8] = bytes([value]) * 8
            if save:
                os.write(int(save), bytes([block]) + bytes([value]) * 8)
        elif env["TEST_END"] == "crash":
            os._exit(9)
        elif env["TEST_END"] == "quit" and not movie:
            break
        # Version 6 (port/src/platform/cont.c): the device changes after each state, none here.
        device = movie and int(env.get("PORT_LIVE_MOVIE_VERSION", "0")) >= 6
        os.write(pads, struct.pack("<4i3f", 12, 5, 0, 0, 1, read, 0) + bytes(2 * device) if movie else bytes([1]))
        command = commands.read(1) if movie else bytes([1])
        if command == bytes(1):
            os.write(pads, image)
            if env["TEST_END"] == "late crash":
                os._exit(9)
            if env["TEST_END"] == "hang":
                time.sleep(60)
            break
        if command == bytes([3]):
            count, = struct.unpack("<H", commands.read(2))
            commands.read(4 * count)
        words = 16 if env.get("PORT_LIVE_PADS") else 4  # four words with a boot mask (port/src/platform/cont.c)
        assert len(commands.read(words)) == words
        read += 1
"""


def image_of(blocks, start=BLANK):
    image = bytearray(start)
    for block, value in blocks:
        image[block * 8:block * 8 + 8] = bytes([value]) * 8
    return bytes(image)


def story(slot, value):
    """The blocks of one story save, as save_writeSlot writes them: the last one is invalid first."""
    first = 4 + 16 * slot
    return [(first + 15, 0xFE)] + [(first + n, value) for n in range(16)]


def no_space():
    return OSError(errno.ENOSPC, "No space left on device")


class Folder(unittest.TestCase):
    def setUp(self):
        work = tempfile.TemporaryDirectory()
        self.addCleanup(work.cleanup)
        self.work = Path(work.name).resolve()
        self.save = self.work / "data/sloprano64/sloprano64-us.eep"
        self.older = self.save.with_name(self.save.name + ".bak")
        self.enterContext(patch.object(player_save, "QUIET", .05))
        self.report = StringIO()
        self.enterContext(redirect_stderr(self.report))

    def put(self, data):
        self.save.parent.mkdir(parents=True, exist_ok=True)
        self.save.write_bytes(data)

    @contextmanager
    def full_disk(self):
        """No write reaches the disk after the game starts."""
        connect = PlayerSave.connect
        with ExitStack() as stack:
            def full(*args):
                stack.enter_context(patch.object(player_save.os, "fsync", side_effect=no_space()))
                return connect(*args)

            stack.enter_context(patch.object(PlayerSave, "connect", full))
            yield

    def names(self):
        return sorted(path.name for path in self.save.parent.iterdir())


class SaveFile(Folder):
    """The file rules, without a launcher."""
    def game(self, repair=True):
        """Return the save and the game's end of its channel."""
        save = PlayerSave(self.save, repair)
        env, handles, launch = {}, [], ExitStack()
        save.connect(env, handles, launch)
        self.assertEqual(env["PORT_LIVE_SAVE_FD"], str(handles[0]))

        def end():
            launch.close()
            save.close()

        def clean():  # after a failed test too: an open channel keeps the thread and its lock
            launch.close()
            save.thread.join(5)
            save.stack.close()

        self.addCleanup(clean)
        return save, env, lambda blocks: [os.write(handles[0], bytes([b]) + bytes([v]) * 8) for b, v in blocks], end

    def until(self, test):
        deadline = time.monotonic() + 5
        while not test():
            self.assertLess(time.monotonic(), deadline)
            time.sleep(.005)

    def test_first_start_makes_no_file_before_the_first_save(self):
        save, env, write, end = self.game()
        self.assertNotIn("PORT_LIVE_EEPROM", env)
        self.assertEqual(self.names(), ["sloprano64-us.eep.lock"])
        write(story(3, 7))
        self.until(self.save.exists)  # during play, not at the end
        self.assertEqual(self.save.read_bytes(), image_of(story(3, 7)))
        end()
        self.assertFalse(self.older.exists())

    def test_the_older_copy_is_the_save_that_the_session_found(self):
        first = image_of(story(0, 1))
        self.put(first)
        save, env, write, end = self.game()
        self.assertEqual(env["PORT_LIVE_EEPROM"], str(self.save))
        for value in (2, 3):
            write(story(1, value))
            self.until(lambda: self.save.read_bytes() == image_of(story(1, value), first))
            self.assertEqual(self.older.read_bytes(), first)
        end()

    def test_no_change_writes_nothing(self):
        self.put(image_of([(0, 5)]))
        before = self.save.stat()
        save, env, write, end = self.game()
        self.assertEqual(self.names(), ["sloprano64-us.eep", "sloprano64-us.eep.lock"])
        write([(0, 5)])
        end()
        self.assertEqual(self.save.stat().st_ino, before.st_ino)
        self.assertFalse(self.older.exists())

    def test_torn_messages_and_a_message_at_the_end_count(self):
        save, env, write, end = self.game()
        fd = int(env["PORT_LIVE_SAVE_FD"])
        for byte in bytes([9]) + b"eeprom\0\xff":
            os.write(fd, bytes([byte]))
        write([(255, 3)])
        end()
        self.assertEqual(self.save.read_bytes()[72:80], b"eeprom\0\xff")
        self.assertEqual(self.save.read_bytes()[-8:], bytes([3]) * 8)

    def test_unfinished_settings_keep_their_old_bytes(self):
        start = image_of([(b, 1) for b in range(4)] + [(b, 1) for b in range(0x44, 0x52)])
        for blocks in (range(0, 4), range(0x44, 0x52)):
            for count in (1, len(blocks) - 1, len(blocks)):
                with self.subTest(first=blocks.start, count=count):
                    self.put(start)
                    save, env, write, end = self.game()
                    written = story(0, 4) + [(b, 2) for b in blocks[:count]]
                    write(written)
                    end()
                    want = written if count == len(blocks) else story(0, 4)
                    self.assertEqual(self.save.read_bytes(), image_of(want, start))

    def test_a_pause_in_the_middle_of_the_settings_writes_them_later(self):
        save, env, write, end = self.game()
        write(story(0, 4) + [(0, 2), (1, 2)])
        self.until(self.save.exists)
        self.assertEqual(self.save.read_bytes(), image_of(story(0, 4)))
        write([(2, 2), (3, 2)])
        end()
        self.assertEqual(self.save.read_bytes(), image_of(story(0, 4) + [(b, 2) for b in range(4)]))

    def test_damaged_file_moves_aside_and_the_older_copy_takes_its_place(self):
        older = image_of(story(0, 1))
        for size in (0, 2047, 2049, 296960):
            for copy in (older, None, b"short"):
                with self.subTest(size=size, copy=copy and len(copy)):
                    self.put(bytes(size))
                    if copy:
                        self.older.write_bytes(copy)
                    save, env, write, end = self.game()
                    end()
                    aside, = self.save.parent.glob("*.eep.damaged-*")
                    self.assertEqual(aside.read_bytes(), bytes(size))
                    self.assertEqual(bytes(save.image), older if copy == older else BLANK)
                    self.assertEqual(self.save.exists(), copy == older)
                    self.assertIn(f"it has {size} bytes", self.report.getvalue())
                    for path in self.save.parent.iterdir():
                        path.unlink()

    def test_a_link_to_a_missing_file_names_the_copy_beside_it(self):
        target = self.work / "drive/saves/mine.eep"
        self.save.parent.mkdir(parents=True)
        self.save.symlink_to(target)
        for copy in (image_of(story(0, 1)), b"short", None):
            if copy:
                self.older.write_bytes(copy)
            else:
                self.older.unlink()
            named = f"An older copy is {self.older}" if copy and len(copy) == 2048 else ""
            with self.subTest(copy=copy and len(copy)):
                with self.assertRaises(ValueError) as error:
                    PlayerSave(self.save, True)
                self.assertIn(f"the link {self.save} needs the folder {target.parent}, which does not exist. "
                              f"{named or 'Choose'}", str(error.exception))
                self.assertEqual("older copy" in str(error.exception), bool(named))
                self.assertFalse((self.work / "drive").exists())
                target.parent.mkdir(parents=True)
                self.report.seek(0)
                self.report.truncate(0)
                save = PlayerSave(self.save, True)
                save.close()
                self.assertEqual(save.image, BLANK)
                self.assertEqual(self.report.getvalue(), f"The save {target} is missing.\n"
                                 f"{named or 'There is no older copy'}. The game starts with a blank save.\n")
                shutil.rmtree(self.work / "drive")
        target.parent.mkdir(parents=True)
        target.with_name("mine.eep.sloprano64.bak").write_bytes(image_of([(9, 9)]))
        PlayerSave(self.save, True).close()  # The launcher's own copy beside the target comes back.
        self.assertEqual(target.read_bytes(), image_of([(9, 9)]))

    def test_a_folder_link_to_nothing_stops_before_play(self):
        folder = self.save.parent
        for link in (folder.parent, folder):
            with self.subTest(link=link.name):
                link.parent.mkdir(exist_ok=True)
                link.symlink_to(self.work / "drive")
                with self.assertRaisesRegex(ValueError, f"the link {link} needs the folder {self.work / 'drive'}"):
                    PlayerSave(self.save, True)
                self.assertFalse((self.work / "drive").exists())
                link.unlink()

    def test_a_linked_file_of_another_size_is_never_moved(self):
        target = self.work / "emulator/game.sra"
        target.parent.mkdir()
        self.save.parent.mkdir(parents=True)
        self.save.symlink_to(target)
        good = image_of(story(0, 1))
        own = target.with_name("game.sra.sloprano64.bak")
        for data, reason in ((b"e" * 296960, "it has 296960 bytes"), (bytes(2048), "it has only zeros")):
            for copy in (None, self.older, own):
                with self.subTest(reason=reason, copy=copy):
                    target.write_bytes(data)
                    if copy:
                        copy.write_bytes(good)
                    words = f"An older copy is {copy}" if copy else "Choose"
                    with self.assertRaisesRegex(ValueError, f"{target}: {reason}[^.]*. {words}"):
                        PlayerSave(self.save, True)
                    self.assertEqual(target.read_bytes(), data)
                    self.assertTrue(self.save.is_symlink())
            for copy in (self.older, own):
                copy.unlink()
        self.assertEqual(sorted(path.name for path in target.parent.iterdir()), ["game.sra", "game.sra.lock"])

    def test_the_launchers_own_files_are_no_choice(self):
        self.put(BLANK)
        own = [self.older, self.save.with_name(self.save.name + ".tmp"), self.work / "mine.eep.sloprano64.bak",
               self.work / "mine.eep.sloprano64.tmp"]
        for path in own:
            path.write_bytes(image_of(story(0, 1)))
        link, hard = self.work / "link.eep", self.work / "hard.eep"
        link.symlink_to(self.older)
        os.link(self.older, hard)
        before = {path: path.read_bytes() for path in self.work.rglob("*") if path.is_file()}
        missing = self.work / "NEW.EEP.SLOPRANO64.BAK"  # as Windows can write the name
        with patch.object(oschannel, "player_save", lambda: self.save):
            for path in (*own, link, hard, missing, Path(os.path.relpath(self.older))):
                with self.subTest(path=path), self.assertRaisesRegex(ValueError, "Copy this file to another name"):
                    PlayerSave(path)
            self.assertEqual({path: path.read_bytes() for path in self.work.rglob("*") if path.is_file()}, before)
            self.older.unlink()  # The first session with a change makes it.
            with self.assertRaisesRegex(ValueError, "Copy this file to another name"):
                PlayerSave(self.older)
            self.assertFalse(self.older.exists())
            mine = self.work / "mine.eep.bak"  # A name like this elsewhere is the player's own.
            mine.write_bytes(BLANK)
            PlayerSave(mine).close()

    def test_the_save_keeps_its_access_rights(self):
        for mode in (0o600, 0o664):
            self.put(BLANK)
            self.save.chmod(mode)
            save, env, write, end = self.game()
            write([(9, 9)])
            end()
            self.assertEqual(self.save.read_bytes(), image_of([(9, 9)]))
            for path in (self.save, self.older):
                self.assertEqual(stat.S_IMODE(path.stat().st_mode), mode)
            self.save.unlink()
            PlayerSave(self.save, True).close()  # The older copy comes back with them.
            self.assertEqual(stat.S_IMODE(self.save.stat().st_mode), mode)

    def test_a_read_only_older_copy_comes_back_writable(self):
        self.put(BLANK)
        self.save.unlink()
        self.older.write_bytes(image_of(story(0, 1)))
        self.older.chmod(0o400)
        for start in range(2):
            PlayerSave(self.save, True).close()
            self.assertEqual(stat.S_IMODE(self.save.stat().st_mode), 0o600)
        self.assertEqual(self.save.read_bytes(), image_of(story(0, 1)))

    def test_a_disk_without_access_rights(self):
        # FAT has none, so the change of the rights fails there.
        self.put(image_of(story(0, 1)))
        new = self.save.with_name("new")
        with patch.object(Path, "chmod", side_effect=PermissionError(errno.EPERM, "Operation not permitted")) as change:
            player_save.write_new(new, BLANK, self.save)
        change.assert_called_once()
        self.assertEqual(new.read_bytes(), BLANK)

    def test_two_damaged_files_in_one_second_both_stay(self):
        with patch.object(player_save, "datetime", Mock(now=lambda: datetime(2026, 12, 19, 9, 30, 5))):
            for data in (b"one", b"two", b"three"):
                self.put(data)
                PlayerSave(self.save, True).close()
        self.assertEqual({path.read_bytes() for path in self.save.parent.glob("*.damaged-*")},
                         {b"one", b"two", b"three"})

    def test_no_start_is_blank_without_a_message_while_a_copy_exists(self):
        """Each state of the two files, a crash or a full disk at each step of a start, then one clean start."""
        class Crash(BaseException):
            pass

        def start(error=None, step=None):
            """Return the image, or None after an error, and the number of steps."""
            count = 0

            def stop_at(call):
                def run(*args):
                    nonlocal count
                    count += 1
                    if count - 1 == step:
                        raise error
                    return call(*args)
                return run

            with (patch.object(os, "replace", stop_at(os.replace)), patch.object(os, "fsync", stop_at(os.fsync)),
                  patch.object(player_save, "report", stop_at(player_save.report)),
                  patch.object(Path, "rename", lambda path, to, call=Path.rename: stop_at(call)(path, to))):
                try:
                    save = PlayerSave(self.save, True)
                except (Crash, ValueError):
                    return None, count
            save.close()
            return bytes(save.image), count

        self.save.parent.mkdir(parents=True)
        good, older = image_of(story(0, 1)), image_of(story(0, 2))
        bad = b"short", BLANK + b"more", bytes(player_save.SIZE)
        for main in (None, good, *bad):
            for copy in (None, older, *bad):
                for error in (Crash(), no_space()):
                    for step in range(20):
                        for path in self.save.parent.iterdir():
                            path.unlink()
                        for path, data in ((self.save, main), (self.older, copy)):
                            if data is not None:
                                path.write_bytes(data)
                        steps = start(error, step)[1]
                        self.report.truncate(0)
                        image = start()[0]
                        case = [data and data[:6] for data in (main, copy)], error, step
                        left = [path.read_bytes() for path in self.save.parent.iterdir()]
                        self.assertLessEqual({main, copy} - {None}, set(left), case)  # never deleted
                        self.assertEqual(image, good if main == good else older if copy == older else BLANK, case)
                        if image == BLANK and (main, copy) != (None, None):
                            self.assertIn("starts with a blank save", self.report.getvalue(), case)
                        if steps <= step:
                            break
                    self.assertLess(step, 19)

    def test_a_missing_save_gets_the_older_copy(self):
        self.put(BLANK)
        self.save.unlink()
        self.older.write_bytes(image_of(story(0, 1)))
        save, env, write, end = self.game()
        self.assertEqual(env["PORT_LIVE_EEPROM"], str(self.save))
        self.assertIn("is missing.\nThe game starts with the older copy", self.report.getvalue())
        write(story(1, 2))
        end()
        self.assertEqual(self.save.read_bytes(), image_of(story(1, 2), image_of(story(0, 1))))
        self.assertEqual(self.older.read_bytes(), image_of(story(0, 1)))

    def test_each_blank_start_after_a_damaged_save_says_so(self):
        self.put(b"damaged")
        for text in ("is damaged", "is missing", "is missing"):
            self.report.truncate(0)
            PlayerSave(self.save, True).close()
            self.assertRegex(self.report.getvalue(), f"{text}(.|\n)*starts with a blank save")
        save, env, write, end = self.game()
        write(story(0, 1))
        end()
        self.report.truncate(0)
        PlayerSave(self.save, True).close()
        self.assertEqual(self.report.getvalue().strip("\0"), "")

    def test_a_damaged_older_copy_moves_aside(self):
        for number, damaged in enumerate((b"short", None)):
            self.put(image_of(story(0, 1)))
            if damaged:
                self.older.write_bytes(damaged)
            else:
                self.older.unlink()
                self.older.mkdir()
            for value in (2, 3):
                save, env, write, end = self.game()
                write(story(1, value))
                end()
            self.assertIn(f"The older copy {self.older} is damaged", self.report.getvalue())
            self.assertEqual(self.older.read_bytes(), image_of(story(1, 2), image_of(story(0, 1))))
            aside = list(self.save.parent.glob("*.bak.damaged-*"))
            self.assertEqual(len(aside), number + 1)
            self.assertIn(damaged, [path.is_file() and path.read_bytes() or None for path in aside])

    def test_the_files_beside_a_chosen_file_stay(self):
        target = self.work / "target.eep"
        target.write_bytes(BLANK)
        link = self.save.with_name("link.eep")
        self.put(BLANK)
        link.symlink_to(target)
        for save, real, repair in ((self.save, self.save, False), (link, target, True)):
            with self.subTest(repair=repair):
                mine = [real.with_name(real.name + end) for end in (".bak", ".tmp")]
                for path in mine:
                    path.write_bytes(b"mine")
                with patch.object(self, "save", save):
                    game, env, write, end = self.game(repair)
                write([(9, 9)])
                end()
                self.assertEqual([path.read_bytes() for path in mine], [b"mine", b"mine"])
                self.assertEqual(real.read_bytes(), image_of([(9, 9)]))
                self.assertEqual(real.with_name(real.name + ".sloprano64.bak").read_bytes(), BLANK)
                self.assertFalse(real.with_name(real.name + ".sloprano64.tmp").exists())

    def test_a_chosen_file_is_never_moved(self):
        self.put(b"notes")
        with self.assertRaisesRegex(ValueError, "it has 5 bytes, not 2048.*--no-save"):
            PlayerSave(self.save)
        self.assertEqual(self.save.read_bytes(), b"notes")
        self.put(bytes(player_save.SIZE))
        with self.assertRaisesRegex(ValueError, "it has only zeros"):
            PlayerSave(self.save)
        self.assertEqual(self.names(), ["sloprano64-us.eep", "sloprano64-us.eep.lock"])
        with self.assertRaisesRegex(ValueError, "missing"):
            PlayerSave(self.work / "missing/mine.eep")

    def test_two_games_cannot_use_one_save(self):
        self.put(image_of([(0, 1)]))
        program = ("import sys; sys.path.insert(0, sys.argv[1])\nfrom pathlib import Path\n"
                   "from player_save import PlayerSave\nsave = PlayerSave(Path(sys.argv[2]), True)\n"
                   "print('open', flush=True)\nsys.stdin.read()")
        other = subprocess.Popen([sys.executable, "-c", program, PORT / "tools", self.save],
                                 stdin=subprocess.PIPE, stdout=subprocess.PIPE)
        self.addCleanup(other.communicate)
        self.assertEqual(other.stdout.readline().strip(), b"open")
        with self.assertRaisesRegex(ValueError, "another game uses it. Close the other game, choose"):
            PlayerSave(self.save, True)
        other.kill()  # A crash releases the lock.
        other.wait()
        PlayerSave(self.save, True).close()

    @unittest.skipUnless(hasattr(os, "geteuid") and os.geteuid(), "root ignores permissions")
    def test_read_only_file_or_folder_stops_before_play(self):
        self.put(image_of([(0, 1)]))
        self.save.chmod(0o400)
        with self.assertRaisesRegex(ValueError, "read-only"):
            PlayerSave(self.save, True)
        self.save.chmod(0o600)
        self.save.parent.chmod(0o500)
        self.addCleanup(self.save.parent.chmod, 0o700)
        for lock in (True, False):  # with the lock file of an earlier game, and without it
            with self.subTest(lock=lock):
                self.assertEqual(self.save.with_name(self.save.name + ".lock").exists(), lock)
                with self.assertRaisesRegex(ValueError, "Permission denied"):
                    PlayerSave(self.save, True)
            self.save.parent.chmod(0o700)
            self.save.with_name(self.save.name + ".lock").unlink(missing_ok=True)
            self.save.parent.chmod(0o500)

    def test_a_full_disk_at_the_start_stops_before_play(self):
        self.put(image_of([(0, 1)]))

        def fsync(fd):
            if os.fstat(fd).st_size >= player_save.SIZE:  # An empty file fits on a full disk.
                raise no_space()

        with patch.object(os, "fsync", fsync), self.assertRaisesRegex(ValueError, "disk is full. Free some space. C"):
            PlayerSave(self.save, True)
        self.assertEqual(self.names(), ["sloprano64-us.eep", "sloprano64-us.eep.lock"])

    def test_each_write_is_flushed_before_its_rename(self):
        self.put(BLANK)
        save = PlayerSave(self.save, True)
        self.addCleanup(save.close)
        save.image[0] = 1
        calls = []

        def fsync(fd):
            info = os.fstat(fd)
            calls.append("folder" if stat.S_ISDIR(info.st_mode) else info.st_size)

        def replace(source, target, call=os.replace):
            calls.append((source.name, target.name))
            call(source, target)

        with patch.object(os, "fsync", fsync), patch.object(os, "replace", replace):
            self.assertTrue(save.write())
            first, calls[:] = calls[:], []
            save.image[0] = 2
            self.assertTrue(save.write())
        name = self.save.name
        main = [2048, (name + ".tmp", name), "folder"]
        self.assertEqual(first, [2048, (name + ".tmp", name + ".bak"), "folder", *main])
        self.assertEqual(calls, main)  # One older copy for each session is enough.

    def test_the_parent_of_each_new_folder_is_flushed(self):
        flushed = []
        with patch.object(oschannel, "flush_folder", flushed.append):
            PlayerSave(self.save, True).close()
            self.assertEqual(flushed, [self.work, self.work / "data"])
            PlayerSave(self.save, True).close()
        self.assertEqual(len(flushed), 2)

    def test_a_folder_that_cannot_be_flushed_is_no_lost_save(self):
        self.put(BLANK)

        def fsync(fd, call=os.fsync):
            if stat.S_ISDIR(os.fstat(fd).st_mode):
                raise OSError(errno.EINVAL, "Invalid argument")
            call(fd)

        save, env, write, end = self.game()
        with patch.object(os, "fsync", fsync):
            write([(9, 9)])
            end()
        self.assertEqual(self.save.read_bytes(), image_of([(9, 9)]))
        self.assertEqual(self.report.getvalue(), "")

    def test_the_save_is_written_without_its_older_copy(self):
        first = image_of([(0, 9)])
        self.put(first)
        blocked = True

        def replace(source, target, call=oschannel.replace):
            if blocked and target == self.older:
                raise PermissionError(errno.EACCES, "Permission denied")
            call(source, target)

        save, env, write, end = self.game()
        with patch.object(oschannel, "replace", replace):
            for value in (1, 2):
                write([(9, value)])
                self.until(lambda: self.save.read_bytes() == image_of([(9, value)], first))
            self.assertEqual(self.report.getvalue().count("Cannot write the older copy"), 1)
            blocked = False
            write([(9, 3)])
            end()
        self.assertEqual(self.older.read_bytes(), first)
        self.assertNotIn("Cannot write the save", self.report.getvalue())

    def test_an_unexpected_error_does_not_stop_the_reading(self):
        for recovers in (True, False):
            with self.subTest(recovers=recovers), patch.object(player_save, "RETRY", .05):
                self.save.unlink(missing_ok=True)
                save, env, write, end = self.game()
                with patch.object(save, "write", side_effect=RuntimeError("broken")) as tries:
                    write([(1, 1)])
                    self.until(lambda: tries.call_count >= 2)
                    write([(9, 9)] * 2000)  # more than the channel holds
                    if not recovers:
                        with self.assertRaisesRegex(ValueError, "last save is lost.*broken"):
                            end()
                if recovers:
                    end()
                    self.assertEqual(self.save.read_bytes(), image_of([(1, 1), (9, 9)]))
                self.assertIn("broken. The launcher tries again", self.report.getvalue())

    def test_a_part_of_a_block_at_the_end_is_reported(self):
        save, env, write, end = self.game()
        write([(9, 9)])
        os.write(int(env["PORT_LIVE_SAVE_FD"]), bytes(5))
        end()
        self.assertEqual(self.save.read_bytes(), image_of([(9, 9)]))
        self.assertIn("5 of 9 bytes", self.report.getvalue())

    def test_a_closed_terminal_does_not_stop_the_last_write(self):
        save, env, write, end = self.game()
        with redirect_stderr(Mock(write=Mock(side_effect=BrokenPipeError))) as broken:
            write([(9, 9)])
            os.write(int(env["PORT_LIVE_SAVE_FD"]), bytes(5))  # The thread reports this before it writes.
            end()
            broken.write.assert_called()
        self.assertEqual(self.save.read_bytes(), image_of([(9, 9)]))

    def test_ctrl_c_does_not_stop_the_last_write(self):
        self.put(BLANK)
        presses = []

        def fsync(fd, call=os.fsync):
            self.until(lambda: save.ending)  # close() catches Ctrl+C from here on.
            presses.append(os.kill(os.getpid(), signal.SIGINT))
            time.sleep(.05)
            call(fd)

        save, env, write, end = self.game()
        before = signal.getsignal(signal.SIGINT)
        with patch.object(os, "fsync", fsync):
            write([(9, 9)])
            try:
                end()
            except KeyboardInterrupt:
                self.fail("Ctrl+C ended the last write")
        self.assertGreater(len(presses), 2)
        self.assertEqual(self.save.read_bytes(), image_of([(9, 9)]))
        self.assertEqual(signal.getsignal(signal.SIGINT), before)
        self.assertEqual(self.report.getvalue(), "")

    def test_the_player_can_give_up_a_disk_that_does_not_answer(self):
        self.put(BLANK)
        answer = threading.Event()
        self.addCleanup(answer.set)
        early = []

        def fsync(fd):
            if answer.is_set():
                return
            self.until(lambda: save.ending)
            early.append(os.kill(os.getpid(), signal.SIGINT))  # before the launcher offers it
            self.until(lambda: "press Ctrl+C" in self.report.getvalue())
            time.sleep(.1)
            early.append(save.given_up)
            os.kill(os.getpid(), signal.SIGINT)
            answer.wait(5)

        save, env, write, end = self.game()
        with patch.object(os, "fsync", fsync), patch.object(player_save, "LAST_WAIT", .3):
            write([(9, 9)])
            with self.assertRaisesRegex(ValueError, "last save is lost.*Ctrl.C ended the wait"):
                end()
            self.assertEqual(early, [None, False])
            self.assertEqual(self.report.getvalue().count(f"The last save is not written to {self.save} yet"), 1)
            self.assertEqual(self.save.read_bytes(), BLANK)
            answer.set()
            save.thread.join(5)

    def test_an_end_without_close_writes_the_save(self):
        # Ctrl+C can come in the few instructions before close(). The game's end of the channel is still open here.
        program = """
import os, sys
sys.path.insert(0, sys.argv[1])
from contextlib import ExitStack
from pathlib import Path
import player_save
save, handles, launch = player_save.PlayerSave(Path(sys.argv[2]), True), [], ExitStack()
save.connect({}, handles, launch)
for block in range(4, 20):
    os.write(handles[0], bytes([block]) + bytes([1]) * 8)
real = player_save.signal.signal
def interrupted(*args):  # Ctrl+C in close(), but before it catches Ctrl+C
    player_save.signal.signal = real
    raise KeyboardInterrupt
if sys.argv[3] == "in close":
    player_save.signal.signal = interrupted
    save.close()
raise KeyboardInterrupt
"""
        for when in ("before close", "in close"):
            with self.subTest(when=when):
                self.save.unlink(missing_ok=True)
                child = subprocess.run([sys.executable, "-c", program, PORT / "tools", self.save, when], timeout=20,
                                       stderr=subprocess.PIPE)
                self.assertNotEqual(child.returncode, 0)
                self.assertTrue(self.save.exists())
                self.assertEqual(self.save.read_bytes(), image_of([(b, 1) for b in range(4, 20)]))

    def test_a_lost_save_is_told_once(self):
        program = """
import errno, os, sys
sys.path.insert(0, sys.argv[1])
from contextlib import ExitStack
from pathlib import Path
import player_save
save, handles = player_save.PlayerSave(Path(sys.argv[2]), True), []
def full(fd):
    raise OSError(errno.ENOSPC, "full")
os.fsync = full
save.connect({}, handles, ExitStack())
os.write(handles[0], bytes([9]) * 9)
try:
    save.close()
except ValueError as error:
    print(error)
"""
        child = subprocess.run([sys.executable, "-c", program, PORT / "tools", self.save], timeout=20,
                               capture_output=True, text=True)
        self.assertIn("The last save is lost", child.stdout)
        self.assertNotIn("The last save is lost", child.stderr)  # nothing more at the exit

    def test_a_recording_with_another_save_is_not_named(self):
        self.put(BLANK)
        save, env, write, end = self.game()
        final = self.work / "final.eep"
        with patch.object(os, "fsync", side_effect=no_space()):
            write([(9, 9)])
            self.until(lambda: save.failure)
            for data, named in ((image_of([(9, 8)]), False), (b"short", False), (image_of([(9, 9)]), True)):
                final.write_bytes(data)
                self.assertEqual("The recording still has this save" in save.lost(final), named)
            final.unlink()
            self.assertNotIn("recording", save.lost(final))
            with self.assertRaisesRegex(ValueError, "last save is lost"):
                end()

    def test_a_movie_keeps_its_own_starting_save(self):
        self.put(BLANK)
        save = PlayerSave(self.save, True)
        self.addCleanup(save.close)
        env = dict(PORT_LIVE_EEPROM="start.eep")
        with ExitStack() as launch:
            save.connect(env, [], launch)
        self.assertEqual(env["PORT_LIVE_EEPROM"], "start.eep")

    def test_full_disk_keeps_the_old_file_and_tries_again(self):
        first = image_of(story(0, 1))
        for recovers in (True, False):
            with self.subTest(recovers=recovers), patch.object(player_save, "RETRY", .05):
                self.put(first)
                self.report.truncate(0)
                tries = []

                def full(fd):
                    tries.append(fd)
                    raise no_space()

                save, env, write, end = self.game()
                with patch.object(player_save.os, "fsync", full):
                    write(story(1, 2))
                    self.until(lambda: len(tries) >= 3)
                    self.assertEqual(self.save.read_bytes(), first)
                    if not recovers:
                        with self.assertRaisesRegex(ValueError, "last save is lost.*disk is full. Free some space$"):
                            end()
                        self.assertEqual(self.save.read_bytes(), first)
                if recovers:
                    end()
                    self.assertEqual(self.save.read_bytes(), image_of(story(1, 2), first))
                self.assertEqual(self.report.getvalue().count("Cannot write the save"), 1)
                self.assertIn(f"Cannot write the save {self.save}: the disk is full. Free some", self.report.getvalue())

    def test_a_crash_at_any_step_leaves_a_whole_save(self):
        old, new = image_of(story(0, 1)), image_of(story(1, 2), image_of(story(0, 1)))
        replace, fsync = oschannel.replace, os.fsync

        class Crash(BaseException):
            pass

        for step in range(12):
            for path in (self.save, self.older):
                path.unlink(missing_ok=True)
            self.put(old)
            count = 0

            def stop_at(call):
                def run(*args):
                    nonlocal count
                    count += 1
                    if count > step:
                        raise Crash
                    return call(*args)
                return run

            save = PlayerSave(self.save, True)
            save.image[:] = new
            try:
                with patch.object(oschannel, "replace", stop_at(replace)), patch.object(os, "fsync", stop_at(fsync)):
                    self.assertTrue(save.write())
                done = True
            except Crash:
                done = False
            save.stack.close()
            with self.subTest(step=step):
                self.assertIn(self.save.read_bytes(), (new,) if done else (old, new))
                self.assertIn(self.older.read_bytes() if self.older.exists() else old, (old,))
        self.assertTrue(done)

    def test_a_link_keeps_its_place(self):
        target = self.work / "synced.eep"
        target.write_bytes(BLANK)
        self.save.parent.mkdir(parents=True)
        self.save.symlink_to(target)
        save, env, write, end = self.game()
        write([(0, 1), (3, 1)])
        end()
        self.assertTrue(self.save.is_symlink())
        self.assertEqual(target.read_bytes(), image_of([(0, 1), (3, 1)]))

    @unittest.skipIf(oschannel.WINDOWS, "POSIX signals")
    def test_a_closed_terminal_writes_the_save_first(self):
        # 16 blocks wait in the channel: while the thread waits for a quiet moment, or while it flushes a file.
        program = """
import os, signal, sys, threading, time
sys.path.insert(0, sys.argv[1])
from contextlib import ExitStack
from pathlib import Path
import player_save
busy, real = threading.Event(), os.fsync
save = player_save.PlayerSave(Path(sys.argv[2]), True)
def fsync(fd):
    busy.set()
    time.sleep(.2)
    real(fd)
os.fsync = fsync
handles = []
save.connect({}, handles, ExitStack())
if sys.argv[4] == "flush":
    os.write(handles[0], bytes([4]) + bytes([1]) * 8)
    busy.wait()
for block in range(4, 20):
    os.write(handles[0], bytes([block]) + bytes([1]) * 8)
os.kill(os.getpid(), int(sys.argv[3]))
time.sleep(30)
"""
        for number in (signal.SIGHUP, signal.SIGTERM):
            for when in ("quiet", "flush"):
                with self.subTest(number=number, when=when):
                    self.save.unlink(missing_ok=True)
                    child = subprocess.run([sys.executable, "-c", program, PORT / "tools", self.save,
                                            str(int(number)), when], timeout=20)
                    self.assertEqual(child.returncode, -number)
                    self.assertEqual(self.save.read_bytes(), image_of([(b, 1) for b in range(4, 20)]))

    @unittest.skipIf(oschannel.WINDOWS, "POSIX signals")
    def test_a_closed_terminal_tells_a_lost_save(self):
        program = """
import errno, os, signal, sys, time
sys.path.insert(0, sys.argv[1])
from contextlib import ExitStack
from pathlib import Path
import player_save
save, handles = player_save.PlayerSave(Path(sys.argv[2]), True), []
def full(fd):
    raise OSError(errno.ENOSPC, "full")
os.fsync = full
save.connect({}, handles, ExitStack())
os.write(handles[0], bytes([9]) * 9)
os.kill(os.getpid(), signal.SIGTERM)
time.sleep(30)
"""
        child = subprocess.run([sys.executable, "-c", program, PORT / "tools", self.save], timeout=20,
                               stderr=subprocess.PIPE, text=True)
        self.assertEqual(child.returncode, -signal.SIGTERM)
        self.assertIn("The last save is lost", child.stderr)

    @unittest.skipIf(oschannel.WINDOWS, "POSIX signals")
    def test_an_ignored_signal_stays_ignored(self):
        self.addCleanup(signal.signal, signal.SIGHUP, signal.signal(signal.SIGHUP, signal.SIG_IGN))  # as nohup does
        save, env, write, end = self.game()
        self.assertEqual(signal.getsignal(signal.SIGHUP), signal.SIG_IGN)
        self.assertNotEqual(signal.getsignal(signal.SIGTERM), signal.SIG_DFL)
        end()
        self.assertEqual(signal.getsignal(signal.SIGTERM), signal.SIG_DFL)


class Launcher(Folder):
    """run() with the real file, channel and movie code."""
    def setUp(self):
        super().setUp()
        self.rom = self.work / "rom"
        self.rom.write_bytes(b"test ROM")
        self.log = self.work / "start"
        game = self.work / "game"
        game.write_text(f"#!{sys.executable}\n{GAME}")
        game.chmod(0o700)
        xbox = Mock(handle=True)
        xbox.controllers.return_value = {0: "pad"}
        xbox.sample.return_value = [0x8000, 1, 2]
        xbox.sdl.SDL_GameControllerGetButton.return_value = 0  # Nobody opens the menu.
        self.enterContext(patch.dict(play["run"].__globals__, PLAY=game, GPU=game, NATIVE=game, NATIVE_RT64=game,
                                     PRESENTER=self.work / "missing", Xbox=lambda: xbox,
                                     US_SHA1=hashlib.sha1(b"test ROM").hexdigest(),
                                     ReconnectingPad=lambda pad: Mock(word=lambda: 0),
                                     controller_removed=lambda sdl: False, play_graphics=lambda *_: []))

    def play(self, blocks=(), end="", **options):
        """Run ordinary play as the command line does. Return its status."""
        args = dict(controllers=False, controller=None, rom=self.rom, renderer="rt64", pipe=False, rdp_words=False,
                    presenter="auto", window=True, frames=None, trace=False, audio=False, fast=False, virtual=None,
                    record=None, no_record=False, replay=None, recover=None, out=None, from_session=None,
                    stop_after_pads=None, save=None, no_save=False)
        self.args = args = SimpleNamespace(**args | options)
        play["choose_default_recording"](args, self.work / "sessions")
        play["choose_save"](args, lambda: self.save)
        if args.record and args.stop_after_pads is None:
            args.stop_after_pads = len(blocks) + 2
        self.log.unlink(missing_ok=True)
        env = dict(TEST_GAME_LOG=str(self.log), TEST_END=end, TEST_BLOCKS=" ".join("%d:%d" % b for b in blocks))
        with patch.dict(os.environ, env):
            return play["run"](args)

    def session(self):
        return max((self.work / "sessions").iterdir())

    def test_ordinary_play_continues_the_save_and_stays_replayable(self):
        first, second = story(3, 1), story(2, 2)
        self.assertEqual(self.play(first), 0)
        one = self.session()
        self.assertEqual(self.log.read_bytes(), BLANK)
        self.assertEqual(self.save.read_bytes(), image_of(first))
        self.assertEqual(self.play(second), 0)
        two = self.session()
        both = image_of(second, image_of(first))
        self.assertEqual(self.log.read_bytes(), image_of(first))
        self.assertEqual(self.save.read_bytes(), both)
        self.assertEqual(self.older.read_bytes(), image_of(first))
        # Each movie keeps its own starting save. The first one is a blank start, as before.
        for directory, start, final, parent in ((one, BLANK, image_of(first), None),
                                                (two, image_of(first), both, "player-save")):
            movie = native_movie.load_session(directory)
            self.assertEqual(movie["parent_movie_sha256"], parent)
            self.assertEqual((directory / "start.eep").read_bytes(), start)
            self.assertEqual((directory / "final.eep").read_bytes(), final)
        before = {path: (path.read_bytes(), path.stat().st_mtime_ns) for path in self.save.parent.iterdir()}
        self.assertEqual(self.play(second, replay=two), 0)
        self.assertEqual(self.log.read_bytes(), image_of(first))
        self.assertEqual(self.play(second, recover=two, out=self.work / "recovered"), 0)
        self.assertEqual(native_movie.load_session(self.work / "recovered")["parent_movie_sha256"], "player-save")
        self.assertEqual({path: (path.read_bytes(), path.stat().st_mtime_ns) for path in self.save.parent.iterdir()},
                         before)

    def test_a_crash_keeps_the_save_and_the_journal(self):
        self.put(image_of([(0, 9)]))
        blocks = story(1, 5)
        for options in ({}, dict(no_record=True)):
            with self.subTest(**options):
                try:
                    self.assertEqual(self.play(blocks, "crash", **options), 1)
                except ValueError as error:
                    # The launcher sees the closed channel or the status of the game first.
                    self.assertRegex(str(error), "game exited before the movie boundary|presenter failed with status 9")
                self.assertEqual(self.save.read_bytes(), image_of(blocks, image_of([(0, 9)])))
        prefix = native_movie.load_prefix(self.session())
        self.assertEqual(prefix["parent_movie_sha256"], "player-save")

    def test_a_failure_after_the_final_save_keeps_the_save_and_the_movie(self):
        self.enterContext(patch.dict(play["run"].__globals__, GAME_END_GRACE=.2))
        start = BLANK
        for value, end, error in ((1, "late crash", None), (2, "hang", "The game did not end after its final save")):
            with self.subTest(end=end):
                blocks = story(value, value)
                if error:
                    with self.assertRaisesRegex(ValueError, error):
                        self.play(blocks, end)
                else:
                    self.assertEqual(self.play(blocks, end), 1)
                want = image_of(blocks, start)
                self.assertEqual(self.save.read_bytes(), want)
                directory = self.session()
                native_movie.load_session(directory)
                self.assertEqual((directory / "start.eep").read_bytes(), start)
                self.assertEqual((directory / "final.eep").read_bytes(), want)
                start = want

    def test_a_lost_save_is_told_also_after_a_failed_game(self):
        with self.full_disk(), self.assertRaisesRegex(ValueError, "last save is lost"):
            self.play(story(0, 1), "late crash")
        self.enterContext(patch.dict(play["run"].__globals__, GAME_END_GRACE=.2))
        with self.full_disk(), self.assertRaisesRegex(ValueError, "The game did not end after its final save"):
            self.play(story(0, 1), "hang")
        self.assertIn("The last save is lost", self.report.getvalue())

    def test_play_without_a_recording_saves_too(self):
        for value in (1, 2):
            self.assertEqual(self.play(story(0, value), "quit", no_record=True), 0)
            self.assertEqual(self.save.read_bytes(), image_of(story(0, value)))
        self.assertEqual(self.log.read_bytes(), image_of(story(0, 1)))
        self.assertFalse((self.work / "sessions").exists())

    def test_other_runs_never_touch_the_save(self):
        blocks = story(0, 3)
        self.assertEqual(self.play(blocks, record=self.work / "mine"), 0)
        self.assertEqual(self.log.read_bytes(), BLANK)
        for number, options in enumerate((dict(no_save=True), dict(fast=True))):
            with self.subTest(**options):
                self.assertEqual(self.play(blocks, **options), 0)
                self.assertEqual(self.log.read_bytes(), BLANK)
        for options in (dict(frames=9), dict(fast=True, no_record=True)):
            with self.subTest(**options):
                self.assertEqual(self.play(blocks, "quit", **options), 0)
        self.assertFalse(self.save.parent.exists())
        for options in (dict(virtual="action"), dict(replay=Path("x")), dict(recover=Path("x")),
                        dict(controllers=True), dict(record=Path("x"), from_session=Path("y"))):
            values = dict(save=None, no_save=False, replay=None, recover=None, controllers=False, frames=None,
                          virtual=None, fast=False, record=None, default_record=False, no_record=False)
            args = SimpleNamespace(**values | options)
            play["choose_default_recording"](args, self.work)
            play["choose_save"](args, lambda: self.fail("the player's save"))
            self.assertIsNone(args.save, options)

    def test_the_command_line_refuses_a_save_for_a_run_with_its_own_start(self):
        mine = self.work / "mine.eep"
        for options in (["--replay", "x"], ["--recover", "x", "--out", "y"], ["--controllers"],
                        ["--record", "x", "--from-session", "y"]):
            with self.subTest(options=options), patch.object(sys, "argv", ["play", "--save", str(mine), *options]), \
                    patch.dict(os.environ, HOME=str(self.work), XDG_DATA_HOME=str(self.work / "data")), \
                    self.assertRaises(SystemExit) as stop:
                self.report.truncate(0)
                runpy.run_path(play["__file__"], run_name="__main__")
            self.assertEqual(stop.exception.code, 2)
            self.assertIn("--save is for a new game", self.report.getvalue())
        self.assertFalse(mine.exists() or self.save.parent.exists())

    def test_a_session_without_a_recording_folder_is_refused_by_its_own_name(self):
        for options in ([], ["--no-save"], ["--no-record"], ["--save", str(self.work / "mine.eep")]):
            with self.subTest(options=options), patch.object(sys, "argv", ["play", "--from-session", "x", *options]), \
                    patch.dict(os.environ, HOME=str(self.work), XDG_DATA_HOME=str(self.work / "data")), \
                    self.assertRaises(SystemExit) as stop:
                self.report.truncate(0)
                runpy.run_path(play["__file__"], run_name="__main__")
            self.assertEqual(stop.exception.code, 2)
            self.assertIn("--from-session requires --record", self.report.getvalue())
            self.assertNotIn("--save is for a new game", self.report.getvalue())
        self.assertEqual(list(self.work.rglob("*.eep")), [])

    def test_a_chosen_save_file(self):
        mine = self.work / "emulator.eep"
        mine.write_bytes(image_of(story(0, 1)))
        for value, options in ((2, {}), (3, dict(no_record=True)), (4, dict(record=self.work / "mine"))):
            start = mine.read_bytes()
            self.assertEqual(self.play(story(0, value), "quit", save=mine, **options), 0)
            self.assertEqual(self.log.read_bytes(), start)
            self.assertEqual(mine.read_bytes(), image_of(story(0, value)))
        mine.write_bytes(b"notes")
        with self.assertRaisesRegex(ValueError, "it has 5 bytes"):
            self.play(story(0, 1), save=mine)
        self.assertEqual(mine.read_bytes(), b"notes")
        self.assertFalse(self.save.parent.exists())

    def test_a_window_tells_what_happened_to_the_save(self):
        older, folder = image_of(story(0, 1)), self.save.parent
        for main, copy, text in (
                (b"short", older, "Your save was damaged. The game starts with the older copy. You can lose the "
                                  "progress of the last session. The damaged file is now sloprano64-us.eep.damaged-"),
                (b"short", None, "Your save was damaged, and there is no older copy. The game starts with an empty "
                                 "save. The damaged file is now sloprano64-us.eep.damaged-"),
                (None, older, "Your save was missing. The game starts with the older copy. To start again with an "
                              "empty save, close the game, then move or delete both "),
                (None, b"short", "Your save was missing, and there is no older copy. The game starts with an empty "
                                 "save. A damaged file is still in "),
                (older, b"short", None), (older, None, None), (None, None, None)):
            with self.subTest(main=main and len(main), copy=copy and len(copy)):
                shutil.rmtree(folder, ignore_errors=True)
                folder.mkdir(parents=True)
                for path, data in ((self.save, main), (self.older, copy)):
                    if data:
                        path.write_bytes(data)
                # The window comes before the game, and the folder has a short name.
                with (patch.dict(os.environ, HOME=str(self.work)),
                      patch.object(oschannel, "show_message", lambda text: shown.append((text, self.log.exists())))):
                    shown = []
                    self.assertEqual(self.play((), "quit", no_record=True, message_window=True), 0)
                self.assertEqual(len(shown), bool(text))
                if text:
                    self.assertFalse(shown[0][1])
                    self.assertTrue(shown[0][0].startswith(text), shown[0][0])
                    self.assertIn("in ~/data/sloprano64.", shown[0][0])
        shutil.rmtree(folder)  # a link to a missing file, with a copy from the time before the link
        folder.mkdir()
        self.save.symlink_to(self.work / "mine.eep")
        self.older.write_bytes(older)
        with (patch.dict(os.environ, HOME=str(self.work)),
              patch.object(oschannel, "show_message", lambda text: shown.append(text))):
            shown = []
            self.assertEqual(self.play((), "quit", no_record=True, message_window=True), 0)
        name = "~/data/sloprano64/sloprano64-us.eep"
        self.assertEqual(shown, [f"Your save was missing. An older copy is {name}.bak. The game starts with an empty "
                                 f"save. {name} is a link to ~/mine.eep."])

    def test_the_window_tells_a_lost_save_beside_the_error_of_the_game(self):
        self.enterContext(patch.dict(play["run"].__globals__, GAME_END_GRACE=.2))
        self.enterContext(patch.object(oschannel, "show_message"))
        report = play["report"]
        for end, first in (("hang", "The game did not end after its final save. The launcher stopped it."),
                           ("late crash", "The game stopped unexpectedly (status 9).")):
            with self.subTest(end=end), self.full_disk():
                with self.assertRaises(ValueError) as error, patch.dict(os.environ, HOME=str(self.work)):
                    self.play(story(0, 1), end, message_window=True)
                self.args.stop_after_pads = None  # the stand-in game needs it, and no window opens with it
                with patch.dict(os.environ, HOME=str(self.work)):
                    report(self.args, error.exception)
                text = oschannel.show_message.call_args.args[0]
                self.assertRegex(text, f"(?s)^{re.escape(first)}\n\nThe last save is lost. .*Your recording is saved.$")
                self.assertEqual(text.count("last save is lost"), 1)
                final = self.session().relative_to(self.work) / "final.eep"
                self.assertIn(f"Copy ~/{final} to ~/data/sloprano64/sloprano64-us.eep.", text)

    def test_a_busy_save_stops_before_the_game_and_the_session_folder(self):
        self.put(BLANK)
        held = PlayerSave(self.save)
        self.addCleanup(held.close)
        with self.assertRaisesRegex(ValueError, "another game uses it"):
            self.play(story(0, 1))
        self.assertFalse(self.log.exists())
        self.assertFalse((self.work / "sessions").exists())

    def test_the_save_is_closed_also_if_the_controller_fails_at_the_end(self):
        controller = Mock(handle=True)
        controller.controllers.return_value = {0: "pad"}
        controller.sample.return_value = [0, 0, 0]
        controller.sdl.SDL_GameControllerGetButton.return_value = 0
        closed = []

        def close(save, *args, call=PlayerSave.close):
            call(save, *args)
            closed.append(True)

        for value, error in enumerate((OSError("controller"), KeyboardInterrupt()), 1):
            controller.close.side_effect = error
            with (self.subTest(error=error), patch.object(PlayerSave, "close", close),
                  patch.dict(play["run"].__globals__, Xbox=lambda: controller), self.assertRaises(type(error))):
                self.play(story(0, value))
            self.assertEqual(len(closed), value)
            self.assertEqual(self.save.read_bytes(), image_of(story(0, value)))

    def test_ctrl_c_while_the_channels_close_still_stops_the_game(self):
        closes = []

        class Interrupted(ExitStack):
            def close(stack):
                super().close()
                closes.append(stack)
                if len(closes) == 2:  # the first one is the sound, the second one belongs to the end of launch()
                    raise KeyboardInterrupt

        stop = Mock(wraps=oschannel.stop)
        with (patch.dict(play["run"].__globals__, ExitStack=Interrupted, stop=stop),
              self.assertRaises(KeyboardInterrupt)):
            self.play(story(0, 1), "quit", no_record=True)
        self.assertIsInstance(stop.call_args_list[0].args[0], subprocess.Popen)
        self.assertEqual(self.save.read_bytes(), image_of(story(0, 1)))

    def test_a_message_that_fails_at_the_end_does_not_skip_the_save(self):
        """The player closed the pipe behind stderr, or pressed Ctrl+C during the message."""
        closed = []

        def close(save, *args, call=PlayerSave.close):
            call(save, *args)
            closed.append(True)

        for value, error in enumerate((BrokenPipeError(), KeyboardInterrupt()), 1):
            def write(text, error=error):
                if "Incomplete native movie" in text:
                    raise error

            with (self.subTest(error=error), redirect_stderr(Mock(write=write)),
                  patch.object(PlayerSave, "close", close), self.assertRaises((type(error), ValueError))):
                self.play(story(0, value), "crash")
            self.assertEqual(len(closed), value)
            self.assertEqual(self.save.read_bytes(), image_of(story(0, value)))

    def test_a_lost_save_is_not_a_success(self):
        with self.full_disk(), self.assertRaisesRegex(ValueError, "last save is lost") as error:
            self.play(story(0, 1))
        final = self.session() / "final.eep"
        self.assertIn(f"The recording still has this save. Copy {final} to {self.save}", str(error.exception))
        self.assertEqual(final.read_bytes(), image_of(story(0, 1)))
        with self.full_disk(), self.assertRaisesRegex(ValueError, "Free some space$"):
            self.play(story(0, 1), "quit", no_record=True)


class Places(unittest.TestCase):
    def test_each_system(self):
        home = {"HOME": "/home/me"}
        cases = (("linux", home, "/home/me/.local/share"),
                 ("linux", home | {"XDG_DATA_HOME": "/data"}, "/data"),
                 ("linux", home | {"XDG_DATA_HOME": "data"}, "/home/me/.local/share"),
                 ("darwin", home | {"XDG_DATA_HOME": "/data"}, "/home/me/Library/Application Support"))
        for system, env, base in cases:
            with self.subTest(system=system, env=env), patch.dict(os.environ, env, clear=True), \
                    patch.object(oschannel, "WINDOWS", False), patch.object(sys, "platform", system):
                self.assertEqual(oschannel.player_save(), Path(base) / "sloprano64/sloprano64-us.eep")
        with patch.object(oschannel, "WINDOWS", True), patch.object(oschannel, "Path", PureWindowsPath), \
                patch.dict(os.environ, {"APPDATA": r"D:\My Name\Roaming"}, clear=True):
            self.assertEqual(oschannel.player_save(),
                             PureWindowsPath(r"D:\My Name\Roaming\sloprano64\sloprano64-us.eep"))
            del os.environ["APPDATA"]
            with self.assertRaisesRegex(ValueError, "APPDATA"):
                oschannel.player_save()


if __name__ == "__main__":
    unittest.main()
