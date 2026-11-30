#!/usr/bin/env python3
"""One-off PC helper that provisions PicoLoco's private config.local.

It runs Spotify's Authorization Code with PKCE flow (no client secret) against
a loopback callback bound to 127.0.0.1, then writes WIFI_SSID, WIFI_PASSWORD,
SPOTIFY_CLIENT_ID and SPOTIFY_REFRESH_TOKEN atomically with 0600 permissions.
Credentials are read with hidden prompts and are never printed. Callback
pages are generic, and access tokens are never stored.
"""

from __future__ import annotations

import argparse
import base64
import getpass
import hashlib
import http.client
import http.server
import json
import math
import secrets
import sys
import time
import urllib.error
import urllib.parse
import urllib.request
import webbrowser
from pathlib import Path
from typing import Callable, Optional

import gen_config

AUTHORIZE_URL = "https://accounts.spotify.com/authorize"
TOKEN_URL = "https://accounts.spotify.com/api/token"
SCOPES = ("user-read-playback-state", "user-modify-playback-state")
CALLBACK_HOST = "127.0.0.1"
CALLBACK_PATH = "/callback"
DEFAULT_PORT = 8888
DEFAULT_TIMEOUT_S = 300.0
TOKEN_TIMEOUT_S = 10.0
CALLBACK_READ_TIMEOUT_S = 10.0
MAX_TOKEN_RESPONSE_BYTES = 64 * 1024
DEFAULT_OUTPUT = Path(__file__).resolve().parents[1] / "config.local"

_PAGE_RECEIVED = "PicoLoco received Spotify's response. Return to the terminal to see the result."
_PAGE_FAILED = "PicoLoco authorization was not completed. Return to the terminal."
_PAGE_NOT_FOUND = "Not found."


class HelperError(Exception):
    """A user-facing failure. Messages must never contain credentials or upstream bodies."""


def _base64url(data: bytes) -> str:
    return base64.urlsafe_b64encode(data).rstrip(b"=").decode("ascii")


def code_challenge(verifier: str) -> str:
    return _base64url(hashlib.sha256(verifier.encode("ascii")).digest())


def authorization_url(client_id: str, redirect_uri: str, state: str, challenge: str) -> str:
    query = urllib.parse.urlencode(
        {
            "response_type": "code",
            "client_id": client_id,
            "scope": " ".join(SCOPES),
            "redirect_uri": redirect_uri,
            "state": state,
            "code_challenge_method": "S256",
            "code_challenge": challenge,
        }
    )
    return f"{AUTHORIZE_URL}?{query}"


class _CallbackServer(http.server.HTTPServer):
    # SO_REUSEADDR lets a rerun bind through TIME_WAIT; an active listener
    # on the same address still makes bind fail. Windows' SO_REUSEADDR would
    # allow binding over an active listener, so it stays off there.
    allow_reuse_address = sys.platform != "win32"

    def __init__(self, port: int, state: str) -> None:
        super().__init__((CALLBACK_HOST, port), _CallbackHandler)
        self.expected_state = state
        # None until a callback carrying the expected state arrives; then
        # ("code", value) or ("error", reason).
        self.outcome: Optional[tuple[str, str]] = None


class _CallbackHandler(http.server.BaseHTTPRequestHandler):
    server: _CallbackServer
    timeout = CALLBACK_READ_TIMEOUT_S

    def log_message(self, format: str, *args: object) -> None:  # noqa: A002
        pass  # Request lines carry the authorization code; never log them.

    def _reply(self, status: int, text: str) -> None:
        body = f"<!doctype html><title>PicoLoco</title><p>{text}</p>\n".encode("ascii")
        self.send_response(status)
        self.send_header("Content-Type", "text/html; charset=utf-8")
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Cache-Control", "no-store")
        self.send_header("Connection", "close")
        self.end_headers()
        self.wfile.write(body)

    def do_GET(self) -> None:  # noqa: N802
        parts = urllib.parse.urlsplit(self.path)
        if parts.path != CALLBACK_PATH or self.server.outcome is not None:
            self._reply(404, _PAGE_NOT_FOUND)
            return
        try:
            params = urllib.parse.parse_qs(parts.query, keep_blank_values=True, strict_parsing=True)
        except ValueError:
            params = {}
        states = params.get("state", [])
        if len(states) != 1 or not secrets.compare_digest(
            states[0].encode("utf-8", "surrogateescape"), self.server.expected_state.encode("ascii")
        ):
            # Not our authorization request (stale tab or forged request): ignore it.
            self._reply(400, _PAGE_FAILED)
            return
        if any(len(values) != 1 for values in params.values()):
            self.server.outcome = ("error", "the authorization callback was malformed")
        elif "error" in params:
            self.server.outcome = ("error", "Spotify authorization was denied or failed")
        elif not params.get("code", [""])[0]:
            self.server.outcome = ("error", "the authorization callback had no code")
        else:
            self.server.outcome = ("code", params["code"][0])
            self._reply(200, _PAGE_RECEIVED)
            return
        self._reply(400, _PAGE_FAILED)


def _wait_for_code(server: _CallbackServer, timeout_s: float) -> str:
    deadline = time.monotonic() + timeout_s
    while server.outcome is None:
        remaining = deadline - time.monotonic()
        if remaining <= 0:
            raise HelperError("timed out waiting for Spotify authorization; run the helper again")
        server.timeout = remaining
        server.handle_request()
    kind, value = server.outcome
    if kind != "code":
        raise HelperError(value)
    return value


Urlopen = Callable[..., object]


def exchange_code(
    urlopen: Urlopen, client_id: str, code: str, redirect_uri: str, verifier: str
) -> bytes:
    """Exchange the code for a refresh token. Upstream bodies are never surfaced."""
    body = urllib.parse.urlencode(
        {
            "grant_type": "authorization_code",
            "code": code,
            "redirect_uri": redirect_uri,
            "client_id": client_id,
            "code_verifier": verifier,
        }
    ).encode("ascii")
    request = urllib.request.Request(
        TOKEN_URL,
        data=body,
        method="POST",
        headers={"Content-Type": "application/x-www-form-urlencoded"},
    )
    try:
        with urlopen(request, timeout=TOKEN_TIMEOUT_S) as response:  # type: ignore[attr-defined]
            raw = response.read(MAX_TOKEN_RESPONSE_BYTES + 1)
    except urllib.error.HTTPError as error:
        status = error.code
        error.close()
        raise HelperError(f"Spotify rejected the token request (HTTP {status})") from None
    except (urllib.error.URLError, OSError, http.client.HTTPException):
        raise HelperError("could not reach Spotify to exchange the authorization code") from None
    if len(raw) > MAX_TOKEN_RESPONSE_BYTES:
        raise HelperError("Spotify's token response was too large")
    try:
        payload = json.loads(raw)
    except (ValueError, RecursionError):
        raise HelperError("Spotify's token response was not valid JSON") from None
    if not isinstance(payload, dict):
        raise HelperError("Spotify's token response was not a JSON object")
    granted = payload.get("scope")
    if not isinstance(granted, str) or not set(SCOPES) <= set(granted.split()):
        raise HelperError("Spotify did not grant the required playback scopes")
    token = payload.get("refresh_token")
    if not isinstance(token, str) or not token:
        raise HelperError("Spotify's token response had no refresh token")
    encoded = token.encode("utf-8")
    problem = gen_config.value_problem("SPOTIFY_REFRESH_TOKEN", encoded)
    if problem:
        raise HelperError(f"Spotify's refresh token is unusable: {problem}")
    return encoded


def _read_input(read_secret: Callable[[str], str]) -> dict[str, bytes]:
    try:
        values = {
            "SPOTIFY_CLIENT_ID": read_secret("Spotify client ID: "),
            "WIFI_SSID": read_secret("Wi-Fi SSID: "),
            "WIFI_PASSWORD": read_secret("Wi-Fi password: "),
        }
        encoded = {key: value.encode("utf-8") for key, value in values.items()}
    except (EOFError, UnicodeError):
        raise HelperError("input ended early or was not valid UTF-8") from None
    for key, value in encoded.items():
        problem = gen_config.value_problem(key, value)
        if problem:
            raise HelperError(problem)
    return encoded


def main(
    argv: Optional[list[str]] = None,
    *,
    read_secret: Callable[[str], str] = getpass.getpass,
    open_browser: Callable[[str], bool] = webbrowser.open,
    urlopen: Urlopen = urllib.request.urlopen,
) -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--output", type=Path, default=DEFAULT_OUTPUT, help="config file to write (default: repo-root config.local)")
    parser.add_argument("--port", type=int, default=DEFAULT_PORT, help=f"loopback callback port (default: {DEFAULT_PORT})")
    parser.add_argument("--timeout", type=float, default=DEFAULT_TIMEOUT_S, help="seconds to wait for authorization")
    args = parser.parse_args(argv)
    if not 1 <= args.port <= 65535:
        parser.error("--port must be between 1 and 65535")
    if not math.isfinite(args.timeout) or args.timeout <= 0:
        parser.error("--timeout must be a positive number of seconds")
    redirect_uri = f"http://{CALLBACK_HOST}:{args.port}{CALLBACK_PATH}"

    try:
        values = _read_input(read_secret)
        verifier = secrets.token_urlsafe(64)
        state = secrets.token_urlsafe(32)
        try:
            server = _CallbackServer(args.port, state)
        except OSError:
            raise HelperError(
                f"cannot listen on {CALLBACK_HOST}:{args.port}; free the port or pass --port "
                "with a matching redirect URI registered for your Spotify app"
            ) from None
        with server:
            url = authorization_url(values["SPOTIFY_CLIENT_ID"].decode("utf-8"), redirect_uri, state, code_challenge(verifier))
            print(f"Redirect URI (must be registered for your Spotify app): {redirect_uri}")
            print("Opening Spotify authorization in your browser...")
            try:
                opened = open_browser(url)
            except Exception:  # webbrowser backends raise assorted errors
                opened = False
            if not opened:
                raise HelperError("could not open a web browser for Spotify authorization")
            print("Waiting for Spotify authorization...")
            code = _wait_for_code(server, args.timeout)
        values["SPOTIFY_REFRESH_TOKEN"] = exchange_code(
            urlopen, values["SPOTIFY_CLIENT_ID"].decode("utf-8"), code, redirect_uri, verifier
        )
        try:
            data = gen_config.format_config(values)
        except gen_config.ConfigError as error:
            raise HelperError(str(error)) from None
        try:
            gen_config.write_private(args.output, data)
        except OSError as error:
            reason = error.strerror or type(error).__name__
            raise HelperError(f"cannot write {args.output}: {reason}; the previous file is unchanged") from None
    except HelperError as error:
        print(f"auth_helper: {error}", file=sys.stderr)
        return 1
    except KeyboardInterrupt:
        print("auth_helper: cancelled", file=sys.stderr)
        return 1

    print(f"Wrote {args.output} (owner-only). Rebuild the pico2_w preset and flash the new UF2.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
