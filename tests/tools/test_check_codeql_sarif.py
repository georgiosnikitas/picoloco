"""Tests for tools/check_codeql_sarif.py."""

from __future__ import annotations

import json
import os
import sys
import tempfile
from pathlib import Path
from unittest import TestCase, mock
from unittest import main as run_tests

REPO_ROOT = Path(__file__).resolve().parents[2]
WORK_ROOT = Path(os.environ.get("PICOLOCO_TEST_WORK_DIR", REPO_ROOT / "build" / "codeql_sarif_test"))

sys.path.insert(0, str(REPO_ROOT / "tools"))
import check_codeql_sarif  # noqa: E402


class CodeQLSarifTest(TestCase):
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

    def write_located_sarif(self, *paths: str) -> Path:
        path = self.root / "located.sarif"
        results = [
            {"locations": [{"physicalLocation": {"artifactLocation": {"uri": uri}}}]} for uri in paths
        ]
        path.write_text(json.dumps({"version": "2.1.0", "runs": [{"results": results}]}), encoding="utf-8")
        return path

    def test_excluded_prefixes_are_dropped_from_the_count_and_the_file(self) -> None:
        path = self.write_located_sarif("third_party/mongoose/mongoose.c", "build/_deps/gtest.h", "src/main.cpp")
        count = check_codeql_sarif.finding_count(path, ["third_party/", "build/"])
        self.assertEqual(count, 1)
        kept = json.loads(path.read_text(encoding="utf-8"))["runs"][0]["results"]
        self.assertEqual([check_codeql_sarif.result_path(result) for result in kept], ["src/main.cpp"])

    def test_results_without_a_location_are_never_excluded(self) -> None:
        self.assertEqual(check_codeql_sarif.finding_count(self.write_sarif(2), ["third_party/"]), 2)

    def test_cli_passes_when_only_excluded_findings_remain(self) -> None:
        path = self.write_located_sarif("third_party/mongoose/mongoose.h")
        self.assertEqual(check_codeql_sarif.main([str(path), "--exclude", "third_party/"]), 0)
        self.assertEqual(check_codeql_sarif.main([str(path)]), 0)

    def test_message_rules_drop_only_matching_results_of_that_rule(self) -> None:
        path = self.root / "messages.sarif"
        results = [
            {"ruleId": "cpp/unused-static-function", "message": {"text": "Static function gtest_X_EvalGenerateName_ is unreachable"}},
            {"ruleId": "cpp/unused-static-function", "message": {"text": "Static function helper is unreachable"}},
            {"ruleId": "cpp/other", "message": {"text": "Static function gtest_Y is unreachable"}},
        ]
        path.write_text(json.dumps({"version": "2.1.0", "runs": [{"results": results}]}), encoding="utf-8")
        rule = check_codeql_sarif.parse_message_rule("cpp/unused-static-function=^Static function gtest_")
        self.assertEqual(check_codeql_sarif.finding_count(path, (), [rule]), 2)

    def test_malformed_message_rules_are_rejected(self) -> None:
        for value in ("no-separator", "=regex", "rule=", "rule=("):
            with self.subTest(value=value), self.assertRaises(SystemExit), mock.patch("sys.stderr"):
                check_codeql_sarif.main(["unused.sarif", "--exclude-message", value])

    def test_missing_sarif_fails_instead_of_skipping_analysis(self) -> None:
        with self.assertRaisesRegex(ValueError, "no SARIF files"):
            check_codeql_sarif.finding_count(self.root / "missing")


if __name__ == "__main__":
    run_tests()
