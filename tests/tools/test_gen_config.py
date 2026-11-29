"""Tests for tools/gen_config.py (run by ctest as `gen_config`)."""

from __future__ import annotations

import os
import re
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[2]
GEN_CONFIG = REPO_ROOT / "tools" / "gen_config.py"
WORK_ROOT = Path(os.environ.get("PICOLOCO_TEST_WORK_DIR", REPO_ROOT / "build" / "gen_config_test"))

sys.path.insert(0, str(GEN_CONFIG.parent))
import gen_config  # noqa: E402

SECRET = "sup3r-s3cret-v4lue"


class GenConfigTest(unittest.TestCase):
    def setUp(self) -> None:
        WORK_ROOT.mkdir(parents=True, exist_ok=True)
        self.work = Path(tempfile.mkdtemp(dir=WORK_ROOT))
        self.addCleanup(shutil.rmtree, self.work)
        self.config = self.work / "config.local"
        self.output = self.work / "generated" / "picoloco_config.h"

    def run_gen(self, config: bytes | None) -> subprocess.CompletedProcess[str]:
        if config is not None:
            self.config.write_bytes(config)
        return subprocess.run(
            [sys.executable, str(GEN_CONFIG), "--config", str(self.config), "--output", str(self.output)],
            capture_output=True,
            text=True,
            check=False,
        )

    def assert_rejected(self, result: subprocess.CompletedProcess[str], *fragments: str) -> None:
        self.assertNotEqual(result.returncode, 0)
        self.assertFalse(self.output.exists(), "no header may be written on error")
        for fragment in fragments:
            self.assertIn(fragment, result.stderr)
        self.assertNotIn(SECRET, result.stderr)
        self.assertNotIn(SECRET, result.stdout)

    def test_missing_config_writes_empty_values(self) -> None:
        result = self.run_gen(None)
        self.assertEqual(result.returncode, 0, result.stderr)
        header = self.output.read_text()
        for name in ("kWifiSsid", "kWifiPassword", "kSpotifyClientId", "kSpotifyRefreshToken"):
            self.assertIn(f"inline constexpr char {name}[] =\n    \"\";", header)

    def test_values_are_octal_escaped(self) -> None:
        result = self.run_gen(b"WIFI_SSID = Home\n")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn('kWifiSsid[] =\n    "\\110\\157\\155\\145";', self.output.read_text())

    def test_unknown_key_is_named_without_value(self) -> None:
        result = self.run_gen(f"WIFI_SSID=ok\nFOO={SECRET}\n".encode())
        self.assert_rejected(result, "unknown key FOO", "line 2")

    def test_over_capacity_names_key_and_limit(self) -> None:
        result = self.run_gen(f"WIFI_SSID={SECRET * 2}\n".encode())
        self.assert_rejected(result, "WIFI_SSID", "32")

    def test_value_at_capacity_is_accepted(self) -> None:
        result = self.run_gen(b"WIFI_SSID=" + b"x" * 32 + b"\n")
        self.assertEqual(result.returncode, 0, result.stderr)

    def test_capacity_counts_utf8_bytes(self) -> None:
        result = self.run_gen("WIFI_SSID=".encode() + "é".encode() * 17 + b"\n")
        self.assert_rejected(result, "WIFI_SSID", "32")

    def test_malformed_line_reports_line_number_only(self) -> None:
        result = self.run_gen(f"# comment\n\n{SECRET}\n".encode())
        self.assert_rejected(result, "line 3")

    def test_duplicate_key_is_rejected(self) -> None:
        result = self.run_gen(f"WIFI_SSID=a\nWIFI_SSID={SECRET}\n".encode())
        self.assert_rejected(result, "duplicate key WIFI_SSID", "line 2")

    def test_error_does_not_replace_existing_header(self) -> None:
        self.assertEqual(self.run_gen(b"WIFI_SSID=ok\n").returncode, 0)
        before = self.output.read_bytes()
        result = self.run_gen(f"FOO={SECRET}\n".encode())
        self.assertNotEqual(result.returncode, 0)
        self.assertNotIn(SECRET, result.stderr)
        self.assertEqual(self.output.read_bytes(), before)

    def test_unchanged_output_is_left_untouched(self) -> None:
        config = f"WIFI_SSID=ssid\nSPOTIFY_REFRESH_TOKEN={SECRET}\n".encode()
        self.assertEqual(self.run_gen(config).returncode, 0)
        past = 1_000_000_000
        os.utime(self.output, (past, past))
        before = self.output.stat()
        self.assertEqual(self.run_gen(config).returncode, 0)
        after = self.output.stat()
        self.assertEqual(after.st_mtime, before.st_mtime)
        self.assertEqual(after.st_ino, before.st_ino)
        self.assertEqual(sorted(p.name for p in self.output.parent.iterdir()), ["picoloco_config.h"])

    def test_changed_config_rewrites_output(self) -> None:
        self.assertEqual(self.run_gen(b"WIFI_SSID=one\n").returncode, 0)
        before = self.output.read_bytes()
        self.assertEqual(self.run_gen(b"WIFI_SSID=two\n").returncode, 0)
        self.assertNotEqual(self.output.read_bytes(), before)

    def test_non_key_text_before_equals_is_not_echoed(self) -> None:
        fragment = SECRET[:6]
        result = self.run_gen(f"WIFI_SSID=ok\n{fragment}={SECRET}\n".encode())
        self.assert_rejected(result, "line 2", "invalid key")
        self.assertNotIn(fragment, result.stderr)
        self.assertNotIn(fragment, result.stdout)

    def test_capacities_match_core_and_are_enforced_per_key(self) -> None:
        header = (REPO_ROOT / "src" / "core" / "provisioned_config.hpp").read_text()
        core = {
            name: int(value)
            for name, value in re.findall(r"k(\w+)Capacity = (\d+);", header)
        }
        expected = {
            "WIFI_SSID": core["WifiSsid"],
            "WIFI_PASSWORD": core["WifiPassword"],
            "SPOTIFY_CLIENT_ID": core["ClientId"],
            "SPOTIFY_REFRESH_TOKEN": core["RefreshToken"],
        }
        self.assertEqual({key: limit for key, (_, limit) in gen_config.KEYS.items()}, expected)
        for key, limit in expected.items():
            with self.subTest(key=key):
                accepted = self.run_gen(f"{key}={'x' * limit}\n".encode())
                self.assertEqual(accepted.returncode, 0, accepted.stderr)
                self.output.unlink()
                self.assert_rejected(self.run_gen(f"{key}={'x' * (limit + 1)}\n".encode()), key, str(limit))


if __name__ == "__main__":
    unittest.main()
