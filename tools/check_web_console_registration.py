#!/usr/bin/env python3
"""Require CTest's JSON test listing to contain the browser-console suite."""

from __future__ import annotations

import json
import sys
from typing import TextIO


def has_web_console_test(listing: dict[str, object]) -> bool:
    tests = listing.get("tests")
    if not isinstance(tests, list):
        raise ValueError("CTest JSON has no tests list")
    return any(isinstance(test, dict) and test.get("name") == "web_console" for test in tests)


def main(source: TextIO = sys.stdin) -> int:
    try:
        listing = json.load(source)
        if not isinstance(listing, dict):
            raise ValueError("CTest JSON root is not an object")
        if not has_web_console_test(listing):
            print("release: CTest did not register the required web_console suite", file=sys.stderr)
            return 1
    except (json.JSONDecodeError, ValueError) as error:
        print(f"release: invalid CTest test listing: {error}", file=sys.stderr)
        return 2
    print("release: web_console is registered")
    return 0


if __name__ == "__main__":
    sys.exit(main())
