"""Exercise the strict build inspection without compiling the game."""
import json
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

import strict_graphics


class StrictGraphicsTest(unittest.TestCase):
    def test_inproc_checkout_name_is_not_a_build_marker(self):
        build = Path(self.enterContext(tempfile.TemporaryDirectory()))
        source = "/work/checkout/port/src/platform/main.c"
        entries = [{"output": f"CMakeFiles/{target}.dir/main.c.o", "command": f"clang -c {source}"}
                   for target in ("conker", "game", "port_platform", "port_raster_threads", "port_host", "gametypes")]
        commands = build / "compile_commands.json"
        commands.write_text(json.dumps(entries))
        (build / "conker.map").write_text("libport_platform.a(main.c.o)\n")
        with patch("subprocess.check_output", return_value="0000 T main\n"), patch("builtins.print"):
            strict_graphics.inspect(build / "conker")
            # A new library that compiles a file of src/play/ is a problem only if conker links it.
            extra = {"output": "CMakeFiles/new_library.dir/new.c.o", "command": "clang -c /work/port/src/play/new.c"}
            commands.write_text(json.dumps([*entries, extra]))
            strict_graphics.inspect(build / "conker")
            for linked in ("libnew_library.a(new.c.o)", "CMakeFiles/new_library.dir/new.c.o"):
                with self.subTest(linked=linked), self.assertRaisesRegex(SystemExit, "new.c.o includes src/play/"):
                    (build / "conker.map").write_text(f"libport_platform.a(main.c.o)\n{linked}\n")
                    strict_graphics.inspect(build / "conker")
            (build / "conker.map").write_text("libport_platform.a(main.c.o)\n")
            for marker in ("-c /work/port/src/play/new.c",
                           "-DPORT_RT64_INPROC=1", "-include inproc.h", "inproc.cpp.o", "play_side.c.o",
                           "play_ranges.c.o", "side_list.h", "port_sideMatrix", "__wrap_osSpTaskStartGo",
                           "play_groups.c.o", "port_groupsTask", "port_groupsShown", "__wrap_camera_reset",
                           "__wrap_model_queueWaterReflections", "__wrap_actor_respawn", "__wrap_player_moveToSpawn",
                           "draw_census.c.o", "draw_census.h", "drawCensusBegin", "drawCensusCommand",
                           "port_liveFlatWords", "port_liveIndex", "port_sideDraw", "widescreen_views.c.o",
                           "wide_start", "__wrap_guPerspectiveF", "widescreen_capacity.c.o", "-DPORT_WIDE_VIEWS=1",
                           "widescreen_hud.c.o", "wide_hudResolve",
                           "__wrap_gfx_allocDisplayLists", "__wrap_cutscene_sendGfxTask", "__wrap_heap_free",
                           "__wrap_view_allocViews", "__wrap_view_buildFrustumPlanes",
                           "__wrap_view_setFrustumSlopes", "__wrap_env_drawSky", "__wrap_port_pictureAssetBytes"):
                with self.subTest(marker=marker), self.assertRaises(SystemExit):
                    entries[0]["command"] = f"clang {marker} -c {source}"
                    commands.write_text(json.dumps(entries))
                    strict_graphics.inspect(build / "conker")
