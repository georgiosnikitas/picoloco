---
title: 'Story 1.11: Understand status and diagnostics'
type: 'feature'
created: '2026-12-06'
status: 'done'
baseline_revision: 'b8f31f4a671451325325bf5a21a198b776d850e8'
review_loop_iteration: 0
followup_review_recommended: false
context:
  - '{project-root}/docs/implementation-artifacts/epic-1-context.md'
  - '{project-root}/docs/planning-artifacts/ux-designs/ux-picoloco-2026-11-29/EXPERIENCE.md'
warnings: [multiple-goals, oversized]
deferred:
  - summary: >-
      Nothing has run this story's firmware on a Pico 2 W, so the reset reason, the memory marks, the Debug/Release USB split and GET /api/diag on the device are unverified.
    evidence: |-
      Host tests drive GET /api/diag over loopback with a fake platform source, the log adapter with echo on and off, and the recorder with fake senders. Both presets build, PICOLOCO_DEBUG_BUILD reaches only the Debug compile commands, the Release image holds no [CYW43] strings, and the ELF shows that SCRATCH_X and SCRATCH_Y hold only linker markers, so the stack painting touches no section. What the RP2350 sets in POWMAN chip_reset and the watchdog registers for each kind of reset, and the marks' real values, cannot be checked off the chip.
      To settle it, flash the pico2_w_debug UF2 on a provisioned Pico 2 W and open http://picoloco.local/api/diag:
      - after unplugging and replugging, reset_reason is power_on; after picotool reboot or a UF2 copy, reboot; after a RUN-pin reset, run_pin;
      - memory.static_bytes is about 46 KB in a Release build (.bss ends at 0x2000b7e0), stack_high_water_bytes is above 0 and below 8192, and heap_high_water_bytes is at least heap_in_use_bytes and stops rising once polling settles;
      - upstream lists the token, device and playback requests without queries, and log holds online, time synced and spotify token renewed;
      - USB serial shows the picoloco: lines and the 5 s status line.
      Then flash the pico2_w UF2: USB serial stays silent while /api/diag still answers.
    location: >-
      src/adapters/platform/chip_diagnostics.cpp; src/app/main.cpp
    severity: medium (unverified)
---

<intent-contract>

## Intent

**Problem:** The Pico `printf`s its log lines to USB serial in every build, keeps no log in RAM, records nothing about its Spotify requests and has no `GET /api/diag`. The console's Debug drawer holds only the mode switch and `↻ Sync`. So FR10 is unmet: George can troubleshoot only from 2-second toasts or a USB cable.

**Approach:**
- **Pico, log.** One `ports::Log` with levels. Its adapter `UsbLog` keeps `info`, `warn` and `error` messages in a fixed 4 KB `core::LogRing` in every build. In Debug builds only (a new `pico2_w_debug` preset) it also prints every message as today's `picoloco: <message>` line on USB stdio. Every current `printf` goes through it.
- **Pico, outcomes.** `RecordingSender` wraps the upstream transport and records each request's method, path without query, HTTP status or failure, and duration in `core::UpstreamOutcomes`, which keeps the last 20.
- **Pico, report.** `GET /api/diag` answers one v1 JSON report: uptime, reset reason, Wi-Fi, SNTP and Spotify status, memory high-water marks, connection counts, the 20 outcomes and the log.
- **Browser, drawer.** The dock gains a status pill. The drawer gains a status banner, which is not a live region and keeps the last error after recovery, and a syntax-colored `Last Payload` box with its route tag, in two columns from 840 px. Each mode's requests go through one inspecting fetch, so the drawer sees every exchange and payload.

## Boundaries & Constraints

**Always:**
- **Layering and secrets** (as in stories 1.7 to 1.10).
  - `src/core` includes only standard headers and `core/`; `src/ports` also `ports/`. No heap, `std::string`, exceptions or RTTI in `src/`, and no new `expose()` call sites.
  - `mg_log_set_fn` stays unused, so Mongoose's own log reaches neither the ring nor USB.
  - No `innerHTML` in new browser code; the console loads nothing new from outside the Pico.
- **The log.**
  - `core::LogLevel` is `error`, `warn`, `info` or `debug`. A message is at most 127 bytes, without the `picoloco: ` prefix or a newline.
  - The ring keeps `error`, `warn` and `info` messages, never `debug`, each with the clock's milliseconds and its level. A longer message is cut at a UTF-8 character boundary. The storage is exactly 4096 bytes, entry headers included, and a new entry drops the oldest entries whole until it fits.
  - With echo on, every message, `debug` included, is printed on stdout (USB stdio on the Pico) as `picoloco: <message>\n`; with echo off, nothing is printed.
  - `main.cpp` turns echo on only when `PICOLOCO_DEBUG_BUILD` is defined, and CMake defines it only for `CMAKE_BUILD_TYPE` Debug.
  - Each existing line keeps its text and gets the level in Design Notes; the 5 s status line is `debug`.
- **Outcomes.**
  - Recorded: every request the transport accepted, when its callback comes, and every `kNoConnection` refusal at once. `kBusy` and `kNotTrusted` refusals are not recorded.
  - Each holds `at_ms` (when it was recorded), the method (at most 7 bytes), the path (the target before its first `?`, at most 32 bytes), and the HTTP status (`mg_http_status`), or no status with a failure: `timeout` for `Failure::kTimeout`, `connection` for `Failure::kConnectionLost` and `kNoConnection`. `duration_ms` runs from the accepted `send()`, and is 0 for `kNoConnection`. The newest 20 are kept.
  - The dispatcher's listener gets exactly the callback it would have got, after the record.
- **`GET /api/diag`** (`uri` exactly `/api/diag`; the query is ignored) answers `200` with `kJsonHeaders` and the body in Design Notes, fields in that order.
  - It is not a read (`state_read` is not called) and never sends upstream; other methods keep today's `404`.
  - `wifi` is `off` until the link has started (no credentials, or the driver failed), `online` while ready, else `joining`. `sntp` is `synced` once time is trusted, else `waiting`. `spotify` is `core::to_string(model.status())`.
  - `reset_reason` is read once at boot, and `memory` is measured, as in Design Notes.
  - `connections.inbound` is `ConsoleServer::open_connections()`, the asking connection included; `outbound` is the transport's open connections, 0 to 2.
  - `upstream` and `log` run oldest first. Strings go through `mg_print_esc`; an empty one prints `""`.
- **Browser, inspecting fetch.** Each mode's requests go through one wrapper around that mode's fetch (`env.fetch` in Live, the simulator's in Simulator), made when the mode begins.
  - It calls the wrapped fetch with exactly its arguments and returns `{ status, json() }`.
  - It records the exchange `{ method, url, status, ms }` when the answer arrives (`status` null when the fetch rejects), and the payload `{ method, url, status, body }` when the caller's `json()` resolves.
  - Anything from an earlier mode records nothing.
- **Pill** (`#dockStatusPill`, after the mode pill, `aria-hidden="true"`): the first rule that applies.
  1. No exchange yet in this mode: `Connecting…`.
  2. No answer: `Unreachable (<ms>ms)`, red.
  3. A status of 400 or more: `<code> <phrase> (<ms>ms)`, red.
  4. The current snapshot is `rate_limited`: `Rate limited · <n>s`, peach. n is `retry_after_s` less the whole seconds since that snapshot arrived, never below 0, and the pill is redrawn every second.
  5. The current snapshot is `unprovisioned`, `offline`, `spotify_unavailable` or `auth_expired`: that status, red. `starting`: `starting`, peach.
  6. Otherwise `<code> <phrase> (<ms>ms)`.

  The phrases are 200 `OK`, 202 `Accepted`, 400 `Bad Request`, 404 `Not Found`, 409 `Conflict`, 429 `Too Many Requests` and 503 `Service Unavailable`; any other code reads `HTTP <code> (<ms>ms)`. Peach adds the class `warn` and red the class `err`; otherwise the pill has neither. `<ms>` is the exchange's time, rounded to a whole number.
- **Banner** (`#apiStatusBanner`, with no `role` or `aria-live`): one condition line (`#bannerText`) in green, peach or red (copy in Design Notes), then `Last error: <text>` (`#bannerLastError`) while a last error is kept, hidden otherwise. Green is the plain class, peach adds `warn`, red adds `err`, as in the mockup.
  - The last error is set by every red toast, to its text; by a read that fails while no read failure is current (the first failure after a successful read, a switch or the load), to `GET /api/state failed: <detail>.`; and by a snapshot with one of the four error statuses when the previous snapshot in this mode, if any, didn't have that status, to `The Pico reported <status>.`
  - A success never clears it; a mode switch does. A refused Sync reads nothing, so it changes no read failure.
- **Last Payload.** The tag `#lastRouteTag` reads `<METHOD> <url> · <status>`, or `No reply yet` before the first payload. The box `#jsonPayloadInspector` (`tabindex="0"`) holds `JSON.stringify(body, null, 2)` as spans: keys `json-key`, strings `json-str`, numbers `json-num`, booleans `json-bool`, `null` `json-null`, punctuation and white space classless.
- **A mode switch** also forgets the exchange, the payload, the read failure and the last error, and shows the drawer's first-load state.
- **The main surface** is unchanged: no new copy, toast or state. Toast copy and tones stay as stories 1.7 to 1.10 made them, which already tell pending (`Sending…`, peach), acceptance (`Sent — waiting for Spotify…`, peach), completion (green) and failure (red) apart, one at a time; this story adds only the failures' retention in the drawer.

**Never:**
- Never put a credential, token, client ID, config generation, request header, request or response body, or query string into the ring, the outcomes, `/api/diag` or the drawer.
- Never print on USB in a non-Debug build, keep `debug` messages in the ring, or let the ring's storage exceed 4096 bytes.
- Never make the banner, pill or payload a live region, or let a reply from before a switch change them.
- Do not change `/api/state`, the command endpoints, `core::Status`, the polls, the command, transfer and volume rules, or the toasts.
- Out of scope:
  - the backoff state in `/api/diag`, the unreachable main-surface state, client backoff and `Back online` (story 1.12);
  - the watchdog, `POST /api/debug/hang`, and verifying the memory and connection budgets (story 1.15);
  - Latte, focus rings and visual polish (story 1.13); announcements and other accessibility work (story 1.14).

## I/O & Edge-Case Matrix

The Pico:

| Scenario | Input / State | Expected Output / Behavior | Error Handling |
|----------|--------------|---------------------------|----------------|
| Report | `GET /api/diag` with known platform facts, two log entries and two outcomes | `200`, JSON headers and exactly the Design Notes shape; no read marked; nothing queued or sent | No error expected |
| Live outcomes | End to end: a token renewal, a device poll and a playback poll | `upstream`: `POST /api/token`, `GET /v1/me/player/devices` and `GET /v1/me/player` (no query), each `200` with its duration; `log`: `info` `spotify token renewed` | No error expected |
| Failed requests | A request times out; its connection drops; `send()` returns `kNoConnection`; `kBusy` or `kNotTrusted` | `status` null with `failure` `timeout`, then `connection`, then `connection` with `duration_ms` 0; nothing for the refusals | The dispatcher behaves as today |
| Bounds | 21 outcomes; messages totalling over 4096 bytes; a 200-byte message | The newest 20; the newest whole entries that fit; the message cut to 127 bytes | No error expected |
| Redaction | Marker credentials, a rotated token, fixture bodies | No marker, `Bearer`, query string or body text anywhere in `/api/diag` | No error expected |
| Echo | A message with echo on, then off; a `debug` message | On: `picoloco: <message>\n` on stdout and one ring entry; off: the ring entry only; `debug`: printed only with echo on, never kept | No error expected |
| Other methods | `POST /api/diag` | `404` | No error expected |

The browser:

| Scenario | Input / State | Expected Output / Behavior | Error Handling |
|----------|--------------|---------------------------|----------------|
| First load | The console starts | Pill `Connecting…`; banner peach `Connecting to picoloco.local…`; no last error; tag `No reply yet`; empty box | No error expected |
| Snapshot | A `200` `playing` snapshot answered after 12 ms | Pill `200 OK (12ms)`; banner green `Connected to picoloco.local: playing (seq 7, age 120 ms).`; tag `GET /api/state · 200`; colored spans | No error expected |
| Command | Next answered `202 {"v":1,"command_id":3}` | Pill `202 Accepted (<ms>ms)`; tag `POST /api/next · 202`; that body in the box | No error expected |
| Refusal | A command refused `409 RESTRICTED_DEVICE` | Pill red `409 Conflict (<ms>ms)`; the envelope in the box; once the red toast hides, `Last error: <its text>` stays | No error expected |
| Read fails | A rejected read, then a good one | Pill red `Unreachable (<ms>ms)`; banner red `GET /api/state failed: no answer. …`; then green, with `Last error: GET /api/state failed: no answer.` kept | `HTTP <code>` and `not a v1 snapshot` details likewise |
| Error status | A snapshot with `auth_expired` | Pill red `auth_expired`; banner red with the helper and rebuild-and-flash steps; `Last error: The Pico reported auth_expired.` | No error expected |
| Rate limited | `rate_limited` with `retry_after_s` 8 | Pill and banner peach with 8 s, then 7 s one tick later; never below 0 | No error expected |
| Switch | Live with a last error, then Simulator; then a late Live reply | The drawer's first-load state, then the Simulator banner, `200 OK (0ms)` and the simulator's payload; the late reply changes nothing | No error expected |

</intent-contract>

## Code Map

**Pico:**
- `src/app/main.cpp` -- the composition root. The silent Mongoose log check (:28-32), the globals (:39-46), `report_status` (:48-57, the 5 s line), and `main` (:62-106): `stdio_init_all` (:70), the config-write line (:75-77), the dispatcher and console (:87-90), the listen line (:93-95) and the timers (:99-100).
- `src/adapters/http/console_server.{hpp,cpp}`
  - The class comment (hpp:16-31) and constructor (hpp:36, cpp:76). `open_connections()` (hpp:46, cpp:86) is `inbound`.
  - `answer()` (cpp:127-155) routes `/api/state` (:129) and `/api/sync` (:143) before the packed-files fallback (:147); `sync()` (cpp:226-229) is the reply pattern.
- `src/adapters/http/state_json.{hpp,cpp}` -- the `%M` printer pattern: `StateJson` (hpp:16-20), `print_state_json` (hpp:32), `print_text` with `mg_print_esc` (cpp:20-25) and `%llu` for 64-bit values (cpp:115). `api_error.hpp:13-15` -- `kJsonHeaders`.
- `src/adapters/spotify/upstream_sender.hpp` -- the interface `RecordingSender` implements and wraps: `Host` and `kHostCount` (:15-19), `Failure` (:22), `Listener` (:30; callbacks never come from inside `send()`), `SendResult` (:42) and `send` (:53).
- `src/adapters/spotify/upstream_transport.{hpp,cpp}` -- `Slot::connection` (hpp:47-54) is what `open_connections()` counts; `connections_opened` (hpp:44, cpp:108-110) is the accessor pattern.
- `src/adapters/spotify/upstream_dispatcher.{hpp,cpp}`
  - The class comment (hpp:23-39), the constructor (hpp:43) and the members (hpp:81-102).
  - Its prints: `print_command_failed` (cpp:45-46), `save_if_due` (:183), `finish_refresh` (:345-359), `finish_poll` (:378-385), `finish_devices` (:403-410), and `fail_refresh`, `fail_poll` and `fail_devices` (:472-483). The `std::snprintf` at :430 builds a reason and stays.
- `src/adapters/platform/wifi_link_events.{hpp,cpp}` -- the constructor (hpp:40, cpp:17-19), `started()` (hpp:45), `ready()` (hpp:52, cpp:39-41) and `started_` (hpp:73); prints at cpp:61, :65 and :77.
- `src/adapters/platform/wifi_link.{hpp,cpp}` -- the constructor (hpp:22, cpp:27-28), the `ready()` and `ip_text()` forwards (hpp:31, :34), and the driver-failure print (cpp:50), after which `started()` is never called.
- `src/adapters/platform/sntp_clock.{hpp,cpp}` -- the constructor (hpp:26, cpp:17-18) and `time_sync()` (hpp:33); prints at cpp:41 and :49.
- `src/core/fixed_string.hpp:9-47` -- `FixedString<N>` for the outcome's method and path. `src/core/status.hpp` -- `to_string(Status)`.
- `src/ports/clock.hpp` -- the port pattern for `ports::Log`. `tools/check_layering.py:31-34` -- what core and ports may include.
- `CMakeLists.txt` -- the core library (:52-67), the firmware's sources (:117-133) and libraries (:147-156), USB stdio (:157-158). `CMakePresets.json` -- `pico2_w` (:27-35) and the build presets (:37-46).
- Pico SDK 2.3.1 (read only), already on the firmware's include path:
  - `hardware/watchdog.h:107-128` -- `watchdog_caused_reboot()`, true after any watchdog reboot with a normal boot type, and `watchdog_enable_caused_reboot()`, true only when `watchdog_enable()` armed it (scratch 4).
  - `hardware/structs/powman.h:113` -- `powman_hw->chip_reset`, read only, with `POWMAN_CHIP_RESET_HAD_*_BITS` in `hardware/regs/powman.h:490-714`. `hardware/regs/addressmap.h` -- `SRAM_BASE`.
  - Linker symbols: `end`, `__StackTop`, `__scratch_x_start__`, `__scratch_x_end__`, `__scratch_y_start__` and `__scratch_y_end__`. In today's ELF, `.data` and `.bss` end at `0x2000a0b0`, both scratch sections are empty, core 0's stack starts at `0x20082000` (top of SCRATCH_Y), and SCRATCH_X (`0x20080000` to `0x20081000`) is unused.
  - Newlib is the full one: `<malloc.h>` has `mallinfo()` (`arena`: heap taken from `sbrk`; `uordblks`: allocated now) and `mallopt(M_TRIM_THRESHOLD, -1)`.

**Pico tests:**
- `tests/adapters/console_server_test.cpp`
  - The header (:1-4). `ConsoleServerTest` (:130-257) constructs `server_` at :253; `get`, `post` and `expect_api_reply` are at :170-177 and :226. `StateIsTheCachedSnapshotAndOnlyMarksARead` (:321) and `OnlyGetReadsTheState` (:336) are the patterns.
  - `ConsoleEndToEndTest` (:953-1027) builds the dispatcher on `sender_` (:964). `loop` and `respond` capture stdout (:968-981); `start_playing` (:983-1000) renews at 0, answers the device poll at 1100 and the playback poll at 1200. The marker config is at :957-960, and :1079 already checks a state for markers.
- `tests/adapters/upstream_dispatcher_test.cpp` -- the markers (:44-50), the fixture (:147-248) with its stdout check (:154-164) and capture (:170-173), and constructions at :245, :305 and :410.
- `tests/adapters/wifi_link_events_test.cpp:64`, `sntp_clock_test.cpp:76` and `:172`, and `spotify_tls_live_test.cpp:119` -- the other constructions to update. `upstream_transport_test.cpp` -- `SilentServer` (:39-72) and the stalled-TLS test (:149-168) for `open_connections()`.
- `tests/fakes/fake_upstream_sender.hpp:36-82` -- `respond`, `fail` and the `last_*` fields; it holds one pending listener.
- `tests/CMakeLists.txt` -- `host_tests` (:14-33), `wifi_link_events_test` (:86-97), `sntp_clock_test` (:100-110), `upstream_transport_test` (:115-133), `spotify_upstream_test` (:139-163), `console_http_test` (:168-186), `spotify_tls_live_test` (:191-209), `layering` (:212-216) and `web_console` (:261-269).

**Browser:**
- `web/app.mjs`
  - The header comment (:1-14), the imports (:16-63) and the constants (:65-76). `fetchSnapshot` (:82-102) returns a snapshot or `null` and calls `json()` only on a `200`.
  - In `createConsole` (:107): `el` (:109-142), the state (:148-180, `modeEnv` at :150), `render()` (:248), `showToast` (:351-357), `fail` (:373), `poll()` (:799), `requestPoll` (:849), `requestSync` (:861), `renderMode` (:872), `setMode` (:887, making the simulator's env at :893), `toggleDock` (:925), `start()` (:961; the 1 s interval at :1002), the returned `tick` (:1006) and the boot block (:1010-1018).
  - `env` supplies `fetch`, the timers and `now()`, which is `performance.now()`.
- `web/transport.mjs:188-210` (`postCommand`) and `web/modes.mjs:39-67` (`postSync`) call `json()` on every answer; `fetchSnapshot` only on a `200`. `web/snapshot.mjs` -- `viewOf` (:20) and the main-surface copy, unchanged.
- `web/index.html` -- the dock's right side (:189-194, the mode pill at :190), the drawer (:196-209; the left pane :199-207 with its controls row :200-206) and the toast (:214-217).
- `web/console.css` -- the tokens (:7-76: `--lavender`, `--green`, `--peach`, `--mauve`, `--red`, `--pink`, `--crust`, `--subtext0`, `--subtext1`, `--font-mono`), the `[hidden]` override pattern (:217, :794), `.sys-dock-right` (:1249), `.dock-mode-pill` (:1257-1273), `.telemetry-split` (:1300-1305), `.telem-pane` (:1307-1318), `.sync-btn` (:1361-1386) and reduced motion (:1423-1445).
- `mockups/picoloco_rp2350_spotify_connect_console.html` (read only) -- the pill CSS (:1290-1300), the two-column rule (:1335-1340), the banner CSS (:1423-1441), the payload CSS (:1443-1480) and the markup (:1778-1817). Its banner's `role="status"` and its `innerHTML` highlighter are not to be copied.
- `tests/web/console_test.mjs`
  - The header (:1-3), the imports (:5-66), `ELEMENT_IDS` (:70-106) and `DRAWER_BUTTON_IDS` (:108).
  - `FakeElement` (:111-257), whose `append` takes elements only, and `fakeDocument` (:259-339), with the initial state "as in index.html" at :263-302 and `createElement`.
  - `fakeEnv` (:344-382); `answers`, `failsWith`, `rejects`, `notJson` and `hangs` (:384-392); `snapshot()` (:394); `pendingPolls`, `nextPoll` and `started` (:427-437); `flush`, `accepts`, `refuses` and `gated` (:840-853); `liveTimers`, `fire`, `commandRequests` and `toast` (:862-883).
  - The `innerHTML` scan of every module (:1874-1879), the asset list (:3474-3495) and the markup tests (:3497-3665).
- `README.md` -- `### Pico 2 W firmware` (:47-60), the IP fallback (:66-69), the USB lines table (:79-101), the Mongoose paragraph (:103-108), `### Configuration` (:156), the status line in `### Spotify access` (:267-268), `### Console` (:285; the IP at :288; the drawer at :402-419; the USB status line at :457-460) and `POST /api/sync` (:570-579), before `## License` (:581).
- `docs/implementation-artifacts/sprint-status.yaml` -- the story's key, `1-11-understand-status-and-diagnostics`.

## Tasks & Acceptance

**Execution:**
- `src/core/log_level.hpp` (new) -- `LogLevel` (`kError`, `kWarn`, `kInfo`, `kDebug`), its `to_string` (`error`, `warn`, `info`, `debug`) and `kMaxLogMessageBytes` (127). -- The vocabulary the port and the ring share.
- `src/core/log_ring.{hpp,cpp}` (new) -- `LogRing`: `kCapacityBytes` 4096, `append(at_ms, level, message)` as in Always, `for_each(visit)` oldest first with `(at_ms, level, message)`, and `size()`. -- AD-12's ring, testable on the host.
- `src/core/upstream_outcomes.{hpp,cpp}` (new) -- `UpstreamFailure` (`kNone`, `kTimeout`, `kConnection`), `UpstreamOutcome`, and `UpstreamOutcomes` (`kCapacity` 20; `record(at_ms, method, target, status, failure, duration_ms)` keeps the target before its first `?`; `for_each` oldest first; `size()`). -- The 20 outcomes, with the query stripped in the core.
- `src/core/memory_marks.hpp` (new) -- `MemoryMarks`: `static_bytes`, `stack_high_water_bytes`, `heap_high_water_bytes` and `heap_in_use_bytes`, all `std::uint32_t`. -- What the platform measures and the report prints.
- `src/ports/log.hpp` (new) -- `ports::Log` in the `ports::Clock` style: pure virtual `write(core::LogLevel, std::string_view)`, and a non-virtual `[[gnu::format(printf, 3, 4)]] writef(level, format, ...)` that formats into 128 bytes with `std::vsnprintf` and writes the result, cut to 127 bytes. -- AD-12's one log.
- `src/adapters/platform/usb_log.{hpp,cpp}` (new) -- `UsbLog(core::LogRing&, const ports::Clock&, bool echo)`, writing as in Always. -- The ring in every build, USB stdio in Debug.
- `src/adapters/platform/chip_diagnostics.{hpp,cpp}` (new; firmware only) -- `start_memory_marks()`, `memory_marks()` and `read_reset_reason()`, as in Design Notes. -- The facts only the chip knows.
- `src/adapters/spotify/recording_sender.{hpp,cpp}` (new) -- `RecordingSender final : public UpstreamSender`, built from the inner sender, `core::UpstreamOutcomes&` and `const ports::Clock&`, with one listener slot per host, as in Always. -- Every request is recorded without touching the dispatcher's logic.
- `src/adapters/spotify/upstream_transport.{hpp,cpp}` -- Add `open_connections()`: the slots that hold a connection. -- `outbound`.
- `src/adapters/platform/wifi_link_events.{hpp,cpp}` and `wifi_link.{hpp,cpp}` -- The constructors take `ports::Log&`; the prints become log writes at their levels; add `status()` (`off`, `joining`, `online`) and `WifiLink::status()`, which forwards it. Update the comments that say USB. -- `wifi`, and the log.
- `src/adapters/platform/sntp_clock.{hpp,cpp}` -- The constructor becomes `(mgr, clock, log, server_url = kPoolUrl)`; the prints become log writes. -- The log.
- `src/adapters/spotify/upstream_dispatcher.{hpp,cpp}` -- The constructor takes `ports::Log&` last; every `std::printf` becomes a log write at its level with the same text; the class comment says it logs. -- The log.
- `src/adapters/http/diag_json.{hpp,cpp}` (new) -- `PlatformFacts` (`reset_reason`, `wifi`, `time_synced`, `outbound_connections`, `memory`), the abstract `DiagSource` (`facts() const`), `DiagJson` and `print_diag_json`, a `%M` printer like `print_state_json`. -- The report, streamed with no buffer.
- `src/adapters/http/console_server.{hpp,cpp}` -- The constructor also takes `const core::LogRing&`, `const core::UpstreamOutcomes&` and `const DiagSource&`; route `GET /api/diag` before the fallback; update the class comment. -- The report's HTTP surface.
- `src/app/main.cpp`
  - Call `start_memory_marks()` and `read_reset_reason()` first in `main()`.
  - Add the globals `log_ring`, `usb_log` (echo from `PICOLOCO_DEBUG_BUILD`), `upstream_outcomes` and `recorder`, and a `DiagSource` that gathers `wifi.status()`, `sntp.time_sync().trusted()`, `transport.open_connections()`, `memory_marks()` and the boot's reset reason.
  - Pass the log to `WifiLink`, `SntpClock` and the dispatcher, the recorder to the dispatcher, and the diagnostics to the console. The 5 s line and the two boot lines go through the log. Update the comments.

  -- The wiring.
- `CMakeLists.txt` -- Add `log_ring.cpp` and `upstream_outcomes.cpp` to the core, and `diag_json.cpp`, `usb_log.cpp`, `chip_diagnostics.cpp` and `recording_sender.cpp` to the firmware; add `target_compile_definitions(picoloco PRIVATE $<$<CONFIG:Debug>:PICOLOCO_DEBUG_BUILD>)`. -- The sources and the build switch.
- `CMakePresets.json` -- `pico2_w` sets `CMAKE_BUILD_TYPE` to `Release`; add a `pico2_w_debug` configure preset (inherits `pico2_w`, `CMAKE_BUILD_TYPE` `Debug`, display name `Pico 2 W firmware (Debug)`) and its build preset. -- A Debug firmware anyone can build.
- `tests/core/log_ring_test.cpp` and `tests/core/upstream_outcomes_test.cpp` (new) -- The Bounds row, the ring's levels, order, eviction and UTF-8 cut, the path's query stripping and truncation, and the failures. -- The core rules.
- `tests/adapters/usb_log_test.cpp` (new) -- The Echo row, the ring entry's time and level, and `writef`'s formatting and 127-byte cut. -- The Debug/Release split, at stdout.
- `tests/adapters/recording_sender_test.cpp` (new) -- The Failed-requests row, the stripped path, the duration, the forwarding to the right listener, and two hosts in flight at once (with a small local two-host fake, since the shared fake holds one listener). -- The outcome rules.
- `tests/adapters/console_server_test.cpp`
  - The base fixture owns a `LogRing`, `UpstreamOutcomes`, a fake `DiagSource` and a `UsbLog` with echo on. Add the Report and Other-methods rows, "not a read", and a message with `"` and `\` plus an empty one.
  - `ConsoleEndToEndTest` wraps `sender_` in a `RecordingSender` and passes the log. Add the Live-outcomes and Redaction rows. Update the header comment.

  -- The report over loopback.
- `tests/adapters/upstream_dispatcher_test.cpp`, `wifi_link_events_test.cpp`, `sntp_clock_test.cpp`, `spotify_tls_live_test.cpp` and `upstream_transport_test.cpp` -- Pass a `UsbLog` with echo on, so every stdout assertion stays as it is. Add `status()`'s three answers, and `open_connections()` at 0, then 1 while the silent server holds the connection, then 0 after it closes. -- The changed constructors.
- `tests/CMakeLists.txt` -- Add the new test sources, `usb_log.cpp` to every target that builds a logging adapter, `recording_sender.cpp` to `spotify_upstream_test` and `console_http_test`, `diag_json.cpp` to `console_http_test`, and a `usb_log_test` target. -- The tests build.
- `web/diagnostics.mjs` (new, pure) -- `PHRASES`, `ERROR_STATUSES`, `DIAG_COPY` (the banner copy), `retryLeft(snapshot, elapsedMs)`, `pillOf(exchange, snapshot, retryLeftS)`, `bannerOf({ mode, snapshot, readFailure, retryLeftS })`, `readFailureOf(readExchange)`, `routeText(payload)` and `jsonTokens(value)` (`[{ text, kind }]`, whose texts join to `JSON.stringify(value, null, 2)`, adjacent punctuation merged). -- The drawer's rules, testable without a DOM.
- `web/app.mjs`
  - The inspecting fetch as in Design Notes, in Live from the start and in each `setMode`.
  - The state `exchange`, `readExchange` (the last `GET /api/state` exchange), `payload`, `readFailure` and `lastError`. `renderStatus()` draws the pill, banner and last error; `renderPayload()` draws the tag and box with `createElement` spans.
  - `showToast` keeps a red toast's text as the last error. `poll()` sets or clears `readFailure` and the last error as in Always. `setMode` resets the drawer. The 1 s interval and the returned `tick` run `renderProgress` and `renderStatus`. Update the header comment.

  -- The drawer's browser rows.
- `web/index.html` -- The pill after `#dockModePill`; under the controls row, `<div class="api-status-banner warn" id="apiStatusBanner">` with `<p class="banner-text" id="bannerText">Connecting to picoloco.local…</p>` and `<p class="banner-last-error" id="bannerLastError" hidden></p>`; a second `telem-pane` with the `Last Payload` header (`id="lastPayloadLabel"`), `#lastRouteTag` (`No reply yet`) and `<pre class="json-code-box" id="jsonPayloadInspector" tabindex="0" aria-labelledby="lastPayloadLabel">`. -- The surfaces FR10 names.
- `web/console.css` -- Port the mockup's pill, banner and payload rules and the 840 px two-column rule; add `.dock-status-pill.warn` (peach), `.json-null` (mauve), `.banner-text` and `.banner-last-error` (red, with a `[hidden]` override). Never `outline: none`. -- DESIGN.md's drawer.
- `tests/web/console_test.mjs`
  - The fake DOM: the new IDs with `index.html`'s initial state.
  - `diagnostics.mjs`'s rules, every browser row of the matrix through the console, the four statuses' banners, the tick countdown, and a late Live reply after a switch.
  - The markup: the pill's place and `aria-hidden`, a banner with no `role` or `aria-live`, and the payload pane. Add `diagnostics.mjs` to the asset list, and make the header say stories 1.6 to 1.11.

  -- The browser rows under test.
- `README.md`
  - Firmware: Release prints nothing on USB serial, and `pico2_w_debug` builds a Debug firmware that does. The IP fallback needs a Debug build or the router.
  - The lines table becomes the log: every build keeps the lines, with a level column, in the 4 KB RAM log that `/api/diag` returns, and Debug builds also print them; the status line is Debug-only and never kept. Mongoose's messages reach neither.
  - The Configuration and Spotify-access status-line mentions say Debug build, and the other places that say the Pico "prints" a line say it logs it. `### Console`: the pill, banner, last error, `Last Payload` and its colors, and the two columns. The API: `GET /api/diag` and its fields.

  -- User documentation.
- `docs/implementation-artifacts/sprint-status.yaml` -- At finalization, set `1-11-understand-status-and-diagnostics` to the run's final status. -- Sprint tracking, as for stories 1.2 to 1.10.

**Acceptance Criteria:**
- Given the host preset, when `cmake --preset host`, `cmake --build --preset host` and `ctest --preset host` run, then every test passes, including `layering`, `console_http_test`, `spotify_upstream_test`, `usb_log_test`, and `web_console` when Node.js is on the `PATH`.
- Given the `pico2_w` and `pico2_w_debug` presets, when both firmwares are built, then both link and pass the flash-reserve and lwIP checks, and `PICOLOCO_DEBUG_BUILD` appears in `build/pico2_w_debug/compile_commands.json` and nowhere in `build/pico2_w/compile_commands.json`.
- Given a browser opened on `web/` against a throwaway stub API that logs every request and can fail on demand, when the drawer is used, then:
  - it is collapsed and skipped by Tab until the dock opens it;
  - open, it shows the pill, the banner and `Last Payload`, with keys lavender, strings green, numbers peach and booleans mauve;
  - at 840 px and wider its two panes sit side by side, and below 840 px they stack, with no horizontal overflow at 320 px;
  - a failing stub turns the pill red and the banner shows the failure, which stays as `Last error` after the stub recovers;
  - no element in the drawer is a live region.
- Given `src/`, `web/` and `README.md` after the change, when they are searched, then:
  - `.expose()` matches only `wifi_link.cpp`, `flash_config_store.cpp`, `token_endpoint.cpp` and `bearer_header.cpp`;
  - `\bprintf\(` matches only `src/adapters/platform/usb_log.cpp`;
  - `client_secret`, `mg_log_set_fn`, `mg_json_get_str`, `mg_json_unescape` and `device_id=` match nothing in `src/`;
  - `innerHTML` in `web/` is assigned only `DEVICE_ICONS` entries and `LOCK_ICON`, and no remote URL appears in `web/`.
- Given the README, when a user reads it, then it explains Debug and Release logging and how to build each, the log levels, `GET /api/diag` and its fields, and the drawer's pill, banner, last error and `Last Payload`.

## Spec Change Log

## Review Triage Log

### 2026-12-06 — Review pass
- verdicts: 35 findings — high 0, medium 0, low 21, false 11, maybe-false 3
- The blind hunter's ninth bullet holds two separate claims, so it is logged as two rows (9a, 9b).
- findings:
  - `low` `patch` Release builds still print on USB serial: the cyw43 driver's `[CYW43]` warnings go through `printf`, and so does the SDK's panic message — Real: `PICO_CYW43_LOGGING_ENABLED` defaults to 1 (`cyw43_configport.h:205-207`), and the Release image held 14 `[CYW43]` format strings.
    - Fixed in `CMakeLists.txt`: every non-Debug build defines `PICO_CYW43_LOGGING_ENABLED=0`. The relinked Release image holds none; Debug keeps its 14.
    - The README now says a Release firmware prints nothing on USB serial apart from the SDK's message if it ever panics.
  - `false` `reject` `diag_json.hpp`'s "streams straight into the connection with no JSON buffer" is false, and the report's heap use risks running out of memory — Refuted on both counts.
    - The printer writes into the connection's own send buffer, with no separate JSON buffer; `state_json.hpp` uses the same wording for `/api/state`.
    - The 4 KB ring and the 20 outcomes bound the report at about 14 KB (195 `time synced` entries). That is a little above the spec's "about 10 KB" accepted limit, but six reports at once take about 84 KB of a heap region of about 470 KB, and no out-of-memory path was shown.
  - `low` `patch` The `no_lwip_fail` exemption in `tools/check_no_lwip.cmake` has no test — Same root cause as the first verification gap; fixed there.
  - `maybe-false` `defer` The reset-reason order and the stack painting are untested and unverified on hardware — Only a Pico 2 W can show whether the RP2350 sets the expected `chip_reset` bits for each reset and whether the marks read sensibly. The painted range was checked in the ELF: SCRATCH_X and SCRATCH_Y hold only linker markers. Medium (unverified), recorded in `deferred`. Adding raw register bits to the report would edit this build's spec.
  - `low` `patch` The README lists `reset_reason` `watchdog` though no build arms a watchdog — Real: nothing in `src/` calls `watchdog_enable()`; story 1.15 adds it. The README now says the firmware arms none yet, so `watchdog` does not occur.
  - `low` `reject` A state read whose body is cut off after a `200` head is labelled `not a v1 snapshot`, beside a green `200 OK` pill — Real in `web/app.mjs` (`inspected()`, `readFailureOf()`), but the connection would have to stall between the head and the body of a ~2 KB LAN reply. The banner is still red and the failure is still kept; only the detail word is wrong. The fix adds a branch that classifies `json()` rejections.
  - `low` `patch` Nothing tests that `Last Payload` survives a failed read, and the `{v:2}` case is undocumented — Same root cause as the second verification gap; fixed there. The `{v:2}` case already matches the README ("Only a body the console reads appears there") and is now asserted.
  - `low` `reject` The drawer hard-codes `picoloco.local`, and its steps say "rebuild the pico2_w preset" even to someone on a Debug build — Real but cosmetic. The spec's banner copy mandates both strings, which match the main surface's first-load `picoloco.local`, the `Synced with picoloco.local` toast and the README's recovery steps. Changing them edits this build's spec.
  - `maybe-false` `reject` (9a) The focusable `<pre>` has `aria-labelledby` but no role, so its accessible name may be dropped — An accessibility-tree check in Chrome or VoiceOver would settle it. If true it is low, since focusing the box still reads its JSON, so it is rejected with this note.
  - `low` `patch` (9b) The status pill is `aria-hidden`, which the README's "screen readers do not announce them" understates — Fixed in `README.md`: screen readers skip the status pill, and announce none of the drawer's changes.
  - `low` `reject` The report does not say whether a Debug or Release build produced it — A `build` field changes the report's specified v1 shape, which edits this build's spec. The two builds differ only in USB output, which the report doesn't describe.
  - `low` `reject` Entries dropped from the log and the outcomes are invisible — A counter adds report fields, which edits this build's spec. The first entry's `at_ms` and `uptime_ms` already show the window the log covers.
  - `low` `reject` `Last error` has no age — This is an accepted limit in the spec. A relative age adds ticking copy, which edits this build's spec.
  - `low` `reject` Upstream outcomes leave out the host, so `/api/token` looks like a Pico route — A `host` field edits the report's specified shape. The README documents `upstream` as the requests to Spotify, and `/api/token` is the only path not under `/v1/`.
  - `low` `reject` The console never links to `/api/diag` — AC1 and FR10 list the drawer's contents, and the diff implements them. A link is new UI, which edits this build's spec; the README documents the URL.
  - `low` `reject` Release still schedules the Debug-only status line every 5 s — It formats one short string every 5 s with no visible effect. Gating the timer adds a build-dependent branch for no user-visible gain.
  - `low` `reject` A body read that aborts after a `200` head is reported as `not a v1 snapshot` — Same root cause and route as the blind hunter's sixth row.
  - `false` `reject` Log text with control bytes or invalid UTF-8 would make `/api/diag` invalid JSON — No such text can reach `print_string`. Every message is a fixed format whose arguments are IP digits, reason constants, integers and command-kind names, and every method and path comes from the dispatcher's constant targets.
  - `low` `patch` Release prints the cyw43 driver's warnings on USB — Same root cause as the blind hunter's first row; fixed there.
  - `false` `reject` Each report heap-allocates up to ~20 KB — Same refutation as the blind hunter's second row: about 14 KB at worst, bounded by the ring and the 20 outcomes.
  - `low` `reject` A `200` whose body is no v1 snapshot shows a green pill beside a red banner — Real, and exactly what the spec's pill rules say: a `200` reads `200 OK`. Making it red edits this build's spec, and such a reply needs a proxy or other firmware.
  - `low` `patch` The `no_lwip_fail` exemption has no test (pre-verified: a misspelled list variable went undetected) — Added `tests/tools/test_check_no_lwip.py`, registered as ctest `check_no_lwip`, with six cases.
    - Passing: a clean map, and the stub alone.
    - Failing: an lwIP line, an mbedTLS line, a line holding both the stub and `cyw43_lwip`, and a missing map.
    - Mutation-checked: the misspelled variable fails 3 cases, and removing the exemption fails 2.
  - `low` `patch` No test checks that a failed read leaves `Last Payload` unchanged (pre-verified) — The failed-read test now asserts that the route tag stays `GET /api/state · 200` and the payload text stays as it was. The exception is the `{v:2}` body, which is read and so replaces it. Mutation-checked: reading `json()` before the status check fails the test.
  - `low` `patch` `"failure":"connection"` is never checked in `/api/diag` (pre-verified) — Added `ConsoleEndToEndTest.TheReportShowsConnectionFailuresWithoutAStatus`. A dropped playback poll and a refused (`kNoConnection`) device poll both show as `"status":null,"failure":"connection"`, the refusal with `"duration_ms":0`. Mutation-checked: renaming the failure to `connection_lost` fails it.
  - `low` `reject` `main.cpp`'s new wiring (the echo flag, the recorder, the debug status line) has no automated check (pre-verified; filed as defer) — Real, but closing it needs a composition root that builds on the host, which is more than a direct correction, and a faulty edit there is rare.
    - The wiring was read in review, both firmwares build, and `PICOLOCO_DEBUG_BUILD` reaches only the Debug compile commands.
    - How it behaves on a Pico is part of the deferred hardware check (the fourth row).
  - `low` `reject` `read_reset_reason()` and the memory marks are untested (pre-verified; filed as defer) — A host test would restate the spec's precedence table behind fake SDK headers, which is more than a direct correction. The open question is what the chip actually reports, deferred under the fourth row.
  - `false` `reject` D1: the drawer never shows the Pico's health, outcomes or log from `/api/diag` — AC1 and FR10 list the drawer's contents (mode, connection or error status, Sync and the last console API payload), and the diff implements them. `/api/diag` is AC2's separate surface.
  - `maybe-false` `defer` D2: the chip facts and the Debug/Release split are exercised only through fakes and a flag — Same root cause and route as the fourth row.
  - `false` `reject` D3: the default (Release) firmware no longer prints on USB, so the IP fallback needs a Debug build or the router, and the lwIP check was loosened — Refuted on both counts.
    - AD-12 ("USB stdio in Debug builds") and the architecture's "Debug (USB stdio logs) and Release" select this reading. Story 1.3's IP fallback still holds in a Debug build, and the README says how to get the IP.
    - The lwIP-check exemption was verified: the Debug map's only matches are the SDK's `no_lwip_fail` stub, and a planted lwIP line still fails. It is now tested (the first verification gap).
  - `false` `reject` D4: rendering, layout and tab order are checked only in a fake DOM — Re-run during this review in headless Chrome against a stub API that logs every request; all 32 checks passed:
    - computed colors: keys lavender, strings green, numbers peach, booleans mauve;
    - the panes side by side at 1024 and 840 px, stacked at 839 px, and no overflow at 320 px;
    - Tab never reaches the closed drawer;
    - a failing stub turns the pill red, and the last error survives recovery;
    - no live region, and Simulator sends nothing.
  - `false` `reject` D5: the always-visible dock pill shows technical detail outside the drawer — EXPERIENCE.md's region table makes the Debug dock and the Diagnostics drawer one diagnostics region, and UX-DR18 specifies the dock's mono status pill, red on error. The main surface's copy is unchanged.
  - `false` `reject` D6: only the red-toast-to-last-error path is new, and only one error is kept — AC4's distinct toasts came with stories 1.7 to 1.10 (`Sending…`, `Sent — waiting for Spotify…`, green, red), and UX-DR18 asks the banner to retain "the last error".
  - `false` `reject` D7: the backoff state is missing from `/api/diag` — Story 1.12's AC owns it; story 1.11's AC2 lists the report's fields without it.
  - `false` `reject` D8: `Last Payload` shows only bodies the console reads — As specified and documented; `/api/state` always answers `200` while the Pico is up (AD-5).
  - `false` `reject` D9: the sprint status is still `backlog` and the logs are empty — Both are written at finalization: this log now, and the sprint status in the finalization commit.

## Design Notes

**`/api/diag`**, printed without white space:

```json
{"v":1,"uptime_ms":61234,"reset_reason":"power_on","wifi":"online","sntp":"synced","spotify":"playing",
 "memory":{"static_bytes":41136,"stack_high_water_bytes":2304,"heap_high_water_bytes":98304,"heap_in_use_bytes":61440},
 "connections":{"inbound":1,"outbound":1},
 "upstream":[{"at_ms":1200,"method":"GET","path":"/v1/me/player","status":200,"failure":null,"duration_ms":100},
  {"at_ms":11300,"method":"GET","path":"/v1/me/player/devices","status":null,"failure":"timeout","duration_ms":10000}],
 "log":[{"at_ms":0,"level":"info","text":"spotify token renewed"},
  {"at_ms":11300,"level":"warn","text":"spotify device poll failed reason=timeout"}]}
```

**Levels** of today's lines, without `picoloco: `:

| Level | Messages |
|---|---|
| `error` | `config record write failed; using compiled values`, `console listen failed`, `wifi driver init failed`, `spotify authorization expired; reprovision the Pico`, `refresh token save failed` |
| `warn` | `wifi link lost`, `wifi join failed reason=…`, `time sync failed`, `spotify token renewal failed reason=…`, `spotify token renewal rate limited retry_after_s=…`, `spotify playback poll failed reason=…`, `spotify playback poll rate limited retry_after_s=…`, `spotify device poll failed reason=…`, `spotify device poll rate limited retry_after_s=…`, `spotify <kind> command failed reason=…` |
| `info` | `online ip=… host=picoloco.local`, `time synced`, `spotify token renewed`, `refresh token saved` |
| `debug` | `status=<name>` and ` ip=<a.b.c.d>` while online, every 5 s |

**Reset reason**, the first that applies, read once before anything could arm the watchdog (story 1.15's `watchdog_enable()` sets scratch 4):

| Condition | `reset_reason` |
|---|---|
| `watchdog_enable_caused_reboot()` | `watchdog` |
| `watchdog_caused_reboot()`, or any `HAD_WATCHDOG_RESET_*` bit (`PSM`, `SWCORE`, `POWMAN`, `POWMAN_ASYNC`) | `reboot` |
| `HAD_RUN_LOW` | `run_pin` |
| `HAD_DP_RESET_REQ`, `HAD_RESCUE` or `HAD_HZD_SYS_RESET_REQ` | `debugger` |
| `HAD_GLITCH_DETECT` | `glitch` |
| `HAD_BOR` | `brown_out` |
| `HAD_POR` | `power_on` |
| none of these | `unknown` |

**Memory marks** (`chip_diagnostics.cpp`):
- `static_bytes`: `&end - SRAM_BASE`, plus the sizes of `.scratch_x` and `.scratch_y`.
- `start_memory_marks()`, a `[[gnu::noinline]]` function called first in `main()`:
  - It calls `mallopt(M_TRIM_THRESHOLD, -1)`, so newlib never gives heap back and `mallinfo().arena` only rises.
  - It paints one known word over the stack's free space, from the floor up to the stack pointer (read with `asm volatile("mov %0, sp" : "=r"(sp))`) less 256 bytes. The floor is `__scratch_x_end__` when `.scratch_y` is empty, else `__scratch_y_end__`, so no section is ever painted.
- `stack_high_water_bytes`: `__StackTop` less the lowest word, from the floor up, that no longer holds the paint. A value equal to `__StackTop` less the floor means the stack reached the floor.
- `heap_high_water_bytes` is `mallinfo().arena`, and `heap_in_use_bytes` is `mallinfo().uordblks`.

**Banner copy**, the first condition that applies:

| Condition | Tone | Text |
|---|---|---|
| Simulator | green | `Simulator: demo tracks and outputs run in this page. Nothing is sent to picoloco.local.` |
| No snapshot and no failed read yet | peach | `Connecting to picoloco.local…` |
| The last read failed | red | `GET /api/state failed: <detail>. The console keeps showing the last state and keeps reading.` The detail is `no answer` (the fetch rejected or timed out), `HTTP <code>`, or `not a v1 snapshot`. |
| `starting` | peach | `The Pico is starting: it waits for Wi-Fi, the time sync and its first Spotify poll.` |
| `unprovisioned` | red | `The Pico has no Spotify settings (unprovisioned). On the PC, run tools/auth_helper.py, then rebuild the pico2_w preset and flash the new UF2.` |
| `auth_expired` | red | `Spotify rejected the Pico's authorization (auth_expired). On the PC, run tools/auth_helper.py again, then rebuild the pico2_w preset and flash the new UF2.` |
| `offline` | red | `The Pico has no internet path (offline): DNS, the time sync or the connection fails. It keeps retrying.` |
| `spotify_unavailable` | red | `Spotify isn't answering the Pico (spotify_unavailable). It keeps retrying.` |
| `rate_limited` | peach | `Spotify asked the Pico to slow down (rate_limited). Its next request goes in <n>s.` |
| Otherwise | green | `Connected to picoloco.local: <status> (seq <seq>, age <age_ms> ms).` |

**The inspecting fetch**, one per mode:

```js
// mine: the epoch the mode began with; a later switch makes every record a no-op.
function inspected(fetch, mine) {
  return async (url, options) => {
    const method = options?.method ?? "GET";
    const sentAt = env.now();
    // await fetch(url, options); on a rejection, note { method, url, status: null, ms } and rethrow;
    // else note { method, url, status, ms } (and readExchange for GET /api/state), and return
    // { status, json: async () => { body = await response.json(); payload = {…}; return body; } }
  };
}
```

**Why a decorator for the outcomes.** Every request already goes through `UpstreamSender`, so wrapping it records the token, poll and command requests alike, and the dispatcher's tested logic stays untouched. The core strips the query, so no adapter can store one.

**Why a compacting buffer.** The ring holds whole entries in order, from the oldest at the start; one that doesn't fit moves the rest down past the oldest entries. Log lines are rare, a 4 KB move costs microseconds, and readers never see a wrapped entry.

**Accepted limits:**
- The reset reason and the memory marks are unverified on hardware, since no host can run them.
- Each `/api/diag` reply, up to about 10 KB, is built in Mongoose's send buffer on the heap.
- The pill shows the last exchange, so a command's `202` stands until the next read.
- The last error carries no time: the console's clock is `performance.now()`. `/api/diag` has the Pico's times.
- Release builds print nothing on USB serial, so the IP fallback needs a Debug build or the router.

## Verification

**Commands:**
- `C=~/.pico-sdk/cmake/v4.3.4/bin; $C/cmake --preset host && $C/cmake --build --preset host && $C/ctest --preset host` -- expected: the build succeeds and every test passes, including `layering`, `console_http_test`, `spotify_upstream_test`, `usb_log_test` and `web_console`.
- `node --test tests/web/console_test.mjs` -- expected: every test passes.
- `C=~/.pico-sdk/cmake/v4.3.4/bin; $C/cmake --preset pico2_w && $C/cmake --build --preset pico2_w` -- expected: the firmware links, and the flash-reserve and lwIP checks pass.
- `C=~/.pico-sdk/cmake/v4.3.4/bin; $C/cmake --preset pico2_w_debug && $C/cmake --build --preset pico2_w_debug` -- expected: the Debug firmware links, and both checks pass.
- `grep -c PICOLOCO_DEBUG_BUILD build/pico2_w_debug/compile_commands.json build/pico2_w/compile_commands.json` -- expected: a positive count for the Debug build and `0` for the Release build.
- `grep -rn "\.expose()" src` -- expected: matches only in `wifi_link.cpp`, `flash_config_store.cpp`, `token_endpoint.cpp` and `bearer_header.cpp`.
- `grep -rnE "\bprintf\(" src` -- expected: matches only in `src/adapters/platform/usb_log.cpp`.
- `grep -rnE "client_secret|mg_log_set_fn|mg_json_get_str|mg_json_unescape|device_id=" src` -- expected: no matches.
- `grep -rnE "(src|href)=\"https?:|@import|url\(\s*['\"]?https?:" web` -- expected: no matches.
- `grep -n "innerHTML" web/*.mjs` -- expected: only assignments of `DEVICE_ICONS[…]` and `LOCK_ICON`.

**Manual checks (if no CLI):**
- Serve `web/` with a throwaway stub that answers `/api/state`, the command POSTs and `POST /api/sync`, logs every request, and can be switched to failing. Open it in Chromium and expect:
  - the dock collapsed, Tab skipping the drawer, and the pill reading `Connecting…`, then `200 OK (<ms>ms)`;
  - the drawer open with the green banner, the route tag `GET /api/state · 200`, and the payload's keys lavender, strings green, numbers peach and booleans mauve (computed colors);
  - the two panes side by side at 1024 px and stacked at 600 px, with no overflow at 320 px;
  - with the stub failing: a red `Unreachable` or `HTTP 503` pill and a red banner; once it recovers, a green banner that keeps `Last error: GET /api/state failed: …`;
  - no `role="status"` or `aria-live` inside the drawer.

## Auto Run Result

Status: done

### Summary

The Pico now keeps a 4 KB RAM log and a record of its last 20 Spotify requests, and reports both, with its health, at `GET /api/diag`. The console's Debug drawer shows the connection status, keeps the last error, and shows the last payload.

- **Pico, log.**
  - Every former `printf` goes through one `ports::Log` at a level (`error`, `warn`, `info` or `debug`).
  - `UsbLog` keeps every level but `debug` in `core::LogRing`: exactly 4096 bytes, whole entries, the oldest dropped first.
  - Only a Debug build prints the lines on USB serial. Debug builds come from the new `pico2_w_debug` preset; `pico2_w` is pinned to Release.
  - Non-Debug builds also silence the cyw43 Wi-Fi driver's own warnings.
- **Pico, outcomes.** `RecordingSender` wraps the transport, so every request is recorded in `core::UpstreamOutcomes` (newest 20) without touching the dispatcher's logic. Each record holds its method, its path without the query, and its status or `timeout`/`connection` failure, with its duration.
- **Pico, `GET /api/diag`.** It reports, in a fixed order:
  - uptime, reset reason, Wi-Fi, SNTP and Spotify status;
  - static RAM, the stack's and heap's high-water marks, and heap in use;
  - inbound and outbound connections;
  - the outcomes and the log.

  It is not a read and never contacts Spotify.
- **Browser.** Each mode's requests go through one inspecting fetch.
  - The dock's status pill shows the last exchange: red on failure or an error status, peach and counting down when rate limited.
  - The drawer's banner (not a live region) shows the condition and keeps `Last error: …` after recovery.
  - `Last Payload` shows the last body as colored spans with its route tag, with the two panes side by side from 840 px.

### Files changed

- `CMakeLists.txt`: the new core and firmware sources; `PICOLOCO_DEBUG_BUILD` for Debug, and `PICO_CYW43_LOGGING_ENABLED=0` for every other build.
- `CMakePresets.json`: `pico2_w` pinned to Release; new `pico2_w_debug` configure and build presets.
- `README.md`:
  - Release and Debug firmware, and what each prints on USB.
  - The `### Log` section with levels, and the IP fallback.
  - The drawer's pill, banner, last error and `Last Payload`.
  - `GET /api/diag` and its fields.
- `docs/implementation-artifacts/spec-1-11-understand-status-and-diagnostics.md`: this spec.
- `docs/implementation-artifacts/sprint-status.yaml`: story 1.11 marked `done`.
- `src/core/log_level.hpp`, `log_ring.{hpp,cpp}`, `memory_marks.hpp`, `upstream_outcomes.{hpp,cpp}` (new): log levels, the RAM log, the memory figures and the outcome record.
- `src/core/token_manager.hpp`: a comment now says the adapters log.
- `src/ports/log.hpp` (new): the log port, with `writef`.
- `src/adapters/platform/usb_log.{hpp,cpp}` (new): writes to the RAM log, and to USB when echo is on.
- `src/adapters/platform/chip_diagnostics.{hpp,cpp}` (new, firmware only): reset reason, stack painting and memory marks.
- `src/adapters/platform/{sntp_clock,wifi_link,wifi_link_events}.{hpp,cpp}`: they log through the port; `status()` for Wi-Fi.
- `src/adapters/spotify/recording_sender.{hpp,cpp}` (new): records outcomes.
- `src/adapters/spotify/upstream_dispatcher.{hpp,cpp}`: logs at levels.
- `src/adapters/spotify/upstream_transport.{hpp,cpp}`: `open_connections()`.
- `src/adapters/http/diag_json.{hpp,cpp}` (new) and `console_server.{hpp,cpp}`: `GET /api/diag`.
- `src/app/main.cpp`: wiring for the log, the recorder, the platform facts and the boot-time reset reason and stack painting.
- `tests/CMakeLists.txt`: the new sources, a `usb_log_test` target and the `check_no_lwip` ctest.
- `tests/core/log_ring_test.cpp`, `upstream_outcomes_test.cpp` (new): the core rules.
- `tests/adapters/usb_log_test.cpp`, `recording_sender_test.cpp` (new): the adapter rules.
- `tests/adapters/console_server_test.cpp`: the report over loopback and end to end.
- `tests/adapters/{sntp_clock,spotify_tls_live,upstream_dispatcher,upstream_transport,wifi_link_events}_test.cpp`: the new constructors, levels, `status()` and `open_connections()`.
- `tests/tools/test_check_no_lwip.py` (new): the lwIP/mbedTLS link-map check.
- `tests/web/console_test.mjs`: the drawer's rules and every browser row of the matrix.
- `tools/check_no_lwip.cmake`: ignores the SDK's `no_lwip_fail` stub, which a Debug map keeps.
- `web/diagnostics.mjs` (new), `web/app.mjs`, `web/index.html`, `web/console.css`: the pill, banner and `Last Payload`.

### Review findings

**Pass 1** (35 findings: high 0, medium 0, low 21, false 11, maybe-false 3). No `intent_gap` and no `bad_spec`.

The implementation subagent ran synchronously and could not be re-engaged, so the patches were applied directly. Six entries were patched, all `low`; each new test was mutation-checked.
- **cyw43 warnings** (2 rows). Every non-Debug build defines `PICO_CYW43_LOGGING_ENABLED=0`: the Release image went from 14 `[CYW43]` strings to 0, and Debug keeps them. The README notes the SDK's own panic message.
- **Link-map check** (2 rows). `tests/tools/test_check_no_lwip.py` (6 cases) is now a ctest; it catches a misspelled list variable and a removed exemption.
- **Last Payload after a failed read** (2 rows). The failed-read test asserts the route tag and the payload; it catches `fetchSnapshot` reading a body before checking the status.
- **`"failure":"connection"` in `/api/diag`.** A new end-to-end test covers it; it catches a renamed failure.
- **README.** It now says no watchdog is armed yet, and that screen readers skip the status pill.

Deferred (in frontmatter `deferred`): nothing has run on a Pico 2 W, so the reset reason, the memory marks, the USB split and the report on the device are unverified. Medium (unverified), with the steps to check it.

Rejected, with the reasons recorded in the triage log:
- **A failed read labelled `not a v1 snapshot`** (2 rows). A body cut off after a `200` head is reported that way: rare, and the fix adds a branch.
- **A green pill beside a red banner** for a `200` whose body is no v1 snapshot. This is the spec's pill rule.
- **Spec copy:** the hard-coded `picoloco.local` and the `pico2_w` steps.
- **New report fields or drawer UI** (each would edit the spec):
  - a build field, drop counters and the host of each outcome;
  - an age for the last error;
  - a link to `/api/diag`.
- **The Release status timer.** It formats one string every 5 s, and gating it adds a branch.
- **Firmware-only code without host tests** (2 rows: `main.cpp`'s wiring, and the reset-reason and memory code). Testing it needs a host-built composition root or fake SDK headers; the deferred hardware check covers its behaviour.
- **The payload box's accessible name** (maybe-false; low if true).
- **False (11):**
  - the comment and heap-size claims (2 rows);
  - control bytes in log text;
  - six intent-alignment divergences that the ACs, AD-12, UX-DR18 or story 1.12 settle;
  - rendering, re-run in Chrome with 32 of 32 checks passing;
  - workflow state.

### Follow-up review recommendation

`followup_review_recommended: false`. This run started fresh (`followup_pass` is empty), so the first-pass rule applies. The pass patched 0 `high`, 0 `medium` and 6 `low` entries, which does not meet that rule's bar.

### Verification performed

- **Host.** After the patches, `C=~/.pico-sdk/cmake/v4.3.4/bin; $C/cmake --preset host && $C/cmake --build --preset host && $C/ctest --preset host` passed all 543 tests, including:
  - `layering`, `console_http_test`, `spotify_upstream_test`, `usb_log_test` and `web_console`;
  - the new `check_no_lwip` and `TheReportShowsConnectionFailuresWithoutAStatus`.
- **Node.** `node --test tests/web/console_test.mjs` passed all 177 tests.
- **Firmware.** `pico2_w` and `pico2_w_debug` were both relinked after deleting `picoloco.elf` and `.uf2`; both link and pass the flash-reserve and lwIP/mbedTLS checks.
  - The Release image ends at `0x1007d350` and the Debug image at `0x100823c4`, both clear of `0x103FD000`.
  - `PICOLOCO_DEBUG_BUILD` appears 121 times in the Debug compile commands and never in Release; `PICO_CYW43_LOGGING_ENABLED=0` appears the other way round.
  - `[CYW43]` strings: 0 in Release, 14 in Debug.
- **Greps.**
  - `.expose()` matches only `wifi_link.cpp`, `flash_config_store.cpp`, `token_endpoint.cpp` and `bearer_header.cpp`.
  - `\bprintf\(` matches only `src/adapters/platform/usb_log.cpp`.
  - The credential grep and the remote-URL grep find nothing.
  - `innerHTML` is assigned only `LOCK_ICON` and `DEVICE_ICONS[…]`.
  - `tools/check_layering.py` passes.
- **Matrix audit.** Every Pico and browser row has a covering test that ran and passed.
- **Headless Chrome.** In this review, against a throwaway stub that logs every request and fails on demand, all 32 checks passed:
  - the pill (`Connecting…`, then `200 OK (Nms)`, `aria-hidden`);
  - the drawer collapsed, inert, and skipped by Tab, then open;
  - the computed key, string, number and boolean colors;
  - two panes at 1024 and 840 px, stacked at 839 px, and no overflow at 320 px;
  - a command's `202` in the pill and the route tag;
  - unreachable and `503` turning the pill and banner red, with the last error kept after recovery;
  - no live region, and Simulator sending nothing.
- **Not performed:** a run on a Pico 2 W (deferred).

### Residual risks

- **Hardware.** Nothing has run on a Pico 2 W: the reset-reason precedence, the memory marks, the Release silence and the report on the device are unverified. Medium (unverified), deferred.
- **Default firmware.** It is now silent on USB serial (AD-12), so finding the IP without mDNS needs a Debug build or the router, and the SDK still prints its own message if the firmware ever panics.
- **Report size.** A full log of short lines makes a report of about 14 KB, held on the heap while it is sent; that is above the spec's "about 10 KB" estimate.
- **Misleading labels in rare cases.** A read cut off mid-body is labelled `not a v1 snapshot`, and a `200` with a non-v1 body shows a green pill beside the red banner.
- **Spec trade-offs.**
  - The last error has no age.
  - The drawer's copy names `picoloco.local` even when the console was opened by IP.
  - The payload box's accessible name is unverified (story 1.14).
- **Spec reconciliation.** The spec's Always rule gives the route tag as `<METHOD> <url> · <status>`, but its Never rule keeps query strings out of the drawer. The code follows the Never rule, so `POST /api/volume?percent=30` shows as `POST /api/volume · 202`. The Never rule's "request or response body" can only mean Spotify's, since `Last Payload` shows the console API's bodies.
