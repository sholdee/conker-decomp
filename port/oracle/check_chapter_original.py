#!/usr/bin/env python3
"""Check a materialized US chapter recipe and its normal original recording."""

import argparse
import csv
from pathlib import Path
import sys

import route


def verify(recipe_path, recordings):
    recipe = route.load_recipe(recipe_path)
    rows = []
    for name in ("chapter_select_originals.tsv", "chapter_select_milestone_originals.tsv"):
        with Path(__file__).with_name(name).open() as table:
            rows.extend(r for r in csv.DictReader(table, delimiter="\t") if r["route"] == recipe["id"])
    if len(rows) != 1:
        raise ValueError(f"expected one original for {recipe['id']}, found {len(rows)}")
    row = rows[0]
    if route.recipe_sha256(recipe) != row["recipe_sha256"]:
        raise ValueError(f"{recipe['id']}: recipe differs from the measured original")
    seen = {}
    for recording in recordings:
        info = recording.stat()
        identity = (info.st_dev, info.st_ino)
        if identity in seen:
            raise ValueError(f"{recording} and {seen[identity]} identify the same recording")
        seen[identity] = recording
        manifest = route.verify_manifest(recipe, recording, recording.with_suffix(".manifest.json"))
        if (manifest["orc_sha256"] != row["orc_sha256"] or
                manifest["captured_pads"] != {"polls": int(row["polls"]), "sha256": row["pads_sha256"]}):
            raise ValueError(f"{recording}: original recording or physical controller polls differ")
    return row


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("recipe", type=Path)
    parser.add_argument("recording", type=Path, nargs="+")
    args = parser.parse_args()
    try:
        row = verify(args.recipe, args.recording)
    except (OSError, ValueError, KeyError) as error:
        print(error, file=sys.stderr)
        return 1
    print(f"category {row['category']}, row {row['row']}: {len(args.recording)} original(s), {row['polls']} polls each")
    return 0


if __name__ == "__main__":
    sys.exit(main())
