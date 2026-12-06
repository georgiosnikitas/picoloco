---
title: 'Story 1.8: Find and select a playback device'
type: 'feature'
created: '2026-12-06'
status: 'done'
baseline_revision: '608bbc533e76505c3359e44b677d2e2d5ac12328'
review_loop_iteration: 0
followup_review_recommended: false
context:
  - '{project-root}/docs/implementation-artifacts/epic-1-context.md'
  - '{project-root}/docs/planning-artifacts/ux-designs/ux-picoloco-2026-11-29/EXPERIENCE.md'
warnings: [oversized]
deferred:
  - summary: >-
      The device poll and the transfer have not run on a provisioned Pico 2 W against live Spotify.
    evidence: |-
      Host tests drive the device poll and the transfer through a fake sender, the console server over loopback and the browser code on a fake DOM; the devices fixtures were written from Spotify's documentation, not captured (AD-13 asks for captured, redacted ones). The console was rendered in Chromium against a throwaway stub API. Nothing has sent `GET /v1/me/player/devices` or `PUT /v1/me/player` with `{"device_ids":["<id>"],"play":true}` to api.spotify.com with a real token, or seen Spotify's real answers.
      To settle it, run the spec's hardware check: on a provisioned Pico 2 W, with Spotify open on two devices, open `http://picoloco.local/`, check that both devices are listed, and pick the other one. Expect the music to move and start within about 3 s, the console to confirm it with `Playing on <name>`, and no `device poll failed` or `device command failed` USB lines. Capture and redact a devices reply for `tests/fixtures/spotify/` while there.
    location: >-
      src/adapters/spotify/upstream_dispatcher.cpp (send_devices, send_command); src/adapters/spotify/player_endpoint.cpp (parse_devices_reply, build_transfer_body)
    severity: high (unverified)
---

<intent-contract>

## Intent

**Problem:** The console only shows the output Spotify is already playing on. The Pico never asks Spotify which Connect devices exist and cannot move playback, and the page has no Devices card, so nobody can choose where the shared music plays.

**Approach:**
- **Core.** `Poller` also runs AD-3's device poll and merges its list with the playback poll's device into the model: the device poll supplies the list, and only the playback poll says which device is active. `CommandQueue` carries a `device` command's target ID, and `check_device` validates one.
- **HTTP adapter.** `POST /api/device?id=<id>` validates against the cache and queues a `device` command, answering `202 {"v":1,"command_id":n}` or an AD-5 error.
- **Spotify adapter.** The dispatcher sends `GET /v1/me/player/devices` and parses it, and sends a queued `device` command as `PUT /v1/me/player` with `{"device_ids":["<id>"],"play":true}`, revalidated first.
- **Browser.** A Devices card lists the devices (type icon, name, meta, LED, `N available`) with loading and empty states. Tapping an eligible card sends the transfer and shows `Connecting…`; the card turns Active only when a later snapshot shows it active.

## Boundaries & Constraints

**Always:**
- **Layering** (as in story 1.7). Core decides and adapters act: new core code includes only standard and `core/` headers; `Poller` stays the model's only writer; the console server only validates and queues; only the dispatcher sends.
- **The device poll (AD-3).**
  - `GET /v1/me/player/devices` to `Host::kApi`, with only `build_bearer_header`'s line and no body; `header_` is zeroed right after `send`.
  - It is due when the status is not `unprovisioned` or `auth_expired`, no device poll is in flight, a browser read the state in the last 60 s, and `now` has reached both its own due time and the end of any pending `Retry-After` wait. Nothing is due before the first read; then it is due at once, and `kDevicesDelayMs` (10 000) after each one settles.
  - A failed one waits `max(10 s, Backoff)` from its own `Backoff`, which a success resets. A `429` with a usable `Retry-After` waits `max(10 s, Retry-After)` and starts the same shared `Retry-After` wait that the playback poll's `429` starts.
  - The playback poll is likewise never due before that shared wait ends; nothing else about its request or cadence changes.
  - `Poller::poll_now(now)` makes both polls due at `max(now, end of the Retry-After wait)`; a poll of either kind that is in flight absorbs it for its kind.
  - When both are due, the device poll goes first. The upstream order stays renewal → held replay → commands → polls, one request at a time.
  - A first attempt that gets a `401` gets one renewal and one replay, as the playback poll does. If the renewal does not renew, the held device poll settles as failed without a line of its own.
  - A device poll never changes `status`, `track`, `progress_ms`, `age_ms`, `active_device_id`, `volume` or `retry_after_s` in the snapshot.
- **The device list** (snapshot `devices`; the AD-5 shape is unchanged).
  - A `200` whose body is an object with a `devices` array is usable. Each element that is an object and whose `id` is a JSON string of 1 to 64 decoded bytes becomes a device, in Spotify's order, until 16 are kept; `name` and `type` are decoded and cut to their capacity, and `is_restricted` and `supports_volume` count only as booleans. Other elements are skipped. Any other `200` is unusable; a `429` with a usable `Retry-After` is rate limited; anything else has failed.
  - The model's list is the last usable device-poll list, every entry inactive, merged with the last playback poll's device: the entry with the same non-empty ID is replaced by the playback poll's device, and if none matches, that device goes first and the list is cut to 16. Without a playback device (a `204`, or before the first playback poll), no device is active.
  - `seq` goes up only when the merged list changes. A failed or rate-limited device poll leaves the list alone, and authorization expiry clears it.
- **Acceptance (AD-4, AD-5).** `POST` to `uri` `/api/device` is checked in this order; the body is ignored:
  1. the `id` query parameter, read with `mg_http_get_var` into a 65-byte buffer and taken with its returned length, is missing, empty, undecodable or longer than 64 bytes → `400 BAD_REQUEST`;
  2. status `unprovisioned`, `auth_expired`, `starting` or `offline` → `503` with that code; `rate_limited` → `429 RATE_LIMITED`, with the `Retry-After` header and `retry_after_s`;
  3. no listed device has exactly that ID → `404 NO_ACTIVE_DEVICE`; the listed one is restricted → `409 RESTRICTED_DEVICE`;
  4. otherwise a `device` command for that target is queued: `202 {"v":1,"command_id":<id>}`.

  `idle`, `no_active_device`, `spotify_unavailable`, `paused` and `playing` all accept, and so does a target that is already active. Replies carry story 1.7's headers and error envelope. Other methods on `/api/device` keep today's `404`.
- **The queue.** A `device` command stores its target ID. `commands.device` prints as `{"id","kind":"device","state","error"}`, without the target. IDs, supersession, in-flight survival and the 5 s send deadline work as for transport.
- **The transfer.**
  - Before its first send, the target is revalidated against the model: no longer listed → fails `NO_ACTIVE_DEVICE` unsent, `reason=device_gone`; restricted → `RESTRICTED_DEVICE`, `reason=restricted_device`.
  - The request is `PUT /v1/me/player` to `Host::kApi`, with the header lines `Authorization: Bearer <token>\r\nContent-Type: application/json\r\n` (zeroed after `send`) and exactly the body `{"device_ids":["<id>"],"play":true}`, the ID escaped with `mg_print_esc`. A replay after a `401` sends the same request.
  - Outcomes follow story 1.7's command table: `2xx` → `done`, then `poll_now`; `404` → `NO_ACTIVE_DEVICE`; `429` → `RATE_LIMITED`; anything else → `UPSTREAM_REJECTED`; timeouts, lost connections, renewals and expiry as there. `volume` commands still fail `unsupported` (story 1.9).
- **USB.** The only new output is `picoloco: spotify device poll failed reason=<timeout|connection|http_<code>|unusable_reply>`, `picoloco: spotify device poll rate limited retry_after_s=<wait>`, and the reason `device_gone` on the existing command line. A device poll that succeeds prints nothing.
- **Browser.**
  - The Devices card follows the failure note in the Controls bay. It has the label `Devices`, a `N available` badge, the card grid and a one-line state box.
  - Before the first snapshot and while its status is `starting`, the box says `Looking for devices…`, the badge is empty and there are no cards. Otherwise, with no devices the box says `No devices found — open Spotify on your phone, computer, or speaker.` and the badge `0 available`; with N devices the box is hidden, the badge says `N available`, and N cards follow in snapshot order.
  - A card shows a type icon, the name, a meta line, and an LED or, when restricted, a lock glyph. The meta is the first that applies: `Restricted`; `Connecting…` for this console's pending target; `Active`; else the device's `type`. The LED is peach while connecting, green when active, else off.
  - Semantics: `aria-pressed` is the snapshot's `active`. A restricted card has `aria-disabled="true"` and `aria-describedby` pointing at its meta. The pending target has `aria-busy="true"`. A card is `disabled` when the status is not `idle`, `no_active_device`, `paused`, `playing` or `spotify_unavailable`, or when it is not active and has an empty `id`.
  - A tap (a click, or `Space`/`Enter` on a focused card):
    - on the active card or this console's pending target, nothing happens;
    - on a restricted card, a mauve toast says `<name> can't be controlled from here.` and nothing is sent;
    - otherwise it replaces any pending transfer, the card shows `Connecting…`, a peach toast says `Switching to <name>…`, and `POST /api/device?id=<encodeURIComponent(id)>` goes out with `cache: "no-store"`, aborted after 5 s. An accepted `202` requests a state read at once.
  - Each new snapshot settles the pending transfer, checked in this order:
    - confirmed when `commands.device` has its ID in state `done` and the target is the snapshot's active device: a green toast `Playing on <name>`;
    - failed when it has its ID in state `failed`: a red toast `Couldn't switch to <name> — <message>`;
    - superseded when `commands.device.id` is higher: cleared silently;
    - else it keeps waiting.

    A refused `POST` fails at once with the same red toast, where `<message>` is the envelope's message, else `PicoLoco didn't answer.` Ten seconds after the tap, it fails with a red toast `Couldn't switch to <name>.` Whenever the pending transfer ends, the grid renders again.
  - Which card is Active, the active-output pill and the transport keys follow the snapshot alone.
  - While the ordered list of IDs is unchanged, cards are updated in place. Otherwise the grid is rebuilt, and focus returns to the card with the previously focused ID if it is still listed. A pointer click (`event.detail > 0`) blurs the card, as for the transport keys.
- **AD-10 and secrets in `src/`** (as in story 1.7).
  - No new `expose()` call sites: the JSON header line goes through `build_bearer_header`.
  - Nothing ever prints, logs or serves a token, the `Authorization` header or an upstream body.
  - No heap, `std::string`, `std::vector`, `std::function`, exceptions or RTTI. No list-sized temporary on the stack, and new frames stay under 256 bytes.
  - The parsed device reply and the transfer body live in the dispatcher; the device-poll list and the playback device live in the poller (both static storage).
- **Local only.** The console loads nothing new from outside the Pico.

**Never:**
- Never let a browser read cause an upstream request, never send from an HTTP handler or a timer, and never have two upstream requests in flight.
- Never mark a device active from the device poll's `is_active`, from a command's `done` or from a tap.
- Never send a transfer with more than one ID, or a first attempt without revalidating its target.
- Never put a device name, type or any other snapshot text into `innerHTML`; `innerHTML` only ever receives the constant icon and lock markup.
- Never call `mg_json_get_str` or `mg_json_unescape`. Transport commands still carry no `device_id`.
- Do not change the AD-5 field set or `v`, `core::Status`, renewals, the playback poll's request, or the existing USB lines.
- Out of scope:
  - `POST /api/sync`, the hidden-tab pause and Simulator (story 1.10; Sync will call the same `poll_now`);
  - `/api/diag` and the drawer (story 1.11);
  - producing the `offline`, `spotify_unavailable`, `rate_limited` and `no_active_device` statuses, the restricted-active-device explanation and the unreachable state (story 1.12);
  - volume requests and UI (story 1.9);
  - Latte, the two-bay layout and a themed focus ring (story 1.13); the reading order, announcements beyond the toast region, and the `M` and `T` keys (story 1.14).

## I/O & Edge-Case Matrix

The Pico:

| Scenario | Input / State | Expected Output / Behavior | Error Handling |
|----------|--------------|---------------------------|----------------|
| Discovery | A browser read; the device poll due | `GET /v1/me/player/devices`; a usable reply updates `devices`, and `seq` goes up if it changed | No error expected |
| Cadence | A device poll settled at `t` | The next at `t + 10 s`; after a failure `max(10 s, Backoff)`; after a `429` `max(10 s, Retry-After)`, and the playback poll waits for the same `Retry-After` | Prints the device-poll line |
| After a command | Any command answered `2xx` | Both polls due at once, never inside a `Retry-After`: the device poll, then the playback poll | No error expected |
| Readers and blocks | No read for 60 s; `unprovisioned` or `auth_expired` | No device poll | No error expected |
| Merge | The device poll lists A and B; the playback poll reports B | `[A inactive, B active]`, B with the playback poll's fields; `active_device_id` is B | No error expected |
| Playback device unlisted | The playback poll reports C; the device poll lists A and B | `[C, A, B]` with C active; with 16 listed, the last one drops | No error expected |
| Nothing playing | The playback poll answers `204` | The device poll's list, none active | No error expected |
| Unusable entries | An `id` that is null, empty, over 64 bytes or not a string; a non-object element; more than 16 | Skipped; the first 16 usable are kept | No error expected |
| Accepted | `POST /api/device?id=<listed, not restricted>` in `idle`, `no_active_device`, `spotify_unavailable`, `paused` or `playing` | `202 {"v":1,"command_id":n}`; `commands.device` is `{id:n, kind:"device", state:"queued", error:null}`; `seq` goes up | No error expected |
| Malformed | No `id`, `id=`, a bad `%` escape, or over 64 bytes | `400 BAD_REQUEST`; nothing is queued | No error expected |
| Not ready | `starting`, `unprovisioned`, `auth_expired` or `offline`; `rate_limited` | `503` with that code; `429 RATE_LIMITED` with `Retry-After` | No error expected |
| Bad target | An ID that is not listed; a listed restricted one | `404 NO_ACTIVE_DEVICE`; `409 RESTRICTED_DEVICE` | No error expected |
| Sent | `kCommand` with a `device` command | Revalidated, then the `PUT` from Always; state `sent` | `kBusy` or `kNotTrusted`: stays queued |
| Revalidation | The target gone or restricted at dispatch | `failed` with `NO_ACTIVE_DEVICE` or `RESTRICTED_DEVICE`, never sent | Prints `reason=device_gone` or `reason=restricted_device` |
| Answered | `2xx`; `404`, `429` or another status; no reply; a `401` | As story 1.7's command outcomes; a `401` replays the same `PUT` | Story 1.7's reasons |
| Device poll 401 | The first attempt gets a `401` | One renewal, then one replay; a renewal that fails settles it as failed | The renewal prints its own line |

The browser:

| Scenario | Input / State | Expected Output / Behavior | Error Handling |
|----------|--------------|---------------------------|----------------|
| Loading | No snapshot yet, or status `starting` | The box says `Looking for devices…`; the badge is empty; no cards | No error expected |
| Empty | `devices: []` | The box says `No devices found — open Spotify on your phone, computer, or speaker.`; the badge says `0 available` | No error expected |
| Cards | N devices | N cards in order; the badge says `N available`; icon, name, meta and LED or lock as in Always | No error expected |
| Restricted tap | A restricted card | A mauve toast `<name> can't be controlled from here.`; no request; nothing marked active | No error expected |
| No-op taps | The active card; this console's pending target; a `disabled` card | Nothing sent and no toast | No error expected |
| Tap | An eligible card | `Connecting…`, `aria-busy` and a peach LED; a peach toast `Switching to <name>…`; `POST /api/device?id=<encoded id>` | No error expected |
| Accepted | A `202` with `v:1` and an integer `command_id` | A state read at once | No error expected |
| Confirmed | Its ID `done` and the target active | A green toast `Playing on <name>`; the card is Active; pending clears | No error expected |
| Done, not yet active | Its ID `done` while another device is active | Keeps waiting; the prior device stays Active | No error expected |
| Failed later | Its ID `failed` | A red toast `Couldn't switch to <name> — <message>`; the card reverts | No error expected |
| Refused | Any `POST` outcome other than an accepted `202` | The same red toast at once | `<message>` is `PicoLoco didn't answer.` without a usable envelope |
| Unconfirmed | 10 s after the tap | A red toast `Couldn't switch to <name>.`; the card reverts | No error expected |
| Superseded or replaced | A higher `commands.device.id`; a tap on another eligible card | Pending clears silently, or the new tap replaces it; a late reply to the older tap is ignored | No error expected |
| Same IDs | A snapshot with the same IDs in the same order | The same elements are updated; focus stays | No error expected |
| Changed IDs | IDs added, removed or reordered | The grid is rebuilt; focus moves to the same ID if it is still listed | No error expected |

</intent-contract>

## Code Map

**Core:**
- `src/core/playback_model.hpp` -- `Device` at :40-50, `kMaxDevices` at :27, `devices_` and `device_count_` at :84-85, `devices()` at :71. No new fields; the class comment (:16-18) gains that the list merges both polls.
- `src/core/player_reply.hpp` -- the pattern for the new `core/devices_reply.hpp`: a reply in static storage, refilled in place through `clear()`.
- `src/core/poller.{hpp,cpp}`
  - `update` and `update_text` (cpp:20-35) compare and assign in place, with no copy on the stack; `clear_device` is at cpp:38-45.
  - `poll_due` cpp:58-61, `poll_now` cpp:63-68, `poll_finished` cpp:72-92 (the pattern for `devices_finished`), `poll_failed` cpp:94-96, `authorization_expired` cpp:98-100 and `settle` cpp:106-109.
  - `store` (cpp:127-147) calls `store_device` (cpp:149-160), which keeps only the playback poll's device; it is replaced by keeping `player_device_` and merging.
  - The class comment is at hpp:12-19 and the members at hpp:74-92.
- `src/core/backoff.hpp` -- `next_delay_ms(random)` and `reset()`; the device poll gets its own instance.
- `src/core/command.{hpp,cpp}` -- `active_device` (cpp:38-43); `check_transport` (cpp:45-66) holds the status rules that `check_device` shares, except `no_active_device`; `check_transport_target` (cpp:68-76) is the rule a device target needs too.
- `src/core/command_queue.{hpp,cpp}` -- `Command` at hpp:25-32 and `enqueue` at cpp:5-15. `finished` (cpp:48-60) copies the in-flight command back only while the IDs match, so the target travels with it.
- `src/core/upstream_scheduler.hpp` -- unchanged logic. Its `poll_due` argument (:36) becomes "a poll of either kind is due", and the `Next::kPoll` comment (:20) says so.

**Spotify adapter:**
- `src/adapters/spotify/player_endpoint.{hpp,cpp}`
  - `kPlayerTarget` is at hpp:15-16. `parse_player_reply` (cpp:137-172) is the status-handling pattern: `204`, `429` with `retry_after_s`, and the `json_token(body, "$")` object check.
  - `for_each_element` (cpp:44-57) walks an array. `parse_device` (cpp:113-125) parses one device and already leaves `id` empty when it does not fit.
  - `transport_request` (cpp:174-189) keeps `nullopt` for `kDevice`; `command_reply_error` (cpp:191-202) maps the transfer's reply too.
- `src/adapters/spotify/json_text.hpp` -- `json_token`, `json_text_size`, `decode_json_text` and `retry_after_s`.
- `src/adapters/spotify/bearer_header.{hpp,cpp}` -- the capacity at hpp:15 and its `static_assert` at cpp:10-12; `build_bearer_header` (cpp:16-29) gains the extra line.
- `src/adapters/spotify/upstream_dispatcher.{hpp,cpp}`
  - The class comment is at hpp:21-34, `InFlight` at hpp:55, and the request buffers and parsed reply at hpp:86-89.
  - `poll()` is at cpp:63-90, with the `scheduler_.next` call at :70. `on_response` and `on_failure` are at cpp:92-126.
  - `send_poll` (cpp:175-200) is the pattern for `send_devices`, and `finish_poll` (cpp:282-306) for `finish_devices`. `send_command` (cpp:202-255) gains the device branch.
  - `finish_command` is at cpp:308-323, `settle_renewal` (the held kinds) at cpp:330-356 and `fail_poll` at cpp:365-368.
- `third_party/mongoose/mongoose.c` (read only)
  - `mg_http_get_var` (:4289-4309) returns at most 0 for a missing name (-4), an empty value (0), and a bad escape or a value too long for the buffer (-3).
  - `mg_url_decode` (:4316-4337) decodes `%00` into a NUL byte, so take the returned length, never `strlen`.
  - `%m` with `mg_print_esc` (:15185) quotes and escapes only `"`, `\`, `\b`, `\f`, `\n`, `\r` and `\t` (:15124-15130), so a 64-byte ID needs at most 130 bytes.

**HTTP adapter and app:**
- `src/adapters/http/console_server.{hpp,cpp}` -- the class comment at hpp:16-26. `queue_transport` (hpp:55, cpp:126-138) is the pattern for `queue_device`; routing is in `answer()` (cpp:104-124), and `reply_error` is at cpp:43-49.
- `src/adapters/http/api_error.hpp` -- headers, statuses and messages (:14-88), unchanged.
- `src/adapters/http/state_json.cpp` -- `print_device` (:88-99) and the devices loop (:128-134) already print the AD-5 shape, and `print_commands` (:77-86) already prints `commands.device`.
- `src/app/main.cpp:79-89` -- the static objects; nothing new is added.

**Tests and build:**
- `tests/CMakeLists.txt` -- `host_tests` at :13-33; `spotify_upstream_test` (:135-163) and `console_http_test` (:165-186) define `PICOLOCO_FIXTURES_DIR`; `web_console` at :261-269. New tests go into existing files, so no CMake change is needed.
- `tests/fakes/fake_upstream_sender.hpp` -- `HttpResponse(status, body, headers)` (:12-31); `last_method`, `last_target`, `last_headers` (a copy), `last_headers_view` (the caller's buffer, to check the zeroing) and `last_body`; `respond()` and `fail()` (:55-70); `result` for refusals.
- `tests/adapters/upstream_dispatcher_test.cpp`
  - `fixture()` is at :84-89 and `is_fixed_line` at :92-105.
  - `UpstreamDispatcherTest` is at :130-219: the stdout teardown at :135-148, `poll()` and `respond()` at :162-178, `send_first_poll()` at :198-204.
  - `UpstreamDispatcherHeldPollTest` starts at :756 and `UpstreamDispatcherCommandTest` at :1080, with its enqueue helper at :1092-1093.
- `tests/adapters/console_server_test.cpp`
  - `ConsoleServerTest` (:127-229) has `request(method, target, …)` (:155-163), `post()` (:165-173), `poll_with(optional<Device>, now)` (:175-187) and `speaker(active, restricted)` (:189-196).
  - `ConsoleEndToEndTest` (:470-520) has `loop()` (:486-491), `respond()` (:493-499) and `start_playing()` (:501-512).
- `tests/adapters/state_json_test.cpp` -- `print()` (:67-76) and `token_at`/`text_at` (:53-62); device tests start at :124.
- `tests/adapters/player_endpoint_test.cpp` -- `fixture()` (:27-32) and `parse()` (:48-55); `VolumeAndDeviceHaveNoRequestYet` (:318-321) changes.
- `tests/adapters/bearer_header_test.cpp` -- the builder's tests (:31-54).
- `tests/core/poller_test.cpp` -- the fixture and helpers at :24-91. The device tests at :112, :175, :201 and :216 still hold, since they run no device poll; the `poll_now` tests are at :453-500.
- `tests/core/command_test.cpp` (`device(active, restricted)` at :15-24) and `tests/core/command_queue_test.cpp` (:13-30).
- `tests/fixtures/spotify/player_playing.json:2-11` -- the device object; the new `devices_*.json` fixtures follow it, with placeholder IDs.
- `tools/check_layering.py` -- core may include only standard and `core/` headers.

**Browser:**
- `web/app.mjs`
  - `createConsole` is at :58, `el` at :60-78, `render()` at :159-174 and `showToast` at :176-183.
  - `settle()` (:207-232) and `press()` (:234-281) are the pending and late-reply token pattern to mirror.
  - `poll()` (:283-298) renders, then settles; `requestPoll()` is at :300-309; `start()` (:321) wires the keys and the pointer-click blur.
- `web/transport.mjs` -- `COMMAND_TIMEOUT_MS` (:11), `UNCONFIRMED_MS` (:15), `TRANSPORT_COPY.noAnswer`; the fetch-and-parse in `sendCommand` (:182-204) becomes `postCommand(env, url)`.
- `web/snapshot.mjs:54-58` -- `activeDevice`, the active rule.
- `web/index.html:114-115` -- the failure note and the end of `.control-stack`; the Devices card goes between them.
- `web/console.css`
  - Tokens are at :6-76 (`--mauve`, `--green`, `--peach`, `--device-active-bg`, `--device-active-shadow` and the glass tokens), and the LEDs with `pulseLed` at :514-554.
  - `.control-card` and `.card-label-row` are at :564-581. The `.hw-key` pending look (:721-729) and disabled look (:731-749) are the looks to reuse.
  - The reduced-motion block is at :811-825. No device selectors exist yet.
- `mockups/picoloco_rp2350_spotify_connect_console.html` -- port its look, not its logic.
  - CSS: `.card-sub-meta` (:808), and the grid, card, icon box, name, meta, active, transferring, hover and pressed looks, empty state and ≤350px rule (:1101-1205).
  - Markup: the Devices card (:1737-1744). Icons: `getDeviceIconSvg` (:2424-2445).
  - Its `renderDevices` (:2447-2482) puts names into `innerHTML`, and its `selectDevice` (:2570-2589) confirms after a fixed 260 ms: port neither.
- `docs/planning-artifacts/ux-designs/ux-picoloco-2026-11-29/mockups/key-states.html` -- the active and transferring cards (:1080-1138, :1094-1096, :1460-1475), and the restricted card with `aria-describedby` on its `Restricted` meta and the `.device-lock` glyph (:1286-1291, :1602-1609).
- UX rules:
  - `EXPERIENCE.md`: microcopy (:54), Device card (:68), First load (:83), No devices (:88), Restricted device (:89) and device-card semantics (:126).
  - `DESIGN.md`: device meta (:89-92), active tokens (:161-164, :206-213), the card (:313), the restricted and transferring looks (:328-329) and ≤350px (:276-278).
- `tests/web/console_test.mjs`
  - `ELEMENT_IDS` is at :34-56 and `FakeElement` at :58-129. It has no `createElement`, `children`, `append`, `replaceChildren` or `innerHTML`, and its `classList` has only `toggle` and `contains`.
  - `fakeDocument` is at :132-170. `fakeEnv` (:173-212) has per-URL reply queues, `repliesTo(url)`, and `commandRequests` (:684-686) lists the command requests.
  - `snapshot()` (:223-245) already has `devices` and `commands.device`; `started()` is at :269-277, and the timer helpers at :671-682.
  - The asset list is at :1251-1268.
- `README.md` -- the USB table (:96-98), `### Console` (:283-323), the polling paragraph (:334-353) and the API paragraphs (:365-407), which still say `commands.device` is always `null` and that a `device` command is `unsupported`.

## Tasks & Acceptance

**Execution:**
- `src/core/devices_reply.hpp` (new) -- Add `DevicesReply`: `Kind` (`kDevices`, `kRateLimited`, `kFailed`), `std::array<PlaybackModel::Device, PlaybackModel::kMaxDevices> devices`, `count`, `retry_after_s`, and `clear()`, which resets every field in place. -- The device poll's parsed reply, held by the dispatcher.
- `src/core/command.{hpp,cpp}`, `tests/core/command_test.cpp`
  - Add `find_device(model, id)`: the listed device whose ID is exactly `id`, or `nullptr` for an empty `id` or none.
  - Add `check_device(Status, const Device* target)`: the acceptance rules in Always. The not-ready and rate-limited statuses answer as for transport, every other status passes, then `check_transport_target(target)` decides.
  - Test every status; an unknown, a restricted and an active target; and `find_device` with an empty ID.

  -- AD-4's device validation, shared by the server and the dispatcher.
- `src/core/command_queue.{hpp,cpp}`, `tests/core/command_queue_test.cpp`
  - `Command` gains `FixedString<PlaybackModel::kDeviceIdCapacity> device_id`, empty for other kinds.
  - Add `enqueue_device(std::string_view device_id, std::uint64_t now_ms)`.
  - Test that the target survives `sent` and `finished`, that a newer device command supersedes a queued one and carries its own target, and that an in-flight one keeps its target.

  -- The target travels with its command.
- `src/core/poller.{hpp,cpp}`, `tests/core/poller_test.cpp`
  - Add `kDevicesDelayMs`, `devices_due(now)`, `devices_sent(now)`, `devices_finished(const DevicesReply&, now, random)`, `devices_failed(now, random)` and `devices_in_flight()`.
  - Add `enum class Due { kNone, kDevices, kPlayback }` and `next_due(now)`, which puts the device poll first.
  - `poll_due` also waits for the shared `Retry-After` wait; `poll_now` covers both kinds; `authorization_expired` clears both sources.
  - Keep the device-poll list (`discovered_`, stored with every `active` false) and the playback poll's device (`player_device_`), and rebuild `devices_` in place from them after either poll stores its part (Design Notes). `seq` goes up once per change.
  - Update the class comment.
  - Test:
    - due at the first read, then 10 s after each settle; never while in flight; stopped by the reader window and the blocked statuses;
    - failures back off with the device poll's own `Backoff`; a device poll's `429` holds both polls; `poll_now` for both kinds, absorbed by one in flight; `next_due`'s order;
    - every merge row of the Pico matrix, including 16 listed plus an unlisted playback device;
    - a device poll leaves `seq` alone when nothing changed, and never changes `last_success_ms`, `status`, `active_device_id` or `volume`; one before the first playback poll leaves the status `starting`;
    - a rate-limited or failed device poll keeps the list; authorization expiry clears it.

  -- AD-3's discovery, and the rule that the playback poll alone says which device is active.
- `src/adapters/spotify/bearer_header.{hpp,cpp}`, `tests/adapters/bearer_header_test.cpp`
  - Add `kJsonContentType = "Content-Type: application/json\r\n"` and raise `kBearerHeaderCapacity` by its size, extending the `static_assert`.
  - `build_bearer_header` gains a trailing `std::string_view extra_lines = {}`, copied after the bearer line; it returns an empty view, with the buffer zeroed, if they would not fit.
  - Test the two-line result, and the zeroed buffer for an empty token.

  -- The transfer's headers, with no new `expose()` site.
- `src/adapters/spotify/player_endpoint.{hpp,cpp}`, `tests/adapters/player_endpoint_test.cpp`, `tests/fixtures/spotify/devices_list.json`, `devices_many.json`, `devices_empty.json` (new)
  - Add `kDevicesTarget = "/v1/me/player/devices"` and `parse_devices_reply(response, DevicesReply&)`, following the rules in Always.
  - Add `kTransferTarget = "/v1/me/player"`, `TransferBody` (a 192-byte array) and `build_transfer_body(device_id, TransferBody&)`, which writes the exact body, or returns an empty view for an empty ID or one that would not fit.
  - Fixtures:
    - `devices_list.json`: an active `Computer`, a `Smartphone`, a restricted `Speaker`, a `CastAudio` with escapes in its name, an entry with `"id": null`, one with a 65-byte ID and a non-object element;
    - `devices_many.json`: 18 usable devices;
    - `devices_empty.json`: `{"devices":[]}`.
  - Test each fixture; a `200` without `devices`; a `204`; a `429` with and without `Retry-After`; a `500`; the exact body bytes; an ID holding `"` and `\`; and that a 64-byte ID of `"` characters still fits.
  - `VolumeAndDeviceHaveNoRequestYet` becomes a volume-only test.

  -- The only place the Spotify device requests are written down.
- `src/adapters/spotify/upstream_dispatcher.{hpp,cpp}`, `src/core/upstream_scheduler.hpp`, `tests/adapters/upstream_dispatcher_test.cpp`
  - Add `InFlight::kDevices`, and the members `core::DevicesReply devices_reply_` and `TransferBody transfer_body_`.
  - `poll()` passes `next_due(now) != kNone` to the scheduler. For `kPoll` it sends the device poll or the playback poll as `next_due` says, and for `kReplay` whichever kind is held.
  - Add `send_devices`, `finish_devices` and `fail_devices`, with the lines in Always. `settle_renewal` settles a held device poll through `devices_failed`, silently.
  - `send_command` gains the device branch: revalidate, `build_transfer_body`, `build_bearer_header(…, kJsonContentType)`, then the `PUT`.
  - Update the class comment, and `Next::kPoll`'s.
  - `is_fixed_line` accepts the new lines and `reason=device_gone`.
  - Test through the fake sender:
    - the device poll's request and its zeroed header; each outcome and its line; its `401` replay; a held device poll whose renewal fails;
    - the device poll going before a due playback poll;
    - the transfer's method, target, both header lines, the zeroed header and the exact body; revalidation; each outcome; a `401` replay of the same body; and a `2xx` followed by the device poll, then the playback poll.
  - Existing tests keep their assertions. Where a device poll now goes out (after the first read, after a command's `2xx`, or 10 s on), they answer it with a helper such as `answer_device_poll(now, body)`; `send_first_poll()` answers the first one itself.

  -- The only code that sends.
- `src/adapters/http/console_server.{hpp,cpp}`, `tests/adapters/console_server_test.cpp`, `tests/adapters/state_json_test.cpp`
  - Route `POST /api/device` to a new `queue_device`, which reads `id` and checks in Always's order. Update the class comment.
  - Loopback tests: every matrix row from Malformed to Bad target; the `202` body and headers; `commands.device` queued with `kind` `device` and the target stored in the queue; `GET /api/device` → `404`; nothing sent from the handler.
  - `ConsoleEndToEndTest`: `start_playing()` answers the device poll first; add the transfer AC below.
  - A `state_json` test prints a queued and a failed device command.

  -- The outermost HTTP surface.
- `src/app/main.cpp` -- Update the static-storage comment (:79-80) to name the device lists. -- The composition root stays accurate.
- `web/transport.mjs` -- Move `sendCommand`'s fetch and parsing into `postCommand(env, url)`, with the same answers and 5 s abort; `sendCommand(env, kind)` calls it. -- One POST helper for both classes.
- `web/devices.mjs` (new, pure)
  - `DEVICE_COPY`; `DEVICE_ICONS` and `LOCK_ICON`, constant SVG strings taken from the mockups.
  - `deviceIcon(type)`, case-insensitive: `computer`; `smartphone` → phone; `tv`; `avr`; `castaudio` and `castvideo` → cast; anything else → speaker.
  - `deviceUrl(id)`, `countText(n)`, `gridState(snapshot)`, `canSelect(snapshot)`, `cardView(device, snapshot, pendingDeviceId)` (meta, LED and flags), `deviceOutcomeOf(snapshot, pending)`, and the toast texts.

  -- The device rules, testable without a DOM.
- `web/app.mjs`
  - Add the Devices elements to `el`, and call `renderDevices()` from `render()`: update in place, or rebuild and restore focus.
  - Build cards with `doc.createElement` as in Design Notes, setting names and meta through `textContent`. Give each card one click listener, which looks its device up by ID in the last snapshot.
  - Add the pending transfer, with its token, 10 s timer, toasts and `requestPoll()`, and `settleDevice()` after `settle()` in `poll()`.

  -- AC 2 to 6 in the browser.
- `web/index.html` -- After the failure note, add a `<div class="control-card">` holding a `card-label-row` (`<span>Devices</span>` and `<span class="card-sub-meta" id="deviceCountBadge"></span>`), `<div class="devices-grid" id="deviceGrid"></div>` and `<p class="devices-empty-state" id="deviceState">Looking for devices…</p>`. Keep one `h1`. -- The Devices card.
- `web/console.css` -- Port the mockup's device CSS and `.card-sub-meta`, keyed to the card's attributes: `[aria-pressed="true"]` is active, `[aria-busy="true"]` connecting (peach border), and `[aria-disabled="true"]` and `:disabled` get the disabled look. Add `.device-lock` from key-states, the ≤350px rule, and `.device-card` to reduced motion. -- DESIGN.md's device card.
- `tests/web/console_test.mjs`
  - Give the fake document `createElement`, and elements `tagName`, `children`, `append`, `replaceChildren`, `innerHTML`, `id` and `type`.
  - Add `deviceCountBadge`, `deviceGrid` and `deviceState` to `ELEMENT_IDS`, and `devices.mjs` to the asset list.
  - Test every browser row of the matrix, plus: the icon for each type; the text that a restricted card's `aria-describedby` points at; `disabled` for each status and for an inactive card without an ID; a pointer click blurring a card; the transport keys unaffected by a pending transfer; and the Devices card markup in `index.html`.

  -- AC 2 to 6 under test.
- `README.md`
  - `### Console`: the Devices card, tapping a card, `Connecting…`, confirmation, the failure messages and restricted cards.
  - Known limits: a new device takes up to 10 s to appear; a device Spotify lists without an ID is left out unless it is the active one; a device whose ID changes ends a transfer unconfirmed.
  - Polling: the device poll every 10 s and after each command, before the playback poll when both are due.
  - API: `devices` (the device poll's list, with the active device from the playback poll), `POST /api/device` and its errors, and `commands.device`; only `commands.volume` stays `null`.
  - USB table: the two device-poll lines, `device_gone`, and `unsupported` now for `volume` only.

  -- User documentation.
- `docs/implementation-artifacts/sprint-status.yaml` -- At finalization, set `1-8-find-and-select-a-playback-device` to the run's final status. -- Sprint tracking, as stories 1.2 to 1.7 did.

**Acceptance Criteria:**
- Given the host preset, when `cmake --preset host`, `cmake --build --preset host` and `ctest --preset host` run, then every test passes, including `layering`, the core, Spotify and HTTP tests, and `web_console` when Node.js is on the `PATH`.
- Given the `pico2_w` preset, when the firmware is built, then it links, and the flash-reserve and lwIP checks pass.
- Given `ConsoleEndToEndTest` with a playing snapshot whose device poll listed A (active) and B, when a client sends `POST /api/device?id=<B>`, then:
  - it gets `202 {"v":1,"command_id":1}`, and the handler sends nothing upstream;
  - `/api/state` shows `commands.device` `queued`; after the next loop pass, `sent`, with `PUT /v1/me/player`, both header lines and `{"device_ids":["<B>"],"play":true}` at the fake sender;
  - after a `204` it shows `done` while A is still the active device;
  - the next passes send the device poll, then the playback poll. Once the playback poll reports B, `devices` shows B active and A inactive, and `active_device_id` is B.
- Given a console that reads the state, when 10 s pass after a device poll settles, then the dispatcher sends another; and however often `/api/state` is read in between, no read causes an upstream request.
- Given `src/` and `web/` after the change, when they are searched, then `.expose()` matches only `wifi_link.cpp`, `flash_config_store.cpp`, `token_endpoint.cpp` and `bearer_header.cpp`; `client_secret`, `mg_log_set_fn`, `mg_json_get_str`, `mg_json_unescape` and `device_id=` match nothing in `src/`; and `innerHTML` in `web/` is assigned only `DEVICE_ICONS` entries and `LOCK_ICON`.
- Given a browser opened on `web/` against a stub API, when its cards are used, then the browser rows of the matrix hold: the loading and empty states; an eligible tap going through `Connecting…` to `Playing on <name>`; an unconfirmed tap reverting with `Couldn't switch to <name>.`; a restricted tap's toast; and a focused card keeping focus across polls.
- Given the README, when a user reads it, then it explains the Devices card, selection and its confirmation, restricted devices, `POST /api/device` and its errors, the device poll and the new USB lines.

## Spec Change Log

## Review Triage Log

### 2026-12-06 — Review pass
- verdicts: 35 findings — high 0, medium 0, low 18, false 9, maybe-false 8
- findings:
  - `low` `reject` After every accepted command the device poll goes before the confirming playback poll, adding a request and a round trip, and a device poll that hangs for the 10 s upstream timeout could push confirmation past the browser's 10 s deadline — Real: `finish_command` calls `poll_now`, and `next_due` puts the device poll first. AD-3 and AC 1 require the device refresh after every command, and the order is the intent contract's ("When both are due, the device poll goes first"), so the fix edits this build's spec. A device poll hanging while the playback poll would have answered is rare.
  - `low` `reject` A failed switch leaves nothing on screen once its 2.1 s toast has gone — Real, and prescribed: UX-DR17, which story 1.8 cites, gives a failed switch a revert and a toast, and UX-DR19 keeps only persistent conditions off toasts; the card reverting is itself visible. A lasting note would edit the intent contract's Browser rules.
  - `low` `reject` A transfer that fails with `NO_ACTIVE_DEVICE` (target gone at acceptance or at dispatch, or Spotify's `404`) reads `Couldn't switch to Kitchen — Spotify has no active device.` — Real: the fixed AD-5 message is appended. It needs the device to vanish within seconds of the tap, and device-specific copy needs the error code passed through `postCommand` and a new branch, more than a direct correction.
  - `low` `reject` In `auth_expired` and `unprovisioned` the Devices card says `No devices found — open Spotify on your phone, computer, or speaker.` — Real: `gridState` treats only `starting` as loading. Both statuses are rare (first setup, a revoked token), the title already says `Spotify needs re-authorizing`, and other copy for the card is a new branch and a UX decision; story 1.12 owns blocking-state explanations.
  - `low` `reject` `/api/state` cannot say that the device list is unknown or stale: a failed first device poll shows `No devices found` for 10 s, and failing device polls keep an old list — Real but rare: a device poll must fail while the playback poll succeeds against the same host, and a stale target then fails truthfully at Spotify. Saying so needs a new AD-5 field, which the intent contract forbids.
  - `maybe-false` `reject` Duplicate device IDs are never removed, giving two cards and two active entries — It happens only if Spotify lists one ID twice, which its API does not document; a captured reply with a duplicate would settle it. If true it is cosmetic (low), so it is rejected.
  - `maybe-false` `reject` An empty device name leaves a blank card title and toasts such as `Switching to …` — Spotify documents `name` as a required string; a captured device with an empty name would settle it. If true it is cosmetic (low).
  - `low` `patch` Restoring focus after the grid is rebuilt can scroll the page back to the Devices card — Real: `focus()` scrolls an off-screen element into view. Fixed: `refocus?.button.focus({ preventScroll: true })` in `web/app.mjs`.
  - `low` `reject` Screen readers hear the meta line in each card's name (`Restricted` twice, `Active` beside `pressed`), the description only says `Restricted`, and the grid is unlabelled — Real. The semantics follow key-states.html's restricted card, which AC 6 asks for, and the Chromium accessibility tree shows `[pressed]` and the restricted card as disabled. A new naming scheme is more than a direct correction; story 1.14 owns screen-reader wording.
  - `false` `reject` A transfer whose body cannot be built is reported as `OFFLINE` with `reason=connection` — Unreachable: revalidation fails an empty ID first (`find_device` returns nullptr, so `device_gone`), listed IDs never hold control characters (decoding turns them into spaces), and a 64-byte ID always fits (the `static_assert` in `player_endpoint.cpp`).
  - `false` `reject` No transfer-specific tests cover expiry, a held transfer whose renewal fails, a superseded queued transfer, or `transport_request(kDevice)` — Expiry and renewal settling never branch on the command's kind and are tested for transport; supersession with its own target is `CommandQueueTest.ANewerDeviceCommandSupersedesAQueuedOneWithItsOwnTarget`; and the dispatcher never calls `transport_request` for a device command, so that assertion would guard nothing.
  - `low` `reject` The device list is held three times, about 6 KB more static RAM — Real. The intent contract puts the reply in the dispatcher and the list in the poller, and AD-10's gate is 400 KB; merging straight from the reply is a redesign, and nobody meets the cost.
  - `false` `reject` The README omits that `POST /api/device` is checked against a possibly stale list, and that `id` is matched case-insensitively with `+` read as a space — The README already says the Pico checks commands against its cached snapshot and polls only while a console has read the state in the last 60 s, and it tells clients to encode the ID as `encodeURIComponent()` does, which never sends a raw `+`.
  - `low` `reject` Device types show as Spotify's raw names (`CastAudio`, `AVR`), and unknown types draw a speaker — Real. The intent contract and the mockup show the type as reported; friendly labels are new copy, so the fix edits this build's spec.
  - `maybe-false` `reject` A device ID whose escapes decode lossily (control characters, lone surrogates) is kept altered, so its transfer fails — Spotify's IDs are 40-character hex; a captured ID with such escapes would settle it. If true, it is a truthful failure (low).
  - `maybe-false` `reject` The same ID listed twice gives two active entries — Grouped with the duplicate-ID row above; same root cause and note.
  - `maybe-false` `reject` An empty or non-string name gives toasts with no name — Grouped with the empty-name row above; same root cause and note.
  - `maybe-false` `reject` An empty or missing `type` leaves an inactive card's meta line blank — Spotify documents `type` as a required string; a captured device without one would settle it. If true, cosmetic (low).
  - `low` `reject` `auth_expired` and `unprovisioned` advise opening Spotify — Grouped with the `auth_expired` row above; same root cause and reasoning.
  - `maybe-false` `reject` An inactive playback device without an ID is listed as a disabled card, contrary to the README's "left out unless it is the active output" — Only if `/me/player` reports its device with `is_active: false` and no ID; such a capture would settle it. If true, it is one disabled card (low).
  - `low` `patch` Nothing shows that a device-poll replay stops counting as held: deleting `held_ = InFlight::kNone` in `send_devices`, answered or refused, passes every test — Pre-verified gap. Fixed: `UpstreamDispatcherTest.AnsweredDevicePollReplayLeavesNothingForALaterFailedRenewalToDrop` and `DevicePollReplayThatCannotConnectLeavesNothingForALaterFailedRenewalToDrop`; each fails under its mutation.
  - `low` `patch` Nothing checks that `seq` goes up when a device list only loses trailing entries: deleting the count check in `merge_devices` passes every test — Pre-verified gap. Fixed: `PollerTest.DevicePollThatDropsTrailingEntriesCountsAsOneChange` (`[a, b]` → `[a]` → `[]`), which fails under the mutation.
  - `maybe-false` `defer` Nothing has run against live Spotify on a Pico: the tests reach fakes, and the devices fixtures were written from Spotify's documentation rather than captured — True of the evidence; whether the real device list and Transfer Playback answer as assumed cannot be checked unattended. High (unverified), recorded in `deferred`; settle it with the spec's hardware check.
  - `false` `reject` The Devices card's look is never rendered by a test — It was rendered in Chromium against a stub API during this review: the active, connecting, restricted, empty and loading states, and one column without horizontal overflow at 320 px.
  - `low` `reject` Accessibility is checked on fake elements, and `Restricted` is both name and description — The Chromium accessibility tree shows the attributes as intended: the active card `[pressed]`, the restricted one disabled and described by `Restricted`. The name redundancy is grouped with the screen-reader row above.
  - `false` `reject` Space on a focused card relies on native activation that no test exercises — In Chromium, Space on a focused card started its transfer and left Play/Pause alone: `shortcutFor` returns null for Space on a focused button, so nothing prevents the native click.
  - `false` `reject` There is no Sync route or test for "or a Sync request" — No Sync request exists before story 1.10, which owns `POST /api/sync` in the epic; `poll_now`, which Sync will call, is tested to make both polls due.
  - `low` `reject` Only a `2xx` triggers the immediate refresh, so a rejected or timed-out transfer leaves a gone device listed for up to 10 s — Real. Story 1.7 settled the same rule for the playback poll (an immediate poll after a `429` would hit the rate limit), the intent contract prescribes it, and a second tap just fails again, truthfully.
  - `low` `reject` Devices without a usable ID are left out unless playing, checked only with a synthetic `"id": null` — Real and prescribed: such a device cannot be a transfer target, and the README lists it as a known limit. Listing it would need a new card state.
  - `false` `reject` `"play":true` starts playback on a transfer from paused or idle — That is the intended outcome: EXPERIENCE.md's idle copy `Pick a speaker below to start.`, the confirmation `Playing on <name>` and Flow 1 all call for it. Its live effect falls under the deferred live-run row.
  - `low` `reject` Cards are disabled in `rate_limited` and `offline`, and stay enabled while the browser cannot reach the Pico — Neither status occurs before story 1.12, and the Pico refuses both. While unreachable, a tap ends in `Couldn't switch to <name> — PicoLoco didn't answer.`, a truthful failure; the unreachable state is new client logic in story 1.12.
  - `low` `reject` Failures show only in a 2.1 s toast, and a gone target reads `— Spotify has no active device.` — Grouped with the toast-only and `NO_ACTIVE_DEVICE` wording rows above; same root causes and reasoning.
  - `low` `reject` A restricted active device gets no explanation on the main surface — Real; story 1.12 AC 4 owns it, as story 1.7's review settled.
  - `false` `reject` The diff adds a shared Retry-After wait, USB lines, README API docs and refactors that the story does not name — Each serves the story: AD-11's Retry-After holds every Spotify request, the USB lines follow the repository's convention for upstream outcomes, the README documents the new endpoint, and the refactors carry the device command.
  - `false` `reject` The status is `review`, nothing is committed and the spec is outside the diff — Finalization sets the status and commits; the spec was left out of the review diff on purpose, so that only the edge-case layer reads it.

## Design Notes

**Flow.**
1. The browser sends `POST /api/device?id=B`. `ConsoleServer` runs `check_device` and `enqueue_device`, then answers `202`.
2. On the next loop pass, `dispatcher.poll()` gets `kCommand`, revalidates B and sends the `PUT`, and the command becomes `sent`.
3. Spotify answers `204`, so the command becomes `done` and `poller.poll_now()` makes both polls due.
4. The next passes send the device poll, then the playback poll. The playback poll reports B, so B becomes the active entry.
5. The browser's next read sees `done` with B active, so the transfer is confirmed.

**Merge** (`Poller`, after either poll has stored its part):

```cpp
const Device* player = player_device_ ? &*player_device_ : nullptr;
const bool listed = player != nullptr && !player->id.empty() && discovered_lists(player->id);
std::size_t n = 0;
if (player != nullptr && !listed) changed |= update(model_.devices_[n++], *player);
for (const Device& d : discovered()) {  // stored with active == false
  if (n == PlaybackModel::kMaxDevices) break;
  changed |= update(model_.devices_[n++], listed && d.id == player->id ? *player : d);
}
// Clear the entries from n to the old count, store n, and bump seq once if anything changed.
```

**Why the playback poll alone says which device is active.** AC 3 shows a device as Active only once "a later playback snapshot reports it", and the playback poll runs four times as often as the device poll. Taking `active` from both would let a 10 s-old list contradict a fresh playback poll. So the device poll's `is_active` is stored as false, and the playback poll's device is always listed. That also keeps `active_device()`, transport validation and the browser's pill working while the device poll is late or failing.

**Why the device poll goes first.** Both polls become due at the first read after boot. Going first fills the list while the status is still `starting`, so the console goes from `Looking for devices…` straight to the cards instead of briefly claiming `No devices found`. After a command it costs one request before the confirming playback poll, which also gives Spotify, whose transfers apply asynchronously, a moment longer before the playback poll looks.

**Why `"play":true`.** Spotify's default keeps the current playback state, so a transfer from idle or paused would leave the speaker silent. The idle state tells people `Pick a speaker below to start.`, the confirmation says `Playing on <name>`, and EXPERIENCE.md's Flow 1 ends with the music coming out of the chosen speaker: selecting a device starts playback there.

**Devices without an ID.** Spotify's `id` is nullable, and a transfer needs one, so the device poll leaves such a device out. When the playback poll reports one as active, it is still listed (first, with an empty `id`), as in story 1.6, and its card is the no-op active card.

**An unknown target is `NO_ACTIVE_DEVICE`.** AD-5 has no "device not found" code, and AD-4 fails a target that is gone at dispatch "with the matching code", so an unlisted ID gets `404 NO_ACTIVE_DEVICE` at acceptance and at dispatch. The console shows its own copy for a transfer, never that message alone.

**Card markup**, built with `createElement`; it uses `<span>`s, since a button may hold only phrasing content:

```html
<button type="button" class="device-card" aria-pressed="false">
  <span class="device-icon-box" aria-hidden="true">{DEVICE_ICONS[deviceIcon(type)]}</span>
  <span class="device-info">
    <span class="device-name">Kitchen</span>
    <span class="device-meta" id="deviceMeta2">Speaker</span>
  </span>
  <span class="led led-off" aria-hidden="true"></span>
  <span class="device-lock" aria-hidden="true" hidden>{LOCK_ICON}</span>
</button>
```

**The browser's pending transfer** is `{ token, id, deviceId, name, timer }`, one per console, where `id` is the command ID, or `null` until the `202`. The late-reply token and `requestPoll()` follow `press()` in `app.mjs`. `Playing on <name>` uses the name in the confirming snapshot, and the failure toasts the name at the tap.

**Accepted limits:**
- A new device appears, and a removed one disappears, within about 10 s; the active device follows the playback poll, within about 2.5 s.
- Spotify may change a device's ID. A transfer to it then never confirms and ends with `Couldn't switch to <name>.`, even if the music moved.
- A restricted active device gets no explanation on the main surface before story 1.12.
- There is no hardware or live-Spotify run.

## Verification

**Commands:**
- `C=~/.pico-sdk/cmake/v4.3.4/bin; $C/cmake --preset host && $C/cmake --build --preset host && $C/ctest --preset host` -- expected: the build succeeds and every test passes, including `layering`, `console_http_test`, `spotify_upstream_test` and `web_console`.
- `node --test tests/web/console_test.mjs` -- expected: every test passes.
- `C=~/.pico-sdk/cmake/v4.3.4/bin; $C/cmake --preset pico2_w && $C/cmake --build --preset pico2_w` -- expected: the firmware links, and the flash-reserve and lwIP checks pass.
- `grep -rn "\.expose()" src` -- expected: matches only in `wifi_link.cpp`, `flash_config_store.cpp`, `token_endpoint.cpp` and `bearer_header.cpp`.
- `grep -rnE "client_secret|mg_log_set_fn|mg_json_get_str|mg_json_unescape|device_id=" src` -- expected: no matches.
- `grep -rnE "(src|href)=\"https?:|@import|url\(\s*['\"]?https?:" web` -- expected: no matches.
- `grep -n "innerHTML" web/*.mjs` -- expected: only assignments of `DEVICE_ICONS[…]` and `LOCK_ICON`.

**Manual checks (if no CLI):**
- Serve `web/` with a throwaway stub that answers `/api/state` and `POST /api/device`, and open it in Chromium. Expect:
  - `Looking for devices…` before the first snapshot, and `No devices found — …` with `0 available` when there are none;
  - an eligible tap: a peach `Connecting…` card and `Switching to <name>…`, then `Playing on <name>` and the mauve Active card once the stub reports `done` and the device active;
  - a stub that never confirms: `Couldn't switch to <name>.` after 10 s, with the old device still Active;
  - a restricted card: the lock glyph, `Restricted`, and its toast on a tap; the active card: nothing on a tap;
  - a focused card keeping focus across polls, and `Space` on it selecting it.
- Hardware check (deferred): on a provisioned Pico 2 W, with Spotify open on two devices, open `http://picoloco.local/` and pick the other device. The music should move within about 3 s, and the console should confirm it.

## Auto Run Result

Status: done

### Summary

The console now lists the Spotify Connect devices and moves playback to the one a person picks, showing it as active only once a later playback poll confirms it.

- **Pico, core.**
  - `Poller` runs a second poll, `GET /v1/me/player/devices`: at the first read, 10 s after each one settles, and right after any command reaches Spotify. When both polls are due, it goes first.
  - A `429` on either poll holds both. Failures back off with the device poll's own `Backoff`.
  - The model's list merges the two polls. The device poll supplies the devices, at most 16, and only the playback poll's device can be active; that device takes its entry's place, or goes first.
  - `CommandQueue` carries a device command's target ID, and `check_device` validates it.
- **Pico, Spotify adapter.**
  - The device list is parsed, skipping entries without a usable ID.
  - A device command is revalidated, then sent as `PUT /v1/me/player` with both header lines and `{"device_ids":["<id>"],"play":true}`.
  - New USB lines report device-poll failures and rate limits, and `reason=device_gone`.
- **Pico, HTTP API.** `POST /api/device?id=<id>` answers `400`, `503`, `429`, `404` or `409` in that order, or `202 {"v":1,"command_id":n}`; `commands.device` follows the command.
- **Console.**
  - A Devices card shows `Looking for devices…`, the empty state, or the cards with `N available`. Each card has a type icon, name, meta line, and an LED or lock.
  - A tap shows `Connecting…` and `Switching to <name>…`, and confirms with `Playing on <name>`. It fails with `Couldn't switch to <name> — <reason>` or, after 10 s, `Couldn't switch to <name>.`
  - A restricted card only says it can't be controlled, and the active card does nothing.
  - Cards update in place, so keyboard focus survives polls.

### Files changed

- `README.md`: the Devices card, its known limits, the device poll in the polling paragraph, the `devices` list, `POST /api/device` and `commands.device`, and the new USB lines.
- `docs/implementation-artifacts/spec-1-8-find-and-select-a-playback-device.md`: this spec.
- `docs/implementation-artifacts/sprint-status.yaml`: story 1.8 marked `done`.
- `src/adapters/http/console_server.{cpp,hpp}`: `POST /api/device` and `queue_device`.
- `src/adapters/spotify/bearer_header.{cpp,hpp}`: `kJsonContentType` and the optional extra header lines.
- `src/adapters/spotify/player_endpoint.{cpp,hpp}`: `kDevicesTarget`, `parse_devices_reply`, `kTransferTarget` and `build_transfer_body`.
- `src/adapters/spotify/upstream_dispatcher.{cpp,hpp}`: the device poll (send, finish, fail, held replay) and the transfer branch of `send_command`.
- `src/app/main.cpp`: the static-storage comment.
- `src/core/command.{cpp,hpp}`: `find_device` and `check_device`; the status rules shared with transport.
- `src/core/command_queue.{cpp,hpp}`: `Command::device_id` and `enqueue_device`.
- `src/core/devices_reply.hpp` (new): the device poll's parsed reply.
- `src/core/playback_model.hpp`: the class comment on the merged list.
- `src/core/poller.{cpp,hpp}`: the device poll's cadence, `next_due`, the shared Retry-After wait, `poll_now` for both polls, and the merge.
- `src/core/upstream_scheduler.hpp`: comments; `kPoll` covers either poll.
- `tests/adapters/bearer_header_test.cpp`: the extra header lines.
- `tests/adapters/console_server_test.cpp`: the `/api/device` rules over loopback, the status cases, and the end-to-end transfer and device-poll cadence.
- `tests/adapters/player_endpoint_test.cpp`: device-list parsing and the transfer body.
- `tests/adapters/state_json_test.cpp`: device commands printed without their target.
- `tests/adapters/upstream_dispatcher_test.cpp`:
  - the device poll, its outcomes, lines, `401` replay and held cases;
  - the transfer's request, revalidation, refusals, outcomes and replay;
  - existing tests updated for the device poll.
- `tests/core/command_queue_test.cpp` and `tests/core/command_test.cpp`: the target ID and the device rules.
- `tests/core/poller_test.cpp`: the device poll's cadence, rate limits, backoff, `poll_now` and every merge case.
- `tests/fixtures/spotify/devices_empty.json`, `devices_list.json`, `devices_many.json` (new): device-poll replies.
- `tests/web/console_test.mjs`: the fake DOM's element creation, and every browser row of the matrix.
- `web/app.mjs`: the Devices card's rendering, taps, pending transfer and settling.
- `web/console.css`: the Devices card's styles.
- `web/devices.mjs` (new): the card's rules, copy and icons.
- `web/index.html`: the Devices card.
- `web/transport.mjs`: `postCommand`, which `sendCommand` now uses.

### Review findings

**Pass 1** (35 findings: high 0, medium 0, low 18, false 9, maybe-false 8). No `intent_gap` and no `bad_spec`.

Patches applied (all `low`):
- `web/app.mjs`: focus restored after a rebuild with `preventScroll`, so a poll never scrolls the page back to the Devices card.
- `tests/adapters/upstream_dispatcher_test.cpp`: two tests showing that a device-poll replay, answered or refused, leaves nothing held for a later failed renewal to drop.
- `tests/core/poller_test.cpp`: a test that a list losing its trailing entries bumps `seq` once.
- Each new test was mutation-checked: it fails without the behaviour it guards.

Before review, step 3's matrix audit added `UpstreamDispatcherTransferTest.RefusedTransferStaysQueuedAndGoesOnceAccepted` for the Sent row's busy and not-trusted handling.

Deferred (in frontmatter `deferred`): no run on a provisioned Pico 2 W against live Spotify, with captured fixtures. High (unverified).

Rejected findings, with the reasons recorded in the triage log:
- The device poll going before the confirming playback poll after a command: AD-3 requires the refresh, and the intent contract fixes the order.
- A failed switch shown only in a toast: UX-DR17 prescribes it, and UX-DR19 covers only persistent conditions.
- `— Spotify has no active device.` for a gone target: rare, and device-specific copy needs a new branch.
- `No devices found — open Spotify…` in `auth_expired` and `unprovisioned`: rare, and story 1.12 owns blocking-state copy.
- No freshness for the device list: needs a new AD-5 field.
- Duplicate IDs, empty names and types, lossy ID escapes, an inactive ID-less playback device: maybe-false, and low if true.
- Screen-reader naming (meta in the name): follows key-states.html, and story 1.14 owns the wording.
- An unbuildable transfer body reported as `OFFLINE`: false, unreachable.
- Missing transfer tests for kind-agnostic code: false.
- The list held three times: within AD-10, and the layout is prescribed.
- README omissions: false; already covered.
- Raw device types: the spec and mockup show them as reported.
- The look, accessibility and Space never exercised in a browser: false; checked in Chromium during review.
- No Sync route: false; story 1.10.
- No immediate refresh after a rejected transfer: story 1.7's settled rule.
- ID-less devices left out: prescribed, and listed in the README.
- `"play":true`: false; intended.
- Card usability in `rate_limited`, `offline` and unreachable: statuses from story 1.12, and failures there are truthful.
- No restricted-active-device explanation: story 1.12 AC 4.
- Additions beyond the story, and the workflow state: false.

### Follow-up review recommendation

`followup_review_recommended: false`. This run started fresh (`followup_pass` is empty), so the first-pass rule applies. The pass patched 0 `high`, 0 `medium` and 3 `low` entries, which does not meet that rule's bar.

### Verification performed

- `C=~/.pico-sdk/cmake/v4.3.4/bin; $C/cmake --preset host && $C/cmake --build --preset host && $C/ctest --preset host`: 465 of 465 tests passed, including `layering`, `console_http_test`, `spotify_upstream_test` and `web_console`.
- `node --test tests/web/console_test.mjs`: 90 of 90 passed.
- `C=~/.pico-sdk/cmake/v4.3.4/bin; $C/cmake --preset pico2_w && $C/cmake --build --preset pico2_w`, relinked after deleting `picoloco.elf` and `.uf2`: the firmware linked. `check_flash_reserve` reported that the image ends at `0x10077944`, clear of the config sectors at `0x103FD000`, and the lwIP and mbedTLS link-map check passed.
- `grep -rn "\.expose()" src`: matches only in `wifi_link.cpp`, `flash_config_store.cpp`, `token_endpoint.cpp` and `bearer_header.cpp`.
- The credential grep (`client_secret|mg_log_set_fn|mg_json_get_str|mg_json_unescape|device_id=`) and the remote-URL grep in `web`: no matches. `innerHTML` in `web/*.mjs` is assigned only `LOCK_ICON` and `DEVICE_ICONS[…]`.
- Matrix audit: every Pico and browser row has a covering test that ran and passed.
- Mutation checks:
  - deleting `held_ = InFlight::kNone` in `send_devices`'s accepted branch, then its no-connection branch, each failed only its new test;
  - deleting the count check in `merge_devices` failed only its new test.
- Chromium against a throwaway stub API (`/api/state` and `POST /api/device`):
  - the Devices card renders as DESIGN.md describes: the mauve active card with a green `Active`, type icons, and the restricted card at 40% with a lock;
  - `Looking for devices…` with an empty badge before the first answer; `No devices found — …` with `0 available`;
  - a mouse tap went `Connecting…`, peach LED, `aria-busy`, `Switching to Living Room Sonos…`, then `Playing on Living Room Sonos`; the card turned Active, the pill updated, and no card kept focus;
  - with confirmation withheld, `Space` on a focused card started the transfer without touching Play/Pause. Focus survived four polls, and after 10 s `Couldn't switch to George's Phone.` appeared, with the old device still Active;
  - a restricted tap gave the mauve `Kitchen Speaker can't be controlled from here.`, with no request, `opacity: 0.4`, `not-allowed`, and a description that reads `Restricted`;
  - at 320 px the grid was one column, with no horizontal overflow.
- Not performed: the hardware check on a provisioned Pico 2 W against live Spotify (deferred).

### Residual risks

- The device poll and the transfer have not run against live Spotify on a Pico 2 W, and the devices fixtures are not captured ones. High (unverified), deferred.
- Confirmation follows the device poll after every command, so a device poll that hangs for its 10 s timeout can make a successful command look unconfirmed.
- The Devices card advises opening Spotify while authorization has expired or the Pico is unprovisioned.
- A transfer whose target vanished reads `— Spotify has no active device.`
- Raw type names, such as `CastAudio`, show on cards.
- Duplicate device IDs, if Spotify ever sent them, would show twice.
- A device whose ID changes ends a transfer unconfirmed even if the music moved; the README lists this.
