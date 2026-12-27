"""File identity checks for repeated original chapter recordings."""
import csv
import json
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

import check_chapter_original


class ChapterOriginalTest(unittest.TestCase):
    def test_aliases_count_once_and_separate_identical_files_count_twice(self):
        here = Path(__file__).parent
        recipe = here / "routes/us-chapter-select-heist-ending.json"
        with (here / "chapter_select_originals.tsv").open() as table:
            row = next(r for r in csv.DictReader(table, delimiter="\t") if r["route"] == recipe.stem)
        manifest = {"orc_sha256": row["orc_sha256"],
                    "captured_pads": {"polls": int(row["polls"]), "sha256": row["pads_sha256"]}}
        with tempfile.TemporaryDirectory() as directory, patch(
                "check_chapter_original.route.verify_manifest", return_value=manifest):
            root = Path(directory)
            first = root / "first.orc"
            second = root / "second.orc"
            first.write_bytes(b"same deterministic recording")
            second.write_bytes(first.read_bytes())
            hard = root / "hard.orc"
            symbolic = root / "symbolic.orc"
            hard.hardlink_to(first)
            symbolic.symlink_to(first)
            for alias in (first, hard, symbolic):
                with self.subTest(alias=alias.name), self.assertRaisesRegex(ValueError, "same recording"):
                    check_chapter_original.verify(recipe, [first, alias])
            self.assertEqual(check_chapter_original.verify(recipe, [first, second]), row)

    def test_each_milestone_has_its_own_originals_on_one_menu_row(self):
        here = Path(__file__).parent
        with (here / "chapter_select_originals.tsv").open() as table:
            baseline = {(int(r["category"]), int(r["row"])): r["route"] for r in csv.DictReader(table, delimiter="\t")}
        self.assertEqual(len(baseline), 62)
        measurements = json.loads((here / "chapter_select_milestones.json").read_text())["cases"]
        expected = set()
        seen = set()
        for case in measurements:
            key = tuple(case["menu"])
            self.assertIn(key, baseline)
            self.assertNotIn(key, seen)
            seen.add(key)
            if case.get("kind") == "cutscene":
                expected.add((*key, baseline[key] + "-cutscene", "cutscene"))
            else:
                expected.add((*key, baseline[key] + "-action", "action"))
                expected.add((*key, baseline[key] + "-action-neutral", "neutral"))
                self.assertEqual(case["after"]["logic_frame"], case["neutral"]["logic_frame"])
                self.assertEqual(case["after"]["rendered_callback"], case["neutral"]["rendered_callback"])
        with (here / "chapter_select_milestone_originals.tsv").open() as table:
            fingerprints = [(int(r["category"]), int(r["row"]), r["route"], r["role"])
                            for r in csv.DictReader(table, delimiter="\t")]
        self.assertEqual(len(fingerprints), len(expected))
        self.assertEqual(set(fingerprints), expected)
