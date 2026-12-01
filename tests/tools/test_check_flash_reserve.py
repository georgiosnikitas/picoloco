"""Tests for tools/check_flash_reserve.cmake (run by ctest as `check_flash_reserve`)."""

from __future__ import annotations

import os
import shutil
import stat
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[2]
WORK_ROOT = Path(os.environ.get("PICOLOCO_TEST_WORK_DIR", REPO_ROOT / "build" / "check_flash_reserve_test"))
CMAKE = os.environ.get("PICOLOCO_CMAKE", "cmake")
SCRIPT = REPO_ROOT / "tools" / "check_flash_reserve.cmake"

HEADER = "  Type           Offset   VirtAddr   PhysAddr   FileSiz MemSiz  Flg Align\n"
CODE = "0x001000 0x10000000 0x10000000 0x01000 0x01000 R E 0x1000"


class CheckFlashReserveTest(unittest.TestCase):
    def setUp(self) -> None:
        WORK_ROOT.mkdir(parents=True, exist_ok=True)
        self.work = Path(tempfile.mkdtemp(dir=WORK_ROOT))
        self.addCleanup(shutil.rmtree, self.work)
        # Stands in for readelf: prints the program headers stored in the "ELF" file.
        self.readelf = self.work / "readelf"
        self.readelf.write_text(f"#!{sys.executable}\nimport sys\nsys.stdout.write(open(sys.argv[-1]).read())\n")
        self.readelf.chmod(self.readelf.stat().st_mode | stat.S_IXUSR)

    def check(self, *segments: str) -> tuple[int, str]:
        elf = self.work / "picoloco.elf"
        elf.write_text(HEADER + "".join(f"  LOAD           {segment}\n" for segment in segments))
        result = subprocess.run(
            [CMAKE, f"-DELF_FILE={elf}", f"-DREADELF={self.readelf}", "-P", str(SCRIPT)],
            capture_output=True,
            text=True,
            check=False,
        )
        # CMake wraps long messages; compare with single spaces.
        return result.returncode, " ".join((result.stdout + result.stderr).split())

    def test_image_below_the_reserve_passes(self) -> None:
        code, output = self.check(
            "0x001000 0x10000000 0x10000000 0x61e4c 0x61e4c R E 0x1000",
            "0x063120 0x20000120 0x10061e4c 0x01d58 0x01d58 R E 0x1000",
            "0x001000 0x20000000 0x20000000 0x00000 0x00120 RW  0x1000",
        )
        self.assertEqual(code, 0, output)
        self.assertIn("the flash image ends at 0x10063ba4", output)

    def test_segment_ending_at_the_reserve_passes(self) -> None:
        code, output = self.check("0x001000 0x10000000 0x10000000 0x3fd000 0x3fd000 R E 0x1000")
        self.assertEqual(code, 0, output)
        self.assertIn("the flash image ends at 0x103fd000, clear of the config sectors at 0x103FD000", output)

    def test_segment_crossing_into_the_reserve_fails(self) -> None:
        code, output = self.check("0x001000 0x10000000 0x10000000 0x3fd001 0x3fd001 R E 0x1000")
        self.assertNotEqual(code, 0)
        self.assertIn(
            "the LOAD segment at 0x10000000 (0x3fd001 bytes) ends at 0x103fd001, "
            "past the reserved config sectors at 0x103FD000",
            output,
        )

    def test_ram_data_loaded_from_the_reserve_fails(self) -> None:
        code, output = self.check(CODE, "0x063120 0x20000120 0x103fcf00 0x00200 0x00200 RW  0x1000")
        self.assertNotEqual(code, 0)
        self.assertIn("the LOAD segment at 0x103fcf00", output)

    def test_empty_segments_are_ignored(self) -> None:
        code, output = self.check(CODE, "0x000e78 0x20001e78 0x103fe000 0x00000 0x03c8c RW  0x1000")
        self.assertEqual(code, 0, output)

    def test_image_without_a_flash_segment_fails(self) -> None:
        code, output = self.check("0x001000 0x20000000 0x20000000 0x01000 0x01000 RW  0x1000")
        self.assertNotEqual(code, 0)
        self.assertIn("loads into flash", output)


if __name__ == "__main__":
    unittest.main()
