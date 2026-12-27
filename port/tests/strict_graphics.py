"""Inspect strict conker's compile commands, link map and symbols (ADRs 0023 and 0024)."""
import json
from pathlib import Path
import re
import subprocess
import sys


def inspect(binary):
    build = binary.parent
    # The same source can also build with play flags for a different target.
    strict = {"conker", "game", "port_platform", "port_raster_threads", "port_host", "gametypes"}
    seen = set()
    forbidden = re.compile(
        r"\bsrc/play/|"  # the folder of the play-only files (port/README.md, "Layout")
        r"PORT_RT64_|PORT_READ_PROBES|/port/rt64/|libconker-gpu|conker_gpu_|"
        r"PORT_NEED_ONLY|\b(?:need_only|picture_redraw|redraw_draw|port_redrawTask|port_rasterCarry|drawNeedRows|needSprite|port_rasterNoiseSkip|port_\w+Need)\b|"
        r"PORT_WIDE_|\b(?:widescreen_hud|widescreen_capacity|__wrap_gfx_allocDisplayLists|__wrap_cutscene_sendGfxTask|__wrap_heap_free)\b|"
        r"\b(?:play_groups|port_groups\w+|__wrap_camera_reset(?:View)?|__wrap_script_actorCommand)\b|"
        r"\b__wrap_(?:actor_respawn|player_moveToSpawn|model_queue(?:Reflection|WaterReflections))\b|"
        r"\b(?:draw_census|drawCensus\w*|port_liveFlatWords|port_liveIndex)\b|"
        r"\b(?:play_side|play_ranges|side_list\.h|port_side\w+|__wrap_osSendMesg|__wrap_osSpTaskStartGo)\b|"
        r"\b(?:play_graphics|play_rdp|widescreen_math|widescreen_views|rt64_reads|inproc\.(?:cpp|h))\b|"
        r"\b__wrap_(?:guPerspectiveF|view_\w+|env_drawSky|port_pictureAssetBytes)\b|"
        r"\b(?:port_playGraphics|port_liveGBI|port_liveCompare(?:Play)?|wide_\w+|__wrap_host_exit)\b")

    def reject(where, text):
        if match := forbidden.search(text):
            sys.exit(f"{where} includes {match[0]}")

    # Each other target that conker links is strict too: a static library, or objects of an object library.
    link_map = (build / "conker.map").read_text()
    linked = set(re.findall(r"\blib([\w+.-]+)\.a\b|\bCMakeFiles/([^/\s]+)\.dir/", link_map))
    linked = {name for pair in linked for name in pair if name}
    for entry in json.loads((build / "compile_commands.json").read_text()):
        target = re.search(r"CMakeFiles/([^/]+)\.dir/", entry["output"])
        if target and target[1] in strict | linked:
            seen.add(target[1])
            reject(entry["output"], entry["command"])
    if strict - seen:
        sys.exit(f"Missing compile commands for {sorted(strict - seen)}")
    if "libport_platform.a" not in link_map:
        sys.exit("Missing strict platform archive in conker.map")
    reject("conker.map", link_map)
    symbols = subprocess.check_output(["nm", binary], text=True)
    if " main" not in symbols:
        sys.exit("Missing conker symbols")
    reject("conker symbols", symbols)
    print("Strict compile commands, link map and symbols contain no RT64 play code.")


if __name__ == "__main__":
    inspect(Path(sys.argv[1]).resolve())
