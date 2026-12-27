"""The texts for the players (package/README.txt and package/README-linux.txt) name the options, menu rows, keys, files
and folders of the code. When one of these changes in the code, a test here fails until the texts follow."""
from pathlib import Path
import re
import unittest

PORT = Path(__file__).resolve().parents[1]
README = {"Windows": PORT / "package/README.txt", "Linux": PORT / "package/README-linux.txt"}
# The sections that both texts hold, word for word.
SHARED = ("Keys", "The menu", "Video page", "Audio page", "Controls page", "Camera page", "Game page",
          "Controllers and the keyboard",
          "Change the buttons", "Camera", "Free camera and modern aiming", "Presets", "Extra pictures and the frame rate",
          "Widescreen", "Sharper pictures and the memory of the graphics card")
# Options of the launcher's parser that the texts leave out: tests use them, or the start role gives them itself.
NOT_FOR_PLAYERS = {"--rom", "--message-window", "--frames", "--trace", "--fast", "--record", "--stop-after-pads"}


def source(name):
    return (PORT / name).read_text(encoding="utf-8")


def words(text):
    return " ".join(text.split())


def sections(text):
    """The sections of a text: a heading is a line with a line of as many dashes below it."""
    found, name = {}, None
    lines = text.splitlines()
    for i, line in enumerate(lines):
        below = lines[i + 1] if i + 1 < len(lines) else ""
        if line and below == "-" * len(line):
            name = line
            found[name] = []
        elif name and not re.fullmatch("-+", line):
            found[name].append(line)
    return {name: "\n".join(lines).strip() for name, lines in found.items()}


def names(section):
    """The names of a section's list: "- NAME: text"."""
    return re.findall(r"^- ([^:\n]+):", section, re.M)


def c_strings(text):
    return re.findall(r'"((?:[^"\\]|\\.)*)"', text)


class PlayerDocs(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.texts = {system: path.read_text(encoding="utf-8") if path.is_file() else ""
                     for system, path in README.items()}
        cls.sections = {system: sections(text) for system, text in cls.texts.items()}
        cls.menu = source("front/options.cpp")

    def each(self):
        return [(system, text, self.sections[system]) for system, text in self.texts.items()]

    def rows(self):
        """The rows of settingsTable: (section, label, next start, not in RT64 play, only in RT64
        play)."""
        table = self.menu.split("std::vector<Setting> table = {", 1)[1].split("addControls(table);", 1)[0]
        table = re.sub(r"//[^\n]*", "", table)
        found = re.findall(r'\{"(\w+)", "\w+", "([^"]+)", &Options::\w+, Type::\w+, \d+,\s*\{[^}]*\}, \d+, \d+, '
                           r'Process::\w+, (true|false)(?:, (true|false))?(?:, (true|false))?', table)
        self.assertEqual(len(found), table.count("&Options::"))
        return [(section, label, now == "false", rt64 == "true", n64 == "true")
                for section, label, now, rt64, n64 in found]

    def test_the_form(self):
        for system, text, found in self.each():
            with self.subTest(system):
                self.assertTrue(text)
                self.assertTrue(text.isascii(), [c for c in text if not c.isascii()])
                self.assertEqual([line for line in text.splitlines() if len(line) > 100 or line != line.rstrip()], [])
                self.assertNotRegex(text, r" -- |\w'(t|re|ll|ve)\b")
                self.assertNotIn("", found.values())

    def test_both_texts_say_the_same(self):
        for name in SHARED:
            with self.subTest(name):
                self.assertIn(name, self.sections["Windows"])
                self.assertEqual(self.sections["Windows"][name], self.sections["Linux"].get(name))

    def test_the_menu_rows(self):
        pages = {"video": "Video page", "audio": "Audio page", "camera": "Camera page", "input": "Controls page",
                 "menu": "Game page"}
        extra = {"video": ["Preset (next start)"], "audio": [], "camera": [],
                 "input": ["Classic layout", "Modern layout", "Controls of each player"],
                 "menu": ["Texture pack", "Quit"]}
        panel = source("front/panel.cpp")
        for section in extra:
            for name in extra[section]:
                self.assertIn(f'"{name}"', panel)
        rows = self.rows()
        self.assertEqual({row[0] for row in rows} | {"camera"}, set(pages))
        # Pages that are not the section of the settings file (menuPage in front/options.cpp).
        page_of = lambda name, label: ("menu" if label == "Text and menus only" else
                                       "camera" if name == "input" and label != "Rumble" else name)
        for system, _, found in self.each():
            with self.subTest(system):
                for section, page in pages.items():
                    expected = [label + " (next start)" * later for name, label, later, _, n64 in rows
                                if page_of(name, label) == section and not n64]
                    self.assertCountEqual(names(found.get(page, "")), expected + extra[section], page)
                for _, label, _, _, n64 in rows:
                    if n64:  # Scaling, Filter and Renderer
                        self.assertRegex(words(found.get("The menu", "")), rf"\b{label}\b")

    def test_the_defaults(self):
        """Each row with fixed choices says its default: "On at first", "Off at first" or "Auto at first". The value
        "default" of Record sessions is off in a release."""
        table = self.menu.split("std::vector<Setting> table = {", 1)[1].split("addControls(table);", 1)[0]
        found = re.findall(r'"([^"]+)", &Options::\w+, Type::(\w+), (\d+),\s*\{([^}]*)\}([^}]*)\}', table)
        self.assertEqual(len(found), table.count("&Options::"))
        left_out = {label for _, label, _, _, n64 in self.rows() if n64}
        expected = {}
        for label, kind, initial, choices, _ in found:
            if kind != "Integer" and label not in left_out:
                value = c_strings(choices)[int(initial)]
                expected[label] = {"true": "On", "false": "Off", "default": "Off"}.get(value, value.capitalize())
        self.assertIn("Widescreen", expected)
        for system, _, sections in self.each():
            with self.subTest(system):
                stated = {}
                for page in "Video page", "Audio page", "Controls page", "Camera page", "Game page":
                    items = re.findall(r"^- ([^:\n]+):(.*?)(?=^- |^$|\Z)", sections.get(page, ""), re.M | re.S)
                    for name, item in items:
                        for value in re.findall(r"\b(\w+) at first\.", words(item)):
                            stated[name.removesuffix(" (next start)")] = value
                self.assertEqual(stated, expected)

    def test_the_modern_preset(self):
        labels = dict(re.findall(r'"([^"]+)", &Options::(\w+)', self.menu))
        labels = {field: label for label, field in labels.items()}
        modern = re.search(r"none, modern = \{(.*?)\n    \};", self.menu, re.S)[1]
        values = re.findall(r"\{&Options::(\w+), (\d+)\}", modern)
        self.assertEqual(len(values), modern.count("&Options::"))
        expected = {labels[field]: number for field, number in values}
        for system, _, found in self.each():
            with self.subTest(system):
                turned, row, value = re.search(r"It turns on (.+?), and it sets (\w+) to (\w+)\.",
                                               words(found.get("Presets", ""))).groups()
                stated = dict.fromkeys(re.split(r", | and ", turned), "1")
                choices = c_strings(re.search(rf'"{row}", &Options::\w+, Type::Choice, \d+,\s*\{{([^}}]*)\}}',
                                              self.menu)[1])
                self.assertEqual(stated | {row: str(choices.index(value.lower()))}, expected)

    def test_the_rate_table(self):
        """The rates of each display, and the examples for a rate of 60, with the formulas of front/frame_rate.h."""
        code = words(source("front/frame_rate.h"))
        for line in ("return int((refresh + step / 2) / step);",
                     "for (unsigned k = 1; shownFrameRate(refresh, k) > 30; ++k) {",
                     "for (unsigned k = 2; shownFrameRate(refresh, k) > 30; ++k)",
                     "if (static_cast<unsigned long long>(away(k)) * best < "
                     "static_cast<unsigned long long>(away(best)) * k) best = k;"):
            self.assertIn(line, code, "the formula changed: change this test and make sure that the texts are right")

        def steps(refresh):
            """The real rate of each step above 30, rounded as shownFrameRate does it."""
            return {k: (refresh + k // 2) // k for k in range(1, refresh) if (refresh + k // 2) // k > 30}

        def nearest(refresh, rate):
            return steps(refresh)[min(steps(refresh), key=lambda k: (abs(refresh / k - rate), k))]

        for system, _, found in self.each():
            with self.subTest(system):
                section = found.get("Extra pictures and the frame rate", "")
                table = re.findall(r"^ {4}(\d+) Hz +([\d, ]+)$", section, re.M)
                self.assertGreater(len(table), 3)
                for refresh, rates in table:
                    self.assertEqual(list(map(int, rates.split(", "))), sorted(set(steps(int(refresh)).values())))
                examples = re.search(r"a rate of 60 becomes (\d+) at (\d+) Hz and (\d+) at (\d+) Hz", words(section))
                first, first_hz, second, second_hz = map(int, examples.groups())
                self.assertEqual((first, second), (nearest(first_hz, 60), nearest(second_hz, 60)))

    def test_the_options(self):
        parser = source("launcher/play/options.cpp")
        play = set(re.findall(r'\{"(--[\w-]+)",\s*\{', parser))
        self.assertIn("--no-save", play)
        self.assertLessEqual(NOT_FOR_PLAYERS, play)
        self.assertIn('"--replay-last"', source("launcher/start/src/start.cpp"))
        starter = set(re.findall(r'!wcscmp\(argv\[i\], L"(--[\w-]+)"\)', source("package/starter/starter.c")))
        self.assertEqual(starter, {"--console", "--licenses"})
        self.assertIn('word == "--help"', parser)
        both = play - NOT_FOR_PLAYERS | {"--replay-last", "--help"}
        expected = {"Windows": both | starter,
                    "Linux": both | {"--appimage-extract", "--appimage-extract-and-run"}}  # the AppImage's own
        for system, text, _ in self.each():
            with self.subTest(system):
                self.assertEqual(set(re.findall(r"(?<![\w-])--[a-z][\w-]*", text)), expected[system])

    def test_the_frame_rates(self):
        parser = source("launcher/play/options.cpp")
        low, high = re.search(r"value < (\d+) \|\| value > (\d+)\) return false;\s*rate =", parser).groups()
        default = re.search(r'"Frame rate", &Options::frameRate, Type::Integer, (\d+)', self.menu)[1]
        for system, text, found in self.each():
            with self.subTest(system):
                self.assertIn(f"from {low} to {high}", words(text))
                self.assertIn(f"The default is {default}.", words(found.get("Extra pictures and the frame rate", "")))

    def test_the_default_controls(self):
        """The table: the N64 button, the button of the controller and the key."""
        code = self.menu.split("static void addControls", 1)[1]

        def array(name):
            return c_strings(re.search(rf"\b{name}\[N64_INPUTS\] = \{{(.*?)\}};", code, re.S)[1])
        labels = dict(re.findall(r'\{"([^"]+)", "((?:[^"\\]|\\.)+)", -?\d+, -?\d+, -?\d+\}', self.menu))
        keys = dict(re.findall(r'\{"([^"]+)", "((?:[^"\\]|\\.)+)", -?\d+\}', self.menu))
        expected = [(n64, labels[pad], keys[key])
                    for n64, pad, key in zip(array("labels"), array("pads"), array("keyboard"))]
        self.assertEqual(len(expected), 18)
        zone = re.search(r'deadZones, deadZoneLabels, (\d+)', code)[1]
        percent = c_strings(re.search(r"deadZoneLabels = \{(.*?)\};", self.menu)[1])[int(zone)]
        for system, _, found in self.each():
            with self.subTest(system):
                section = found.get("Controllers and the keyboard", "")
                table = [tuple(re.split(r" {2,}", line.strip())) for line in section.splitlines()
                         if line.startswith("    ")]
                self.assertEqual(table[1:], expected)
                self.assertIn(f"starts at {percent}", words(found.get("Change the buttons", "")))

    def test_the_presets(self):
        label = re.search(r'presetOriginalText =\s*"([^"]+)";', source("front/options.h"))[1]
        for system, text, found in self.each():
            with self.subTest(system):
                self.assertIn(label, words(found.get("Presets", "")))  # this wording, exactly
                for word in re.findall(r"\b(?:hardware|consoles?|cartridge|Nintendo)\b", text.replace("--console", "")):
                    self.assertEqual(word, "cartridge")

    def test_the_files_and_folders(self):
        paths = source("launcher/paths/paths.cpp")
        for system, own in ("Windows", r'System::Windows\) return "([^"]+)";'), ("Linux", None):
            text = self.texts[system]
            if own:
                expected = [name.replace("\\\\", "\\") for name in re.findall(own, paths)]
                expected.append("%LOCALAPPDATA%\\Sloprano64\\logs")
            else:
                expected = re.findall(r'\? "(~/\.local/share/[^"]+)"', paths) + \
                    ["~/.local/share/sloprano64/sloprano64-us.eep", "~/.local/state/sloprano64/logs"]
            expected.append({"Windows": "%APPDATA%\\sloprano64\\settings.ini",
                             "Linux": "~/.config/sloprano64/settings.ini"}[system])
            self.assertEqual(len(expected), 4)
            for name in expected:
                with self.subTest(system, name=name):
                    self.assertIn(name, text)
        self.assertIn('".local/state", system).join(S("sloprano64/logs"))', paths)
        self.assertIn('"Sloprano64/logs"', paths)

    def test_the_rom_files(self):
        start = source("launcher/start/src/start.cpp")
        extensions = c_strings(re.search(r"EXTENSIONS\[\] = \{(.*?)\};", start)[1])
        self.assertIn(".z64", extensions)
        for system, text, _ in self.each():
            with self.subTest(system):
                self.assertIn(", ".join(extensions[:-1]) + " or " + extensions[-1], words(text))

    def test_the_crash_report(self):
        header, code = source("launcher/include/launcher/crash.h"), source("launcher/src/crash.cpp")
        for system, _, found in self.each():
            with self.subTest(system):
                section = words(found.get("If the game stops by itself", ""))
                for name in "REPORT_NAME", "OLD_NAME":
                    self.assertIn(re.search(rf'{name} = "([^"]+)"', header)[1], section)
                lines = re.search(r"TAIL_LINES = (\d+)", header)[1]
                self.assertIn(f"the last {lines} lines", section)
        # What crash::text writes. A new part needs a word in the texts' section and in this list.
        parts = re.findall(r'out \+= "([A-Z][\w ]+):[ \\]', code.split("std::string text(const Report", 1)[1])
        self.assertEqual(list(dict.fromkeys(parts)),
                         ["Version", "Started", "System", "Stop", "Exit", "Last game message", "Fault address",
                          "Backtrace", "Recording", "Start log"])

    def test_the_way_back_in_the_settings_file(self):
        """The lines that a player types into settings.ini after a choice that is too much for the card."""
        for system, _, found in self.each():
            with self.subTest(system):
                lines = re.findall(r"^ {5}(\w+) = (\w+)$", found.get(SHARED[-1], ""), re.M)
                self.assertEqual([name for name, _ in lines], ["msaa", "resolution", "supersampling"])
                for name, value in lines:
                    self.assertRegex(self.menu, rf'\{{"video", "{name}",[^{{]*Type::Choice, 0,\s*\{{"{value}",')

    def test_the_card_memory(self):
        """The lines that the menu shows below Supersampling when it runs at a smaller factor."""
        note = source("front/panel.cpp").split("std::string Panel::supersampleNote(", 1)[1].split("\n}", 1)[0]
        with_pack, too_little, at, multiple, off, pack_end, end = c_strings(note)
        for system, _, found in self.each():
            with self.subTest(system):
                section = words(found.get(SHARED[-1], ""))
                self.assertIn(f'"{at}2{multiple}{end}"', section)
                self.assertIn(f'"{off}{end}"', section)
                self.assertIn(f'"{too_little}"', section)
                section = words(found.get("Texture packs", ""))
                self.assertIn(f'"{at}2{multiple}{pack_end}"', section)
                self.assertIn(f'"{off}{pack_end}"', section)
                self.assertIn(f'"{with_pack}"', section)


if __name__ == "__main__":
    unittest.main()
