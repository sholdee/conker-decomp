"""The reference scan of the ROM table tool (ADR 0025): the bytes of a program that code can read before
the loader has written the runs back.

romtables.py sets runs of a release program to zero, and the loader of port/src/data/romtables.c writes them back at
start-up. Code that runs before the loader returns would read zero bytes. This scan finds that code and the bytes that
it names, in the program as linked:

- The roots. The entry point. ELF: DT_INIT, DT_PREINIT_ARRAY and DT_INIT_ARRAY, read from the dynamic tags (ld
  -init can name any function), and also the sections .init, .preinit_array and .init_array; and every function that
  the program exports in .dynsym (a shared library's constructor can call it before main: libconker-gpu.so imports
  the game's sinf and cosf). PE: the TLS callbacks of the TLS directory and of __xl, the exports, the tables __xi,
  __xc and __xd of the C runtime (their ends from the map and from the .refptr slots that the C runtime reads), and
  the C++ constructors of __CTOR_LIST__, which the mingw __main runs (main calls it first), and the C++ destructors
  of __DTOR_LIST__ (from __do_global_dtors.p), which __do_global_dtors runs. And the program's main
  (port/src/data/romtables_main.c), which calls the loader first and the main of main.c (port_romTablesMain) last: the scan
  follows main, but not its call of port_romTablesMain.
- The closure. Every function that a root reaches through direct calls and jumps, calls through a pointer slot whose
  value the program holds (an ELF .got entry without a dynamic relocation, a mingw .refptr slot), and the addresses of
  code that it takes (a handler that it registers, a callback that it passes). The code before a label that is not a
  function (ELF STT_FUNC, PE COFF type 0x20) runs on into it, unless its last instruction ends the flow (xchg
  %ax,%ax and nop are padding). Code of the closure that runs on into the next function (its last instruction is
  not a jump, a return or a call) stops the tool. A call
  through an import slot (the IAT, a .got entry with a dynamic relocation) leaves the program. Any other indirect call
  is unresolved, and so is each call of a dispatcher (a function whose first instruction jumps to the address in a
  register, like the control flow guard's __guard_dispatch_icall_dummy), counted at the caller: the tool stops,
  unless the function is on the reviewed list REVIEWED of its format with exactly that number of such calls. On PE,
  the tool also stops when code can change where four reviewed calls go (Scan.callers_of_reviewed). A closure function
  that has only padding, or whose last instruction is a call of a function that is not on NO_RETURN, before the next
  function, stops the tool too. On ELF, it
  stops on an R_X86_64_IRELATIVE relocation, whose resolver ld.so runs before the program.
- The protected bytes. Each address that a function of the closure names: by a RIP-relative or absolute operand, or
  through a pointer slot. A load protects the bytes that it reads (the width of its register). An address that the
  code takes (lea, an immediate) protects the symbols that hold it, or, where no symbol holds it, 64 bytes (the
  largest single read of an x86-64 instruction) and, for a string, the string up to its zero byte. Each 8 bytes that
  the code can follow, at every offset (a pointer need not be aligned), protect their target in the same way, or make
  a root of a code address: those of a pointer slot, of a pointer that the code loads into a 64-bit register, and of
  each extent that the code names (a table of pointers, also from its second element, and also without a symbol). A
  PE symbol ends at the next symbol or at the end of its input section in the map, whichever is first: the string
  literals after a .refptr slot are not part of the slot. The READ bytes from a PE address without a symbol end with
  its input section too: they do not reach into the data of the next object. ELF: the objects that the program
  exports in .dynsym are protected too (a library can read them before main).

The tool leaves the protected bytes of every run and string (rule L1). They include the bytes that the loader itself
reads. Code outside the game that reads a run only after the loader returns is no reason to leave it. The tool has no
rule by object file: a GNU ld map gives a merged constant or string section to its first object, so the object of a
byte is not known.

As a check of the scan itself (the canary), the closure must name an address inside each table of the inflate
(romtables.SIZES_INFLATE, which the loader reads), and inside port_dataStubCount when the program has it (Windows
reads it before the loader, through its .refptr slot): the tool keeps them by name (KEEP), and the scan must see
them on its own. A read that only overlaps a table does not count.

The disassembly is GNU objdump's (binutils), which reads ELF and PE. The tool stops if objdump is missing or fails.
"""
import bisect
from pathlib import Path
import re
import shutil
import struct
import subprocess
import tempfile

# Indirect calls in code that runs before the loader, which the scan cannot resolve, reviewed one by one: {format:
# {function: count}}. A function of the closure with another count stops the tool. See README.md and ADR 0025 for each
# one. A count does not show who the callees are: where a reviewed call reaches a list that other code can fill, the
# scan stops on that code too (Scan.callers_of_reviewed), or makes the list's functions roots (Image.pe).
REVIEWED = {"ELF": {
    # ELF, the C runtime and the linker: each calls out of the program, into the C library or the dynamic loader.
    "_init": 1,  # crti.o: calls __gmon_start__ through its .got entry when a profiler defines it
    "register_tm_clones": 1,  # crtbegin.o (frame_dummy): calls _ITM_registerTMCloneTable when the C library has it
    "<.plt>": 1,  # the first PLT entry: jumps to the dynamic loader's resolver through .got.plt + 16
}, "PE": {
    # PE, the mingw C runtime: each calls a function of a list that the runtime keeps, or a Windows function. A call
    # through __guard_dispatch_icall_fptr (the control flow guard) counts at its caller (Code.jumpers).
    "__guard_dispatch_icall_dummy": 1,  # the dispatcher: jumps to rax, which each caller below counts
    "__main": 1,  # the constructors of __CTOR_LIST__, through the dispatcher: roots (Image.pe)
    "__dyn_tls_init": 1,  # the functions of __xd_a to __xd_z, through the dispatcher: roots (Image.pe)
    # the destructors of __DTOR_LIST__ (from __do_global_dtors.p), through the dispatcher, at exit (__main registers it
    # with atexit). They are roots (Image.pe), so the scan reads each one whether or not exit runs them.
    "__do_global_dtors": 1,
    # TlsGetValue and GetLastError of kernel32 (loaded into rbx and r14 from the IAT, two calls each), the jump of its
    # switch on the reason (a table of 4 offsets into its own code), and twice the destructor of a key, through the
    # dispatcher, when a thread ends. Only ___w64_mingwthr_add_key_dtor adds a key, and the tool stops if any code
    # names it: so the list of keys is empty.
    "__mingw_TLScallback": 7,
    # Sleep (kernel32, in r14 from the IAT), while another thread starts the C runtime; and __dyn_tls_init_callback
    # (its .refptr slot), through the dispatcher: __dyn_tls_init, a TLS callback of __xl and a root
    "__tmainCRTStartup": 2,
    # the switch on the exception code (a table of offsets into its own code); the handler that signal() returned, a
    # call through the dispatcher: only this function calls signal, so the program sets no handler (the tool stops if
    # other code calls signal or names __imp_signal); and __mingw_oldexcpt_handler, the previous unhandled exception
    # filter, a jump through the dispatcher in rdx: only __tmainCRTStartup writes it (through its .refptr slot), with
    # the filter that SetUnhandledExceptionFilter returns; the tool stops if other code names either
    "_gnu_exception_handler": 3,
    # VirtualProtect (kernel32, in r14 from the IAT), and the switch on the size of a pseudo-relocation (a table of
    # offsets into its own code; the list of pseudo-relocations is empty, romtables.py stops otherwise)
    "_pei386_runtime_relocator": 2,
    # PE, the loader and its stop: a Windows or C library function that the compiler keeps in a register.
    "port_loadRomTables": 2,  # VirtualProtect (kernel32, in r13 from the IAT), before and after a read-only run
    "port_romTablesFail": 3,  # __acrt_iob_func (stderr, in rdi from the IAT) twice; MessageBoxA from GetProcAddress
    "say": 3,  # __acrt_iob_func (stderr, in rdi from the IAT), once for each of the three writes
}}
END = {"ret", "retq", "jmp", "jmpq", "ud2", "hlt", "iretq"}  # the instructions after which the flow does not go on
# The functions that do not return, which code before the loader calls last before the next function (the C library,
# the mingw C runtime, the loader's stop). A call of any other function as the last instruction stops the tool
# (Scan.flow_into_functions). A name is compared without "@plt" and "__imp_".
NO_RETURN = {"exit", "_exit", "abort", "__report_error", "port_romTablesFail"}
READ = 64  # the largest read of one x86-64 instruction (a 512-bit vector)
OBJDUMP = "objdump"


class Stop(Exception):
    """The tool stops (romtables.Stop is this class): it writes no program."""


BRANCH = re.compile(r"(?:call|jmp)[lqw]?|j[a-z]{1,4}|loop\w*|xbegin")
PREFIX = re.compile(r"^(?:(?:notrack|bnd|rex(?:\.\w+)?|ds|cs|lock|rep\w*|data16|addr32)\s+)+")
HEX = re.compile(r"(?<![\w.])\$?0x([0-9a-f]+)")
LINE = re.compile(r"^\s*([0-9a-f]+):\t(.*)$")
LABEL = re.compile(r"^([0-9a-f]+) <(.+)>:$")
JUMPER = re.compile(r"jmpq?\s+\*%r\w+")  # the first instruction of a dispatcher: a jump to the address in a register


def width(ops):
    """The most bytes that one instruction with these operands reads or writes at its memory operand."""
    for reg, n in (("%zmm", 64), ("%ymm", 32), ("%xmm", 16)):
        if reg in ops:
            return n
    return 8


class Code:
    """The functions of the program's executable sections, from its symbols, each with the direct branch targets,
    the slots that it calls through, the addresses that it names and the count of its unresolved indirect calls."""

    def __init__(self, image, objdump=None):
        self.image = image
        starts = {}
        for r in image.code:
            starts.setdefault(r[0], f"<{r[3]}>")  # a section start is a function start too (the ELF .plt)
        for a, size, name in image.symbols:
            if image.in_code(a) and not name.startswith("$"):
                starts[a] = name
        self.starts = sorted(starts)
        self.names = starts
        self.edges, self.slots, self.refs, self.unresolved, self.labels, self.last = {}, {}, {}, {}, set(), {}
        self.direct, self.jumpers, self.first, self.last_call = {}, set(), {}, {}
        self.named = {}  # {function: the addresses that it names}, also those outside the loaded sections (.bss)
        self.disassemble(objdump or OBJDUMP)

    def func_of(self, a):
        i = bisect.bisect_right(self.starts, a) - 1
        return self.starts[i] if i >= 0 else None

    def disassemble(self, objdump):
        """One pass over objdump's output. A function starts at a symbol of the program (romtables.Program: the ELF
        symbol table, or the lld map of a PE program) or at a label of objdump (a PE program's COFF symbols name the
        import thunks, which its map does not list)."""
        if shutil.which(objdump) is None:
            raise Stop(f"the reference scan needs GNU objdump ({objdump}), which is not on PATH")
        with tempfile.TemporaryFile("w+") as errors, subprocess.Popen(
                [objdump, "-d", "-w", "--no-show-raw-insn", str(self.image.path)], stdout=subprocess.PIPE,
                stderr=errors, text=True, errors="replace") as p:
            lines = self.read(p.stdout)
            errors.seek(0)
            err = errors.read()
        if p.returncode != 0 or not lines:
            raise Stop(f"objdump did not disassemble {self.image.path} ({err.strip()[:200] or 'no instructions'})")
        self.starts = sorted(set(self.starts) | {a for a in self.labels if self.image.in_code(a)})
        self.fall_through()

    def read(self, out):
        """Reads the lines of objdump. Returns the count of instructions."""
        lines = 0
        cur, nxt, label = None, -1, -1
        for line in out:
            m = LINE.match(line)
            if not m:
                m = LABEL.match(line)
                if m:
                    label = int(m[1], 16)
                    self.names.setdefault(label, m[2])
                    self.labels.add(label)
                continue
            a = int(m[1], 16)
            if a >= nxt or a < (cur or 0):
                i = bisect.bisect_right(self.starts, a) - 1
                cur = self.starts[i] if i >= 0 else None
                nxt = self.starts[i + 1] if i + 1 < len(self.starts) else 1 << 64
            here = label if label <= a and (cur is None or label > cur) else cur
            if here is None:
                continue
            lines += 1
            text = PREFIX.sub("", m[2].split("\t")[-1]).strip()
            mnemonic = text.partition(" ")[0]
            if not (mnemonic.startswith("nop") or mnemonic == "int3" or text.split() == ["xchg", "%ax,%ax"]):  # padding
                self.last[here] = mnemonic
                if mnemonic.startswith("call"):  # the name of its target, from objdump's <name>
                    t = re.search(r"<([^>]+)>\s*$", text)
                    self.last_call[here] = t[1] if t else None
                if here not in self.first:
                    self.first[here] = True
                    if JUMPER.fullmatch(text):
                        self.jumpers.add(here)
            self.instruction(here, m[2])
        return lines

    def fall_through(self):
        """A label that is not the start of a function (Image.functions: ELF STT_FUNC, PE COFF function type) splits
        the code before it: the .l_start of the mingw mainCRTStartup, a local label of hand-written code, a global
        label without a type. The code before the label runs on into it unless its last instruction before any
        padding ends the flow: that is an edge too. Before a function there is no such edge: the code before a
        function that does not return (a call of exit) is not followed into the next function."""
        sections = {r[0] for r in self.image.code}
        for here, nxt in zip(self.starts, self.starts[1:]):
            if nxt not in sections and nxt not in self.image.functions and self.last.get(here, "ret") not in END:
                self.edges.setdefault(here, set()).add(nxt)

    def instruction(self, cur, text):
        text = PREFIX.sub("", text.split("\t")[-1] if "\t" in text else text).strip()
        mnemonic, _, ops = text.partition(" ")
        ops, _, comment = ops.partition("#")
        ops = ops.strip()
        at = re.match(r"\s*(?:0x)?([0-9a-f]+)", comment)
        commented = int(at[1], 16) if at else None
        if BRANCH.fullmatch(mnemonic):
            if ops.startswith("*"):
                if "(%rip)" in ops and commented is not None:
                    self.slots.setdefault(cur, []).append(commented)
                elif re.fullmatch(r"\*0x[0-9a-f]+", ops):
                    self.slots.setdefault(cur, []).append(int(ops[3:], 16))
                else:
                    self.unresolved[cur] = self.unresolved.get(cur, 0) + 1
                return
            t = re.match(r"(?:0x)?([0-9a-f]+)\b", ops)  # objdump writes 0x when no symbol names the target
            if t:
                self.edges.setdefault(cur, set()).add(int(t[1], 16))
                self.direct.setdefault(cur, []).append(int(t[1], 16))
                return
        # (address, bytes): a RIP-relative memory operand reads at most the width of its register; an address that
        # the code takes (lea, an immediate) or an absolute operand (which can have an index) gets 0: its extent.
        refs = [(int(h, 16), 0) for h in HEX.findall(re.sub(r"-?0x[0-9a-f]+\(%rip\)", "", ops))]
        if commented is not None and "(%rip)" in ops:
            n = 0 if mnemonic.startswith("lea") else width(ops)
            # A load of 8 bytes into a 64-bit register reads a pointer that the code can follow (-8).
            pointer = n == 8 and mnemonic.startswith("mov") and re.search(r",%r(?:[a-d]x|[sd]i|[sb]p|\d+)$", ops)
            refs.append((commented, -8 if pointer else n))
        if refs:
            self.named.setdefault(cur, set()).update(r for r, _ in refs)
        refs = [r for r in refs if self.image.loaded(r[0])]
        if refs:
            self.refs.setdefault(cur, []).extend(refs)


class Image:
    """The parts of an ELF or PE program that the scan needs, from romtables.Program and the headers."""

    def __init__(self, program, data, path):
        self.program, self.data, self.path = program, data, path
        self.symbols = program.symbols
        self.code = [(r.address, r.address + r.hi - r.lo, r.lo, r.section) for r in program.regions if r.prot == "x"]
        self.other = [(r.address, r.address + r.hi - r.lo, r.lo, r.section) for r in program.regions if r.prot != "x"]
        self.lo = min(r[0] for r in self.code + self.other)
        self.hi = max(r[1] for r in self.code + self.other)
        sized = sorted((a, a + s, n) for a, s, n in program.symbols if s and not self.in_code(a))
        self.chunks = []  # PE: the input sections of the map, [(start, end)]
        if program.kind == "PE" and getattr(program, "mapfile", None) is not None:
            sized = self.pe_cap(sized, program)
        self.slots = {a for a, _, n in program.symbols if n.startswith(".refptr.")}  # the mingw pointer slots
        self.sym_starts = [s[0] for s in sized]
        self.sized = sized
        self.widest = max((e - a for a, e, _ in sized), default=0)
        self.roots, self.exported, self.imports, self.functions = {}, [], set(), set()
        self.coff_names = {}  # PE: {name: address} of the COFF symbol table (the import thunks, __imp_ slots)
        (self.elf if program.kind == "ELF" else self.pe)()

    def pe_cap(self, sized, program):
        """A PE map gives a symbol no size: romtables.pe_symbols gives it the bytes up to the next symbol. Here a symbol
        also ends with the input section that holds it (the map's object lines): the string literals of the next
        object, which have no symbol, are not part of a .refptr slot before them."""
        import tables
        pe, = struct.unpack_from("<I", self.data, 0x3C)
        base, = struct.unpack_from("<Q", self.data, pe + 24 + 24)
        self.chunks = chunks = sorted((base + a, base + a + s) for a, s, _, _ in
                                      tables.read_map(Path(program.mapfile))[0] if s)
        out = []
        for a, e, n in sized:
            k = bisect.bisect_right(chunks, (a, 1 << 64)) - 1
            if k >= 0 and a < chunks[k][1]:
                e = min(e, chunks[k][1])
            out.append((a, e, n))
        return out

    def in_code(self, a):
        return any(lo <= a < hi for lo, hi, _, _ in self.code)

    def region(self, a):
        for lo, hi, off, name in self.code + self.other:
            if lo <= a < hi:
                return lo, hi, off, name
        return None

    def loaded(self, a):
        return self.lo <= a < self.hi and self.region(a) is not None

    def is_slot(self, a):
        """A pointer slot: an entry of the ELF .got or .got.plt, or a mingw .refptr slot."""
        r = self.region(a)
        return r is not None and r[3] in (".got", ".got.plt") or a in self.slots

    def is_symbol(self, a):
        """a is the start of a symbol of the program's data (ELF: with a size; PE: of its map)."""
        i = bisect.bisect_left(self.sym_starts, a)
        return i < len(self.sym_starts) and self.sym_starts[i] == a

    def u64(self, a):
        r = self.region(a)
        if r is None or a + 8 > r[1]:
            return None
        return struct.unpack_from("<Q", self.data, r[2] + a - r[0])[0]

    def extent(self, a):
        """(start, end, held) of the bytes that a named address a protects: the symbols that hold it (held), else READ
        bytes and a string up to its zero byte, but not past the end of the PE input section that holds a (the data
        of the next object); never past the end of a's section."""
        r = self.region(a)
        if self.is_slot(a):  # a pointer slot: its 8 bytes
            return a, min(a + 8, r[1]), True
        lo, hi = a, a + READ
        i = bisect.bisect_right(self.sym_starts, a)
        held = False
        while i > 0 and self.sym_starts[i - 1] > a - self.widest - 1:
            i -= 1
            s, e, _ = self.sized[i]
            if s <= a < e:
                lo, hi, held = min(lo, s), max(hi if held else e, e), True
        if not held:
            off = r[2] + a - r[0]
            end = self.data.find(b"\0", off, r[2] + r[1] - r[0])
            if end >= 0:
                hi = max(hi, r[0] + end - r[2] + 1)
            k = bisect.bisect_right(self.chunks, (a, 1 << 64)) - 1
            if k >= 0 and a < self.chunks[k][1]:
                hi = min(hi, self.chunks[k][1])
        return lo, min(hi, r[1]), held

    def elf(self):
        d = self.data
        self.roots[struct.unpack_from("<Q", d, 0x18)[0]] = "the entry point"
        shoff, = struct.unpack_from("<Q", d, 0x28)
        shentsize, shnum, shstrndx = struct.unpack_from("<HHH", d, 0x3A)
        raw = [struct.unpack_from("<IIQQQQIIQQ", d, shoff + i * shentsize) for i in range(shnum)]
        names = raw[shstrndx][4]

        def name(n):
            return d[names + n:d.index(b"\0", names + n)].decode()
        for n, typ, flags, addr, off, size, link, _, _, entsize in raw:
            sec = name(n)
            if typ in (2, 11):  # SHT_SYMTAB, SHT_DYNSYM: the functions (STT_FUNC, STT_GNU_IFUNC), for fall_through
                for at in range(off, off + size, entsize or 24):
                    _, info, _, shndx, value, _ = struct.unpack_from("<IBBHQQ", d, at)
                    if shndx and info & 0xF in (2, 10):
                        self.functions.add(value)
            if sec == ".init" and size:
                self.roots[addr] = "DT_INIT (.init)"
            if sec in (".init_array", ".preinit_array", ".ctors") and typ != 8:
                for at in range(off, off + size - 7, 8):
                    v, = struct.unpack_from("<Q", d, at)
                    if v not in (0, (1 << 64) - 1):
                        self.roots[v] = sec
            if typ in (4, 9) and flags & 2:  # the dynamic relocations: their targets are imports
                step = entsize or (24 if typ == 4 else 16)
                for at in range(off, off + size, step):
                    self.imports.add(struct.unpack_from("<Q", d, at)[0])
                    if struct.unpack_from("<Q", d, at + 8)[0] & 0xFFFFFFFF == 37:  # R_X86_64_IRELATIVE
                        raise Stop(f"the ELF program has an R_X86_64_IRELATIVE relocation ({sec}): the dynamic loader "
                                   "runs its resolver before the program, and the scan does not read it")
            if typ == 11:  # SHT_DYNSYM: what the program exports to the shared libraries
                strings = raw[link][4]
                for at in range(off, off + size, entsize or 24):
                    sn, info, _, shndx, value, symsize = struct.unpack_from("<IBBHQQ", d, at)
                    if not shndx or not value:
                        continue
                    what = d[strings + sn:d.index(b"\0", strings + sn)].decode()
                    if info & 0xF in (2, 10):  # STT_FUNC, STT_GNU_IFUNC
                        self.roots[value] = f"exported {what}"
                    elif info & 0xF in (1, 6) and symsize:  # STT_OBJECT, STT_TLS
                        self.exported.append((value, value + symsize, f"exported object {what}"))
        self.elf_dynamic(raw)

    def elf_dynamic(self, raw):
        """The initializers that ld.so runs, from the dynamic tags themselves (PT_DYNAMIC and SHT_DYNAMIC): DT_INIT
        can name any function (ld -init), and DT_INIT_ARRAY and DT_PREINIT_ARRAY any table. The section names above
        are only a second source."""
        d = self.data
        places = {(off, size) for _, typ, _, _, off, size, *_ in raw if typ == 6}
        phoff, = struct.unpack_from("<Q", d, 0x20)
        phentsize, phnum = struct.unpack_from("<HH", d, 0x36)
        for i in range(phnum):
            typ, _, off, _, _, filesz, _, _ = struct.unpack_from("<IIQQQQQQ", d, phoff + i * phentsize)
            if typ == 2:  # PT_DYNAMIC
                places.add((off, filesz))
        tags = {}
        for off, size in places:
            if off + size > len(d):
                raise Stop("the dynamic section of the ELF program is outside the file")
            for at in range(off, off + size - 15, 16):
                tag, value = struct.unpack_from("<qQ", d, at)
                if tag == 0:  # DT_NULL
                    break
                tags.setdefault(tag, set()).add(value)
        for value in tags.get(12, ()):  # DT_INIT
            self.roots[value] = "DT_INIT"
        for start, count, what in ((25, 27, "DT_INIT_ARRAY"), (32, 33, "DT_PREINIT_ARRAY")):
            if (start in tags) != (count in tags) or len(tags.get(start, ())) > 1 or len(tags.get(count, ())) > 1:
                raise Stop(f"the dynamic tags of the ELF program give {what} without one size, or more than one")
            for a in tags.get(start, ()):
                size, = tags[count]
                for at in range(a, a + size, 8):
                    v = self.u64(at)
                    if v is None:
                        raise Stop(f"{what} of the ELF program ({a:#x}, {size} bytes) is outside the loaded sections")
                    if v not in (0, (1 << 64) - 1):
                        self.roots[v] = what

    def pe(self):
        d = self.data
        pe = struct.unpack_from("<I", d, 0x3C)[0]
        opt = pe + 24
        entry, = struct.unpack_from("<I", d, opt + 16)
        base, = struct.unpack_from("<Q", d, opt + 24)
        count, = struct.unpack_from("<I", d, opt + 108)
        dirs = [struct.unpack_from("<II", d, opt + 112 + 8 * i) for i in range(min(count, 16))] + [(0, 0)] * 16
        self.roots[base + entry] = "the entry point"
        rva, size = dirs[12]
        self.iat = (base + rva, base + rva + size) if size else (0, 0)
        self.coff_functions(pe, base)
        rva, size = dirs[9]
        if size:  # the TLS directory: Windows runs each callback of its list, up to a zero word
            callbacks = self.u64(base + rva + 24)
            if callbacks is None:
                raise Stop(f"the TLS directory of the PE program ({rva:#x}) is outside the loaded sections")
            while callbacks and self.u64(callbacks):
                self.roots[self.u64(callbacks)] = "a TLS callback"
                callbacks += 8
        rva, size = dirs[0]
        r = self.region(base + rva) if size else None
        if r is not None and base + rva + 40 <= r[1]:
            off = r[2] + base + rva - r[0]
            nfuncs, = struct.unpack_from("<I", d, off + 20)
            table, = struct.unpack_from("<I", d, off + 28)
            t = self.region(base + table)
            if t is None or base + table + 4 * nfuncs > t[1]:
                raise Stop(f"the export directory of the PE program is not valid ({nfuncs} functions at {table:#x})")
            for k in range(nfuncs):
                t = self.u64_32(base + table + 4 * k)
                if t and not base + rva <= base + t < base + rva + size:  # not a forwarder string
                    if self.in_code(base + t):
                        self.roots[base + t] = "an export"
                    else:
                        self.exported.append((base + t, base + t + 1, "an exported object"))
        by_name = {n: a for a, _, n in self.symbols}
        # The mingw __main (which main calls first) runs the C++ constructors of __CTOR_LIST__ (-1, the functions, 0),
        # through the control flow guard dispatcher, which the scan cannot follow. lld's map does not name the list:
        # its .refptr slot points to it.
        if "__main" in by_name and ".refptr.__CTOR_LIST__" not in by_name:
            raise Stop("the PE program has __main but its map names no .refptr.__CTOR_LIST__: the scan cannot find "
                       "the C++ constructors")
        if ".refptr.__CTOR_LIST__" in by_name:
            a = self.u64(by_name[".refptr.__CTOR_LIST__"])
            if a is None or self.u64(a) is None:
                raise Stop("the .refptr.__CTOR_LIST__ slot of the PE program does not point to the list")
            a += 8
            while self.u64(a):
                if self.u64(a) != (1 << 64) - 1:
                    self.roots[self.u64(a)] = "a C++ constructor (__CTOR_LIST__)"
                a += 8
        # __do_global_dtors (which __main registers with atexit) runs the destructors of __DTOR_LIST__ from the pointer
        # __do_global_dtors.p (the list + 1) up to a zero word, through the dispatcher. They are roots, as the
        # constructors are: the scan does not decide whether exit runs before the loader returns.
        if "__do_global_dtors" in by_name:
            if "__do_global_dtors.p" not in by_name:
                raise Stop("the PE program has __do_global_dtors but its map names no __do_global_dtors.p: the scan "
                           "cannot find the C++ destructors")
            a = self.u64(by_name["__do_global_dtors.p"])
            if a is None or self.u64(a) is None:
                raise Stop("__do_global_dtors.p of the PE program does not point to the list of destructors")
            while self.u64(a):
                if self.u64(a) != (1 << 64) - 1:
                    self.roots[self.u64(a)] = "a C++ destructor (__DTOR_LIST__)"
                a += 8
        # The tables of the mingw C runtime: _initterm runs __xi and __xc (crtexe.c reads their ends through .refptr
        # slots), __dyn_tls_init runs __xd, and __xl is the list of the TLS directory. The ends come from the slots
        # that the code reads and from the map's names, both.
        def slot(name):
            return self.u64(by_name[".refptr." + name]) if ".refptr." + name in by_name else None
        for first, last, what in (("__xd_a", "__xd_z", "a TLS initializer (__xd)"),
                                  ("__xi_a", "__xi_z", "a C initializer (__xi)"),
                                  ("__xc_a", "__xc_z", "a C++ initializer (__xc)"),
                                  ("__xl_a", "__xl_z", "a TLS callback (__xl)")):
            pairs = [(by_name.get(first), by_name.get(last)), (slot(first), slot(last))]
            if any((lo is None) != (hi is None) for lo, hi in pairs):
                raise Stop(f"the PE program gives one end of {first} to {last} but not the other: the scan cannot "
                           "read the table")
            if first in ("__xi_a", "__xc_a") and "__tmainCRTStartup" in by_name and pairs == [(None, None)] * 2:
                raise Stop(f"the PE program has __tmainCRTStartup but neither the map nor a .refptr slot gives "
                           f"{first}: the scan cannot find the initializers")
            for lo, hi in pairs:
                for a in range(lo or 0, hi or 0, 8):
                    v = self.u64(a)
                    if v and v != (1 << 64) - 1:
                        self.roots[v] = what

    def coff_functions(self, pe, base):
        """The functions of the COFF symbol table (type 0x20), for fall_through: lld keeps the table in a mingw
        program, and objdump names its labels from it. Without it the scan cannot tell a function from a label."""
        d = self.data
        nsec, = struct.unpack_from("<H", d, pe + 6)
        table, count = struct.unpack_from("<II", d, pe + 12)
        optional, = struct.unpack_from("<H", d, pe + 20)
        if not table or not count or table + 18 * count > len(d):
            raise Stop("the PE program has no COFF symbol table: the scan cannot tell its functions from the labels "
                       "inside them (link without -s)")
        rvas = [struct.unpack_from("<I", d, pe + 24 + optional + 40 * i + 12)[0] for i in range(nsec)]
        strings = table + 18 * count
        i = 0
        while i < count:
            raw = d[table + 18 * i:table + 18 * i + 8]
            value, section, kind, _, aux = struct.unpack_from("<IhHBB", d, table + 18 * i + 8)
            if 0 < section <= nsec:
                if kind & 0x30 == 0x20:  # DTYPE_FUNCTION
                    self.functions.add(base + rvas[section - 1] + value)
                if raw[:4] == bytes(4):  # a long name: its offset in the string table
                    at = strings + struct.unpack_from("<I", raw, 4)[0]
                    name = d[at:d.find(b"\0", at)] if strings <= at < len(d) else b""
                else:
                    name = raw.rstrip(b"\0")
                self.coff_names.setdefault(name.decode("ascii", "replace"), base + rvas[section - 1] + value)
            i += 1 + aux

    def u64_32(self, a):
        r = self.region(a)
        return None if r is None else struct.unpack_from("<I", self.data, r[2] + a - r[0])[0]

    def is_import_slot(self, slot):
        if self.program.kind == "ELF":
            return slot in self.imports
        return self.iat[0] <= slot < self.iat[1]


class Scan:
    """The closure of the code that runs before the loader returns, and the bytes that it can read.

    protected: [(file offset, end, why)] in file offset order. closure: {function address: why}. unresolved:
    {function name: count of unresolved indirect calls} of the closure."""

    def __init__(self, program, data, path, reviewed=None, objdump=None, opaque=(0, 0)):
        """opaque: the addresses [start, end) of the tool's own map, whose words are not followed. The tool fills the
        map with the places of the runs. The loader reads each place (src/data/romtables.c: it must be zero in a release
        program, and equal to the ROM bytes in a check program) and then writes the ROM bytes to it. These are the
        bytes that the tool takes, which the scan must not protect. So the scan of a release program equals the scan
        of the program that the tool read."""
        image = Image(program, bytes(data), path)
        code = Code(image, objdump)
        self.image, self.code = image, code
        by_name = {n: a for a, _, n in program.symbols}
        for name in ("main", "port_loadRomTables", "port_romTablesMain", "port_romTablesFail"):
            if name not in by_name or not image.in_code(by_name[name]):
                raise Stop(f"the program has no function {name} (build it with PORT_ROM_TABLES=ON)")
        main, after = by_name["main"], by_name["port_romTablesMain"]
        if after not in code.edges.get(main, ()):
            raise Stop("main does not call port_romTablesMain: it is not the main of src/data/romtables_main.c")
        roots = dict(image.roots)
        roots[main] = "main (src/data/romtables_main.c), without its call of port_romTablesMain"
        roots[by_name["port_loadRomTables"]] = "the loader"
        roots[by_name["port_romTablesFail"]] = "the loader's stop"
        closure, protected, words, named = {}, {}, set(), set()
        todo = [(a, why) for a, why in roots.items()]
        names = code.names

        def protect(a, why, n=0):
            """Protects the bytes that the code can read at a: n of them (-8: a pointer of 8 bytes, which the code
            can follow), or 0: the extent of a. The code can follow the words of a pointer slot, of a pointer that it
            loads, and of each extent that it names: the symbol that holds the address (a table of pointers, also
            from its second element), else the READ bytes from it (a table without a symbol). Every 8 bytes at every
            offset, since a pointer need not be aligned. A load of n > 0 bytes reads no pointer that the code
            follows."""
            named.add(a)
            slot = image.is_slot(a)
            lo, hi, _ = (a, min(a + abs(n), image.region(a)[1]), False) if n else image.extent(a)
            follow = slot or n <= 0
            if (lo, hi) not in protected:
                protected[(lo, hi)] = why
            if follow:
                for w in range(lo, hi - 7):  # the words in it that pre-loader code can follow
                    if w not in words and not opaque[0] - 8 < w < opaque[1]:
                        words.add(w)
                        v = image.u64(w)
                        if v is not None and image.loaded(v):
                            targets.append((v, f"{why}, through the word at {w:#x}"))

        targets = []
        for lo, hi, why in image.exported:
            protect(lo, why)
        while todo or targets:
            while targets:
                v, why = targets.pop()
                if image.in_code(v):
                    todo.append((v, why))
                else:
                    protect(v, why)
            if not todo:
                break
            a, why = todo.pop()
            f = code.func_of(a)
            if f is None or f in closure:
                continue
            closure[f] = why
            here = names.get(f, hex(f))
            for t in code.edges.get(f, ()):
                if not (f == main and t == after):
                    todo.append((t, f"called from {here}"))
            # A call of a dispatcher (a function that jumps to the address in a register, like the control flow
            # guard's __guard_dispatch_icall_dummy) is an indirect call of the caller: S5 counts it there.
            dispatched = sum(1 for t in code.direct.get(f, ()) if t in code.jumpers)
            for slot in code.slots.get(f, ()):
                if image.loaded(slot):
                    protect(slot, f"the slot that {here} calls through", 8)
                if image.is_import_slot(slot):
                    continue
                v = image.u64(slot)
                if v is not None and image.in_code(v) and not (f == main and v == after):
                    todo.append((v, f"called from {here} through the slot at {slot:#x}"))
                    dispatched += v in code.jumpers
                else:
                    code.unresolved[f] = code.unresolved.get(f, 0) + 1
            if dispatched:
                code.unresolved[f] = code.unresolved.get(f, 0) + dispatched
            for r, n in code.refs.get(f, ()):
                if image.in_code(r):
                    if not (f == main and r == after):
                        todo.append((r, f"its address is taken in {here}"))
                else:
                    protect(r, f"named by {here}", n)
        self.closure = closure
        self.flow_into_functions(closure)
        if program.kind == "PE":
            self.callers_of_reviewed(closure)
        self.unresolved = {names.get(f, hex(f)): n for f, n in code.unresolved.items() if f in closure}
        reviewed = REVIEWED[program.kind] if reviewed is None else reviewed
        bad = {n: c for n, c in self.unresolved.items() if reviewed.get(n) != c}
        if bad:
            raise Stop("code that can run before the loader returns makes indirect calls that the scan cannot follow "
                       "and that are not on the reviewed list (romrefs.REVIEWED): "
                       + ", ".join(f"{n} {c} (reviewed: {reviewed.get(n, 0)})" for n, c in sorted(bad.items())))
        self.roots = roots
        rows = []
        for (lo, hi), why in protected.items():
            r = image.region(lo)
            rows.append((r[2] + lo - r[0], r[2] + hi - r[0], why))
        self.protected = sorted(rows)
        self.starts = [p[0] for p in self.protected]
        self.widest = max((p[1] - p[0] for p in self.protected), default=0)
        self.named = sorted(r[2] + a - r[0] for a in named for r in [image.region(a)] if r is not None)

    def flow_into_functions(self, closure):
        """The scan does not follow code into the next function (Code.fall_through): the code before a function ends
        the flow, or calls a function that does not return. Code of the closure that ends otherwise stops the tool."""
        code, image = self.code, self.image
        sections = {r[0] for r in image.code}
        for here, nxt in zip(code.starts, code.starts[1:]):
            if here not in closure or nxt not in image.functions or nxt in sections:
                continue
            last = code.last.get(here)
            if last is None:
                what = "it has only padding"
            elif last in END:
                continue
            elif last.startswith("call"):
                name = code.last_call.get(here) or "an unnamed function"
                if name.removeprefix("__imp_").removesuffix("@plt") in NO_RETURN:
                    continue
                what = f"its last instruction calls {name}, which is not on the list of functions that do not return"
            else:
                what = f"its last instruction is {last}"
            raise Stop(f"{code.names.get(here, hex(here))} runs before the loader returns and its code goes on into the "
                       f"function {code.names.get(nxt, hex(nxt))} ({what}): the scan does not follow that")

    def users(self, a, allowed=(), words=()):
        """The functions (not those at the addresses allowed) that call a, jump to it, name it (load, store, take its
        address, also in .bss) or call through a slot that holds it, and the words of the data sections that hold a
        (not those at the addresses words)."""
        code, image = self.code, self.image
        out = []
        for f in code.starts:
            if f not in allowed and (a in code.direct.get(f, ()) or a in code.named.get(f, ())
                                     or any(s == a or image.u64(s) == a for s in code.slots.get(f, ()))):
                out.append(code.names.get(f, hex(f)))
        word = struct.pack("<Q", a)
        for lo, hi, off, name in image.other:
            at = image.data.find(word, off, off + hi - lo)
            while at >= 0:
                if lo + at - off not in words:
                    out.append(f"the word at {lo + at - off:#x} ({name})")
                at = image.data.find(word, at + 1, off + hi - lo)
        return out

    # {function of the closure: the names that its rules below need}
    NEEDS = {"__mingw_TLScallback": ("___w64_mingwthr_add_key_dtor",),
             "_gnu_exception_handler": ("signal", "__imp_signal", "__mingw_oldexcpt_handler",
                                        ".refptr.__mingw_oldexcpt_handler")}
    # (name, the functions that may name it, the words that may hold its address)
    RULES = (("___w64_mingwthr_add_key_dtor", (), ()),
             ("signal", ("_gnu_exception_handler",), ()),
             ("__imp_signal", ("signal",), ()),
             ("__mingw_oldexcpt_handler", ("_gnu_exception_handler",), (".refptr.__mingw_oldexcpt_handler",)),
             (".refptr.__mingw_oldexcpt_handler", ("__tmainCRTStartup",), ()))

    def callers_of_reviewed(self, closure):
        """Four reviewed calls of the mingw C runtime reach functions that other code chooses. The tool stops when
        such code exists:
        - __mingw_TLScallback calls the destructors of the keys that ___w64_mingwthr_add_key_dtor adds: nothing may
          name that function;
        - _gnu_exception_handler calls the handler that signal() returns: only it may call the signal thunk, and only
          the thunk may name __imp_signal;
        - _gnu_exception_handler jumps to __mingw_oldexcpt_handler (a .bss variable): only it may name the variable,
          and only __tmainCRTStartup may name the .refptr slot that holds its address (to store the filter that
          SetUnhandledExceptionFilter returns), and no other word may hold it.
        When one of these two functions is in the closure, the names that its rules need must be in the COFF symbol
        table or the map, or the tool stops. The destructors of __DTOR_LIST__, which __do_global_dtors calls, are
        roots (Image.pe)."""
        image = self.image
        at = dict(image.coff_names)
        at.update({n: a for a, _, n in image.symbols})
        for f, names in self.NEEDS.items():
            missing = [n for n in names if n not in at]
            if at.get(f) in closure and missing:
                raise Stop(f"{f} runs before the loader returns, but the program names no {', '.join(missing)}: the "
                           "scan cannot check where its reviewed indirect calls go (romrefs.REVIEWED)")
        for name, allowed, words in self.RULES:
            if name in at:
                bad = self.users(at[name], {at[n] for n in allowed if n in at}, {at[n] for n in words if n in at})
                if bad:
                    raise Stop(f"{', '.join(bad)} names {name}: a reviewed indirect call of the C runtime (romrefs."
                               "REVIEWED) can then reach code that the scan does not read")

    def why(self, lo, hi):
        """[(start, end, why)] of the protected file ranges that overlap [lo, hi)."""
        i = bisect.bisect_left(self.starts, hi)
        out = []
        while i > 0 and self.starts[i - 1] > lo - self.widest - 1:
            i -= 1
            s, e, why = self.protected[i]
            if s < hi and e > lo:
                out.append((s, e, why))
        return sorted(out)

    def check_kept(self, ranges):
        """The canary: the code before the loader must name each table that the tool keeps by name, an address inside
        the table itself (a read of the bytes beside it does not count). ranges: {name: [(file offset, end)]}."""
        missing = [name for name, rs in ranges.items() for lo, hi in rs
                   if bisect.bisect_left(self.named, lo) == bisect.bisect_left(self.named, hi)]
        if missing:
            raise Stop("the reference scan does not find that the code before the loader names "
                       + ", ".join(sorted(set(missing))) + ", which the loader reads: the scan is not complete")

    def report(self, program, left=()):
        """The scan as text: addresses, names and reasons only."""
        names = self.code.names

        def addr(off):
            r = next((r for r in program.regions if r.lo <= off < r.hi), None)
            return r.address_of(off) if r else None

        out = [f"# reference scan of {self.image.path} ({program.kind})", f"roots {len(self.roots)}"]
        out += [f"  root {names.get(self.code.func_of(a), hex(a))} {a:#x}: {why}" for a, why in sorted(self.roots.items())]
        out.append(f"closure {len(self.closure)} functions")
        out += [f"  {names.get(f, hex(f))} {f:#x}: {why}" for f, why in sorted(self.closure.items())]
        out.append("unresolved indirect calls (reviewed): "
                   + (", ".join(f"{n} {c}" for n, c in sorted(self.unresolved.items())) or "none"))
        out.append(f"protected {len(self.protected)} ranges, {sum(e - s for s, e, _ in self.protected)} bytes")
        for s, e, why in self.protected:
            a = addr(s)
            held = ",".join(program.symbols_at(a, a + e - s)) if a is not None else ""
            out.append(f"  {a:#x}+{e - s} {held or 'no symbol'}: {why}")
        out.append(f"left {len(left)} pieces, {sum(n for _, n, _ in left)} bytes")
        out += [f"  {addr(lo):#x}+{n}: {why}" for lo, n, why in left]
        return "\n".join(out) + "\n"
