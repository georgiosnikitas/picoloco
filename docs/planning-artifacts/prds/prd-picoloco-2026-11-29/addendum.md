# picoloco PRD addendum

Implementation context and research supporting the [PRD](./prd.md). These notes distinguish confirmed choices from suggestions; they are not an implemented design.

## Technical context and product decisions

- Hardware: bare Raspberry Pi Pico 2 W, RP2350, 520 KB SRAM, 4 MB flash.
- Firmware: C/C++ Pico SDK; lwIP/mbedTLS are the proposed networking/TLS components.
- George's VS Code Pico extension handles deployment. Its transport and configuration-update workflow must be verified rather than assuming USB or OTA.
- A PC helper uses Spotify Authorization Code with PKCE and an explicit `127.0.0.1` callback. It writes the client ID/refresh token into private configuration for deployment; no always-on PC is required.
- Default production mode is Live; Simulator remains available. Optional external artwork is allowed, resolving the brief's broader “no external network request” statement. Essential console assets and fallback artwork stay local.
- Preserve the mockup's tactile frosted-glass feel, record/vinyl focus, ambient artwork, concise status language, responsive device cards, and initially collapsed diagnostics with transient toasts. Local progress interpolation keeps the display moving between state polls; the mobile layout breakpoint in the mockup is 840 px.

## Suggested configuration storage

The brief's [technical addendum](../../briefs/brief-picoloco-2026-11-29/addendum.md) suggests a git-ignored `config.local` file with `KEY=value` lines:

```text
WIFI_SSID=...
WIFI_PASSWORD=...
SPOTIFY_CLIENT_ID=...
SPOTIFY_REFRESH_TOKEN=...
```

CMake could produce build-time defaults from this file. The proposed runtime store is a reserved flash record with version, integrity check, and configuration-generation identifier. Persist returned replacement refresh tokens safely; retaining a previous valid record across interrupted writes needs design work. A new deployment with intentionally changed configuration must supersede saved values.

The earlier one-sector/4 KB layout is a suggestion, not a requirement. Architecture must decide storage layout, safe writes, wear handling, and how provisioning differs from an ordinary reboot. Generated headers and firmware images contain secrets and must remain private. No actual config file or credential is created by this PRD.

## Mockup integration contract: starting point, not final API

Source: [HTML mockup](../../../../mockups/picoloco_rp2350_spotify_connect_console.html), lines 2176–2302 and 2505–2580.

| Console call | Mockup purpose |
|---|---|
| `GET /api/state` | Playback and device snapshot |
| `POST /api/play`, `/api/pause` | Transport |
| `POST /api/next`, `/api/prev` | Track changes |
| `POST /api/volume?percent=…` | Volume 0–100 |
| `POST /api/device?id=…` | Transfer playback |

Snapshot fields are `playing`, `progress`, `duration`, `vol`, `track`, `artist`, `cover_url`, `active_device_id`, and `devices` with id/name/type/active. The adapter needs additional capability/error information for restricted devices and unsupported volume; exact schema belongs in architecture.

The mockup illustrates HTTP 200 with JSON state, 202 for accepted commands, 204 for idle state, and 404 for no active device. Do not assume every upstream 404 has that meaning. Accepted commands require later state confirmation; Spotify does not guarantee order across Player endpoints.

Mockup timing: chained 2,500 ms polls; 1,500 ms request timeout; 120 ms volume debounce; an optimistic-state lock and local progress interpolation. Preserve the user experience, not accidental races or false success: its fixed-delay device activation ignores real API outcomes, and changing mode does not cancel an in-flight response. Production timeout, serialization, cancellation, and backoff policies remain engineering decisions.

## Verified Spotify behavior (2026-11-29)

- [Refresh tokens](https://developer.spotify.com/documentation/web-api/tutorials/refreshing-tokens): PKCE refresh uses client ID and refresh token, without a client secret. Persist a returned refresh token; when omitted, keep the existing one. The docs do not establish that issuing a replacement always invalidates its predecessor.
- The same documentation states a six-month refresh-token lifetime from user authorization; renewing access does not extend it. Handle `invalid_grant` as requiring reauthorization rather than endless retries. Do not assume replacement tokens reset that lifetime.
- [Redirect URIs](https://developer.spotify.com/documentation/web-api/concepts/redirect_uri): HTTPS is required except explicit loopback IP addresses; `localhost` and plain-HTTP LAN callbacks are not allowed.
- [Playback state](https://developer.spotify.com/documentation/web-api/reference/get-information-about-the-users-current-playback): handle restricted devices, `supports_volume`, nullable volume, and changing device IDs. A no-content response is not a parseable snapshot.
- [Start playback](https://developer.spotify.com/documentation/web-api/reference/start-a-users-playback) and [volume](https://developer.spotify.com/documentation/web-api/reference/set-volume-for-users-playback) require Premium and operate on the active device unless one is specified. A successful control response means a command was sent, not that subsequent observed state already changed.
- [Rate limits](https://developer.spotify.com/documentation/web-api/concepts/rate-limits): honor `Retry-After` on 429; its absence needs a bounded fallback backoff.
- Request playback read/control scopes (`user-read-playback-state` and `user-modify-playback-state`) in the authorization helper.
- [Development Mode](https://developer.spotify.com/documentation/web-api/concepts/quota-modes) requires an eligible registered application and allowed Spotify account. The brief records a Premium owner requirement and a five-user allowlist limit; verify current Dashboard/quota rules before the prototype. This concerns authorized Spotify accounts, not the number of guests browsing the shared console.

## Verification to carry into architecture and tests

Measure concurrent HTTP serving, TLS handshake/refresh, and JSON parsing on the selected SDK; do not infer C/C++ memory behavior from earlier MicroPython research. Verify mDNS, supported deployment/config updates, non-secret diagnostics, boot recovery, interrupted token writes, and several browser clients sharing the account. George owns prototype checks; exact test procedures belong in the implementation/test plan.
