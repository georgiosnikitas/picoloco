"""Tests for tools/check_release.py."""

from __future__ import annotations

import os
import subprocess
import sys
import tempfile
from pathlib import Path
from unittest import TestCase, mock
from unittest import main as run_tests

REPO_ROOT = Path(__file__).resolve().parents[2]
WORK_ROOT = Path(os.environ.get("PICOLOCO_TEST_WORK_DIR", REPO_ROOT / "build" / "release_guard_test"))

sys.path.insert(0, str(REPO_ROOT / "tools"))
import check_release  # noqa: E402


class ReleaseGuardTest(TestCase):
    def setUp(self) -> None:
        WORK_ROOT.mkdir(parents=True, exist_ok=True)
        self.root = Path(tempfile.mkdtemp(dir=WORK_ROOT))
        self.git("init", "--initial-branch=main")
        self.git("config", "user.name", "Release guard test")
        self.git("config", "user.email", "release-guard@example.invalid")
        (self.root / "README.md").write_text("source\n", encoding="utf-8")
        self.git("add", "README.md")
        self.git("commit", "-m", "initial")
        self.addCleanup(self._remove_worktree)

    def _remove_worktree(self) -> None:
        import shutil

        shutil.rmtree(self.root)

    def git(self, *args: str) -> str:
        result = subprocess.run(
            ["git", *args],
            cwd=self.root,
            check=True,
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            text=True,
        )
        return result.stdout.strip()

    def test_finds_a_prohibited_file_introduced_by_a_merge(self) -> None:
        self.git("switch", "-c", "credential-branch")
        (self.root / "nested").mkdir()
        (self.root / "nested" / "picoloco_config.h").write_text("secret\n", encoding="utf-8")
        self.git("add", "nested/picoloco_config.h")
        self.git("commit", "-m", "add prohibited file")
        self.git("switch", "main")
        (self.root / "README.md").write_text("parallel edit\n", encoding="utf-8")
        self.git("commit", "-am", "parallel edit")
        self.git("merge", "--no-ff", "credential-branch", "-m", "merge branch")

        self.assertEqual(check_release.find_prohibited_paths(self.root), ["nested/picoloco_config.h"])

    def test_resolves_annotated_tag_and_rejects_a_moved_tag(self) -> None:
        verified = self.git("rev-parse", "HEAD")
        self.git("tag", "-a", "v1.0.0", "-m", "release")
        self.assertEqual(check_release.commit_for_tag(self.root, "v1.0.0"), verified)
        self.assertTrue(check_release.check_tag(self.root, "v1.0.0", verified))

        (self.root / "README.md").write_text("changed\n", encoding="utf-8")
        self.git("commit", "-am", "move tag")
        self.git("tag", "-f", "v1.0.0")
        self.assertFalse(check_release.check_tag(self.root, "v1.0.0", verified))

    def test_fails_when_the_tag_does_not_exist(self) -> None:
        self.assertFalse(check_release.check_tag(self.root, "v-missing", "0" * 40))

    def test_existing_github_release_is_not_treated_as_gated(self) -> None:
        response = subprocess.CompletedProcess(["gh"], 0, stdout="", stderr="")
        with mock.patch.object(check_release.subprocess, "run", return_value=response):
            self.assertFalse(check_release.check_no_existing_release("v1.0.0"))

    def test_absent_github_release_is_distinguished_from_api_errors(self) -> None:
        response = subprocess.CompletedProcess(
            ["gh"],
            1,
            stdout="",
            stderr="HTTP 404: Not Found (https://api.github.com/repos/owner/repo/releases/tags/v1.0.0)",
        )
        with mock.patch.object(check_release.subprocess, "run", return_value=response):
            self.assertTrue(check_release.check_no_existing_release("v1.0.0"))

        response = subprocess.CompletedProcess(["gh"], 1, stdout="", stderr="API unavailable")
        with mock.patch.object(check_release.subprocess, "run", return_value=response):
            self.assertFalse(check_release.check_no_existing_release("v1.0.0"))

    def test_repository_not_found_is_not_treated_as_an_absent_release(self) -> None:
        response = subprocess.CompletedProcess(
            ["gh"],
            1,
            stdout="",
            stderr="HTTP 404: Not Found (https://api.github.com/repos/owner/missing)",
        )
        with mock.patch.object(check_release.subprocess, "run", return_value=response):
            self.assertFalse(check_release.check_no_existing_release("v1.0.0"))


if __name__ == "__main__":
    run_tests()
