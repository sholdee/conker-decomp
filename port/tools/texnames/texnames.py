#!/usr/bin/env python3
"""Make port/textures/names.txt: the names that texture packs use for the textures of the US game.

    texnames.py --rom ROM --hasher PROGRAM --rt64name PROGRAM --work DIR [--check]

A pack for an N64 emulator (.htc) names a picture by a checksum of the texture's bytes and one of its palette. A pack
for RT64 names it by a hash of the texture memory. The table gives the RT64 names for each old name, so the
port can convert a pack without the old checksum code. Each row holds:

    old-name texture kind origin RT64-name... [+ RT64-name...]

- old-name: palette checksum and texture checksum, 8 hex digits each (palette 00000000: no palette). A pack can also give
  palette 00000000 to a picture for a texture that has a palette. That picture is then for every row with the same
  texture checksum, except a row that has a picture with its own palette in the pack.
- texture: the number in the game's texture pool (tex/N, as in viewer/), a particle file (t/0/N) or a letter of the
  font (letter/N).
- kind: 2d for text, menus and other pictures on the screen (the lists that start with SCREEN), flat for pictures of the scene that
  the game draws as flat rectangles, like bees and glows (FLAT), 3d for the rest of the scene.
- origin: where the reading (format, size, palette) comes from, the first one if there are several:
    list      the tile that a display list of a model or a level sets
    table     a texture table of the game, or a display list that such a table completes
    code      drawing code of the game with a fixed size
    sky, particle, letter    the sky, the particle files and the text font
    seen      an old name that a texture pack shows and the rules above do not give (ALIAS)
- RT64 names after the "+": the smaller sizes (mipmaps) of the texture. They get the picture of the full size.

What the table leaves out: textures that the game never loads, readings with leftover tile settings (also rows of less
than 8 bytes, which the texture memory does not have), pictures that the game makes itself, and textures that RT64 names
by the whole texture memory, because leftovers of other textures change that name.

The table holds checksums and names only: no ROM bytes, no pictures and nothing of a texture pack.

Both programs stay outside the repository:
- PROGRAM of --hasher is texture_hasher of RT64 (src/tools), unchanged. The script reads only its output, the pairs of
  names. Its checksum code is GPL, so no part of it goes into the port.
- PROGRAM of --rt64name is rt64name.cpp of this folder, built against RT64.
DIR gets game data (textures in RT64's dump form, about 600 MB). It must be outside the repository.
"""
import argparse, collections, json, re, shutil, subprocess, sys
from array import array
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
TABLE = ROOT / 'port/textures/names.txt'
BITS = (4, 8, 16, 32)
FONT = (0x40F10, 0x42450)  # The text font in the US ROM: letters, each with a header of 8 bytes and packed rows.
PARTS = 4
# The tile has 63 rows and the palette is the 64th, but an emulator reads 64 rows. So the old name is another one.
ALIAS = [('tex/2343', (2, 0, 63, 63), (2, 0, 64, 64, 32))]
# The code that draws on the screen, and the tables of its textures (names in conker/symbol_addrs.us.txt).
SCREEN = ('textqueue.c', 'fontdraw.c', 'hudoverlay.c', 'playeroverlay.c', 'killrespawn.c', 'modelbeam.c:beam_showFadeSprite',
          'spriteroutines.c', 'vieweffects.c', 'overlay.c')
SCREEN_TABLES = re.compile(r'(gText|gHud|gDemoScreen)\w+')
# The second layer of a sprite of spriteroutines.c, and a gun sight that no code of the game names.
SCREEN_ADDRESSES = {'80091900', '80091834'}
# The rows of gEffectTextures (12 bytes each) that these files draw on the screen: the gun sights with their side panels
# and the frame of the scope, and a ball that hops across the screen.
SCREEN_ROWS = {
    'effects_sight.c': (0x5D, 0x64, 0x65, 0x72, 0x73, 0x7B, 0x7C, 0x99, 0x9A, 0x9B, 0x9C, 0x9D, 0x9E, 0xB4, 0xB5, 0xB6, 0xB7, 0xB8),
    'hopsprite.c': (0xC1,),
}
# The functions that draw a rectangle with a texture on the screen. A new one must be added here by hand. A name that the
# source no longer has stops the script and the unit test.
DRAWERS = ('sprite_newScreenSprite', 'sprite_newSprite2D', 'sprite_newSprite2DDefault', 'sprite_drawScreen', 'sprite_drawScreenAt',
           'sprite_drawPlaced', 'sprite_drawPlacedEx', 'sprite_drawImage', 'gSPTextureRectangle', 'gSPScisTextureRectangle')
# The other files that call a function of DRAWERS, and why their textures are not in the lists above. A file that is in no
# list stops the script and the unit test: look at what it draws, then put it in the right list.
OTHER_DRAWERS = {
    'fadesprite.c': 'its texture is already 2d: hud_drawStartupScene draws the same one',
    'textbox.c': 'its textures are the gText tables',
    'statcounter.c': 'its digits are already 2d: hud_drawNumber draws them too',
    'fixedfont.c': 'a font that is not in the texture pool',
    'screensprite.c': 'the drawer itself',
    'sprite2d.c': 'the drawer itself',
    'spritedraw.c': 'the drawer itself',
    'spriteparticle.c': 'effects of the scene',
    'lensflare.c': 'the glow of a light in the scene',
    'blood.c': 'blood on the glass, the scene uses the same pictures',
    'emissionsource.c': 'splats and cracks on the glass, effects and no part of the display',
    'slidingsprite.c': 'drops on the glass, footprints in the scene use the same pictures',
    'smokeemitter.c': 'puffs and drops, the scene uses the same pictures',
    'twosidedemitter.c': 'the flash of a gun, the scene uses the same picture',
    'effects_sfx_w1_bee_cavern.c': 'flames, trails in the scene use the same picture',
    'delayedburst.c': 'effects of the scene, and digits that are already 2d',
    'frameimage.c': 'copies the picture of the game',
    'realtimeshadow.c': 'a shadow that the game makes itself',
    'tint.c': 'copies the picture of the game',
    'visprobe.c': 'copies the picture of the game',
    'zrowcopy.c': 'copies the depth of the picture',
}
# Other pictures from texture tables that recordings show as flat rectangles only.
FLAT = {f'tex/{n}' for n in (
    939, 940, 941, 942, 945, 946, 947, 948, 1202, 1203, 1213, 1327, 1561, 1812, 1823, 1825, 1930, 2339, 2340, 2341, 2342, 4162,
)}
# The places in viewer/src/formats/texture/texinfo.ts where a copy of the viewer notes the tile of each use.
NOTES = [
    ('        const r = imageReading(u.image, u.tile, u.ownPalette);\n',
     "        if (r) ((globalThis as any).USES ??= []).push([`tex/${(u as any).id}`, u.image.fmt, u.image.siz, r.info.w, r.info.h, "
     'r.info.stride, u.tile?.masks ?? 0, u.tile?.maskt ?? 0, u.tile ? ((u.tile.lrs - u.tile.uls) >> 2) + 1 : 0, '
     'u.tile ? ((u.tile.lrt - u.tile.ult) >> 2) + 1 : 0, r.info.interleaved, !!u.ownPalette, 2, 0]);\n'),
    ("  info.interleaved = u.load.kind === 'block' && u.load.dxt === 0;\n",
     '  ((globalThis as any).USES ??= []).push([`tex/${id}`, u.tile.fmt, t.siz, w, h, stride, u.tile.masks, u.tile.maskt, '
     'u.tile.w, u.tile.h, info.interleaved, !!ownPalette, u.tt, u.tile.tmem]);\n'),
]


def up(n, unit):
    return (n + unit - 1) // unit * unit


def row_bytes(siz, w):
    return up(w * BITS[siz], 64) // 8


def swap_odd_rows(data, stride):
    """A block load exchanges the two words of each 8 bytes in odd rows."""
    out = bytearray(data)
    for y in range(stride, len(out), 2 * stride):
        for i in range(y, min(y + stride, len(out) - 7), 8):
            out[i:i + 8] = out[i + 4:i + 8] + out[i:i + 4]
    return bytes(out)


Reading = collections.namedtuple('Reading', 'id off fmt siz w h stride own origin linear', defaults=[None])


def unknown_drawers():
    """The source files that draw on the screen and are in no list, the names in a list that draw nothing, and the names of
    DRAWERS that the source does not have."""
    listed = {place.split(':')[0] for place in SCREEN} | {*SCREEN_ROWS, *OTHER_DRAWERS}
    call = re.compile(rf'\b({"|".join(DRAWERS)})\(')
    calls = {file.name: set(call.findall(file.read_text(errors='replace'))) for file in (ROOT / 'conker/src').rglob('*.c')}
    draw = {name for name, found in calls.items() if found}
    return sorted(draw - listed), sorted({*SCREEN_ROWS, *OTHER_DRAWERS} - draw), sorted(set(DRAWERS) - set().union(*calls.values()))


class Game:
    """The textures of the ROM, and the readings that the game uses."""

    def __init__(self, rom, work):
        copy = work / 'viewer/src'
        shutil.copytree(ROOT / 'viewer/src', copy)
        (work / 'viewer/node_modules').symlink_to(ROOT / 'viewer/node_modules')
        shutil.copy(ROOT / 'viewer/package.json', work / 'viewer')
        info = copy / 'formats/texture/texinfo.ts'
        text = info.read_text()
        for line, note in NOTES:
            if text.count(line) != 1:
                sys.exit(f'texnames: this line must be in {info.name} once: {line.strip()}')
            text = text.replace(line, line + note)
        info.write_text(text)
        script = copy.parent / 'textures.ts'
        shutil.copy(Path(__file__).with_name('textures.ts'), script)
        subprocess.run(['node', script, copy, rom, work], check=True)
        known = json.loads((work / 'textures.json').read_text())
        blob = (work / 'textures.bin').read_bytes()
        self.data = {t['id']: blob[t['at']:t['at'] + t['size']] for t in known['textures'] + known['particles']}
        self.readings, self.done, self.left_out = [], set(), collections.Counter()
        self.alive = {t['id'] for t in known['textures'] if not t['dead']}
        symbols = dict(re.findall(r'^(\w+) = 0x(\w{8});', (ROOT / 'conker/symbol_addrs.us.txt').read_text(), re.M))
        tables = {address for name, address in symbols.items() if SCREEN_TABLES.fullmatch(name)}
        tables |= SCREEN_ADDRESSES | {f'{int(symbols["gEffectTextures"], 16) + 12 * n:08X}' for rows in SCREEN_ROWS.values() for n in rows}
        self.screen = {t['id'] for t in known['textures'] for e in t['evidence'] if e['src'].startswith(SCREEN)
                       or 'gHudImagePanelSprite' in e['src'] or e['kind'] == 'table' and tables & set(re.findall(r'\(0x(\w{8})\)', e['src']))}
        self.left_out['texture that the game never loads'] = len(known['textures']) - len(self.alive)
        for use in known['uses']:
            self.display_list(*use)
        for t in known['textures']:
            if not t['dead']:
                for e in t['evidence']:
                    self.table(t['id'], **{k: e[k] for k in ('kind', 'fmt', 'siz', 'w', 'h', 'stride', 'frames', 'layout')})
        for p in known['particles']:
            self.particle(p)
        self.letters(Path(rom).read_bytes())

    def add(self, id, off, fmt, siz, w, h, stride, own, origin, linear=None):
        key = (id, off, fmt, siz, w, h, stride, own)
        if key in self.done:
            return
        self.done.add(key)
        room = len(self.data[id]) - self.palette_bytes(siz, own)
        half = stride // 2 if siz == 3 else stride  # RGBA32 uses both halves of the texture memory.
        used = half * (h - 1) + max(w * min(BITS[siz], 16) // 8, 1)
        if half < 8:  # RT64 gets 0 for the length of a row, so the name says nothing about the picture.
            self.left_out['reading with a row of less than 8 bytes'] += 1
        elif w < 1 or h < 1 or off + stride * (h - 1) >= room:
            self.left_out['reading that does not fit its texture'] += 1
        elif used > (2048 if siz == 3 or own else 4096):
            self.left_out['reading larger than the texture memory'] += 1
        else:
            self.readings.append(Reading(*key, origin, linear))

    @staticmethod
    def palette_bytes(siz, own):
        return (32 if siz == 0 else 512) if own else 0

    def display_list(self, id, fmt, siz, w, h, stride, masks, maskt, tw, th, inter, own, tt, tmem):
        """The tile state of a display list. The mask or the tile ends the picture, whichever is smaller."""
        if tmem or id not in self.alive:
            return
        # Mode 0: the list does not set the palette mode itself, but it loads the palette of the texture.
        own = siz <= 1 and (own or tt in (2, 3))
        width = min(1 << masks if masks else 9999, tw or 9999) if masks or tw else w
        height = min(1 << maskt if maskt else 9999, th or 9999) if maskt or th else h
        self.add(id, 0, fmt, siz, width, height, stride, own, 'list', None if inter else (0, stride))
        if masks and 1 << masks > width:  # A texture that scrolls: RT64 reads as many texels as the mask lets through.
            self.add(id, 0, fmt, siz, 1 << masks, height, stride, own, 'list', None if inter else (0, stride))

    def table(self, id, kind, fmt, siz, w, h, stride, frames, layout):
        own = fmt == 2
        if kind == 'sky':
            return self.add(id, 0, 2, siz, w - 2, h, stride, True, 'sky')
        if kind not in ('table', 'code', 'trace', 'dl-table'):
            return
        origin = kind if kind in ('code', 'dl-table') else 'table'
        if layout != 'plain':  # A color picture, and its transparency behind it.
            self.add(id, 0, 0, 2, w, h, row_bytes(2, w), False, origin)
            self.add(id, row_bytes(2, w) * h, 4, 0, w, h, row_bytes(0, w), False, origin)
            return
        frames = max(frames, 1)
        size = (len(self.data[id]) - self.palette_bytes(siz, own)) // frames
        tall = h
        if (stride // 2 if siz == 3 else stride) * h > (2048 if own or siz == 3 else 4096):
            tall = max((x for x in (22, 32, 64) if h % x == 0), default=0)  # The game draws it in strips.
        for frame in range(frames):
            for y in range(0, h, tall) if tall else ():
                for f in (fmt, 0) if kind == 'dl-table' and own else (fmt,):
                    self.add(id, frame * size + y * stride, f, siz, w, tall, stride, own, origin)

    def particle(self, p):
        """Each frame: a color picture (RGBA16) and its transparency (I4). The color tile covers both."""
        w, size = p['width'], p['frameSize']
        for start in range(0, p['frameCount'] * size if w else 0, size):
            h, load = size * 2 // (5 * w), (start, w * 2)
            self.add(p['id'], start, 0, 2, w, size // (w * 2), w * 2, False, 'particle', load)
            self.add(p['id'], start + w * 2 * h, 4, 0, w, h, row_bytes(0, w), False, 'particle', load)

    def letters(self, rom):
        """The text font as the game unpacks it: runs of a shade, an empty row above and below."""
        at, end = FONT
        n = 0
        while at + 15 < end:
            w, h, size = rom[at] + 1, rom[at + 1] + 1, int.from_bytes(rom[at + 4:at + 8], 'big')
            if size < 8:
                break
            stride, p, rows = up(w, 8), at + 8, bytearray(up(w, 8) * (h + 2))
            for y in range(1, h + 1):
                x = 1
                while x < w:
                    for _ in range((rom[p] & 15) + 1):
                        if x < stride:
                            rows[y * stride + x] = rom[p] & 0xF0
                        x += 1
                    p += 1
            self.data[f'letter/{n}'] = swap_odd_rows(rows, stride)
            self.add(f'letter/{n}', stride, 4, 1, stride, h, stride, False, 'letter')
            self.add(f'letter/{n}', 0, 4, 1, stride, h + 1, stride, False, 'letter')
            at, n = at + size, n + 1

    def texels(self, r):
        data = self.data[r.id]
        return data[r.off:len(data) - self.palette_bytes(r.siz, r.own)]

    def palette(self, r):
        size = self.palette_bytes(r.siz, r.own)
        return self.data[r.id][-size:] if size else b''

    def tmem(self, r, alone=False):
        """The texture memory (4,096 bytes) after the game loaded the texture. alone: with nothing behind its last row."""
        data = self.texels(r)[:r.stride * r.h if alone else 4096]
        if r.linear and r.siz != 3:
            start, stride = r.linear
            data = swap_odd_rows(self.data[r.id][start:start + 4096], stride)[r.off - start:]
        low, high = data, b''
        if r.siz == 3:
            low, high = (b''.join(data[i + k:i + k + 2] for i in range(0, len(data), 4)) for k in (0, 2))
        if r.own:
            palette = self.palette(r)
            low, high = data[:2048], b''.join(palette[i:i + 2] * 4 for i in range(0, len(palette), 2))
        return (low.ljust(2048, b'\0') + high if high else low).ljust(4096, b'\0')[:4096]


def words(data):
    """RT64 keeps the N64's memory with the bytes of each 32-bit word in the order of a PC."""
    a = array('I', data)
    a.byteswap()
    return a.tobytes()


def tile(fmt, siz, line, lrs, lrt, tmem=0, masks=0, maskt=0):
    return dict(cms=0, cmt=0, fmt=fmt, line=line, lrs=lrs, lrt=lrt, masks=masks, maskt=maskt, palette=0, shifts=0, shiftt=0,
                siz=siz, tmem=tmem, uls=0, ult=0)


def dump(game, r, base):
    """One texture in the form of RT64's texture dump."""
    def write(suffix, content):
        Path(f'{base}.{suffix}').write_bytes(content if isinstance(content, bytes) else json.dumps(content).encode())
    texels = game.texels(r)
    size = len(game.data[r.id]) - r.off
    load = min(len(texels), 4096)
    count = up(max(load, r.stride * r.h), 8)
    data = game.data[r.id][r.off:][:min(count, size)].ljust(count, b'\0')
    log = lambda n: n.bit_length() - 1 if n & (n - 1) == 0 else 0
    write('rice.rdram', words(data))
    write('rice.json', dict(tile=tile(r.fmt, 2, 0, max(load // 2, 1) - 1, 0),
                            texture=dict(address=1 << 20, fmt=r.fmt, siz=2, width=1), type='Block'))
    if r.own:
        colors = 16 if r.siz == 0 else 256
        write('rice.palette.rdram', words(game.palette(r).ljust(colors * 8, b'\0')))
        write('rice.palette.json', dict(tile=tile(0, 0, 0, (colors - 1) * 4, 0, 256),
                                        texture=dict(address=2 << 20, fmt=0, siz=2, width=1), type='TLUT'))
    write('tile.json', dict(height=r.h, width=r.w, tlut='RGBA16' if r.own else 'None',
                            tile=tile(r.fmt, r.siz, r.stride // (16 if r.siz == 3 else 8), (r.w - 1) * 4, (r.h - 1) * 4, 0, log(r.w), log(r.h))))
    write('tmem', data[:4096].ljust(4096, b'\0'))


def old_names(game, readings, work, hasher):
    """The old name of each reading, None if its last row ends behind the texture. The dumps carry a running number in place of an RT64 name."""
    for part in range(PARTS):
        (work / f'dump/{part}').mkdir(parents=True)
    for n, r in enumerate(readings):
        dump(game, r, work / f'dump/{n % PARTS}/{n:016x}.v5')
    runs = [subprocess.Popen([hasher, work / f'dump/{part}', '--rice'], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL) for part in range(PARTS)]
    if any([run.wait() for run in runs]):
        sys.exit('texnames: the hasher failed')
    names = {}
    for part in range(PARTS):
        for t in json.loads((work / f'dump/{part}/rt64.json').read_text())['textures']:
            texels, _, _, *palette = t['hashes']['rice'].split('#')
            names[int(t['hashes']['rt64'], 16)] = f'{int(palette[0], 16) if palette else 0:08x}{int(texels, 16):08x}'
    return [names.get(n) for n in range(len(readings))]


def rt64_names(entries, work, program):
    """The RT64 name of each entry (fmt, siz, stride, width, height, has a palette, texture memory)."""
    with open(work / 'tmem.bin', 'wb') as f:
        f.writelines(e[-1] for e in entries)
    lines = ''.join(f'{fmt} {siz} {stride // (16 if siz == 3 else 8)} {w} {h} {0x8000 if own else 0}\n' for fmt, siz, stride, w, h, own, _ in entries)
    names = subprocess.run([program, work / 'tmem.bin'], input=lines, text=True, capture_output=True, check=True).stdout.split()
    if len(names) != len(entries):
        sys.exit(f'texnames: {len(entries)} readings, but {len(names)} RT64 names')
    return names


def smaller_sizes(game, r):
    """The mipmaps that follow the full size in the file. Each one is a reading of its own."""
    data, pos = game.texels(r), r.stride * r.h
    full = r.stride * 8 // BITS[r.siz]
    for level in range(1, 6):
        w, h = max(full >> level, 1), max(r.h >> level, 1)
        stride = max(up(w * 2, 8) * 2, 16) if r.siz == 3 else row_bytes(r.siz, w)
        if pos + stride * h > len(data):
            return
        yield Reading(r.id, pos, r.fmt, r.siz, w, h, stride, r.own, 'level')
        pos += stride * h


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument('--rom', type=Path, required=True)
    p.add_argument('--hasher', type=Path, required=True)
    p.add_argument('--rt64name', type=Path, required=True)
    p.add_argument('--work', type=Path, required=True, help='a new folder outside the repository')
    p.add_argument('--check', action='store_true', help='compare with the table in the repository, write nothing there')
    a = p.parse_args()
    work = a.work.resolve()
    if work.is_relative_to(ROOT):
        sys.exit('texnames: the work folder gets game data, so it must be outside the repository')
    new, gone, renamed = unknown_drawers()
    if new or gone or renamed:
        sys.exit(f'texnames: files that draw on the screen and are in no list: {new}, files in a list that draw nothing: {gone}, '
                 f'names of DRAWERS that the source does not have: {renamed}')
    work.mkdir(parents=True)
    game = Game(a.rom.resolve(), work)
    readings = list(game.readings)
    for id, _, (fmt, siz, w, h, stride) in ALIAS:
        readings.append(Reading(id, 0, fmt, siz, w, h, stride, True, 'seen'))
    old = old_names(game, readings, work, a.hasher.resolve())
    missing = old.count(None)
    if missing > len(old) // 100:
        sys.exit(f'texnames: the hasher gave no name for {missing} of {len(old)} readings')
    game.left_out['reading that ends behind its texture'] = missing
    alias = {(id, tile): old[len(game.readings) + n] for n, (id, tile, _) in enumerate(ALIAS)}
    def rt64(of, alone):
        return rt64_names([(r.fmt, r.siz, r.stride, r.w, r.h, r.own, game.tmem(r, alone)) for r in of], work, a.rt64name.resolve())

    # A row for each old name and texture. Several RT64 names can belong to it, for example with another format.
    seen, rows = set(), collections.OrderedDict()
    for r, name, before in zip(game.readings, rt64(game.readings, False), old):
        if name in seen or not before:
            continue
        seen.add(name)
        origin = 'table' if r.origin == 'dl-table' else r.origin
        kind = '3d'
        if origin in ('letter', 'code', 'table'):
            kind = '2d' if origin == 'letter' or r.id in game.screen else 'flat' if r.id in FLAT else '3d'
        rows.setdefault((before, r.id, kind), (origin, [], []))[1].append(name)
        other = alias.get((r.id, (r.fmt, r.siz, r.w, r.h)))
        if other:
            rows[other, r.id, kind] = ('seen', [name], [])
    levels = [(piece, before) for r, before in zip(game.readings, old) if before and r.origin in ('list', 'dl-table') and not r.off
              for piece in smaller_sizes(game, r)]
    owners = collections.defaultdict(set)
    for (piece, before), name in zip(levels, rt64([piece for piece, _ in levels], True)):
        owners[name].add(before)
    by_old = {}
    for key in rows:
        by_old.setdefault(key[0], key)
    for name, of in owners.items():
        if len(of) > 1:
            game.left_out['smaller size that several textures share'] += 1  # The name does not say which picture.
        elif name not in seen:
            rows[by_old[min(of)]][2].append(name)
    text = """# The names that texture packs use for the textures of the US game. port/tools/texnames/texnames.py makes this file and explains it.
# Only checksums and names: no ROM bytes, no pictures. Each row: old name (palette, texels), texture, kind, origin, RT64 names + RT64 names of the smaller sizes.
"""
    for key, (origin, names, small) in sorted(rows.items()):
        text += ' '.join([*key, origin, *sorted(names), *(['+', *sorted(small)] if small else [])]) + '\n'
    origins = collections.Counter(origin for origin, _, _ in rows.values())
    print(f'{len(rows)} rows, {len(seen)} RT64 names, {sum(len(small) for _, _, small in rows.values())} names of smaller sizes, {len(text)} bytes')
    print('origin:', ', '.join(f'{n} {k}' for k, n in origins.most_common()))
    print('left out:', ', '.join(f'{n} x {k}' for k, n in game.left_out.items()))
    if a.check:
        if TABLE.read_text() != text:
            sys.exit(f'texnames: {TABLE} is not what this script makes')
        print('the table in the repository is the same')
    else:
        TABLE.parent.mkdir(exist_ok=True)
        TABLE.write_text(text)
    for name in ('dump', 'textures.bin', 'tmem.bin'):
        shutil.rmtree(work / name) if (work / name).is_dir() else (work / name).unlink()


if __name__ == '__main__':
    main()
