"""Compare the point wrapper in propquery.s with port/src/asm/propquery.c."""
from groundquery import halves_be
from harness import Case, Spec
from propboxquery import GROUPS, box_regions, make_object


def object_at(x, y, z, *, status=0):
    obj = bytearray(0xA0)
    obj[0x10:0x16] = halves_be([x, y, z])
    obj[0x4F] = status
    obj[0x50:0x54] = halves_be([1, 1])
    return obj


def point_case(x, z, mask, objects, note):
    return Case([x & 0xFFFFFFFF, z & 0xFFFFFFFF, GROUPS, mask], box_regions(objects), note=note)


def cases(rnd, count):
    x, z = -43, -127
    objects = [
        object_at(x, -10001, z),  # touches the lower Y bound from outside
        object_at(x, -10000, z),
        object_at(x, 0, z),  # mask 3 skips object 2
        object_at(x, 20000, z),
        object_at(x, 20001, z),  # touches the upper Y bound from outside
        object_at(x, 32767, z, status=0x40),  # group B ignores Y
        object_at(x + 1, 0, z),
        object_at(x, 0, z + 1),
    ]
    yield point_case(x, z, 3, objects, "Y bounds and mask; A=[1, 3], B=[5]")

    yield point_case(0, 0, 0, [], "no world objects")
    for x, z in ((-32768, 32767), (32767, -32768)):
        objects = [object_at(x, 0, z), object_at(x, 0, z, status=0x40)]
        yield point_case(x, z, 0xFFFF, objects, "signed X/Z limits and maximum mask")

    for _ in range(100 * count):
        x, z = (rnd.randint(-32768, 32767) for _ in range(2))
        n = rnd.randint(1, 8)  # even if every object is in B, it fits in the surface lists
        objects = [make_object(rnd, (x, rnd.choice([-10000, 0, 20000]), z)) for _ in range(n)]
        mask = rnd.choice([0, rnd.randint(1, n), 0xFFFF])
        yield point_case(x, z, mask, objects, "%d world objects" % n)


SPECS = [Spec("collision_findPropsAt", ["i"] * 4, "i", cases)]
