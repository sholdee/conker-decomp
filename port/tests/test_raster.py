"""Compare both RDP surfaces after each captured triangle, before the UI overdraws them."""
import os
import array
import pathlib
import struct
import subprocess
import sys
import tempfile

def main():
    probe, directory, *cases = sys.argv[1:]
    from test_raster_perspective import check_perspective
    check_perspective(probe)
    root = pathlib.Path(directory)
    pixels = 292 * 216

    def host_order(data, code):
        words = array.array(code)
        words.frombytes(data)
        if sys.byteorder == "little":
            words.byteswap()
        return words.tobytes()

    # Seed 3 is the initial state. Keep the returned stream position between
    # consecutive tasks, just as the serial release RDP capture does.
    seed=3
    for task in cases:
        def stage(index, kind):
            return host_order((root / f"{task}-tri{index}-{kind}").read_bytes(), "H")

        stream = (root / f"{task}.rdp").read_bytes()
        level = task == "L6"
        default = 18 if level else len(list(root.glob(f"{task}-tri*-color")))-1
        count = int(os.environ.get("CONKER_RASTER_LIMIT",default))
        ram = (root / f"{task}-input").read_bytes()
        state = [0]*10
        tiles = [[0]*4 for _ in range(8)]
        tmem, palette = bytearray(4096), bytearray(512)
        if (root/f"{task}-seed").exists():
            seed = int((root/f"{task}-seed").read_text())
            tmem[:] = (root/f"{task}-tmem").read_bytes()
            for i in range(256):
                palette[2*i:2*i+2] = tmem[2048+8*i:2050+8*i]
        hidden = (root/f"{task}-tri0-color-hidden").exists()
        chunks = [struct.pack("=II",seed,int(hidden)), stage(0, "color"), stage(0, "z")]
        if hidden:
            chunks += [(root/f"{task}-tri0-{kind}-hidden").read_bytes() for kind in ("color","z")]
        surfaces = []
        reset_shadow = False
        active = None
        shadow_address = None
        at = draws = 0
        while draws < count:
            a, b = struct.unpack_from(">II", stream, at)
            op, tile = a >> 24, (b >> 24) & 7
            if op == 0xff: active=b & 0x7fffff
            if op == 0xf6 and active == shadow_address: reset_shadow=True
            if op == 0xff and ((a >> 19) & 3) == 1:
                shadow_address = b & 0x7fffff
            if op == 0xef:
                state[0:2] = [a,b]
            elif op == 0xfc:
                state[2:4] = [a,b]
            elif op == 0xfa:
                state[4:6] = [a,b]
            elif op == 0xfb:
                state[6] = b
            elif op == 0xec:
                state[9] = b & 511
            elif op == 0xf8:
                state[8] = b
            elif op == 0xf9:
                state[7] = b
            elif op == 0xfd:
                image, size = b & 0x7fffff, (a >> 19) & 3
            elif op == 0xf5:
                tiles[tile][:2] = [a,b]
            elif op == 0xf2:
                tiles[tile][2:] = [a,b]
            elif op == 0xf3:
                dxt = b & 4095
                num = ((((b >> 12) & 4095) + 1) << size) // 2
                base = (tiles[tile][0] & 511) * 8
                assert base+num <= len(tmem)
                if size == 3:
                    for i in range(0,num,4):
                        half = base+i//2
                        tmem[half:half+2] = ram[image+i:image+i+2]
                        tmem[half+2048:half+2050] = ram[image+i+2:image+i+4]
                elif image == shadow_address:
                    # The display-list layer owns the in-place soften rectangle.
                    # Sample its independent output before the receiver packet.
                    surface = (root/f"{task}-pre{draws+1}-shadow").read_bytes()
                    for i in range(num):
                        tmem[base+(i ^ ((((i//8)*dxt>>11) & 1)*4))] = surface[i]
                else:
                    assert not dxt
                    tmem[base:base+num] = ram[image:image+num]
            elif op == 0xf0:
                num = (((b >> 14) & 1023) + 1) * 2
                palette[:num] = ram[image:image+num]
            elif op in (0xe4,0xe5):
                at += 8
            elif 0xc8 <= op <= 0xcf:
                mask = op in (0xcc,0xce)
                length = 8*(4+8*bool(op&4)+8*bool(op&2)+2*bool(op&1))
                reset = mask and (reset_shadow or not surfaces or surfaces[-1] != ["shadow"])
                if mask: reset_shadow=False
                rect = root/f"{task}-rect{draws+1}"
                rect_seed = pathlib.Path(f"{rect}-seed")
                control = state + [length//4,int(reset) | (2 if rect_seed.exists() else 0) | (4 if hidden and rect_seed.exists() else 0)] + [word for desc in tiles for word in desc]
                chunks += [array.array("I",control).tobytes(), bytes(tmem), bytes(palette),
                           host_order(stream[at:at+length], "I")]
                if reset: chunks.append((root/f"{task}-pre{draws+1}-shadow").read_bytes())
                if rect_seed.exists():
                    # Rectangles execute outside the triangle module. Feed its
                    # actual incoming surfaces and RNG after intervening rectangles.
                    chunks += [host_order(pathlib.Path(f"{rect}-{kind}").read_bytes(),"H") for kind in ("color","z")]
                    chunks.append(struct.pack("=I",int(rect_seed.read_text())))
                    if hidden:
                        chunks += [pathlib.Path(f"{rect}-{kind}-hidden").read_bytes() for kind in ("color","z")]
                surfaces.append(["shadow"] if mask else ["color","z"])
                at += length-8
                draws += 1
            at += 8
        seed_path = root/f"{task}-seeds"
        original_seeds = list(map(int,seed_path.read_text().split())) if seed_path.exists() else []
        with tempfile.TemporaryFile() as out:
            subprocess.run([probe], input=b"".join(chunks), check=True, stdout=out)
            out.seek(0)
            for i,kinds in enumerate(surfaces,1):
                for kind in kinds:
                    stride = 64 if kind == "shadow" else 292
                    size = 4096 if kind == "shadow" else pixels*2
                    code = "B" if kind == "shadow" else "H"
                    expected = (root/f"{task}-tri{i}-shadow").read_bytes() if kind=="shadow" else stage(i,kind)
                    actual = out.read(size)
                    assert len(actual)==size
                    if actual == expected: continue
                    actual = memoryview(actual).cast(code)
                    expected = memoryview(expected).cast(code)
                    bad = [k for k in range(len(expected)) if actual[k] != expected[k]]
                    k = bad[0]
                    raise AssertionError(f"{task} triangle {i} {kind}: {len(bad)} pixels; "
                                         f"first ({k%stride},{k//stride}) native {actual[k]:04x}, reference {expected[k]:04x}")
                seed,=struct.unpack("=I",out.read(4))
                if original_seeds:
                    assert seed==original_seeds[i-1], f"{task} triangle {i} RNG: {seed:08x} != {original_seeds[i-1]:08x}"
            assert not out.read(1)
        print(f"{task} matched the captured surfaces after {count} triangles")


if __name__ == "__main__":
    main()
