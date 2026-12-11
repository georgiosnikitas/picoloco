"""Tests for release workflow gating invariants."""

from __future__ import annotations

import re
import unittest
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[2]


class ReleaseWorkflowTest(unittest.TestCase):
    def test_release_job_waits_for_build_and_codeql(self) -> None:
        workflow = (REPO_ROOT / ".github" / "workflows" / "release.yml").read_text(
            encoding="utf-8"
        )
        jobs_start = workflow.index("\njobs:\n") + len("\njobs:\n")
        jobs = workflow[jobs_start:]
        release_job = re.search(
            r"(?ms)^  release:\n(.*?)(?=^  [A-Za-z0-9_-]+:\n|\Z)",
            jobs,
        )
        self.assertIsNotNone(release_job, "release job must be declared")
        needs = re.search(r"(?m)^    needs:\s*\[([^\]]+)\]\s*$", release_job.group(1))
        self.assertIsNotNone(needs, "release job must declare its required jobs")
        dependencies = {item.strip() for item in needs.group(1).split(",")}
        self.assertLessEqual({"verify", "codeql"}, dependencies)


if __name__ == "__main__":
    unittest.main()
