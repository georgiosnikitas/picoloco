"""Tests for tools/check_no_lwip.cmake (run by ctest as `check_no_lwip`)."""

from __future__ import annotations

import os
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[2]
WORK_ROOT = Path(os.environ.get("PICOLOCO_TEST_WORK_DIR", REPO_ROOT / "build" / "check_no_lwip_test"))
CMAKE = os.environ.get("PICOLOCO_CMAKE", "cmake")
SCRIPT = REPO_ROOT / "tools" / "check_no_lwip.cmake"

PLAIN = " .text.mg_mgr_poll 0x10001000 0x40 CMakeFiles/picoloco.dir/third_party/mongoose/mongoose.c.o\n"
# What a Debug firmware's map holds of the cyw43 driver's no-lwIP stub: two
# discarded sections of cyw43_driver.c.
DRIVER = "CMakeFiles/picoloco.dir/sdk/src/rp2_common/pico_cyw43_driver/cyw43_driver.c.o"
STUB = (
    " .rodata.no_lwip_fail.str1.4\n"
    f"                0x00000000       0x20 {DRIVER}\n"
    " .text.no_lwip_fail\n"
    f"                0x00000000        0xc {DRIVER}\n"
)


class CheckNoLwipTest(unittest.TestCase):
    def setUp(self) -> None:
        WORK_ROOT.mkdir(parents=True, exist_ok=True)
        self.work = Path(tempfile.mkdtemp(dir=WORK_ROOT))
        self.addCleanup(shutil.rmtree, self.work)

    def run_script(self, map_file: Path) -> tuple[int, str]:
        result = subprocess.run(
            [CMAKE, f"-DMAP_FILE={map_file}", "-P", str(SCRIPT)],
            capture_output=True,
            text=True,
            check=False,
        )
        # CMake wraps long messages; compare with single spaces.
        return result.returncode, " ".join((result.stdout + result.stderr).split())

    def check(self, text: str) -> tuple[int, str]:
        map_file = self.work / "picoloco.elf.map"
        map_file.write_text(text)
        return self.run_script(map_file)

    def test_a_map_without_lwip_or_mbedtls_passes(self) -> None:
        code, output = self.check(PLAIN)
        self.assertEqual(code, 0, output)

    def test_the_no_lwip_stub_alone_passes(self) -> None:
        code, output = self.check(PLAIN + STUB)
        self.assertEqual(code, 0, output)

    def test_an_lwip_reference_fails(self) -> None:
        code, output = self.check(PLAIN + " .text.lwip_init 0x10002000 0x20 liblwip.a(init.o)\n")
        self.assertNotEqual(code, 0)
        self.assertIn("1 lwIP/mbedTLS reference(s)", output)
        self.assertIn(".text.lwip_init", output)

    def test_an_mbedtls_reference_fails(self) -> None:
        code, output = self.check(PLAIN + " .text.mbedtls_ssl_setup 0x10003000 0x80 libmbedtls.a(ssl_tls.o)\n")
        self.assertNotEqual(code, 0)
        self.assertIn(".text.mbedtls_ssl_setup", output)

    def test_the_stub_does_not_excuse_another_reference_on_its_line(self) -> None:
        code, output = self.check(PLAIN + STUB + " .text.no_lwip_fail 0x10020000 0x10 cyw43_driver/cyw43_lwip.c.obj\n")
        self.assertNotEqual(code, 0)
        self.assertIn("1 lwIP/mbedTLS reference(s)", output)
        self.assertIn("cyw43_lwip.c.obj", output)

    def test_a_missing_map_fails(self) -> None:
        code, output = self.run_script(self.work / "missing.map")
        self.assertNotEqual(code, 0)
        self.assertIn("map file not found", output)


if __name__ == "__main__":
    unittest.main()
