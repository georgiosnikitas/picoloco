"""Tests for certs/roots.pem and tools/gen_roots.py (run by ctest as `tls_trust`)."""

from __future__ import annotations

import base64
import hashlib
import os
import re
import shutil
import ssl
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[2]
ROOTS_PEM = REPO_ROOT / "certs" / "roots.pem"
GEN_ROOTS = REPO_ROOT / "tools" / "gen_roots.py"
WORK_ROOT = Path(os.environ.get("PICOLOCO_TEST_WORK_DIR", REPO_ROOT / "build" / "tls_trust_test"))

# SHA-256 fingerprints of the DER encodings (AD-7).
DIGICERT_GLOBAL_ROOT_G2 = "cb3ccbb76031e5e0138f8dd39a23f9de47ffc35e43c1144cea27d46a5ab1cb5f"
STARFIELD_ROOT_G2 = "2ce1cb0bf9d2f9e102993fbe215152c3b2dd0cabde1c68e5319b839154dbb7f5"

KEY_BODY = "RkFLRS1LRVktTUFURVJJQUwtRk9SLVRFU1RTLU9OTFk="
FAKE_KEY = f"-----BEGIN PRIVATE KEY-----\n{KEY_BODY}\n-----END PRIVATE KEY-----\n"

# Assigning skip_verification anything but false; comparisons do not count.
SKIP_VERIFICATION_RE = re.compile(r"\bskip_verification\s*=(?!=)(?!\s*false\b)")


def certificate_ders(pem: str) -> list[bytes]:
    blocks = re.findall(r"-----BEGIN CERTIFICATE-----\n(.*?)-----END CERTIFICATE-----", pem, re.S)
    return [base64.b64decode("".join(block.split())) for block in blocks]


class TrustBundleTest(unittest.TestCase):
    def test_bundle_holds_exactly_the_two_roots(self) -> None:
        text = ROOTS_PEM.read_text(encoding="ascii")
        fingerprints = sorted(hashlib.sha256(der).hexdigest() for der in certificate_ders(text))
        self.assertEqual(fingerprints, sorted([DIGICERT_GLOBAL_ROOT_G2, STARFIELD_ROOT_G2]))
        self.assertEqual(text.count("-----BEGIN "), 2)
        for fingerprint in fingerprints:
            self.assertIn(f"# SHA-256 (DER): {fingerprint.upper()}\n", text)

    def test_no_source_sets_skip_verification(self) -> None:
        for line in ("opts.skip_verification = true;", "o.skip_verification=1;", ".skip_verification = x,"):
            self.assertRegex(line, SKIP_VERIFICATION_RE)
        for line in ("opts.skip_verification = false;", "if (o.skip_verification == true)", "// skip_verification"):
            self.assertNotRegex(line, SKIP_VERIFICATION_RE)
        offenders = [
            f"{path.relative_to(REPO_ROOT)}:{number}"
            for path in sorted((REPO_ROOT / "src").rglob("*"))
            if path.is_file()
            for number, line in enumerate(path.read_text(encoding="utf-8").splitlines(), start=1)
            if SKIP_VERIFICATION_RE.search(line)
        ]
        self.assertEqual(offenders, [])


class GenRootsTest(unittest.TestCase):
    def setUp(self) -> None:
        WORK_ROOT.mkdir(parents=True, exist_ok=True)
        self.work = Path(tempfile.mkdtemp(dir=WORK_ROOT))
        self.addCleanup(shutil.rmtree, self.work)
        self.pem = self.work / "roots.pem"
        self.output = self.work / "generated" / "picoloco_roots.h"

    def run_gen(self, pem: bytes) -> subprocess.CompletedProcess[str]:
        self.pem.write_bytes(pem)
        return subprocess.run(
            [sys.executable, "-B", str(GEN_ROOTS), "--pem", str(self.pem), "--output", str(self.output)],
            capture_output=True,
            text=True,
            check=False,
        )

    def embedded_pem(self) -> str:
        match = re.search(r"inline constexpr char kRootsPem\[\] =\n(.*?);\n", self.output.read_text(), re.S)
        self.assertIsNotNone(match)
        literals = re.findall(r'^    "([A-Za-z0-9+/= -]*)\\n"$', match.group(1), re.M)
        self.assertEqual(len(literals), len(match.group(1).splitlines()), "unexpected literal content")
        return "".join(f"{line}\n" for line in literals)

    def test_header_embeds_exactly_the_certificate_bytes(self) -> None:
        bundle = ROOTS_PEM.read_bytes()
        result = self.run_gen(bundle)
        self.assertEqual(result.returncode, 0, result.stderr)
        ders = certificate_ders(bundle.decode("ascii"))
        self.assertEqual(self.embedded_pem(), "".join(ssl.DER_cert_to_PEM_cert(der) for der in ders))

    def test_rejects_keys_empty_files_and_garbage_without_output(self) -> None:
        certificate = ssl.DER_cert_to_PEM_cert(certificate_ders(ROOTS_PEM.read_text(encoding="ascii"))[0])
        cases = {
            "private key": FAKE_KEY.encode(),
            "certificate and key": (certificate + FAKE_KEY).encode(),
            "empty file": b"",
            "comments only": b"# no certificates\n",
            "garbage text": b"not a certificate\n",
            "binary garbage": bytes(range(256)),
            "bad base64": b"-----BEGIN CERTIFICATE-----\nnot*base64!\n-----END CERTIFICATE-----\n",
            "unterminated block": certificate.encode()[:-30],
        }
        for name, pem in cases.items():
            with self.subTest(name):
                result = self.run_gen(pem)
                self.assertEqual(result.returncode, 1)
                self.assertTrue(result.stderr.startswith("gen_roots: "), result.stderr)
                self.assertNotIn(KEY_BODY, result.stderr)
                self.assertFalse(self.output.parent.exists(), "no output may be written on error")


if __name__ == "__main__":
    unittest.main()
