"""gfx_copyLevelDlCulled (conker/src/game/Gfx/CullLevelDl/cullleveldl.s) against port/src/asm/cullleveldl.c.

Each case has a zone tree, a view matrix, the frustum values (gFrustumSlopeX and the word after it, gCullFarZ), a face
flag table and a display list. The routine writes the tree's `views` halfwords, the flag table and the output list,
and returns the end of the output list; all of them are compared.

- The tree is laid out as the game lays it out (port/build/cullprobe/entry.bin, the attract level): the nodes in
  preorder, each leaf followed by its face list, `child` to the first child and `next` to the node after the subtree,
  0 at the end of the tree. Some cases end the tree early (a `next` of 0 inside it), and some have a second root.
- The view looks along -z of a camera that turns about y and tilts a little, from a point in or near the tree. Its
  corners land inside, outside each plane, and across planes. In the exact cases the matrix holds 0 and 1 and the
  coordinates are integers, so a corner meets a plane exactly.
- The list draws from small pools of commands, so that a state command often equals the one before it. Each kind
  of command that the routine handles comes in, and some that it only copies. The tile byte is 0 to 7, as in every
  command of the attract run (cullprobe.py); a larger byte reaches the routine's saved registers. The flag table has
  a multiple of 8 bytes (the clear loop stores first), and covers each face of the list and the tree.
- Each face list starts with a face index, not a step, as in every first list of the attract run: a step is from
  the last face of the list before, which depends on the walk. $gp is 0 at the entry, as at every call of the
  attract run (cullprobe.py), and $t9 any value."""
import random

from fpu import f2b
from gen import FLOAT_EDGES, words_be
from harness import Case, Region, Spec
from specs.rayworld import TRAP_FLOATS

DL, OUT, MTX, TREE, FLAGS = 0x80700000, 0x80710000, 0x80720000, 0x80730000, 0x80740000
POOL = 3  # payloads of each kind of state command


def make_tree(rnd, nfaces, mask, exact):
    """The tree as one region: (root address, bytes, layout)."""
    nodes = []  # in preorder: [fields (7), list bytes, subtree end index]

    def face_list():
        idx = sorted(set(rnd.randrange(nfaces) for _ in range(rnd.choice([0, 1, 2, 5, 12]))))
        out, prev = bytearray(), None  # each list starts with an index: a step is from the face before, in any list
        for i in idx:
            step = i - prev if prev is not None else 0
            if 0 < step < 0x80 and rnd.random() < 0.85:
                out.append(step)
            else:
                out += (0x8000 | i).to_bytes(2, "big")
            prev = i
            if rnd.random() < 0.05:  # the same face again, as an index
                out += (0x8000 | i).to_bytes(2, "big")
        out.append(0)
        if len(out) & 1:
            out.append(rnd.choice([0, 0x55]))
        return bytes(out)

    def yval():
        y = rnd.choice([0, -2, 2, 100, -100, rnd.randint(-1200, 1200)]) if not exact else rnd.randint(-20, 20)
        return y & ~0xF if rnd.random() < 0.7 else y

    def build(cx, cz, h, depth):
        lo, hi = yval(), yval()
        lo, hi = min(lo, hi), max(lo, hi)
        if rnd.random() < 0.12:
            lo |= mask  # hidden from the view
        hi |= rnd.choice([0, 0, mask, 0xF])
        me = len(nodes)
        nodes.append([[lo & 0xFFFF, hi & 0xFFFF, 0, h & 0xFFFF, cx & 0xFFFF, cz & 0xFFFF, 0], b"", me])
        if depth == 0 or h < 2 or rnd.random() < 0.2:
            nodes[me][1] = face_list()
        else:
            q = max(h // 2, 1)
            for dx, dz in ((-1, -1), (-1, 1), (1, -1), (1, 1)):
                build(cx + dx * q, cz + dz * q, q, depth - 1)
            nodes[me][1] = rnd.choice([b"", b"\0\0"])
        nodes[me][2] = len(nodes)

    half = rnd.choice([4096, 2048, 1024, 256, 64, 1, 0x8000]) if not exact else rnd.choice([8, 16, 32])
    build(0, 0, half, rnd.choice([1, 2, 3, 3]))
    if rnd.random() < 0.12:  # a second root
        build(rnd.randint(-3000, 3000), rnd.randint(-3000, 3000), rnd.choice([64, 512]), 1)
    addrs, a = [], TREE
    for f, lst, _ in nodes:
        addrs.append(a)
        a += 14 + len(lst)
    for i, (f, lst, end) in enumerate(nodes):
        if end > i + 1:
            f[6] = addrs[i + 1] - addrs[i]
        f[2] = (addrs[end] - addrs[i]) & 0xFFFF if end < len(nodes) else 0
        if f[6] == 0 and end < len(nodes) and rnd.random() < 0.03:  # the tree ends early
            f[2] = 0
    data, layout = bytearray(), []
    for f, lst, _ in nodes:
        data += b"".join(v.to_bytes(2, "big") for v in f) + lst
        layout += [("h", 7)] + ([("b", len(lst))] if lst else [])
    return TREE, bytes(data), layout


def command(rnd, op, pools, tile_max=7):
    if op not in pools:
        pools[op] = []
    pool = pools[op]
    if len(pool) < POOL and (not pool or rnd.random() < 0.4):
        w0 = (op << 24) | rnd.getrandbits(24)
        w1 = rnd.getrandbits(32)
        if op in (0xF5, 0xF2):
            w1 = (rnd.randint(0, tile_max) << 24) | (w1 & 0xFFFFFF)
        pool.append((w0, w1))
    return rnd.choice(pool)


STATE = [0xF5, 0xF2, 0xF3, 0xEF, 0xFC, 0xFD, 0xD7, 0xF0, 0xE7, 0xE6]
COPIED = [0xD9, 0xDE, 0xDB, 0x00, 0x02, 0x07, 0x0F, 0xE8, 0x20, 0xFA]


def make_list(rnd):
    pools, cmds, faces = {}, [], 0
    for _ in range(rnd.randint(3, 60)):
        k = rnd.random()
        if k < 0.12:
            op = 0x01
        elif k < 0.45:
            op = rnd.choice([0x05, 0x06] + list(range(0x10, 0x20)))
            faces += 1 if op == 0x05 else 2 if op == 0x06 else 4
        elif k < 0.9:
            op = rnd.choice(STATE)
        else:
            op = rnd.choice(COPIED)
        cmds.append(command(rnd, op, pools))
    cmds.append(((0xDF << 24) | rnd.getrandbits(24), rnd.getrandbits(32)))
    return cmds, faces


def camera(rnd, exact):
    if exact:
        m = [[0.0] * 4 for _ in range(4)]
        for r, c in ((0, 0), (1, 1), (2, 2)):
            m[r][c] = rnd.choice([1.0, -1.0])
        if rnd.random() < 0.3:
            m[0][0], m[2][0], m[0][2], m[2][2] = 0.0, m[0][0], m[2][2], 0.0
        for c in range(3):
            m[3][c] = float(rnd.randint(-40, 40))
        return m
    import math
    yaw, pitch = rnd.uniform(0, 2 * math.pi), rnd.uniform(-0.4, 0.4)
    cy, sy, cp, sp = math.cos(yaw), math.sin(yaw), math.cos(pitch), math.sin(pitch)
    rows = [[cy, -sy * sp, sy * cp], [0.0, cp, sp], [-sy, -cy * sp, cy * cp]]  # world x, y, z -> view
    eye = [rnd.uniform(-3000, 3000), rnd.uniform(-300, 300), rnd.uniform(-3000, 3000)]
    m = [rows[0] + [0.0], rows[1] + [0.0], rows[2] + [0.0], [0.0, 0.0, 0.0, 1.0]]
    for c in range(3):
        m[3][c] = -sum(eye[r] * rows[r][c] for r in range(3))
    return m


def one_case(rnd):
    exact = rnd.random() < 0.3
    view = rnd.randrange(4)
    mask = 1 << view if rnd.random() < 0.95 else rnd.choice([0, 0x10003])
    cmds, faces = make_list(rnd)
    size = max(8, (max(faces, 1) + rnd.choice([0, 0, 3, 8]) + 7) // 8 * 8)
    root, tree, layout = make_tree(rnd, size, mask & 0xFFFF, exact)
    m = camera(rnd, exact)
    if exact:
        slopes = [rnd.choice([1.0, 0.5, 2.0, -1.0]), rnd.choice([1.0, 0.5, 2.0])]
        far = float(rnd.choice([-20, -40, -100]))
    else:
        slopes = [rnd.uniform(0.3, 2.5), rnd.uniform(0.3, 2.5)]
        far = rnd.choice([-9900.0, -3000.0, -500.0, rnd.uniform(-20000, -10)])
    mw = [f2b(v) for row in m for v in row]
    fw = [f2b(v) for v in slopes + [far]]
    if rnd.random() < 0.05:  # a trap float, or an edge, in one input
        bad = rnd.choice(TRAP_FLOATS + FLOAT_EDGES)
        k = rnd.randrange(15)
        if k < 12:
            mw[(k // 3) * 4 + k % 3] = bad
        else:
            fw[k - 12] = bad
    flags = bytes(rnd.getrandbits(8) for _ in range(size))
    out = bytes([0xA5]) * (8 * (2 * len(cmds) + 16))
    dl = words_be([w for c in cmds for w in c])
    regions = [Region(dl, addr=DL), Region(out, addr=OUT, out=True), Region(words_be(mw), addr=MTX),
               Region(tree, addr=TREE, layout=layout, out=True),
               Region(flags, addr=FLAGS, layout="b", out=True),
               Region(words_be(fw[:2]), name="gFrustumSlopeX"), Region(words_be(fw[2:]), name="gCullFarZ"),
               Region(words_be([FLAGS]), name="gShadowFaceFlags"),
               Region(words_be([FLAGS + size]), name="gShadowFaceFlagsEnd"),
               Region(words_be([root]), name="gCurMapQuadTree"),
               Region(words_be([0x80123450]), name="gCurMapTris")]  # loaded and not used
    args = [DL, OUT, MTX, rnd.getrandbits(32), rnd.getrandbits(32), mask]
    return Case(args, regions, note="exact" if exact else "")



# Fixed cases: cases of `--count 20` that the C failed before a fix, so that the normal run catches the fault again
# (port/docs/research/hasm-equiv.md, "Fixed cases and the deep run"). Each row is (n, words, arg 3 and arg 4, reason):
# case n of the generated cases, which starts after random.Random(spec name) has given `words` 32-bit words, and its
# two random arguments, which are drawn last. Their own generator makes them again from that point, so the generated
# cases do not change. In each case gCullFarZ is 7FBFFFFF, a MIPS quiet NaN that only c.ole.s reads.
FAR_NAN = "the C compared a MIPS quiet NaN far value on the host, which raises invalid"
FIXED = [
    (12613, 14863289, [0x658C6826, 0xAD4B14EC], FAR_NAN),
    (13797, 16259283, [0x81BCE006, 0xC3C64770], FAR_NAN),
    (15717, 18557135, [0xF38ECA94, 0x05452F4D], FAR_NAN),
    (16003, 18897191, [0xEB11C771, 0x3593E233], FAR_NAN),
    (28110, 33093642, [0x467AE242, 0x7AE48FBE], FAR_NAN),
]


def fixed_cases(generated):
    """The fixed cases that are not among the first `generated` cases."""
    rnd, at = random.Random(SPECS[0].name), 0
    for n, words, tail, reason in FIXED:
        if n < generated:
            continue
        while at < words:  # getrandbits(32 * k) takes exactly k words of the generator
            k = min(words - at, 1 << 20)
            rnd.getrandbits(32 * k)
            at += k
        copy = random.Random()
        copy.setstate(rnd.getstate())
        case = one_case(copy)
        if case.args[3:5] != tail:  # a change of one_case or its helpers makes other cases from these rows
            raise ValueError("cull: fixed case %d is not the case of its row" % n)
        case.note += ", fixed case %d: %s" % (n, reason)
        yield case


def cull_cases(rnd, count):
    for _ in range(1500 * count):
        yield one_case(rnd)
    yield from fixed_cases(1500 * count)

COVER = ["gfx_copyLevelDlCulled", "func_150A547C", "func_150A55BC", "func_150A5610", "func_150A5708", "func_150A5790",
         "func_150A5798", "func_150A579C", "func_150A5828", "gfx_clipCodePoint"]
# func_150A547C+0x138 (0x150A55B4) follows the delay slot of a `j`: no path reaches it.
SPECS = [Spec("gfx_copyLevelDlCulled", ["i"] * 6, "i", cull_cases, cover=COVER, entry_regs={"gp": 0, "t9": 0},
              unreachable={"func_150A547C": [0x138]})]
