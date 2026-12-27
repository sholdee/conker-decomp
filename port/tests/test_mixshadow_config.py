"""The shadow mix (src/audio/mixtags.c) finds the sound player's voices in its array of SndState records. Its size,
PORT_MIX_SOUND_STATES, must be the game's soundConfig.maxStates."""
from pathlib import Path
import re
import unittest

ROOT = Path(__file__).resolve().parents[2]


class SoundStatesTest(unittest.TestCase):
    def test_states(self):
        game = (ROOT / "conker/src/init/Audio/SeqPlayer/seqplayer.c").read_text(encoding="utf-8")
        port = (ROOT / "port/include/port/mixshadow.h").read_text(encoding="utf-8")
        states = re.findall(r"^\s*soundConfig\.maxStates = (\d+);", game, re.M)
        self.assertEqual(len(states), 1)
        self.assertEqual(re.findall(r"^#define PORT_MIX_SOUND_STATES (\d+)$", port, re.M), states)


if __name__ == "__main__":
    unittest.main()
