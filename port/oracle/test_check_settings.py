"""Exercise the valid settings case without a ROM."""
import configparser
from pathlib import Path
import tempfile
import unittest

import check_settings


class SettingsTest(unittest.TestCase):
    def test_valid_nondefaults(self):
        with tempfile.TemporaryDirectory() as tree:
            env = check_settings.environment(Path(tree), "valid")
            path = Path(env["XDG_CONFIG_HOME"]) / "sloprano64/settings.ini"
            settings = configparser.ConfigParser()
            settings.optionxform = str
            settings.read_string(path.read_text())
        self.assertEqual(dict(settings["video"]), {
            "renderer": "software", "fullscreen": "false", "scaling": "integer",
            "filter": "linear", "rt64_scale": "2",
            "frame_interpolation": "false", "frame_rate": "120", "frame_rate_match_display": "true",
            "widescreen": "true", "best_model": "true", "resolution": "5x", "msaa": "4x", "supersampling": "2x",
            "texture_pack_text_only": "true",
        })
        self.assertEqual(settings["audio"]["enabled"], "false")
        self.assertEqual(settings.getint("audio", "volume"), 35)
        self.assertNotIn(settings["audio"]["device"], ("", "default", "missing"))
        guid = settings["input"]["controller"]
        self.assertRegex(guid, r"^[0-9a-f]{32}$")
        self.assertNotEqual(int(guid, 16), 0)
        self.assertEqual(settings["input"]["map.A"], "b")
        self.assertEqual(settings.getint("input", "deadzone"), 25)
        self.assertEqual(settings["input"]["invert_camera_x"], "true")
        self.assertEqual(settings["input"]["fast_camera_response"], "false")
        self.assertEqual(dict(settings["menu"]),
                         {"pause_on_focus_loss": "true", "show_fps": "true", "sharp_text": "true",
                          "record_sessions": "true"})

    def test_hostile_tree(self):
        with tempfile.TemporaryDirectory() as tree:
            env = check_settings.environment(Path(tree), "hostile")
            text = (Path(env["XDG_CONFIG_HOME"]) / "sloprano64/settings.ini").read_text()
            self.assertIn("volume = 999", text)
            self.assertIn("frame_interpolation = true", text)  # a saved on value, not the default
            self.assertIn("frame_rate = 99999999999999999999", text)  # out of range and too large for an int
            self.assertIn("frame_rate_match_display = display", text)
            self.assertIn("msaa = 64x", text)  # not a sample count of the menu
            self.assertIn("supersampling = -2x", text)
            self.assertIn("resolution = 0x", text)  # not a resolution of the menu
            self.assertIn("show_fps = maybe", text)
            self.assertIn("sharp_text = 8x", text)
            self.assertIn("best_model = perhaps", text)
            self.assertIn("fast_camera_response = slow", text)
            self.assertIn("unknown = yes", text)
            self.assertIn("malformed key without a value", text)
            self.assertTrue((Path(env["HOME"]) / ".config").is_symlink())
