"""Tests for tools/check_codeql_sarif.py."""

from __future__ import annotations

import json
import os
import sys
import tempfile
import unittest
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[2]
WORK_ROOT = Path(os.environ.get("PICOLOCO_TEST_WORK_DIR", REPO_ROOT / "build" / "codeql_sarif_test"))

sys.path.insert(0, str(REPO_ROOT / "tools"))
import check_codeql_sarif  # noqa: E402


class CodeQLSarifTest(unittest.TestCase):
    def setUp(self) -> None:
        WORK_ROOT.mkdir(parents=True, exist_ok=True)
        self.root = Path(tempfile.mkdtemp(dir=WORK_ROOT))
        self.addCleanup(self._remove_worktree)

    def _remove_worktree(self) -> None:
        import shutil

        shutil.rmtree(self.root)

    def write_sarif(self, result_count: int) -> Path:
        path = self.root / "results.sarif"
        path.write_text(
            json.dumps(
                {
                    "version": "2.1.0",
                    "runs": [{"results": [{} for _ in range(result_count)]}],
                }
            ),
            encoding="utf-8",
        )
        return path

    def test_empty_results_pass(self) -> None:
        self.assertEqual(check_codeql_sarif.finding_count(self.write_sarif(0)), 0)

    def test_any_result_is_a_failing_finding(self) -> None:
        self.assertEqual(check_codeql_sarif.finding_count(self.write_sarif(1)), 1)

    def test_missing_sarif_fails_instead_of_skipping_analysis(self) -> None:
        with self.assertRaisesRegex(ValueError, "no SARIF files"):
            check_codeql_sarif.finding_count(self.root / "missing")


if __name__ == "__main__":
    unittest.main()
