"""Tests for tools/gen_config.py (run by ctest as `gen_config`)."""

from __future__ import annotations

import contextlib
import hashlib
import io
import os
import re
import shutil
import stat
import subprocess
import sys
import tempfile
from pathlib import Path
from unittest import TestCase, mock
from unittest import main as run_tests

REPO_ROOT = Path(__file__).resolve().parents[2]
GEN_CONFIG = REPO_ROOT / "tools" / "gen_config.py"
WORK_ROOT = Path(os.environ.get("PICOLOCO_TEST_WORK_DIR", REPO_ROOT / "build" / "gen_config_test"))

sys.path.insert(0, str(GEN_CONFIG.parent))
import gen_config  # noqa: E402

# A recognizable placeholder that the generator must never echo or leak.
CANARY = "sup3r-s3cret-v4lue"


class GenConfigTest(TestCase):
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
        self.assertNotIn(CANARY, result.stderr)
        self.assertNotIn(CANARY, result.stdout)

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
        result = self.run_gen(f"WIFI_SSID=ok\nFOO={CANARY}\n".encode())
        self.assert_rejected(result, "unknown key FOO", "line 2")

    def test_over_capacity_names_key_and_limit(self) -> None:
        result = self.run_gen(f"WIFI_SSID={CANARY * 2}\n".encode())
        self.assert_rejected(result, "WIFI_SSID", "32")

    def test_value_at_capacity_is_accepted(self) -> None:
        result = self.run_gen(b"WIFI_SSID=" + b"x" * 32 + b"\n")
        self.assertEqual(result.returncode, 0, result.stderr)

    def test_capacity_counts_utf8_bytes(self) -> None:
        result = self.run_gen("WIFI_SSID=".encode() + "é".encode() * 17 + b"\n")
        self.assert_rejected(result, "WIFI_SSID", "32")

    def test_malformed_line_reports_line_number_only(self) -> None:
        result = self.run_gen(f"# comment\n\n{CANARY}\n".encode())
        self.assert_rejected(result, "line 3")

    def test_duplicate_key_is_rejected(self) -> None:
        result = self.run_gen(f"WIFI_SSID=a\nWIFI_SSID={CANARY}\n".encode())
        self.assert_rejected(result, "duplicate key WIFI_SSID", "line 2")

    def test_error_does_not_replace_existing_header(self) -> None:
        self.assertEqual(self.run_gen(b"WIFI_SSID=ok\n").returncode, 0)
        before = self.output.read_bytes()
        result = self.run_gen(f"FOO={CANARY}\n".encode())
        self.assertNotEqual(result.returncode, 0)
        self.assertNotIn(CANARY, result.stderr)
        self.assertEqual(self.output.read_bytes(), before)

    def test_unchanged_output_is_left_untouched(self) -> None:
        config = f"WIFI_SSID=ssid\nSPOTIFY_REFRESH_TOKEN={CANARY}\n".encode()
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
        fragment = CANARY[:6]
        result = self.run_gen(f"WIFI_SSID=ok\n{fragment}={CANARY}\n".encode())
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

    def header_generation(self) -> bytes:
        match = re.search(r"kConfigGeneration\[32\] = \{([^}]*)\};", self.output.read_text())
        self.assertIsNotNone(match)
        return bytes(int(token, 16) for token in re.findall(r"0x([0-9a-f]{2})", match.group(1)))

    def test_header_carries_generation_of_parsed_values(self) -> None:
        config = b"WIFI_SSID=ssid\nWIFI_PASSWORD=pw\nSPOTIFY_CLIENT_ID=id\nSPOTIFY_REFRESH_TOKEN=tok\n"
        self.assertEqual(self.run_gen(config).returncode, 0)
        values = {"WIFI_SSID": b"ssid", "WIFI_PASSWORD": b"pw", "SPOTIFY_CLIENT_ID": b"id",
                  "SPOTIFY_REFRESH_TOKEN": b"tok"}
        expected = hashlib.sha256(
            b"".join(len(v).to_bytes(4, "big") + v for v in values.values())).digest()
        self.assertEqual(self.header_generation(), expected)

    def test_missing_config_generation_is_stable(self) -> None:
        self.assertEqual(self.run_gen(None).returncode, 0)
        self.assertEqual(self.header_generation(), hashlib.sha256(bytes(16)).digest())

    def test_formatting_comments_and_key_order_do_not_change_generation(self) -> None:
        self.assertEqual(self.run_gen(b"WIFI_SSID=a\nWIFI_PASSWORD=b\n").returncode, 0)
        before = self.output.read_bytes()
        self.assertEqual(self.run_gen(b"# c\n\n  WIFI_PASSWORD = b \nWIFI_SSID=a\n").returncode, 0)
        self.assertEqual(self.output.read_bytes(), before)

    def test_each_value_change_changes_generation(self) -> None:
        base = {key: b"value" for key in gen_config.KEYS}
        generations = {gen_config.config_generation(base)}
        for key in gen_config.KEYS:
            changed = dict(base, **{key: b"valuf"})
            generations.add(gen_config.config_generation(changed))
        self.assertEqual(len(generations), len(gen_config.KEYS) + 1)

    def test_boundary_shift_changes_generation(self) -> None:
        empty = {key: b"" for key in gen_config.KEYS}
        first = dict(empty, WIFI_SSID=b"ab", WIFI_PASSWORD=b"c")
        second = dict(empty, WIFI_SSID=b"a", WIFI_PASSWORD=b"bc")
        self.assertNotEqual(gen_config.config_generation(first), gen_config.config_generation(second))

    def test_header_is_owner_only(self) -> None:
        self.assertEqual(self.run_gen(f"SPOTIFY_REFRESH_TOKEN={CANARY}\n".encode()).returncode, 0)
        self.assertEqual(stat.S_IMODE(self.output.stat().st_mode), 0o600)

    def test_write_failure_is_reported_and_keeps_header(self) -> None:
        self.assertEqual(self.run_gen(b"WIFI_SSID=ok\n").returncode, 0)
        before = self.output.read_bytes()
        self.config.write_bytes(f"WIFI_SSID={CANARY}\n".encode())
        stderr = io.StringIO()
        with mock.patch.object(gen_config.os, "replace", side_effect=PermissionError(13, "Permission denied")), \
                contextlib.redirect_stderr(stderr):
            code = gen_config.main(["--config", str(self.config), "--output", str(self.output)])
        self.assertEqual(code, 1)
        self.assertIn("cannot write", stderr.getvalue())
        self.assertNotIn(CANARY, stderr.getvalue())
        self.assertEqual(self.output.read_bytes(), before)
        self.assertEqual(sorted(p.name for p in self.output.parent.iterdir()), ["picoloco_config.h"])


if __name__ == "__main__":
    run_tests()
