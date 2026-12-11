#!/usr/bin/env python3
"""Fail when CodeQL's SARIF output is missing or contains any findings.

Results whose primary location lies under an --exclude path prefix (vendored or
generated code the project does not own), or whose rule and message match an
--exclude-message RULE=REGEX (code a third-party macro generates), are removed
from the SARIF files in place, so the uploaded results match what this gate
enforced.
"""

from __future__ import annotations

import argparse
import json
import re
import sys
from pathlib import Path
from typing import Any, Sequence


def sarif_files(path: Path) -> list[Path]:
    files = [path] if path.is_file() else sorted(path.rglob("*.sarif"))
    if not files:
        raise ValueError(f"no SARIF files found at {path}")
    return files


def result_path(result: dict[str, Any]) -> str:
    try:
        uri = result["locations"][0]["physicalLocation"]["artifactLocation"]["uri"]
    except (KeyError, IndexError, TypeError):
        return ""
    return uri if isinstance(uri, str) else ""


MessageRule = tuple[str, "re.Pattern[str]"]


def parse_message_rule(value: str) -> MessageRule:
    rule, separator, pattern = value.partition("=")
    if not separator or not rule or not pattern:
        raise argparse.ArgumentTypeError(f"expected RULE=REGEX, got {value!r}")
    try:
        return rule, re.compile(pattern)
    except re.error as error:
        raise argparse.ArgumentTypeError(f"bad REGEX in {value!r}: {error}") from error


def result_message(result: dict[str, Any]) -> str:
    message = result.get("message")
    text = message.get("text") if isinstance(message, dict) else None
    return text if isinstance(text, str) else ""


def is_excluded(
    result: dict[str, Any], excludes: Sequence[str], message_rules: Sequence[MessageRule] = ()
) -> bool:
    path = result_path(result)
    if any(path.startswith(prefix) for prefix in excludes):
        return True
    rule_id = result.get("ruleId")
    return any(
        rule_id == rule and pattern.search(result_message(result)) for rule, pattern in message_rules
    )


def finding_count(
    path: Path, excludes: Sequence[str] = (), message_rules: Sequence[MessageRule] = ()
) -> int:
    count = 0
    for sarif_file in sarif_files(path):
        with sarif_file.open(encoding="utf-8") as source:
            sarif = json.load(source)
        runs = sarif.get("runs")
        if not isinstance(runs, list):
            raise ValueError(f"{sarif_file} has no SARIF runs")
        dropped = 0
        for run in runs:
            results = run.get("results")
            if not isinstance(results, list):
                raise ValueError(f"{sarif_file} has a run without results")
            kept = [result for result in results if not is_excluded(result, excludes, message_rules)]
            dropped += len(results) - len(kept)
            run["results"] = kept
            count += len(kept)
        if dropped:
            with sarif_file.open("w", encoding="utf-8") as sink:
                json.dump(sarif, sink)
    return count


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("sarif", type=Path, help="SARIF file or directory produced by CodeQL")
    parser.add_argument(
        "--exclude",
        action="append",
        default=[],
        metavar="PREFIX",
        help="drop results under this repository-relative path prefix (repeatable)",
    )
    parser.add_argument(
        "--exclude-message",
        action="append",
        default=[],
        type=parse_message_rule,
        metavar="RULE=REGEX",
        help="drop RULE's results whose message matches REGEX (repeatable)",
    )
    args = parser.parse_args(argv)
    try:
        count = finding_count(args.sarif, args.exclude, args.exclude_message)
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
