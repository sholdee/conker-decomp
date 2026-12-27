"""Capture independent RDP surfaces with the original task inputs and qualified video plugin.

Run inside the port/oracle fidelity image. Generate TASK.rdp with test_geometry.ts first.
A sequence is replayed on one plugin instance to retain the stochastic dither state.
"""
import argparse
import array
import ctypes as c
import gzip
import hashlib
from pathlib import Path
import struct
import sys


def host_words(data):
    words = array.array("I")
    words.frombytes(data)
    if sys.byteorder == "little":
        words.byteswap()
    return words.tobytes()


class GraphicsInfo(c.Structure):
    _fields_ = [(field, c.c_void_p) for field in (
        "header ram dmem imem mi start end current status clock buffer_busy pipe_busy tmem "
        "vi_status vi_origin vi_width vi_intr vi_current vi_burst vi_vsync vi_hsync vi_leap "
        "vi_hstart vi_vstart vi_vburst vi_xscale vi_yscale irq"
    ).split()] + [("version",c.c_uint32), ("sp_status",c.c_void_p), ("ram_size",c.c_void_p)]


class ReferenceRDP:
    def __init__(self):
        self.core = c.CDLL("/opt/m64p/libmupen64plus.so.2", c.RTLD_GLOBAL)
        self.video = c.CDLL("/opt/m64p/mupen64plus-video-angrylion-plus.so")
        self.log = c.CFUNCTYPE(None,c.c_void_p,c.c_int,c.c_char_p)(lambda *_: None)
        assert self.core.CoreStartup(0x020001, b"/tmp", b"/opt/m64p", None, self.log, None, None) == 0
        section = c.c_void_p()
        assert self.core.ConfigOpenSection(b"Video-AngrylionPlus", c.byref(section)) == 0
        # Same public plugin options as port/oracle/orarun.py's --low-level path.
        for key,kind,value in [(b"Parallel",3,0), (b"NumWorkers",1,1), (b"BusyLoop",3,0),
                               (b"ViMode",1,1), (b"ViInterpolation",1,0), (b"ViVsync",3,0),
                               (b"DpCompat",1,2)]:
            assert self.core.ConfigSetParameter(section,key,kind,c.byref(c.c_int(value))) == 0
        assert self.video.PluginStartup(c.c_void_p(self.core._handle),None,self.log) == 0
        self.memory = (c.c_ubyte * (8<<20))()
        self.dmem, self.imem = (c.c_ubyte*4096)(), (c.c_ubyte*4096)()
        self.header, self.regs = (c.c_ubyte*64)(), (c.c_uint32*32)()
        self.irq = c.CFUNCTYPE(None)(lambda: None)
        info = GraphicsInfo()
        for name,storage in [("header",self.header),("ram",self.memory),("imem",self.imem),("dmem",self.dmem)]:
            setattr(info,name,c.addressof(storage))
        for i,(name,_) in enumerate(info._fields_[4:27]):
            setattr(info,name,c.addressof(self.regs)+4*i)
        info.irq = c.cast(self.irq,c.c_void_p)
        info.version = 2
        info.sp_status,info.ram_size = c.addressof(self.regs)+116,c.addressof(self.regs)+120
        self.regs[30] = len(self.memory)
        self.video.InitiateGFX.argtypes = [GraphicsInfo]
        assert self.video.InitiateGFX(info) == 1 and self.video.RomOpen() == 1

    def execute(self, commands):
        if not commands:
            return
        commands += bytes.fromhex("e900000000000000")
        address = 0x680000
        data = host_words(commands)
        assert address+len(data) <= len(self.memory)
        c.memmove(c.addressof(self.memory)+address,data,len(data))
        self.regs[1] = self.regs[3] = address
        self.regs[2] = address+len(data)
        self.video.ProcessRDPList()

    def read(self,address,size):
        return host_words(c.string_at(c.addressof(self.memory)+address,size))

    def close(self):
        self.video.RomClosed()
        self.video.PluginShutdown()
        self.core.CoreShutdown()


def capture(rdp,source,out,case,limit):
    stream = (out/f"{case}.rdp").read_bytes()
    if case == "L6":
        memory = (source/"pre-sp.ram.bin").read_bytes()
        final = None
    else:
        memory = gzip.decompress((source/f"{case}-start.ram.gz").read_bytes())
        final = gzip.decompress((source/f"{case}-end.ram.gz").read_bytes())
    hidden = None
    hidden_file = source/f"{case}-start.hidden.gz"
    if hidden_file.exists():
        plugin = Path("/opt/m64p/mupen64plus-video-angrylion-plus.so")
        assert hashlib.sha256(plugin.read_bytes()).hexdigest()=="ce6c19eda7e1475fb4404a9e32c2a6b0b585e820defb51381384e65634033fc4"
        state = c.addressof(c.c_ubyte.in_dll(rdp.video,"state"))
        # The two symbol offsets and array extent come from nm -S on this instrument.
        hidden = state + 0xbf6780 - 0x72500
        data = gzip.decompress(hidden_file.read_bytes())
        assert len(data)==(1<<22)+8
        c.memmove(hidden,data,1<<22)
        c.memmove(state+0xbf6760-0x72500,data[-8:],8)
    noise = None
    seed_log = []
    tm = source/f"{case}-start.tmem"
    if tm.exists():
        # The qualified material observer records these two fields of the
        # pinned, external instrument. This code is confined to the test process.
        state = c.addressof(c.c_ubyte.in_dll(rdp.video,"state"))
        seeds = {(int(n),int(post)):int(value,16) for n,post,value in
                 (line.split() for line in (source/"seeds.tsv").read_text().splitlines())}
        initial = seeds[int(case[1:]),0]
        noise = c.c_uint32.from_address(state+99508)
        noise.value = initial
        tmem=tm.read_bytes()
        assert len(tmem)==4096
        c.memmove(state+101244,tmem,len(tmem))
        (out/f"{case}-seed").write_text(str(initial))
        (out/f"{case}-tmem").write_bytes(host_words(tmem))
    (out/f"{case}-input").write_bytes(memory)
    data = host_words(memory)
    assert len(data) == len(rdp.memory)
    c.memmove(c.addressof(rdp.memory),data,len(data))
    at = pending = triangles = 0
    targets = {}
    active = None
    prior = None

    def save(suffix):
        for kind,(base,size) in targets.items():
            (out/f"{case}-{suffix}-{kind}").write_bytes(rdp.read(base,size))
            if hidden is not None and kind in ("color","z") and (suffix=="tri0" or suffix.startswith("rect")):
                (out/f"{case}-{suffix}-{kind}-hidden").write_bytes(c.string_at(hidden+base//2,size//2))

    rect = False
    while at < len(stream):
        a,b = struct.unpack_from(">II",stream,at)
        op = a >> 24
        if op == 0xfe:
            targets["z"] = (b & 0x7fffff,292*216*2)
        if op == 0xff:
            active = b & 0x7fffff
            if (a & 4095)+1 == 292 and active != targets.get("z",(None,))[0]:
                targets["color"] = (active,292*216*2)
            elif (a & 4095)+1 == 64 and (a>>19)&3 == 1:
                targets["shadow"] = (active,4096)
        if 0xc8 <= op <= 0xcf:
            if rect or not triangles or active != prior:
                rdp.execute(stream[pending:at])
                pending = at
                if rect and triangles:
                    save(f"rect{triangles+1}")
                    if noise is not None:
                        (out/f"{case}-rect{triangles+1}-seed").write_text(str(noise.value))
                rect = False
                if not triangles:
                    save("tri0")
                if "shadow" in targets:
                    base,size=targets["shadow"]
                    (out/f"{case}-pre{triangles+1}-shadow").write_bytes(rdp.read(base,size))
            size = 8*(4 + 8*bool(op&4) + 8*bool(op&2) + 2*bool(op&1))
            at += size
            triangles += 1
            rdp.execute(stream[pending:at])
            pending = at
            prior = active
            if noise is not None:
                seed_log.append(str(noise.value))
            save(f"tri{triangles}")
            if limit and triangles >= limit:
                break
        else:
            if op in (0xe4,0xe5,0xf6) and active == targets.get("color",(None,))[0]:
                rect = True
            at += 16 if op in (0xe4,0xe5) else 8
    rdp.execute(stream[pending:])
    if final is not None:
        for kind,(base,size) in targets.items():
            actual = rdp.read(base,size)
            expected = final[base:base+size]
            assert actual == expected, f"{case} final {kind} differs in {sum(x!=y for x,y in zip(actual,expected))} bytes"
    if hidden is not None:
        expected_hidden = gzip.decompress((source/f"{case}-end.hidden.gz").read_bytes())
        for kind,(base,size) in targets.items():
            assert c.string_at(hidden+base//2,size//2) == expected_hidden[base//2:(base+size)//2], f"{case} final hidden {kind} differs"
    if seed_log:
        (out/f"{case}-seeds").write_text("\n".join(seed_log))
    print(f"{case} captured {triangles} original triangle stages")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("snapshots",type=Path)
    parser.add_argument("output",type=Path)
    parser.add_argument("cases",nargs="+")
    parser.add_argument("--limit",type=int)
    args = parser.parse_args()
    rdp = ReferenceRDP()
    try:
        for case in args.cases:
            capture(rdp,args.snapshots,args.output,case,args.limit)
    finally:
        rdp.close()


if __name__ == "__main__":
    main()
