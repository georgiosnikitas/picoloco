"""Tests for tools/check_web_console_registration.py."""

from __future__ import annotations

import sys
import unittest
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO_ROOT / "tools"))
import check_web_console_registration  # noqa: E402


class WebConsoleRegistrationTest(unittest.TestCase):
    def test_registered_browser_suite_passes(self) -> None:
        self.assertTrue(check_web_console_registration.has_web_console_test(
            {"tests": [{"name": "flash"}, {"name": "web_console"}]}))

    def test_missing_browser_suite_fails(self) -> None:
        self.assertFalse(check_web_console_registration.has_web_console_test(
            {"tests": [{"name": "flash"}]}))

    def test_malformed_listing_fails(self) -> None:
        with self.assertRaisesRegex(ValueError, "no tests list"):
            check_web_console_registration.has_web_console_test({})


if __name__ == "__main__":
    unittest.main()
