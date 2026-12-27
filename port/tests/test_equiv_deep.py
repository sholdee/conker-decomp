"""Tests of port/tools/equiv/deep.py: which specs the deep run chooses for a change."""
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent.parent / "tools" / "equiv"))
import deep  # noqa: E402

SOURCES = {
    "gfx_copyLevelDlCulled": {"port/tools/equiv/specs/cull.py", "port/src/asm/cullleveldl.c"},
    "collision_castRayWorld": {"port/tools/equiv/specs/rayworld.py", "port/src/asm/rayworld.c",
                               "port/src/asm/shared.c"},
    "view_testCylinderInView": {"port/tools/equiv/specs/view.py", "port/tools/equiv/specs/rayworld.py",
                                "port/src/asm/cylinderinview.c"},
}


class SelectTest(unittest.TestCase):
    def chosen(self, *changed):
        return deep.select(set(changed), SOURCES)[0]

    def test_common_files_choose_every_spec(self):
        for path in ("port/tools/equiv/mips.py", "port/tools/equiv/fpu.py", "port/tools/equiv/harness.py",
                     "port/tools/equiv/deep.py", "port/tools/equiv/expected.tsv", "port/include/port/memory.h",
                     "conker/include/structs.h", "conker/src/game/Gfx/gfx.h", "port/tests/equiv_runner.c",
                     "port/CMakeLists.txt"):
            with self.subTest(path=path):
                self.assertEqual(self.chosen(path, "port/README.md"), ["all"])

    def test_spec_and_c_files_choose_their_specs(self):
        self.assertEqual(self.chosen("port/src/asm/cullleveldl.c"), ["gfx_copyLevelDlCulled"])
        self.assertEqual(self.chosen("port/tools/equiv/specs/cull.py"), ["gfx_copyLevelDlCulled"])
        self.assertEqual(self.chosen("port/src/asm/shared.c"), ["collision_castRayWorld"])
        self.assertEqual(self.chosen("port/tools/equiv/specs/rayworld.py"),
                         ["collision_castRayWorld", "view_testCylinderInView"])

    def test_other_files_choose_none(self):
        self.assertEqual(self.chosen("port/README.md", "port/src/platform/main.c", "conker/src/game/foo.c",
                                     "port/tests/test_equiv_mips.py", "port/front/window.h",
                                     "port/launcher/include/launcher/json.h"), [])



class TreeTest(unittest.TestCase):
    """The specs that a change to one C file of port/src/asm chooses, on the real tree (spec_sources)."""

    # A file of one .s file chooses the specs of its routines, and the specs of the C versions that call its functions.
    # shared.c chooses every spec whose C version uses its collision or floating-point helpers.
    EXPECTED = {
        "actorground.c": ["collision_gatherActorGroundTris"],
        "actorhitmesh.c": ["collision_updateActorHitMesh"],
        "quadinview.c": ["view_getQuadViewDepth"],
        "propground.c": ["collision_gatherPropGroundTris"],
        "groundquery.c": ["collision_gatherGroundTris", "collision_getTriHeightAt"],
        "cylinderinview.c": ["collision_findPropsBelow", "view_testCylinderInView"],
        "rayworld.c": ["collision_castRayWorld"],
        "cullleveldl.c": ["gfx_copyLevelDlCulled"],
        "bonematrices.c": ["anim_buildBoneMatrices"],
        "starfield.c": ["effect_drawStarField", "effect_drawStarField.denormal"],
        "propquery.c": ["collision_findPropsAt"],
        "wallcollide.c": ["collision_findLedge", "collision_resolveMapWalls"],
        # propquery.c, wallcollide.c and cylinderinview.c call collision_findPropsInBox.
        "propboxquery.c": ["collision_applyCameraZoneVisibility", "collision_findLedge", "collision_findPropsAt",
                           "collision_findPropsBelow", "collision_findPropsInBox", "collision_resolveMapWalls",
                           "view_testCylinderInView"],
        # rayworld.c and wallcollide.c call collision_transformPropTris.
        "proptris.c": ["collision_castRayWorld", "collision_findLedge", "collision_resolveMapWalls", "collision_setCurMap",
                       "collision_transformPropTris"],
        # wallcollide.c calls math_triCubeOverlap.
        "triboxoverlap.c": ["collision_findLedge", "collision_resolveMapWalls", "math_triBoxOverlap"],
        # groundquery.c calls groundTestTri, so shared.c is a C version of both routines of groundquery.c.
        "shared.c": ["collision_applyCameraZoneVisibility", "collision_castRayWorld", "collision_findLedge", "collision_findPropsAt",
                     "collision_findPropsBelow", "collision_findPropsInBox", "collision_gatherActorGroundTris",
                     "collision_gatherGroundTris", "collision_gatherPropGroundTris", "collision_getTriHeightAt",
                     "collision_resolveMapWalls", "collision_updateActorHitMesh", "view_getQuadViewDepth",
                     "view_testCylinderInView"],
    }

    @classmethod
    def setUpClass(cls):
        cls.sources = deep.spec_sources()

    def test_one_file_chooses_its_specs(self):
        for name, specs in self.EXPECTED.items():
            with self.subTest(file=name):
                chosen = deep.select({"port/src/asm/" + name}, self.sources)[0]
                self.assertEqual(sorted(chosen), specs)

    def test_every_file_has_a_spec(self):
        files = sorted(p.name for p in (deep.PORT / "src" / "asm").glob("*.c"))
        for name in files:
            with self.subTest(file=name):
                self.assertTrue(deep.select({"port/src/asm/" + name}, self.sources)[0])


if __name__ == "__main__":
    unittest.main()
