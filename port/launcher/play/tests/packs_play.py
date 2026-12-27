"""packs_play.py --launcher PROGRAM --game FAKEGAME --presenter FAKEPRESENTER --repo REPO --work DIR

The conversion of .htc texture packs during play, through the native launcher and the fake game in RT64 mode. Checks:
- a pack that the player chooses in the menu is converted while the game runs;
- the pack of --texture-pack is saved only when the player chooses it in the menu;
- a start with a chosen pack keeps the finished pictures of its unfinished conversion, and deletes the unfinished work
  of another pack;
- an automatic run converts nothing and deletes nothing, and neither does --record, which has no menu: the game's window
  then does not hear that a conversion comes;
- the game always hears which ROM has the font, and hears that the player wants sharper text only then.
  N64 mode hears neither.
It needs REPO/baserom.us.z64 (else status 77). No window and no sound."""
import argparse, gzip, os, random, shutil, struct, sys
from pathlib import Path

from rumble_play import prepare, run


def pack(path, names, side):
    """An .htc file with one picture of noise for each name: 8 bytes of head, then records of RGBA8 pictures."""
    noise = random.Random(1)
    with gzip.open(path, "wb", 1) as f:
        f.write(struct.pack("<II", 0x08000000, 0x40020000))
        for name in names:
            data = noise.randbytes(side * side * 4)
            f.write(struct.pack("<QIIIHHBHI", name, side, side, 0x8058, 0x1908, 0x1401, 1, 3 << 8, len(data)) + data)


def main():
    p = argparse.ArgumentParser()
    for name in ("launcher", "game", "presenter", "repo", "work"):
        p.add_argument("--" + name, type=Path, required=True)
    args = p.parse_args()
    work = prepare(args, "packs_play")
    if not work:
        return 77
    failures = []

    def check(ok, text):
        if not ok:
            failures.append(text)
            print("FAIL:", text)

    rows = [line.split() for line in (args.repo / "port/textures/names.txt").read_text().splitlines() if line[:1] != "#"]
    names = [int(row[0], 16) for row in rows if len(row) > 2 and row[2] == "3d"]
    pack(work / "Tiny.htc", names[:5], 32)
    pack(work / "Long.htc", names[:40], 1024)

    def packs(name, *files):
        folder = work / name / "data/sloprano64/texture-packs"
        shutil.rmtree(work / name, ignore_errors=True)
        folder.mkdir(parents=True)
        for file in files:
            os.link(work / f"{file}.htc", folder / f"{file}.htc")
        return folder

    def play(name, command, game, settings=""):
        """Whether the launcher told the game that it converts packs."""
        status, err, _, _ = run(args, work / name, command, game + ",packs=1", "controller Pad\n", settings=settings, clean=False)
        check(status == 0, f"{name}: status {status}: {err}")
        children = (work / name / "children.log").read_text()
        check("CONKER_TEXTURE_PACKS=" in children, f"{name}: the game has no folder of packs: {children}")
        words = children.split()
        # The path of the ROM can have any character. fake_game sorts the names, so the packs come next.
        check(f" CONKER_SHARP_TEXT_ROM={args.rom} CONKER_TEXTURE_PACK" in children,
              f"{name}: the game does not hear which ROM has the font: {children}")
        check(("CONKER_SHARP_TEXT=1" in words) == ("sharp_text = true" in settings), f"{name}: sharper text: {children}")
        return "CONKER_TEXTURE_PACK_CONVERT=1" in children

    chosen = "[video]\ntexture_pack = {}\n".format
    folder = packs("menu", "Tiny", "Long")
    told = play("menu", [], "frames=60,menu=5:open+set video.texture_pack=Tiny+close,nap=20:3000")
    check(told, "menu: the game does not hear that packs are converted")
    check((folder / "Tiny/rt64.json").is_file(), "menu: the chosen pack is not converted")
    check(not (folder / "Long").exists() and not (folder / ".Long.part").exists(), "menu: another pack is converted")

    packs("sharp")
    play("sharp", [], "frames=60,menu=5:open+set menu.sharp_text=true+close")
    saved = (work / "sharp/config/sloprano64/settings.ini").read_text()
    check("sharp_text = true" in saved, f"sharp: the choice is not saved: {saved}")
    play("sharp", [], "frames=60", "[menu]\nsharp_text = true\n")
    play("sharp", [], "frames=60", "[menu]\nsharp_text = maybe\n")
    # A replay and a recovery of a recording use the saved choice too, as they use the chosen pack: only the picture changes.
    # --record needs a script with a controller, and the recovery takes a recording that is not complete.
    on = "[menu]\nsharp_text = true\n"
    play("sharp", ["--record", "rec", "--fast", "--stop-after-pads", "40"], "frames=1000", on)
    play("sharp", ["--replay", "rec", "--fast"], "frames=1000", on)
    play("sharp", ["--replay", "rec", "--fast"], "frames=1000")
    part = work / "sharp/part"
    shutil.copytree(work / "sharp/rec", part)
    for name in ("native-movie.json", "final.eep"):
        (part / name).unlink(missing_ok=True)
    play("sharp", ["--recover", "part", "--out", "out", "--fast"], "frames=1000", on)
    # N64 mode never hears of it, saved or not.
    status, err, _, _ = run(args, work / "sharp", ["--original"], "frames=60,packs=1", "controller Pad\n",
                            settings="[menu]\nsharp_text = true\n", clean=False)
    children = (work / "sharp/children.log").read_text()
    check(status == 0 and children and "CONKER_SHARP_TEXT" not in children and "CONKER_TEXTURE_PACK" not in children,
          f"sharp in N64 mode: status {status}: {err}: {children}")

    folder = packs("start", "Long")
    play("start", [], "frames=60,nap=20:4000", chosen("Long"))
    unfinished = folder / ".Long.part"
    before = {file: file.stat().st_mtime_ns for file in unfinished.rglob("*.dds")}
    check(before, "start: no finished picture after 4 seconds")
    # The unfinished work of another pack, whose .htc file is there.
    os.link(work / "Tiny.htc", folder / "Tiny.htc")
    other = folder / ".Tiny.part"
    other.mkdir()
    (other / "state").write_text((unfinished / "state").read_text().replace("Long.htc", "Tiny.htc"))
    shutil.copytree(folder, work / "automatic-packs", symlinks=True)
    play("start", [], "frames=60,nap=20:500", chosen("Long"))
    check(not other.exists(), "start: the unfinished work of another pack stays")
    kept = [file for file, time in before.items() if file.exists() and file.stat().st_mtime_ns == time]
    check(len(kept) == len(before), f"start: {len(kept)} of {len(before)} finished pictures stay")

    # --texture-pack is for one run. When the player chooses the same pack in the menu, the launcher saves it.
    settings = work / "option/config/sloprano64/settings.ini"
    for choice, saved in ("", "Other"), ("set video.texture_pack=Tiny+", "Tiny"):
        folder = packs("option", "Tiny")
        play("option", ["--texture-pack", "Tiny"], f"frames=60,menu=5:open+{choice}close,nap=20:500", chosen("Other"))
        check(f"texture_pack = {saved}\n" in settings.read_text(), f"option: not {saved} in {settings.read_text()}")

    folder = packs("automatic")
    shutil.rmtree(folder)
    (work / "automatic-packs").rename(folder)
    before = {file: file.stat().st_mtime_ns for file in folder.rglob("*")}
    for command in (["--frames", "60", "--fast"], ["--frames", "60"], ["--record", str(work / "recording")]):
        told = play("automatic", command, "frames=60,nap=20:1000", chosen("Long"))
        check(not told, f"{command}: the game waits for a conversion")
        check(before == {file: file.stat().st_mtime_ns for file in folder.rglob("*")}, f"{command}: an automatic run changes the packs")

    if failures:
        return 1
    print("packs_play: all cases passed")
    return 0


if __name__ == "__main__":
    sys.exit(main())
