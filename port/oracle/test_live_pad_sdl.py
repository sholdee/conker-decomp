"""Detach and reattach an SDL virtual controller under the launcher's pad source (live_movie.ReconnectingPad).

It uses the host's SDL 2, as tools/play --virtual does. Without SDL 2 or its virtual joysticks (the toolchain container
has no SDL), the test skips.

The host may have real controllers attached. When the selected controller is gone, Xbox.reopen takes any other game
controller, so a real one would answer in place of the detached virtual one. The test therefore hides the game
controllers that were attached before it started."""
import ctypes as C
import os
import unittest

from live_movie import ABSENT_WORD, ReconnectingPad, Xbox


def virtual_joysticks():
    try:
        sdl = C.CDLL("libSDL2-2.0.so.0")
    except OSError:
        return None
    if not hasattr(sdl, "SDL_JoystickAttachVirtual"):
        return None
    for name, result, args in (
        ("SDL_JoystickAttachVirtual", C.c_int, [C.c_int] * 4),
        ("SDL_JoystickDetachVirtual", C.c_int, [C.c_int]),
        ("SDL_JoystickOpen", C.c_void_p, [C.c_int]),
        ("SDL_JoystickClose", None, [C.c_void_p]),
        ("SDL_JoystickSetVirtualButton", C.c_int, [C.c_void_p, C.c_int, C.c_uint8]),
        ("SDL_JoystickUpdate", None, []),
        ("SDL_QuitSubSystem", None, [C.c_uint32]),
    ):
        fn = getattr(sdl, name)
        fn.restype, fn.argtypes = result, args
    return sdl


class NewControllers(Xbox):
    """The launcher's view of SDL, without the game controllers that were attached when it started."""

    def __init__(self):
        super().__init__()
        self.sdl.SDL_GameControllerUpdate()  # as reopen() does, so that every attached controller is listed
        self.others = {self.device_guid(i) for i in super().controllers()}

    def controllers(self):
        return {i: name for i, name in super().controllers().items() if self.device_guid(i) not in self.others}


@unittest.skipIf(virtual_joysticks() is None, "no host SDL 2 with virtual joysticks")
class VirtualDetachTests(unittest.TestCase):
    def attach(self):
        # Type 1 is SDL_JOYSTICK_TYPE_GAMECONTROLLER, with the axes, buttons and hat of tools/play's VirtualPad.
        index = self.sdl.SDL_JoystickAttachVirtual(1, 6, 15, 1)
        if index < 0:
            self.skipTest("SDL could not attach a virtual joystick")
        joystick = self.sdl.SDL_JoystickOpen(index)
        self.assertTrue(joystick)
        return index, joystick

    def detach(self, index, joystick):
        self.sdl.SDL_JoystickClose(joystick)
        self.assertEqual(self.sdl.SDL_JoystickDetachVirtual(index), 0)

    def setUp(self):
        os.environ.setdefault("SDL_JOYSTICK_ALLOW_BACKGROUND_EVENTS", "1")
        self.xbox = NewControllers()
        self.sdl = virtual_joysticks()

    def tearDown(self):
        self.xbox.close()
        self.sdl.SDL_QuitSubSystem(0x2000)

    def test_detach_and_reattach(self):
        index, joystick = self.attach()
        found = self.xbox.controllers()
        if index not in found:
            self.detach(index, joystick)
            self.skipTest("this SDL does not map a virtual joystick as a game controller")
        self.xbox.open(index)
        messages = []
        pad = ReconnectingPad(self.xbox, messages.append)
        self.assertEqual(self.sdl.SDL_JoystickSetVirtualButton(joystick, 0, 1), 0)  # A
        self.sdl.SDL_JoystickUpdate()
        self.assertEqual(pad.word(), 0x80000000)
        self.detach(index, joystick)
        self.assertEqual([pad.word() for _ in range(3)], [ABSENT_WORD] * 3)
        index, joystick = self.attach()
        try:
            self.assertEqual(pad.word(), 0)
            self.assertFalse(pad.absent)
            self.assertEqual(len(messages), 2)
        finally:
            self.xbox.close()
            self.detach(index, joystick)
