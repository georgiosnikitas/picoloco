---
status: final
stepsCompleted: [1, 2, 3, 4]
inputDocuments:
  - docs/planning-artifacts/prds/prd-picoloco-2026-11-29/prd.md
  - docs/planning-artifacts/prds/prd-picoloco-2026-11-29/addendum.md
  - docs/planning-artifacts/architecture/architecture-picoloco-2026-11-29/ARCHITECTURE-SPINE.md
  - docs/planning-artifacts/ux-designs/ux-picoloco-2026-11-29/DESIGN.md
  - docs/planning-artifacts/ux-designs/ux-picoloco-2026-11-29/EXPERIENCE.md
---

# PicoLoco Planning

## Overview

This document provides the complete epic and story breakdown for picoloco, decomposing the requirements from the PRD, UX Design if it exists, and Architecture requirements into implementable stories.

## Requirements Inventory

### Functional Requirements

FR1: Now playing — Show track title, artist, artwork (or a local fallback), active device, playback status, elapsed time and duration. Read-only progress advances locally between polls, never exceeds duration, and stops while paused. When there is no playback, stale track information is cleared and an idle state is shown.
FR2: Transport — Previous, play/pause and next work via buttons and Left Arrow / Space / Right Arrow. The displayed play/pause action reflects confirmed playback state. Pending or accepted commands are never presented as confirmed playback changes; failures remain visible.
FR3: Volume — Provide a 0–100 fader with percentage readout, pointer dragging, and keyboard adjustment in steps of 5. A focused fader owns the arrow keys (they do not skip tracks). Volume controls are disabled for unsupported or missing active devices; a null volume is never replaced with an invented value.
FR4: Mute — Mute sets supported volume to 0; unmute restores the last nonzero volume, or 50% when none is known. Setting a positive volume clears mute. The mute button and the M shortcut behave identically.
FR5: Device discovery — Show available Spotify Connect devices in a responsive card grid with name, type, count and active selection. An empty list prompts the person to open Spotify on a phone, computer or speaker. Restricted devices are identified and cannot receive unsupported commands.
FR6: Device transfer — Selecting an eligible non-active device requests playback transfer. The active selection is confirmed only from returned playback state (no fixed animation delay); an unsuccessful transfer never leaves a false confirmed selection.
FR7: Presentation — Preserve the mockup's frosted-glass record/vinyl presentation, ambient artwork, Catppuccin Macchiato/Latte themes, desktop two-bay layout and stacked mobile layout. The theme button and T shortcut toggle the same setting; the choice survives reload.
FR8: Modes — The deployed console starts in Live mode. Simulator stays available in the debug drawer and never sends playback commands. A response from an earlier mode can never overwrite the current mode's displayed state.
FR9: Synchronization — Live state refreshes with non-overlapping polling about 2.5 s after the previous poll settles. Manual Sync requests a fresh snapshot through AD-3's coalesced polling, subject to its minimum-gap and active `Retry-After` rules. Changes made in Spotify elsewhere are reflected; an active volume drag is preserved until it settles.
FR10: Diagnostics — An initially collapsed drawer shows mode, connection/error status, manual Sync and the last console API payload. Short status toasts report actions and errors; retained diagnostics remain available afterwards. Acceptance is distinguished from completion. Credentials and tokens are redacted from all browser-visible responses.
FR11: Provisioning — One Spotify Premium account with playback permissions is used. Wi-Fi credentials, Spotify client ID and refresh token come from a private config file produced with a PC authorization helper. No setup or Spotify login screen exists on the Pico.
FR12: Token renewal — Access tokens are renewed automatically while authorization is valid. Returned replacement refresh tokens persist across restart; the existing token is retained if none is returned. Expired/revoked authorization stops affected commands and reports an error. After George reauthorizes on the PC and redeploys, the newly supplied token supersedes saved credentials.
FR13: Failures — Unavailable Wi-Fi/Spotify, no playback, no active device, restricted devices, unsupported volume and rate limits are handled without false success. Spotify's Retry-After is honored; if absent, bounded backoff is used. The system reconnects and resynchronizes after transient failures without a new deployment.
FR14: One-command deploy — One command builds the firmware and flashes it onto a USB-connected Pico 2 W, rebooting a Pico that runs PicoLoco into BOOTSEL itself. A failed build never flashes; a missing Pico or `picotool` is reported with a reason.
FR15: Release on tag — Pushing a release tag runs a GitHub Actions gate (host tests, unprovisioned Release and Debug firmware builds with every budget check, licensing and credential checks) and only a passing gate publishes a source-only GitHub release with no firmware binary attached.
FR16: Installable console (deferred) — The console can be added to a phone or desktop home screen and opened like an app. Blocked on a decision: a true PWA needs HTTPS on the Pico, and manifest/icon requests compete with the six-connection cap (UX-DR29, AD-10).

### NonFunctional Requirements

NFR1: Hardware — Firmware, console assets and persistent data fit within 4 MB flash; total peak static, stack and heap usage fits within 520 KB SRAM. No extra computer or relay is needed during normal operation.
NFR2: Reliability — 48 hours of normal connected operation with periodic commands and token renewals completes without an unplanned reboot or memory exhaustion. Watchdog recovery from an injected hang is verified separately.
NFR3: Performance — Several seconds of latency is acceptable; reliable commands matter more than subsecond response. Requests are bounded and pending/failure status is exposed. The mockup's illustrative timeout is not a required target.
NFR4: Accessibility — Buttons and fader support keyboard operation, visible focus and accessible labels/state. Status changes are announced to assistive technology. Global shortcuts do not intercept form input or modified shortcuts. Reduced-motion behavior is preserved; no horizontal overflow on mobile or desktop.
NFR5: Assets and trust — Essential HTML, styles, scripts and fallback artwork are served locally with no CDN dependencies. Optional Spotify artwork downloads are never required for operation. Credentials are never served to browsers or committed to version control. The LAN is the access boundary; guests intentionally share account control.
NFR6: Code health — GitHub code scanning (CodeQL, including code-quality queries) and secret scanning report zero open findings on the default branch; findings are fixed in code, and dismissed only as proven false positives with the reason recorded.
NFR7: Documentation — `README.md` stays short (what PicoLoco is, build, flash, test, release, where to find more) and links to the planning artifacts and `docs/` rather than repeating them.

Success metrics to verify through stories:
- SM1: Playback/device tests on eligible devices reach the intended confirmed state; injected faults produce visible failure, not success (validates FR2–FR6, FR13).
- SM2: The console passes the 48 h endurance test and remains usable with external artwork unavailable (validates FR12, NFR2, NFR5).
- Counter-metric: apparent speed or freshness is never improved through false success, excessive Spotify polling or resource exhaustion.

### Additional Requirements

**Project foundation (no external starter template — affects Epic 1 Story 1):**

- Greenfield repository. Scaffold one CMake project with `CMakePresets.json` exposing two presets: `pico2_w` (firmware, `PICO_BOARD=pico2_w`, `PICO_PLATFORM=rp2350-arm-s`) and `host` (builds `src/core` + `src/ports` with fakes and GoogleTest 1.18.0 tests under `tests/`) (AD-13).
- Directory layout per the Structural Seed: `src/core/`, `src/ports/`, `src/adapters/{http,spotify,store,platform}/`, `src/adapters/mongoose_config.h`, `src/app/main.cpp`, `web/`, `tools/`, `tools/auth-helper/`, `tests/`, `tests/fixtures/`, `certs/roots.pem`, `third_party/mongoose/`, `config.local.example`.
- Pinned stack: Pico SDK 2.3.1, Mongoose 7.24 (vendored unmodified), Arm GNU Toolchain 15.2.Rel1, CMake 4.3.4, Ninja 1.13.2, picotool 2.3.1, VS Code Pico extension 0.23.0, GoogleTest 1.18.0. C++20; only C is vendored Mongoose and the generated packed-FS file.
- Firmware builds without secrets: if `config.local` is missing it builds with an empty config and boots into status `unprovisioned` (AD-13).
- `config.local` and every generated header stay in the git-ignored build directory; `.gitignore` must exclude `config.local` (currently it does not) (AD-6).
- Licensing: the firmware is GPLv2-encumbered by Mongoose; `LICENSE`/`README` must say so before the first release (current `LICENSE` is MIT) (AD-1).

**Architecture invariants:**

- Hexagonal layering: `core` (std headers only, freestanding-safe) ← `ports` ← `adapters` ← `app` composition root; core never includes Mongoose or Pico SDK. Namespaces `picoloco::{core,ports,adapters::*,app}`.
- AD-1: Mongoose is the only network/TLS/HTTP/JSON stack. Fixed `mongoose_config.h` settings (`MG_ARCH_PICOSDK`, `MG_ENABLE_TCPIP=1`, `MG_ENABLE_DRIVER_PICO_W=1`, `MG_ENABLE_LWIP=0`, `MG_TLS_BUILTIN`, `MG_OTA_NONE`, `MG_ENABLE_PACKED_FS=1`). Link only `pico_cyw43_driver`, `pico_cyw43_arch_none`, `pico_rand`; never lwIP or mbedTLS. JSON via `mg_json_get_*` / `mg_snprintf` / `mg_print_esc` only, except `json_text.cpp` manually decodes JSON string escapes because `mg_json_get_str` allocates and `mg_json_unescape` mishandles `\u` escapes.
- AD-2: Single thread on core 0, one `mg_mgr_poll(&mgr, 10)` loop; no FreeRTOS, no core 1, no blocking/sleep/sync network in handlers; long work is a state machine. Only exception: flash write via `flash_safe_execute`.
- AD-3: `core::PlaybackModel` is the single cached snapshot; only writer is `core::Poller`. Poll `/v1/me/player?market=from_token&additional_types=track` ~2.5 s after previous settles; `/v1/me/player/devices` every 10 s. A poll is requested for both kinds when a command is accepted by Spotify or Sync arrives, subject to a 2.5 s minimum send gap per kind and any active Spotify `Retry-After`; repeated requests coalesce and in-flight polls absorb them. Polls never overlap. Poller pauses after 60 s without `/api/state` calls. Browser reads never trigger upstream requests.
- AD-4: Commands validated against the snapshot → `core::CommandQueue` → `202 {"v":1,"command_id":n}`. One pending command per class (`transport`, `volume`, `device`), latest wins, in-flight never cancelled. `core::UpstreamScheduler` allows exactly one upstream request in flight, priority token refresh > commands > polls. On 401: one refresh then one retry. Revalidate at dispatch. Command states `queued → sent → done | failed | superseded`; `done` = Spotify accepted, not confirmed. uint32 command IDs per boot. Mute is browser-side volume commands; no server mute state.
- AD-5: Console API contract v1 — all JSON with `"v":1`, snake_case, `*_ms` times, integer volume 0–100. Endpoints `GET /api/state`, `POST /api/{play,pause,next,prev}`, `POST /api/volume?percent=`, `POST /api/device?id=`, `POST /api/sync`, `GET /api/diag`, `GET /*` assets. Snapshot fields (`status` enum of 10 values, `seq`, `age_ms`, `retry_after_s`, `track{title,artist,cover_url,duration_ms}|null`, `progress_ms`, `active_device_id`, `volume{supported,percent}`, `devices[{id,name,type,active,restricted,supports_volume}]`, `commands`). Error envelope and HTTP mapping (400/404/409/429/503) and post-acceptance upstream error codes. Mutating POSTs require `X-PicoLoco-Request: 1`; markerless POSTs are rejected before side effects and OPTIONS preflights are not approved. This browser CSRF measure is not authentication and leaves the LAN as the access boundary. Field changes bump `v`.
- AD-6: `core::TokenManager` sole holder of access token (RAM only) and sole caller of the Spotify token endpoint (PKCE refresh, no secret). Refresh 300 s before expiry; persist a rotated refresh token via `ports::ConfigWriter` only when it differs from the current one; keep old if omitted; `invalid_grant` latches `auth_expired` for the rest of the boot (RAM only: a same-generation restart retries the stored token once; a new config generation recovers). All credentials wrapped in `core::Secret<N>` (no formatter/stream/serializer; `expose()` only in adapter request builders).
- AD-7: SNTP (`pool.ntp.org`) on boot and every 6 h; no Spotify TLS before first sync (status `starting`). TLS always verifies with bundled `certs/roots.pem` (DigiCert Global Root G2, Starfield Root CA G2) and host name; `skip_verification` forbidden. At most one keep-alive TLS connection per host, lazily reopened. 10 s deadline per upstream request.
- AD-8: A/B config store in the two 4 KB flash sectors before the last (`0x3FD000`, `0x3FE000`), excluded from the image; the firmware build fails on overlap. The last sector (`0x3FF000`) stays free, never erased or programmed by the store, because the RP2350-E10 block in every UF2 can erase it. Record `{magic, layout_version, token_length, seq, config_generation, refresh_token, crc32}`; Wi-Fi and client ID always come from the compiled config. Write to the other slot with `seq+1`; boot reads highest valid. CMake-generated `config_generation` hash from `config.local`; mismatch or no valid record → provision compiled values. Apart from provisioning, the store writes only on `ConfigWriter::persist_refresh_token`, which `TokenManager` calls only with a changed token; the slots are also the SDK's default BTstack flash bank. Only `adapters::store` touches flash, inside `flash_safe_execute` from a `__not_in_flash_func` function.
- AD-9: Console source in `web/`; host build step (`tools/pack_web.py`) gzips every file into Mongoose packed FS as `<name>.gz`; served via `mg_http_serve_dir` with `Cache-Control: no-cache`. No external scripts/styles/fonts; only `track.cover_url` artwork may be external. Simulator stays entirely client-side.
- AD-10: `-fno-exceptions -fno-rtti`; fixed-capacity types only after init (no `new`/`malloc`/`std::string`/`std::vector`/`std::function`). Max 6 inbound HTTP connections (extras closed on accept), max 2 outbound; `MG_IO_SIZE=2048`; `MG_MAX_RECV_SIZE=20480`; device list capped at 16; strings truncated. Budget gate: peak RAM ≤ 400 KB, image + packed FS ≤ 2 MB.
- AD-11: `core::Backoff` is the only retry policy: 429 honors `Retry-After` (status `rate_limited`, `retry_after_s` countdown); other transient failures back off exponentially 1 s → 60 s cap with jitter, reset on success. Wi-Fi reconnect via Mongoose driver events. Hardware watchdog 8 s, fed only at top of the main loop; reset reason in `/api/diag`. Debug-only `POST /api/debug/hang`, compiled out of Release.
- AD-12: One `ports::Log` with levels → USB stdio (Debug) and fixed 4 KB RAM ring (all builds). `/api/diag` returns uptime, reset reason, Wi-Fi/SNTP/Spotify status, backoff state, memory high-water marks, connection counts, last 20 upstream outcomes (method, path without query, status, duration) and the log ring. No upstream response body ever echoed.
- AD-13: Core is host-testable; upstream JSON parsing unit-tested against captured, redacted Spotify fixtures in `tests/fixtures/`.

**Conventions:** `PascalCase` types, `snake_case` functions/variables/files, `kPascalCase` constants, one primary type per file; no exceptions — fallible functions return `core::Result<T>` with `core::Error{code,message}` using AD-5 codes; monotonic `uint64_t` ms from `ports::Clock::now_ms()`; Spotify device IDs opaque and re-read from each snapshot; config keys `WIFI_SSID`, `WIFI_PASSWORD`, `SPOTIFY_CLIENT_ID`, `SPOTIFY_REFRESH_TOKEN` read only via `ports::ConfigStore`, and a rotated refresh token written only via `ports::ConfigWriter`; HTTP handlers thin (parse → core → serialize).

**Tooling and deployment:**

- `tools/gen_config.py` generates the config header and `config_generation` hash into `build/` only.
- `tools/auth-helper/`: PC Authorization Code + PKCE helper with explicit `127.0.0.1` callback, scopes `user-read-playback-state user-modify-playback-state`, writes `config.local` keys (language/UX deferred).
- Deployment via VS Code Pico extension (picotool/UF2), Debug and Release builds, no OTA. mDNS responder `picoloco.local` via `mg_mdns_listen`; IP printed on USB stdio as fallback. Firmware binaries embed secrets and are never published.

**Prototype verifications (George, first hardware prototype):** Mongoose built-in TLS handshake with both Spotify hosts (AES-128-GCM); `market=from_token` keeps `/me/player` within `MG_MAX_RECV_SIZE`; mDNS works; AD-10 RAM/flash budgets hold; power cut during A/B write recovers; device restrictions and token persistence behave as documented.

### UX Design Requirements

UX-DR1: Design tokens — Implement all DESIGN.md tokens as CSS custom properties: Catppuccin Macchiato colors (default) with every `-latte` sibling, glass surfaces, shadows, ambient filter/opacity/default RGB, dot-grid, radii scale (xs 4 → chassis-wide 24, full), spacing scale (4–22px, chassis max 440/1040px), and motion timings/easing (`cubic-bezier(0.22, 1, 0.36, 1)`). The Latte theme swaps each token for its sibling; no `prefers-color-scheme` switching.
UX-DR2: Latte contrast substitutions — In Latte, status text uses `green/peach/teal/mauve/red-text-latte` variants (≥ 4.5:1), small secondary text uses `subtext1-latte` (never `subtext0`), and the focus ring uses `focus-ring-latte`; LEDs, borders, glows and gradients keep palette hues.
UX-DR3: Typography — System sans and mono stacks only (no web fonts); mono with tabular figures for time, volume, keycaps, mDNS address and diagnostics. Track title is the only `h1` (20px, 23px at ≥ 840px, weight 800, single line with ellipsis); type roles `track-artist`, `brand`, `label`, `meta`, `device-meta`, `readout`, `time`, `keycap`, `code` per tokens; no all-caps except keycaps.
UX-DR4: Responsive layout — Mobile-first stacked column (440px max: header → Now Playing bay → Controls bay [Progress → Controls → Volume → Devices] → Debug dock) below 840px; 1040px two-bay "studio console" at ≥ 840px with larger padding/corners, bigger sleeve and two-column drawer; device grid drops to one column at ≤ 350px. Fluid sleeve `clamp(166px, 46vw, 196px)` / wide `clamp(190px, 22vw, 250px)`. Crust page background with 18px dot grid. No horizontal overflow from 320px up.
UX-DR5: Elevation & glass — Ambient backdrop (artwork blurred 64px, saturated, vignette; opacity 0.42 Macchiato / 0.16 Latte), chassis with 18px backdrop blur and large soft shadow (solid chassis background fallback when `backdrop-filter` is unsupported), recessed wells with inset shadow, proud controls with drop shadow and 1px specular rim, faint mauve glow on play key and active device, sleeve casting strongest shadow with ambient-colored stage glow.
UX-DR6: Header component — Brand mark (mauve ring, green dot), `PicoLoco` wordmark, mDNS badge with connection LED and `picoloco.local` in mono, theme pill (moon/sun icon, `Macchiato`/`Latte` label, `T` keycap) with 44px hit area.
UX-DR7: Status LED component — 8px dot: green pulsing (playing/connected), peach steady (paused/pending/connecting), red steady (error, unreachable, auth expired; persists while condition lasts), off/`surface2` (idle device). Decorative; meaning always also in text.
UX-DR8: Now Playing stage — Status label (`Now Playing` green / `Paused` peach), teal active-output pill (speaker icon, device name or `No Active Device`), sleeve with artwork, vinyl that slides out (0.65s) and spins (14s/turn) while playing and tucks in when paused, 5-bar visualizer, title + artist; `Simulator` tag next to the status label in Simulator mode.
UX-DR9: Fallback artwork — Generated inline SVG cover in the current theme palette using the four mockup designs (heptagram, tuning fork, peaks, oscilloscope), chosen deterministically from the track so a song always gets the same cover; used when no artwork URL or image load fails; regenerates on theme change; feeds the ambient backdrop.
UX-DR10: Ambient color — `--ambient-rgb` tints stage glow, progress glow and vignette; sampled from current artwork when pixel reads are allowed, else fallback cover's main color, else default mauve RGB; swaps over 0.65s.
UX-DR11: Visualizer — Five 4×14px bars in a 26px pill with pink → mauve → teal gradient, bouncing out of phase while playing; frozen at 24% height in `surface2` when paused; decorative and not audio-driven.
UX-DR12: Progress card — 6px read-only rail on crust (no thumb), fill gradient mauve → pink → lavender with ambient glow, mono `MM:SS` elapsed and total; displayed progress = `min(duration_ms, progress_ms + (status==playing ? age_ms + time since response : 0))`, advancing every second; `role="progressbar"` with `aria-valuetext` like `2:48 of 11:53`.
UX-DR13: Transport keys — Three keys in a 1 : 1.38 : 1 grid, 56px tall; Prev/Next glass, Play/Pause solid mauve with crust icon; keycaps `←`, `Space`, `→`. Press → pending (`aria-busy="true"`, peach 1.5px border, keycap 60%) with toast `Sending…`; on acceptance `Sent — waiting for Spotify…` and next poll requested; after 3s `Still waiting for Spotify…`; unconfirmed after ~10s → pending clears + failure note; rejection → pending clears immediately with red toast + failure note. Icon/label/title change only on confirmed state. Keys stay usable while pending; latest press wins. `aria-label` `Previous track` / `Play`|`Pause` (confirmed) / `Next track`. Confirmed toasts `Next: <title>` / `Previous: <title>`.
UX-DR14: Failure note — One line of red `meta` text (`red-text-latte` in Latte) with a small red LED under the Controls card naming the last failed action in plain words (e.g. `Next didn't go through — Spotify didn't confirm it.`); persists until the next successful command; announced when it appears.
UX-DR15: Volume fader — 46px housing with 5px slot, lavender → mauve fill, 22×28 mauve-bordered cap with grip lines, 21 ticks (every fifth taller); mono readout (`74%`, red `Muted`, `—` unavailable). Pointer drag with pointer capture (`touch-action: none` only here), ~120ms debounced sends during drag and final value on release; a drag in progress is never overwritten by a poll. Focused keys: Left/Down −5, Right/Up +5, Home 0, End 100. Readout follows the hand immediately but stays pending (peach) until a poll confirms; on failure fader and readout snap back to confirmed value with red toast. `role="slider"`, `aria-valuenow`, `aria-valuetext` (`74 percent`, `Muted`), `aria-disabled`. Hit area extended to 44px. Disabled state: 40% opacity, cap loses mauve border, helper line `Volume not available on this device.`
UX-DR16: Mute key — 46px key with `M` tag, red border when muted, `aria-pressed`; mutes to 0 remembering last nonzero level, unmute restores it or 50%; any positive volume clears mute; pending until confirmed and reverts on failure; disabled whenever the fader is.
UX-DR17: Device card & grid — 50px min-height glass card, 30px icon box with type icon (computer, phone, TV, AVR, cast, speaker), 12px/700 name with ellipsis, meta line, trailing LED; count badge `N available`. Active: mauve border/tint/shadow, green `Active` meta, pulsing LED, `aria-pressed="true"`. Tap eligible non-active → `Connecting…` (peach border/LED) + toast `Switching to <name>…`; Active only when a poll confirms → toast `Playing on <name>`; unconfirmed within ~10s → revert to previous device + toast `Couldn't switch to <name>.` Tapping the active card does nothing. Restricted: disabled styling, lock glyph instead of LED, meta `Restricted`, `aria-disabled` + description; tap → toast `<name> can't be controlled from here.` Empty state: dashed box `No devices found — open Spotify on your phone, computer, or speaker.` with `0 available`; first load `Looking for devices…`.
UX-DR18: Debug dock & Diagnostics drawer — Full-width 44px dock (bug icon, `Debug`, mode pill `Live` mauve / `Simulator` green, mono status pill red on error and counting down when rate limited, rotating chevron), `aria-expanded`, collapsed by default with contents inert and out of tab order when collapsed. Drawer: mode segmented switch (`aria-pressed`), `↻ Sync` button, status banner with 3px left border (green/peach/red; not a live region; explains PC helper + redeploy when auth expired; retains last error after recovery), `Last Payload` JSON box on crust with syntax colors (keys lavender, strings green, numbers peach, booleans mauve); two columns at ≥ 840px; unfolds 0.32s.
UX-DR19: Toast — Bottom-centered, mantle with mauve border, LED in message tone (green success, peach pending, red failure, mauve neutral), slides up 80px in 0.25s, z-index 50; one at a time, a new toast replaces the current and restarts its ~2.1s timer; region `role="status"` `aria-live="polite"`. Persistent conditions are never left to toasts alone.
UX-DR20: Interaction state appearance — Hover (glass brightens to control-hover, lavender border), Pressed (`translateY(1–2px) scale(0.96–0.98)`, 0.1s tactile), Focus (`:focus-visible` 2px lavender / `focus-ring-latte` outline, 2px offset, outside play-key glow), Pending (peach border, keycap 60%, no icon swap; peach volume readout), Disabled (40% opacity, no hover/press, `not-allowed`), Restricted device, Transferring device, Error in title area (title in `text`, artist in red, vinyl tucked, visualizer frozen) — matching `mockups/key-states.html`.
UX-DR21: Blocking & status state patterns — Implement each with exact copy, using the title/artist lines (no new banner), header LED color, vinyl tucked/visualizer frozen: First load (`Connecting…` / `picoloco.local`, controls disabled, LED peach); Playing; Paused; Idle (`Spotify Idle` / `Pick a speaker below to start.`, track info cleared, transport disabled except Play with an active device); No active device (pill `No Active Device`, artist `No speaker is active — pick one below.`, transport+volume disabled, grid usable); Restricted active device (`<name> can't be controlled from here.`); Volume unavailable; Rate limited (peach toast `Spotify asked us to slow down — retrying in Ns.`, commands disabled until retry); Pico unreachable (`Can't reach picoloco` / `Check the Wi-Fi. Retrying…`, LED red until next success, client poll backoff); Spotify unavailable (`Spotify isn't responding` / `Retrying…`); Authorization expired (`Spotify needs re-authorizing` / `George has to update the Pico.`, all controls disabled, no page retry loop); Artwork unavailable (generated cover); Simulator; Recovered (green toast `Back online`, last error kept in drawer). "Controls disabled" = transport, mute, fader; theme toggle, dock and drawer always usable; device cards usable unless restricted or Pico unreachable/unauthorized.
UX-DR22: Global keyboard shortcuts — `Space` play/pause, `←` previous, `→` next, `M` mute, `T` theme, working regardless of focus except: with Ctrl/Cmd/Alt held; in form fields; a focused button keeps Space/Enter (Space on a focused device card selects it) while ←/→/M/T still work; a focused fader keeps arrows; auto-repeat ignored.
UX-DR23: Client polling & mode isolation — Live `GET /api/state` ~2.5s after the previous poll settles, never overlapping; paused while tab hidden and run immediately on visibility; Sync waits for an in-flight poll rather than starting another; mode switch cancels in-flight polls and ignores late responses from the old mode; `Connected to Live Pico API` toast only after the first successful Live response; client-side backoff on unreachable with automatic recovery.
UX-DR24: Simulator mode — Fully client-side fake devices and tracks; never sends commands to the Pico; dock pill and `Simulator` tag make it unmistakable.
UX-DR25: Theme toggle behavior — Button or `T` flips Macchiato ↔ Latte, persists in browser storage across reloads, toast names the theme, `aria-pressed` true for Latte, colors fade over 0.28s, fallback artwork regenerates.
UX-DR26: Accessibility floor — Keyboard reading order header → transport → mute → fader → device cards → dock; `:focus-visible` ring on every control; `lang="en"`, `main`, labelled sections, single `h1`; announce blocking-state changes (unreachable, auth expired, recovered) once and track changes made elsewhere (`Now playing <title> by <artist>`); touch targets ≥ 44px (theme pill and fader extended with invisible padding; only drawer mode/Sync buttons exempt at 30–32px).
UX-DR27: Reduced motion — Under `prefers-reduced-motion`, remove vinyl spin/slide, visualizer bounce, LED pulse, toast slide, drawer/chevron animation and color fades; state changes appear instantly.
UX-DR28: Voice, tone & microcopy — Plain, friendly copy with no HTTP codes or technical terms on the main surface (detail only in the drawer); keep mockup microcopy verbatim (`Now Playing`, `Paused`, `No Active Device`, `N available`, `Active`, `Muted`, `Volume N%`, `Next: <title>`, `Previous: <title>`, `Switching to <name>…`, `Playing on <name>`, empty-devices copy); single `…` character everywhere; status colors always paired with a word.
UX-DR29: Browser/platform support — Current Safari (iOS/macOS), Chrome and Firefox; plain HTTP on the LAN; no service worker or offline cache; stale tabs recover via unreachable → recovered states.

### FR Coverage Map

FR1: Epic 1 - Show live playback, artwork, active device and locally advancing progress.
FR2: Epic 1 - Control transport and report pending, accepted and confirmed states honestly.
FR3: Epic 1 - Adjust supported volume with pointer and keyboard controls.
FR4: Epic 1 - Mute and restore the prior nonzero volume or 50% fallback.
FR5: Epic 1 - Discover eligible and restricted devices with clear empty states.
FR6: Epic 1 - Transfer playback and confirm selection from observed playback state.
FR7: Epic 1 - Deliver the responsive frosted-glass console, themes and persisted theme choice.
FR8: Epic 1 - Start in Live mode and keep Simulator isolated from real playback commands.
FR9: Epic 1 - Synchronize from a shared cached state with non-overlapping polling and manual Sync.
FR10: Epic 1 - Provide diagnostics, action feedback and redacted browser-visible data.
FR11: Epic 1 - Provision one Spotify account through private config and a PC authorization helper.
FR12: Epic 1 - Renew access tokens, persist replacement refresh tokens and recover from reauthorization.
FR13: Epic 1 - Handle service/device/rate-limit failures visibly and recover from transient faults.
FR14: Epic 2 - Build and flash the Pico with one command.
FR15: Epic 2 - Gate every release tag in GitHub Actions and publish source-only releases.
FR16: Epic 2 - Installable console, deferred pending a decision (Story 2.5).

## User-Value Breakdown

### Epic 1: Control Spotify from the PicoLoco console

A household member can use the deployed LAN console to see live playback, choose an eligible output, and control playback and volume with truthful feedback. George can provision and reauthorize the Pico; transient failures recover without redeployment. Simulator remains isolated and is never evidence of live success.

**FRs covered:** FR1–FR13.

**Delivery guardrails:** Completion requires live commands confirmed by later playback state; visible failures rather than false success; credentials absent from browser responses and version control; local fallback assets; and evidence for the hardware budgets, 48-hour endurance and watchdog recovery. Map UX and cross-cutting NFRs into story acceptance criteria rather than treating them as deferred polish.

### Story 1.1: Scaffold secret-free Pico and host builds

As a contributor,
I want a reproducible Pico firmware and host-test foundation,
So that the device can be built and core behavior tested without real credentials.

**Requirements:** Architecture AD-1, AD-2, AD-13; NFR1, NFR5.

**Acceptance Criteria:**

**Given** a clean checkout and the supported host toolchain  
**When** I configure and build the `host` preset  
**Then** `src/core` and `src/ports` compile as C++20 and the GoogleTest 1.18.0 host suite runs with fakes  
**And** core code has no Mongoose or Pico SDK dependencies.

**Given** the supported Pico SDK 2.3.1 toolchain  
**When** I configure and build the `pico2_w` preset  
**Then** it produces firmware for `PICO_BOARD=pico2_w` and `PICO_PLATFORM=rp2350-arm-s`  
**And** Mongoose 7.24 is vendored under `third_party/mongoose/` and the build uses Arm GNU Toolchain 15.2.Rel1, CMake 4.3.4 and Ninja 1.13.2.

**Given** the firmware target  
**When** it is compiled and linked  
**Then** `src/adapters/mongoose_config.h` sets `MG_ARCH=MG_ARCH_PICOSDK`, `MG_ENABLE_TCPIP=1`, `MG_ENABLE_DRIVER_PICO_W=1`, `MG_ENABLE_LWIP=0`, `MG_TLS=MG_TLS_BUILTIN`, `MG_OTA=MG_OTA_NONE` and `MG_ENABLE_PACKED_FS=1`  
**And** Mongoose is the only network, TLS, HTTP and JSON stack, linked only with the allowed Pico libraries (`pico_cyw43_driver`, `pico_cyw43_arch_none` and `pico_rand`), with no lwIP or mbedTLS libraries.

**Given** no `config.local` exists  
**When** the firmware is configured, built and booted  
**Then** it builds with empty config and reports `unprovisioned`  
**And** generated config headers remain in the ignored build directory and `config.local` is git-ignored.

**Given** the firmware starts  
**When** its event loop runs  
**Then** application work is driven on core 0 by one non-blocking `mg_mgr_poll(&mgr, 10)` loop  
**And** the v1 build does not use FreeRTOS, core 1 application code or blocking network calls in handlers.

**Given** the project is scaffolded  
**When** its source layout is inspected  
**Then** the architecture's `src/core/`, `src/ports/`, `src/adapters/`, `src/app/`, `web/`, `tools/` and `tests/` directories exist  
**And** the host build can test core and ports independently of Pico hardware
**And** `ports::ConfigStore` is defined as a port with a host fake and a compiled-config adapter, so later code reads configuration through the port rather than generated headers directly.

### Story 1.2: Generate private Spotify provisioning config

As George,
I want the PC authorization helper to create the Pico's private Spotify configuration,
So that I can provision one Spotify account without a login screen or credentials exposed on the device's web console.

**Requirements:** FR11; NFR5; Architecture AD-6.

**Acceptance Criteria:**

**Given** George has a Spotify application client ID and an eligible Premium account  
**When** he runs the one-off PC authorization helper  
**Then** it uses Authorization Code with PKCE and a loopback callback bound to `127.0.0.1`  
**And** it requests `user-read-playback-state` and `user-modify-playback-state` without requiring a client secret.

**Given** Spotify authorization succeeds  
**When** the helper writes the provisioning file  
**Then** it emits the keys `WIFI_SSID`, `WIFI_PASSWORD`, `SPOTIFY_CLIENT_ID` and `SPOTIFY_REFRESH_TOKEN` in the expected `config.local` format  
**And** it does not print or expose credential values in browser-visible output.

**Given** a fresh or existing working tree  
**When** provisioning config and generated headers are created  
**Then** `config.local` and generated headers are excluded from version control, while `config.local.example` contains only placeholder values  
**And** generated headers are written only under the ignored build directory.

**Given** a valid `config.local` is available<br>
**When** `tools/gen_config.py` prepares the firmware build<br>
**Then** it generates the config header and `config_generation` hash under the ignored build directory<br>
**And** the hash changes when the provisioned configuration changes.

**Given** a user opens the Pico console after provisioning  
**When** they use the console  
**Then** there is no Spotify login or on-device setup screen  
**And** the browser receives no Wi-Fi credentials, client ID or refresh token.

### Story 1.3: Bring the Pico online over trusted Wi-Fi

As George,
I want the Pico to join my home network and establish trusted time and TLS,
So that it can communicate with Spotify securely and remain discoverable on the LAN.

**Requirements:** FR11; NFR1; Architecture AD-2, AD-7.

**Acceptance Criteria:**

**Given** valid Wi-Fi credentials are available through `ports::ConfigStore`  
**When** the Pico boots  
**Then** its Mongoose Pico W driver joins the configured network without blocking the event loop  
**And** Wi-Fi loss and recovery are handled through driver events rather than a blocking retry loop.

**Given** the Pico has booted  
**When** network time is initialized and maintained  
**Then** Mongoose SNTP synchronizes against `pool.ntp.org` on boot and every six hours  
**And** no Spotify TLS connection is started before the first successful time sync, with the system remaining in `starting` until then.

**Given** a Spotify TLS connection is opened  
**When** the server certificate is validated  
**Then** the connection uses the bundled roots for `api.spotify.com` and `accounts.spotify.com`, validates the hostname, and never skips verification  
**And** at most one keep-alive TLS connection per host is retained and upstream requests have a 10-second deadline.

**Given** the Pico is connected to the LAN  
**When** a browser or owner looks for it  
**Then** the Mongoose mDNS responder advertises `picoloco.local`  
**And** the Pico's IP address is printed on USB stdio as a fallback.

### Story 1.4: Preserve provisioned credentials safely across restarts

As George,
I want configuration and rotated refresh credentials to survive restarts and interrupted writes,
So that the Pico recovers safely and a redeployment with new credentials takes effect.

**Requirements:** FR12; NFR1, NFR2; Architecture AD-8.

**Acceptance Criteria:**

**Given** the Pico boots with two reserved flash sectors  
**When** the config store reads its records  
**Then** it selects the highest-sequence valid record after checking magic, layout version and CRC32  
**And** the firmware image is prevented from overlapping the reserved sectors at `0x3FD000` and `0x3FE000`  
**And** the store never uses the last sector (`0x3FF000`), so the RP2350-E10 block in a copied UF2 cannot erase a record.

**Given** the compiled `config_generation` is absent from storage or differs from the stored generation  
**When** the Pico initializes its config store  
**Then** compiled provisioning values supersede stored values and are written as a new valid record  
**And** a redeployment with changed credentials is not overridden by stale saved credentials.

**Given** the compiled and stored config generations match  
**When** the Pico boots  
**Then** the highest valid stored record supplies the persisted refresh token  
**And** a torn or interrupted write leaves the previous valid record available after reboot.

**Given** a refresh token needs to be persisted  
**When** the store writes a new record  
**Then** it writes the other sector with sequence `seq + 1` and a CRC32  
**And** only the store adapter calls flash erase/program, inside `flash_safe_execute` from RAM-resident code.

### Story 1.5: Renew Spotify access and handle expired authorization

As George,
I want Spotify access tokens renewed safely and revoked authorization reported clearly,
So that playback remains available while authorization is valid and does not retry forever when reauthorization is needed.

**Requirements:** FR12; Architecture AD-4, AD-6.

**Acceptance Criteria:**

**Given** the Pico has valid Spotify refresh credentials  
**When** an access token is within 300 seconds of expiry  
**Then** `core::TokenManager` refreshes it using the Spotify refresh-token grant and client ID without a client secret  
**And** the access token exists only in RAM and credentials are exposed only inside adapter request construction.

**Given** an upstream Spotify request returns 401  
**When** the scheduler handles the response  
**Then** it runs one token refresh and retries the original request once  
**And** no parallel or repeated refresh path is started for that request.

**Given** Spotify returns a replacement refresh token  
**When** token renewal succeeds  
**Then** the new refresh token is persisted through `ports::ConfigWriter`  
**And** if Spotify omits a replacement token, the previously stored token is retained.

**Given** Spotify rejects the refresh token with `invalid_grant`  
**When** the token manager processes the response  
**Then** it latches `auth_expired` and stops upstream calls for the rest of the boot; a restart with the same config generation makes one more attempt with the stored token, and a boot with a new config generation recovers  
**And** the token manager exposes the `auth_expired` state to the application layer without exposing token values.

**Given** diagnostics or logs are generated  
**When** token-related events are recorded  
**Then** credentials and upstream response bodies are never serialized, formatted or echoed.

### Story 1.6: See live playback and progress

As a household member,
I want to see the current track, playback status, output and progress in PicoLoco,
So that I know what is playing without opening Spotify.

**Requirements:** FR1, FR9; NFR3, NFR5; Architecture AD-3, AD-5, AD-9; UX-DR8–12.

**Acceptance Criteria:**

**Given** the Pico has completed time sync and Spotify authorization  
**When** the poller requests the current playback state  
**Then** it requests `/v1/me/player?market=from_token&additional_types=track`, parses the response into the single cached `PlaybackModel` snapshot and exposes it through `GET /api/state` with `v:1`, snake_case keys, millisecond time fields and the defined snapshot fields<br>
**And** browser state reads use the cache and never start an upstream Spotify request.

**Given** Spotify reports a track as playing or paused  
**When** the browser renders the snapshot  
**Then** the Now Playing surface shows title, artist, artwork or local fallback, active output, status, elapsed time and duration  
**And** progress advances locally only while playing and is clamped to the track duration.

**Given** Spotify reports no current playback  
**When** the poller updates the snapshot  
**Then** status is `idle`, `track` is `null`, `progress_ms` is `0`, and stale track/device presentation is cleared  
**And** `/api/state` still returns a v1 snapshot rather than treating idle as an HTTP error.

**Given** one upstream playback poll is in flight  
**When** the next poll deadline is reached  
**Then** no overlapping poll starts, and the next scheduled poll is about 2.5 seconds after the previous poll settles  
**And** the snapshot's `age_ms` reflects the last successful playback response
**And** polling pauses after 60 seconds without browser state requests and resumes when the next state request arrives.

**Given** artwork has no URL or fails to load  
**When** the Now Playing stage renders  
**Then** it uses a deterministic, locally served themed fallback cover and remains functional without external artwork  
**And** no essential style, script, font or artwork is loaded from a CDN.

**Given** Spotify JSON fixtures are added for host testing<br>
**When** the upstream playback parser is tested<br>
**Then** it is tested against captured, redacted fixtures in `tests/fixtures/`.

**Given** the console source in `web/` is built<br>
**When** its assets are packaged and served<br>
**Then** every asset is gzipped into the Mongoose packed filesystem as `<name>.gz` and served with `Cache-Control: no-cache`<br>
**And** the packed filesystem is generated in the build directory and is used by the firmware response.

### Story 1.7: Control playback with confirmed outcomes

As a household member,
I want to play, pause, skip and return to the previous track from PicoLoco,
So that I can control shared playback without mistaking an accepted command for a completed change.

**Requirements:** FR2; NFR3; Architecture AD-4, AD-5; UX-DR13, UX-DR14, UX-DR19.

**Acceptance Criteria:**

**Given** an eligible playback state and an available active device  
**When** a person activates Play/Pause, Previous or Next by button or supported shortcut  
**Then** the console submits the matching command and marks that control pending  
**And** the Play/Pause label and icon continue to reflect only the last confirmed playback state.

**Given** a valid transport command is accepted by the Pico API  
**When** it is queued for Spotify  
**Then** the endpoint responds `202` with `v:1` and a `command_id`  
**And** the command state advances through `queued` and `sent` to `done` or `failed`, where `done` means Spotify accepted the command, not that playback changed.

**Given** a later poll confirms the expected playback change  
**When** the console receives that snapshot  
**Then** it clears the pending state and reports the confirmed outcome  
**And** if the change is still unconfirmed after about 3 seconds, the toast says `Still waiting for Spotify…`; after about 10 seconds pending clears and a visible failure note appears.

**Given** a transport command is rejected or fails upstream  
**When** the failure is received  
**Then** the pending state clears and a plain-language failure toast and persistent failure note appear  
**And** the failure remains available after the toast disappears.

**Given** multiple transport commands arrive before dispatch  
**When** a newer command of the same class replaces a queued command  
**Then** the queued command is marked `superseded` and the latest one is retained  
**And** an in-flight command is not cancelled and only one upstream request is active at a time.

**Given** a transport command is issued<br>
**When** it is recorded in the snapshot<br>
**Then** its `uint32` command ID increments within the current boot and its state is `queued`, `sent`, `done`, `failed` or `superseded`<br>
**And** the snapshot exposes the latest command for each command class, while transport requests target whichever device is active at dispatch.

**Given** transport, volume and device commands are queued<br>
**When** the upstream scheduler selects its next request<br>
**Then** it holds at most one pending command per class, with the newest queued command replacing an older one in that class<br>
**And** it gives token refreshes priority over commands and commands priority over polls.

### Story 1.8: Find and select a playback device

As a household member,
I want to see available Spotify Connect devices and transfer playback to an eligible one,
So that I can choose where the shared music plays and know which output is active.

**Requirements:** FR5, FR6; Architecture AD-3, AD-4, AD-5, AD-10; UX-DR17, UX-DR21.

**Acceptance Criteria:**

**Given** Spotify has available Connect devices  
**When** device discovery updates the cached snapshot  
**Then** the snapshot lists each device's opaque ID, name, type, active, restricted and volume-capability state, capped at 16 devices  
**And** device discovery refreshes every 10 seconds, and a poll is requested after a command is accepted by Spotify or a Sync request arrives, subject to AD-3's minimum-gap and rate-limit rules.

**And** browser reads do not trigger upstream calls.

**Given** the device list is displayed  
**When** the console renders it  
**Then** each card shows the device name/type and the grid shows the available count  
**And** an empty list says `No devices found — open Spotify on your phone, computer, or speaker.`  
**And** a restricted device is visibly disabled, identified as `Restricted`, and cannot be selected.

**Given** a person selects an eligible non-active device  
**When** the Pico accepts the transfer request  
**Then** `POST /api/device?id=<id>` responds `202` with a command ID and the card shows `Connecting…`  
**And** the target is revalidated at dispatch and the device is shown as Active only after a later playback snapshot reports it as active.

**Given** a person taps the active device or tries to select a restricted device  
**When** the card receives the interaction  
**Then** tapping the active device does nothing and restricted selection reports that it cannot be controlled  
**And** the device is not falsely marked active.

**Given** a requested transfer is not confirmed or fails  
**When** the confirmation deadline expires or the command fails  
**Then** the prior confirmed device remains selected and a plain-language failure is shown  
**And** the pending device state clears within about 10 seconds.

**Given** a device card is active or restricted  
**When** assistive technology reads the card  
**Then** active selection is represented with `aria-pressed` and a restricted card has `aria-disabled` plus an accessible description.

### Story 1.9: Adjust volume and mute playback

As a household member,
I want to change a supported device's volume and mute it,
So that I can adjust listening level from the console using touch, pointer or keyboard.

**Requirements:** FR3, FR4; Architecture AD-4, AD-5; UX-DR15, UX-DR16.

**Acceptance Criteria:**

**Given** the active device supports volume and reports a volume value  
**When** a person adjusts the fader  
**Then** its value maps to an integer from 0 to 100, the readout displays the value as a percentage, and `POST /api/volume?percent=<value>` requests that setting<br>
**And** pointer dragging uses capture, sends are debounced by about 120 ms, a final value is sent on release, and polls do not overwrite an active drag.

**Given** the fader has keyboard focus  
**When** the person presses Left/Down or Right/Up  
**Then** volume changes in steps of five, Home sets 0 and End sets 100  
**And** these keys adjust the fader rather than triggering track navigation.

**Given** the person activates Mute by button or the `M` shortcut  
**When** the active device supports volume  
**Then** the console sets volume to 0 and remembers the last nonzero value  
**And** unmute restores that value or 50% if none is known, while any positive volume clears the muted state.

**Given** a volume or mute command is pending  
**When** a poll confirms it or the command fails  
**Then** the readout stays pending until confirmation and displays the confirmed value afterwards  
**And** on failure the fader/readout revert to the confirmed value and a visible failure message appears.

**Given** the active device has no volume support, reports null volume, or is missing  
**When** the volume controls render  
**Then** the fader and mute are disabled, the readout shows `—`, and the helper says `Volume not available on this device.`  
**And** the controls do not invent a volume value or send an unsupported command.

**Given** assistive technology or keyboard input is used  
**When** volume controls are read or operated  
**Then** the fader exposes slider role, current value/value text and disabled state, and mute exposes its pressed state  
**And** the relevant controls remain reachable with visible focus and a 44px hit area.

### Story 1.10: Keep Live and Simulator modes synchronized

As a household member,
I want Live playback to stay current and Simulator to remain clearly separate,
So that external Spotify changes appear in the console without demo actions affecting real playback.

**Requirements:** FR8, FR9; Architecture AD-3, AD-5, AD-9; UX-DR23, UX-DR24.

**Acceptance Criteria:**

**Given** the console is in Live mode and the page is visible  
**When** a state poll settles  
**Then** the next browser poll is scheduled about 2.5 seconds later and browser polls never overlap  
**And** polling pauses while the tab is hidden and runs immediately when it becomes visible again.

**Given** a person requests Sync  
**When** a poll is already in flight or none is active  
**Then** the browser waits for the in-flight poll or requests `POST /api/sync` for a fresh snapshot  
**And** the server merges Sync into an in-flight upstream poll and never starts overlapping upstream polls.

**Given** the console is deployed  
**When** it first loads  
**Then** it starts in Live mode and shows `Connected to Live Pico API` only after a successful Live response  
**And** reading `/api/state` does not independently trigger an upstream Spotify request.

**Given** the person switches between Live and Simulator  
**When** a response from the previous mode arrives late  
**Then** that response is ignored and cannot overwrite the current mode's state  
**And** Simulator uses only client-side fake state and never sends playback commands to the Pico.

**Given** Simulator is active  
**When** playback is shown  
**Then** the console visibly identifies Simulator mode so no one mistakes simulated playback for live Spotify state.

### Story 1.11: Understand status and diagnostics

As George,
I want a diagnostics drawer that explains connection health and recent API activity,
So that I can troubleshoot the Pico without exposing credentials or relying on transient toasts.

**Requirements:** FR10; Architecture AD-5, AD-12; UX-DR18, UX-DR19.

**Acceptance Criteria:**

**Given** the Pico is serving the console  
**When** a person opens Diagnostics  
**Then** the drawer shows mode, connection/error status, a manual Sync control and the last console API payload  
**And** it is collapsed by default, reflects open state with `aria-expanded`, and collapsed contents are inert and out of tab order.

**Given** the Pico exposes `GET /api/diag`  
**When** diagnostics are requested  
**Then** the v1 response includes uptime, reset reason, Wi-Fi/SNTP/Spotify status, memory high-water marks, connection counts, the last 20 upstream outcomes and the bounded log ring<br>
**And** upstream paths omit query strings and no upstream response body or credential is returned.

**Given** the device is running a Debug or Release build<br>
**When** logs are recorded or diagnostics are requested<br>
**Then** Debug output is written to USB stdio and all builds retain only a fixed 4 KB RAM log ring<br>
**And** logs never include credentials or upstream response bodies.

**Given** actions or errors occur  
**When** the console reports them  
**Then** one short toast at a time communicates pending, acceptance, completion or failure distinctly  
**And** persistent conditions and retained errors remain visible in Diagnostics after the toast disappears.

**Given** the Diagnostics drawer is open  
**When** a screen reader encounters its status banner and last payload  
**Then** the banner does not announce repeatedly on each poll and the payload contains no tokens or credentials  
**And** technical details remain in the drawer while main-surface messages remain plain and user-friendly.

**Given** the last API payload is displayed  
**When** the JSON is rendered in the drawer  
**Then** keys, strings, numbers and booleans use the specified syntax colors  
**And** the drawer uses two columns at widths of 840px and above.

### Story 1.12: Recover from Spotify and network failures

As a household member,
I want PicoLoco to explain service failures and recover automatically when it can,
So that temporary problems do not require a redeployment and failures are never mistaken for success.

**Requirements:** FR12, FR13; NFR3; Architecture AD-5, AD-11; UX-DR21, UX-DR23.

**Acceptance Criteria:**

**Given** Spotify returns HTTP 429  
**When** the Pico handles the response  
**Then** it honors `Retry-After`, reports `rate_limited` and the remaining `retry_after_s`, and blocks affected commands until retry is allowed  
**And** if `Retry-After` is absent, it uses bounded backoff.

**Given** Wi-Fi, DNS, TCP, TLS, Spotify 5xx or a request timeout fails transiently  
**When** the shared retry policy handles the failure  
**Then** it applies exponential backoff from 1 second to a 60-second cap with jitter and resets after success  
**And** Wi-Fi reconnects and polling resumes automatically without requiring redeployment
**And** `GET /api/diag` reports the active backoff state and retry countdown.

**Given** an upstream request is started  
**When** it does not complete  
**Then** it is bounded by the 10-second deadline and produces a visible error outcome rather than hanging indefinitely  
**And** only one upstream request is active at a time.

**Given** no playback, no active device, a restricted device, unsupported volume or expired authorization is reported  
**When** the console updates its state  
**Then** it uses the appropriate v1 status/error code, disables only affected controls and shows a plain-language explanation  
**And** expired authorization stops upstream calls rather than retrying indefinitely: nothing more is sent during that boot, each restart makes one more attempt, and deploying new configuration recovers.

**Given** the Pico becomes unreachable from the browser and later responds again  
**When** the console polls  
**Then** controls are disabled while unreachable, client retries back off, and the next successful response restores Live state with a `Back online` announcement  
**And** the persistent drawer retains the last error after recovery.

**Given** the Pico is unreachable, Spotify is unavailable or authorization expires  
**When** the main surface presents the blocking condition  
**Then** it says respectively `Can't reach picoloco` / `Check the Wi-Fi. Retrying…`, `Spotify isn't responding` / `Retrying…`, or `Spotify needs re-authorizing` / `George has to update the Pico.`  
**And** the red status remains visible until recovery, while authorization expiry does not trigger a page retry loop.

**Given** an API request is invalid, unsupported, rate limited or unavailable<br>
**When** the HTTP handler returns an error<br>
**Then** it uses the defined v1 status mapping and `UPPER_SNAKE` error codes, including 400 `BAD_REQUEST`, 404 `NO_ACTIVE_DEVICE`, 409 `RESTRICTED_DEVICE` or `VOLUME_UNSUPPORTED`, 429 `RATE_LIMITED`, and 503 for `UNPROVISIONED`, `OFFLINE`, `AUTH_EXPIRED` or `STARTING`<br>
**And** failures after command acceptance appear in that command's state rather than as false success.

### Story 1.13: Apply the responsive PicoLoco visual design and themes

As a household member,
I want PicoLoco to look and feel like the designed hi-fi console on my screen,
So that the playback controls remain clear and enjoyable on both phone and desktop.

**Requirements:** FR7; NFR4, NFR5; UX-DR1, UX-DR3–11, UX-DR25, UX-DR29.

**Acceptance Criteria:**

**Given** the console is rendered in its default theme  
**When** its styles are applied  
**Then** it uses the DESIGN.md Catppuccin Macchiato palette, system font stacks, tabular mono readouts, glass surfaces, ambient backdrop and specified spacing/radius/component tokens  
**And** it loads no web fonts, icon fonts or external scripts/styles.

**Given** a viewport is narrower than 840px, at least 840px, or at most 350px  
**When** the console layout adapts  
**Then** it uses the stacked mobile layout below 840px, the two-bay studio layout at 840px and above, and a one-column device grid at 350px and below  
**And** there is no horizontal overflow from 320px upward.

**Given** the console is displayed on desktop or mobile  
**When** the component styling renders  
**Then** it follows the designed hi-fi chassis, header/mDNS badge, artwork sleeve and vinyl stage, progress rail, transport and volume controls, device cards, debug dock, diagnostics drawer and toast treatments  
**And** unsupported `backdrop-filter` falls back to a solid chassis background.

**Given** playback is playing, paused, idle or blocked by an error  
**When** the status LED is rendered  
**Then** it is green and pulsing for playing/connected, steady peach for paused/pending/connecting, off for idle, and steady red for an active error  
**And** each state is also identified with text, never color alone.

**Given** the Now Playing stage is rendered  
**When** playback changes between playing and paused  
**Then** the vinyl slides out and spins at the specified 14-second turn while playing, then tucks in while paused  
**And** the five-bar visualizer moves while playing and freezes at the specified paused appearance.

**Given** the person activates the theme control or presses `T`  
**When** the theme changes  
**Then** Macchiato and Latte switch consistently across all theme tokens, the choice is stored across reloads, and a toast names the selected theme  
**And** the default is Macchiato with no `prefers-color-scheme` override, and fallback artwork regenerates in the chosen theme.

**Given** artwork is missing or pixel sampling is blocked  
**When** the ambient color is selected  
**Then** it uses the generated fallback cover's main color or the documented default mauve  
**And** the same fallback art and ambient presentation work without an external artwork service.

**Given** the console runs in a supported browser  
**When** it is served over plain HTTP on the LAN  
**Then** the layout and controls work in current Safari (iOS/macOS), Chrome and Firefox without a service worker or offline cache.

### Story 1.14: Make console interactions accessible

As a household member who uses a keyboard or assistive technology,
I want every console state and control to be perceivable and operable,
So that I can control playback without relying on pointer input, color alone or motion.

**Requirements:** NFR4; UX-DR2, UX-DR20, UX-DR22, UX-DR26–28.

**Acceptance Criteria:**

**Given** the console is rendered in Macchiato or Latte  
**When** status, secondary text and keyboard focus are shown  
**Then** status colors are always paired with text, Latte uses the specified text-safe status colors and `subtext1-latte`, and every control has a visible `:focus-visible` ring using the theme's focus color  
**And** the status and focus contrast meet the design's stated minimums.

**Given** the user navigates with a keyboard  
**When** focus moves through the page or a global shortcut is pressed  
**Then** controls follow the reading order header → transport → mute → fader → device cards → dock, and shortcuts are Space for play/pause, Left for previous, Right for next, M for mute and T for theme<br>
**And** Ctrl/Cmd/Alt, form fields and auto-repeat suppress global shortcuts; focused buttons keep Space/Enter, focused device cards use Space for selection, and focused faders own arrow keys.

**Given** a screen reader encounters playback, progress, controls, devices or theme/mode state  
**When** it reads their accessible semantics  
**Then** controls expose their specified labels/pressed/busy/disabled values, the slider and progress expose current value text, and status changes announce through the polite toast region  
**And** blocking-state and external track-change announcements occur once while the diagnostics banner does not chatter on every poll.

**Given** controls are displayed on touch or keyboard devices  
**When** the user targets or operates them  
**Then** interactive targets are at least 44px except the specified diagnostics mode/Sync controls, and pending/disabled/hover/pressed/focus states are distinguishable without relying on color alone.

**Given** the device or browser enables reduced motion  
**When** playback, drawer, toast, theme or status changes occur  
**Then** vinyl spin/slide, visualizer bounce, LED pulse, toast slide, drawer/chevron motion and color fades are removed and state changes appear instantly.

**Given** any main-surface status or action message is shown  
**When** the message is read by a guest  
**Then** the wording is plain and friendly, technical details stay in Diagnostics, the page has `lang="en"`, `main`, labelled sections and only one `h1`  
**And** the browser does not intercept modified shortcuts or shortcut input while the user is typing in a form field.

### Story 1.15: Verify Pico resource budgets and reliability

As George,
I want the deployed Pico to stay within its hardware limits and recover from a hang,
So that the console can run continuously without exhausting memory or requiring an unplanned restart.

**Requirements:** NFR1–3; Architecture AD-10, AD-11; SM2; counter-metric.

**Acceptance Criteria:**

**Given** a Release firmware image and packed console assets are built  
**When** flash use is measured  
**Then** firmware plus packed assets meet the architecture's 2 MB budget and the complete image stays within 4 MB flash  
**And** the reserved config sectors remain excluded from the image.

**Given** the firmware runs on Pico 2 W  
**When** peak memory is measured including static, stack high-water and heap high-water  
**Then** the architecture budget target is at most 400 KB of the 520 KB SRAM, and total use never exceeds 520 KB  
**And** diagnostics expose the measured high-water marks.

**Given** the firmware is compiled and handles connections after initialization<br>
**When** its memory and connection limits are checked<br>
**Then** it uses `-fno-exceptions` and `-fno-rtti`, fixed-capacity types and no post-initialization dynamic allocation<br>
**And** it caps inbound connections at 6, outbound connections at 2, `MG_IO_SIZE` at 2048 and `MG_MAX_RECV_SIZE` at 20480.

**Given** a normal connected-use endurance run  
**When** playback polling, periodic commands and token renewals run for 48 hours  
**Then** the Pico has no unplanned reboot or memory exhaustion  
**And** sustained allocations do not cause continuing memory growth.

**Given** a Debug build is deliberately hung using `POST /api/debug/hang`  
**When** the 8-second watchdog expires  
**Then** the Pico reboots and `/api/diag` reports the watchdog reset reason  
**And** the debug hang endpoint is compiled out of Release builds.

**Given** a build or endurance measurement is performed  
**When** results are assessed  
**Then** the evidence records the memory/flash measurements and test outcome  
**And** freshness or command speed is not improved by overlapping polls, excessive Spotify requests or exceeding resource budgets.

**Given** the first hardware prototype is available<br>
**When** prototype checks are performed<br>
**Then** verified TLS handshakes reach both Spotify hosts using AES-128-GCM, `/me/player` responses fit within the configured receive limit, mDNS works, and interrupted A/B writes recover the last valid record<br>
**And** the measured RAM, flash and mDNS behavior is recorded.

### Story 1.16: Resolve firmware licensing before release

As the repository maintainer,
I want the project's release materials to disclose Mongoose's GPLv2 impact accurately,
So that PicoLoco is not released with a misleading MIT-only license statement.

**Requirements:** Architecture AD-1; NFR5.

**Acceptance Criteria:**

**Given** Mongoose 7.24 is vendored in the repository  
**When** a release is prepared  
**Then** `LICENSE` and `README.md` explicitly disclose that the firmware is GPLv2-encumbered as required by the architecture  
**And** the current MIT notice is not presented as the firmware's sole applicable license.

**Given** Mongoose is distributed with the project  
**When** its license and attribution notices are reviewed  
**Then** the vendored Mongoose copyright and license notices are preserved  
**And** the release materials distinguish the Mongoose notice from PicoLoco's own project license statement.

**Given** the first public release has not yet been prepared  
**When** project documentation is reviewed for this gate  
**Then** no release is marked ready until the GPLv2 disclosure and notices are present  
**And** firmware binaries containing private credentials are not published.

### Epic 2: Build, release and maintain PicoLoco

George can flash a Pico with one command, every release tag is gated and published automatically as a source-only release, the repository stays free of code-scanning findings, and a newcomer understands the project from a short README. The installable-console request is captured with its constraints and waits for a decision.

**FRs covered:** FR14, FR15, FR16 (deferred). **NFRs:** NFR6, NFR7.

**Delivery guardrails:** No firmware binary, `config.local` or generated config header is ever published or committed (AD-6, Story 1.16). CI builds are unprovisioned. Existing build gates (budgets, layering, no lwIP/mbedTLS) run unchanged in CI. Requirements and decisions stay in the planning artifacts, not the README.

### Story 2.1: Build and flash the Pico with one command

As George,
I want one command that builds the firmware and flashes it onto my Pico,
So that I can deploy a change without clicking through the VS Code extension or holding BOOTSEL.

**Requirements:** FR14; AD-13.

**Acceptance Criteria:**

**Given** the toolchain is installed under `~/.pico-sdk` and a Pico 2 W is connected over USB  
**When** I run `python3 tools/flash.py`  
**Then** it configures and builds the `pico2_w` preset and loads `build/pico2_w/picoloco.uf2` with `picotool load -x`, rebooting a running PicoLoco into BOOTSEL itself (`-f`)  
**And** `--debug` uses the `pico2_w_debug` preset and `--no-build` flashes the last build.

**Given** the build fails, the UF2 is missing, or `picotool` cannot be found  
**When** the script runs  
**Then** it exits non-zero with a reason and never flashes.

**Given** the script is documented  
**When** a newcomer reads `README.md`  
**Then** it names `tools/flash.py` as the way to build and deploy.

### Story 2.2: Gate and publish releases from tags

As the repository maintainer,
I want every release tag to run the full build and release checks on GitHub,
So that no release is published unless it builds, passes its tests and meets the licensing and credential rules.

**Requirements:** FR15; Story 1.16; AD-6, AD-10.

**Acceptance Criteria:**

**Given** a tag `v*` is pushed  
**When** the release workflow runs  
**Then** it installs the pinned toolchain (checksums verified), runs `ctest --preset host`, and builds the `pico2_w` and `pico2_w_debug` presets without `config.local`, with every post-build budget check  
**And** it waits for the CodeQL `security-and-quality` scan of the same tag to pass<br>
**And** it verifies the notice checksums and that no commit holds a firmware binary, `config.local` or `picoloco_config.h`.

**Given** every check passed  
**When** the workflow publishes  
**Then** it creates a new GitHub release for the tag with generated notes and no attached files, and fails if a release for that tag already exists before the gate.

**Given** the workflow is started by hand (`workflow_dispatch`)  
**When** it runs  
**Then** it performs the checks without publishing anything.

**Given** the workflow's own security  
**When** it is reviewed  
**Then** jobs have least-privilege `permissions`, third-party actions are pinned to commit SHAs, and no firmware is uploaded as an artifact.

### Story 2.3: Keep code scanning at zero findings

As the repository maintainer,
I want code scanning and secret scanning to report no open findings,
So that real problems stand out the moment they appear.

**Requirements:** NFR6.

**Acceptance Criteria:**

**Given** the open CodeQL alerts on `main` (2026-12-11: `js/bad-tag-filter` in `tests/web/console_test.mjs`, two `py/clear-text-storage-sensitive-data` in `tests/tools/test_gen_config.py`)  
**When** the fixes are pushed and CodeQL re-runs  
**Then** each alert closes as fixed, and the tests keep checking the same behavior.

**Given** new code from Epic 2 (workflow, scripts)  
**When** it is scanned  
**Then** it adds no finding.

**Given** CodeQL analyzes a pull request, the default branch, or a release tag

**When** the `security-and-quality` suite completes for C/C++, JavaScript/TypeScript and Python

**Then** any SARIF finding fails the check, and the SARIF is uploaded for GitHub alert tracking when the workflow has write permission<br>
**And** fork pull requests are scanned and fail on findings, but do not upload SARIF because GitHub grants their workflows read-only tokens.

### Story 2.4: Make the README a short front door

As a newcomer to the repository,
I want a README that says what PicoLoco is and how to build, flash, test and release it,
So that I can start in minutes and follow links for depth.

**Requirements:** NFR7.

**Acceptance Criteria:**

**Given** the README  
**When** it is read  
**Then** it has an introduction, hardware and features, quick start (provision, build, flash), tests, releases, project documentation links and a license summary  
**And** it does not repeat requirements, architecture or design that live in `docs/planning-artifacts/`.

**Given** detailed operating notes (build gates, verification, Wi-Fi, log, TLS bundle, configuration, Spotify access, console API, release checklist)  
**When** they move out of the README  
**Then** they live in `docs/reference.md` with working links, and nothing is lost.

### Story 2.5: Decide how the console can be installed on devices (deferred)

As a household member,
I want to add PicoLoco to my phone or desktop home screen,
So that it opens like an app.

**Requirements:** FR16; UX-DR29; AD-9, AD-10.

**Decision needed (George), options:**

1. **Home-screen lite** — a small web app manifest, one icon and Apple touch meta. iOS Safari's Add to Home Screen opens it standalone; Android and desktop Chrome create a shortcut that opens in a tab. Costs one or two extra requests per page load against the six-connection cap; revisits AI-4's "no favicon request" and UX-DR29.
2. **Full PWA** — HTTPS on the Pico with a certificate every household browser trusts (private CA installed on each device). A service worker and offline cache are only needed if offline behavior is separately chosen. Large: TLS server memory, certificate provisioning, and a reversal of UX-DR29.
3. **Stay as is** — bookmarks only.

**Acceptance Criteria (once an option is chosen):** the chosen option is recorded in UX-DR29 and EXPERIENCE.md; for an installable option, the selected browsers actually install or add the console to the home screen and relaunch it successfully, or for bookmarks-only, the bookmark route is verified; the page-load request count is re-verified against the connection cap with a two-browser reload test; and the console tests are updated to match. Installability and relaunch do not imply offline behavior: service-worker caching and offline acceptance are required only if that separate option is selected.
