"""Tests for tools/auth_helper.py (run by ctest as `auth_helper`).

They drive the real entry point and loopback callback server with a fake
browser and a mocked Spotify token endpoint; no real authorization occurs.
"""

from __future__ import annotations

import contextlib
import hashlib
import base64
import http.client
import io
import json
import os
import shutil
import socket
import stat
import sys
import tempfile
import threading
import urllib.error
import urllib.parse
import urllib.request
from pathlib import Path
from unittest import TestCase, mock
from unittest import main as run_tests

REPO_ROOT = Path(__file__).resolve().parents[2]
WORK_ROOT = Path(os.environ.get("PICOLOCO_TEST_WORK_DIR", REPO_ROOT / "build" / "auth_helper_test"))

sys.path.insert(0, str(REPO_ROOT / "tools"))
import auth_helper  # noqa: E402
import gen_config  # noqa: E402

CLIENT_ID = "fakeclientid0123456789abcdef"
SSID = "Fake SSID é"
PASSWORD = "fake-wifi-p4ssw0rd=?"
REFRESH = "fake-refresh-token-AQBxyz"
ACCESS = "fake-access-token-BQCxyz"
CODE = "fake-authorization-code"
UPSTREAM_SECRET = "upstream-body-secret"
SECRETS = (CLIENT_ID, SSID, PASSWORD, REFRESH, ACCESS, CODE, UPSTREAM_SECRET)
PRIOR = b"WIFI_SSID=prior\n"
_NO_PROXY = urllib.request.build_opener(urllib.request.ProxyHandler({}))


def free_port() -> int:
    with socket.socket() as probe:
        probe.bind(("127.0.0.1", 0))
        return probe.getsockname()[1]


class FakeResponse:
    def __init__(self, body: bytes) -> None:
        self.body = body

    def read(self, limit: int = -1) -> bytes:
        return self.body if limit < 0 else self.body[:limit]

    def __enter__(self) -> "FakeResponse":
        return self

    def __exit__(self, *exc: object) -> None:
        return None


def token_body(**overrides: object) -> bytes:
    payload = {
        "access_token": ACCESS,
        "token_type": "Bearer",
        "scope": "user-modify-playback-state user-read-playback-state",
        "expires_in": 3600,
        "refresh_token": REFRESH,
    }
    payload.update(overrides)
    return json.dumps({k: v for k, v in payload.items() if v is not None}).encode()


class FakeBrowser:
    """Records the authorization URL and replays a callback on the real loopback server."""

    def __init__(self, make_queries=None, opened: bool = True) -> None:
        # make_queries(params) -> list of (path, query) requests to send in order.
        self.make_queries = make_queries
        self.opened = opened
        self.url: str | None = None
        self.responses: list[tuple[int, str]] = []
        self.thread: threading.Thread | None = None

    def __call__(self, url: str) -> bool:
        self.url = url
        if self.make_queries is not None:
            params = {k: v[0] for k, v in urllib.parse.parse_qs(urllib.parse.urlsplit(url).query).items()}
            redirect = urllib.parse.urlsplit(params["redirect_uri"])
            requests = self.make_queries(params)
            self.thread = threading.Thread(target=self._send, args=(redirect.netloc, requests))
            self.thread.start()
        return self.opened

    def _send(self, netloc: str, requests: list[tuple[str, str]]) -> None:
        for path, query in requests:
            try:
                with _NO_PROXY.open(f"http://{netloc}{path}?{query}", timeout=5) as response:
                    self.responses.append((response.status, response.read().decode()))
            except urllib.error.HTTPError as error:
                self.responses.append((error.code, error.read().decode()))
                error.close()
            except OSError:
                # The helper stopped listening first (e.g. a slow host hit the timeout).
                self.responses.append((0, ""))

    def join(self) -> None:
        if self.thread is not None:
            self.thread.join(timeout=10)


def callback(**params: str) -> tuple[str, str]:
    return ("/callback", urllib.parse.urlencode(params))


class AuthHelperTest(TestCase):
    def setUp(self) -> None:
        WORK_ROOT.mkdir(parents=True, exist_ok=True)
        self.work = Path(tempfile.mkdtemp(dir=WORK_ROOT))
        self.addCleanup(shutil.rmtree, self.work)
        self.output = self.work / "config.local"
        self.port = free_port()
        self.token_requests: list[urllib.request.Request] = []
        self.inputs = {"Spotify client ID: ": CLIENT_ID, "Wi-Fi SSID: ": SSID, "Wi-Fi password: ": PASSWORD}

    def urlopen_returning(self, body: bytes):
        def fake(request: urllib.request.Request, timeout: float) -> FakeResponse:
            self.assertLessEqual(timeout, 10)
            self.token_requests.append(request)
            return FakeResponse(body)

        return fake

    def run_helper(self, browser: FakeBrowser, urlopen=None, timeout: float = 5.0):
        stdout, stderr = io.StringIO(), io.StringIO()
        with contextlib.redirect_stdout(stdout), contextlib.redirect_stderr(stderr):
            code = auth_helper.main(
                ["--output", str(self.output), "--port", str(self.port), "--timeout", str(timeout)],
                read_secret=lambda prompt: self.inputs[prompt],
                open_browser=browser,
                urlopen=urlopen or self.urlopen_returning(token_body()),
            )
        browser.join()
        return code, stdout.getvalue(), stderr.getvalue()

    def assert_no_secrets(self, *texts: str) -> None:
        for text in texts:
            for secret in SECRETS:
                self.assertNotIn(secret, text)
            self.assertNotIn(urllib.parse.quote(CLIENT_ID), text)

    def assert_failed(self, result, browser: FakeBrowser, *fragments: str) -> None:
        code, out, err = result
        self.assertEqual(code, 1)
        for fragment in fragments:
            self.assertIn(fragment, err)
        self.assert_no_secrets(out, err, *(body for _, body in browser.responses))
        self.assertEqual(self.output.read_bytes(), PRIOR, "a failure must not replace the prior config")
        self.assertEqual(sorted(p.name for p in self.work.iterdir()), ["config.local"])

    def valid_callback(self, params: dict[str, str]) -> list[tuple[str, str]]:
        return [callback(code=CODE, state=params["state"])]

    # Provisioning succeeds.
    def test_success_writes_private_four_key_config(self) -> None:
        browser = FakeBrowser(self.valid_callback)
        code, out, err = self.run_helper(browser)
        self.assertEqual(code, 0, err)

        params = urllib.parse.parse_qs(urllib.parse.urlsplit(browser.url).query)
        self.assertTrue(browser.url.startswith("https://accounts.spotify.com/authorize?"))
        self.assertEqual({k: len(v) for k, v in params.items()}, dict.fromkeys(params, 1))
        self.assertEqual(params["response_type"], ["code"])
        self.assertEqual(params["client_id"], [CLIENT_ID])
        self.assertEqual(params["scope"], ["user-read-playback-state user-modify-playback-state"])
        self.assertEqual(params["redirect_uri"], [f"http://127.0.0.1:{self.port}/callback"])
        self.assertEqual(params["code_challenge_method"], ["S256"])
        self.assertNotIn("client_secret", params)

        self.assertEqual(len(self.token_requests), 1)
        request = self.token_requests[0]
        self.assertEqual(request.full_url, "https://accounts.spotify.com/api/token")
        self.assertEqual(request.get_method(), "POST")
        self.assertEqual(request.get_header("Content-type"), "application/x-www-form-urlencoded")
        form = {k: v[0] for k, v in urllib.parse.parse_qs(request.data.decode()).items()}
        self.assertEqual(set(form), {"grant_type", "code", "redirect_uri", "client_id", "code_verifier"})
        self.assertEqual(form["grant_type"], "authorization_code")
        self.assertEqual(form["code"], CODE)
        self.assertEqual(form["redirect_uri"], params["redirect_uri"][0])
        self.assertEqual(form["client_id"], CLIENT_ID)
        verifier = form["code_verifier"]
        self.assertTrue(43 <= len(verifier) <= 128)
        challenge = base64.urlsafe_b64encode(hashlib.sha256(verifier.encode()).digest()).rstrip(b"=").decode()
        self.assertEqual(params["code_challenge"], [challenge])

        data = self.output.read_bytes()
        self.assertEqual(
            data,
            f"WIFI_SSID={SSID}\nWIFI_PASSWORD={PASSWORD}\nSPOTIFY_CLIENT_ID={CLIENT_ID}\n"
            f"SPOTIFY_REFRESH_TOKEN={REFRESH}\n".encode(),
        )
        self.assertNotIn(ACCESS.encode(), data)
        self.assertEqual(stat.S_IMODE(self.output.stat().st_mode), 0o600)
        header = self.work / "generated" / "picoloco_config.h"
        self.assertEqual(gen_config.main(["--config", str(self.output), "--output", str(header)]), 0)
        self.assertEqual(browser.responses, [(200, browser.responses[0][1])])
        self.assert_no_secrets(out, err, browser.responses[0][1])

    def test_success_replaces_prior_config(self) -> None:
        self.output.write_bytes(PRIOR)
        code, _, err = self.run_helper(FakeBrowser(self.valid_callback))
        self.assertEqual(code, 0, err)
        self.assertIn(REFRESH.encode(), self.output.read_bytes())
        self.assertEqual(sorted(p.name for p in self.work.iterdir()), ["config.local"])

    # Invalid or denied callbacks.
    def test_untrusted_callbacks_are_ignored_until_timeout(self) -> None:
        self.output.write_bytes(PRIOR)
        browser = FakeBrowser(lambda p: [
            ("/favicon.ico", ""),
            callback(code=UPSTREAM_SECRET, state="wrong-state"),
            callback(code=UPSTREAM_SECRET, state="é"),
            callback(code=UPSTREAM_SECRET),
            ("/callback", f"code={UPSTREAM_SECRET}&state={p['state']}&state={p['state']}"),
        ])
        result = self.run_helper(browser, timeout=1.0)
        self.assert_failed(result, browser, "timed out")
        self.assertEqual([status for status, _ in browser.responses], [404, 400, 400, 400, 400])
        self.assertEqual(self.token_requests, [])

    def test_denied_authorization_fails_without_exchange(self) -> None:
        self.output.write_bytes(PRIOR)
        browser = FakeBrowser(lambda p: [callback(error="access_denied", state=p["state"])])
        self.assert_failed(self.run_helper(browser), browser, "denied")
        self.assertEqual(browser.responses[0][0], 400)
        self.assertEqual(self.token_requests, [])

    def test_callback_without_code_fails_without_exchange(self) -> None:
        self.output.write_bytes(PRIOR)
        browser = FakeBrowser(lambda p: [callback(state=p["state"])])
        self.assert_failed(self.run_helper(browser), browser, "no code")
        self.assertEqual(self.token_requests, [])

    def test_duplicate_code_fails_without_exchange(self) -> None:
        self.output.write_bytes(PRIOR)
        browser = FakeBrowser(lambda p: [("/callback", f"code=a&code=b&state={p['state']}")])
        self.assert_failed(self.run_helper(browser), browser, "malformed")
        self.assertEqual(self.token_requests, [])

    # Authorization cannot finish.
    def test_busy_port_fails_before_browser(self) -> None:
        self.output.write_bytes(PRIOR)
        with socket.socket() as busy:
            busy.bind(("127.0.0.1", 0))
            busy.listen()
            self.port = busy.getsockname()[1]
            browser = FakeBrowser()
            self.assert_failed(self.run_helper(browser), browser, f"127.0.0.1:{self.port}")
        self.assertIsNone(browser.url)

    def test_browser_launch_failure(self) -> None:
        for name, browser in {
            "not opened": FakeBrowser(opened=False),
            "raised": mock.Mock(side_effect=RuntimeError(UPSTREAM_SECRET), responses=[]),
        }.items():
            with self.subTest(name):
                self.output.write_bytes(PRIOR)
                self.assert_failed(self.run_helper(browser), browser, "browser")

    def test_interrupted_or_closed_input_fails_cleanly(self) -> None:
        for error, fragment in ((KeyboardInterrupt(), "cancelled"), (EOFError(), "input ended early")):
            with self.subTest(fragment):
                self.output.write_bytes(PRIOR)
                self.inputs = mock.MagicMock(**{"__getitem__.side_effect": error})
                browser = FakeBrowser()
                self.assert_failed(self.run_helper(browser), browser, fragment)
                self.assertIsNone(browser.url)

    def test_invalid_port_or_timeout_is_rejected_before_browser(self) -> None:
        for flag, value in (("--port", "0"), ("--port", "70000"), ("--timeout", "0"), ("--timeout", "nan")):
            with self.subTest(flag=flag, value=value):
                browser = FakeBrowser()
                with contextlib.redirect_stderr(io.StringIO()) as err, self.assertRaises(SystemExit) as exit_:
                    auth_helper.main(["--output", str(self.output), flag, value],
                                     read_secret=lambda prompt: self.inputs[prompt], open_browser=browser)
                self.assertEqual(exit_.exception.code, 2)
                self.assertIn(flag, err.getvalue())
                self.assertIsNone(browser.url)
                self.assertFalse(self.output.exists())

    def test_default_output_is_the_config_the_build_reads(self) -> None:
        self.assertEqual(auth_helper.DEFAULT_OUTPUT, REPO_ROOT / "config.local")

    def test_timeout_without_callback(self) -> None:
        self.output.write_bytes(PRIOR)
        browser = FakeBrowser()
        self.assert_failed(self.run_helper(browser, timeout=0.3), browser, "timed out")
        self.assertEqual(self.token_requests, [])

    # Invalid token responses.
    def test_invalid_token_responses_are_rejected_without_bodies(self) -> None:
        def http_error(request, timeout):
            raise urllib.error.HTTPError(request.full_url, 400, "Bad Request", {},
                                         io.BytesIO(UPSTREAM_SECRET.encode()))

        def network_error(request, timeout):
            raise urllib.error.URLError(UPSTREAM_SECRET)

        def socket_timeout(request, timeout):
            raise socket.timeout(UPSTREAM_SECRET)

        def bad_status_line(request, timeout):
            raise http.client.BadStatusLine(UPSTREAM_SECRET)

        cases = [
            ("HTTP 400", http_error),
            ("could not reach", network_error),
            ("could not reach Spotify", socket_timeout),
            ("could not reach Spotify", bad_status_line),
            ("not valid JSON", self.urlopen_returning(UPSTREAM_SECRET.encode())),
            ("not valid JSON", self.urlopen_returning(b"[" * 60_000)),
            ("not a JSON object", self.urlopen_returning(b"[1]")),
            ("too large", self.urlopen_returning(b" " * (auth_helper.MAX_TOKEN_RESPONSE_BYTES + 1))),
            ("no refresh token", self.urlopen_returning(token_body(refresh_token=None))),
            ("no refresh token", self.urlopen_returning(token_body(refresh_token=""))),
            ("512 bytes", self.urlopen_returning(token_body(refresh_token="x" * 513))),
            ("required playback scopes", self.urlopen_returning(token_body(scope="user-read-playback-state"))),
        ]
        for index, (fragment, urlopen) in enumerate(cases):
            with self.subTest(index=index, fragment=fragment):
                self.output.write_bytes(PRIOR)
                browser = FakeBrowser(self.valid_callback)
                self.assert_failed(self.run_helper(browser, urlopen=urlopen), browser, fragment)

    # Invalid config input.
    def test_invalid_input_is_rejected_before_browser(self) -> None:
        cases = {
            ("Wi-Fi SSID: ", ""): "WIFI_SSID is empty",
            ("Wi-Fi SSID: ", "é" * 17): "WIFI_SSID exceeds its limit of 32 bytes",
            ("Wi-Fi password: ", "pass\nword"): "WIFI_PASSWORD contains a line break",
            ("Wi-Fi password: ", "pass\0word"): "WIFI_PASSWORD contains a line break or NUL",
            ("Spotify client ID: ", f" {CLIENT_ID}"): "SPOTIFY_CLIENT_ID has leading or trailing whitespace",
        }
        for (prompt, value), message in cases.items():
            with self.subTest(message=message):
                self.output.write_bytes(PRIOR)
                self.inputs = {"Spotify client ID: ": CLIENT_ID, "Wi-Fi SSID: ": SSID,
                               "Wi-Fi password: ": PASSWORD, prompt: value}
                browser = FakeBrowser()
                self.assert_failed(self.run_helper(browser), browser, message)
                self.assertIsNone(browser.url)

    # Local write failure.
    def test_write_failure_keeps_prior_config(self) -> None:
        self.output.write_bytes(PRIOR)
        browser = FakeBrowser(self.valid_callback)
        with mock.patch.object(gen_config.os, "replace", side_effect=PermissionError(13, "Permission denied")):
            result = self.run_helper(browser)
        self.assert_failed(result, browser, "cannot write", "previous file is unchanged")


if __name__ == "__main__":
    run_tests()
