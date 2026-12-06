---
title: 'Story 1.7: Control playback with confirmed outcomes'
type: 'feature'
created: '2026-12-06'
status: 'done'
baseline_revision: '635b88d5c11f3c112962f48a268e59cc2819c60e'
review_loop_iteration: 1
followup_review_recommended: true
context:
  - '{project-root}/docs/implementation-artifacts/epic-1-context.md'
  - '{project-root}/docs/planning-artifacts/ux-designs/ux-picoloco-2026-11-29/EXPERIENCE.md'
warnings: [oversized]
deferred:
  - summary: >-
      Pressing Play/Pause again before its command is confirmed sends a second, identical command, which Spotify may reject, so the console reports a failure while playback did change.
    evidence: |-
      The second press reads the unchanged confirmed status, so it sends `pause` (or `play`) again, and the Pico sends it once the first one has finished. Spotify's legacy player-error reasons list `ALREADY_PAUSED` as a 403; the current reference lists no reasons, so today's behaviour is unverified. If Spotify rejects it, the console shows `Pause didn't go through — Spotify didn't accept it.` while the music is paused, and a third press would resume playback.
      To settle it, on a provisioned Pico 2 W: while a track plays, press Space twice within about a second, and watch the USB serial lines and the console. If the second pause fails with `reason=http_403`, decide with the UX owner whether a repeated Play/Pause press while its command is pending should send nothing (EXPERIENCE.md: "repeated presses are not queued"). That changes this spec's intent-contract Press row.
    location: >-
      web/app.mjs press()
    severity: medium (unverified)
  - summary: >-
      Commands have not run on a provisioned Pico 2 W against live Spotify.
    evidence: |-
      Host tests drive the dispatcher with a fake sender, the console server over loopback and the browser code on a fake DOM. A Chromium check against a stub API covered the keys, pending marks, toasts and the failure note. Nothing has sent the bodiless `PUT` and `POST` player commands to api.spotify.com with a real token, or seen Spotify's real answers, including to an empty-body `PUT /v1/me/player/play` while idle on an active device.
      To settle it, run the spec's hardware check: on a provisioned Pico 2 W, open `http://picoloco.local/`, then pause, play, and skip forward and back. Expect each change within about 3 s, confirmed by the console, with no `command failed` USB lines.
    location: >-
      src/adapters/spotify/upstream_dispatcher.cpp
    severity: high (unverified)
  - summary: >-
      No host test checks that a bodiless command PUT or POST is written with `Content-Length: 0`, which Spotify requires.
    evidence: |-
      Play and pause go as bodiless `PUT`s and next and previous as bodiless `POST`s, and Spotify answers such a request without `Content-Length` with `411`. `write_request` (unchanged by this story) always writes the header, but the dispatcher tests use `FakeUpstreamSender`, which never formats a request, and `upstream_transport_test.cpp` only sends `GET /` to a server that counts encrypted bytes. A change that wrote `Content-Length` only for a non-empty body would pass every host test, and every command on the device would fail with `reason=http_411`.
      To close it, add a loopback TLS server to the transport test that captures the request bytes, or move the request formatting behind a seam a host test can reach, and assert `Content-Length: 0` for an empty-body `PUT` and `POST`.
    location: >-
      src/adapters/spotify/upstream_transport.cpp:40-49
    severity: low
---

<intent-contract>

## Intent

**Problem:** The console shows live playback but cannot change it. The Pico has no command endpoints, no command queue and no command state, so nobody can play, pause or skip from PicoLoco, and nothing keeps an accepted command apart from a confirmed change.

**Approach:**
- **Core.** AD-4's `core::CommandQueue` holds commands: one pending per class, the latest wins, and IDs count up within the boot. Transport validation goes with it. `UpstreamScheduler` puts commands between renewals and polls. `Poller::poll_now` makes a poll due as soon as a command reaches Spotify.
- **HTTP adapter.** `POST /api/play`, `/api/pause`, `/api/next` and `/api/prev` validate against the cache. Each answers `202 {"v":1,"command_id":n}` or an AD-5 error. `/api/state` prints `commands`.
- **Spotify adapter.** The dispatcher sends queued transport commands with the bearer header and no device ID. It records `sent`, then `done` or `failed`.
- **Browser.** A Controls card holds Previous, Play/Pause and Next, operated by click or by `Space`, `←` and `→`. It adds pending marks, toasts and a failure note. The Play/Pause icon and label follow only confirmed state.

## Boundaries & Constraints

**Always:**
- **Layering.** Core decides and adapters act.
  - `core/command.hpp`, `CommandQueue`, the scheduler and the poller include only standard and `core/` headers.
  - Commands live in `CommandQueue`, not in `PlaybackModel`, so `Poller` stays the model's only writer.
  - The console server only validates and queues; only the dispatcher sends.
- **Acceptance (AD-4, AD-5).** `POST` to `/api/play`, `/api/pause`, `/api/next` or `/api/prev` is matched by `uri`; the query and the body are ignored. It is checked against the cached model in this order:
  - status `unprovisioned`, `auth_expired`, `starting` or `offline` → `503` with `UNPROVISIONED`, `AUTH_EXPIRED`, `STARTING` or `OFFLINE`;
  - `rate_limited` → `429 RATE_LIMITED`, with a `Retry-After: <retry_after_s>` header and `"retry_after_s":<n>` inside `error`;
  - `no_active_device`, or no device with `active:true` → `404 NO_ACTIVE_DEVICE`;
  - an active device that is `restricted` → `409 RESTRICTED_DEVICE`;
  - otherwise the command is queued, and the reply is `202` with the body `{"v":1,"command_id":<id>}`.

  Every reply carries `Content-Type: application/json`, `Cache-Control: no-store` and `Connection: close`. An error body is `{"v":1,"error":{"code":"<CODE>","message":"<text>"}}`, with the fixed message from Design Notes. The playback state is not checked: Spotify decides, for example, a `next` sent while idle. Other methods on these paths keep today's `404`.
- **The queue (AD-4).**
  - IDs are one `uint32` counter for all classes, starting at 1 each boot.
  - Kinds: `play`, `pause`, `next` and `prev` (class `transport`), `volume` (class `volume`) and `device` (class `device`).
  - Each class keeps its latest command until a newer one replaces it.
  - A newer command supersedes a `queued` command of its class: that one is never sent, and `enqueue` reports its ID. A `sent` command is never cancelled.
  - The next command to send is the oldest `queued` command of any class.
  - States: `queued → sent → done | failed`; `queued → failed` when a command is never sent; `queued → superseded`.
  - A command not sent within 5 s of its acceptance (`kSendDeadlineMs = 5000`) fails with `UPSTREAM_TIMEOUT`. That includes a command held for its replay after a 401: it is dropped and never replayed late.
- **The snapshot.**
  - `commands` is `{"transport":<c>,"volume":<c>,"device":<c>}`, where each `<c>` is `null` before the first command of its class, or `{"id":<n>,"kind":"<kind>","state":"<state>","error":null}`.
  - A `failed` command has `"error":{"code":"<CODE>","message":"<text>"}` instead.
  - The printed `seq` is the model's `seq` plus the queue's `revision()`, which goes up on every queue change. `seq` therefore goes up whenever any part of the snapshot changes (AD-5).
  - No other field changes, and `v` stays 1.
- **Upstream order (AD-4).** `UpstreamScheduler::next(now, command_waiting, poll_due)` returns the first that applies:
  1. `kWait` while something is in flight or authorization has expired;
  2. `kRefresh` when a renewal is due;
  3. `kWait` while not authorized;
  4. `kReplay` while a request is held;
  5. `kCommand` while a command waits;
  6. `kPoll` when a poll is due;
  7. otherwise `kWait`.

  One upstream request is in flight at a time. A command that gets a 401 on its first attempt gets one renewal and one replay, as a poll does.
- **The Spotify request.** It goes to `Host::kApi`, exactly as follows:
  - `play` → `PUT /v1/me/player/play`;
  - `pause` → `PUT /v1/me/player/pause`;
  - `next` → `POST /v1/me/player/next`;
  - `prev` → `POST /v1/me/player/previous`.

  There is no query, so no `device_id`: the command acts on whichever device is active at dispatch. The body is empty; the transport always writes `Content-Length`, and Spotify answers a bodiless `PUT` or `POST` without it with `411`. The only header line is `build_bearer_header`'s, and `header_` is zeroed right after `send`.
- **Dispatch and outcomes.**
  - Before the first send, the command is revalidated against the model. If there is no active device, it fails `NO_ACTIVE_DEVICE` unsent; if the active device is restricted, it fails `RESTRICTED_DEVICE` unsent.
  - Outcomes follow the table in Design Notes. A `2xx` reply means `done`, and then `Poller::poll_now(now)`.
  - `kBusy` and `kNotTrusted` change nothing: the command stays queued, and its deadline keeps running.
  - When `invalid_grant` latches, every queued command fails with `AUTH_EXPIRED`.
  - `volume` and `device` commands have no Spotify request yet, and nothing queues them before stories 1.9 and 1.8. The dispatcher fails one with `UPSTREAM_REJECTED` rather than send it.
- **`Poller::poll_now(now)`.** The next poll becomes due at `now`, but never before a pending `Retry-After` wait ends. A poll in flight absorbs it, because its settling schedules the next one. The 60 s reader window and the blocked statuses still apply.
- **Browser.**
  - The Play/Pause icon, `aria-label` and `title` come only from the last snapshot's status.
  - Each console has at most one pending transport command: the latest press replaces it, and a late reply to an older press is ignored.
  - Every command `POST` is aborted after 5 s.
- **USB.** The only new output is `picoloco: spotify <kind> command failed reason=<reason>` (Design Notes). A command that succeeds prints nothing.
- **AD-10 and secrets in `src/`.**
  - No new `expose()` call sites.
  - Nothing ever prints, logs or serves a token, the `Authorization` header or an upstream body, and Spotify's error bodies are not read.
  - No heap, `std::string`, `std::vector`, `std::function`, exceptions or RTTI.
  - New frames stay under 256 bytes, and the queue lives in static storage.
- **Local only.** The console loads nothing new from outside the Pico.

**Never:**
- Never send from an HTTP handler or a timer, and never have two upstream requests in flight.
- Never show an accepted command as a playback change before a polled snapshot confirms it. Never swap the Play/Pause icon, label or title optimistically, and never cancel a command that was sent.
- Never send a `device_id` with a transport command. Never call `mg_json_get_str` or `mg_json_unescape`.
- Do not change the AD-5 field set or `v`, `core::Status`, renewals, the poll request, the poll cadence (except through `poll_now`) or the existing USB lines.
- Out of scope:
  - requests, endpoints, revalidation and UI for `volume` and `device`, and device discovery (stories 1.9 and 1.8);
  - `POST /api/sync`, the hidden-tab pause and Simulator (story 1.10);
  - `/api/diag`, the drawer and outcome history (story 1.11);
  - producing the `offline`, `spotify_unavailable`, `rate_limited` and `no_active_device` statuses, the retry countdown, the client's unreachable state, and the error mapping of other endpoints (story 1.12);
  - the header LED, Latte, the two-bay layout and a themed focus ring (stories 1.13 and 1.14);
  - the `M` and `T` keys, fader and device-card key handling, and announcements beyond the toast region (stories 1.9, 1.8 and 1.14).

## I/O & Edge-Case Matrix

The Pico:

| Scenario | Input / State | Expected Output / Behavior | Error Handling |
|----------|--------------|---------------------------|----------------|
| Accepted | A transport `POST` with status `playing`, `paused`, `idle` or `spotify_unavailable` and an active device that is not restricted | `202 {"v":1,"command_id":n}`. `commands.transport` is `{id:n, kind, state:"queued", error:null}`, and `seq` goes up | No error expected |
| Not ready | Status `starting`, `unprovisioned`, `auth_expired` or `offline` | `503` with `STARTING`, `UNPROVISIONED`, `AUTH_EXPIRED` or `OFFLINE`; nothing is queued | No error expected |
| No device or restricted | No `active:true` device (or status `no_active_device`); the active device restricted | `404 NO_ACTIVE_DEVICE`; `409 RESTRICTED_DEVICE`; nothing is queued | No error expected |
| Rate limited | Status `rate_limited` (reachable from story 1.12) | `429 RATE_LIMITED`, with the `Retry-After` header and `retry_after_s` taken from the model | No error expected |
| Latest wins | A transport command while another is still `queued` | The queued one is superseded and never sent; the newer one becomes `commands.transport` | No error expected |
| In flight survives | A transport command while another is `sent` | The sent one finishes, and the newer one is sent after it | No error expected |
| Order | A renewal due, commands queued and a poll due | The renewal, then any replay, then commands oldest first, then the poll; one at a time | No error expected |
| Sent | The scheduler says `kCommand` | The Spotify request from Always goes out, and the state becomes `sent` | `kBusy` or `kNotTrusted`: stays queued |
| Revalidated | At dispatch, no active device, or the active device restricted | Fails `NO_ACTIVE_DEVICE` or `RESTRICTED_DEVICE` without sending | Prints its line |
| Done | Spotify answers `2xx` | `done`; the model is unchanged until a poll; the next request is that poll, even within 2.5 s of the last one | No error expected |
| Rejected upstream | `404`; `429`; any other status, including a `401` on the replay | `failed`, with `NO_ACTIVE_DEVICE`, `RATE_LIMITED` or `UPSTREAM_REJECTED` | Prints `reason=http_<code>` |
| No reply | `kTimeout`; `kConnectionLost`, or `send` returns `kNoConnection` | `failed`, with `UPSTREAM_TIMEOUT` or `OFFLINE` | Prints `reason=timeout` or `reason=connection` |
| 401 | The first attempt gets a `401` | One renewal, then one replay of the same request; the poller sees nothing | Covered by the rows below |
| Held too long | 5 s after acceptance, still held for its replay | `failed` `UPSTREAM_TIMEOUT`; the renewal may finish, but no replay is sent | Prints `reason=expired` |
| Renewal fails while held | The renewal ends `kFailed`, `kRateLimited` or `kAuthExpired` | `failed`, with `UPSTREAM_REJECTED`, `RATE_LIMITED` or `AUTH_EXPIRED` | Prints `reason=renewal_failed`, or `reason=auth_expired` |
| Not sent in time | Still `queued` 5 s after acceptance (a busy upstream, or no Wi-Fi) | `failed` `UPSTREAM_TIMEOUT`; the check also runs while upstream is not ready | Prints `reason=expired` |
| Authorization expires | `invalid_grant` latches while commands are queued | Each queued command fails `AUTH_EXPIRED`, and new `POST`s get `503 AUTH_EXPIRED` | Prints `reason=auth_expired` for each |

The browser (action names: `play` → `Play`, `pause` → `Pause`, `next` → `Next`, `prev` → `Previous`):

| Scenario | Input / State | Expected Output / Behavior | Error Handling |
|----------|--------------|---------------------------|----------------|
| Eligibility | The last snapshot | All three keys are enabled for `playing` or `paused`, and only Play/Pause for `idle`, in each case only when a device has `active:true` and is not `restricted`. All three are disabled before the first snapshot and for every other status. Disabled keys have the `disabled` attribute, and a shortcut for one sends nothing | No error expected |
| Confirmed state | The snapshot's status | `playing`: the pause icon, `aria-label="Pause"` and `title="Pause (Space)"`. Otherwise: the play icon, `Play` and `Play (Space)`. Previous and Next keep `Previous track` / `Previous (Left Arrow)` and `Next track` / `Next (Right Arrow)`. Pending never changes any of these | No error expected |
| Press | A click, or a shortcut for an enabled key | Play/Pause sends `pause` when the status is `playing`, else `play`; Previous sends `prev` and Next sends `next`. `POST /api/<kind>` goes out with `cache: "no-store"`. Only that key gets `aria-busy="true"`. A peach toast says `Sending…` | No error expected |
| Accepted | A `202` reply with `v:1` and an integer `command_id` | A peach toast says `Sent — waiting for Spotify…`, and a state read is requested at once (Design Notes) | No error expected |
| Confirmed | A later snapshot whose `commands.transport` has this ID in state `done` and shows the change (Design Notes) | Pending clears and so does the failure note. A green toast says `Playing`, `Paused`, `Next: <title>` or `Previous: <title>` (just `Next` or `Previous` with no track) | No error expected |
| Still waiting | Still pending 3 s after the press | A peach toast says `Still waiting for Spotify…` | No error expected |
| Unconfirmed | Still pending 10 s after the press | Pending clears. The failure note and a red toast say `<Action> didn't go through — Spotify didn't confirm it.` | No error expected |
| Rejected | Any `POST` outcome other than an accepted `202` | Pending clears at once. The failure note and a red toast say `<Action> didn't go through — <message>` | `<message>` is the envelope's `error.message`, else `PicoLoco didn't answer.`, which also covers a failed or timed-out request |
| Failed later | A snapshot with this ID in state `failed` | As for Rejected, using the command's `error.message` | No error expected |
| Superseded | A snapshot whose `commands.transport.id` is higher than this console's | Pending clears, with no toast and no note | No error expected |
| Failure note | Any failure | One line under the Controls card, with a red LED. It stays after its toast has gone, until this console's next confirmed command | No error expected |
| Shortcuts | `keydown` | `Space` presses Play/Pause, `ArrowLeft` Previous and `ArrowRight` Next, with `preventDefault()`. Ignored with Ctrl, Meta or Alt held, with `repeat` set, or with focus in an `input`, `textarea`, `select` or contenteditable element. `Space` is also ignored while a button has focus: that button's own click handles it | No error expected |
| Toast | Any toast | One at a time: a newer toast replaces the text and the LED tone (green, peach, red or mauve) and restarts the ~2.1 s timer. The region has `role="status"` and `aria-live="polite"` | No error expected |

</intent-contract>

## Code Map

**Core:**
- `src/core/upstream_scheduler.{hpp,cpp}`
  - The `Next` enum is at hpp:14-19, and `next(now, request_waiting)` at hpp:31 and cpp:14-28; a replay ignores `request_waiting`.
  - `request_sent`, `request_failed` and `request_answered` are at cpp:46-65, and `holding()` at hpp:52.
  - A held request is dropped when its renewal does not renew (cpp:35-44).
- `src/core/poller.{hpp,cpp}`
  - The class is at hpp:20-80, with `model_` at :73, and `poll_due` is at cpp:58-61.
  - The rate-limited settle is at cpp:76-79, and `settle` at cpp:98-101.
  - `model_` is a `PlaybackModel&`; add a `const` accessor so the dispatcher can revalidate.
- `src/core/playback_model.hpp`
  - `Device` is at :40-50 and `devices()` at :71.
  - The model has no ID for a track; Design Notes compare tracks by their fields.
- `src/core/status.hpp:24-48` -- the constexpr `to_string` pattern to copy for the new enums. `status_test.cpp` is the matching test pattern.
- `src/core/token_manager.hpp`
  - `Renewal` is at :50.
  - `authorized()` is at :76 and `auth_expired()` at :79.

**Spotify adapter:**
- `src/adapters/spotify/upstream_dispatcher.{hpp,cpp}`
  - `InFlight` is at hpp:48.
  - `poll()` is at cpp:47-71, with the `scheduler_.next` call at :58.
  - `on_response` is at cpp:73-104 and `on_failure` at cpp:106-118.
  - `send_poll` (cpp:142-165) is the pattern for sending; it zeroes `header_` at :147.
  - In `finish_refresh` (cpp:167-179), the held-poll branch generalizes to whatever is held.
  - `finish_poll` (cpp:181-204) handles the `kAwaitRefresh` hold.
- `src/adapters/spotify/player_endpoint.{hpp,cpp}` -- `kPlayerTarget` is at hpp:13-14. The new transport-request table and reply mapping go here.
- `src/adapters/spotify/upstream_sender.hpp:49-56` -- the `send` contract: one callback per `kAccepted`, and synchronous refusals.
- `src/adapters/spotify/upstream_transport.cpp:40-49` -- `write_request` always writes `Content-Length`, so no change is needed for an empty body.
- `src/adapters/spotify/bearer_header.hpp` -- reuse it; this story adds no new `expose()` site.

**HTTP adapter and app:**
- `src/adapters/http/console_server.{hpp,cpp}`
  - The constructor is at hpp:26 and `kStateHeaders` at cpp:11-12.
  - `answer()` (cpp:71-90) routes by `uri` and `method`; everything else goes to `mg_http_serve_dir`.
- `src/adapters/http/state_json.{hpp,cpp}`
  - `StateJson` is at hpp:13-16.
  - The `commands` literal is at cpp:83.
  - `print_text` (cpp:19-22) is the safe way to print strings.
- `src/app/main.cpp` -- the static objects are at :80-85, and the loop at :96-100.

**Tests and build:**
- `tests/core/upstream_scheduler_test.cpp` -- every `next(now, bool)` call (30 sites) and `Next::kRequest` move to the new signature.
- `tests/core/poller_test.cpp:23-90` -- the fixture and its `poll()` helper.
- `tests/adapters/upstream_dispatcher_test.cpp`
  - `is_fixed_line` (:84-95) needs the command line.
  - The fixture is at :119-205, with the teardown that checks for markers and body text at :126-137.
  - `send_first_poll` is at :187-194, and the held-poll fixture at :713-747.
- `tests/fakes/fake_upstream_sender.hpp` -- `last_method`, `last_target`, `last_headers_view` and `last_body`; `respond` and `fail`.
- `tests/adapters/console_server_test.cpp`
  - The fixture is at :122-182, and `request()` (:150-157) can send a `POST`.
  - `ConsoleEndToEndTest` (:294-379) is the end-to-end pattern.
  - The fixture's `poller_` can be driven with a hand-built `core::PlayerReply` to set a restricted or missing device.
- `tests/adapters/state_json_test.cpp` -- parse-back tests of the snapshot.
- `CMakeLists.txt:54-67` (`picoloco_core`) and `tests/CMakeLists.txt:14-28` (`host_tests`).

**Browser:**
- `web/app.mjs`
  - `fetchSnapshot` is at :21-35; copy its abort pattern for the `POST`.
  - `createConsole` is at :40-150: `el` at :42-56, `render` at :115-127, `poll` at :131-139 and `start` at :141-149.
  - The browser start-up block (:152-160) supplies `env`.
- `web/snapshot.mjs:49-53` -- `activeDeviceName`, the active-device rule. `web/progress.mjs:14` -- `elapsedMs`, which gives the progress baseline.
- `web/index.html:63-79` -- the second bay, labelled `Playback Progress`; it becomes `Playback Controls` and gains the Controls card. The CSP (:6) already allows same-origin `fetch` `POST`.
- `web/console.css`
  - The play-key tokens are at :53-58.
  - `.control-card` and `.card-label-row` are at :513-530.
  - The reduced-motion block is at :573-584.
- `tests/web/console_test.mjs`
  - `ELEMENT_IDS` is at :16-30, `FakeElement` at :32-62, `fakeDocument` at :64-74 and `fakeEnv` at :78-108. Its `fetch` serves every URL from one queue.
  - The `snapshot()` builder is at :120-142, and `started()` at :166-174.
- `mockups/picoloco_rp2350_spotify_connect_console.html` -- what to port; use its classes but none of its demo logic:
  - CSS: `.control-stack` (:782-787), `.transport-well` and `.hw-key` (:854-900), `.shortcut-cap` (:902-911) and `.hw-key.play-actuator` (:915-938; skip the Latte rule); the LEDs and `pulseLed` (:339-375); `.hw-toast` (:1482-1508).
  - Markup: the Controls card and its SVGs (:1661-1690), and the toast (:1826-1830).
  - Scripts: `showToast` (:2142-2155) and the key handler (:2684-2704).
  - Its `togglePlayPause` and `nextTrack` (:2505-2520) are optimistic demo code; do not port them.
- `docs/planning-artifacts/ux-designs/ux-picoloco-2026-11-29/mockups/key-states.html:1242-1262` -- the pending style (`[aria-busy="true"]`: peach 1.5px border, keycap at 60%) and the disabled style (40% opacity, `not-allowed`).
- UX rules:
  - `EXPERIENCE.md`: transport keys and the failure note (:62, :67), toasts (:73), state patterns (:75-99), shortcuts (:107-112) and labels (:123-124).
  - `DESIGN.md`: the key and toast tokens (:194-225), and the pending, failure-note and disabled looks (:325-327).
- `README.md` -- the USB table (:79-98), `### Console` (:282-323) and the `/api/state` paragraph (:325-337), which says every `commands` entry is `null`.

## Tasks & Acceptance

**Execution:**
- `src/core/command.{hpp,cpp}`, `tests/core/command_test.cpp`
  - Add the enums `CommandClass`, `CommandKind`, `CommandState` and `ApiError` (the 11 AD-5 codes in Design Notes), with `kCommandClassCount = 3`.
  - Add `class_of(kind)` and constexpr `to_string` for each enum. The texts are the snake-case snapshot values and the `UPPER_SNAKE` codes.
  - Add `active_device(model)`, the first device with `active`.
  - Add `check_transport(Status, const Device* active)`, the acceptance rules in Always, and `check_transport_target(const Device* active)`, their device half.
  - The `CommandState` comment says the queue never stores `kSuperseded` (Design Notes).
  - Test every status and device case and every `to_string`.

  -- The pure AD-4 and AD-5 vocabulary and rules.
- `src/core/command_queue.{hpp,cpp}`, `tests/core/command_queue_test.cpp` -- Add `CommandQueue` as in Design Notes, and test:
  - IDs across classes;
  - one latest command per class;
  - supersession that is reported and never sent;
  - a sent command surviving a newer one;
  - oldest-first selection across classes;
  - each state change, with `latest` updated only when the IDs match;
  - `revision()`;
  - the deadline.

  -- AD-4's queue, host-tested.
- `CMakeLists.txt`, `tests/CMakeLists.txt` -- Add `src/core/command.cpp` and `src/core/command_queue.cpp` to `picoloco_core`, and `core/command_test.cpp` and `core/command_queue_test.cpp` to `host_tests`. -- Both presets build the new core.
- `src/core/upstream_scheduler.{hpp,cpp}`, `tests/core/upstream_scheduler_test.cpp`
  - `Next` becomes `kWait`, `kRefresh`, `kReplay`, `kCommand` and `kPoll`, and `next(now_ms, bool command_waiting, bool poll_due)` follows the order in Always.
  - Add `drop_held()`, which gives up the held request's replay.
  - Update the existing tests.
  - Add AC 7's test: queue transport, volume, device and a second transport and a second volume command, then expect `kRefresh` first, then the three remaining commands oldest first as `kCommand`, then `kPoll`.

  -- Commands sit between renewals and polls.
- `src/core/poller.{hpp,cpp}`, `tests/core/poller_test.cpp`
  - Add `poll_now(now_ms)` as in Always, and `const PlaybackModel& model() const`.
  - Test four cases: due at once after a settled poll; held back by a pending `Retry-After`; absorbed by a poll in flight; still subject to the reader window and the blocked statuses.

  -- AD-3's poll right after a command.
- `src/adapters/spotify/player_endpoint.{hpp,cpp}`, `tests/adapters/player_endpoint_test.cpp`
  - Add `transport_request(CommandKind)`, which returns `{method, target}` for the four transport kinds and `nullopt` for `volume` and `device`.
  - Add `command_reply_error(int http_status)`, which returns `nullopt` for `2xx` and otherwise `404 → NO_ACTIVE_DEVICE`, `429 → RATE_LIMITED`, anything else `→ UPSTREAM_REJECTED`.
  - Test both tables.

  -- The only place the Spotify transport requests are written down.
- `src/adapters/spotify/upstream_dispatcher.{hpp,cpp}`, `tests/adapters/upstream_dispatcher_test.cpp`
  - Add `core::CommandQueue&` after the `Poller&` argument.
  - Implement the golden flow and the outcome table in Design Notes, with `InFlight::kCommand` and a `held_` member that tracks what the scheduler holds.
  - Update the class comment.
  - Test every Pico row of the matrix through the fake sender: methods, targets, the header and its zeroing, the empty body and the absent `device_id`; the order and one request at a time; each outcome and its line; a `401` replay; the held-command cases; both deadlines; revalidation; the `AUTH_EXPIRED` sweep; `unsupported`.
  - Also test two cases. First, a command still in flight at `accepted_ms + kSendDeadlineMs`, whether a first send or a replay, is not expired: nothing is printed, it stays `sent`, and a late `204` makes it `done`. Second, a poll replayed and answered after a 401, followed by a failed renewal, does not delay the poll that is due.
  - `is_fixed_line` accepts the new line, and stdout still holds no marker or body text.

  -- The only code that sends commands.
- `src/adapters/http/api_error.hpp` (new), `src/adapters/http/state_json.{hpp,cpp}`, `tests/adapters/state_json_test.cpp`
  - `api_error.hpp` gives each `ApiError` its constexpr `http_status` and fixed `message` (Design Notes).
  - `StateJson` gains `const core::CommandQueue& commands`. It prints `commands` and the combined `seq`.
  - Add `print_error_json`, a `%M` printer for the error envelope that takes `{ApiError, retry_after_s}`; only `RATE_LIMITED` prints `retry_after_s`.
  - Test null, queued and failed entries, and every code's envelope, by parsing the output back. Check that every message is printable ASCII without `"` or `\`.

  -- The v1 JSON shapes.
- `src/adapters/http/console_server.{hpp,cpp}`, `tests/adapters/console_server_test.cpp`
  - Add `core::CommandQueue&` after `Poller&`, and route the four `POST`s as in Always.
  - Loopback tests:
    - `503 STARTING` before the first poll; `503 AUTH_EXPIRED`;
    - `404` with no active device; `409` with a restricted device;
    - `202` bodies whose IDs go 1, 2; the headers;
    - each of the four paths queues its own kind (`play`, `pause`, `next`, `prev`);
    - `GET /api/play` → `404`;
    - nothing sent upstream from the handler.
  - Extend `ConsoleEndToEndTest` with AC 2 (see Acceptance Criteria) and a superseded `next`.

  -- The outermost HTTP surface.
- `src/app/main.cpp` -- Add a static `core::CommandQueue` and pass it to the dispatcher and the console server. -- The composition root.
- `web/transport.mjs` (new), `web/app.mjs`, `web/index.html`, `web/console.css`, `tests/web/console_test.mjs`
  - `transport.mjs` (pure): command URLs, copy, eligibility, the Play/Pause kind, the baseline, confirmation with `RESTART_MARGIN_MS`, the outcome of a snapshot for a pending command, failure and toast text, `shortcutFor(event, focused)`, and `sendCommand(env, kind)` → `{id}` or `{message}`.
  - `app.mjs`: wire the keys (click and `document` `keydown`), the pending state and its 3 s and 10 s timers, toasts, the failure note, `requestPoll()`, and settling against each new snapshot after `render()`. A pointer click blurs its key, and a shortcut for a disabled key is not prevented (Design Notes).
  - `index.html`: the second bay becomes `Playback Controls`. It holds a `.control-stack` with the Progress card and a Controls card: `btnPrev`, `btnPlayPause` with both icons, and `btnNext`, all initially `disabled`, with keycaps `←`, `Space` and `→`. Add the `failureNote` paragraph after the Controls card. Add the toast (`hwToast`, `toastLed`, `toastText`) after `</main>`. Keep one `h1`.
  - `console.css`: port the Code Map ranges; add the pending and disabled styles, `.is-playing` icon switching and the failure note (one line of red meta text with a red LED); add `.hw-toast`, `.hw-key` transitions and `.led-green` to reduced motion.
  - `console_test.mjs`: give the fake document and env per-URL reply queues, click and `keydown` dispatch, `disabled` and `activeElement`, then test every browser row of the matrix plus: no outside resources; `role="status"` on the toast region; the new keys' labels. Also test the Design Notes rules:
    - with time passing between a snapshot and the press, a stale `done` snapshot (same track, no newer poll) does not confirm Next or Previous, drift smaller than the margin does not either, and a real restart does;
    - after a pointer click on Next, `Space` presses Play/Pause, while a keyboard-activated click keeps the key focused;
    - a shortcut for a disabled key is not prevented.

  -- AC 1, AC 3 and AC 4 in the browser.
- `README.md`
  - `### Console`: the three keys and their shortcuts. Pending means accepted, not done. Confirmation comes from a later poll; after 3 s the console says it is still waiting, and after 10 s it shows the failure note, which stays until the next success.
  - The API paragraph: the four `POST`s, the `202` body, the error envelope and its codes, the `commands.transport` shape and states, the 5 s send deadline, and that `volume` and `device` stay `null`. Only the command replies carry `Cache-Control: no-store`; other methods get the console's `404`. The send order includes the replay of a request held for a renewal, which goes before commands.
  - `### Console`: a newer press replaces the pending one on that console, but a command already sent to Spotify still finishes.
  - Add the new USB line to the table.

  -- User documentation.

**Acceptance Criteria:**
- Given the host preset, when `cmake --preset host`, `cmake --build --preset host` and `ctest --preset host` run, then every test passes: `layering`, the new core, Spotify and HTTP tests, and `web_console` when Node.js is on the `PATH`.
- Given the `pico2_w` preset, when the firmware is built, then it links, and the flash-reserve and lwIP checks pass.
- Given a playing snapshot in `ConsoleEndToEndTest`, when a client sends `POST /api/next`, then:
  - it gets `202 {"v":1,"command_id":1}` with `Cache-Control: no-store`, and the handler sends nothing upstream;
  - `/api/state` then shows `commands.transport` `queued`; after the next loop pass, `sent`, with `POST /v1/me/player/next` at the fake sender;
  - after a `204`, it shows `done` while `track` is unchanged;
  - the following loop pass sends the playback poll at once, and its reply updates `track`.
- Given `src/` after the change, when it is searched for `.expose()`, then only `wifi_link.cpp`, `flash_config_store.cpp`, `token_endpoint.cpp` and `bearer_header.cpp` match, and `client_secret`, `mg_log_set_fn`, `mg_json_get_str`, `mg_json_unescape` and `device_id=` match nothing.
- Given a browser opened on `web/` against a stub API, when the keys are used by click and by keyboard, then the browser rows of the matrix hold: pending marks, the four toasts, confirmation through a later snapshot, and the failure note outlasting its toast.
- Given the README, when a user reads it, then it explains the controls and shortcuts, acceptance versus confirmation, the failure note, the command endpoints and errors, the `commands` field and the new USB line.

## Spec Change Log

### 2026-12-06 — Review loop 1 (bad_spec)
- **Triggered by:**
  - Edge Case Hunter: Next and Previous could be confirmed falsely. The rule compared a snapshot's raw `progress_ms` with a baseline extrapolated to the press. A `done` snapshot whose model predates the press, or a few hundred ms of drift, therefore looked like a jump back, and the console showed `Next: <old title>`.
  - Blind Hunter: after a mouse click on Previous or Next, `Space` pressed that key again. Chromium focuses a clicked button, and the Shortcuts row gives `Space` to a focused button.
- **Amended (outside the intent contract):**
  - Design Notes, Browser confirmation: Next and Previous now compare estimates on both sides, `elapsedMs(snapshot, 0)` against the baseline minus `RESTART_MARGIN_MS` (2000).
  - Design Notes, new "Pointer focus and shortcuts" paragraph: a pointer click blurs its key, and a shortcut for a disabled key is left alone.
  - Design Notes, the `superseded` paragraph: the `CommandState` comment now says the queue never stores `kSuperseded`. Accepted limits are updated to match.
  - Tasks: this pass's patch findings are folded in, so the re-derived code carries them. They add the tests named in the dispatcher, console server and browser tasks, the `CommandState` comment, and the README wording.
- **Known-bad states avoided:**
  - `Next: <old title>` shown for a skip Spotify never made;
  - `Space` skipping again after a mouse click;
  - `Space` and the arrows swallowed while their key is disabled.
- **KEEP:**
  - Attempt 1 passed every Verification command: 371 ctest tests, 58 Node tests, the firmware link with its flash-reserve and lwIP checks, and the greps. It also passed a Chromium check of the keys, pending marks, toasts and failure note.
  - Its full code diff is saved outside the repository, at `/Users/georgiosnikitas/.copilot/session-state/03253cf1-7222-405d-950f-7b9b4e3b953b/files/story-1-7-attempt-1.patch`, and applies cleanly to `baseline_revision` with `git apply`. Re-derive by applying it, then make only the changes this entry lists.
  - Keep in particular:
    - the core vocabulary and `CommandQueue`;
    - the scheduler order with `drop_held()`;
    - `poll_now` with `retry_until_ms_`;
    - the dispatcher's golden flow, outcome table and `held_` tracking, and `settle_renewal`'s printing order: the renewal's line first, then each command's;
    - `api_error.hpp` with `kJsonHeaders` and `error_headers()`, which verification added so that the `Retry-After` header is unit-tested;
    - `state_json`'s commands, combined `seq` and `print_error_json`;
    - the console server's routes;
    - the structure of `transport.mjs` and `app.mjs`: press tokens, `requestPoll`, toasts;
    - the HTML, the CSS port and the README sections;
    - every existing test.
  - Also fix one more patch finding from this pass: drop the unused `kNoBody` in `tests/adapters/console_server_test.cpp`.

## Review Triage Log

### 2026-12-06 — Review pass
- verdicts: 49 findings — high 0, medium 5, low 32, false 7, maybe-false 5
- findings:
  - `low` `reject` Any website a LAN user opens can POST to `/api/play|pause|next|prev`: there is no Origin or Host check, and DNS rebinding works too — Real: `answer()` accepts any simple POST, and browsers send cross-site form posts without a preflight. It needs a page written to target `picoloco.local`, which is unlikely in everyday use, and the harm is playback control, not data. The fix adds Origin and Host guards across the console API, which `/api/state` from story 1.6 shares; that is more than a direct correction. Listed under residual risks.
  - `low` `reject` Commands ignore `Retry-After`. A poll's rate-limit wait does not hold commands back, and a command's own `429` wait is dropped — Real: `UpstreamScheduler::next` returns `kCommand` during `Poller::retry_until_ms_`, and `finish_command` never reads the header. Rate limits are rare for one household, and the intent gives this behaviour to story 1.12 AC1 ("honors Retry-After, reports rate_limited … and blocks affected commands until retry is allowed"). The fix needs new shared rate-limit state.
  - `low` `reject` Commands from a client that never reads `/api/state` are checked against a cache of any age — Real for API-only clients, because a POST is not a read and polling pauses after 60 s. The console reads every 2.5 s, so everyday use never meets it. Counting a POST as a read would change story 1.6's reader rule ("resumes when the next state request arrives").
  - `low` `reject` A timeout, or a connection lost after the request was written, is reported as a definite failure, though Spotify may have acted — Real but rare. The next poll shows the true playback state either way, and the spec's outcome table prescribes `UPSTREAM_TIMEOUT` and `OFFLINE`. Reporting these as "unknown" needs a new outcome state.
  - `low` `reject` Connection failures before Spotify answers are not retried within the 5 s budget — Real. The spec maps them to `OFFLINE`, and blindly retrying `POST /next` after a lost connection could skip twice. It is rare, and a retry policy is new logic.
  - `low` `reject` A sent command's result disappears once another console queues a newer command of its class, so the sending console never sees its failure — Real, and it is AD-4's own rule: "a browser that sees a higher ID than its own in a class treats its own command as superseded". It needs two consoles pressing within about a second, and showing the result would change the v1 snapshot's `commands` shape.
  - `low` `patch` `CommandState::kSuperseded` is never stored, and its comment suggests the queue keeps superseded records — Real: `enqueue()` replaces the record and reports `superseded_id`, and nothing assigns `kSuperseded`. Folded into this pass's spec amendment: the comment must say the queue drops the replaced command and reports it through `Accepted::superseded_id`.
  - `low` `reject` Commands always go before polls, so a stream of commands can hold off the confirming poll — AD-4 and AC 7 prescribe commands before polls. Starving the polls needs a continuous stream of POSTs from a script or a hostile page, not people pressing keys. Throttling would be new logic.
  - `low` `reject` Confirmation could be quicker, since the read right after the `202` cannot confirm, and `Still waiting for Spotify…` can show while the POST itself is unanswered — The read right after acceptance is what UX-DR13 asks for, and NFR3 accepts seconds of latency. The Pico answers the POST in the same Mongoose pass, so a POST still unanswered at 3 s means the Pico itself is unreachable, which is story 1.12's state. Tuning the timing needs hardware measurements.
  - `low` `patch` Shortcuts call `preventDefault()` even when their key is disabled, so `Space` and the arrows never scroll the page then — Real: `onKeydown` prevents the default before `press()` checks `disabled`. Folded into the amendment: a shortcut for a disabled key leaves the event alone. That fits the Shortcuts row, which pairs `preventDefault()` with a press.
  - `medium` `bad_spec` After a mouse click on Previous or Next, `Space` presses that key again instead of Play/Pause — Real and demonstrated: in the Chromium check the clicked key stayed focused (`button "Next track" [active]`), and the spec gives `Space` to a focused button. Amendment: a new Design Notes paragraph says a pointer click (`event.detail > 0`) blurs the key and keyboard activation keeps focus, and tests were added to the browser task.
  - `maybe-false` `defer` Pressing Play/Pause twice before confirmation sends a second `pause`, which Spotify may reject with a `403`, so the console reports a failure while playback is paused. Spotify's other 403 refusals also show up as failures — The second command does go out, because `playPauseKind` reads the unchanged confirmed status. Whether today's Spotify rejects a pause on a paused player is unverified: the legacy docs list `ALREADY_PAUSED` as a 403 reason, and the current docs list no reasons. Refusals of disallowed actions are true failures, not false ones. The code can't settle the question, and avoiding the duplicate would change the intent contract's Press row. Medium (unverified). Recorded in `deferred` now, because it does not depend on the re-derived code; settle it on hardware by pressing `Space` twice within a second while playing.
  - `false` `reject` A replay with nothing in flight would stall every request — `held_` becomes `kCommand` only in `finish_command`, while a command is in flight. Every path that ends that command (`fail_command`, `finish_command`, `expire_commands`, `settle_renewal`) resets `held_` or drops the hold, so no reachable path leaves `held_ == kCommand` with `in_flight()` null.
  - `low` `patch` README: "Every reply has `Cache-Control: no-store`" reads as covering the `404` for other methods, which comes from the file server with `no-cache` — Folded into the amendment's README task.
  - `low` `patch` README: the send order ("a due token renewal first, then commands, then the playback poll") leaves out the replay of a request held for a renewal — Folded into the amendment's README task.
  - `low` `patch` README: "A press while another is pending replaces it: the newest press wins" suggests the older command is cancelled, though one already sent still runs — Folded into the amendment's README task.
  - `low` `reject` No end-to-end test takes a failed command through to `/api/state`'s `error` — Each link is tested: dispatcher outcomes in `UpstreamDispatcherCommandTest`, and printing in `StateJsonTest.AFailedCommandShowsEachCodeWithItsMessage`. The path through the server is the one the end-to-end `done` test already covers. No bad outcome is shown.
  - `low` `reject` `UNPROVISIONED` is never requested over HTTP — `CommandTest.StatusesThatAreNotReadyRejectWhateverTheDevice` covers the rule and `ErrorJsonTest` the envelope. The HTTP path is the one the `STARTING` and `AUTH_EXPIRED` tests cover.
  - `low` `reject` The `429` reply is tested only through `error_headers()` and `print_error_json`, never through `mg_http_reply` — The `rate_limited` status cannot occur before story 1.12, and `reply_error` simply combines three tested calls.
  - `low` `patch` `kNoBody` in `console_server_test.cpp` is unused — Real. Folded into the amendment's KEEP list: drop it.
  - `low` `reject` The hidden toast keeps its text in the accessibility tree, and the same text twice may not be announced again — Real but minor. It mirrors the mockup's toast, and announcements are story 1.14's AC ("status changes announce through the polite toast region"). The fix needs new hide-and-clear logic.
  - `medium` `bad_spec` Next and Previous can be confirmed falsely. The rule compared a snapshot's raw `progress_ms` with a baseline extrapolated to the press, so a `done` snapshot whose model predates the press, or a few hundred ms of drift, read as a jump back and showed `Next: <old title>` — Real: for a playing track the baseline is progress + age + the time since the response, which exceeds the next snapshot's raw `progress_ms` whenever no newer poll has landed. That happens if the follow-up poll is slow or fails. Amendment: Design Notes now compare `elapsedMs(snapshot, 0)` with the baseline minus `RESTART_MARGIN_MS` (2000), and the browser task tests a stale `done` snapshot, drift within the margin, a real restart, and time passing between snapshot and press.
  - `low` `reject` While an episode plays (`track:null`), Next and Previous are enabled but never confirm, so a successful skip ends in a failure note — Real. Episodes are outside AD-3 (`additional_types=track`), and the snapshot carries no identity for them. Fixing it means either disabling the keys or confirming without an observed change, and both are UX changes.
  - `low` `reject` Commands are accepted and sent while a poll's `Retry-After` wait is pending — Grouped with the `Retry-After` row above; same root cause and reasoning.
  - `low` `reject` A command's own `429` `Retry-After` is never read — Grouped with the `Retry-After` row above; same root cause and reasoning.
  - `low` `reject` The POSTs never check `Origin` — Grouped with the cross-site row above; same root cause and reasoning.
  - `low` `reject` A command sent just before its 5 s deadline can be answered up to 10 s later and change playback after the console's failure note — Real but rare: it needs a slow upstream on both sides of the deadline, and the spec's accepted limits record it. Closing it needs cancellation or tighter deadlines.
  - `maybe-false` `defer` A Play/Pause press repeated before confirmation sends a duplicate — Grouped with the double-press row above; same evidence and deferred entry.
  - `low` `patch` `preventDefault()` runs before the disabled check — Grouped with the disabled-shortcut row above; folded into the amendment.
  - `low` `reject` After Spotify rejects a command (a `404`, say), no poll follows at once, so a stale active device stays cached — The regular poll refreshes the cache within 2.5 s while a console reads, and an immediate poll after a `429` would hit the rate limit. The change adds a branch.
  - `medium` `patch` Nothing checks that `/api/play` queues `play` and `/api/pause` queues `pause`; swapping them passes every test — Pre-verified gap. Folded into the amendment's console server tests.
  - `medium` `patch` Nothing checks that a command already sent survives the 5 s deadline; deleting the `held_` guard or its reset passes every test — Pre-verified gap. Folded into the amendment: tests for a first send and for a replay still in flight across the deadline.
  - `medium` `patch` The console tests never let time pass between a snapshot and a press, so the baseline's elapsed time is untested — Pre-verified gap. Folded into the amendment's browser tests, together with the false-confirmation row.
  - `low` `patch` Nothing checks that a replayed poll stops counting as held; deleting `held_ = kNone` in `send_poll` passes every test — Pre-verified gap. Folded into the amendment: a poll replayed and answered, then a failed renewal, must not delay the poll that is due.
  - `low` `patch` `kNoBody` is declared but never used — Grouped with the Blind Hunter `kNoBody` row; same fix.
  - `maybe-false` `defer` Confirmation and the Spotify requests run only against stand-ins (a fake sender, a fake DOM, a stub API); nothing has run on a Pico against live Spotify — The real-browser part was checked in Chromium during verification: pending border, toasts, failure note and keyboard. The Pico, its TLS link and Spotify's real answers cannot run unattended. High (unverified). Recorded in `deferred` now, because it does not depend on the re-derived code; settle it with the spec's hardware check.
  - `false` `reject` AD-3 asks for both refreshes after a command, but only the playback poll goes — Device discovery (`/v1/me/player/devices`) does not exist before story 1.8, whose AC1 includes the refresh "immediately after a command reaches Spotify". There is nothing to refresh yet.
  - `low` `reject` The stand-in change check has blind spots: episodes, a restart in a track's first seconds, and a change made elsewhere at the same moment — Grouped with the episode row above. The v1 snapshot has no track ID, and adding one means bumping `v`.
  - `low` `patch` `superseded` is never stored or shown, and production code never uses `superseded_id` — Grouped with the `kSuperseded` comment row. AD-4 defines the snapshot as holding the latest command and lets browsers infer supersession, so only the comment is wrong.
  - `low` `reject` With two consoles, a sent command's failure is invisible to the console that sent it — Grouped with the multi-console row above; same reasoning.
  - `false` `reject` The API accepts commands the console disables, `next` while idle for example, and `429`/`OFFLINE` cannot occur over HTTP — AD-4 validates only the device, volume support, the rate limit and authorization, and leaves playback questions to Spotify. The `rate_limited` and `offline` statuses come from story 1.12. Neither is a defect.
  - `low` `reject` A held poll's replay goes before waiting commands, against AC 7's "commands priority over polls" — The replay finishes a poll that was already in flight, under story 1.5's one-renewal-one-replay rule, and it only happens after a 401; the delay is one request. Reordering would leave a replay waiting behind new commands.
  - `false` `reject` Volume and device commands exist only in unit tests and fail as `unsupported` — By design: nothing can queue them before stories 1.8 and 1.9, and the spec documents the dispatcher's fallback.
  - `maybe-false` `defer` The bodiless `PUT` and `POST` bytes, and Spotify's answers to them (including an empty-body `PUT /play` while idle), are unverified live — Grouped with the live-run row above. The transport writes `Content-Length: 0` (`upstream_transport.cpp:40-49`), which the research probe showed Spotify requires.
  - `false` `reject` Presentation is checked only on a fake DOM, the failure note is not a live region, and the note is per console — The page was rendered in Chromium during verification (keys, pending border, toasts, note). The note is announced through the toast region, as Design Notes says, and EXPERIENCE.md ties it to that console's "next successful command".
  - `false` `reject` The diff adds things the story does not name: the 5 s deadline, the USB line, a `seq` that counts commands, all 11 codes, the LED styles and `queued → failed` — Each serves an AC or a decision handed over to this story. Story 1.6 left the timing of held commands to this story, UX-DR19's toast has an LED, and AD-5's `seq` is the snapshot's change counter. The finding names no bad outcome.
  - `false` `reject` The diff contains no story document — The spec exists; it was kept out of the review diff on purpose, so that only the edge-case layer reads it.
  - `low` `patch` `sprint-status.yaml` still lists story 1.7 as `backlog` — Real: stories 1.2–1.6 each marked themselves done in their own commits. Applied at finalization, once the run's outcome is known.
  - `maybe-false` `defer` There is no firmware or hardware evidence — Grouped with the live-run row above. The `pico2_w` firmware was built and relinked during verification, with the flash-reserve and lwIP checks passing; only the hardware run remains.

### 2026-12-06 — Review pass
- verdicts: 50 findings — high 0, medium 2, low 38, false 7, maybe-false 3
- findings:
  - `low` `patch` README: the polling paragraph says the Pico polls, and each console reads, only about every 2.5 s, never sooner than 2.5 s after a failed poll, though a command Spotify accepts makes a poll due at once and the console reads at once after a `202` — Real: `Poller::poll_now` and `requestPoll()` do both. Fixed: the paragraph now says each console reads straight away when the Pico accepts one of its commands, and that once Spotify accepts a command the next poll is due at once, cutting short the 2.5 s or a backoff but never a `Retry-After`, after any renewal or command already waiting.
  - `low` `patch` README: "with nothing playing only Play/Pause works" overstates it, because a `204` leaves no active device, every key disabled and `POST /api/play` answered `404` — Real: `eligibility()` returns `NO_KEYS` without an active device. Fixed: only Play/Pause works when the output is active with nothing playing, and the keys are disabled at any other time, as with no active output.
  - `low` `reject` At 10 s the failure note blames Spotify ("Spotify didn't confirm it.") even when every read after the `202` failed — Real but rare: the Pico must stop answering reads for 10 s right after accepting a command. The intent contract's Unconfirmed row prescribes this copy for any press still pending at 10 s, so the fix edits this build's spec, and an unreachable Pico is story 1.12's state.
  - `low` `reject` A Spotify `5xx` on a command becomes `UPSTREAM_REJECTED` ("Spotify didn't accept it."), although AD-5 treats a 5xx as `spotify_unavailable` — Real and prescribed: the intent contract's Rejected-upstream row maps any other status to `UPSTREAM_REJECTED`, so the fix edits this build's spec. 5xx handling belongs to story 1.12 AC2.
  - `low` `reject` A held command whose renewal ends `kFailed` becomes `UPSTREAM_REJECTED` even when the renewal timed out or could not connect, unlike a command's own send — Real and prescribed: the contract's "Renewal fails while held" row maps `kFailed` to `UPSTREAM_REJECTED` with `reason=renewal_failed`. It needs a 401 and a failed renewal inside one command's 5 s, and changing it edits this build's spec.
  - `false` `reject` A command that expires while upstream is not ready says "Spotify couldn't be reached in time." although the Pico never contacted Spotify — The copy is accurate: the command expired because the Pico could not reach Spotify within the 5 s deadline, and the message claims nothing more.
  - `low` `reject` A restricted active device disables every key with no on-screen reason — Real. The intent gives the explanation to story 1.12 AC4 ("a restricted device … disables only affected controls and shows a plain-language explanation"), and the copy is new UI, more than a direct correction.
  - `low` `reject` The keys and `check_transport()` ignore Spotify's `actions.disallows`, so a refusal Spotify announced ends in a red note — Real: `parse_player_reply` never reads `actions`. The refusal is a true failure, not a false success, and it is uncommon. Exposing the flags needs a new AD-5 field, which the contract rules out ("Do not change the AD-5 field set or `v`").
  - `low` `reject` Replacing a pending press doesn't abort its POST, so an older POST that reaches the Pico last runs last and the newest press is dropped as superseded — Real but rare: it needs two presses within one LAN round trip whose connections arrive out of order. Aborting or serialising the POSTs adds new state and logic.
  - `low` `patch` The keyboard shortcuts are exposed only through `title`, not to assistive technology — Real. Fixed: `aria-keyshortcuts="ArrowLeft"`, `"Space"` and `"ArrowRight"` on the three keys in `web/index.html`, asserted in the page-structure test.
  - `low` `patch` The README leaves out the known limits that look like failures: episodes, a restart in a track's first seconds, a quick second Play/Pause, and a change made elsewhere at the same moment — Real: only the spec recorded them. Fixed: a new README paragraph after the Controls paragraph states all four.
  - `low` `reject` No test checks the browser against the JSON the Pico actually sends, so renaming `command_id` would leave both suites green — There is no mismatch today: the C++ printers and the browser fixtures agree. Shared golden files are new test infrastructure, more than a direct correction, and the harm needs a future rename.
  - `low` `patch` README: the `commands` entries are "the latest command of its kind", but they are per class, and `kind` is a field of the entry — Real. Fixed: "`commands` (the newest `transport`, `volume` and `device` command, each `null` before the first)".
  - `low` `patch` README: the states are given as `queued` → `sent` → `done` or `failed`, leaving out a command that fails without being sent — Real: `fail_unsent` covers revalidation, a refused connection, expiry and the `AUTH_EXPIRED` sweep. Fixed: "or from `queued` straight to `failed` when the Pico never sends it".
  - `low` `patch` README: "Pending means accepted" is wrong, since a key is pending from the press, before the Pico accepts anything — Real. Fixed: after `Sending…` and `Sent — waiting for Spotify…`, the README now says "Neither means done".
  - `low` `reject` The failed-command USB line has no command ID, so with two consoles a failure can't be matched to its press — Real but rarely met. The intent contract fixes the line as `picoloco: spotify <kind> command failed reason=<reason>`, so the fix edits this build's spec, and matching presses across consoles is diagnostics work.
  - `low` `reject` A command's own `429` `Retry-After` is discarded, so the next request goes at once (`upstream_dispatcher.cpp` `finish_command`) — carried: the pass-1 `Retry-After` rows. Story 1.12 AC1 owns blocking commands until a retry is allowed.
  - `low` `reject` A command accepted during a poll's `Retry-After` is sent anyway (`console_server.cpp`) — carried: the pass-1 `Retry-After` rows.
  - `low` `reject` Presses that leave a command waiting each time the previous one finishes starve the due poll (`upstream_scheduler.cpp`) — carried: the pass-1 starvation row. AD-4 and AC 7 put commands before polls.
  - `low` `reject` A sent command that times out or loses its connection after Spotify applied it is reported as failed (`upstream_dispatcher.cpp`) — carried: the pass-1 timeout row. The contract prescribes `UPSTREAM_TIMEOUT` and `OFFLINE`.
  - `low` `reject` A command sent near its 5 s deadline can be answered up to 10 s later, after the console gave up (`web/app.mjs`) — carried: the pass-1 late-answer row. It is rare and recorded in the accepted limits.
  - `low` `reject` A `202` delayed more than 5 s makes the console say "PicoLoco didn't answer." while the command it queued still runs (`web/transport.mjs` `sendCommand`) — Real but rare: the Pico queues and answers in the same Mongoose pass, so the reply must be delayed 5 s on the LAN after the request got through. The contract prescribes the 5 s abort and that copy, so keeping the press pending edits this build's spec.
  - `low` `reject` Two quick presses whose POSTs reach the Pico in reverse order run the older press and drop the newest as superseded (`web/app.mjs`) — Grouped with the Blind Hunter row on replaced POSTs; same root cause and reasoning.
  - `maybe-false` `defer` Play/Pause pressed again while its first command is unconfirmed sends the same kind twice, which Spotify may reject (`web/app.mjs`) — carried: the pass-1 double-press row, already in `deferred` as medium (unverified).
  - `low` `reject` A Next or Previous that restarts the same track in its first 2 s can never confirm (`web/transport.mjs` `showsChange`) — carried: the pass-1 blind-spots row. The README now lists it as a known limit.
  - `low` `reject` During an episode, Next and Previous are enabled but can never confirm (`web/transport.mjs` `eligibility`) — carried: the pass-1 episode row. The README now lists it as a known limit.
  - `low` `reject` A higher transport ID clears this console's pending press silently, though its sent command still changes playback (`web/transport.mjs` `outcomeOf`) — carried: the pass-1 multi-console row; it is AD-4's own supersession rule.
  - `low` `reject` When this console's command shows `done` but the polls after it fail or stay rate limited, the console still says at 10 s that it didn't go through (`web/app.mjs`) — Grouped with the Blind Hunter 10 s copy row; same root cause and reasoning.
  - `low` `reject` After a Pico reboot during a pending press, a command from the new boot can reuse the press's ID and settle it (`web/transport.mjs`) — Real but rare: it needs a reboot within the 10 s window and a command that reaches the same ID. Telling boots apart needs a per-boot ID in the AD-5 contract, which the contract rules out.
  - `low` `reject` A page from another origin can POST `/api/next`, with no Origin or Host check (`console_server.cpp`) — carried: the pass-1 cross-site row. Listed under residual risks.
  - `medium` `patch` The same-track Next/Previous test can't tell `now - receivedAt` from `now`: every test receives its snapshot at time 0, and replacing the argument with `now` or `0` passes every web test — Pre-verified gap. Fixed: the test "the press baseline adds the time since the snapshot arrived, not since the page loaded" receives its snapshot at 600 s and presses 1.5 s later, so a same-track `done` snapshot 2 s on stays pending, while a Previous 5 s after a snapshot confirms a restart. Both mutations now fail it.
  - `medium` `patch` No test watches an enabled key become disabled again, so `if (allowed[name]) key.disabled = false;` passes every web test — Pre-verified gap. Fixed: the test "each new snapshot sets the keys again…" goes from playing to idle on an active device (`[true,false,true]`), then to `auth_expired` (all disabled). The mutation now fails it.
  - `low` `patch` A poll replay that can't connect is never followed by a failed renewal, so its `held_` reset (`send_poll`, `kNoConnection`) is untested — Pre-verified gap. Fixed: `UpstreamDispatcherHeldPollTest.ReplayThatCannotConnectLeavesNothingForALaterFailedRenewalToDrop` lets the next renewal fail with a `503` and asserts that the due poll goes at once. Deleting the reset now fails it.
  - `low` `defer` Nothing checks that a bodiless command `PUT` or `POST` still carries `Content-Length: 0`, which Spotify requires — Pre-existing: `write_request` (`upstream_transport.cpp:40-49`, unchanged) always writes it, but no host test formats a request. Closing it needs a loopback TLS server or a seam. Recorded in `deferred`.
  - `low` `reject` The fake `fetch`'s check for an unexpected request can never fail a test, because the app's `catch` blocks swallow it — Real: such a request reads as a failed read or "PicoLoco didn't answer." No test is shown to pass wrongly because of it, since the command tests count requests through `commandRequests`. Failing on unexpected requests needs new fake bookkeeping, more than a direct correction.
  - `maybe-false` `defer` Spotify's real answers (its 2xx codes, 403s, an empty-body `PUT`, Play while idle) are assumed and tested only against fakes, and nothing in the diff repeats a real-browser run — carried: the pass-1 live-run row, already in `deferred` as high (unverified). The Chromium check was repeated after the loop-1 re-derivation.
  - `low` `patch` `superseded` never reaches the API: `kSuperseded` is never assigned, and production code never reads `superseded_id` — carried: the pass-1 `kSuperseded` comment row. The comment already says the queue drops the replaced command and reports it through `Accepted::superseded_id`.
  - `low` `reject` A console stops tracking its command once a newer press or a higher ID replaces it, though the Pico still finishes a command already sent — carried: the pass-1 multi-console row.
  - `false` `reject` The API accepts commands the console disables, such as `next` while idle — carried: the pass-1 row. AD-4 validates only the device, volume support, the rate limit and authorization.
  - `low` `reject` The replay of a poll held after a 401 goes before waiting commands, against "commands priority over polls" — carried: the pass-1 replay-order row.
  - `false` `reject` Volume and device have no HTTP endpoint and end as `unsupported` — carried: the pass-1 row. Stories 1.8 and 1.9 add them.
  - `false` `reject` The failure note lives in one page's memory: it is lost on reload, not shown on other consoles, and absent on a page that opens onto a `failed` snapshot — carried: the pass-1 per-console row. EXPERIENCE.md ties the note to that console's next successful command.
  - `low` `reject` Confirmation's blind spots (episodes, a restart near a track's start, a change elsewhere at the same moment) are untested against real Spotify — carried: the pass-1 blind-spots row. The README now lists them.
  - `maybe-false` `defer` A second Play/Pause press after the first was sent sends the same command again — carried: the pass-1 double-press row.
  - `low` `reject` A replay after a 401 is not revalidated at dispatch — Real: `send_command` revalidates only when `!replay`, as the spec prescribes ("Before the first send, the command is revalidated"). The device would have to change within one renewal round trip, and Spotify then refuses the replay itself with a `404` or `403`, so the console still shows a failure.
  - `low` `reject` The `429` and `Retry-After` reply is tested only through the header and JSON printers, never over HTTP — carried: the pass-1 row. `rate_limited` cannot occur before story 1.12.
  - `false` `reject` The diff adds a 5 s deadline, a USB line, a `seq` that counts commands and all 11 error codes, none named in the ACs — carried: the pass-1 additions row.
  - `false` `reject` The spec is left out of the diff — carried: the pass-1 row. It was excluded on purpose, so that only the edge-case layer reads it.
  - `low` `patch` `sprint-status.yaml` still lists story 1.7 as `backlog` — carried: the pass-1 row. Applied at finalization.
  - `false` `reject` Nothing is committed — The workflow commits the reviewed change at finalization, after this triage; nothing should be committed during review.

## Design Notes

**Flow.**
1. The browser sends `POST /api/next`.
2. `ConsoleServer` runs `check_transport` and `enqueue`, then answers `202`.
3. On the next loop pass, `dispatcher.poll()` gets `kCommand` and sends the request, and the command becomes `sent`.
4. Spotify answers `204`, so the command becomes `done` and `poller.poll_now()` runs.
5. The next pass sends the playback poll, and its reply updates the model.
6. The browser's next read sees `done` and the new track, so the command is confirmed.

**`CommandQueue` API** (tests use these names):
- `Command`: `{id, kind, state, error (optional ApiError), accepted_ms}`.
- `Accepted`: `{id, superseded_id}`, where `superseded_id` is 0 when nothing was replaced.
- Methods:
  - `enqueue(kind, now_ms) → Accepted`;
  - `latest(CommandClass) → const Command*`;
  - `next() → const Command*`, the oldest queued command, and `waiting()`;
  - `in_flight() → const Command*`;
  - `sent()`, which moves `next()` into flight;
  - `finished(std::optional<ApiError>)`, which ends the command in flight: `done` for none, else `failed`;
  - `fail_next(ApiError)`, which fails `next()` without sending it;
  - `static overdue(const Command&, now_ms)`, true once `now_ms >= accepted_ms + kSendDeadlineMs`;
  - `revision()`.
- Storage:
  - one `std::optional<Command>` per class for the latest command, which is the queued one whenever one is queued;
  - one `std::optional<Command>` for the command in flight. `finished` copies its result into `latest` only when the IDs still match.

**Golden flow** (`UpstreamDispatcher::poll`):

```cpp
save_if_due();                                    // unchanged
const std::uint64_t now = clock_.now_ms();
expire_commands(now);  // queued and overdue: fail_next(kUpstreamTimeout), print "expired";
                       // held command overdue: drop_held(), finished(kUpstreamTimeout), print "expired"
if (!upstream_ready) return;
switch (scheduler_.next(now, commands_.waiting(), poller_.poll_due(now))) {
  case Next::kRefresh: send_refresh(now); break;
  case Next::kReplay:  held_ == InFlight::kCommand ? send_command(now, true) : send_poll(now, true); break;
  case Next::kCommand: send_command(now, false); break;  // transport_request, then revalidate, send, zero header_
  case Next::kPoll:    send_poll(now, false); break;
  case Next::kWait:    break;
}
```

**Outcomes** and the USB line `picoloco: spotify <play|pause|next|prev|volume|device> command failed reason=<reason>`:

| Event | State / error | `reason` |
|---|---|---|
| `2xx` reply | `done`, then `poller_.poll_now(now)` | — (no line) |
| Reply `404` / `429` / anything else, except a first-attempt `401` | `NO_ACTIVE_DEVICE` / `RATE_LIMITED` / `UPSTREAM_REJECTED` | `http_<code>` |
| `kTimeout` / `kConnectionLost` / `kNoConnection` | `UPSTREAM_TIMEOUT` / `OFFLINE` / `OFFLINE` (`queued → failed` on a first attempt) | `timeout` / `connection` / `connection` |
| Overdue while queued or held | `UPSTREAM_TIMEOUT` | `expired` |
| Revalidation fails | `NO_ACTIVE_DEVICE` / `RESTRICTED_DEVICE` | `no_active_device` / `restricted_device` |
| Renewal ends while held: `kAuthExpired` / `kRateLimited` / `kFailed` | `AUTH_EXPIRED` / `RATE_LIMITED` / `UPSTREAM_REJECTED` | `auth_expired` / `renewal_failed` / `renewal_failed` |
| `invalid_grant` latches while commands are queued | `AUTH_EXPIRED`, for each | `auth_expired` |
| `volume` or `device` reaches dispatch | `UPSTREAM_REJECTED` | `unsupported` |

**Codes** (`api_error.hpp`). Every message is plain ASCII without `"` or `\`. Each starts with a proper noun, so it reads well after `<Action> didn't go through — `.

| Code | HTTP | Message |
|---|---|---|
| `BAD_REQUEST` | 400 | `PicoLoco didn't understand the request.` |
| `NO_ACTIVE_DEVICE` | 404 | `Spotify has no active device.` |
| `RESTRICTED_DEVICE` | 409 | `Spotify won't let PicoLoco control this device.` |
| `VOLUME_UNSUPPORTED` | 409 | `Spotify can't set this device's volume.` |
| `RATE_LIMITED` | 429 | `Spotify asked PicoLoco to slow down.` |
| `UNPROVISIONED` | 503 | `PicoLoco isn't set up for Spotify yet.` |
| `OFFLINE` | 503 | `PicoLoco can't reach the internet.` |
| `AUTH_EXPIRED` | 503 | `Spotify needs re-authorizing.` |
| `STARTING` | 503 | `PicoLoco is still connecting to Spotify.` |
| `UPSTREAM_TIMEOUT` | 503 (never an HTTP reply) | `Spotify couldn't be reached in time.` |
| `UPSTREAM_REJECTED` | 503 (never an HTTP reply) | `Spotify didn't accept it.` |

**Why a 5 s send deadline** (story 1.6 left the held-401 replay of commands to this story). A queued or held command can wait a long time, through a renewal Backoff or `Retry-After`, or with no Wi-Fi. Sent late, it would change playback after the console had already said it didn't go through. Five seconds leave room for Spotify, the confirming poll and a 2.5 s browser read before the console's 10 s deadline. A replay of a `GET` poll may still come late, as story 1.6 settled, because it only refreshes the cache.

**`superseded` never shows in the snapshot.** AD-4 says each class holds "the latest command of that class ... until a newer one replaces it", and "a browser that sees a higher ID than its own in a class treats its own command as superseded". The queue reports the superseded ID from `enqueue`, and the browser's Superseded row is the visible effect. The `CommandState` comment says this too: the queue never stores `kSuperseded`; it drops the replaced command and reports it through `Accepted::superseded_id`.

**Browser confirmation.** The pending record holds:
- `kind` and `id`;
- a token that ignores late replies;
- the press time;
- a baseline taken at the press: `trackKey(track)` and `elapsedMs(snapshot, now - receivedAt)`.

Here `trackKey(null)` is `""`; otherwise it is `title`, `artist`, `duration_ms` and `cover_url`, joined with `"\u0000"`. A snapshot confirms the command only when `commands.transport.id` equals the pending ID, its `state` is `done`, and:
- for `play`: `status` is `playing`;
- for `pause`: `status` is `paused` or `idle`;
- for `next` and `prev`: `status` is `playing`, `paused` or `idle`, and either `trackKey` differs, or the snapshot's estimated position, `elapsedMs(snapshot, 0)`, is more than `RESTART_MARGIN_MS` (2000) before the baseline. Spotify may restart the track on Previous.

Both sides of that comparison estimate the position. So a `done` snapshot whose model predates the press, because the follow-up poll has not been answered yet or failed, never reads as a jump back. The margin absorbs drift between Spotify's progress and the console's extrapolation.

Each new snapshot is checked in this order: confirmed, then `failed`, then a higher ID (superseded), else keep waiting.

**`requestPoll()`.** When no read is in flight, it cancels the scheduled read and schedules one with `env.setTimeout(poll, 0)`. When a read is in flight, the read after it uses 0 ms instead of 2.5 s. Reads still never overlap.

**Pointer focus and shortcuts.** Chromium, and Firefox on Windows and Linux, focus a button when it is clicked, and the Shortcuts row gives `Space` to a focused button. So a key's click handler blurs the key when the click came from a pointer (`event.detail > 0`); keyboard activation (`detail` 0) keeps focus. `Space` then keeps pressing Play/Pause after a mouse click on Previous or Next. A shortcut whose key is disabled is left alone, with no `preventDefault()`, so the browser keeps the key: `Space` and the arrows scroll as usual.

**Announcements.** UX-DR14 asks for the failure note to be announced when it appears. The red toast carries the same text at the same moment through the polite toast region, so the note itself is not a live region, and the failure is announced once rather than twice.

**Accepted limits:**
- A confirmation can be wrong when the expected change comes from elsewhere at the same time, such as a track ending just after Next. A restart within about 2 s of the track's start (`RESTART_MARGIN_MS`) never confirms, and an episode (`track:null`) never confirms Next or Previous.
- A command answered after its console's 10 s deadline can still change playback. The 5 s send deadline makes that rare.
- `done` with no change shown fails after 10 s in the browser only; the Pico keeps `done`.
- There is no hardware or live-Spotify run.

## Verification

**Commands:**
- `C=~/.pico-sdk/cmake/v4.3.4/bin; $C/cmake --preset host && $C/cmake --build --preset host && $C/ctest --preset host` -- expected: the build succeeds and every test passes, including `layering`, `console_http_test`, `spotify_upstream_test` and `web_console`.
- `C=~/.pico-sdk/cmake/v4.3.4/bin; $C/cmake --preset pico2_w && $C/cmake --build --preset pico2_w` -- expected: the firmware links, and the flash-reserve and lwIP checks pass.
- `grep -rn "\.expose()" src` -- expected: matches only in `wifi_link.cpp`, `flash_config_store.cpp`, `token_endpoint.cpp` and `bearer_header.cpp`.
- `grep -rnE "client_secret|mg_log_set_fn|mg_json_get_str|mg_json_unescape|device_id=" src` -- expected: no matches.
- `grep -rnE "(src|href)=\"https?:|@import|url\(\s*['\"]?https?:" web` -- expected: no matches.

**Manual checks (if no CLI):**
- Serve `web/` with a throwaway stub that answers `/api/state` and the four `POST`s, and open it in Chromium. Expect the following:
  - Keys are disabled before the first snapshot and in `idle` without a device.
  - Next goes peach with `Sending…`, then `Sent — waiting for Spotify…`, and confirms as `Next: <title>` once the stub reports `done` and a new track.
  - An unconfirmed press shows `Still waiting for Spotify…` at 3 s and the failure note at 10 s; the note stays after the toast.
  - A stub `409` shows the failure at once.
  - `Space`, `←` and `→` work, except while typing or with a modifier held.
- Hardware check (deferred): on a provisioned Pico 2 W, pause, play and skip from `http://picoloco.local/`. Spotify should follow within about 3 s, and the console should confirm each change.

## Auto Run Result

Status: done

Finalization first stopped `blocked` (`finalization left repository dirty`). Every commit in this repository is SSH-signed through 1Password (`op-ssh-sign`), and the unattended `git commit` attempts failed with `1Password: failed to fill whole buffer`, because nobody was there to approve signing. No unsigned commit was made. The change was committed once the signing prompt could be approved.

### Summary

The console's Previous, Play/Pause and Next keys, and `Space`, `←` and `→`, now control Spotify playback through the Pico, and a press is reported as done only after a later poll shows the change.

- **Pico, core.**
  - `core::CommandQueue` holds one pending command per class. The newest press wins, and IDs count up within a boot.
  - Transport validation checks the status and the active device.
  - `UpstreamScheduler` sends a due renewal first, then a replay held after a 401, then commands oldest first, then the poll.
  - `Poller::poll_now` makes a poll due as soon as Spotify accepts a command.
- **Pico, Spotify adapter.** Commands go out as bodiless `PUT /play`, `PUT /pause`, `POST /next` and `POST /previous`. A command that gets a 401 gets one renewal and one replay. A 5 s send deadline fails a stale command as `UPSTREAM_TIMEOUT` instead of changing playback late. Every failure prints a USB line.
- **Pico, HTTP API.** `POST /api/play|pause|next|prev` answers `202` with `command_id`, or the AD-5 error envelope. `/api/state` carries `commands.transport`, which goes `queued` → `sent` → `done` or `failed`.
- **Console.**
  - The new Controls card marks a pressed key pending.
  - The toast says `Sending…`, then `Sent — waiting for Spotify…`.
  - It confirms with `Playing`, `Paused`, `Next: <title>` or `Previous: <title>`, which needs this console's command ID `done` plus the expected change.
  - Without confirmation it says `Still waiting for Spotify…` at 3 s and shows a lasting failure note at 10 s; a refusal shows the note at once.

### Files changed

- `CMakeLists.txt`: builds the new core sources into the firmware.
- `README.md`:
  - documents the controls, the shortcuts and confirmation;
  - adds the known limits and the post-command poll;
  - documents the command endpoints, `commands.transport` and its states, the send order and the deadline;
  - adds the new USB line.
- `docs/implementation-artifacts/spec-1-7-control-playback-with-confirmed-outcomes.md`: this spec.
- `docs/implementation-artifacts/sprint-status.yaml`: marks story 1.7 `done`.
- `src/adapters/http/api_error.hpp` (new): the HTTP status, message and headers for each AD-5 error code; only `429` carries `Retry-After`.
- `src/adapters/http/console_server.cpp` and `.hpp`: the four command `POST`s, each answering `202 {"v":1,"command_id":n}` or the error envelope with `Cache-Control: no-store`.
- `src/adapters/http/state_json.cpp` and `.hpp`: print the `commands` object and the error envelope, and add the queue's revision to `seq`.
- `src/adapters/spotify/player_endpoint.cpp` and `.hpp`: `transport_request` (the method and target for each kind) and `command_reply_error` (a Spotify status to an AD-5 code).
- `src/adapters/spotify/upstream_dispatcher.cpp` and `.hpp`: command dispatch, revalidation, the 401 hold and replay, the deadlines, `held_` tracking and the `command failed` USB line.
- `src/app/main.cpp`: owns the `CommandQueue` and passes it to the dispatcher and the console server.
- `src/core/command.cpp` and `.hpp` (new): command kinds, classes, states, AD-5 error codes and transport validation.
- `src/core/command_queue.cpp` and `.hpp` (new): the per-class queue, with IDs, supersession, the in-flight record, `revision()` and the 5 s `overdue` rule.
- `src/core/poller.cpp` and `.hpp`: `poll_now()`, and a `model()` accessor for revalidation.
- `src/core/upstream_scheduler.cpp` and `.hpp`: the `kCommand` step in the send order, and `drop_held()`.
- `tests/CMakeLists.txt`: the new core tests.
- `tests/adapters/console_server_test.cpp`: the command endpoints over loopback, including errors, headers and an end-to-end `done`.
- `tests/adapters/player_endpoint_test.cpp`: requests and reply mapping.
- `tests/adapters/state_json_test.cpp`: `commands` printing, `seq`, the error envelope and its headers.
- `tests/adapters/upstream_dispatcher_test.cpp`: command dispatch, outcomes, the 401 replay, the deadlines and the held-poll cases.
- `tests/core/command_queue_test.cpp` and `tests/core/command_test.cpp` (new): the queue and validation rules.
- `tests/core/poller_test.cpp` and `tests/core/upstream_scheduler_test.cpp`: `poll_now` and the send order.
- `tests/web/console_test.mjs`:
  - eligibility, presses and shortcuts;
  - pending marks, toasts and confirmation;
  - timers, refusals, supersession and page structure.
- `web/app.mjs`: the controls, pending state, toasts, the failure note, keyboard shortcuts, the read right after a `202`, and blurring a key after a pointer click.
- `web/console.css`: the Controls card, the pending peach border, the toast LED colours and the failure note.
- `web/index.html`: the Playback Controls bay with the three keys (`aria-keyshortcuts` included), the failure note and the toast.
- `web/snapshot.mjs`: exports `activeDevice`.
- `web/transport.mjs` (new): eligibility, what each key sends, the press baseline, the confirmation rule, the copy for each outcome, shortcut mapping and `sendCommand`.

### Review findings

**Pass 1** (49 findings: high 0, medium 5, low 32, false 7, maybe-false 5). Two `bad_spec` findings led to loopback 1, and the code was re-derived from the amended spec:
- Next and Previous could be confirmed falsely, because raw `progress_ms` was compared with an extrapolated baseline.
- After a mouse click, `Space` re-pressed the clicked key.

The pass's patches were folded into that amendment:
- The `kSuperseded` comment.
- Shortcuts for disabled keys left alone.
- Three README corrections.
- Removing the unused `kNoBody`.
- Tests for `/api/play` versus `/api/pause`.
- Tests for a sent command surviving the deadline.
- Tests for time passing between a snapshot and a press.
- A test that a replayed poll stops counting as held.

**Pass 2** (50 findings: high 0, medium 2, low 38, false 7, maybe-false 3). No `bad_spec` and no `intent_gap`.

Patches applied:
- `README.md`:
  - the polling paragraph now covers the post-command poll and the console's read after a `202`;
  - Play/Pause works with nothing playing only on an active output;
  - `commands` holds the newest command of each class;
  - `queued` can go straight to `failed`;
  - "Neither means done" replaces "Pending means accepted";
  - a new known-limits paragraph.
- `web/index.html`: `aria-keyshortcuts` on the three keys, asserted in the page-structure test.
- `tests/web/console_test.mjs`:
  - a test of the press baseline with the snapshot received at 600 s (medium);
  - a test that the keys are disabled again on idle and on `auth_expired` (medium).
- `tests/adapters/upstream_dispatcher_test.cpp`: a test that a poll replay that cannot connect leaves nothing for a later failed renewal to drop.
- Each new test was mutation-checked: it fails without the behaviour it guards, and only it fails.

Carried patches: the `kSuperseded` comment was already applied, and `sprint-status.yaml` was applied at finalization.

Deferred (in frontmatter `deferred`):
- A repeated Play/Pause may be refused by Spotify. Medium (unverified).
- No run on a provisioned Pico 2 W against live Spotify. High (unverified).
- No host test checks `Content-Length: 0` on bodiless `PUT`s and `POST`s. Low; pre-existing.

Rejected findings, with the reasons recorded in the triage log (P1 is pass 1, P2 is pass 2; a carried row repeats an earlier finding):
- Cross-site POSTs, with no Origin or Host check (P1 ×2, P2 ×1): it needs a page written to target `picoloco.local`, the harm is playback control, and the guard spans the API that story 1.6 shares. Listed as a residual risk.
- Commands ignore `Retry-After`, both a poll's and their own `429` (P1 ×3, P2 ×2): story 1.12 AC1.
- API-only clients are checked against an old cache (P1): counting a POST as a read changes story 1.6's reader rule.
- A timeout or lost connection after sending is reported as a definite failure (P1, P2): the contract prescribes `UPSTREAM_TIMEOUT` and `OFFLINE`, and "unknown" would need a new state.
- Connection failures are not retried within 5 s (P1): retrying a `POST /next` could skip twice.
- A sent command's result disappears once a newer command or a higher ID replaces it (P1 ×2, P2 ×2): this is AD-4's supersession rule, and changing it changes the v1 snapshot.
- Commands before polls can starve the confirming poll (P1, P2): AD-4 and AC 7 prescribe the order, and starving it needs a scripted stream of POSTs.
- Confirmation could be quicker (P1): UX-DR13 and NFR3, and tuning needs hardware.
- A replay with nothing in flight stalls requests (P1): false, because every path that ends a command resets `held_`.
- No end-to-end test of a failed command (P1): each link is tested.
- `UNPROVISIONED` is never requested over HTTP (P1): the rule and the envelope are both tested.
- The `429` reply is tested only through its printers (P1, P2): `rate_limited` cannot occur before story 1.12.
- The hidden toast keeps its text for screen readers (P1): story 1.14.
- Next and Previous never confirm on an episode (P1, P2): outside AD-3, and fixing it is a UX change. Now in the README's known limits.
- Confirmation blind spots: a restart within about 2 s, and a change made elsewhere at the same moment (P1, P2 ×2): there is no track ID without a `v` bump. Now in the README's known limits.
- A late answer after the deadline can change playback after the console gave up (P1, P2): rare, and recorded in the accepted limits.
- No immediate poll after a rejected command (P1): the regular poll refreshes within 2.5 s.
- AD-3's device refresh after a command (P1): false, since device discovery is story 1.8.
- The API accepts commands the console disables (P1, P2): false, since AD-4 validates only the device, volume support, the rate limit and authorization.
- A held poll's replay goes before waiting commands (P1, P2): story 1.5's one-renewal-one-replay rule.
- Volume and device exist only in unit tests (P1, P2): false, since stories 1.8 and 1.9 add them.
- Presentation is checked only on a fake DOM, and the note is per console (P1, P2): false. The page was checked in Chromium, and EXPERIENCE.md ties the note to that console.
- The diff adds things the ACs don't name (P1, P2): false, since each serves an AC or a decision handed to this story.
- The spec is missing from the diff (P1, P2): false, because it was excluded on purpose.
- The 10 s note blames Spotify even when reads failed (P2 ×2): the contract's Unconfirmed row prescribes the copy.
- A `5xx` is mapped to `UPSTREAM_REJECTED` (P2): prescribed by the contract; 5xx handling is story 1.12 AC2.
- A held command whose renewal ends `kFailed` becomes `UPSTREAM_REJECTED` (P2): prescribed by the contract.
- The copy for a command that expired while upstream was down (P2): false, since the copy is accurate.
- A restricted device disables the keys with no reason shown (P2): story 1.12 AC4.
- Spotify's `actions.disallows` is ignored (P2): it needs a new AD-5 field, which the contract rules out.
- A replaced press's POST is not aborted, so out-of-order POSTs can run the older press (P2 ×2): rare, and the fix is new logic.
- No contract test between the browser and the Pico (P2): there is no mismatch today, and the fix is new test infrastructure.
- No command ID in the USB line (P2): the contract fixes the line's format.
- A `202` delayed more than 5 s reads as "PicoLoco didn't answer." (P2): the contract prescribes the abort and its copy.
- A command ID reused after a reboot (P2): telling boots apart needs a per-boot ID in AD-5.
- The fake `fetch`'s check for unexpected requests can't fail a test (P2): no test is shown to pass wrongly, and the fix needs new fake bookkeeping.
- A replay is not revalidated (P2): the spec revalidates before the first send, and Spotify refuses a stale target itself.
- Nothing is committed (P2): false, because finalization commits.

### Follow-up review recommendation

`followup_review_recommended: true`. This run started fresh (`followup_pass` is empty), so the first-pass rule applies. Pass 2 patched 0 `high`, 2 `medium` (the two browser-test gaps) and 10 `low` entries.

The specific unverified risk is that both medium gaps were hidden by the browser fakes' defaults:
- `started()` delivers the first snapshot at time 0 unless a test passes `at`, and only the progress test and the new baseline test do. Elsewhere, the time since that snapshot arrived equals the time since the page loaded.
- `fakeDocument()` disables the keys before the console runs.

So a mutated baseline, or keys that are never disabled again, passed every test. The rest of `tests/web/console_test.mjs` has not been audited for behaviour that passes only under those defaults. That includes:
- progress between snapshots;
- the 3 s and 10 s pending timers;
- the Play/Pause face and the failure note across snapshot transitions.

A follow-up review should check those paths with non-zero arrival times and from non-initial states.

### Verification performed

- `C=~/.pico-sdk/cmake/v4.3.4/bin; $C/cmake --preset host && $C/cmake --build --preset host && $C/ctest --preset host`: 376 of 376 tests passed, including `layering`, `console_http_test`, `spotify_upstream_test` and `web_console`.
- `node --test --test-reporter=tap tests/web/console_test.mjs`: 62 of 62 passed.
- `C=~/.pico-sdk/cmake/v4.3.4/bin; $C/cmake --preset pico2_w && $C/cmake --build --preset pico2_w`, after deleting `picoloco.elf` and `.uf2` to force a relink: the firmware linked. `check_flash_reserve` reported that the image ends at `0x10074f1c`, clear of the config sectors at `0x103FD000`, and the lwIP and mbedTLS link-map check passed.
- `grep -rn "\.expose()" src`: matches only in `wifi_link.cpp`, `flash_config_store.cpp`, `token_endpoint.cpp` and `bearer_header.cpp`.
- The credential grep (`client_secret|mg_log_set_fn|mg_json_get_str|mg_json_unescape|device_id=`) and the remote-URL grep in `web`: no matches.
- Pass-2 mutation checks, where each mutation failed only its new test:
  - deleting `held_ = InFlight::kNone` in `send_poll`'s `kNoConnection` branch;
  - computing the baseline from `now`, and from `0`;
  - never setting a key's `disabled` back to true.
- Chromium against a throwaway stub API, after the first derivation and again after loopback 1:
  - keys disabled before the first snapshot;
  - Next: pending peach border, `Sending…`, then `Sent — waiting for Spotify…`, then `Next: <title>`;
  - `Still waiting for Spotify…` at 3 s, and the failure note at 10 s, staying after the toast;
  - a `409` shown at once;
  - after a mouse click on Next, focus returns to the page, so `Space` sends Pause.
- Not performed: the hardware check on a provisioned Pico 2 W against live Spotify (deferred).

### Residual risks

- Commands have not run on a Pico 2 W against live Spotify. That includes Spotify's real answers to bodiless `PUT`s and `POST`s and to Play while idle. High (unverified), deferred.
- A second Play/Pause press before confirmation sends the same command again, and Spotify may refuse it with a `403`. Medium (unverified), deferred.
- Any web page open in a browser on the LAN can POST commands, since there is no Origin or Host check.
- Commands don't honour a `Retry-After` until story 1.12.
- Confirmation has blind spots, now listed in the README:
  - episodes never confirm Next or Previous;
  - a restart within about 2 s never confirms;
  - a change made elsewhere at the same moment can confirm a command falsely.
- The 10 s failure copy blames Spotify even when the Pico stopped answering reads.
- No host test checks `Content-Length: 0` on bodiless requests. Low, deferred.
