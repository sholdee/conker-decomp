"""The player's cartridge save: one raw EEPROM image of 2,048 bytes, in the format that emulators use.

The launcher owns the file. The game sends the number and the 8 bytes of each block that it writes. A thread applies
them to the image in memory and writes the file, so the game never waits for a disk."""
import atexit
from contextlib import ExitStack
from datetime import datetime
import errno
import os
from pathlib import Path
import signal
import stat
import sys
import threading
import time

import oschannel

SIZE = 2048
BLANK = b"\xff" * SIZE
MESSAGE = 9  # a block number and its 8 bytes
QUIET = .25  # The game writes one block at each logic frame. A save ends when no block comes for this long.
RETRY = 5  # seconds before another try after an error
LAST_WAIT = 5  # seconds for the last write before Ctrl+C can end the launcher without it
# The blocks of the game settings and of the multiplayer settings. The game has one copy of each, writes it in order and
# resets it to the defaults if its checksum fails. It writes a story save to a free place and keeps the one before it.
SETTINGS = range(0, 4), range(0x44, 0x52)


def report(text):
    try:
        print(text, file=sys.stderr, flush=True)
    except (OSError, ValueError, RuntimeError):
        pass  # A closed terminal, or a signal in the middle of another message, must not stop the save.


def reason(error):
    """Why a file was not written, and what the player can do."""
    if isinstance(error, OSError) and error.errno in (errno.ENOSPC, errno.EDQUOT):
        return "the disk is full. Free some space"
    return str(error)


def write_new(new, data, like):
    """Write a file that the caller then renames. After this call a full disk cannot stop the rename. The file gets the
    access rights of the file like, if that exists, and the owner can always write it."""
    try:
        with new.open("wb") as file:
            try:
                new.chmod(stat.S_IMODE(like.stat().st_mode) | stat.S_IWUSR)
            except OSError:
                pass  # no old file, or a file system without access rights
            file.write(data)
            file.flush()
            os.fsync(file.fileno())
    except OSError:
        new.unlink(missing_ok=True)
        raise


def read_image(path):
    """The image, or None if no file exists. ValueError means that the file is not a save."""
    try:
        with path.open("rb") as file:
            data = file.read(SIZE + 1)
            size = os.fstat(file.fileno()).st_size
    except FileNotFoundError:
        return None
    if len(data) != SIZE:
        raise ValueError(f"it has {size} bytes, not {SIZE}")
    if not any(data):
        raise ValueError("it has only zeros")  # A power loss can leave this on some file systems. No save looks so.
    return data


def make_folder(folder):
    """Make the folder and its parents, and make their names survive a power loss."""
    if not folder.is_dir():
        make_folder(folder.parent)
        folder.mkdir(mode=0o700, exist_ok=True)
        oschannel.flush_folder(folder.parent)


def own_copy(path):
    """Whether the launcher itself writes and replaces this file, as the older copy or the temporary file of a save."""
    if path.name.lower().endswith((".sloprano64.bak", ".sloprano64.tmp")):
        return True
    try:
        save = oschannel.player_save()
    except ValueError:
        return False  # no default place
    for end in (".bak", ".tmp"):
        own = save.with_name(save.name + end)
        try:
            if path == own.resolve() or path.samefile(own):
                return True
        except OSError:
            pass  # One of them does not exist.
    return False


class PlayerSave:
    """Hold the save of one game. With repair, which is for the default file only, a damaged or missing file gets the
    older copy. A file that the player named, or that a link of the player points to, never moves."""
    def __init__(self, path, repair=False):
        self.stack = ExitStack()
        self.thread = None
        self.failure = self.older_failure = None
        self.ending = self.given_up = False
        self.notice = ""  # for a player without a terminal: what happened to the save
        self.loss = ""  # the same, if the last save did not reach the file
        self.link = path if repair and path.is_symlink() else None
        advice = "Choose"
        try:
            with ExitStack() as stack:
                self.path = path.resolve()  # A link keeps its place. The file behind it changes.
                if not repair and own_copy(self.path):
                    raise ValueError("the launcher itself writes this file. Copy this file to another name first")
                # Beside a file of the player, FILE.bak and FILE.tmp can be the player's own files.
                mark = ".sloprano64" if self.link or not repair else ""
                self.older = self.path.with_name(self.path.name + mark + ".bak")
                self.new = self.path.with_name(self.path.name + mark + ".tmp")
                if repair:
                    self.check_links(path)
                    make_folder(self.path.parent)
                lock = stack.enter_context(self.path.with_name(self.path.name + ".lock").open("ab"))
                if not oschannel.lock(lock):
                    advice = "Close the other game, choose"
                    raise ValueError("another game uses it")
                # The lock file of an earlier game can open in a folder that takes no new file, or on a full disk.
                write_new(self.new, BLANK, self.path)
                self.new.unlink()
                image = self.load() if repair else read_image(self.path)
                if image is not None and not os.access(self.path, os.W_OK):
                    raise PermissionError("the file is read-only")
                self.stack = stack.pop_all()
        except (OSError, ValueError, RuntimeError) as error:  # RuntimeError: a loop of links, before Python 3.13
            raise ValueError(f"Cannot use the save {path}: {reason(error)}. {advice} another file with --save FILE, or "
                             "use --no-save --no-record to start with a blank save and keep nothing.") from error
        self.start = image  # None before the first save, and after the older copy has it
        self.image = bytearray(image or BLANK)
        self.written = bytes(self.image)
        self.last = None  # the last block that the game wrote

    def check_links(self, path):
        """A link to a missing folder can mean a drive that is not connected. A new folder there would hide the save."""
        missing = [(link, link.resolve()) for link in path.parents if link.is_symlink() and not link.exists()]
        if self.link and not self.path.parent.is_dir():
            missing.append((path, self.path.parent))
        if missing:
            link, folder = missing[0]
            raise ValueError(f"the link {link} needs the folder {folder}, which does not exist{self.copy_words()}")

    def copy_words(self):
        """Where the player finds an older copy of a linked save, or an empty text."""
        if self.link:
            # The second one is from the time before the link.
            for copy in (self.older, self.link.with_name(self.link.name + ".bak")):
                try:
                    if read_image(copy):
                        return f". An older copy is {copy}"
                except (OSError, ValueError):
                    pass
        return ""

    def load(self):
        """Read the default file. Never start blank without a message if a copy or a damaged file says that a save
        existed, also if an earlier start stopped at any step of this repair."""
        image = damage = older = None
        try:
            image = read_image(self.path)
        except ValueError as error:
            if self.link:
                raise ValueError(f"{self.path}: {error}{self.copy_words()}") from None
            damage = error
        try:
            older = read_image(self.older)
        except (OSError, ValueError) as error:
            self.move_aside(self.older, f"The older copy {self.older} is damaged: {error}")
        if image is not None:
            return image
        if older is not None:
            write_new(self.new, older, self.older)  # If the disk is full, the damaged file stays in its place.
        if damage:
            name = self.move_aside(self.path, f"The save {self.path} is damaged: {damage}")
            self.notice = "Your save was damaged"
            rest = f" The damaged file is now {name} in {self.path.parent}."
        elif older is not None or self.link or any(
                name.startswith(self.path.name + ".") and ".damaged-" in name for name in os.listdir(self.path.parent)):
            report(f"The save {self.path} is missing.")
            self.notice = "Your save was missing"
            if older is not None:
                rest = (" To start again with an empty save, close the game, then move or delete both "
                        f"{self.path.name} and {self.older.name} in {self.path.parent}.")
            elif self.link:
                rest = f" {self.link} is a link to {self.path}."
            else:
                rest = f" A damaged file is still in {self.path.parent}."
        else:
            return None  # the first start
        if older is None:
            words = self.copy_words().removeprefix(". ") or "There is no older copy"
            report(f"{words}. The game starts with a blank save.")
            self.notice += (f". {words}" if self.copy_words() else ", and there is no older copy")
            self.notice += f". The game starts with an empty save.{rest}"
        else:
            oschannel.replace(self.new, self.path)
            report(f"The game starts with the older copy, {self.older.name}.")
            progress = " You can lose the progress of the last session." if damage else ""
            self.notice += f". The game starts with the older copy.{progress}{rest}"
        return older

    def move_aside(self, path, reason):
        name = f"{path.name}.damaged-{datetime.now():%Y%m%d-%H%M%S}"
        aside, n = path.with_name(name), 1
        while os.path.lexists(aside):  # two starts in one second: a rename would delete the first file
            n += 1
            aside = path.with_name(f"{name}-{n}")
        path.rename(aside)
        report(f"{reason}. The launcher moved it to {aside.name}.")
        return aside.name

    def connect(self, env, handles, launch):
        """Give the game the starting image and the channel for its writes. The launch stack closes the game's end."""
        self.channel, child = self.stack.enter_context(oschannel.socket_pair())
        launch.callback(child.close)
        handles.append(oschannel.number(child))
        env["PORT_LIVE_SAVE_FD"] = str(oschannel.number(child))
        if self.start is not None:
            # A movie already has its own copy, start.eep. The first change of this file comes after the game read it.
            env.setdefault("PORT_LIVE_EEPROM", str(self.path))
        self.thread = threading.Thread(target=self.follow, daemon=True)  # close() waits for it
        self.thread.start()
        atexit.register(self.close_at_exit)
        self.stack.callback(atexit.unregister, self.close_at_exit)
        self.catch_signals()

    def catch_signals(self):
        """Closing the terminal or ending the desktop session stops the launcher. First let the thread read the blocks
        that already arrived and write the save."""
        def stop(number, frame):
            self.finish()
            if text := self.lost():
                report(text)
            signal.signal(number, signal.SIG_DFL)
            os.kill(os.getpid(), number)

        for name in ("SIGTERM", "SIGHUP"):
            number = getattr(signal, name, None)
            if number and not oschannel.WINDOWS and signal.getsignal(number) == signal.SIG_DFL:
                signal.signal(number, stop)
                self.stack.callback(signal.signal, number, signal.SIG_DFL)

    def follow(self):
        """Read until the game's end closes. No error of the file stops this loop, because the game would then wait."""
        data = bytearray()
        due = None  # the time of the next write
        while True:
            ending = self.ending
            self.channel.settimeout(0 if ending else QUIET)
            try:
                part = self.channel.recv(4096)
            except (TimeoutError, BlockingIOError):
                if ending:
                    break
                if due is not None and time.monotonic() >= due:
                    due = None if self.attempt() else time.monotonic() + RETRY
                continue
            except ConnectionResetError:
                part = b""
            if not part:
                break
            data += part
            while len(data) >= MESSAGE:
                self.last = data[0]
                at = self.last * 8
                self.image[at:at + 8] = data[1:MESSAGE]
                del data[:MESSAGE]
            due = 0
        if data:
            report(f"The game ended in the middle of a block. The save does not have it ({len(data)} of {MESSAGE} "
                   "bytes arrived).")
        self.attempt()

    def attempt(self):
        """Write, and turn any error into a failed try."""
        try:
            return self.write()
        except Exception as error:
            self.failed(error)
            return False

    def failed(self, error):
        if self.failure is None:
            report(f"Cannot write the save {self.path}: {reason(error)}. The launcher tries again "
                   f"every {RETRY} seconds and when the game ends.")
        self.failure = error

    def whole(self):
        """The image to write. Settings that the game did not finish writing keep their old bytes."""
        image = bytearray(self.image)
        for blocks in SETTINGS:
            if self.last in blocks[:-1]:
                part = slice(blocks.start * 8, blocks.stop * 8)
                image[part] = self.written[part]
        return bytes(image)

    def write(self):
        """Write the image if it changed. Return False after an error: the old file is still whole."""
        image = self.whole()
        if image != self.written:
            if self.start is not None:
                # The older copy is the save as this game found it, so it stays useful through a long session.
                try:
                    write_new(self.new, self.start, self.path)
                    oschannel.replace(self.new, self.older)
                    self.start = None
                except OSError as error:  # The newest save matters more. The next write tries the copy again.
                    if self.older_failure is None:
                        report(f"Cannot write the older copy {self.older}: {reason(error)}. The launcher still "
                               "writes the save.")
                    self.older_failure = error
            try:
                write_new(self.new, image, self.path)
                oschannel.replace(self.new, self.path)
            except OSError as error:
                self.failed(error)
                return False
            self.written = image
        if self.failure is not None:
            report(f"The save {self.path} is written.")
        self.failure = None
        return True

    def lost(self, recording=None):
        """Words about a last save that is not in the file, or None. The final.eep of a recording can have it."""
        if self.failure is None:
            return None
        text = f"The last save is lost. Cannot write {self.path}: {reason(self.failure)}"
        try:
            if recording and read_image(recording) == self.image:
                text += f". The recording still has this save. Copy {recording} to {self.path}"
        except (OSError, ValueError):
            pass
        return text

    def close(self, recording=None):
        """Call after the game ended. Wait until the thread wrote the last blocks."""
        self.finish()  # If Ctrl+C stops this before it catches Ctrl+C, the stack stays open for close_at_exit.
        self.stack.close()
        text = self.lost(recording)
        self.loss = text or ""
        if text and sys.exc_info()[0] is None:
            raise ValueError(text)
        if text:
            report(text)  # Another error is on its way out.

    def close_at_exit(self):
        """For Ctrl+C in the few instructions before the caller's close()."""
        try:
            self.close()
        except ValueError as error:
            report(error)

    def finish(self):
        """Wait for the last write. Ctrl+C does not stop it. But if the disk does not answer, the player can give up."""
        if not self.thread:
            return
        offered = False

        def interrupt(number, frame):
            self.given_up = self.given_up or offered

        previous = signal.signal(signal.SIGINT, interrupt)
        try:
            self.ending = True  # All blocks of the ended game are in the channel already.
            limit = time.monotonic() + LAST_WAIT
            while self.thread.is_alive() and not self.given_up:
                self.thread.join(QUIET)  # Windows runs the handler only between two waits.
                if not offered and time.monotonic() >= limit and self.thread.is_alive():
                    report(f"The disk does not answer. The last save is not written to {self.path} yet. To end without "
                           "this save, press Ctrl+C.")
                    offered = True
            if self.thread.is_alive():
                self.failure = "the disk does not answer, and Ctrl+C ended the wait"
        finally:
            signal.signal(signal.SIGINT, previous)
