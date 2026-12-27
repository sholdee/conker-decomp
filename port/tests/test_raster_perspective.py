"""Check clamped texture coordinates at positive, zero and negative W.

Run with the native raster_probe executable, or with --reference inside the
fidelity image to measure the same packets on the original RDP instrument.
"""
import argparse
import array
import ctypes
import struct
import subprocess


def perspective_cases():
    # Four distinctly colored corners make the direction of saturation visible
    # on each axis. Include the observed g1149 overlap with W = -22479.
    axes = [(0,0), (16,0), (0,16), (16,16), (-16,-16), (-16,16), (16,-16), (-2726,-949)]
    for w in (16384, 0, -1, -22479, -32768):
        for s,t in axes:
            yield s,t,w


def triangle(x,s,t,w):
    packet = [0]*44
    packet[:8] = [0xcf800008,0x00080000,0,0,x<<16,0,(x+2)<<16,0]
    packet[8:10] = [0x00ff00ff,0x00ff00ff]
    packet[24:26] = [(s&65535)<<16 | (t&65535), (w&65535)<<16]
    return packet


def check_perspective(probe=None):
    tile = [0xf5100200,0x00080200,0xf2000000,0x00004004]
    tmem = bytearray(4096)
    colors = [0xf801,0x07c1,0x003f,0xffff]
    for at,color in zip((0,2,12,14),colors):
        struct.pack_into(">H",tmem,at,color)
    # The native test probe uses the same 292-pixel stride as the real tasks.
    if probe:
        chunks = [struct.pack("=II",3,0), bytes(292*216*2), struct.pack("=H",0xfffc)*(292*216)]
        state = [0xef082c3f,0x00552078,0xfc121824,0xff33ffff,0,0,0,0,0,0,44,0]
    else:
        from capture_raster_stages import ReferenceRDP, host_words
        ref = ReferenceRDP()
        worker = ctypes.addressof(ctypes.c_ubyte.in_dll(ref.video,"state"))
        ctypes.memmove(worker+101244,host_words(tmem),len(tmem))
        setup = [0xff100123,0x500000,0xed008000,0x488360,0xef302c0f,4,
                 0xf7000000,0xfffcfffc,0xf6484360,0x8000,0xfe000000,0x500000,
                 0xff100123,0x520000,0xef082c3f,0x00552078,0xfc121824,0xff33ffff,*tile]
        ref.execute(struct.pack(f">{len(setup)}I",*setup))
    expected = []
    for i,(s,t,w) in enumerate(perspective_cases()):
        x = 2+i*3
        packet = triangle(x,s,t,w)
        corner = 3 if w<=0 else int(s>0)+2*int(t>0)
        expected.append(colors[corner])
        if probe:
            chunks += [array.array("I",state+tile+[0]*28).tobytes(), tmem, bytes(512), array.array("I",packet).tobytes()]
        else:
            ref.execute(struct.pack(">44I",*packet))
            actual,=struct.unpack_from(">H",ref.read(0x520000+(x&~1)*2,4),2*(x&1))
            assert actual==colors[corner], (s,t,w,hex(actual),hex(colors[corner]))
    if probe:
        output = subprocess.run([probe],input=b"".join(chunks),stdout=subprocess.PIPE,check=True).stdout
        stage_bytes=292*216*4+4
        assert len(output)==len(expected)*stage_bytes
        for i,color in enumerate(expected):
            actual,=struct.unpack_from("=H",output,i*stage_bytes+2*(2+3*i))
            assert actual==color, (i,hex(actual),hex(color))
    else:
        ref.close()


if __name__ == "__main__":
    parser=argparse.ArgumentParser(description=__doc__)
    group=parser.add_mutually_exclusive_group(required=True)
    group.add_argument("--reference",action="store_true")
    group.add_argument("--probe")
    args=parser.parse_args()
    check_perspective(args.probe)
    print("All 40 signed S/T/W combinations match")
