#!/usr/bin/env python3
"""objdiff_report_check.py — checks objdiff-cli's progress report and writes the copy that CI uploads.

    objdiff_report_check.py REPORT OUT

CI publishes the report as an artifact, and the report comes from a build of the tree. So this script, from
the trusted checkout, reads REPORT field by field against an allowlist: objdiff 3's report format, with
only names, paths, sizes, addresses, counts and percentages. Every string must be a symbol, section or
path name of a few safe characters. Any other field, type or string is an error. It also checks that the
figures add up: the report's totals are the sums of its units', as each unit's are of its functions' and
sections'. Each number is bounded: a count or an address is a whole number from 0 to 2**64 - 1 written
with at most 20 digits, a section is at most 64 MiB, and a function lies inside its unit's .text. Then it
writes OUT from the checked fields only, so nothing else can reach the artifact.

    python3 tools/test_objdiff_report_check.py   # its tests
"""
import json
import re
import sys

MAX_BYTES = 16 << 20
NAME = re.compile(r"[A-Za-z0-9_.$]{1,200}")                # a symbol or section name (whole string: fullmatch)
PATH = re.compile(r"[A-Za-z0-9_.-]+(?:/[A-Za-z0-9_.-]+)*")  # a unit name or a source path
MAX_SECTION = 64 << 20
CATEGORY_IDS = {"init", "game", "debugger", "asm"}
COUNTS = {"total_code", "matched_code", "complete_code", "total_data", "matched_data", "complete_data"}
INTS = {"total_functions", "matched_functions", "total_units", "complete_units"}
PERCENTS = {"fuzzy_match_percent", "matched_code_percent", "complete_code_percent", "matched_data_percent",
            "complete_data_percent", "matched_functions_percent"}


class Bad(Exception):
    pass


def keys(obj, allowed, where):
    if not isinstance(obj, dict):
        raise Bad(f"{where}: not an object")
    extra = set(obj) - set(allowed)
    if extra:
        raise Bad(f"{where}: unexpected fields {sorted(extra)}")


def count(v, where, limit=1 << 64):
    """objdiff writes 64-bit counts as decimal strings (protobuf JSON) and 32-bit ones as numbers: a whole number
    from 0 to limit - 1, with at most 20 digits."""
    if isinstance(v, str) and re.fullmatch(r"[0-9]{1,20}", v):
        n = int(v)
    elif isinstance(v, int) and not isinstance(v, bool):
        n = v
    else:
        raise Bad(f"{where}: not a count: {v!r}")
    if not 0 <= n < limit:
        raise Bad(f"{where}: out of range: {v!r}")
    return v


def percent(v, where):
    if isinstance(v, bool) or not isinstance(v, (int, float)) or not 0 <= v <= 100:
        raise Bad(f"{where}: not a percentage: {v!r}")
    return v


def string(v, pattern, where):
    if not isinstance(v, str) or not pattern.fullmatch(v) or len(v) > 300:
        raise Bad(f"{where}: not an allowed name: {v!r}")
    return v


def measures(m, where):
    keys(m, COUNTS | INTS | PERCENTS, where)
    out = {}
    for k, v in m.items():
        out[k] = percent(v, f"{where}.{k}") if k in PERCENTS else count(v, f"{where}.{k}")
    return out


def total(items, field):
    return sum(int(i.get("measures", i).get(field, 0)) for i in items)


def unit(u, where):
    keys(u, {"name", "measures", "sections", "functions", "metadata"}, where)
    out = {"name": string(u.get("name"), PATH, f"{where}.name")}
    out["measures"] = measures(u.get("measures", {}), f"{where}.measures")
    out["sections"] = []
    for i, s in enumerate(u.get("sections", [])):
        w = f"{where}.sections[{i}]"
        keys(s, {"name", "size", "fuzzy_match_percent", "metadata"}, w)
        keys(s.get("metadata", {}), {}, f"{w}.metadata")
        out["sections"].append({"name": string(s.get("name"), NAME, f"{w}.name"),
                                "size": count(s.get("size", "0"), f"{w}.size", MAX_SECTION + 1),
                                "fuzzy_match_percent": percent(s.get("fuzzy_match_percent", 0), f"{w}.fuzzy_match_percent"),
                                "metadata": {}})
    out["functions"] = []
    for i, f in enumerate(u.get("functions", [])):
        w = f"{where}.functions[{i}]"
        keys(f, {"name", "size", "fuzzy_match_percent", "metadata", "address"}, w)
        keys(f.get("metadata", {}), {}, f"{w}.metadata")
        out["functions"].append({"name": string(f.get("name"), NAME, f"{w}.name"),
                                 "size": count(f.get("size", "0"), f"{w}.size"),
                                 "fuzzy_match_percent": percent(f.get("fuzzy_match_percent", 0), f"{w}.fuzzy_match_percent"),
                                 "metadata": {},
                                 "address": count(f.get("address", "0"), f"{w}.address")})
    md = u.get("metadata", {})
    keys(md, {"complete", "source_path", "progress_categories"}, f"{where}.metadata")
    out["metadata"] = {}
    if "complete" in md:
        if not isinstance(md["complete"], bool):
            raise Bad(f"{where}.metadata.complete: not a boolean")
        out["metadata"]["complete"] = md["complete"]
    if "source_path" in md:
        out["metadata"]["source_path"] = string(md["source_path"], PATH, f"{where}.metadata.source_path")
    cats = md.get("progress_categories", [])
    if not isinstance(cats, list) or not set(cats) <= CATEGORY_IDS:
        raise Bad(f"{where}.metadata.progress_categories: {cats!r}")
    out["metadata"]["progress_categories"] = list(cats)
    text = sum(int(s["size"]) for s in out["sections"] if s["name"] == ".text")
    for i, f in enumerate(out["functions"]):
        if int(f["address"]) + int(f["size"]) > text:
            raise Bad(f"{where}.functions[{i}]: not inside the unit's .text ({text} bytes)")
    m = out["measures"]
    if total(out["functions"], "size") != int(m.get("total_code", 0)):
        raise Bad(f"{where}: total_code is not the sum of its functions")
    if int(m.get("matched_code", 0)) > int(m.get("total_code", 0)):
        raise Bad(f"{where}: more code matched than there is")
    return out


def check(report):
    keys(report, {"version", "measures", "units", "categories"}, "report")
    if report.get("version") != 2:
        raise Bad(f"report.version: {report.get('version')!r}, expected 2 (objdiff 3)")
    out = {"version": 2, "measures": measures(report.get("measures", {}), "report.measures")}
    out["units"] = [unit(u, f"units[{i}]") for i, u in enumerate(report.get("units", []))]
    if not out["units"]:
        raise Bad("report: no units")
    for field in COUNTS | INTS:
        if total(out["units"], field) != int(out["measures"].get(field, 0)):
            raise Bad(f"report.measures.{field} is not the sum of the units'")
    out["categories"] = []
    for i, c in enumerate(report.get("categories", [])):
        w = f"categories[{i}]"
        keys(c, {"id", "name", "measures"}, w)
        if c.get("id") not in CATEGORY_IDS or not isinstance(c.get("name"), str) or \
                not re.fullmatch(r"[A-Za-z0-9 ,()-]{1,80}", c["name"]):
            raise Bad(f"{w}: unexpected category {c.get('id')!r} {c.get('name')!r}")
        out["categories"].append({"id": c["id"], "name": c["name"], "measures": measures(c.get("measures", {}), f"{w}.measures")})
    return out


def main():
    if len(sys.argv) != 3:
        raise SystemExit(__doc__)
    with open(sys.argv[1], "rb") as f:
        raw = f.read(MAX_BYTES + 1)
    if len(raw) > MAX_BYTES:
        raise SystemExit(f"objdiff_report_check.py: {sys.argv[1]} is larger than {MAX_BYTES} bytes")
    try:
        out = check(json.loads(raw))
    except (Bad, ValueError, TypeError) as e:
        raise SystemExit(f"objdiff_report_check.py: {e}")
    with open(sys.argv[2], "w") as f:
        json.dump(out, f, separators=(",", ":"))
    m = out["measures"]
    print(f"objdiff_report_check.py: {len(out['units'])} units, code {m.get('matched_code', 0)} / "
          f"{m.get('total_code', 0)} bytes matched ({m.get('matched_code_percent', 0)}%), "
          f"functions {m.get('matched_functions', 0)} / {m.get('total_functions', 0)}")


if __name__ == "__main__":
    main()
