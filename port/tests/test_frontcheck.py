"""Exercise the source and build rules of ADR 0022 without a ROM."""
import json
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import Mock, patch

import checkutil  # noqa: F401 (puts port/tools on the path)
import frontcheck


class FrontCheck(unittest.TestCase):
    def setUp(self):
        work = tempfile.TemporaryDirectory()
        self.addCleanup(work.cleanup)
        self.root = Path(work.name)
        self.put("port/CMakeLists.txt", "add_executable(presenter front/window.cpp)")
        self.put("port/gamebuild.tsv", "*\t-include conker/menu.h\tgame menu")
        self.put("port/front/prefs.h", 'const char *path = "settings.ini";')
        self.put("port/front/window.cpp", '#include "prefs.h"\n#include <stdlib.h>')
        self.put("port/src/main.c", '#include "conker/menu.h"')
        self.assertEqual(list(frontcheck.problems(self.root, [])), [])

    def put(self, name, text):
        path = self.root / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(text)

    def test_game(self):
        for text in ('"settings.ini"', '"XDG_CONFIG_HOME"', '"XDG_DATA_HOME"', '"HOME"', '"CONKER_FRONT_FD"',
                     '# include "prefs.h"', '#include <front/other.h>', '#include "../rt64/live_title.h"'):
            with self.subTest(text=text):
                self.put("conker/src/file.c", text)
                self.assertTrue(list(frontcheck.problems(self.root, [])))

    def test_rt64_library_has_the_menu(self):
        # The rule of test_rt64_window reads these files only if the patch names each one on a line of its own.
        names = {path.name for path in frontcheck.window_files(frontcheck.ROOT) if path.parent.name == "front"}
        self.assertEqual(names, {"game_menu.cpp", "panel.cpp", "options.cpp", "control.cpp"})

    def test_rt64_window(self):
        patch_text = "+add_library(conker-gpu SHARED inproc.cpp ${CONKER_LIVE_DIR}/../front/panel.cpp)\n"
        good = {"port/rt64/patches/03-build.patch": patch_text, "port/rt64/inproc.cpp": '#include "play_menu.h"',
                "port/rt64/play_menu.h": '#include "../front/panel.h"\nauto fd = getenv("CONKER_FRONT_FD");',
                "port/front/panel.h": '#include "options.h"', "port/front/panel.cpp": '#include "panel.h"',
                "port/front/options.h": "struct Options {};", "port/rt64/conker/hooks.cpp": "int hooks;"}
        for name, text in good.items():
            self.put(name, text)
        self.assertEqual(list(frontcheck.problems(self.root, [])), [])
        for name, text in (("port/rt64/play_menu.h", '#include "../front/settings.h"'),
                           ("port/front/options.h", '#include "settings.h"'),
                           ("port/front/panel.cpp", 'getenv("XDG_" "CONFIG_HOME")'),
                           ("port/rt64/inproc.cpp", '_wgetenv(L"APPDATA")'),
                           ("port/rt64/inproc.cpp", 'open("settings.ini")'),
                           ("port/rt64/conker/hooks.cpp", 'open("settings.ini")'),
                           ("port/rt64/patches/03-build.patch", patch_text + '+    getenv("XDG_CONFIG_HOME");\n'),
                           ("port/rt64/patches/03-build.patch", patch_text + "+    ${CONKER_LIVE_DIR}/../front/settings.cpp\n")):
            with self.subTest(name=name, text=text):
                self.put("port/front/settings.h", "struct Settings {};")
                self.put("port/front/settings.cpp", '#include "settings.h"')
                self.put(name, text)
                self.assertIn("settings file in the game's RT64 window", "\n".join(frontcheck.problems(self.root, [])))
                self.put(name, good[name])
        self.assertEqual(list(frontcheck.problems(self.root, [])), [])
        # The game itself still cannot use the channel or the panel.
        for text in ('getenv("CONKER_FRONT_FD")', '#include "../front/panel.h"', '#include "options.h"'):
            with self.subTest(text=text):
                self.put("port/src/main.c", text)
                self.assertTrue(list(frontcheck.problems(self.root, [])))

    def test_settings_literals_and_environment(self):
        for text in ('getenv("XDG" "_CONFIG_HOME")', '"settings" /* path */\n".ini"', '"settings"\\\n".ini"',
                     'getenv("SLOPRANO_SETTINGS")', 'host_getenv("PORT_SETTINGS")',
                     'getenv(name)', 'host_getenv(variable)', 'getenv("PORT_DUMP" "_PATH")'):
            with self.subTest(text=text):
                self.put("port/src/main.c", text)
                self.assertTrue(list(frontcheck.problems(self.root, [])))
        self.put("port/src/main.c", 'getenv("PORT_" "DUMP"); host_getenv("CONKER_ROM");')
        self.assertEqual(list(frontcheck.problems(self.root, [])), [])
        self.put("port/src/platform/host.c", "char *other(char *name) { return getenv(name); }")
        self.assertTrue(list(frontcheck.problems(self.root, [])))

    def test_quote_in_character_literal(self):
        self.put("port/src/main.c", """if (ch == '"') return getenv("SLOPRANO_SETTINGS");""")
        self.assertIn("getenv", "\n".join(frontcheck.problems(self.root, [])))

    def test_windows_environment(self):
        host = "port/src/platform/host_win32.c"
        lookup = 'GetEnvironmentVariableW(L"PORT_ORACLE_EEPROM_OUT", wide, capacity);'
        body = 'const char *host_getenv(const char *name) {\n    %s\n    return getenv(name);\n}'
        self.put(host, body % lookup)
        self.assertEqual(list(frontcheck.problems(self.root, [])), [])
        for expr in ('GetEnvironmentVariableW(L"PORT_SETTINGS", wide, capacity);',
                     'GetEnvironmentVariableW(name, wide, capacity);', 'getenv(other);'):
            with self.subTest(expr=expr):
                self.put(host, body % expr)
                self.assertTrue(list(frontcheck.problems(self.root, [])))
        self.put(host, body % lookup + "\n" + lookup)
        self.assertTrue(list(frontcheck.problems(self.root, [])))
        self.put(host, body % lookup)
        self.put("port/src/main.c", lookup)
        self.assertTrue(list(frontcheck.problems(self.root, [])))

    def test_environment_access(self):
        for expr in ('secure_getenv("SLOPRANO_SETTINGS")', 'custom_getenv(name)', 'environ[0]', '__environ[0]'):
            with self.subTest(expr=expr):
                self.put("port/src/main.c", f"char *f(void) {{ return {expr}; }}")
                self.assertTrue(list(frontcheck.problems(self.root, [])))
        self.put("port/src/main.c", 'secure_getenv("PORT_DUMP"); /* environ */ puts("__environ");')
        self.assertEqual(list(frontcheck.problems(self.root, [])), [])

    def test_expanded_environment_array(self):
        self.put("port/src/main.c", "char *f(void) { return ENV[0]; }")
        entry = {"directory": str(self.root), "file": "port/src/main.c",
                 "command": "cpp -DENV=__environ -o main.o -c port/src/main.c"}
        self.assertIn("__environ", frontcheck.scan_object(self.root, self.root, entry) or "")

    def test_continued_filename(self):
        self.put("port/src/main.c", 'const char *path = "settings\\\n.ini";')
        self.assertIn("settings.ini", "\n".join(frontcheck.problems(self.root, [])))

    def test_comments_escapes_and_line_breaks(self):
        self.put("port/src/main.c", r'''const char *s = "escaped \" getenv(name) //";
            // the next line is still a comment \
            getenv(name);
            /* '"' getenv(name); */ getenv("PORT_DUMP");''')
        self.assertEqual(list(frontcheck.problems(self.root, [])), [])
        for text in (r"""if (ch == '\'') getenv(name);""", '"unfinished\ngetenv(name); "',
                     'get\\\nenv(name);', '/* " */ getenv(name);'):
            with self.subTest(text=text):
                self.put("port/src/main.c", text)
                self.assertIn("getenv", "\n".join(frontcheck.problems(self.root, [])))
        for text in (r'"settings\x2eini"', r'"\163ettings" u8".ini"'):
            with self.subTest(text=text):
                self.put("port/src/main.c", text)
                self.assertIn("settings.ini", "\n".join(frontcheck.problems(self.root, [])))

    def test_environment_documentation(self):
        port = frontcheck.ROOT / "port"
        docs = [port / "README.md", port / "oracle/README.md", *(port / "docs").rglob("*.md")]
        names = {name for doc in docs for name in re.findall(r"\b[A-Z_][A-Z_0-9]*\b", doc.read_text())}
        self.assertEqual(frontcheck.GAME_ENV - names, set())

    def test_indirect_includes(self):
        self.put("port/src/main.c", '#include "../shared/bridge.h"')
        self.put("port/shared/bridge.h", '#include "next.h"')
        self.put("port/shared/next.h", '#include "bridge.h"\n#include "../front/settings.h"')
        self.assertTrue(list(frontcheck.problems(self.root, [])))
        self.put("port/src/main.c", "")
        self.put("port/front/window.cpp", '#include "../shared/bridge.h"')
        self.put("port/shared/next.h", '#include "bridge.h"\n#include "port/host.h"')
        self.assertTrue(list(frontcheck.problems(self.root, [])))

    def test_presenter(self):
        for name in ("conker/menu.h", "../include/port/host.h", "PR/ultratypes.h", "ultra64.h"):
            with self.subTest(name=name):
                self.put("port/front/window.cpp", f"#include <{name}>")
                self.assertTrue(list(frontcheck.problems(self.root, [])))

    def test_flags_and_link(self):
        self.put("port/gamebuild.tsv", "*\t-include prefs.h\tforced include")
        self.put("port/CMakeLists.txt", "target_sources(conker PRIVATE front/menu.cpp)\n"
                 "target_link_libraries(conker-live PRIVATE game)")
        self.assertEqual(len(list(frontcheck.problems(self.root, []))), 3)

    @patch.object(frontcheck, "expanded_problems", return_value=[])
    def test_expanded_commands(self, expanded):
        self.put("game.c", "")
        with patch.object(frontcheck.subprocess, "run") as run:
            run.return_value.stdout = "cc -DXDG_CONFIG_HOME=x -o game.o -c game.c\nar qc libother.a front/prefs.cpp.o"
            self.assertEqual(len(list(frontcheck.problems(self.root, [self.root]))), 2)

    @patch.object(frontcheck, "expanded_problems", return_value=[])
    def test_generated_sources(self, expanded):
        build = self.root / "port/build/test"
        with patch.object(frontcheck.subprocess, "run") as run:
            for name in ("oracle/state_tab.c", "stubs/stubs.c", "stubs/romdata_tab.c",
                         "types/types_tab.c", "another/new.c"):
                with self.subTest(name=name):
                    self.put(build / name, 'getenv("HOME")')
                    run.return_value.stdout = f"cc -o file.o -c {name}"
                    errors = list(frontcheck.problems(self.root, [build]))
                    self.assertEqual(len(errors), 1)
                    self.assertIn(name, errors[0])

    @patch.object(frontcheck, "expanded_problems", return_value=[])
    def test_compiler_dependencies(self, expanded):
        self.put("port/shared/forced.h", 'getenv("SLOPRANO_SETTINGS")')
        with patch.object(frontcheck.subprocess, "run") as run:
            run.side_effect = [
                Mock(stdout='sh -c "readelf -w file.o"\ncc -o main.o -c port/src/main.c'),
                Mock(stdout="main.o: #deps 1, deps mtime 1 (VALID)\n    port/shared/forced.h\n"),
            ]
            errors = list(frontcheck.problems(self.root, [self.root]))
            self.assertEqual(len(errors), 1)
            self.assertIn("port/shared/forced.h", errors[0])

    @patch.object(frontcheck, "expanded_problems", return_value=[])
    def test_macro_header_dependency(self, expanded):
        for header in ("port/front/empty.h", "port/front/no_suffix", "port/rt64/live_title.h", "port/shared/settings.h",
                       "conker/include/conker/menu.h"):
            with self.subTest(header=header):
                self.put(header, "")
                self.put("port/src/main.c", f"#define DIR {Path(header).parent}\n#define FILE {Path(header).name}\n"
                         "#define STR(x) #x\n#define HEADER(x) STR(x)\n#include HEADER(DIR/FILE)\n")
                command = "cc -I. -o main.o -c port/src/main.c"
                output = subprocess.check_output(["cpp", "-I.", "-MM", "port/src/main.c"], cwd=self.root, text=True)
                deps = [f"    {name}" for name in output.split()[1:]]
                with patch.object(frontcheck, "ninja", side_effect=[[command], deps]):
                    errors = list(frontcheck.problems(self.root, [self.root]))
                if header.startswith("conker/"):
                    self.assertEqual(errors, [])
                else:
                    self.assertIn(header, "\n".join(errors))

    @unittest.skipUnless(shutil.which("clang"), "needs the port compiler")
    def test_preprocessed_game_object(self):
        self.put("port/src/main.c", '#include <stdlib.h>\n#include "path.h"\n'
                 'const char *path = PREFIX SUFFIX;\n'
                 'void f(int ch) { if (ch == \'"\') LOOKUP("SLOPRANO_SETTINGS"); }\n')
        self.put("port/src/path.h", '#define PREFIX "settings"\n#define SUFFIX ".ini"\n')
        entries = [{"directory": str(self.root), "file": "port/src/main.c", "output": obj,
                    "command": f"clang -DLOOKUP={func} -o {obj} -c port/src/main.c"}
                   for obj, func in (("main.o", "getenv"), ("test.o", "puts"))]
        self.put("compile_commands.json", json.dumps(entries))
        self.put("main.o", "unchanged")
        with patch.object(frontcheck, "ninja", side_effect=[[entries[0]["command"]], []]):
            errors = list(frontcheck.problems(self.root, [self.root]))
        self.assertEqual(len(errors), 1)
        self.assertIn("settings.ini", errors[0])
        self.put("port/src/path.h", '#define PREFIX "safe"\n#define SUFFIX ".ini"\n')
        errors = list(frontcheck.expanded_problems(self.root, self.root, ["main.o"]))
        self.assertIn('getenv("SLOPRANO_SETTINGS")', errors[0])
        self.assertEqual(list(frontcheck.expanded_problems(self.root, self.root, ["test.o"])), [])
        self.assertEqual((self.root / "main.o").read_text(), "unchanged")

    def test_presenter_link_variable(self):
        self.put("port/CMakeLists.txt", 'set(CORE "port_host")\n'
                 'target_link_libraries(conker-live PRIVATE ${CORE})')
        self.assertTrue(list(frontcheck.problems(self.root, [])))

    def test_presenter_link_alias(self):
        self.put("port/CMakeLists.txt", "add_library(core ALIAS port_host)\n"
                 "target_link_libraries(conker-live PRIVATE core)")
        self.assertIn("conker-live", "\n".join(frontcheck.problems(self.root, [])))

    def test_game_link_alias(self):
        self.put("port/CMakeLists.txt", "add_library(view STATIC front/window.cpp)\n"
                 "add_library(UI::view ALIAS view)\n"
                 "target_link_libraries(conker PRIVATE UI::view)")
        self.assertIn("conker", "\n".join(frontcheck.problems(self.root, [])))

    def test_missing_compile_commands(self):
        self.put("port/src/main.c", '#define PREFIX "settings"\nconst char *path = PREFIX ".ini";')
        script = self.root / "port/tools/frontcheck.py"
        script.parent.mkdir()
        shutil.copy(frontcheck.__file__, script)
        for args in ([], ["port/build/missing"]):
            with self.subTest(args=args):
                result = subprocess.run([sys.executable, script, *args], cwd=self.root, text=True, capture_output=True)
                self.assertNotEqual(result.returncode, 0)
                self.assertIn("compile_commands.json", result.stderr)
                self.assertNotIn("Traceback", result.stderr)
        result = subprocess.run([sys.executable, script, "--partial"], cwd=self.root, text=True, capture_output=True)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn("partial", result.stdout.lower())

    def test_fallback_notice(self):
        adr = frontcheck.ROOT / "port/docs/adr/0022-front-end.md"
        self.assertIn("If RT64 cannot start, the player is told, and play starts in N64 mode.",
                      " ".join(adr.read_text().split()))

    def test_front_library(self):
        self.put("port/CMakeLists.txt", "add_library(ui STATIC front/window.cpp)\n"
                 "target_link_libraries(conker PRIVATE ui)")
        self.assertTrue(list(frontcheck.problems(self.root, [])))
