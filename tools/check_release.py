#!/usr/bin/env python3
"""Verify that a release tag is the tested commit and history is source-only."""

from __future__ import annotations

import argparse
import re
import subprocess
import sys
from pathlib import Path
from urllib.parse import quote

PROHIBITED_PATH = re.compile(
    r"(?:\.(?:uf2|elf|bin|hex)$)|(?:^|/)(?:config\.local|picoloco_config\.h)$",
    re.IGNORECASE,
)


def _git_output(root: Path, *args: str) -> bytes:
    result = subprocess.run(
        ["git", *args],
        cwd=root,
        check=True,
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
    )
    return result.stdout


def find_prohibited_paths(root: Path) -> list[str]:
    """Return prohibited paths in the index or any reachable commit."""
    indexed = _git_output(root, "ls-files", "-z", "--cached")
    history = _git_output(
        root,
        "log",
        "--all",
        "--full-history",
        "--no-renames",
        "--diff-merges=separate",
        "--format=",
        "--name-only",
        "-z",
    )
    candidates = indexed.split(b"\0") + history.split(b"\0")
    paths = {
        path.decode("utf-8", errors="surrogateescape")
        for path in candidates
        if path and PROHIBITED_PATH.search(path.decode("utf-8", errors="surrogateescape"))
    }
    return sorted(paths)


def commit_for_tag(root: Path, tag: str) -> str:
    """Resolve a tag (including annotated tags) to its commit."""
    ref = f"refs/tags/{tag}^{{commit}}"
    return _git_output(root, "rev-parse", "--verify", "--end-of-options", ref).decode().strip()


def check_tag(root: Path, tag: str, expected_commit: str) -> bool:
    try:
        actual_commit = commit_for_tag(root, tag)
    except subprocess.CalledProcessError:
        print(f"release: tag {tag} is missing or does not resolve to a commit", file=sys.stderr)
        return False
    if actual_commit != expected_commit:
        print(
            f"release: tag {tag} points to {actual_commit}, not the verified commit {expected_commit}",
            file=sys.stderr,
        )
        return False
    return True


def check_no_existing_release(tag: str) -> bool:
    result = subprocess.run(
        ["gh", "release", "view", tag],
        check=False,
        stdout=subprocess.DEVNULL,
        stderr=subprocess.PIPE,
        text=True,
    )
    if result.returncode == 0:
        print(f"release: release {tag} already exists; refusing to treat it as gated", file=sys.stderr)
        return False
    diagnostic = result.stderr.lower()
    release_path = f"/releases/tags/{quote(tag, safe='')}".lower()
    if "release not found" in diagnostic or (
        "http 404: not found" in diagnostic and release_path in diagnostic
    ):
        return True
    print(f"release: could not check whether release {tag} exists: {result.stderr.strip()}", file=sys.stderr)
    return False


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    subparsers = parser.add_subparsers(dest="check", required=True)
    history_parser = subparsers.add_parser("history", help="reject prohibited files in reachable history")
    history_parser.add_argument("--root", type=Path, default=Path.cwd())
    tag_parser = subparsers.add_parser("tag", help="require the tag to point to a verified commit")
    tag_parser.add_argument("--root", type=Path, default=Path.cwd())
    tag_parser.add_argument("--tag", required=True)
    tag_parser.add_argument("--expected-commit", required=True)
    release_parser = subparsers.add_parser("new-release", help="fail if a GitHub release already exists")
    release_parser.add_argument("--tag", required=True)
    args = parser.parse_args(argv)

    if args.check == "tag":
        return 0 if check_tag(args.root, args.tag, args.expected_commit) else 1
    if args.check == "new-release":
        try:
            return 0 if check_no_existing_release(args.tag) else 1
        except OSError as error:
            print(f"release: could not run gh to check release {args.tag}: {error}", file=sys.stderr)
            return 2

    try:
        prohibited = find_prohibited_paths(args.root)
    except (OSError, subprocess.CalledProcessError) as error:
        print(f"release: could not inspect git history: {error}", file=sys.stderr)
        return 2
    if prohibited:
        print("release: prohibited firmware or credential paths are present:", file=sys.stderr)
        for path in prohibited:
            print(f"  {path}", file=sys.stderr)
        return 1
    print("release: no prohibited firmware or credential paths in reachable history")
    return 0


if __name__ == "__main__":
    sys.exit(main())
