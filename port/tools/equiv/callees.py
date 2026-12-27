"""Models of the C functions that hand-written routines call (port/docs/research/hasm-equiv.md, "C callees, and
collision_transformPropTris").

The interpreter runs only the words of the .s files. When a routine calls a C function, the spec names the
function (Spec(callees=[...])), and the interpreter runs its model here instead: it reads the arguments and
returns the result. Each model is written from the C in conker/src and its contract, not from the C version
under test.

The spec states the results: a case gives the script, the results in order, as a region at SCRIPT. Each call
appends a record to the log at LOG. The C runner (port/tests/equiv_runner.c) defines fakes of the same functions
that read the same script and write the same log. The log is an output region, so the harness compares every
call, with its arguments and its result, on both sides.

    SCRIPT: count, result 1, result 2, ...
    LOG:    calls, results used, then for each call: id, a0, a1, a2, a3, result

A model also checks that each scripted result fits the callee's contract (SpecError otherwise).
"""
import mips
from harness import Region

SCRIPT, LOG = 0x807E0000, 0x807E1000
ENTRY = 6  # words per call record


def _w(m, addr):
    return m.mem.read(addr, 4) & 0xFFFFFFFF


def _call(m, ident, nargs, consumes, args=None):
    calls, used = _w(m, LOG), _w(m, LOG + 4)
    if args is None:
        args = [m.g(4 + i) & 0xFFFFFFFF if i < nargs else 0 for i in range(4)]
    result = 0
    if consumes:
        if used >= _w(m, SCRIPT):
            raise mips.SpecError("call %d of a C function: the case's script has no result left" % (calls + 1))
        result = _w(m, SCRIPT + 4 + 4 * used)
        m.mem.write(LOG + 4, 4, used + 1)
    rec = LOG + 8 + 4 * ENTRY * calls
    for k, v in enumerate([ident] + args + [result]):
        m.mem.write(rec + 4 * k, 4, v)
    m.mem.write(LOG, 4, calls + 1)
    return result


def allocate_memory(m):
    """conker/src/init/Heap/Allocator/allocator.c: allocate_memory(size, tag, align, mode) is heap_alloc(size, tag,
    align, FALSE, mode). It returns the payload of a free block of at least size bytes (rounded up to 16 when align
    is 2), aligned by class align (class 0: 4 bytes), or NULL when none fits and mode is 1 or 2 (mode 0 stops the
    game). It changes only the heap's own blocks."""
    align, mode = m.g(6) & 0xFFFFFFFF, m.g(7) & 0xFFFFFFFF
    result = _call(m, 1, 4, True)
    if align > 4:
        raise mips.SpecError("allocate_memory: alignment class %d" % align)
    if result == 0 and mode == 0:
        raise mips.SpecError("allocate_memory: a NULL result in mode 0, which stops the game")
    if result & (3, 7, 15, 63, 0x1FFF)[align]:
        raise mips.SpecError("allocate_memory: the scripted result %08X does not fit alignment class %d" % (
            result, align))
    return result


def heap_free(m):
    """allocator.c: heap_free(ptr) frees the block whose payload is ptr; NULL does nothing. No result."""
    _call(m, 2, 1, False)
    return None


def collision_selectMap(m):
    """floor.c: collision_selectMap() calls collision_setCurMap(), which reads the caller's a0 (the map). The matching
    build's code is `addiu sp; sw ra; jal collision_setCurMap; nop; lw ra; addiu sp; jr ra`, and
    collision_setCurMap (proptris.s) writes only t0 to t3 and the current-map globals. So $a3 comes back as it went
    in, on every path, and collision_castRayWorld reads it after the call (port/docs/research/hasm-equiv.md,
    "collision_castRayWorld"). The model runs collision_setCurMap's own words, logs the call (id 3, no result) and
    keeps $a3. It unsets the other caller-saved registers, which the routines do not read."""
    _call(m, 3, 1, False)
    ra = m.g(31)
    m.setreg("ra", mips.sx32(mips.RETURN))
    m.call(m.symbol("collision_setCurMap"))
    m.setreg("ra", ra)
    return None


collision_selectMap.keeps = (7,)  # $a3

def actor_computeSize(m):
    """actor.c: actor_computeSize(obj, outHeight, outWidth, outDepth) writes three s16 sizes. The script gives two
    results: the height, then the width (high half) and the depth (low half); two records (ids 5 and 6). Its compiled
    code (0x1507C3E0 in the US ELF) writes no $f12 to $f15 and calls nothing, and collision_resolveMapWalls reads $f12
    and $f14 after it (port/docs/research/hasm-equiv.md, "collision_resolveMapWalls"). So the model keeps them."""
    out = [m.g(5 + i) & 0xFFFFFFFF for i in range(3)]
    h = _call(m, 5, 0, True)  # no arguments in the record: they are addresses of the caller's frame
    wd = _call(m, 6, 0, True)
    for addr, v in zip(out, (h, wd >> 16, wd)):
        m.mem.write(addr, 2, v & 0xFFFF)
    return None


actor_computeSize.fkeeps = (12, 13, 14, 15)


def collision_findPropsBelow(m):
    """floor.c: collision_findPropsBelow(x, z, groups, y), declared void, is compiled as a call of
    collision_findPropsInBox(x, z, groups, 0, x, z, -10000, y) in a frame of 40 bytes, and it leaves that routine's
    result in $v0. collision_resolveMapWalls takes $v0 as the count of props. The model runs the original words of
    collision_findPropsInBox with those arguments and returns its $v0. It logs no call: the C version calls
    collision_findPropsInBox itself."""
    a0, a1, a2, a3 = (m.g(4 + i) for i in range(4))
    sp, ra = m.g(29), m.g(31)
    frame = (sp - 40) & 0xFFFFFFFF
    m.setreg("sp", mips.sx32(frame))
    for off, v in ((16, a0), (20, a1), (24, -10000), (28, a3)):
        m.mem.write(frame + off, 4, v & 0xFFFFFFFF)
    m.setreg("a3", 0)
    m.setreg("ra", mips.sx32(mips.RETURN))
    m.call(m.symbol("collision_findPropsInBox"))
    m.setreg("ra", ra)
    m.setreg("sp", sp)
    return m.g(2) & 0xFFFFFFFF


def math_setTestBox(m):
    """tribox.c: math_setTestBox(width, height, depth) stores the sizes, the half sizes and the ratios height / width
    and depth / width (width 0.001 if it is 0). The divisions are those of its compiled code, in its order, so that
    their flags (and a trap) are the N64's. One record (id 4) with the bits of the three arguments."""
    w, h, d = m.fg(12), m.fg(14), m.g(6) & 0xFFFFFFFF
    _call(m, 4, 0, False, [w, h, d, 0])
    f = m.fpu
    two = 0x40000000
    hw = f.div(w, two)
    hh = f.div(h, two)
    zero = f.compare(2, w, 0)
    hd = f.div(d, two)
    if zero:
        w = 0x3A83126F
    hr = f.div(h, w)
    dr = f.div(d, w)
    for name, v in (("gTestBoxWidth", m.fg(12)), ("gTestBoxHeight", h), ("gTestBoxDepth", d), ("gTestBoxHalfWidth", hw),
                    ("gTestBoxHalfHeight", hh), ("gTestBoxHalfDepth", hd), ("gTestBoxHeightRatio", hr),
                    ("gTestBoxDepthRatio", dr)):
        m.mem.write(m.symbol(name), 4, v)
    return None


def _float_result(ident, scratch=()):
    def model(m):
        m.setfreg(0, _call(m, ident, 0, True, [m.fg(12), 0, 0, 0]))
        for reg in scratch:
            m.setfreg(reg, 0)
        return None
    model.fkeeps = (0, *scratch)
    return model


# libultra's cosf and sinf (compiled C): the script gives the result in $f0; one record each (ids 7 and 8) with the
# bits of the argument in $f12.
# Ledge's first edge compares against f15 in a delay slot, then ignores the predicate. Use a finite
# old value for the paths where the triangle helpers leave f15 as it was after cosf.
cosf = _float_result(7, (15,))
sinf = _float_result(8)


def math_atan2(m):
    result = _call(m, 0x315, 0, True, [m.fg(12), m.fg(14), 0, 0])
    m.setfreg(0, result)
    m.setfreg(15, 0)


math_atan2.fkeeps = (0, 15)


def _anim_handler(k):
    """aimupdate.c: handler k of the table after gAnimModAngle, which anim_buildBoneMatrices calls with every register
    saved. Each is void(void), and its compiled code reads no argument or temporary register
    (port/docs/research/hasm-equiv.md, "anim_buildBoneMatrices"). The model takes two results from the script: a slot,
    then the bits of a float. Unless the slot is 0xFF, it writes the float into row 3, column 0 of that slot's matrix
    (gAnimMtxCursor + 64 * slot + 0x30), which a later bone can read as its parent. Two records: id 10 + k, then 9."""
    def model(m):
        slot = _call(m, 10 + k, 0, True) & 0xFF
        value = _call(m, 9, 0, True)
        if slot != 0xFF:
            base = m.mem.read(m.symbol("gAnimMtxCursor"), 4) & 0xFFFFFFFF
            m.mem.write(base + 64 * slot + 0x30, 4, value)
        return None
    return model


SCRIPT_EXIT = 0xE817E817  # a scripted result that makes a command handler call script_exitTask


def _script_handler(table, cls):
    """cmdtables.c: handler `cls` of a table of the script interpreter (0 start, 1 end, 2 query, 3 command). A start or
    end handler is s32 f(id, cmd) and a query or command handler s32 f(id, arg, cmd) (docs/formats/script.md); their
    compiled code reads only these arguments. One record, id 0x100 + 16 * table + cls, with the arguments that the
    handler reads, and the scripted result. With the result SCRIPT_EXIT the model runs the original words of
    script_exitTask, as script_taskCommand calls it: that routine leaves script_runTask through its epilogue, so the
    model's return is never used."""
    nargs = 2 if table < 2 else 3

    def model(m):
        result = _call(m, 0x100 + 16 * table + cls, nargs, True)
        if result == SCRIPT_EXIT:
            m.setreg("ra", mips.sx32(mips.RETURN))
            m.call(m.symbol("script_exitTask"))
            return None
        return result
    return model


def _always_true(n):
    """swarmcmd.c: script_alwaysTrue<n>(arg0) returns 1. Its compiled code reads nothing. One record, id 0x200 + n,
    with a0, the script stack pointer."""
    def model(m):
        _call(m, 0x200 + n, 1, False)
        return 1
    return model


SCRIPT_HANDLERS = {
    0: {2: "script_spawnActor", 7: "script_playSound", 8: "script_spawnSwarm", 11: "script_startTimer",
        14: "script_startEffect", 15: "script_initSpringValue"},
    1: {2: "script_removeActor", 7: "script_stopSound", 8: "script_destroySwarm", 14: "script_endEffect",
        15: "script_emptyMiscEnd"},
    2: {1: "script_cutsceneQuery", 2: "script_actorQuery", 3: "script_worldObjectQuery", 4: "script_zoneQuery",
        5: "script_taskQuery", 6: "script_streamQuery", 7: "script_soundQuery", 8: "script_swarmQuery",
        9: "script_cameraQuery", 10: "script_musicQuery", 11: "script_timerQuery", 12: "script_emptyQuery12",
        14: "script_effectQuery", 15: "script_miscQuery"},
    3: {1: "script_cutsceneCommand", 2: "script_actorCommand", 3: "script_worldObjectCommand", 4: "script_zoneCommand",
        5: "script_taskCommand", 6: "script_streamCommand", 7: "script_actorSoundCommand", 8: "script_swarmCommand",
        9: "script_cameraCommand", 10: "script_musicCommand", 11: "script_timerCommand", 12: "script_trapCommand12",
        14: "script_effectCommand", 15: "script_miscCommand"},
}


def sprite_loadDescFrame(m):
    """The sprite loader takes nine words, can change the TLUT mode and returns the next display-list slot.
    Include the texture cache at entry: the caller writes its two high halfwords before calling the loader."""
    dl = _call(m, 0x310, 4, True)
    sp = m.g(29) & 0xffffffff
    _call(m, 0x311, 0, False, [_w(m, sp + off) for off in (16, 20, 24, 28)])
    tlut = _call(m, 0x312, 0, True, [_w(m, sp + 32), _w(m, m.symbol("gCachedTexture")),
                                     _w(m, m.symbol("gCachedTextureFrame")), 0])
    m.mem.write(m.symbol("gSpriteTlutMode"), 4, tlut)
    return dl


def _bin_angle(ident):
    def model(m):
        m.setfreg(0, _call(m, ident, 1, True))
    model.fkeeps = (0,)
    return model


MODELS = {"sprite_loadDescFrame": sprite_loadDescFrame, "math_sinBinAngle": _bin_angle(0x313),
          "math_cosBinAngle": _bin_angle(0x314), "cosf": cosf, "sinf": sinf, "allocate_memory": allocate_memory, "heap_free": heap_free, "collision_selectMap": collision_selectMap,
          "actor_computeSize": actor_computeSize, "collision_findPropsBelow": collision_findPropsBelow,
          "math_setTestBox": math_setTestBox,
          "math_atan2": math_atan2,
          "func_15036CE8": _anim_handler(1), "aim_updateByType": _anim_handler(2), "func_1503A60C": _anim_handler(3),
          "aim_widenMouse": _anim_handler(4), "func_1503A7F0": _anim_handler(5)}
for _t, _names in SCRIPT_HANDLERS.items():
    for _c, _n in _names.items():
        MODELS[_n] = _script_handler(_t, _c)
for _n in (0, 1, 2, 13):
    MODELS["script_alwaysTrue%d" % _n] = _always_true(_n)



def regions(results, max_calls):
    """The script of a case and its log, as regions."""
    script = b"".join((w & 0xFFFFFFFF).to_bytes(4, "big") for w in [len(results)] + list(results))
    log = bytes(4 * (2 + ENTRY * max_calls))
    return [Region(script, addr=SCRIPT), Region(log, addr=LOG, out=True)]
