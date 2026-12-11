---
name: 'picoloco'
type: architecture-spine
purpose: build-substrate
altitude: initiative
paradigm: 'Hexagonal (ports & adapters) core on a single-threaded Mongoose event loop (reactor)'
scope: 'picoloco v1 firmware and console backend on a bare Raspberry Pi Pico 2 W, plus the build pipeline that embeds the web console'
status: final
created: '2026-11-29'
updated: '2026-12-03'
binds: [FR-1, FR-2, FR-3, FR-4, FR-5, FR-6, FR-7, FR-8, FR-9, FR-10, FR-11, FR-12, FR-13, NFR-1, NFR-2, NFR-3, NFR-4, NFR-5]
sources:
  - ../../prds/prd-picoloco-2026-11-29/prd.md
  - ../../prds/prd-picoloco-2026-11-29/addendum.md
  - ../../briefs/brief-picoloco-2026-11-29/brief.md
  - ../../ux-designs/ux-picoloco-2026-11-29/EXPERIENCE.md
  - ../../ux-designs/ux-picoloco-2026-11-29/DESIGN.md
  - ../../../../mockups/picoloco_rp2350_spotify_connect_console.html
companions:
  - ../../ux-designs/ux-picoloco-2026-11-29/EXPERIENCE.md
  - ../../ux-designs/ux-picoloco-2026-11-29/DESIGN.md
---

# Architecture Spine — picoloco

## Design Paradigm

**Hexagonal core on a single-threaded reactor.** A pure C++ **core** holds the playback model, command rules, token lifecycle and backoff policy. It knows nothing about Mongoose, the Pico SDK, sockets or flash, and only talks through **ports** (abstract interfaces). **Adapters** implement the ports using Mongoose (HTTP server, HTTPS client, JSON, SNTP, mDNS, Wi-Fi) and the Pico SDK (flash, watchdog, clock). A **composition root** (`app/main.cpp`) wires them together and runs one `mg_mgr_poll` loop on core 0.

| Layer | Namespace | Directory | May include |
| --- | --- | --- | --- |
| Core | `picoloco::core` | `src/core/` | C++ standard headers only (freestanding-safe subset) |
| Ports | `picoloco::ports` | `src/ports/` | `core` types |
| Adapters | `picoloco::adapters::{http,spotify,store,platform}` | `src/adapters/<name>/` | ports, core, `mongoose.h`, Pico SDK |
| Composition root | `picoloco::app` | `src/app/` | everything |

```mermaid
flowchart LR
  app[app / composition root] --> adapters
  app --> core
  adapters[adapters: http, spotify, store, platform] --> ports
  adapters --> core
  ports --> core
  adapters --> mg[(Mongoose 7.24)]
  adapters --> sdk[(Pico SDK 2.3.1)]
  core -. never .-> mg
  core -. never .-> sdk
```

## Invariants & Rules

### AD-1 — Mongoose is the only network, TLS, HTTP and JSON stack [ADOPTED]

- **Binds:** all networking, FR-9, FR-11–FR-13, NFR-1
- **Prevents:** linking two TCP/IP stacks (lwIP plus Mongoose's built-in stack) or two TLS libraries, which would double RAM and give two sources of truth for sockets.
- **Rule:** Vendor Mongoose 7.24 (`mongoose.c`/`mongoose.h`) under `third_party/mongoose/`. The only allowed settings are in `src/adapters/mongoose_config.h`: `MG_ARCH=MG_ARCH_PICOSDK`, `MG_ENABLE_TCPIP=1`, `MG_ENABLE_DRIVER_PICO_W=1`, `MG_ENABLE_LWIP=0`, `MG_TLS=MG_TLS_BUILTIN`, `MG_OTA=MG_OTA_NONE`, `MG_ENABLE_PACKED_FS=1`. Do not link `pico_cyw43_arch_lwip_*`, `pico_lwip*` or `pico_mbedtls`; link only what Mongoose's Pico W driver requires: `pico_cyw43_driver`, `pico_cyw43_arch_none` and `pico_rand`. Parse and generate JSON with `mg_json_get_*` and `mg_snprintf`/`mg_print_esc`; add no other JSON library. The exception is JSON string escape decoding in `src/adapters/spotify/json_text.cpp`: it decodes string tokens without `mg_json_get_str` (which allocates) or `mg_json_unescape` (which mishandles `\u` escapes). The firmware is GPLv2-encumbered: the repository's `LICENSE`/`README` must say so before the first release.

### AD-2 — One thread, one event loop, no blocking

- **Binds:** all
- **Prevents:** data races on the snapshot or token, and handlers that stall Wi-Fi or the watchdog.
- **Rule:** All application code runs on core 0, inside Mongoose event handlers or `mg_timer` callbacks driven by one `mg_mgr_poll(&mgr, 10)` loop. No FreeRTOS, no core 1 code in v1, and no `sleep_ms`/busy-wait or synchronous network call inside a handler. Long work is a state machine advanced by events or timers. The only exception is the flash write in AD-8, which runs one sector erase and program through `flash_safe_execute` with interrupts disabled.

### AD-3 — The Pico owns a single cached Spotify snapshot

- **Binds:** FR-1, FR-5, FR-9, FR-13, NFR-3
- **Prevents:** every open browser multiplying Spotify traffic and triggering rate limits, and two browsers seeing different truths.
- **Rule:** `core::PlaybackModel` is the only owner of playback and device state. Its only writer is `core::Poller`, which issues `GET /v1/me/player?market=from_token&additional_types=track` about 2.5 s after the previous poll settles and `GET /v1/me/player/devices` every 10 s. A poll is requested for both kinds when a command is accepted by Spotify or a Sync request arrives, subject to a 2.5 s minimum send gap per poll kind and any active Spotify `Retry-After`; repeated requests coalesce and an in-flight poll absorbs them. Polls never overlap. The poller pauses when no browser has called `/api/state` for 60 s and resumes on the next call. Browser reads (`GET /api/state`) are served from the cache and **never** trigger an upstream request directly.

### AD-4 — Commands are accepted, queued and confirmed only by later state

- **Binds:** FR-2, FR-3, FR-4, FR-6, FR-10, FR-13, SM-1
- **Prevents:** false success, unbounded command queues, and parallel Spotify writes arriving out of order.
- **Rule:** A command POST is validated against the cached snapshot (eligible device, volume supported, not rate-limited, authorized). If valid, it goes into `core::CommandQueue` and the response is `202 {"v":1,"command_id":n}`; if invalid, the response is the matching error from AD-5. The queue holds at most **one pending command per class**: `transport` (play, pause, next, prev), `volume` and `device`. A newer command in the same class replaces the pending one (latest wins); one that is already in flight is never cancelled. Exactly **one** upstream Spotify request is in flight at a time (`core::UpstreamScheduler`). That includes token refreshes, which run first, then commands, then polls. On an upstream `401` the command gives up its slot, the scheduler runs one refresh, and then the command is retried once. Commands are revalidated against the current snapshot at dispatch. Transport and volume commands go to Spotify without a device ID, so they act on whichever device is active at dispatch; `device` commands carry the target `id`. If the target is gone or restricted at dispatch, the command fails with the matching code. Command IDs are a `uint32` that increments within one boot. The snapshot carries `commands{transport,volume,device}`, each holding the latest command of that class (`{id,kind,state,error|null}|null`) until a newer one replaces it. The states are `queued → sent → done | failed | superseded`, where `superseded` means a newer command replaced it while it was still queued. `done` means Spotify accepted the command, not that playback changed. Confirmation comes only from a later poll, and the console's confirmation deadline (about 10 s) is defined in EXPERIENCE.md. A browser that sees a higher ID than its own in a class treats its own command as superseded. Mute is a browser concern (FR-4) implemented as `volume` commands; the server has no mute state.

### AD-5 — Console API contract v1 [ADOPTED]

- **Binds:** FR-1–FR-10, FR-13, NFR-5, and the `web/` console
- **Prevents:** the firmware and the browser console each guessing at shapes, codes or error meanings.
- **Rule:** Every response is JSON with a top-level `"v":1`, keys in `snake_case`, times in **milliseconds** (`*_ms`) and volume as an integer 0–100. Endpoints:

| Method + path | Success | Notes |
| --- | --- | --- |
| `GET /api/state` | `200` snapshot | Always 200 while the server is up. Idle and no-active-device are `status` values, not 204 or 404. |
| `POST /api/play` · `/api/pause` · `/api/next` · `/api/prev` | `202` | `transport` class |
| `POST /api/volume?percent=0..100` | `202` | `volume` class |
| `POST /api/device?id=<spotify device id>` | `202` | `device` class |
| `POST /api/sync` | `202 {"v":1}` | Requests polls subject to AD-3's minimum-gap and rate-limit rules |
| `GET /api/diag` | `200` | Diagnostics from AD-10; redacted by construction |
| `GET /*` | `200` | Packed console assets (AD-9) |

Snapshot fields: `status` is one of `starting|unprovisioned|offline|spotify_unavailable|auth_expired|rate_limited|idle|no_active_device|paused|playing`. `offline` means the Pico has no internet path (DNS, SNTP or TCP fails); `spotify_unavailable` means Spotify returned a `5xx` or timed out. A Pico the browser can't reach at all is detected client-side. When `status` is `idle` or `no_active_device`, `track` is `null` and `progress_ms` is `0`. The rest are `seq` (increments on every model change), `age_ms` (milliseconds since the last successful `/me/player` response was received; device-only refreshes do not reset it), `retry_after_s`, `track{title,artist,cover_url,duration_ms}|null`, `progress_ms`, `active_device_id|null`, `volume{supported,percent|null}`, `devices[{id,name,type,active,restricted,supports_volume}]` and `commands` (AD-4). The console shows progress as `min(duration_ms, progress_ms + (status==playing ? age_ms + time since this response arrived : 0))`. Errors use `{"v":1,"error":{"code":"UPPER_SNAKE","message":"plain text","retry_after_s"?}}` with this mapping: `400 BAD_REQUEST`, `404 NO_ACTIVE_DEVICE`, `409 RESTRICTED_DEVICE|VOLUME_UNSUPPORTED`, `429 RATE_LIMITED` (plus a `Retry-After` header), and `503 UNPROVISIONED|OFFLINE|AUTH_EXPIRED|STARTING`. Upstream failures after acceptance appear only in `commands.<class>.error`, using the same `{code,message}` shape and the codes `UPSTREAM_TIMEOUT`, `UPSTREAM_REJECTED`, `NO_ACTIVE_DEVICE`, `RESTRICTED_DEVICE`, `VOLUME_UNSUPPORTED`, `RATE_LIMITED`, `AUTH_EXPIRED` and `OFFLINE`. The UX spines' references to `204`/`404` describe these statuses and codes, not HTTP statuses of `/api/state`. Changing a field means bumping `v`.

Trust boundary: Mutating console API `POST`s require `X-PicoLoco-Request: 1`; missing-marker requests and `OPTIONS` preflights for those routes receive an empty `403` with no CORS approval before any side effect. A cross-origin browser's simple POST can reach the server but is rejected without executing the command; adding the marker requires a preflight that the server does not approve. The marker is public and is not authentication, and does not stop non-browser LAN clients. The LAN remains the access boundary.

### AD-6 — Credentials, tokens and secrets

- **Binds:** FR-10, FR-11, FR-12, NFR-5
- **Prevents:** tokens leaking into logs, diagnostics, the repository or the browser, and competing refresh paths.
- **Rule:** `core::TokenManager` is the only holder of the access token (RAM only) and the only caller of `POST https://accounts.spotify.com/api/token` (`grant_type=refresh_token`, `client_id`, no secret). It refreshes 300 s before `expires_in` runs out. It also refreshes once, then retries once, on an upstream `401`. It persists a returned `refresh_token` through `ports::ConfigWriter` only when it differs from the current one, and keeps the old token if Spotify omits a new one. On `invalid_grant` it latches `auth_expired` for the rest of the boot: it wipes both tokens and stops all upstream calls. The latch lives in RAM only, because AD-8 records hold just the refresh token and an empty token is never written, so a restart with the same config generation makes one more attempt with the stored token and latches again, and a boot with a new config generation (AD-8) recovers. All credentials are wrapped in `core::Secret<N>`, which has no formatter, stream operator or JSON serializer, so the only way to read the bytes is `Secret::expose()` and that is called only inside adapter request builders. `config.local` and every generated header stay in the git-ignored build directory.

### AD-7 — Time, TLS trust and connection reuse

- **Binds:** FR-9, FR-12, FR-13, NFR-1, NFR-2
- **Prevents:** certificate validation failing on a clock set to 1970, unverified TLS, and repeated full handshakes draining RAM and time.
- **Rule:** On boot and every 6 h, the platform adapter syncs wall time over Mongoose SNTP (`pool.ntp.org`). **No Spotify TLS connection starts before the first successful sync** (status `starting`). TLS always sets `ca` to the bundled roots and `name` to the host; `skip_verification` is forbidden. The `certs/roots.pem` bundle contains DigiCert Global Root G2 (for `api.spotify.com`) and Starfield Root Certificate Authority G2 (for `accounts.spotify.com`). The spotify adapter keeps **at most one** HTTP/1.1 keep-alive TLS connection per host and reopens it lazily when it closes. Every upstream request has a 10 s deadline, which then counts as an upstream failure.

### AD-8 — Persistent config store: A/B flash records, generation-gated

- **Binds:** FR-11, FR-12, NFR-1, NFR-2
- **Prevents:** a torn write destroying the refresh token, a UF2 copy erasing it through the RP2350-E10 workaround block, a fresh deployment being ignored in favour of stale saved values, and firmware overwriting the store.
- **Rule:** The two 4 KB sectors before the last one in the 4 MB flash (`0x3FD000`, `0x3FE000`) are reserved and excluded from the firmware image; the firmware build fails if the image overlaps them. The last sector (`0x3FF000`) stays free: the RP2350-E10 workaround block that every UF2 carries can erase it, so the store never erases or programs it (the Pico SDK keeps BTstack storage off it for the same reason). The two reserved sectors are also the SDK's default BTstack flash bank, so adding Bluetooth would need `PICO_FLASH_BANK_STORAGE_OFFSET` moved. Each reserved sector holds one record `{magic, layout_version, token_length, seq, config_generation, refresh_token, crc32}`; the Wi-Fi credentials and client ID are never stored and always come from the compiled config. A write goes to the sector **not** holding the highest valid `seq`, with `seq+1`. On boot, the store reads the highest valid record. `config_generation` is a hash that CMake generates from `config.local`. If the compiled generation differs from the stored one, or no valid record exists, the store writes the compiled values first (provisioning). A redeploy with a changed `config.local` therefore supersedes saved credentials, including a rotated refresh token (FR-12). Otherwise the stored refresh token wins, so a rotated refresh token persists across reboots. Apart from provisioning, the store writes only when `ConfigWriter::persist_refresh_token` is called, and `TokenManager` calls it only with a refresh token that differs from the current one (AD-6). `adapters::store` is the only code that calls `flash_range_erase` or `flash_range_program`, and it calls them only inside `flash_safe_execute` (`pico_flash`), from a function placed in RAM (`__not_in_flash_func`).

### AD-9 — Console assets are embedded, gzipped and local-only

- **Binds:** FR-7, FR-8, NFR-4, NFR-5
- **Prevents:** CDN dependencies, assets drifting from firmware, and RAM-hungry asset serving.
- **Rule:** The console source lives in `web/` and grows out of the mockup; Simulator mode stays entirely client-side. At build time a host step gzips every file in `web/`, stores it in the packed FS under `<name>.gz` only, and emits the Mongoose packed-FS C file into the build directory. The firmware serves it with `mg_http_serve_dir` (`fs=&mg_fs_packed`, `extra_headers="Cache-Control: no-cache\r\n"`), so a newly flashed console is never stale. Mongoose picks the `.gz` file and adds `Content-Encoding: gzip` itself when the browser sends `Accept-Encoding: gzip`. The console loads no external script, style or font; only `track.cover_url` artwork may be external and optional. The local fallback artwork is generated or inlined in `web/`. All console behaviour and presentation is governed by the UX companions (DESIGN.md, EXPERIENCE.md), not by this spine. That covers FR-1 progress display, FR-3/FR-4 fader and mute (restoring the last non-zero volume or 50%), FR-5 cards and the empty state, FR-7 themes and persistence, FR-8 mode isolation, FR-10 drawer, last payload and toasts, and NFR-4.

### AD-10 — Memory and connection budget

- **Binds:** NFR-1, NFR-2
- **Prevents:** heap fragmentation or growth across 48 h, and one bad client exhausting SRAM.
- **Rule:** Build with `-fno-exceptions -fno-rtti`. The core and adapters use fixed-capacity types (`std::array`, `std::string_view`, `core::FixedString<N>`) and never `new`, `malloc`, `std::string`, `std::vector` or `std::function` after init. Heap use is left to Mongoose's I/O buffers and TLS. Limits: at most **6** inbound HTTP connections (extras are closed on `MG_EV_ACCEPT`); outbound Spotify connections at most 2 (one per host, AD-7); `MG_IO_SIZE=2048`; `MG_MAX_RECV_SIZE=20480`; snapshot device list capped at **16** devices; strings truncated to their fixed capacity. Hard limits come from NFR-1 (520 KB SRAM, 4 MB flash); the numbers below are headroom targets inside them. Budget gate: peak RAM (static, stack high-water and heap high-water, exposed in `/api/diag`) ≤ **400 KB** of 520 KB, and image plus packed FS ≤ **2 MB** of flash. Re-measure these on the first prototype.

### AD-11 — Failure, backoff and recovery are one policy

- **Binds:** FR-12, FR-13, NFR-2, NFR-3
- **Prevents:** each adapter inventing its own retry loop, hammering Spotify, or hanging silently.
- **Rule:** `core::Backoff` is the only retry policy. A `429` honours `Retry-After` (status `rate_limited`, with the countdown in `retry_after_s`). Other transient failures (Wi-Fi down, TCP or TLS error, `5xx`, timeout) back off exponentially from 1 s to a 60 s cap with jitter, and reset on success. Wi-Fi reconnection is driven by Mongoose driver events, and polling resumes automatically. The hardware watchdog runs with an **8 s** timeout and is fed **only** at the top of the main loop. `watchdog_caused_reboot()` and the reset reason are reported in `/api/diag`. Debug builds only add `POST /api/debug/hang`, which spins forever to verify watchdog recovery for NFR-2; Release builds compile it out.

### AD-12 — Diagnostics and logging

- **Binds:** FR-10, NFR-2, NFR-5
- **Prevents:** secrets appearing in browser-visible payloads, and unbounded log memory.
- **Rule:** Logging goes through one `ports::Log` with levels. Output goes to USB stdio in Debug builds and to a fixed 4 KB RAM ring buffer in all builds. `/api/diag` returns uptime, reset reason, Wi-Fi/SNTP/Spotify status, backoff state, memory high-water marks, connection counts, the last 20 upstream outcomes (method, path without query, status, duration) and the log ring. `Secret` cannot be formatted (AD-6), so redaction holds by construction; no upstream response body is ever echoed.

### AD-13 — The core is host-testable; the firmware builds without secrets

- **Binds:** all, and SM-1
- **Prevents:** logic that can only be tested on hardware, and a build that needs real credentials to compile.
- **Rule:** One CMake project has two presets. `pico2_w` builds the firmware for Arm Cortex-M33 (`PICO_BOARD=pico2_w`, `PICO_PLATFORM=rp2350-arm-s`). `host` builds `src/core` and `src/ports` with fakes, plus GoogleTest tests under `tests/`. `src/core` must compile in both. Upstream JSON parsing is unit-tested against captured, redacted Spotify fixtures in `tests/fixtures/`. If `config.local` is missing, the firmware still builds with an empty config and boots into status `unprovisioned`.

## Consistency Conventions

| Concern | Convention |
| --- | --- |
| Language | C++20 for firmware and host. The only C is vendored Mongoose and the generated packed-FS file. |
| Naming | Types `PascalCase`; functions and variables `snake_case`; constants `kPascalCase`; files `snake_case.{hpp,cpp}`; one primary type per file. |
| Error handling | No exceptions. Core operations that report API failures return `std::optional<core::ApiError>`: empty means no error, and a value is the AD-5 error code. `core::ApiError` values map to the AD-5 `UPPER_SNAKE` vocabulary. |
| Time | `uint64_t` monotonic milliseconds from `ports::Clock::now_ms()` for all deadlines. Wall time (SNTP) is used only by TLS validation. |
| Spotify IDs | Spotify device IDs are opaque strings, compared exactly and never parsed. The active device is re-read from each snapshot, because Spotify device IDs can change. |
| Config | Keys are the `config.local` names (`WIFI_SSID`, `WIFI_PASSWORD`, `SPOTIFY_CLIENT_ID`, `SPOTIFY_REFRESH_TOKEN`). Read only through `ports::ConfigStore`; a rotated refresh token is written only through `ports::ConfigWriter`. |
| State mutation | Only `PlaybackModel` (by the poller), `CommandQueue` and `TokenManager` mutate their own state. Adapters deliver events to the core and never touch these objects' fields. |
| HTTP handlers | Thin: parse → call the core → serialize. No business rules in `adapters::http`. |

## Stack

| Name | Version |
| --- | --- |
| Raspberry Pi Pico 2 W (RP2350, Arm Cortex-M33 cores, 520 KB SRAM, 4 MB flash, CYW43439) | rev as shipped |
| Pico SDK | 2.3.1 |
| Mongoose (GPLv2) | 7.24 |
| Arm GNU Toolchain | 15.2.Rel1 |
| CMake | 4.3.4 |
| Ninja | 1.13.2 |
| picotool | 2.3.1 |
| Raspberry Pi Pico VS Code extension | 0.23.0 |
| GoogleTest (host tests only) | 1.18.0 |

## Structural Seed

```mermaid
flowchart LR
  subgraph LAN[Home LAN]
    B1[Browser: phone] -- HTTP :80 --> P
    B2[Browser: laptop] -- HTTP :80 --> P
    PC[PC PKCE helper, one-off] -. writes .-> CFG[config.local]
    CFG -. build + flash via VS Code Pico ext .-> P
  end
  subgraph P[Pico 2 W: core 0, one mg_mgr loop]
    HTTP[adapters::http] --> CORE[core: PlaybackModel, CommandQueue, UpstreamScheduler, Poller, TokenManager, Backoff]
    CORE --> SPOT[adapters::spotify]
    CORE --> STORE[adapters::store: A/B flash]
    PLAT[adapters::platform: Wi-Fi, SNTP, mDNS, watchdog] --> CORE
  end
  SPOT -- TLS 1.3 keep-alive --> API[api.spotify.com]
  SPOT -- TLS 1.3 --> ACC[accounts.spotify.com]
  PLAT -- UDP --> NTP[pool.ntp.org]
```

```mermaid
sequenceDiagram
  participant B as Browser
  participant H as http adapter
  participant Q as CommandQueue / UpstreamScheduler
  participant S as spotify adapter
  participant M as PlaybackModel
  B->>H: POST /api/next
  H->>Q: validate against snapshot and enqueue
  H-->>B: 202 {command_id}
  Q->>S: PUT/POST Spotify (single in-flight)
  S-->>Q: 2xx or error
  Q->>M: last_command = done or failed, request poll
  B->>H: GET /api/state (normal ~2.5 s poll)
  H-->>B: 200 snapshot (cached)
  Note over M: change is confirmed only when the poll shows it
```

Flash map (4 MB): `0x000000–0x1FFFFF` firmware and packed FS (≤ 2 MB budget) · `0x200000–0x3FCFFF` unused · `0x3FD000` store slot A · `0x3FE000` store slot B · `0x3FF000` kept free for the RP2350-E10 UF2 block.

```text
picoloco/
  CMakeLists.txt  CMakePresets.json      # presets: pico2_w, host
  config.local.example                   # committed template; config.local is git-ignored
  certs/roots.pem                        # AD-7 trust bundle
  third_party/mongoose/                  # vendored 7.24, unmodified
  src/core/                              # pure C++: model, queue, scheduler, poller, token, backoff, secret, result
  src/ports/                             # interfaces: Clock, Log, ConfigStore, ConfigWriter, SpotifyApi, Http
  src/adapters/{http,spotify,store,platform}/
  src/adapters/mongoose_config.h
  src/app/main.cpp                       # composition root + mg_mgr_poll loop
  web/                                   # console source (from mockup); packed at build
  tools/pack_web.py  tools/gen_config.py # host build steps; outputs only to build/
  tools/auth-helper/                     # PC PKCE helper (127.0.0.1 callback)
  tests/  tests/fixtures/                # host GoogleTest + redacted Spotify JSON
```

**Deployment and environments:** there is one runtime environment, the home LAN. Builds come in two kinds: Debug (USB stdio logs) and Release. Both are flashed through the VS Code Pico extension (picotool/UF2), and no OTA path exists (`MG_OTA_NONE`). The device is reachable at `picoloco.local` through Mongoose's mDNS responder (`mg_mdns_listen(&mgr, fn, "picoloco")`), with the IP printed on USB stdio as a fallback. Firmware binaries embed secrets and are never published.

## Capability → Architecture Map

| Capability | Lives in | Governed by |
| --- | --- | --- |
| FR-1 Now playing, FR-5 Discovery | `core::PlaybackModel`, `core::Poller`, `web/` | AD-3, AD-5 |
| FR-2 Transport, FR-3 Volume, FR-6 Transfer | `adapters::http` → `core::CommandQueue` → `adapters::spotify` | AD-4, AD-5 |
| FR-4 Mute | `web/` (volume commands) | AD-4 |
| FR-7 Presentation, FR-8 Modes | `web/`, packed FS | AD-9 |
| FR-9 Synchronization | `core::Poller`, `POST /api/sync`, `web/` poll loop | AD-3, EXPERIENCE.md |
| FR-10 Diagnostics | `/api/diag`, `ports::Log`, `snapshot.commands`, `web/` drawer | AD-5, AD-12, EXPERIENCE.md |
| FR-11 Provisioning | `tools/auth-helper` (PKCE, `127.0.0.1` callback, scopes `user-read-playback-state user-modify-playback-state`), `tools/gen_config.py`, `adapters::store` | AD-6, AD-8 |
| FR-12 Token renewal | `core::TokenManager`, `adapters::store` | AD-6, AD-7, AD-8 |
| FR-13 Failures | `core::Backoff`, `core::UpstreamScheduler` | AD-11 |
| NFR-1 Hardware, NFR-2 Reliability | all | AD-2, AD-10, AD-11 |
| NFR-4 Accessibility | `web/` | UX spines |
| NFR-5 Assets and trust | packed FS, `Secret` | AD-6, AD-9, AD-12 |

## Deferred

- **Auth-helper implementation language and UX.** It is an offline, one-off PC tool that only has to write `config.local` keys (AD-8). Decide when it is built.
- **Frontend build tooling beyond gzip** (minification, bundling). The output contract (AD-9) is fixed; tooling choice doesn't affect the firmware.
- **CYW43 power-management tuning and Wi-Fi country code.** Decide from the first prototype's latency measurements.
- **CI pipeline.** Not required for v1. If added, it builds both presets without `config.local` (AD-13).
- **Use of core 1.** Revisit only if measurement shows the TLS handshake starving HTTP serving.
- **Cover-art size choice** (which image URL from Spotify's array). This is a presentation choice in the snapshot builder.
- **Prototype verifications (owner: George, at first hardware prototype):** that Mongoose's built-in TLS completes the handshake with both Spotify hosts using AES-128-GCM; that `market=from_token` strips `available_markets` and keeps `/me/player` within `MG_MAX_RECV_SIZE`; that mDNS works; that the AD-10 RAM and flash budgets hold; and that a power cut during an A/B store write is recovered.
