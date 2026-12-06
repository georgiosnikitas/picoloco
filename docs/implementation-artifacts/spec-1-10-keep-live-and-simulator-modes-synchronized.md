---
title: 'Story 1.10: Keep Live and Simulator modes synchronized'
type: 'feature'
created: '2026-12-06'
status: 'done'
baseline_revision: '7ad1c19f9e51dee4cd5d4260a179dcc59e9750db'
review_loop_iteration: 0
followup_review_recommended: false
context:
  - '{project-root}/docs/implementation-artifacts/epic-1-context.md'
  - '{project-root}/docs/planning-artifacts/ux-designs/ux-picoloco-2026-11-29/EXPERIENCE.md'
warnings: [oversized]
deferred:
  - summary: >-
      The console's Sync, hidden-tab pause and Live/Simulator modes, and POST /api/sync, have not run on a provisioned Pico 2 W.
    evidence: |-
      Host tests drive POST /api/sync over loopback through a real Poller and dispatcher with a fake Spotify sender; the packed-FS test serves every web file, modes.mjs and simulator.mjs included; the firmware links; and the console ran in headless Chrome against a throwaway stub API. Nothing has served this console from the Pico's packed FS to a real browser, pressed Sync against the real handler, or watched the Pico's polls pause and resume as a tab hides and returns.
      To settle it, flash a provisioned Pico 2 W and open `http://picoloco.local/`. Expect `Connected to Live Pico API` once. Change the track in the Spotify app, open Debug and press `↻ Sync`: the console should show the change within about 3 s. Hide the tab, or choose Simulator, for over a minute: the USB status line should stop following playback, since no console reads the state. Show the tab, or choose `Live Pico API`, and the live state should return within about 3 s.
    location: >-
      src/adapters/http/console_server.cpp (sync); web/app.mjs (poll, setMode, requestSync)
    severity: medium (unverified)
---

<intent-contract>

## Intent

**Problem:** The console keeps polling the Pico from a hidden tab, nobody can ask for a fresh snapshot (the Pico has no `POST /api/sync`), and there is no Simulator, Debug dock or mode switch, so FR8 and FR9 are unmet.

**Approach:**
- **Pico.** `POST /api/sync` answers `202 {"v":1}` after `Poller::poll_now()`, which already makes both polls due at once and merges into a poll of a kind already in flight.
- **Browser, reads.** Reads pause while the tab is hidden and resume at once when it is shown. `↻ Sync` waits for a read in flight, else posts `/api/sync` and reads at once.
- **Browser, modes.** A Debug dock at the bottom of the console opens a drawer with a `Live Pico API` / `Simulator` switch and `↻ Sync`. Simulator swaps the Pico for a client-side fake of the v1 API (`web/simulator.mjs`) with demo tracks and devices, so every control works against it unchanged and nothing reaches the Pico. A switch drops everything of the old mode. A `Simulator` tag beside the status label and the dock's mode pill say which mode is showing.

## Boundaries & Constraints

**Always:**
- **Layering** (as in stories 1.7 to 1.9). `Poller` stays the model's only writer and the dispatcher the only sender; the console server only marks polls due. No core logic changes: only `Poller`'s comments name Sync.
- **`POST /api/sync`** (`uri` exactly `/api/sync`; query and body ignored) calls `poller_.poll_now(clock_.now_ms())` and answers `202` with the body `{"v":1}` and `kJsonHeaders`, in every status, since AD-5 gives Sync no error.
  - `poll_now`'s rules apply unchanged: a poll of a kind in flight absorbs Sync for that kind; nothing goes before a pending `Retry-After` ends, without a read in the last 60 s, or while `unprovisioned` or `auth_expired`.
  - Sync is not a read: only `GET /api/state` calls `state_read` (AD-3). Other methods on `/api/sync` keep today's `404`.
- **Browser reads, in both modes.**
  - One read at a time; the next goes 2.5 s after the previous settles, or at once when one was requested (as today).
  - While `document.hidden` is true no read starts, requested or not, the first one included. A read already in flight finishes and renders, then schedules nothing.
  - On `visibilitychange` to visible a read goes at once, or right after the one in flight.
- **Sync** (`↻ Sync`, never disabled):
  - with a read in flight, the Sync waits for it and posts nothing; while a Sync waits, another press does nothing more;
  - otherwise the read timer is cancelled and a read starts at once that first posts `POST /api/sync` (`cache: "no-store"`, aborted after 5 s). Accepted (`202` with `v` 1): it reads `/api/state` at once. Refused or unanswered: no read, and the next one goes 2.5 s later.
  - When its read settles, after the transport, transfer and volume settling: with a snapshot, a green toast `Synced with picoloco.local` (Live) or `State refreshed` (Simulator); without, a red `Sync didn't go through — <message>`, where `<message>` is the envelope's message, else `PicoLoco didn't answer.`
- **Modes.**
  - Every load starts in Live; the mode is never stored.
  - In Live every request goes through `env.fetch`. In Simulator every request goes to the simulator created when Simulator was chosen, and `env.fetch` is never called.
  - A click on the other mode's button switches; the pressed one does nothing. A switch:
    - aborts the read or Sync post in flight, clears the read timer and drops a waiting Sync silently;
    - ends the pending transport command, the transfer and the volume change silently, with their timers (a drag ends, releasing its capture, without a send), and clears the failure note and the remembered unmute level;
    - forgets the snapshot, so the first-load state shows; renders the mode; and reads the new mode at once.
  - A reply, timer or read continuation from before a switch changes nothing.
  - The first snapshot after a mode begins, on load or on a switch, toasts mauve `Connected to Live Pico API` in Live or green `Simulator mode active` in Simulator. A failed read toasts nothing.
- **Simulator** (`web/simulator.mjs`): a fake of the Pico's v1 API that answers at once and never touches the network.
  - Demo data from the mockup: its four tracks and six devices, starting on the first track at 168000 ms, playing on `MacBook Pro M4` at volume 74.
  - `GET /api/state`: status `playing` or `paused`; `age_ms` and `retry_after_s` 0; `track` with `cover_url` `""`; `progress_ms` advancing with `now()` only while playing, the next track (wrapping) starting at a track's end; every device unrestricted with `supports_volume`; `volume` `{supported: true, percent}`; `seq` up on every change; `commands` holding the latest command of each class.
  - Commands apply at once and are recorded `done` with `error` null, IDs counting from 1, answering `202 {"v":1,"command_id":n}`:
    - play and pause set the state at the current position;
    - next starts the next track (wrapping) from 0 and plays; prev restarts the track when it is past 5 s, else starts the previous track (wrapping) from 0 and plays;
    - volume sets the level; device makes that device active and plays.
  - As the Pico: a `percent` other than 1–3 digits up to 100 → `400 BAD_REQUEST`; a missing or empty `id` → `400 BAD_REQUEST`, an unlisted one → `404 NO_ACTIVE_DEVICE`, with the Pico's envelopes and messages; `POST /api/sync` → `202 {"v":1}`; anything else → `404` without JSON.
- **Dock and drawer** (always usable):
  - At the end of `main`: the dock button (`aria-expanded`, `aria-controls`) with the bug icon, `Debug`, the mode pill and the chevron. Under it the drawer, `inert` while collapsed, holds the mode switch (`role="group"`, two buttons with `aria-pressed`) and `↻ Sync`.
  - A click on the dock toggles `aria-expanded`, the drawer's `open` class and `inert`. Pointer clicks on the dock, mode and Sync buttons blur them, as for the keys.
  - The pill reads `Live` (mauve) or `Simulator` (green). The `Simulator` tag beside the status label shows only in Simulator.
- **Secrets and AD-10** (as in story 1.9). No new `expose()` call sites; no heap, `std::string`, exceptions or RTTI in `src/`. No `innerHTML` in new browser code; the console loads nothing new from outside the Pico.

**Never:**
- Never send upstream from the Sync handler, let Sync start a second poll of a kind in flight or cut a `Retry-After` short, or count Sync as a read.
- Never call `env.fetch` while Simulator is active, let an old mode's reply, timer or read change the current mode, or show `Connected to Live Pico API` before a successful Live read.
- Never start a read while the tab is hidden, or two reads at once in a mode.
- Do not change the AD-5 fields or `v`, `core::Status`, the polls' timing, the command endpoints, or the browser's command, transfer and volume rules.
- Out of scope:
  - the dock's status pill, the drawer's status banner, `Last Payload`, `/api/diag` and the drawer's two columns (story 1.11);
  - client-side backoff, the unreachable and other blocking states, and `Back online` (story 1.12);
  - the header, Latte and a themed focus ring (story 1.13); announcements beyond the toast region and the `T` key (story 1.14).

## I/O & Edge-Case Matrix

The Pico:

| Scenario | Input / State | Expected Output / Behavior | Error Handling |
|----------|--------------|---------------------------|----------------|
| Sync | `POST /api/sync` after a read, both polls settled | `202 {"v":1}`; both polls due at once, the device poll first; nothing queued; `seq` unchanged; the handler sends nothing | No error expected |
| Merge | `POST /api/sync` while the playback poll is in flight | No request while it is in flight; once it settles the device poll goes, and the next playback poll 2.5 s after the settle | No error expected |
| Held | No read yet; a pending `Retry-After`; `auth_expired` | `202`; nothing due until a read; nothing before the wait ends; nothing ever | No error expected |
| Other methods | `GET`, `PUT /api/sync` | `404`; nothing due | No error expected |

The browser:

| Scenario | Input / State | Expected Output / Behavior | Error Handling |
|----------|--------------|---------------------------|----------------|
| Hidden | The tab is hidden; a read is due or requested | No read starts; a read in flight renders and schedules none | No error expected |
| Visible | The tab is shown again | A read at once, or right after the one in flight | No error expected |
| Sync | No read in flight | `POST /api/sync`, then `GET /api/state` in one read; the next read 2.5 s later; green `Synced with picoloco.local` | Refused or unanswered: red `Sync didn't go through — <message>`, no read |
| Sync waits | A read in flight; a Sync already waiting | No `POST`; the read's snapshot ends the Sync | A failed read: red `Sync didn't go through — PicoLoco didn't answer.` |
| First load | The console starts | `Live` pill, `Live Pico API` pressed, `Connecting…`; mauve `Connected to Live Pico API` after the first snapshot, once | A failed read: no toast |
| To Simulator | A Live read and a Live command in flight | The read aborted, the Live replies ignored; Simulator's snapshot at once, with the tag, the green pill and `Simulator mode active` | No error expected |
| Simulator use | Next, Play/Pause, a device card, the fader, `M`, Sync | Each settles as in Live, e.g. `Next: No One Knows`, `Playing on Living Room Sonos`, `State refreshed`; no `env.fetch` call | No error expected |
| Back to Live | `Live Pico API` | First-load state, a Live read at once, then `Connected to Live Pico API` | No error expected |
| Dock | Click the dock, then again | Open: `aria-expanded="true"`, `open`, not `inert`; then closed and `inert` | No error expected |

</intent-contract>

## Code Map

**Pico:**
- `src/adapters/http/console_server.{hpp,cpp}` -- the class comment (hpp:16-29). `answer()` (cpp:127-152) routes by `uri` and method before the packed-files fallback (cpp:143-149); `queue_transport` (cpp:157-167) is the reply pattern, with `kAccepted` (cpp:17) and `kJsonHeaders` (`api_error.hpp:14`). `poller_` and `clock_` are already members (hpp:66-69).
- `src/core/poller.{hpp,cpp}` -- `poll_now` (hpp:60-65, cpp:76-84) already does Sync's merge: a kind in flight absorbs it, it never goes before `retry_until_ms_`, and `reading()` and `blocked()` still gate both polls. Only the class comment (hpp:17-29) and `poll_now`'s comment change. `state_read` (hpp:47-49, cpp:53-56) is the only read marker.
- `src/adapters/spotify/upstream_dispatcher.cpp:92-131` (read only) -- `poll()` sends at most one request per pass, through the scheduler: refresh, replay, command, then the device poll before the playback poll.
- `tests/core/poller_test.cpp` (read only) -- `poll_now` is covered at :518-581 and :727-752, including `PollNowNeverGoesBeforeAPendingRetryAfter`, `APollInFlightAbsorbsPollNow` and the blocked statuses; no core test is needed.
- `tests/adapters/console_server_test.cpp`
  - The header comment (:1-4). `ConsoleServerTest` (:130-257): `post` (:170-174), `poll_with` (:181-196), `list_devices` (:209-224) and `expect_api_reply` (:227-235).
  - `StateIsTheCachedSnapshotAndOnlyMarksARead` (:321-334) and `OnlyGetReadsTheState` (:336-341) are the patterns; `ACommandOnceAuthorizationExpiredIsRefused` (:385-393) calls `authorization_expired()`.
  - `ConsoleEndToEndTest` (:885-960): `loop`, `respond`, `start_playing` (the device poll settles at 1100 and the playback poll at 1200, so the next playback poll is due at 3700 and the device poll at 11100), `answer_device_poll` and `state_at`. Targets and replies: `kPlayerTarget`, `kDevicesTarget`, `kNoDevices` (:855-859) and `fixture("player_playing.json")`.
  - `ADevicePollGoes10sAfterTheLastAndNoReadSendsAnything` (:1161-1182) already shows that reads never send upstream.

**Browser:**
- `web/app.mjs`
  - The header comment is at :1-10, the imports at :12-57 and the constants at :59-66.
  - `fetchSnapshot(env)` (:72-91) owns its controller and 5 s timer; it gains an optional cancel signal, and its existing test still calls it without one.
  - In `createConsole` (:94): `el` (:96-121), the state (:125-147, with `reading`, `readTimer` and `readSoon` at :129-131), `render()` (:215-231), `setOptionalAttribute` (:239-245) and `showToast` (:318-325).
  - What a switch ends: `clearPending` (:327-338), `clearTransfer` (:424-431), `endChange` (:547-551), `endDrag` (:718-726) and `remembered` (:146). `press` (:376-421), `tap` (:464-508) and `send` (:656-686) already ignore replies whose token is no longer current.
  - `poll()` (:762-778) renders, then settles transport, transfer and volume; `requestPoll()` is at :781-789. `start()` (:812-838) has the pointer-click blur pattern (:815-822). The boot block (:845-853) passes `window.fetch`; `document` supplies `hidden` and `visibilitychange`.
- `web/transport.mjs` -- `COMMAND_TIMEOUT_MS` (:11), `TRANSPORT_COPY.noAnswer` (:29), `messageOf` (:110-112) and `postCommand` (:188-210), the pattern for `postSync` (it needs a `command_id`, so Sync can't use it). `showsChange` and `outcomeOf` (:96-131) confirm Next and Previous by a new track or a restart more than `RESTART_MARGIN_MS` back, so the simulator's instant changes confirm.
- `web/devices.mjs` -- `deviceIcon` (:47-63) maps the simulator's `Computer`, `Smartphone`, `TV`, `CastAudio` and `Speaker`; `deviceOutcomeOf` (:136-156) confirms when the command is `done` and the target is active.
- `web/volume.mjs` -- `availableLevel` (:46) needs `playing`, `paused` or `idle`, an unrestricted active device, `supported: true` and an integer level; `volumeOutcomeOf` (:122-141).
- `web/snapshot.mjs` -- `viewOf(null)` gives the first-load copy `Connecting…` and `picoloco.local` (:5-17, :41-56).
- `web/index.html` -- the bay header (:21-30), where the tag joins the status label; the end of `rack-main-grid` before `</main>` (:165-167), where the dock goes; the toast (:169-172) stays outside `main`.
- `web/console.css` -- the header comment (:1-4); the tokens (:6-76: `--green`, `--mauve`, `--well-bg`, `--glass-control-bg`, `--glass-control-hover`, `--glass-border`, `--specular-rim`, `--well-shadow`, `--control-shadow`, `--ease-tactile`); `.bay-header` and `.playback-status` (:175-192); the `[hidden]` override pattern (`.failure-note[hidden]` :767); reduced motion (:1195-1212).
- `mockups/picoloco_rp2350_spotify_connect_console.html` (read only)
  - Dock and drawer CSS: :1206-1420; port it without `.dock-status-pill`, the banner and the 840 px two-column rule. Markup: :1750-1823, with the bug icon at :1762-1774 and the chevron at :1781-1783. Reduced motion: :1513-1528.
  - Demo tracks: :1963-2004; demo devices: :2006-2013.
  - Its mode and Sync handlers (:2639-2682) and poll loop (:2708-2777): port the copy, not the logic. Its `Connected` toast fires before any request, and its Sync starts a poll while one may be in flight.
- `tests/web/console_test.mjs`
  - The header (:1-3), the imports (:9-64), `ELEMENT_IDS` (:68-97) and `KEY_IDS`/`BUTTON_IDS` (:98-99).
  - `FakeElement` (:101-246). `fakeDocument` (:248-315): its `addEventListener` registers on the root, which `keydown()` dispatches through. `fakeEnv` (:317-355) logs every `fetch` in `requests` and answers per URL.
  - The reply helpers (:357-365, `hangs` rejects on abort), `snapshot()` (:367-389), `pendingPolls`, `nextPoll` and `started` (:400-421), and the polling tests (:531-575).
  - `flush`, `accepts`, `refuses` and `gated` (:793-806); `liveTimers`, `fire`, `commandRequests` and `toast` (:815-838).
  - The asset list (:2687-2706) and the markup tests (:2708-2823).
- `README.md` -- `### Console` (:285-425), with the polling paragraph at :402-425; `GET /api/state` (:439-456); the command API paragraphs (:458-532).
- `docs/implementation-artifacts/sprint-status.yaml:50` -- the story's key.

## Tasks & Acceptance

**Execution:**
- `src/adapters/http/console_server.{hpp,cpp}` -- In `answer()`, route `POST /api/sync` to `poller_.poll_now(clock_.now_ms())` and the `202 {"v":1}` reply, before the packed-files fallback; update the class comment. -- Sync's outermost HTTP surface.
- `src/core/poller.hpp` -- The class comment and `poll_now`'s comment name a Sync request beside a command (AD-3). -- The core stays accurate without a logic change.
- `tests/adapters/console_server_test.cpp`
  - Loopback tests for the Sync, Held (no read yet, `auth_expired`) and Other-methods rows: the `202` body and headers, both polls due, nothing queued (`commands_.revision()` 0), `seq` unchanged and nothing due without a read. `PollerTest.PollNowNeverGoesBeforeAPendingRetryAfter` already covers the `Retry-After` hold.
  - `ConsoleEndToEndTest`: the two Sync ACs below. Update the header comment.

  -- The Pico rows under test.
- `web/modes.mjs` (new, pure apart from `postSync`) -- `MODE_COPY` (the pill labels, the start toasts and the Sync toasts), `SYNC_URL`, `syncFailedText(message)`, and `postSync(env, cancel)`: `{ ok: true }` for a `202` with `v` 1, else `{ message }` as in Always; aborted after `COMMAND_TIMEOUT_MS` or when `cancel` aborts. -- The mode and Sync rules, testable without a DOM.
- `web/simulator.mjs` (new) -- `SIM_TRACKS`, `SIM_DEVICES` and `createSimulator(now)`, which returns `{ fetch(url, options) }` answering as in Always with `{ status, json() }`. -- The Simulator's fake Pico.
- `web/app.mjs`
  - `fetchSnapshot(env, cancel)` takes an optional `AbortSignal` that aborts the read.
  - In `createConsole`, keep the mode, the epoch, the simulator and the mode's request env. `poll()` follows Design Notes; add `requestSync()`, `setMode()`, `renderMode()`, the dock toggle and the `visibilitychange` handler.
  - Wire the dock, mode and Sync buttons in `start()`, and update the header comment.

  -- The browser rows of the matrix.
- `web/index.html` -- Wrap the status label with the `Simulator` tag, and add the dock and drawer at the end of `main`, as in Design Notes. Keep one `h1`. -- The surfaces FR8 puts in the drawer.
- `web/console.css`
  - Port the mockup's dock and drawer CSS without the status pill, banner, payload and two-column rules.
  - Use `.mode-btn[aria-pressed="true"]` in place of `.active` (green; mauve for `.mode-btn-live`), and add `.dock-mode-pill.live`, `.bay-status`, `.sim-tag` (a green pill) and `.sim-tag[hidden]`.
  - Add the drawer and chevron to reduced motion. Never `outline: none`.

  -- DESIGN.md's dock, drawer and Simulator look.
- `tests/web/console_test.mjs`
  - The fake DOM: the new IDs with `index.html`'s initial state, `doc.hidden`, and a helper that sets it and dispatches `visibilitychange`.
  - Every browser row of the matrix, plus: the simulator's rules through its `fetch` (the state, each command, the errors, a track's end, Previous's 5 s rule); a late Live `202` and a late Live snapshot ignored after a switch; a switch ending a pending command, transfer and volume change silently; and `postSync`'s answers.
  - The markup: the tag beside the status label, and the dock at the end of `main` with its attributes. Add `modes.mjs` and `simulator.mjs` to the asset list, and make the header say stories 1.6 to 1.10.

  -- The browser rows under test.
- `README.md` -- `### Console`: the Debug dock and drawer, Live and Simulator, Sync and its toasts, and the hidden-tab pause. The polling paragraph: Sync and hidden tabs. The API: `POST /api/sync`. -- User documentation.
- `docs/implementation-artifacts/sprint-status.yaml` -- At finalization, set `1-10-keep-live-and-simulator-modes-synchronized` to the run's final status. -- Sprint tracking, as for stories 1.2 to 1.9.

**Acceptance Criteria:**
- Given the host preset, when `cmake --preset host`, `cmake --build --preset host` and `ctest --preset host` run, then every test passes, including `layering`, `console_http_test`, and `web_console` when Node.js is on the `PATH`.
- Given the `pico2_w` preset, when the firmware is built, then it links, and the flash-reserve and lwIP checks pass.
- Given `ConsoleEndToEndTest` playing with both polls settled by 1200, when a client posts `/api/sync` at 1300, then it gets `202 {"v":1}` with the API headers and the handler sends nothing; the next loop pass sends the device poll and, once Spotify answers it, the next pass sends the playback poll, long before 3700 and 11100.
- Given `ConsoleEndToEndTest` with the playback poll in flight, when a client posts `/api/sync`, then no loop pass sends anything while it is in flight; once Spotify answers, the next pass sends the device poll, and no playback poll goes until 2.5 s after the answer.
- Given a console reading `/api/state` in `ConsoleEndToEndTest`, when no Sync or command arrives, then no read sends anything upstream (`ADevicePollGoes10sAfterTheLastAndNoReadSendsAnything` still passes).
- Given a browser opened on `web/` against a throwaway stub API that logs every request, when the console is used, then:
  - it starts in Live and toasts `Connected to Live Pico API` only after the stub's first snapshot;
  - a hidden tab stops the reads, and showing it reads at once;
  - `↻ Sync` posts `/api/sync` once, then reads;
  - Simulator shows the tag, the green pill and the demo tracks, its controls confirm, and the stub sees no request until Live is chosen again;
  - the dock opens and closes the drawer, which Tab skips while it is closed.
- Given `src/`, `web/` and `README.md` after the change, when they are searched, then `.expose()` matches only `wifi_link.cpp`, `flash_config_store.cpp`, `token_endpoint.cpp` and `bearer_header.cpp`; `client_secret`, `mg_log_set_fn`, `mg_json_get_str`, `mg_json_unescape` and `device_id=` match nothing in `src/`; `innerHTML` in `web/` is assigned only `DEVICE_ICONS` entries and `LOCK_ICON`; and no remote URL appears in `web/`.
- Given the README, when a user reads it, then it explains the Debug dock, Live and Simulator, Sync and its toasts, the hidden-tab pause and `POST /api/sync`.

## Spec Change Log

## Review Triage Log

### 2026-12-06 — Review pass
- verdicts: 32 findings — high 0, medium 2, low 18, false 9, maybe-false 3
- findings:
  - `low` `reject` A Sync pressed while a read is in flight posts no `/api/sync`, yet toasts `Synced` — Real but rare: a read is a LAN round trip of tens of milliseconds in every 2.5 s, and the Pico's own cadence still refreshes the state. It is the story's AC ("waits for the in-flight poll or requests `POST /api/sync`") and EXPERIENCE.md's "Sync waits for it instead of starting a second one", so waiting and then posting edits this build's spec.
  - `low` `reject` `Synced with picoloco.local` shows the Pico's cache before its polls finish, even when the status blocks polling — Real: the Sync's read usually returns the cache, and the toast also shows in `auth_expired`. The toast is true of the Pico (the console now shows its state), the fresh state follows on the next read about 2.5 s later, and the spec lists it as an accepted limit; re-reading until `age_ms` is fresh edits this build's spec (Always, Sync).
  - `medium` `reject` The Sync toast replaces a red transfer or volume failure (and `Connected to Live Pico API`) settled by the same read — Real: `poll()` in `web/app.mjs` shows the Sync toast after `settleTransfer()` and `settleVolume()`, and those failures have no failure note, so their reason vanishes at once when George presses Sync while one is pending. The intent contract orders the Sync toast after the settling and makes it unconditional ("with a snapshot, a green toast"), so letting a settle toast win edits this build's spec. Recorded under residual risks for a follow-up spec change.
  - `low` `reject` The hidden-tab pause lets the 10 s deadlines fail commands, transfers and volume changes that Spotify carried out — Real when the tab hides within the second or two before a confirmation. The message ("didn't confirm it") is a false negative, never a false success, and the README and the spec's accepted limits record it. Deciding on the first read after the tab is shown changes the browser's command, transfer and volume rules, which the intent contract forbids, so the fix edits this build's spec.
  - `low` `reject` Nothing shows that a Sync is in progress — A Sync is two LAN requests and normally ends with its toast within tens of milliseconds; it looks idle for longer only while the Pico doesn't answer. A busy state adds new rendering and styles, more than a direct correction, for a George-only drawer button.
  - `maybe-false` `reject` Nothing limits how often Sync can fire, which could earn a Spotify `429` — Upstream requests never overlap and Sync merges into a poll in flight, so hammering Sync can at most keep the polls back to back; whether that reaches Spotify's limit needs a live run. A minimum gap contradicts AD-3 ("both immediately after … a Sync request arrives") and the intent contract's `poll_now` per Sync, so the fix edits this build's spec; the spec lists it as an accepted limit.
  - `low` `reject` `simulator.mjs` loads on every page, adding requests against the 6-connection cap — Real: one more module of about 2 KB gzipped per load. A browser opens at most 6 connections per host, so only two clients loading at the same moment can meet the cap, as they already could with 9 files. A dynamic import adds an async switch path with its own failure handling, more than a direct correction.
  - `low` `reject` Request code is duplicated (`postSync` and `postCommand`, a fourth `messageOf`, two cancel-signal links) — Real duplication of AD-5 v1's envelope handling, but every copy agrees and has its own tests, and none can diverge until `v` changes, which would touch them all anyway. Aborting command POSTs on a switch changes nothing observable, since their tokens already drop late replies. A shared helper refactors three existing modules, more than a direct correction.
  - `false` `reject` Nothing checks that the simulator stays true to the Pico; its fetch ignores `signal` and returns no `ok` or `headers` — The console reads only `status` and `json()` (`fetchSnapshot`, `postCommand`, `postSync`), so the missing fields change nothing. The simulator answers in the same tick, so a signal has nothing to abort, and the epoch drops late answers anyway. An AD-5 `v` change would make the console reject the simulator's snapshots loudly, and the Simulator-mode console tests exercise every request the console sends.
  - `false` `reject` `sprint-status.yaml` is not in the change set — The spec schedules it for finalization, after this review, as for stories 1.2 to 1.9; the finalization commit sets it to `done`.
  - `low` `patch` A mode switch leaves the old mode's toast on screen for up to 2.1 s — Real when the new mode's first read is slow or fails, e.g. a Simulator `Next: No One Knows` over a `Connecting…` Live stage. Fixed in `web/app.mjs` `setMode()`, which now clears the toast timer and hides the toast without new text; "a switch ends a pending command, transfer and volume change silently" and "a late Sync 202 from before a switch…" now expect the old toast hidden, and both fail without the fix. The README says a switch clears the message at the bottom.
  - `low` `reject` A tab back from more than a minute hidden first shows the Pico's old cache — Real: the Pico paused its polls after 60 s without reads, so the first read on return shows its last state (progress clamped at the end if it was playing) until the next read about 2.5 s later, exactly as for a newly opened console (README). A follow-up read or a Sync on return adds new rules, which edits this build's spec.
  - `false` `reject` The hidden-tab pause is tested only in Live — The check is the first line of the mode-independent `poll()` (`if (doc.hidden) return;`), which serves both modes; there is no Simulator path to break.
  - `false` `reject` An already-aborted cancel signal is never tested in `fetchSnapshot` or `postSync` — Unreachable from the console: `poll()` passes a fresh controller's signal, and a switch during the Sync post returns at the epoch check before `fetchSnapshot` is called.
  - `low` `patch` A late transfer reply after a mode switch is not covered — Same gap as the verification-gap layer's transfer row; fixed by the test added there.
  - `false` `reject` No HTTP-level Sync test with the `unprovisioned` boot status — The handler has no status branch; `blocked()` treats `unprovisioned` and `auth_expired` alike (`src/core/poller.cpp:145-147`), `SyncOnceAuthorizationExpiredMakesNothingDue` covers the handler, and `PollerTest.PollNowKeepsTheReaderWindowAndTheBlockedStatuses` covers `poll_now` while unprovisioned.
  - `false` `reject` The end-to-end Sync test never checks that the next device poll is rescheduled to 11300 — Sync adds no device timing: `settle_devices` (+10 s) is unchanged, and `ADevicePollGoes10sAfterTheLastAndNoReadSendsAnything` and the poller tests pin it.
  - `low` `reject` The Simulator tag squeezes the output pill at narrow widths — Real: the 320 px screenshot shows `MacB…` (the pill already ellipsizes long names in Live). It happens only in Simulator on screens of 360 px or less, and letting the header wrap or the tag shrink changes the Live header's layout too and needs a visual pass across widths, more than a direct correction.
  - `low` `reject` A tab hidden during the Sync's `POST /api/sync` still sends the `GET /api/state` — Real, but it is the in-flight read finishing as the intent contract allows ("A read already in flight finishes and renders, then schedules nothing"; a Sync's read is its post and then its read), it needs the tab hidden within the ~50 ms post, and it costs one read. A hidden check after the post is a new guard with Sync bookkeeping, more than a direct correction.
  - `medium` `reject` The Sync toast replaces a transfer's or volume change's red failure toast settled by the same read — Same root cause and route as the blind hunter's Sync-toast row: the intent contract's toast order.
  - `maybe-false` `reject` Rapid `POST /api/sync` keeps the polls back to back, risking `429`s — Same root cause and route as the blind hunter's rate row.
  - `low` `reject` Claim: "Reads pause while the tab is hidden" fails when the tab hides during a Sync post — Same root cause and route as the hidden-post row above; under the spec's own definition that read is one already in flight.
  - `low` `patch` The switch's drop of a pending transfer (`transfer = null`) had no assertion that could fail — Pre-verified gap. Added "a transfer pending at a switch is dropped: its late 202 asks for no read, and back in Live its card is not Connecting…", which fails when `transfer = null` is removed from `setMode()`.
  - `low` `patch` Clearing `readSoon` on a switch was untested — Pre-verified gap. Added "a read asked for while one was in flight does not carry over a switch", which fails when `readSoon = false` is removed from `setMode()`.
  - `low` `patch` Nothing checked that choosing Simulator again starts the demo over — Pre-verified gap, filed as defer, but it is this story's code and its fix is one test. Added "choosing Simulator again starts the demo over", which fails when one simulator is reused across sessions.
  - `low` `reject` A Sync's result is not fresh, and the browser and Pico suites disagree about that read — Same root cause and route as the blind hunter's `Synced` row. The browser test's fake reply models a read, not the Pico's timing, and `postSync` handles refusals defensively for network errors and proxies, so neither suite asserts something false.
  - `low` `reject` A Sync during a read never reaches the Pico — Same root cause and route as the blind hunter's first row.
  - `false` `reject` Browser-only behaviour (visibility, `inert`, the visible tag, CSS) is checked only against a fake page — Re-run during this review in real headless Chrome against a request-logging stub: a page hidden behind another tab made no request for 5.5 s and read at once when shown; Tab skipped the closed drawer and reached its buttons once open; the tag, pills and toasts showed as specified; Simulator sent nothing; nothing overflowed at 320 px; the drawer and chevron did not animate under reduced motion. All 36 checks passed.
  - `maybe-false` `defer` "Deployed" is not tested as deployed — The packed-FS test serves every file, `modes.mjs` and `simulator.mjs` included, and the firmware links, but nothing has run the console or `POST /api/sync` on a provisioned Pico 2 W. Medium (unverified), recorded in `deferred`; the hardware check there settles it.
  - `false` `reject` The diff implements the Debug dock and drawer, story 1.11's ACs — FR8, which story 1.10 cites, keeps Simulator "available in the debug drawer", so the drawer shell with the mode switch and Sync is this story's. Story 1.11 still owns the status pill, the banner, `Last Payload`, `/api/diag` and the two columns, none of which the diff adds.
  - `false` `reject` UX-DR23's client-side backoff is left to story 1.12 — Story 1.12's ACs own it ("client retries back off, and the next successful response restores Live state with a `Back online` announcement"), and story 1.10's ACs do not mention it.
  - `low` `reject` A command pressed just before the tab hides can end unconfirmed — Same root cause and route as the blind hunter's hidden-tab deadline row.

## Design Notes

**Sync, end to end (Live).**
1. A press with no read in flight cancels the read timer, and the read starts with `POST /api/sync`.
2. The Pico runs `poll_now`: both polls are due unless one of that kind is in flight. It answers `202 {"v":1}`.
3. The read goes on with `GET /api/state`, which returns the cache, and settles: render, transport, transfer and volume settling, then the Sync's toast. The next read, 2.5 s later, shows what the Pico's polls fetched meanwhile.

**The read loop**, one per console:

```js
// epoch: bumped by every switch. reading: the read in flight's AbortController, or null.
// sync: null, or { post } — post is true when this Sync still has to post /api/sync.
async function poll() {
  readTimer = null;
  if (doc.hidden) return;                    // visibilitychange restarts it
  const mine = epoch;
  // post /api/sync first when sync?.post; then fetchSnapshot(modeEnv, reading.signal);
  // after every await: if (mine !== epoch) return;  — touching nothing
}
```

**Why Simulator is a fake API.** The console's pending and confirmation rules then run unchanged in both modes, so Simulator shows the real behaviour. And routing every request through the simulator makes "never sends to the Pico" structural rather than a check at each call site. The mockup's simulator edits its state directly, with a fixed 260 ms "confirmation" and optimistic icons, which EXPERIENCE.md says are not behaviour.

**Why an epoch.** Commands, transfers and volume sends already drop replies whose token is no longer current, and a switch ends all three. A read has no such token, so it checks the epoch after each `await`. Aborting the read only saves the request; the epoch is what keeps an old mode's reply off the screen.

**Why Sync is not a read.** AD-3 resumes polling on `/api/state` calls only. The console reads right after a Sync anyway, which keeps the reader window open.

**Stage and dock markup.** The status label and the tag, in the bay header:

```html
<span class="bay-status">
  <span class="playback-status" id="playbackStatusLabel">Paused</span>
  <span class="sim-tag" id="simulatorTag" hidden>Simulator</span>
</span>
```

After `rack-main-grid`, at the end of `main`:

```html
<section class="sys-dock-wrapper" aria-label="Debug Diagnostics">
  <button type="button" class="sys-dock-bar" id="sysDockToggleBtn" aria-expanded="false" aria-controls="telemetryDrawer">
    <span class="sys-dock-left"><svg class="sys-prompt-icon" … aria-hidden="true">…the mockup's bug paths, :1762-1774…</svg><span>Debug</span></span>
    <span class="sys-dock-right">
      <span class="dock-mode-pill live" id="dockModePill">Live</span>
      <svg class="dock-chevron" … aria-hidden="true"><polyline points="6 9 12 15 18 9"></polyline></svg>
    </span>
  </button>
  <div class="telemetry-drawer" id="telemetryDrawer" inert>
    <div class="telemetry-drawer-inner"><div class="telemetry-split"><div class="telem-pane">
      <div class="telem-controls-row">
        <div class="mode-switch-group" role="group" aria-label="Connection mode">
          <button type="button" class="mode-btn mode-btn-live" id="btnLiveMode" aria-pressed="true">Live Pico API</button>
          <button type="button" class="mode-btn" id="btnSimMode" aria-pressed="false">Simulator</button>
        </div>
        <button type="button" class="sync-btn" id="btnSyncState" title="Refresh state"><span aria-hidden="true">↻</span> Sync</button>
      </div>
    </div></div></div>
  </div>
</section>
```

**Accepted limits:**
- A command still unsettled when the tab hides is not polled, so it fails as unconfirmed if its 10 s pass while the tab is hidden.
- Sync's own read usually returns the Pico's cache from before its polls finish; the fresh state shows on the next read, about 2.5 s later. A Sync merged into a read already in flight reports that read.
- Repeated Syncs can poll Spotify back to back, one request at a time; there is no minimum gap.
- There is no hardware or live-Spotify run.

## Verification

**Commands:**
- `C=~/.pico-sdk/cmake/v4.3.4/bin; $C/cmake --preset host && $C/cmake --build --preset host && $C/ctest --preset host` -- expected: the build succeeds and every test passes, including `layering`, `console_http_test` and `web_console`.
- `node --test tests/web/console_test.mjs` -- expected: every test passes.
- `C=~/.pico-sdk/cmake/v4.3.4/bin; $C/cmake --preset pico2_w && $C/cmake --build --preset pico2_w` -- expected: the firmware links, and the flash-reserve and lwIP checks pass.
- `grep -rn "\.expose()" src` -- expected: matches only in `wifi_link.cpp`, `flash_config_store.cpp`, `token_endpoint.cpp` and `bearer_header.cpp`.
- `grep -rnE "client_secret|mg_log_set_fn|mg_json_get_str|mg_json_unescape|device_id=" src` -- expected: no matches.
- `grep -rnE "(src|href)=\"https?:|@import|url\(\s*['\"]?https?:" web` -- expected: no matches.
- `grep -n "innerHTML" web/*.mjs` -- expected: only assignments of `DEVICE_ICONS[…]` and `LOCK_ICON`.

**Manual checks (if no CLI):**
- Serve `web/` with a throwaway stub that answers `/api/state`, the command POSTs and `POST /api/sync` and logs every request, and open it in Chromium. Expect:
  - the `Live` pill, `Connecting…`, then `Connected to Live Pico API` once;
  - no request in the log while another tab is in front for more than 5 s, and a read as soon as the console's tab is back;
  - the dock opening the drawer (`aria-expanded="true"`), with Tab reaching the mode buttons and Sync only while it is open;
  - `↻ Sync`: one `POST /api/sync`, then one `GET /api/state`, and the green toast;
  - `Simulator`: the tag, the green pill, `Pneuma` by `Tool` and six devices; Next, Play/Pause, a device card, the fader and `M` confirm; the log stays silent;
  - `Live Pico API`: `Connecting…`, then the Live state and the toast;
  - at 320 px no horizontal overflow; with reduced motion, no drawer or chevron animation.

## Auto Run Result

Status: done

### Summary

Live reads now pause while the console's tab is hidden, `↻ Sync` asks the Pico to poll Spotify now, and a Simulator mode runs a pretend Pico inside the page, all behind a new Debug dock.

- **Pico.** `POST /api/sync` calls `Poller::poll_now()` and always answers `202 {"v":1}`. Both polls become due at once, a poll in flight absorbs Sync for its kind, and a `Retry-After`, the 60 s reader window and the blocked statuses still hold. It is not a read, the handler sends nothing, and other methods still get `404`. Only `Poller`'s comments change.
- **Console, reads.** No read starts while the tab is hidden; a read already in flight finishes and schedules none; showing the tab reads at once.
- **Console, Sync.** With a read in flight, Sync waits for it. Otherwise one read posts `/api/sync`, then reads at once. It ends with a green `Synced with picoloco.local` (`State refreshed` in Simulator) or a red `Sync didn't go through — <reason>`.
- **Console, modes.**
  - A Debug dock at the end of the console opens a drawer (`aria-expanded`, `inert` while closed) with `Live Pico API` / `Simulator` and `↻ Sync`.
  - Every load starts in Live and toasts `Connected to Live Pico API` after its first snapshot.
  - Simulator (`web/simulator.mjs`) fakes the v1 API with the mockup's four tracks and six outputs. Every control works against it with the usual pending and confirmation steps, and nothing reaches the Pico. A `Simulator` tag beside the status label and the dock's green pill mark it.
  - A switch drops everything of the old mode, its toast included, and an epoch keeps any late reply off the screen.

### Files changed

- `README.md`: the Debug dock, Live and Simulator, Sync and its toasts, the hidden-tab pause, Sync in the polling paragraph, and `POST /api/sync`.
- `docs/implementation-artifacts/spec-1-10-keep-live-and-simulator-modes-synchronized.md`: this spec.
- `docs/implementation-artifacts/sprint-status.yaml`: story 1.10 marked `done`.
- `src/adapters/http/console_server.{cpp,hpp}`: `POST /api/sync` and `sync()`.
- `src/core/poller.hpp`: the comments name Sync beside commands.
- `tests/adapters/console_server_test.cpp`: Sync over loopback (accepted, not a read, `auth_expired`, other methods) and two end-to-end Sync tests.
- `tests/web/console_test.mjs`: the fake DOM's new elements, `doc.hidden` and `setHidden()`; every browser row of the matrix, the simulator's rules, `postSync`, and the markup.
- `web/app.mjs`: the hidden-tab pause, Sync, the modes and their epoch, the dock toggle, and `fetchSnapshot`'s cancel signal.
- `web/console.css`: the dock, the drawer, the mode switch, Sync and the Simulator tag.
- `web/index.html`: the Simulator tag, and the dock and drawer.
- `web/modes.mjs` (new): the mode and Sync copy, and `postSync`.
- `web/simulator.mjs` (new): the in-page fake Pico.

### Review findings

**Pass 1** (32 findings: high 0, medium 2, low 18, false 9, maybe-false 3). No `intent_gap` and no `bad_spec`.

Patches applied (4 entries, all `low`), in `web/app.mjs`, its tests and the README:
- `setMode()` clears the toast timer and hides the old mode's toast, so a dropped action's message no longer lingers into the new mode; two tests now expect it hidden.
- New tests for three gaps: a transfer pending at a switch (its late `202` asks for no read, and back in Live its card isn't `Connecting…`); a read requested during a read not carrying over a switch; and choosing Simulator again starting the demo over.
- Each was mutation-checked: removing `transfer = null`, `readSoon = false` or the toast hiding, or reusing one simulator, fails exactly the intended tests.
- The implementation subagent ran in sync mode and could not be re-engaged, so the patches were applied directly.

Deferred (in frontmatter `deferred`): no run on a provisioned Pico 2 W. Medium (unverified).

Rejected findings, with the reasons recorded in the triage log:
- The Sync toast replacing a red transfer or volume failure settled by the same read (2 rows; medium): real, but the intent contract orders the Sync toast after the settling and makes it unconditional, so the fix edits this build's spec.
- A Sync during a read in flight posting nothing (2 rows): the story's AC and EXPERIENCE.md prescribe it.
- `Synced` showing the Pico's cache before its polls finish (2 rows): an accepted limit; the fix edits this build's spec.
- Deadlines running while the tab is hidden can fail commands as unconfirmed (2 rows): an accepted limit; the intent contract keeps the command rules.
- A Sync post that the tab hides during still reading (2 rows): the read in flight finishing, as the spec allows, in a ~50 ms window.
- No rate limit on Sync (2 rows; maybe-false): AD-3 and the intent contract; whether it ever reaches Spotify's limit is unverified.
- No Sync progress indicator, the simulator module loading on every page, duplicated request code, a stale first read after a long hidden spell, and the Simulator tag squeezing the output pill at 320 px: low, rare or documented, and each fix more than a direct correction.
- False (9): the simulator's fidelity, sprint status before finalization, four test-gap claims with no reachable path, browser-only behaviour (re-run in Chrome, 36/36), and the scope of the dock and of client backoff.

### Follow-up review recommendation

`followup_review_recommended: false`. This run started fresh (`followup_pass` is empty), so the first-pass rule applies. The pass patched 0 `high`, 0 `medium` and 4 `low` entries, which does not meet that rule's bar.

### Verification performed

- After the patches, `C=~/.pico-sdk/cmake/v4.3.4/bin; $C/cmake --preset host && $C/cmake --build --preset host && $C/ctest --preset host`: 511 of 511 tests passed, including `layering`, `console_http_test` (with the 6 new Sync tests), `spotify_upstream_test` and `web_console`.
- `node --test tests/web/console_test.mjs`: 157 of 157 passed.
- `C=~/.pico-sdk/cmake/v4.3.4/bin; $C/cmake --preset pico2_w && $C/cmake --build --preset pico2_w`, relinked after deleting `picoloco.elf` and `.uf2`: the firmware linked. `check_flash_reserve` reported that the image ends at `0x1007ae6c`, clear of the config sectors at `0x103FD000`, and the lwIP and mbedTLS link-map check passed.
- The greps:
  - `.expose()` matches only in `wifi_link.cpp`, `flash_config_store.cpp`, `token_endpoint.cpp` and `bearer_header.cpp`;
  - the credential grep (`client_secret|mg_log_set_fn|mg_json_get_str|mg_json_unescape|device_id=`) and the remote-URL grep in `web` find nothing;
  - `innerHTML` in `web/*.mjs` is assigned only `LOCK_ICON` and `DEVICE_ICONS[…]`.
- Matrix audit: every Pico and browser row has a covering test that ran and passed; the `Retry-After` hold is covered by `PollerTest.PollNowNeverGoesBeforeAPendingRetryAfter`, as the spec directs.
- In headless Chrome against a throwaway stub API that logs every request (36 of 36 checks):
  - the `Live` pill, and `Connected to Live Pico API` after the first snapshot;
  - no request for 5.5 s with another tab in front, and a read as soon as the tab was back;
  - Tab skipping the closed drawer, and reaching the mode buttons and Sync once it was open;
  - Sync posting once, then reading, with the green toast;
  - Simulator with the tag, the green pill, `Pneuma` by `Tool` and six outputs; Next, Play/Pause, a device card, the fader, `M` and Sync all confirming; the stub seeing no request;
  - back to Live with `Connecting…`, then the toast again;
  - no overflow at 320 px, and no drawer or chevron animation under reduced motion.
- Not performed: the hardware check on a provisioned Pico 2 W (deferred).

### Residual risks

- Nothing has run on a provisioned Pico 2 W. Medium (unverified), deferred.
- A Sync whose read also settles a failed transfer or volume change replaces that red toast with the green `Synced`, so the failure's reason isn't shown. A follow-up spec change should let a settle toast win.
- A Sync during a read in flight doesn't ask the Pico to poll, and a Sync's own read usually shows the Pico's cache; the fresh state follows within about 2.5 s.
- While the tab is hidden, an unsettled command, transfer or volume change can fail as unconfirmed after 10 s even if Spotify carried it out.
- A tab back from more than a minute hidden shows the Pico's last state for about 2.5 s.
- Repeated Syncs keep the Pico's polls back to back; whether that can reach Spotify's rate limit is unverified.
- In Simulator at 360 px or narrower, the tag leaves the output pill only a few characters.
