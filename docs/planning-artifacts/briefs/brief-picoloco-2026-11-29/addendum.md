# Addendum: picoloco

Depth that informs downstream PRD/architecture but doesn't belong in the brief.

## Platform research digest (2026-11-29)

### Spotify Web API (Development Mode, 2026)
- App owner must hold Premium; max 5 allowlisted users; extended quota only for orgs with 250k+ MAU. ([blog](https://developer.spotify.com/blog/2026-02-06-update-on-developer-access-and-platform-security), [quota modes](https://developer.spotify.com/documentation/web-api/concepts/quota-modes))
- Quota counted per developer account (`429 QUOTA_EXCEEDED`), separate from the rolling 30s rate limit (`429` + `Retry-After`). ([rate limits](https://developer.spotify.com/documentation/web-api/concepts/rate-limits))
- Feb 2026 cuts hit library/browse endpoints; Player endpoints retained. ([changelog](https://developer.spotify.com/documentation/web-api/references/changes/february-2026))
- Redirect URIs: HTTPS only, except `http://127.0.0.1:PORT` / `http://[::1]:PORT`; `localhost` banned. A LAN IP or `.local` callback served by the Pico cannot be registered. ([redirect URI](https://developer.spotify.com/documentation/web-api/concepts/redirect_uri))
- Use Authorization Code + PKCE (no client secret). Access tokens last 1h; refresh tokens expire after 6 months, so a re-auth path is needed. ([PKCE](https://developer.spotify.com/documentation/web-api/tutorials/code-pkce-flow), [refresh](https://developer.spotify.com/documentation/web-api/tutorials/refreshing-tokens))
- Endpoints in scope: `GET /me/player`, `GET /me/player/devices`, `PUT /me/player` (transfer), `PUT play|pause|volume|seek`, `POST next|previous`. Restricted devices (`is_restricted`) reject commands.

### Pico 2 W feasibility
- MicroPython mbedTLS on RP2 has had OOM problems; see [micropython#16015](https://github.com/micropython/micropython/pull/16015) for an improvement. This is a cautionary comparison, not direct evidence about the selected Pico SDK stack. TLS handshake RAM in this project remains unmeasured.
- Playback-state JSON is large; parse selectively or as a stream.
- Serving a single-file UI over plain HTTP on the LAN is straightforward.
- mDNS (`picoloco.local`) on Pico 2 W is unverified; fall back to a DHCP reservation.
- Comparable hobby projects: [Spotify-controller (Pico W)](https://github.com/LuhandreOlivier/Spotify-controller), [pico-spotify](https://github.com/kiunga400-hub/pico-spotify), [spotify_eink_display](https://github.com/crs2007/spotify_eink_display). The common pattern is to obtain the refresh token on a PC and store it on the device (inferred).

## Mockup notes
- Source: `mockups/picoloco_rp2350_spotify_connect_console.html`. Single-file, zero-dependency asset; 2,500 ms chained polling with 1,500 ms timeout; commands may return `202 Accepted`; keyboard shortcuts ←/Space/→/M/T; debug drawer (Simulator vs Live Pico API, Sync, Last Payload).

## Config storage design (suggested; implementation choice)

- **Source:** `config.local`, git-ignored, with a committed `config.example` template:
  ```
  WIFI_SSID=...
  WIFI_PASSWORD=...
  SPOTIFY_CLIENT_ID=...
  SPOTIFY_REFRESH_TOKEN=...
  ```
- **Build:** CMake reads `config.local` and generates a header, so the values become build-time defaults. A missing file fails the build with a clear message. Since credentials are embedded in the firmware image, keep build artifacts private.
- **Runtime store:** the last 4 KB flash sector is excluded from the program image and holds a record `{magic, version, build_id, crc32, fields…}`.
- **Boot rule:** if the sector is empty, corrupt (bad CRC) or from a different `build_id`, overwrite it with the compiled-in values. This guarantees a fresh deploy with a new token always wins. Otherwise use the stored values, which may hold a rotated refresh token.
- **Writes:** only when Spotify returns a new refresh token, so flash wear is negligible. Use `flash_safe_execute()` to do the erase and program steps safely on the RP2350 while the Wi-Fi chip is running.
- **Why not littlefs:** a filesystem is unnecessary for four values.

## Deployment

The user has a Raspberry Pi Pico extension for VS Code that handles deployment. The exact transport and how changed configuration is applied should follow that extension's supported workflow; USB flashing is not confirmed as a requirement.
