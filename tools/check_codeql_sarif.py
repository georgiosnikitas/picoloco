#!/usr/bin/env python3
"""Fail when CodeQL's SARIF output is missing or contains any findings."""

from __future__ import annotations

import argparse
import json
import sys
from pathlib import Path


def finding_count(path: Path) -> int:
    sarif_files = [path] if path.is_file() else sorted(path.rglob("*.sarif"))
    if not sarif_files:
        raise ValueError(f"no SARIF files found at {path}")

    count = 0
    for sarif_file in sarif_files:
        with sarif_file.open(encoding="utf-8") as source:
            sarif = json.load(source)
        runs = sarif.get("runs")
        if not isinstance(runs, list):
            raise ValueError(f"{sarif_file} has no SARIF runs")
        for run in runs:
            results = run.get("results")
            if not isinstance(results, list):
                raise ValueError(f"{sarif_file} has a run without results")
            count += len(results)
    return count


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("sarif", type=Path, help="SARIF file or directory produced by CodeQL")
    args = parser.parse_args(argv)
    try:
        count = finding_count(args.sarif)
    except (OSError, json.JSONDecodeError, ValueError) as error:
        print(f"codeql: {error}", file=sys.stderr)
        return 2
    if count:
        print(f"codeql: {count} finding(s) detected", file=sys.stderr)
        return 1
    print("codeql: no findings")
    return 0


if __name__ == "__main__":
    sys.exit(main())
