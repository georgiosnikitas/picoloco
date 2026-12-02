# Epic 1 Context: Control Spotify from the PicoLoco console

<!-- Generated from planning artifacts. Regenerate with compile-epic-context if planning docs change. -->

## Goal

Deliver a Pico-hosted LAN console for live Spotify playback, output selection, transport and volume with truthful feedback. George provisions and reauthorizes the shared account; transient failures recover automatically. Simulator remains isolated and never counts as live success.

## Stories

- Story 1.1: Scaffold secret-free Pico and host builds
- Story 1.2: Generate private Spotify provisioning config
- Story 1.3: Bring the Pico online over trusted Wi-Fi
- Story 1.4: Preserve provisioned credentials safely across restarts
- Story 1.5: Renew Spotify access and handle expired authorization
- Story 1.6: See live playback and progress
- Story 1.7: Control playback with confirmed outcomes
- Story 1.8: Find and select a playback device
- Story 1.9: Adjust volume and mute playback
- Story 1.10: Keep Live and Simulator modes synchronized
- Story 1.11: Understand status and diagnostics
- Story 1.12: Recover from Spotify and network failures
- Story 1.13: Apply the responsive PicoLoco visual design and themes
- Story 1.14: Make console interactions accessible
- Story 1.15: Verify Pico resource budgets and reliability
- Story 1.16: Resolve firmware licensing before release

## Requirements & Constraints

- LAN guests share one Premium account without login. No relay, on-device setup, outside-LAN access, library/queue/search, seeking, shuffle/repeat or physical controls.
- Success requires observed confirmation, visible failures, local assets/fallback artwork and token persistence. Seconds of latency are acceptable; false success/excessive polling are not.
- Hard limits: 4 MB flash, 520 KB SRAM; gates: firmware/assets ≤2 MB, peak RAM ≤400 KB. Verify 48-hour operation, separate watchdog recovery, prototype TLS/response size, mDNS, restrictions and interrupted writes.
- Credentials, generated config and credential-bearing binaries stay private; never log/serve secrets or upstream bodies. Preserve Mongoose notices and disclose firmware GPLv2 encumbrance before release.

## Technical Decisions

- C++20 hexagonal, host-testable core; adapters alone know Pico/Mongoose. One nonblocking core-0 reactor, no RTOS/core-1 work. Fixed-capacity application types, no post-init allocation, exceptions or RTTI. Use `Result<T>` and monotonic millisecond deadlines.
- One CMake project: `host`/`pico2_w` presets targeting RP2350 Arm. Pin Pico SDK 2.3.1, Mongoose 7.24, Arm GNU 15.2.Rel1, CMake 4.3.4, Ninja 1.13.2, GoogleTest 1.18.0. Missing config builds `unprovisioned`.
- Mongoose alone supplies networking/TLS/HTTP/JSON; no lwIP, mbedTLS or OTA. Boot SNTP gates TLS; six-hour resync, bundled roots/hostname verification, 10-second deadlines. mDNS has IP fallback.
- Only `Poller` writes `PlaybackModel`. Nonoverlapping playback polls run ~2.5 seconds after settling; devices every 10 seconds. Commands reaching Spotify/Sync request both refreshes. Reads use cache; upstream polling pauses after 60 seconds without readers.
- One upstream request: refresh → commands → polls. One pending command per transport/volume/device class; latest wins, in-flight survives. Revalidate at dispatch. `202` returns ID; `done` means acceptance, not confirmation. Opaque device IDs; browser-side mute.
- JSON v1 uses snake_case, milliseconds, integer volume. State remains HTTP 200 when idle/blocked, exposing freshness/capabilities/outcomes. Validation errors map to 400/404/409/429/503; accepted-command failures appear in command state. Schema changes bump version.
- PC PKCE: explicit loopback, playback read/control scopes, no client secret. `TokenManager` owns RAM-only access tokens; refresh 300 seconds early, one refresh/retry on 401. Persist a replacement refresh token through `ConfigWriter` only when it changed, retain omitted ones. `invalid_grant` latches for the rest of the boot (RAM only): a same-generation restart retries once, a new-generation boot recovers. Config is read through `ConfigStore`; secrets cannot serialize.
- Generation-hashed A/B config reserves the 4 KB sectors at `0x3FD000`/`0x3FE000` with overlap protection, keeping the last sector (`0x3FF000`) free for the RP2350-E10 UF2 block. Records hold only the refresh token; Wi-Fi and client ID always compiled. The slots are also the SDK's default BTstack bank. Highest valid CRC/sequence wins; changed provisioning overrides storage. Store alone writes through RAM-resident `flash_safe_execute`.
- Gzip packed assets, serve no-cache. Connections capped at 6 inbound/2 outbound, devices at 16. Honor Retry-After, otherwise jittered 1–60-second backoff. Eight-second watchdog feeds at loop top; Debug-only hang injection. Diagnostics retain 4 KB logs/20 redacted outcomes.

## UX & Interaction Patterns

- Plain HTML/CSS/JS glass/vinyl console; persisted Macchiato/Latte themes, contrast-safe Latte text. Stack below 840px, two bays above, single-column devices at ≤350px; no overflow from 320px. Safari/Chrome/Firefox; no service worker.
- Preserve confirmed icons/selection while pending. Distinguish acceptance/confirmation; waiting feedback at ~3 seconds, retained failure at ~10. Deterministic themed fallback covers; progress advances only while playing, clamped to duration.
- Drag preserves volume intent, debounces ~120ms, sends on release; failures revert. Null/unsupported volume disables fader/mute. Unmute restores last nonzero value or 50%.
- Default Live; pause hidden-tab polls, resume on visibility. Sync never overlaps; ignore old-mode responses. Simulator sends no commands. Collapsed diagnostics are inert; errors outlast toasts.
- Keyboard/focus, semantic state, polite announcements and reduced motion are mandatory. Shortcuts respect forms/modifiers, buttons and fader arrows. Targets ≥44px except drawer mode/Sync. Plain messages; theme/diagnostics always usable.

## Cross-Story Dependencies

Foundation precedes provisioning/networking/storage, which enable renewal and live playback. Transport/devices/volume/synchronization share cache, scheduler and API. Diagnostics support recovery and measurement. Design/accessibility span interactions. Release requires integrated live, endurance/watchdog and licensing evidence.
