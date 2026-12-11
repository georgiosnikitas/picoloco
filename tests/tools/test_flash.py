"""Tests for tools/flash.py (run by ctest as `flash`)."""

from __future__ import annotations

import contextlib
import io
import os
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path
from unittest import TestCase, mock
from unittest import main as run_tests

REPO_ROOT = Path(__file__).resolve().parents[2]
WORK_ROOT = Path(os.environ.get("PICOLOCO_TEST_WORK_DIR", REPO_ROOT / "build" / "flash_test"))

sys.path.insert(0, str(REPO_ROOT / "tools"))
import flash  # noqa: E402


class FlashTest(TestCase):
    def setUp(self) -> None:
        WORK_ROOT.mkdir(parents=True, exist_ok=True)
        self.root = Path(tempfile.mkdtemp(dir=WORK_ROOT))
        self.addCleanup(shutil.rmtree, self.root)
        self.sdk = self.root / "pico-sdk"
        self.repo = self.root / "repo"
        self.cmake = self.touch(self.sdk / "cmake" / flash.CMAKE_VERSION / "bin" / f"cmake{flash._EXE}")
        self.picotool = self.touch(
            self.sdk / "picotool" / flash.PICOTOOL_VERSION / "picotool" / f"picotool{flash._EXE}")
        self.calls: list[list[str]] = []
        self.failing: str | None = None
        for patch in (
            mock.patch.object(flash, "PICO_SDK_HOME", self.sdk),
            mock.patch.object(flash, "REPO_ROOT", self.repo),
            mock.patch.object(flash.shutil, "which", return_value=None),
            mock.patch.object(flash.subprocess, "run", side_effect=self.fake_run),
        ):
            patch.start()
            self.addCleanup(patch.stop)

    @staticmethod
    def touch(path: Path) -> Path:
        path.parent.mkdir(parents=True, exist_ok=True)
        path.touch()
        return path

    def fake_run(self, command: list[str], **_: object) -> subprocess.CompletedProcess[str]:
        self.calls.append(command)
        if command[1:3] == ["--build", "--preset"]:
            self.touch(self.repo / "build" / command[3] / "picoloco.uf2")
        failed = self.failing is not None and self.failing in command
        return subprocess.CompletedProcess(command, 2 if failed else 0)

    def run_flash(self, *args: str) -> tuple[int, str]:
        stderr = io.StringIO()
        with contextlib.redirect_stderr(stderr), contextlib.redirect_stdout(io.StringIO()):
            code = flash.main(list(args))
        return code, stderr.getvalue()

    def test_builds_the_release_preset_then_loads_and_starts_it(self) -> None:
        self.assertEqual(self.run_flash(), (0, ""))
        uf2 = str(self.repo / "build" / "pico2_w" / "picoloco.uf2")
        self.assertEqual(self.calls, [
            [str(self.cmake), "--preset", "pico2_w"],
            [str(self.cmake), "--build", "--preset", "pico2_w"],
            [str(self.picotool), "load", "-f", "-x", uf2],
        ])

    def test_debug_uses_the_debug_preset(self) -> None:
        self.assertEqual(self.run_flash("--debug")[0], 0)
        self.assertEqual([c[-1] for c in self.calls[:2]], ["pico2_w_debug", "pico2_w_debug"])
        self.assertTrue(self.calls[2][-1].endswith(str(Path("pico2_w_debug") / "picoloco.uf2")))

    def test_failed_build_never_flashes(self) -> None:
        self.failing = "--build"
        code, stderr = self.run_flash()
        self.assertEqual(code, 1)
        self.assertIn("exited with 2", stderr)
        self.assertNotIn(str(self.picotool), [c[0] for c in self.calls])

    def test_no_build_without_a_uf2_flashes_nothing(self) -> None:
        code, stderr = self.run_flash("--no-build")
        self.assertEqual(code, 1)
        self.assertIn("no firmware at", stderr)
        self.assertEqual(self.calls, [])

    def test_missing_picotool_stops_before_building(self) -> None:
        self.picotool.unlink()
        code, stderr = self.run_flash()
        self.assertEqual(code, 1)
        self.assertIn("picotool not found", stderr)
        self.assertEqual(self.calls, [])

    def test_picotool_failure_is_reported(self) -> None:
        self.failing = "load"
        code, stderr = self.run_flash()
        self.assertEqual(code, 1)
        self.assertIn("picotool", stderr)

    def test_explicit_relative_tool_paths_resolve_from_the_callers_directory(self) -> None:
        caller = self.root / "caller"
        cmake = self.touch(caller / "tools" / "cmake")
        picotool = self.touch(caller / "tools" / "picotool")
        original_directory = Path.cwd()
        try:
            os.chdir(caller)
            self.assertEqual(
                self.run_flash("--cmake", "tools/cmake", "--picotool", "tools/picotool"),
                (0, ""),
            )
        finally:
            os.chdir(original_directory)

        self.assertEqual(self.calls[0][0], str(cmake.resolve()))
        self.assertEqual(self.calls[1][0], str(cmake.resolve()))
        self.assertEqual(self.calls[2][0], str(picotool.resolve()))

    def test_tool_launch_error_is_reported_and_stops_before_flashing(self) -> None:
        original_run = flash.subprocess.run

        def fail_cmake_launch(command: list[str], **kwargs: object) -> subprocess.CompletedProcess[str]:
            if command[0] == str(self.cmake):
                raise PermissionError("permission denied")
            return original_run(command, **kwargs)

        with mock.patch.object(flash.subprocess, "run", side_effect=fail_cmake_launch):
            code, stderr = self.run_flash()

        self.assertEqual(code, 1)
        self.assertIn("could not launch cmake", stderr)
        self.assertNotIn(str(self.picotool), [command[0] for command in self.calls])


if __name__ == "__main__":
    run_tests()
