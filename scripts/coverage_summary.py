#!/usr/bin/env python3
"""Markdown summary of one or more lcov files, for the CI job summary.

    scripts/coverage_summary.py "C++ engine" cpp.lcov "UI (JS)" js.lcov

Per report: the line and function totals, then the least-covered files
(ten, by uncovered lines). Paths print relative to the repository root.
"""
import os
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def read_lcov(path):
    # A relative SF: path is relative to the directory the report was
    # written FROM (node writes them that way), which may be the lcov
    # file's folder or one above it: the first one holding the file.
    here = os.path.dirname(os.path.abspath(path))
    bases = [here]
    while here != ROOT and os.path.dirname(here) != here:
        here = os.path.dirname(here)
        bases.append(here)

    def resolve(sf):
        if os.path.isabs(sf):
            return sf
        for b in bases:
            if os.path.exists(os.path.join(b, sf)):
                return os.path.join(b, sf)
        return os.path.join(bases[0], sf)

    files = {}
    cur = None
    with open(path, encoding="utf-8") as f:
        for line in f:
            line = line.strip()
            if line.startswith("SF:"):
                name = os.path.relpath(resolve(line[3:]), ROOT)
                cur = files.setdefault(name, {"lf": 0, "lh": 0, "fnf": 0, "fnh": 0})
            elif cur is None:
                continue
            elif line.startswith("LF:"):
                cur["lf"] += int(line[3:])
            elif line.startswith("LH:"):
                cur["lh"] += int(line[3:])
            elif line.startswith("FNF:"):
                cur["fnf"] += int(line[4:])
            elif line.startswith("FNH:"):
                cur["fnh"] += int(line[4:])
            elif line == "end_of_record":
                cur = None
    return files


def pct(hit, found):
    return f"{100.0 * hit / found:.1f}%" if found else "–"


def section(title, files):
    lf = sum(f["lf"] for f in files.values())
    lh = sum(f["lh"] for f in files.values())
    fnf = sum(f["fnf"] for f in files.values())
    fnh = sum(f["fnh"] for f in files.values())
    out = [
        f"### Coverage: {title}",
        "",
        "| lines | functions | files |",
        "| ---: | ---: | ---: |",
        f"| {pct(lh, lf)} ({lh}/{lf}) | {pct(fnh, fnf)} ({fnh}/{fnf}) | {len(files)} |",
        "",
    ]
    worst = sorted(files.items(), key=lambda kv: kv[1]["lh"] - kv[1]["lf"])
    worst = [kv for kv in worst if kv[1]["lf"] > kv[1]["lh"]][:10]
    if worst:
        out += [
            "<details><summary>Most uncovered lines</summary>",
            "",
            "| file | lines | uncovered |",
            "| --- | ---: | ---: |",
        ]
        out += [f"| `{n}` | {pct(f['lh'], f['lf'])} | {f['lf'] - f['lh']} |" for n, f in worst]
        out += ["", "</details>", ""]
    return out


def main(args):
    if not args or len(args) % 2:
        sys.exit(__doc__)
    lines = []
    for title, path in zip(args[::2], args[1::2]):
        lines += section(title, read_lcov(path))
    print("\n".join(lines))


if __name__ == "__main__":
    main(sys.argv[1:])
