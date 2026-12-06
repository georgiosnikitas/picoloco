---
title: 'Story 1.12: Recover from Spotify and network failures'
type: 'feature'
created: '2026-12-06'
status: 'done'
baseline_revision: '8866dd8800ef44ce51e032235ffa2d2b5d130409'
review_loop_iteration: 0
followup_review_recommended: false
context:
  - '{project-root}/docs/implementation-artifacts/epic-1-context.md'
  - '{project-root}/docs/planning-artifacts/ux-designs/ux-picoloco-2026-11-29/EXPERIENCE.md'
warnings: [multiple-goals, oversized]
deferred:
  - summary: >-
      Nothing has run story 1.12 on a Pico 2 W against live Spotify, so real 429s, DNS, connect and TLS failures, stalled connects, Wi-Fi drops and the 10 s deadline are verified only through fakes.
    evidence: |-
      Host tests drive the dispatcher with a fake sender: failures are injected as kTimeout, kConnectionLost or kNoConnection, and replies are canned 429s and 5xx. The console runs over loopback HTTP, and the browser in a fake DOM plus a headless-Chrome run against a stub. The network-labelled live TLS tests are excluded by the host preset.
      The device alone can show:
      - what Mongoose reports for a real DNS failure, a refused or silently dropped connect, and a TLS rejection, which decides between kConnectionLost (offline) and a 10 s kTimeout (spotify_unavailable);
      - which Retry-After values Spotify actually sends.
      To settle it, flash the pico2_w_debug UF2 on a provisioned Pico 2 W and open both the console and http://picoloco.local/api/diag:
      1. Unplug the router's WAN. Within a poll the stage shows "Spotify isn't responding" / "Retrying…", /api/state says offline or spotify_unavailable, and backoff.playback.failures climbs. Plug it back in: "Back online" follows within the 60 s backoff cap, or at once after ↻ Sync.
      2. Power-cycle the Pico with the console open. It shows "Can't reach picoloco", the reads back off, and "Back online" follows once the Pico answers.
      3. If a 429 can be provoked, for example with rapid Syncs from several consoles, /api/state shows rate_limited with a countdown, commands get 429 with a matching Retry-After, and the console shows the slow-down toast.
    location: >-
      src/adapters/spotify/upstream_dispatcher.cpp; src/core/poller.cpp; web/app.mjs
    severity: medium (unverified)
---

<intent-contract>

## Intent

**Problem:** The Pico never reports `offline`, `spotify_unavailable`, `rate_limited` or `no_active_device`. Failed polls leave the last state showing with only `age_ms` growing, `retry_after_s` is always 0, and only a poll's own `429` with a `Retry-After` holds anything (just the polls). `/api/diag` has no backoff state. The console keeps the last render when the Pico can't be reached, retries every 2.5 s, never says `Back online`, and has no main-surface words for Spotify failing, no active speaker or a restricted one. So FR13 is unmet: failures stay invisible and can pass for live state.

**Approach:**
- **Pico, status.** `core::Poller`, the model's only writer, derives the status from a precedence: the blocked statuses, a pending rate-limit wait, the outage of the last failed Spotify request, then the playback status. The dispatcher reports every failed request's outage, and a `200` without an active device reads `no_active_device`.
- **Pico, rate limit.** Every `429`, to any request and with or without `Retry-After`, starts one shared wait. While it lasts nothing goes to Spotify, the snapshot counts it down, and commands are refused.
- **Pico, diag.** `GET /api/diag` gains a `backoff` object: failures and retry countdown for each retry schedule.
- **Browser.** A failed read makes the console unreachable: blocking copy, controls disabled, progress frozen and reads backing off. The first good read says `Back online`. The Pico's blocking statuses, a missing or restricted active speaker and a rate limit get their EXPERIENCE.md copy.

## Boundaries & Constraints

**Always:**
- **Layering and secrets** (as in stories 1.7 to 1.11): `src/core` includes only standard headers and `core/`. No heap, `std::string`, exceptions or RTTI in `src/`, and no new `expose()` call sites. No `innerHTML` in new browser code, and nothing new loaded from outside the Pico.
- **Snapshot status**, the first that applies:
  1. `unprovisioned` or `auth_expired`: the boot status or the story 1.5 latch, unchanged.
  2. `rate_limited` while the shared wait is pending.
  3. The outage of the last failed Spotify request since the last usable playback reply: `offline` or `spotify_unavailable`.
  4. `starting` before the first usable playback reply. Before the first time sync it stays `starting` even while SNTP fails (AD-7).
  5. The playback status of the last usable playback reply:
     - a `204`, or a `200` with an empty body: `idle`;
     - a `200` whose device is missing or has `is_active` false: `no_active_device`, with `track` null, `progress_ms` 0 and `volume` `{false, null}`, the device still listed as inactive;
     - otherwise `playing`, `paused` or `idle`, as today.

  Track, devices, progress and `age_ms` change only with usable replies, as today. `seq` goes up whenever the status changes, including when a wait ends.
- **Outages**, which the dispatcher reports for every Spotify request that fails (renewal, either poll or command):
  - `offline`: no answer because DNS, connect, TLS or the connection failed (`Failure::kConnectionLost`), or the request could not be sent (`SendResult::kNoConnection`).
  - `spotify_unavailable`: no complete answer within the 10 s deadline (`Failure::kTimeout`); a `5xx` to any request; or any other answer a renewal or a poll cannot use (`Renewal::kFailed`, reply kind `kFailed`).
  - A command's other answers (`3xx`, `403`, `404`, other `4xx`) and a `401` that leads to a replay set nothing.
  - Only a usable playback reply (`kPlayback`, `kNoPlayback`) clears the outage. A `429` leaves it alone.
- **Rate limit.** Every `429` from Spotify, whatever its `Retry-After`, to a renewal, either poll or a command:
  - The three parsers classify any `429` as rate limited. `retry_after_s` becomes `std::optional<std::uint32_t>`: the `Retry-After` when it is 1 to 9 digits, else none.
  - It starts the shared wait: `retry_until = max(retry_until, now + wait)`. The wait is the `Retry-After` clamped to 1 s to 86400 s when given, else the next delay of a rate-limit `core::Backoff`. Every `429` advances that Backoff, and a usable playback reply resets it.
  - While the wait is pending:
    - the dispatcher sends nothing: no renewal, replay, command or poll;
    - `/api/state` has `rate_limited` and `retry_after_s` = the whole seconds left, rounded up (always 0 in any other status);
    - a command POST that reaches the status check is refused `429 RATE_LIMITED`, with `Retry-After` and `retry_after_s` of that same number;
    - a queued or held command whose 5 s deadline passes fails `RATE_LIMITED`, logged `reason=rate_limited`; otherwise it is `UPSTREAM_TIMEOUT` with `reason=expired`, as today.
  - The command whose answer was the `429` fails `RATE_LIMITED`, as today. A held command whose renewal got a `429` now fails `RATE_LIMITED` too, since a renewal `429` is always `Renewal::kRateLimited`. A renewal `429` without a `Retry-After` also waits a `TokenManager` Backoff delay, as before.
  - When the wait has ended, the next main-loop pass (`Poller::tick`) restores the status from rules 3 to 5; the polls go when due, as today.
  - The `... rate limited retry_after_s=<wait>` log lines now cover every `429` to a renewal or poll; `<wait>` is that `429`'s own wait, in whole seconds rounded up.
- **Transient backoff** stays per schedule (AD-11: 1 s to 60 s with jitter, reset by a success): the playback poll (never under 2.5 s), the device poll (never under 10 s), the renewal, Wi-Fi and SNTP. Commands are never retried.
- **`GET /api/diag`** gains `backoff` after `spotify` and before `memory`, as in Design Notes. It holds `rate_limit`, `time_sync`, `token`, `playback` and `devices`, each `{"failures":n,"retry_in_ms":m}`:
  - `n` is the schedule's consecutive failures since its last success; for `rate_limit`, the `429`s since the last usable playback reply.
  - `m` is the milliseconds until its next attempt may start while `n > 0`, else 0, and never negative.
- **Browser, unreachable.** A read that gives no v1 snapshot (any of story 1.11's three failure details) makes the console unreachable until a read gives one.
  - The stage reads `Can't reach picoloco` over `Check the Wi-Fi. Retrying…`, the artist line red (class `is-error`); the vinyl is tucked, the visualizer frozen and the label `Paused`.
  - The controls see the last snapshot with status `"unreachable"`, a client-only marker no rule accepts. Keys, mute, fader and every card are disabled. Progress stays where it showed when the first failed read settled. Track, cover, device pill and card list stay as last shown. Before any snapshot it looks like first load, apart from the stage lines.
  - After the n-th failed read in a row, the next read waits `min(2.5 s × 2^(n−1), 30 s)`: 2.5, 5, 10, 20, 30, 30 s. A requested read (a Sync, or the tab shown again) goes at once, as today, and a good read goes back to 2.5 s.
  - The drawer's pill, banner and last error behave as in story 1.11. The banner's read-failure line now reads `GET /api/state failed: <detail>. The console keeps trying, waiting longer after each failure, up to 30 s.`
- **Browser, snapshot statuses.** The title / artist lines; "red" means the artist line gets `is-error`:
  - `offline` and `spotify_unavailable`: `Spotify isn't responding` / `Retrying…`, red.
  - `unprovisioned` and `auth_expired`: `Spotify needs re-authorizing` / `George has to update the Pico.`, red. The Devices card shows no line and no badge, not `No devices found…`. Reads go on every 2.5 s with nothing retried, so there is no page retry loop.
  - `no_active_device`: `Spotify Idle` / `No speaker is active — pick one below.`
  - `idle`, `playing`, `paused` or `rate_limited` with a restricted active device: the artist line is `<name> can't be controlled from here.`, and the title is unchanged.
  - Anything else as today. Which controls are enabled in each status is unchanged: stories 1.7 to 1.9 already disable them.
- **Browser, toasts.** After a v1 snapshot's settle toasts, the first that applies:
  1. `Back online` in green, when the last read failed or the snapshot it replaces in this mode had an error status (`ERROR_STATUSES`), and its own status is not one.
  2. `Spotify asked us to slow down — retrying in <n>s.` in peach, when it is `rate_limited` and the snapshot it replaces in this mode was not. `n` is its `retry_after_s`.
  3. The mode's started toast, as today, for the mode's first snapshot.

  A Sync's own toast gives way to rule 1 or 2 on the same read. A mode switch also resets the failed-read count.

**Never:**
- Never let a `429`, a failed or timed-out request, or an unreachable Pico read as success or fresh state, and never extrapolate progress while unreachable.
- Never send to Spotify during a rate-limit wait, retry a command, or change the per-boot `auth_expired` latch.
- Never add a field or error code to `/api/state` or the command replies, change the AD-5 HTTP mapping, or let the `unreachable` marker reach the Pico. `/api/diag`'s `backoff` completes the v1 report AD-12 defined, which story 1.11 shipped without it, so `v` stays 1.
- Never put a credential, token, body or query string into the log, `/api/diag` or the drawer.
- Out of scope:
  - the header, its status LED, Latte and focus rings (story 1.13);
  - announcing blocking-state changes once (story 1.14); this story adds only the `Back online` toast;
  - the watchdog and resource budgets (story 1.15);
  - Wi-Fi's backoff in `/api/diag`, which nobody can read while Wi-Fi is down.

## I/O & Edge-Case Matrix

The Pico (times in ms, jitter 0):

| Scenario | Input / State | Expected Output / Behavior | Error Handling |
|----------|--------------|---------------------------|----------------|
| Poll 429 | Playing; the poll at 3500 gets `429` with `Retry-After: 8` | At 4000, `/api/state` is `rate_limited` with `retry_after_s` 8, and 7 at 4600. `POST /api/next` at 4000 gets `429 RATE_LIMITED`, `Retry-After: 8`, `retry_after_s` 8. Nothing is sent before 11500; then the status is `playing` again with `seq` up, and the polls go | No error expected |
| No Retry-After | A `429` to a renewal, poll or command, with no or an HTTP-date `Retry-After` | As above, with waits of 1, 1, 2 and 4 s for four in a row. `backoff.rate_limit.failures` counts them. The log says `rate limited retry_after_s=1` | No error expected |
| Command or renewal 429 | A command, or a renewal, answered `429` with `Retry-After: 30` | The command fails `RATE_LIMITED`. Either starts the 30 s wait, and a command queued meanwhile is never sent: at its 5 s deadline it fails `RATE_LIMITED`, logged `reason=rate_limited` | No error expected |
| Later 429 | A `429` with `Retry-After: 2` while a 30 s wait is pending | The wait still ends at the 30 s mark | No error expected |
| Outages | A request fails with `kConnectionLost` or `kNoConnection`; with `kTimeout`; gets a `5xx`; a poll or renewal gets an unusable answer | `offline` (commands get `503 OFFLINE`); then `spotify_unavailable` (commands still accepted). Track, devices and `age_ms` stay as before | Each schedule backs off as today |
| Recovery | After an outage, a usable playback reply | Its playback status; the playback poll's backoff resets | No error expected |
| Before success | Boot, then a renewal fails with `kConnectionLost` | `offline` instead of `starting` until the first usable playback reply | Before the first time sync it stays `starting` |
| Blocked | `unprovisioned` or `auth_expired`, with a wait pending or an outage | That status, with `retry_after_s` 0 | No error expected |
| No active device | A `200` whose device is missing or has `is_active:false` | `no_active_device`, `track` null, `progress_ms` 0, `volume` `{false,null}`, the device listed inactive. Transport and volume POSTs get `404 NO_ACTIVE_DEVICE`; `/api/device` is accepted | A `204` stays `idle` |
| Deadline | A request that is never answered | At 10 s: `spotify_unavailable`, an `upstream` entry with `failure` `timeout`, and a command `failed` with `UPSTREAM_TIMEOUT`. Nothing else was in flight meanwhile | No error expected |
| Diag | A `429` with `Retry-After: 8` at 3500, read at 4500; separately, two failed playback polls, the second settling at 1000 with its next poll due at 3500, read at 2000 | `backoff.rate_limit` is `{"failures":1,"retry_in_ms":7000}`; `backoff.playback` is `{"failures":2,"retry_in_ms":1500}`; every other entry is `{"failures":0,"retry_in_ms":0}` | No error expected |

The browser:

| Scenario | Input / State | Expected Output / Behavior | Error Handling |
|----------|--------------|---------------------------|----------------|
| Unreachable | Playing, showing 1:00; a read rejects | `Can't reach picoloco` / `Check the Wi-Fi. Retrying…` in red. Keys, mute, fader and cards are disabled, progress stays 1:00, the vinyl is tucked, and the next read comes 2.5 s later | `HTTP <code>` and non-v1 reads likewise |
| Back off | Five more failed reads | Reads 5, 10, 20, 30 and 30 s apart; a Sync or showing the tab reads at once | No error expected |
| Back online | Then a `200` playing snapshot | Its render, the green toast `Back online`, `Last error: GET /api/state failed: no answer.` kept, and reads every 2.5 s | No error expected |
| First read fails | The page's first read fails and the second succeeds | The unreachable copy, then the snapshot with `Back online` instead of `Connected to Live Pico API` | No error expected |
| Spotify failing | `spotify_unavailable` or `offline` after `playing`, then `playing` | `Spotify isn't responding` / `Retrying…` in red, keys, mute and fader disabled; then `Back online` | No error expected |
| Auth expired | `auth_expired` | `Spotify needs re-authorizing` / `George has to update the Pico.` in red, all controls disabled, no Devices line, and the next read 2.5 s later | No error expected |
| Rate limited | `rate_limited` with `retry_after_s` 8, after `playing` | The peach toast `Spotify asked us to slow down — retrying in 8s.` once; keys, mute, fader and cards disabled; the track's lines | A second `rate_limited` snapshot brings no toast |
| No speaker | `no_active_device` | `Spotify Idle` / `No speaker is active — pick one below.`, the pill `No Active Device`, transport and volume disabled, cards usable | No error expected |
| Restricted | `playing` on an active, restricted `Kitchen` | The artist line `Kitchen can't be controlled from here.`; keys, mute and fader disabled; other cards usable | No error expected |
| Switch | Unreachable in Live, then Simulator | The first-load state, then `Simulator mode active`; the failed-read count is reset | No error expected |

</intent-contract>

## Code Map

**Pico core:**
- `src/core/poller.{hpp,cpp}`
  - The class comment (hpp:17-29), the constants and `retry_after_s()` (hpp:32-37, :113), and the members (hpp:139-158).
  - `poll_finished` (cpp:87-105) is where a usable reply resets the backoff and a `kRateLimited` reply goes through `rate_limit` (cpp:163-168). Also `poll_failed` (cpp:107), `devices_finished` (cpp:113-130), `devices_failed` (cpp:132), `authorization_expired` (cpp:137-143) and `blocked()` (cpp:145-147).
  - `apply()` (cpp:170-184) turns a reply into a status, and `store()` (cpp:186-211) writes the status with `update()`, bumps `seq` and computes `volume` from any device (cpp:205-207).
- `src/core/playback_model.{hpp,cpp}` -- `retry_after_s()` (hpp:67) reads `retry_after_s_` (hpp:81), which nothing writes. The class comment is at hpp:14-19, and `playback_model.cpp` holds only `devices()`.
- `src/core/player_reply.hpp:14-41` and `src/core/devices_reply.hpp:14-41` -- `kRateLimited` and the `retry_after_s` fields (:30 and :26) with their `clear()` lines (:40).
- `src/core/token_manager.{hpp,cpp}` -- `Reply::retry_after_s` (hpp:46-47), `retry_after_s()` (hpp:81-82), `backoff_` and `retry_at_ms_` (hpp:99, :105). `refresh_finished` (cpp:48-72) handles `kRateLimited` at :63-66 and `kFailed` at :70-71.
- `src/core/time_sync.{hpp,cpp}` -- `backoff_` and `next_attempt_ms_` (hpp:28-29), with `failed()` at cpp:25-31.
- `src/core/backoff.hpp:10-31` -- `next_delay_ms(random)` and `failures()`. With random 0 the delays are 1, 1, 2, 4… s.
- `src/core/command.cpp:39-58` (read only) -- `check_ready` already refuses `rate_limited` (`RATE_LIMITED`) and `offline` (`OFFLINE`) and passes `spotify_unavailable`. `src/adapters/http/api_error.hpp` (read only) already maps both to `429` (with `Retry-After`) and `503`.

**Pico adapters:**
- `src/adapters/spotify/json_text.hpp:34-36` -- `retry_after_s(response)`, the shared `Retry-After` reader.
- `src/adapters/spotify/player_endpoint.{hpp,cpp}` -- the parser contracts (hpp:20-34, :38-50) and their `429` branches (cpp:172-178, :205-211); `command_reply_error` (cpp:280-290) is unchanged.
- `src/adapters/spotify/token_endpoint.{hpp,cpp}` -- the contract (hpp:34-43) and the `429` branch of `parse_token_reply` (cpp:91-98).
- `src/adapters/spotify/upstream_dispatcher.{hpp,cpp}`
  - The class comment (hpp:23-39).
  - `poll()` (cpp:88-128), `on_response` (:130-147), `on_failure` (:149-170) and `expire_commands` (:188-200).
  - The `kNoConnection` cases of `send_refresh` (:214-217), `send_poll` (:239-244), `send_devices` (:266-271) and `send_command` (:328-333).
  - `finish_refresh` (:340-363), `finish_poll` (:365-389), `finish_devices` (:391-414), `finish_command` (:416-432) and `settle_renewal` (:438-467).
- `src/adapters/http/state_json.cpp:113-118` -- prints `retry_after_s` from the model.
- `src/adapters/http/console_server.{hpp,cpp}`
  - The constructor (cpp:76-87).
  - `reply_error` calls with `model_.retry_after_s()` (cpp:176, :200, :225).
  - `diagnose()` (cpp:247-252) builds `DiagJson`.
- `src/adapters/http/diag_json.{hpp,cpp}` -- `PlatformFacts` (hpp:16-23), `DiagJson` (hpp:38-46), the printer contract (hpp:48-58) and `print_diag_json` (cpp:52-85), with `print_memory` (cpp:18-26) as the pattern.
- `src/app/main.cpp` -- `ChipDiagSource::facts()` (:72-78) and the `ConsoleServer` construction (:131-132).

**Pico tests:**
- `tests/core/poller_test.cpp`
  - The fixture and its `playing()`, `of_kind()`, `poll()`, `read_and_poll()` and `next_due()` helpers (:30-157).
  - Tests to update or extend: `OnlyAnActiveDeviceWithAnIdIsTheActiveDevice` (:266, for `no_active_device`), `StatusStaysStartingUntilTheFirstSuccess` (:360), `RateLimitWaitsTheClampedRetryAfterAndLeavesTheModel` (:382) and `RateLimitLeavesTheBackoffAlone` (:411).
  - Tests that keep their meaning: `FailuresWaitTheLongerOf2500MsAndTheBackoff` (:313), `FailedReplyLeavesTheModelAndCountsAsAFailure` (:340) and `DevicePollRateLimitHoldsBothPolls` (:681).
- `tests/core/token_manager_test.cpp` and `time_sync_test.cpp` -- the rate-limit and failure cases, and where `retry_state()` gets tested.
- `tests/adapters/player_endpoint_test.cpp` and `token_endpoint_test.cpp` -- the `429` cases.
- `tests/adapters/upstream_dispatcher_test.cpp`
  - The fixture (:163-272) and its `poll`, `respond`, `fail`, `grant` and `send_first_poll` helpers.
  - `RateLimitWaitsRetryAfterAndLeavesTheBackoff` (:453), `RateLimitedPollWaitsItsRetryAfter` (:685) and `RateLimitedDevicePollHoldsBothPolls` (:1810).
  - The parameterized `UpstreamDispatcherPollFailureTest` (:1014-1068), `UpstreamDispatcherFailedReplyTest` (:1076-1131) and `kCommandFailures` / `UpstreamDispatcherCommandFailureTest` (:1456-1508). Their `429` rows move to rate-limit tests, and their status and `seq` assertions change.
  - `HeldCommandExpiresWhileItsRenewalWaitsOutARateLimit` (:1600) and `HeldCommandFailsWhenItsRenewalIsRateLimited` (:1654).
  - Already cover the latch: `InvalidGrantLatchesAndNothingMoreIsSentOrSaved` (:399) and `RestartAfterTheLatchTriesTheStoredTokenOnceMore` (:420). Already cover the 10 s deadline and one request at a time: `TransportFailuresBackOff` (:487) and `RenewalWaitsForThePollInFlight` (:633).
- `tests/adapters/console_server_test.cpp`
  - `FakeDiagSource` (:109-114).
  - The fixture (:147-278), whose `server_` is at :274, and the parameterized status tests (:621-674, :848-874), which keep passing with `retry_after_s` 0.
  - `kReport` and the diag tests (:948-1024).
  - `ConsoleEndToEndTest` (:1058-1140), whose `tokens_` (an optional) moves to the base fixture.
- `tests/adapters/state_json_test.cpp` -- `retry_after_s` printing.

**Browser:**
- `web/app.mjs`
  - The header (:1-17), the constants (:77-84) and the state (:167-209: `snapshot`, `receivedAt`, `readFailure`, `connected`).
  - The render functions: `renderStatus` (:263), `renderProgress` (:343), `renderControls` (:355), `render` (:366), `renderDevices` (:449, with the state box's `hidden` rule at :453) and `showToast` (:469).
  - `poll()` (:923-984; the next read at :979), `requestPoll` (:986) and `setMode` (:1025).
- `web/snapshot.mjs` -- `COPY` (:5-16), `viewOf` (:20-32) and `linesFor` (:34-47).
- `web/devices.mjs` -- `SELECTABLE` (:36), `gridState` (:88-97) and `restrictedText` (:173-175). It imports `activeDevice` from `snapshot.mjs`, so `snapshot.mjs` must never import `devices.mjs`.
- `web/diagnostics.mjs` -- `ERROR_STATUSES` (:21), the read-failure banner line (:103-107) and `retryLeft` (:59-63).
- `web/progress.mjs:14-22` -- `elapsedMs(snapshot, sinceResponseMs)`.
- `web/transport.mjs` `eligibility`, `web/volume.mjs` `availableLevel` (`SETTABLE` :28) and `devices.mjs` `canSelect` already reject any status they don't list, `"unreachable"` included.
- `web/console.css:528` -- `.track-artist`; `--red` is at :25.
- `docs/planning-artifacts/ux-designs/ux-picoloco-2026-11-29/mockups/key-states.html` (read only) -- `.track-artist.is-error` (:1228-1229) and the auth-expired, unreachable and idle panels (:1619, :1724, :1829).
- `tests/web/console_test.mjs`
  - `fakeEnv` (:368-412) and `answers`, `failsWith`, `rejects`, `notJson` and `hangs` (:414-421).
  - `snapshot()` (:418-440), `IDLE` (:442), `pendingPolls` (:451, which matches only 2.5 s timers), `nextPoll` (:456), `started` (:465) and `shows` (:483).
  - Tests this story changes: the status-copy test (:546) and the two failed-read tests (:605, :619).
  - The asset list (:3959-3972).
- `README.md`
  - `### Wi-Fi, mDNS and time` (:75-91) and the `### Log` table (:113-122).
  - `### Spotify access` on `429` (:281-291).
  - `### Console`: the stage paragraph (:314-327), the Devices card (:419-421), the banner (:474-488), the polling paragraph (:504-528), `GET /api/state` (:546-560), the command errors (:568-574) and `GET /api/diag` (:648-672).

## Tasks & Acceptance

**Execution:**
- `src/core/retry_state.hpp` (new) -- `struct RetryState { std::uint32_t failures = 0; std::uint64_t next_attempt_ms = 0; };` -- One shape for every schedule `/api/diag` reports.
- `src/core/player_reply.hpp`, `src/core/devices_reply.hpp`, `src/core/token_manager.hpp` -- `retry_after_s` becomes `std::optional<std::uint32_t>`: `kRateLimited` is any `429`, with none when it gave no usable `Retry-After`. Update the comments. -- One classification of `429` for all three.
- `src/adapters/spotify/player_endpoint.{hpp,cpp}`, `token_endpoint.{hpp,cpp}` -- Every `429` parses as `kRateLimited`, with the optional from `retry_after_s(response)`. Update the contracts. -- The parsers' half of the above.
- `src/core/token_manager.{hpp,cpp}` -- `kRateLimited` waits the clamped `Retry-After` when given, else a Backoff delay. `retry_after_s()` is that wait in whole seconds, rounded up. Add `RetryState retry_state() const` (`backoff_.failures()`, `retry_at_ms_`). -- A renewal `429` is always `Renewal::kRateLimited`.
- `src/core/time_sync.hpp` -- Add `RetryState retry_state() const` (`backoff_.failures()`, `next_attempt_ms_`). -- For `backoff.time_sync`.
- `src/core/playback_model.{hpp,cpp}` -- Replace `retry_after_s_` with `retry_until_ms_` (Poller-written). `retry_after_s(std::uint64_t now_ms) const` is the whole seconds left, rounded up, while the status is `rate_limited` and the wait is pending, else 0. Update the class comment. -- The countdown is computed at read time.
- `src/core/poller.{hpp,cpp}`
  - Keep `base_`, the boot, latched or playback status, and an optional `Outage` (`kOffline`, `kSpotifyUnavailable`). The model's status is always the Always precedence, as in Design Notes, and `blocked()` reads `base_`.
  - `apply()`: a `kPlayback` reply without an active device stores `no_active_device` with no track, progress 0 and volume `{}`. `store()` takes its volume only from an active device.
  - A usable playback reply also clears the outage and resets the rate-limit Backoff.
  - Add:
    - `upstream_failed(Outage, now_ms)`;
    - `rate_limited(std::optional<std::uint32_t> retry_after_s, now_ms, random)`, the shared wait, which a poll's `kRateLimited` reply also goes through (`retry_after_s()` stays that `429`'s own wait, rounded up);
    - `rate_limit_pending(now_ms) const`;
    - `tick(now_ms)`, which republishes the status;
    - `playback_retry()`, `devices_retry()` and `rate_limit_retry()`, each a `RetryState`.
  - Rewrite the class comment.

  -- The status precedence and the shared wait in the model's only writer.
- `src/adapters/spotify/upstream_dispatcher.{hpp,cpp}`
  - `poll()` calls `poller_.tick(now)` before `expire_commands`, and sends nothing while `rate_limit_pending(now)`. `expire_commands` fails with `RATE_LIMITED`/`rate_limited` while the wait is pending.
  - Report each failed request's outage exactly once, where its outcome is known:
    - in `on_failure`, for whatever was in flight;
    - in each `kNoConnection` case;
    - in `finish_refresh`, for an answer that ends as `Renewal::kFailed`;
    - in `finish_poll` and `finish_devices`, for a `kFailed` reply;
    - in `finish_command`, for a `5xx`.
  - `fail_refresh`, `fail_poll`, `fail_devices` and `settle_renewal`'s dropped held poll report nothing: their caller or the renewal already did.
  - Call `poller_.rate_limited(…)` for a renewal's `kRateLimited` (with `reply.retry_after_s`) and for a command's `429` (with `retry_after_s(response)`).
  - Update the class comment.

  -- The adapter classifies; the core decides.
- `src/adapters/http/diag_json.{hpp,cpp}` -- `PlatformFacts` gains `core::RetryState time_sync` (last, so existing initializers still compile). `DiagJson` gains `DiagBackoff backoff`, which holds `rate_limit`, `time_sync`, `token`, `playback` and `devices`, each a `core::RetryState`. Print it as in Design Notes and update the contract comment. -- The report's new field.
- `src/adapters/http/console_server.{hpp,cpp}` -- The constructor takes `const core::TokenManager&` after the poller. `diagnose()` fills `DiagBackoff` from the poller, `tokens_.retry_state()` and `facts.time_sync`. `reply_error` gets `model_.retry_after_s(clock_.now_ms())`. Update the class comment. -- The countdown in refusals, and the backoff in the report.
- `src/adapters/http/state_json.cpp` -- Print `model.retry_after_s(state.now_ms)`. -- The snapshot's countdown.
- `src/app/main.cpp` -- `facts()` adds `sntp.time_sync().retry_state()`, and the console gets `tokens`. -- Wiring.
- `tests/core/poller_test.cpp` -- Cover the Pico matrix rows that the core decides:
  - the precedence and its `seq` bumps, including `tick` ending a wait;
  - the outages cleared only by a usable playback reply;
  - the shared wait from a reply or from `rate_limited()`: clamping, a later shorter one that doesn't shorten it, and the Backoff for none with reset;
  - `retry_after_s(now)` rounding;
  - `no_active_device`, and the three `RetryState`s.

  Update or extend the four tests listed in Code Map. -- The core rules.
- `tests/core/token_manager_test.cpp`, `tests/core/time_sync_test.cpp`, `tests/adapters/player_endpoint_test.cpp`, `tests/adapters/token_endpoint_test.cpp`, `tests/adapters/state_json_test.cpp` -- A `429` without a usable `Retry-After` is `kRateLimited` with none and waits a Backoff delay; `retry_state()`; `retry_after_s` printing. -- The changed contracts.
- `tests/adapters/upstream_dispatcher_test.cpp`
  - Each failure kind's outage and status, with `seq` up.
  - Recovery on a usable reply after the polls resume once `upstream_ready` is true again.
  - Renewal and command `429`s starting the wait, nothing sent during it, the queued command's `RATE_LIMITED`/`rate_limited` failure, and `tick` ending it.
  - Move the `429` rows out of the three parameterized suites and update the tests listed in Code Map.

  -- The adapter's classification and hold.
- `tests/adapters/console_server_test.cpp`
  - The base fixture owns the marker `ProvisionedConfig` and a `core::TokenManager tokens_` that it passes to `server_`; `ConsoleEndToEndTest` uses it.
  - Add the `backoff` field to `kReport` and the empty-report test.
  - End to end: a poll `429` (`Retry-After: 8`) shows `rate_limited` with a counting `retry_after_s` in `/api/state`, `POST /api/next` gets `429` with that `Retry-After`, the report has `backoff.rate_limit`, and the status is back after the wait. A lost connection gives `503 OFFLINE` and a timeout `spotify_unavailable`.

  -- AD-5's codes over HTTP from real statuses.
- `web/snapshot.mjs`
  - `COPY` gains `unreachable`, `spotifyUnavailable` and `noSpeaker`.
  - `viewOf(snapshot, unreachable = false)` returns `error`, and its lines follow Always.
  - `restrictedText(name)` moves here.

  -- The stage's blocking copy.
- `web/devices.mjs` -- Re-export `restrictedText` from `snapshot.mjs`. `gridState` gives `{ kind: "blocked", text: "", badge: "" }` for `unprovisioned` and `auth_expired`. -- No misleading `No devices found…`.
- `web/recovery.mjs` (new, pure) -- `RETRY_MAX_MS` (30000), `readDelay(failures, firstMs)`, `UNREACHABLE`, `unreachableSnapshot(snapshot, sinceResponseMs)` (`{ ...snapshot, status: UNREACHABLE, progress_ms: elapsedMs(snapshot, sinceResponseMs), age_ms: 0 }`, or null for null), `RECOVERY_COPY.backOnline`, `slowDownText(n)` and `recoveryToast(readFailed, previous, next)` (`{ text, tone }` or null). -- The recovery rules, testable without a DOM.
- `web/app.mjs`
  - A failed-read count. The unreachable overlay and the read timer, as in Design Notes.
  - `render()` passes `readFailure !== null` to `viewOf` and toggles `is-error` on the artist line. `renderDevices` hides the state box when its text is `""`.
  - The toast order from Always.
  - `setMode` resets the count. Update the header comment.

  -- The browser rows.
- `web/diagnostics.mjs` -- The read-failure banner line from Always. -- It no longer keeps the last state.
- `web/console.css` -- `.track-artist.is-error { color: var(--red); }`. -- The red artist line.
- `tests/web/console_test.mjs`
  - Every browser row of the matrix through the console, with a read-timer helper that matches any delay.
  - `viewOf`'s new lines, `readDelay`, `unreachableSnapshot` and `recoveryToast` directly.
  - Update the three tests listed in Code Map, add `recovery.mjs` to the asset list, and make the header say stories 1.6 to 1.12.

  -- The browser rules under test.
- `README.md`
  - Each status and its main-surface words, the unreachable state, the client backoff and `Back online`, the rate-limit toast, and the restricted and no-speaker lines.
  - The new banner line.
  - `GET /api/state`'s statuses and `retry_after_s`, dropping the "always `0`" sentence and the "never calls for `OFFLINE` or `RATE_LIMITED`" sentence.
  - The shared `429` wait in Spotify access and the polling paragraph, the log rows, and `/api/diag`'s `backoff`.

  -- User documentation.
- `docs/implementation-artifacts/sprint-status.yaml` -- At finalization, set `1-12-recover-from-spotify-and-network-failures` to the run's final status. -- Sprint tracking.

**Acceptance Criteria:**
- Given the host preset, when `cmake --preset host`, `cmake --build --preset host` and `ctest --preset host` run, then every test passes, including `layering`, `console_http_test`, `spotify_upstream_test` and, with Node.js on the `PATH`, `web_console`.
- Given the `pico2_w` and `pico2_w_debug` presets, when both firmwares are built, then both link and pass the flash-reserve and lwIP checks.
- Given a browser opened on `web/` against a throwaway stub API that logs every request and can fail on demand or answer any status, when the stub fails and recovers, then:
  - the stage shows `Can't reach picoloco` / `Check the Wi-Fi. Retrying…` with a red artist line, and every control is disabled;
  - the stub's log shows reads backing off to 30 s;
  - recovery shows `Back online`, and the drawer still shows the last error;
  - `spotify_unavailable`, `auth_expired`, `rate_limited` and `no_active_device` show their copy.
- Given `src/` and `web/`, when searched, then:
  - `.expose()` matches only `wifi_link.cpp`, `flash_config_store.cpp`, `token_endpoint.cpp` and `bearer_header.cpp`;
  - `\bprintf\(` matches only `usb_log.cpp`;
  - `innerHTML` in `web/` is assigned only `DEVICE_ICONS` entries and `LOCK_ICON`, and no remote URL appears.
- Given the README, when a user reads it, then it explains each status and what the console shows for it, the shared rate-limit wait, the client's backoff and `Back online`, and `/api/diag`'s `backoff`.

## Spec Change Log

## Review Triage Log

### 2026-12-06 — Review pass
- verdicts: 51 findings — high 0, medium 0, low 31, false 18, maybe-false 2
- Layers, in reporting order: blind hunter (rows 1–16), edge-case hunter (17–28), verification gap (29–31), intent alignment (32–51).
- Patched entries (all `low`): A = rows 1, 17, 26; B = rows 2, 23; C = rows 14, 29; plus rows 12, 13 and 30 alone.
- The implementation subagent ran synchronously and could not be re-engaged, so the patches were applied directly.
- findings:
  - `low` `patch` (A) Between a rate-limit wait's end and the next loop pass, `/api/state` shows `rate_limited` with `retry_after_s` 0 and commands get `429` with `Retry-After: 0` — Real, for requests answered in the same `mg_mgr_poll` pass after the wait ends (about 10 ms at most).
    - Fixed: `ConsoleServer::answer` calls `poller_.tick(clock_.now_ms())` first.
    - Added `ConsoleServerTest.AnAnswerAfterTheWaitEndedShowsThePlaybackStatusBeforeAnyLoopPass`. Mutation-checked: removing the call fails it.
  - `low` `patch` (B) `/api/diag`'s `retry_in_ms` is documented as "until its next attempt may start", but `token`, `playback` and `devices` can read 0 while the shared wait still holds everything — The values match the spec's example; the description was wrong. Fixed the wording in `README.md` and the `diag_json.hpp` contract: each entry counts down to its own next attempt, and a pending `rate_limit` wait holds every schedule.
  - `low` `reject` A `Retry-After` the parser can't read (10 or more digits, or an HTTP date) gets only the 1 s first Backoff delay — The spec prescribes it: the Always rule takes 1 to 9 digits and backs off otherwise, as story 1.5 did. Spotify sends small whole seconds, and parsing HTTP dates would be new code.
  - `low` `reject` Failures retrying can't fix (`400 invalid_client`, a `401` after the replay, `403`, `404`, an unusable `200`, a device poll's `204`) show as `spotify_unavailable`, which is wider than AD-5's "5xx or timed out" — The spec prescribes it (Always: any answer a renewal or a poll can't use), and AD-5 has no other status for these. Keeping the last status would show stale state as live. The log keeps the HTTP code, and the README explains `http_400`.
  - `low` `reject` After a long outage, `offline` lasts until the playback poll's Backoff runs out, up to 60 s, because commands are refused and only a usable playback reply ends it — Real, but capped by AD-11's own 60 s limit, and `↻ Sync` polls at once. Recovering faster needs a new scheduling rule, and outages lasting minutes are rare.
  - `low` `reject` A command's `429` logs no wait length — The wait already shows in `/api/state`'s `retry_after_s` and `/api/diag`'s `backoff.rate_limit`. A new log line for a rare event would also need a README row and test regex changes.
  - `false` `reject` A held command whose renewal was rate limited logs `reason=renewal_failed` — Its renewal did fail, and the renewal's own `rate limited retry_after_s=` line comes just before. The README row's "failed" covers it, and story 1.7 already logged it this way.
  - `low` `reject` Recovering straight into `rate_limited` shows `Back online`, and the slow-down toast never follows — The spec's toast order (Always: Back online first) prescribes it. It needs an outage or a failed read to end exactly in a rate limit.
  - `low` `reject` During `rate_limited` the stage says `Paused`, with the vinyl tucked and progress at the last confirmed position — Story 1.6's rule: only `playing` shows as playing. UX gives the rate-limited state only the toast, so a neutral label would be new copy; rate limits are rare and the toast explains them.
  - `low` `reject` The slow-down toast prints raw seconds: `86400s` for a clamped day, or `0s` when the value is missing — The copy is EXPERIENCE.md's verbatim "retrying in Ns". A day is a clamped extreme, a v1 snapshot always carries `retry_after_s`, and the `0` gap is closed by patch A.
  - `low` `reject` Every failed read, including an `HTTP <code>` or a non-v1 answer, shows `Can't reach picoloco` / `Check the Wi-Fi` — The spec prescribes it (any of story 1.11's three failure details). `/api/state` always answers a v1 `200` while the Pico is up, so any other answer needs a proxy or other firmware.
  - `low` `patch` `DIAG_COPY.offline` still names the time sync as a cause — Real: `offline` now comes only from DNS, connect, TLS or connection failures. Fixed: the copy now says "DNS or the connection to Spotify fails", in `web/diagnostics.mjs` and in its test constant.
  - `low` `patch` The README's Debug status-line sentence still says the line follows playback only after a poll, and only while a console reads — Real: it prints any status, which can change on a failed request or when a wait ends, even with no console open. Fixed the sentence in `README.md`.
  - `low` `patch` (C) The `kOffline` reports in `send_refresh`, `send_poll` and `send_devices` are untested, and the `seq` checks can't catch a duplicate report — Same root cause as the verification-gap row; fixed there. A duplicate report of the same outage changes nothing observable, so only the missing assertions mattered.
  - `low` `reject` The console and the Pico disagree on `spotify_unavailable` (the Pico accepts commands, the console disables them), and a single `502` or timeout turns the stage red until the next good poll — The spec and UX prescribe both. AD-5 has no refusal code for this status, EXPERIENCE.md disables controls while Spotify fails, and the spec shows the outage on the first failure. A debounce would mean editing this build's spec.
  - `low` `reject` No `online` listener reads at once when the browser's network comes back — Recovery is automatic within the 30 s cap, and `↻ Sync` or showing the tab reads at once. A listener is new behaviour beyond the spec.
  - `low` `patch` (A) `console_server.cpp`: requests between a wait's end and the next `tick()` see a stale `rate_limited` and `Retry-After: 0` — Same root cause as row 1; fixed there.
  - `low` `reject` A failure before the first usable playback reply replaces `starting`. A transfer to a listed device is then accepted, and transport gets `404` instead of `503 STARTING` — The spec's precedence prescribes it: an outage outranks `starting`. The console disables transport in that status, an accepted transfer fails visibly if Spotify is failing, and every refusal code is still AD-5's.
  - `low` `reject` `offline`, `spotify_unavailable` or `rate_limited` with no devices listed shows `No devices found — open Spotify…` — This happens only before the Pico's first device list, with time already synced: booting while Spotify is down. The fix adds a grid rule beyond the spec.
  - `low` `reject` `rate_limited` with no track shows `—` and an empty artist line — UX gives the rate-limited state only the toast, so other copy would be new. It needs a rate limit while idle or before the first poll.
  - `low` `reject` A restricted active device with an empty name gives an artist line that starts with a blank — Spotify names every device, and story 1.8's tap toast uses the same text. A fallback name would be new copy.
  - `low` `reject` After failed reads, a snapshot that repeats the earlier error status replaces the read-failure last error with `The Pico reported <status>.` — The spec prescribes it: its Design Notes say the comparison is with the overlay, so the status counts as beginning again.
  - `low` `patch` (B) `diag_json.cpp`: `retry_in_ms` for `token`, `playback` and `devices` ignores a pending shared wait — Same root cause as row 2. The spec's example prescribes these values, so the wording was fixed instead of the values.
  - `low` `reject` A command whose deadline falls inside the wait, but which is first checked on a later pass, fails `UPSTREAM_TIMEOUT` instead of `RATE_LIMITED` — The window is at most one loop pass (about 10 ms) at the end of the wait. Per-command deadline arithmetic would add complexity for it.
  - `false` `reject` A `kNoConnection` built locally (empty header, target or transfer body, e.g. a device ID with a control character) reports `offline` and refuses every command — It can't happen: the scheduler sends only when authorized, the API validates the volume level, and transfers go only to listed IDs, which the decoder never gives a control character (`json_text.hpp:41`).
  - `low` `patch` (A) The claim "The model's status is always the Always precedence" fails between a wait's end and the next `tick()` — Same root cause as row 1; fixed there.
  - `false` `reject` The claim "The first good read says Back online" fails when that read reports an error status — The Always rule gives `Back online` only when the new status isn't an error status, which is what the code does; the Approach line is a summary of it.
  - `false` `reject` The claim "a 200 without an active device reads no_active_device" fails for a `200` with an empty body — Always rule 5 makes an empty-body `200` `idle`, which is what the code does; the Approach line is a summary of it.
  - `low` `patch` (C; pre-verified) The `kOffline` reports in the `kNoConnection` cases of `send_refresh`, `send_poll` and `send_devices` are never checked — Fixed: `ConnectionThatCannotOpenIsAFailedAttempt`, `PollThatCannotConnectFailsAtOnce` and `DevicePollThatIsRefusedOrCannotConnect` now assert `offline` and a `seq` bump. Mutation-checked: removing the `send_poll` report fails its test.
  - `low` `patch` (pre-verified) The live countdown on `/api/device` and `/api/volume` refusals is never checked — Fixed: `APollRateLimitCountsDownRefusesCommandsAndEndsWithTheWait` now also posts both during the wait and expects `429` with `retry_after_s` 8 and `Retry-After: 8`.
  - `low` `reject` (pre-verified; filed as defer) Nothing tests that `main.cpp` passes `sntp.time_sync().retry_state()` into `backoff.time_sync` — Real, but `main.cpp` has no host harness, and none of its other `PlatformFacts` wiring is tested either. Building one is more than a direct correction, and a faulty edit to a single initializer is rare. Story 1.11 handled the same gap this way.
  - `false` `reject` The run hasn't reached its end state: sprint status `review`, spec `in-review`, empty review logs — The review runs before finalization, which sets both to `done` and commits.
  - `false` `reject` The header status LED is deferred to story 1.13, and once-only blocking announcements to 1.14 — The epics assign both elsewhere: story 1.13's AC owns the status LED ("steady red for an active error"), and story 1.14's the announcements that "occur once". Story 1.12's `Back online` toast is implemented.
  - `maybe-false` `defer` No evidence from a Pico 2 W against live Spotify, and the network-labelled live tests are excluded — Only hardware can show what Mongoose reports for real DNS, connect and TLS failures and stalls, and which `Retry-After` values Spotify sends. Medium (unverified), recorded in `deferred` with the steps to check it.
  - `false` `reject` Device and network behaviour is tested only through a fake sender, which injects the timeout instead of letting the 10 s deadline fire — The deadline firing as `Failure::kTimeout` is already covered by the `upstream_channel` and `upstream_transport` stalled-TLS tests, and the new tests cover how the dispatcher maps it. Only hardware is left, and row 34 defers it.
  - `false` `reject` AD-5 counts an SNTP failure as `offline`, but the diff never does — AD-7 sets `starting` until the first sync, so the spine's own rule decides it. After the first sync, a real outage shows as `offline` through the Spotify requests, and `/api/diag` shows `sntp` and `backoff.time_sync`.
  - `low` `reject` A DNS lookup, connect or handshake that stalls until the 10 s deadline shows `spotify_unavailable`, not `offline` — Real, but the main surface shows the same copy for both and the console disables the same controls; only the drawer's label differs. Telling connect-phase timeouts apart needs new transport state.
  - `low` `reject` A Wi-Fi drop with nothing in flight records no outage — The spec's Design Notes accept this limit. No console can reach the Pico during the drop, the first read after it shows the cached status with its `age_ms`, and the next poll corrects it.
  - `false` `reject` "The shared retry policy" became a separate backoff for each schedule — The diff keeps AD-11's "core::Backoff is the only retry policy": every schedule uses the one `core::Backoff` (1 to 60 s, with jitter, reset on success), and the `429` wait is shared on top.
  - `false` `reject` Wi-Fi's backoff is missing from `/api/diag` — Whenever the report can be read, Wi-Fi is up, and a link resets its backoff (`WifiSupervisor::link_up`), so the entry would always read `{0,0}`.
  - `false` `reject` "Blocks affected commands" became "blocks every request", renewals and polls included — No harm follows. A `429` already held the polls (story 1.6), and holding the renewal only delays a token that expires during a long wait, which then renews first.
  - `low` `reject` A `Retry-After` given as a date is treated as missing — Same root cause and route as row 3.
  - `maybe-false` `reject` In practice `no_active_device` is reached only through test fixtures, because Spotify answers `204` when nothing is active — Only capturing real Spotify replies with an inactive device would settle this. If true it is low: the `idle` copy shown for a `204` says the same thing, "Pick a speaker below to start."
  - `false` `reject` Recovery after `auth_expired`, by restarting or by new configuration, relies on story 1.5's tests — That code is unchanged, and its tests (`InvalidGrantLatchesAndNothingMoreIsSentOrSaved`, `RestartAfterTheLatchTriesTheStoredTokenOnceMore`) ran and passed in this run.
  - `false` `reject` The browser tests use a fake DOM, so the red colour and real fetches are never exercised, and the headless check left no trace — Re-run during this review in headless Chrome over the DevTools protocol, against a stub that logs every read and fails on demand. Every check passed: 14 of 16 on the first run, where both misses were wrong expectations in the script, and 5 of 5 on a rerun. They covered:
    - the computed red artist line, `rgb(237, 135, 150)`;
    - every control disabled and the progress frozen;
    - reads 2.5, 5, 10, 20 and 30 s apart;
    - `Back online`, with the last error kept;
    - each status's copy, and the slow-down toast.
  - `false` `reject` The red status is on the artist line rather than a header LED — Story 1.13's AC owns the status LED, and `index.html` has no header yet. The red artist line is the key-states mockup's `.track-artist.is-error`, next to story 1.11's red dock pill.
  - `false` `reject` "No page retry loop" was read as no client backoff, so reads go on every 2.5 s — EXPERIENCE.md's "a stale tab recovers through the unreachable → recovered states" and the AC's "until recovery" both point to this reading. The reads never reach Spotify, because the poller stops once the status is `auth_expired`.
  - `false` `reject` The browser's backoff numbers are the diff's own choice — No planning document gives numbers, and any bounded backoff meets "client retries back off".
  - `low` `reject` Device cards stay disabled while `offline` or `rate_limited`, though EXPERIENCE.md keeps them usable unless restricted, unreachable or unauthorized — This is story 1.8's rule. The Pico refuses device commands in both statuses (`503 OFFLINE`, `429 RATE_LIMITED`), and the rate-limited row keeps commands disabled, so usable cards would only lead to refusals.
  - `false` `reject` Earlier toasts changed: `Back online` replaces `Connected to Live Pico API` after a failed first read, and the slow-down toast replaces it on a rate-limited first read — UX-DR23 says that toast appears "only after" the first successful Live response, which still holds; the spec's toast order picks the condition toast.
  - `false` `reject` The tests follow the spec's narrower reading, so gaps against the epics can't show up as test failures — No defect is shown. Every epic AC maps to a spec rule and a passing test, the matrix audit covered every row, and `multiple-goals` and `oversized` are only informational.

## Design Notes

**Status precedence**, in the Poller (`base_` holds the boot, latched or playback status):

```cpp
Status Poller::status_at(std::uint64_t now_ms) const {
  if (base_ == Status::kUnprovisioned || base_ == Status::kAuthExpired) return base_;
  if (now_ms < retry_until_ms_) return Status::kRateLimited;
  if (outage_) return *outage_ == Outage::kOffline ? Status::kOffline : Status::kSpotifyUnavailable;
  return base_;  // starting, idle, no_active_device, paused or playing
}
// Every event that changes base_, outage_ or retry_until_ms_, and tick(), then does:
// if (update(model_.status_, status_at(now_ms))) ++model_.seq_;
```

**Why one shared wait holds everything.** Spotify rate-limits the app as a whole, and its `Retry-After` says when to try again at all. One wait in the model's writer gives one status, one countdown and one rule for commands, which story 1.7 deferred for lack of "shared rate-limit state". A renewal stops too. Only a token that expires inside a long wait is renewed late, and then first.

**Why only a usable playback reply clears an outage.** It is the only reply that confirms the snapshot (AD-5 already keeps `age_ms` for it). A device poll or command that succeeded between failures would otherwise briefly show the stale playback status as current.

**`offline` versus `spotify_unavailable`.** AD-5: `offline` is no internet path, `spotify_unavailable` a `5xx` or a timeout. TLS failures arrive as `kConnectionLost`, with DNS and connect failures, so they read `offline`. The browser shows both as `Spotify isn't responding` (EXPERIENCE.md: "Pico reachable, Spotify failing"), and the drawer tells them apart. Before the first time sync, AD-7's `starting` wins over AD-5's "SNTP fails": nothing has been tried yet, and `/api/diag` shows `sntp` `waiting` with `backoff.time_sync`.

**`/api/diag`**, the new field in place, without white space:

```json
…,"spotify":"rate_limited","backoff":{"rate_limit":{"failures":1,"retry_in_ms":7000},
 "time_sync":{"failures":0,"retry_in_ms":0},"token":{"failures":0,"retry_in_ms":0},
 "playback":{"failures":2,"retry_in_ms":0},"devices":{"failures":0,"retry_in_ms":0}},"memory":{…},…
```

**The unreachable overlay.** It replaces `snapshot`, so every render and input rule sees it without new call sites; only new v1 snapshots reach the settle functions.

```js
// poll(), a read that gave no snapshot (a refused Sync reads nothing and changes none of this):
if (readFailure === null && snapshot !== null) {
  snapshot = unreachableSnapshot(snapshot, env.now() - receivedAt);  // "unreachable", frozen progress
  receivedAt = env.now();
}
readFailures += 1;   // then story 1.11's read-failure and last-error rules, and render()
// poll(), a read that gave a snapshot, before snapshot or readFailure change:
const toast = recoveryToast(readFailure !== null, snapshot, next);
readFailures = 0;
// either way, the next read:
readTimer = env.setTimeout(poll, readSoon ? 0 : readDelay(readFailures, POLL_DELAY_MS));
```

`readDelay(0, 2500)` and `readDelay(1, 2500)` are 2500, then 5000, 10000, 20000, 30000 and 30000. While unreachable, the 1.11 rule "an error status that begins sets the last error" compares with the overlay. So `offline` reported right after an outage counts as beginning again.

**`no_active_device` title.** EXPERIENCE.md gives only the artist line. `Spotify Idle` comes from the key-states mockup's "Idle / no active device" panel, and AD-5 says the track is null.

**Accepted limits:**
- A Wi-Fi drop with nothing in flight records no outage. The first read after the rejoin shows the cached status, with `age_ms` telling its age, until the next poll.
- When the Pico turns to an error status, progress shows the Pico's last confirmed position, which can be a few seconds behind what the console was extrapolating.
- A renewal `429` without a `Retry-After` waits the longer of two jittered Backoff delays: the shared one and the `TokenManager`'s.
- Story 1.9's `Volume not available on this device.` still shows whenever volume is unavailable, including in blocking states.
- `Back online` is the only new announcement; once-only announcements of unreachable and auth-expired are story 1.14's.

## Verification

**Commands:**
- `C=~/.pico-sdk/cmake/v4.3.4/bin; $C/cmake --preset host && $C/cmake --build --preset host && $C/ctest --preset host` -- expected: the build succeeds and every test passes, including `layering`, `console_http_test`, `spotify_upstream_test` and `web_console`.
- `node --test tests/web/console_test.mjs` -- expected: every test passes.
- `C=~/.pico-sdk/cmake/v4.3.4/bin; $C/cmake --preset pico2_w && $C/cmake --build --preset pico2_w` -- expected: the firmware links, and the flash-reserve and lwIP checks pass.
- `C=~/.pico-sdk/cmake/v4.3.4/bin; $C/cmake --preset pico2_w_debug && $C/cmake --build --preset pico2_w_debug` -- expected: the Debug firmware links, and both checks pass.
- `grep -rn "\.expose()" src` -- expected: matches only in `wifi_link.cpp`, `flash_config_store.cpp`, `token_endpoint.cpp` and `bearer_header.cpp`.
- `grep -rnE "\bprintf\(" src` -- expected: matches only in `src/adapters/platform/usb_log.cpp`.
- `grep -rnE "client_secret|mg_log_set_fn|mg_json_get_str|mg_json_unescape|device_id=" src` -- expected: no matches.
- `grep -rnE "(src|href)=\"https?:|@import|url\(\s*['\"]?https?:" web` -- expected: no matches.
- `grep -n "innerHTML" web/*.mjs` -- expected: only assignments of `DEVICE_ICONS[…]` and `LOCK_ICON`.

**Manual checks (if no CLI):**
- Serve `web/` with a throwaway stub that answers `/api/state`, the command POSTs and `POST /api/sync`. It should log every request with its time, and switch on demand between failing (no answer or `503`) and answering a chosen status. Open it in headless Chromium and expect:
  - with the stub failing: `Can't reach picoloco` / `Check the Wi-Fi. Retrying…`, the artist line's computed color red, every key, the mute key, the fader and the cards disabled, and the logged reads 2.5, 5, 10, 20 and 30 s apart;
  - once it recovers: `Back online` in the toast, and `Last error:` still in the drawer;
  - with `spotify_unavailable`, `auth_expired`, `rate_limited` (`retry_after_s` 8) and `no_active_device`: their lines, and for `rate_limited` the peach toast.

## Auto Run Result

Status: done

### Summary

The Pico now reports why Spotify isn't working instead of showing stale state as live, holds everything during a rate limit, and shows each retry schedule in `/api/diag`. The console says when it can't reach the Pico, backs off its reads and says `Back online` when it recovers.

- **Pico, status.** `core::Poller`, the model's only writer, derives `status` by precedence:
  1. `unprovisioned` or `auth_expired`;
  2. `rate_limited` while the shared wait is pending;
  3. the outage of the last failed request since the last usable playback reply, `offline` or `spotify_unavailable`;
  4. `starting`, or the playback status.

  A `200` without an active device is `no_active_device`, with no track and no volume. The dispatcher reports each failed request's outage once:
  - `offline` for a lost or impossible connection;
  - `spotify_unavailable` for a timeout, a `5xx`, or any answer a renewal or a poll can't use.
- **Pico, rate limit.**
  - The three parsers turn every `429` into a rate limit, with `Retry-After` optional.
  - Any `429`, to a renewal, either poll or a command, starts one shared wait: its `Retry-After`, clamped to 1 s to a day, or without one a rate-limit Backoff delay. A later `429` never shortens it.
  - While the wait lasts:
    - nothing is sent to Spotify;
    - `/api/state` says `rate_limited` and counts `retry_after_s` down;
    - command POSTs get `429 RATE_LIMITED` with a matching `Retry-After`;
    - a queued command whose deadline passes fails `RATE_LIMITED`.
  - Every answer, and every main-loop pass, republishes the status, so it ends with the wait.
- **Pico, diag.** `GET /api/diag` gains `backoff`, with `rate_limit`, `time_sync`, `token`, `playback` and `devices`, each `{failures, retry_in_ms}`.
- **Browser.**
  - A read that gives no v1 snapshot makes the Pico unreachable:
    - `Can't reach picoloco` / `Check the Wi-Fi. Retrying…` in red, from `.track-artist.is-error`;
    - every control and card disabled, and progress frozen;
    - reads backing off 2.5, 5, 10, 20 and 30 s;
    - `Back online` on the first good read.
  - `offline` and `spotify_unavailable` read `Spotify isn't responding` / `Retrying…` in red.
  - `auth_expired` and `unprovisioned` are red, and the Devices card shows no misleading line.
  - `no_active_device` reads `Spotify Idle` / `No speaker is active — pick one below.`
  - A restricted active device gets `<name> can't be controlled from here.`
  - A rate limit that begins brings the peach slow-down toast.
  - The rules live in the new pure module `web/recovery.mjs`.

### Files changed

- `README.md`:
  - the statuses and what the console shows for each;
  - the shared rate-limit wait, the client backoff and `Back online`;
  - the log rows, `GET /api/state`'s statuses, the command codes and `/api/diag`'s `backoff`.
- `docs/implementation-artifacts/spec-1-12-recover-from-spotify-and-network-failures.md`: this spec.
- `docs/implementation-artifacts/sprint-status.yaml`: story 1.12 marked `done`.
- `src/core/retry_state.hpp` (new): `RetryState {failures, next_attempt_ms}` for the report.
- `src/core/player_reply.hpp`, `src/core/devices_reply.hpp`: `kRateLimited` is any `429`, and `retry_after_s` is optional.
- `src/core/token_manager.{hpp,cpp}`: a `429` without `Retry-After` waits a Backoff delay as `Renewal::kRateLimited`; adds `retry_state()`.
- `src/core/time_sync.hpp`: `retry_state()`.
- `src/core/playback_model.{hpp,cpp}`: `retry_until_ms_`, and `retry_after_s(now)` rounded up while rate limited.
- `src/core/poller.{hpp,cpp}`:
  - the status precedence, `upstream_failed`, `rate_limited`, `rate_limit_pending`, `tick` and the three `RetryState`s;
  - `no_active_device`, with the volume taken only from an active device.
- `src/adapters/spotify/player_endpoint.{hpp,cpp}`, `token_endpoint.{hpp,cpp}`: every `429` parses as rate limited.
- `src/adapters/spotify/upstream_dispatcher.{hpp,cpp}`:
  - the per-request outage reports and the `429`s of renewals and commands;
  - nothing sent while the wait lasts, and `RATE_LIMITED` for commands that expire during it;
  - a `tick` on each pass.
- `src/adapters/http/diag_json.{hpp,cpp}`: `PlatformFacts::time_sync`, `DiagBackoff` and the `backoff` printer.
- `src/adapters/http/console_server.{hpp,cpp}`: takes the `TokenManager`, ticks the poller before each answer, and refuses with the live countdown; diag gets the backoff.
- `src/adapters/http/state_json.{hpp,cpp}`: prints `retry_after_s(now)`.
- `src/app/main.cpp`: wires the time-sync retry state and the token manager.
- `tests/core/{poller,token_manager,time_sync}_test.cpp`: precedence, outages, the shared wait, rounding, the Backoff without `Retry-After`, `no_active_device` and the `RetryState`s.
- `tests/adapters/{player_endpoint,token_endpoint,state_json}_test.cpp`: the `429` parsing and the countdown printing.
- `tests/adapters/upstream_dispatcher_test.cpp`: outage classification, the shared wait for every request kind, `RATE_LIMITED` expiry and recovery.
- `tests/adapters/console_server_test.cpp`: the `backoff` report, and end to end `429` (transport, device, volume), `503 OFFLINE`, the timeout and the read-time `tick`.
- `tests/web/console_test.mjs`: every browser row, `viewOf`, `readDelay`, `unreachableSnapshot`, `recoveryToast` and the asset list.
- `web/recovery.mjs` (new): `readDelay`, `unreachableSnapshot`, `recoveryToast` and the copy.
- `web/app.mjs`: the unreachable overlay, the failed-read count and backoff, the toast order, the red artist line, and the Devices card kept as last shown while unreachable.
- `web/snapshot.mjs`: the blocking copy, `error`, the no-speaker and restricted lines, and `restrictedText`.
- `web/devices.mjs`: re-exports `restrictedText`; `blocked` grid state for `unprovisioned` and `auth_expired`.
- `web/diagnostics.mjs`: the read-failure banner line and the `offline` copy.
- `web/console.css`: `.track-artist.is-error`.

### Review findings

**Pass 1** (51 findings: high 0, medium 0, low 31, false 18, maybe-false 2). No `intent_gap` and no `bad_spec`.

The implementation subagent ran synchronously and could not be re-engaged, so the patches were applied directly. Six entries were patched (10 rows), all `low`:
- **Read-time status** (3 rows). `ConsoleServer::answer` ticks the poller first, so a wait that just ended never shows as `rate_limited` with `Retry-After: 0`. It has a new test, and the test was mutation-checked.
- **`retry_in_ms` wording** (2 rows). The README and the `diag_json.hpp` contract now say each entry counts down to its own next attempt, and that a pending `rate_limit` wait holds every schedule.
- **`offline` drawer copy.** It now reads "DNS or the connection to Spotify fails"; the time sync can no longer cause `offline`.
- **README Debug status line.** It now prints whatever the status is.
- **`kNoConnection` outage tests** (2 rows). Three dispatcher tests assert `offline` and a `seq` bump; mutation-checked.
- **Device and volume countdown test.** Both `POST`s are refused with `retry_after_s` 8 and `Retry-After: 8` during the wait.

During verification, before review, `SendsNothingUntilUpstreamIsReady` also gained a check that the status stays `starting` before the first time sync.

Deferred (in frontmatter `deferred`): nothing has run on a Pico 2 W against live Spotify. Medium (unverified), with the steps to check it.

Rejected (40 rows; the triage log has each reason):
- **The spec's own rules**:
  - `Retry-After` accepts only 1 to 9 digits (2 rows);
  - every unusable answer reads `spotify_unavailable`;
  - every failed read reads unreachable;
  - toast order, `Back online` first;
  - an outage outranks `starting`;
  - the 1.11 last-error rule compares with the overlay;
  - outages show at once, with no debounce.
- **Rare and costly to change**:
  - recovery after a long outage waits for the 60 s poll Backoff (`↻ Sync` is immediate);
  - no log line with a command `429`'s wait;
  - `Paused` and `—` on the stage while rate limited;
  - raw seconds in the slow-down toast;
  - no `online` listener;
  - an empty `No devices found` line before the first device list;
  - an empty device name;
  - the about-10 ms deadline window at a wait's end;
  - stalled connects read `spotify_unavailable`;
  - Wi-Fi drops with nothing in flight;
  - device cards disabled while `offline` or rate limited (story 1.8's rule);
  - `main.cpp`'s untested wiring (as in story 1.11);
  - `no_active_device` possibly rare in practice (maybe-false, low if true).
- **False (18)**:
  - the `renewal_failed` reason;
  - the unreachable locally built `kNoConnection`;
  - two of the spec's summary lines, whose Always rules match the code;
  - eleven intent-alignment divergences that the epics' story split, AD-7, AD-11, EXPERIENCE.md, UX-DR23 or the run's own workflow settle;
  - the real-browser rendering, re-run here in headless Chrome with every check passing;
  - the restart path, untouched and covered by story 1.5's tests, which passed;
  - fake-sender testing of the 10 s deadline, already covered by the transport tests;
  - the claim that the tests follow only the spec's narrower reading.

### Follow-up review recommendation

`followup_review_recommended: false`. This run started fresh (`followup_pass` is empty), so the first-pass rule applies. The pass patched 0 `high`, 0 `medium` and 6 `low` entries (10 rows), which does not meet that rule's bar.

### Verification performed

- **Host.** After the patches, `C=~/.pico-sdk/cmake/v4.3.4/bin; $C/cmake --preset host && $C/cmake --build --preset host && $C/ctest --preset host` passed all 575 tests, including `layering`, `console_http_test`, `spotify_upstream_test` and `web_console`.
- **Node.** `node --test tests/web/console_test.mjs` passed all 194 tests.
- **Firmware.** `pico2_w` and `pico2_w_debug` were relinked after deleting `picoloco.elf` and `.uf2`, and again after the patches. Both link and pass the flash-reserve and lwIP/mbedTLS checks. The Release image ends at `0x1007e6b0` and the Debug image at `0x100833f4`, both clear of `0x103FD000`.
- **Greps.**
  - `.expose()` matches only `wifi_link.cpp`, `flash_config_store.cpp`, `token_endpoint.cpp` and `bearer_header.cpp`.
  - `\bprintf\(` matches only `src/adapters/platform/usb_log.cpp`.
  - The credential and remote-URL greps find nothing.
  - `innerHTML` is assigned only `LOCK_ICON` and `DEVICE_ICONS[…]`.
  - `tools/check_layering.py` passes.
- **Matrix audit.** Every Pico and browser row has a covering test that ran and passed. The "stays `starting` before the first time sync" cell gained its assertion during verification.
- **Mutation checks.** Removing the read-time `tick` fails `AnAnswerAfterTheWaitEndedShowsThePlaybackStatusBeforeAnyLoopPass`, and removing `send_poll`'s outage report fails `PollThatCannotConnectFailsAtOnce`.
- **Headless Chrome.** During review, over the DevTools protocol, against a throwaway stub that logs every read and fails on demand:
  - the unreachable copy, with the artist line computed red (`rgb(237, 135, 150)`);
  - keys, mute, fader and cards disabled, and progress frozen;
  - reads 2.5, 5, 10, 20 and 30 s apart;
  - `Back online`, with the last error kept;
  - `spotify_unavailable`, `offline`, `auth_expired` (no Devices line), `no_active_device` and the `rate_limited` slow-down toast;
  - no overflow at 1024 px.

  The first run passed 14 of 16; both misses were wrong expectations in the script. Chrome's own retry of a reset keep-alive request explains a 0 s gap, and `Back online` correctly won after `auth_expired`. A rerun passed 5 of 5.
- **Not performed:** a run on a Pico 2 W against live Spotify (deferred).

### Residual risks

- **Hardware.** Nothing has run on a Pico 2 W against live Spotify. How real DNS, connect and TLS failures and stalls are reported, and which `Retry-After` values Spotify sends, are unverified. Medium (unverified), deferred.
- **Slow recovery after long outages.** Once the playback poll's Backoff reaches its 60 s cap, `offline` can outlast the outage by up to a minute, unless someone presses `↻ Sync`.
- **Brief red flashes.** One failed Spotify request turns the stage red until the next good poll, about 2.5 s, and then says `Back online`.
- **Coarse statuses.**
  - `spotify_unavailable` also covers answers retrying can't fix, such as `400 invalid_client`. The stage says `Retrying…` while the log's `http_400` tells George to reprovision.
  - A connect that stalls until the deadline reads `spotify_unavailable`, not `offline`.
  - `no_active_device` may rarely occur, because Spotify usually answers `204`, which reads `idle`.
- **Rate-limited stage.** It says `Paused` and freezes progress; with no track it shows `—`.
- **Untested wiring.** `main.cpp`'s time-sync retry state reaches `/api/diag` without a host test.
