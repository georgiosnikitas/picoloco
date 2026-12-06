---
title: 'Story 1.9: Adjust volume and mute playback'
type: 'feature'
created: '2026-12-06'
status: 'done'
baseline_revision: '3774b9d7bb3d3b29bc6058f92fd473ce08aeadfe'
review_loop_iteration: 0
followup_review_recommended: false
context:
  - '{project-root}/docs/implementation-artifacts/epic-1-context.md'
  - '{project-root}/docs/planning-artifacts/ux-designs/ux-picoloco-2026-11-29/EXPERIENCE.md'
warnings: [oversized]
deferred:
  - summary: >-
      The volume PUT has not run on a provisioned Pico 2 W against live Spotify.
    evidence: |-
      Host tests drive the volume command through a fake sender, the console server over loopback and the browser code on a fake DOM; the console was also driven in Chrome (mouse, keyboard and emulated touch) against a throwaway stub API. Nothing has sent `PUT /v1/me/player/volume?volume_percent=<n>` to api.spotify.com with a real token, or seen how real Connect devices report their level afterwards: exactly, rounded to their own steps, or unchanged.
      To settle it, run the spec's hardware check: on a provisioned Pico 2 W playing on a device that supports volume, open `http://picoloco.local/`, drag the fader and press `M`. Expect the speaker's level to follow within about 3 s, the readout to go from peach to mauve, the toasts `Muted` and `Volume N%` for `M`, and no `volume command failed` USB lines.
    location: >-
      src/adapters/spotify/upstream_dispatcher.cpp (send_command); src/adapters/spotify/player_endpoint.cpp (build_volume_target); web/volume.mjs (volumeOutcomeOf)
    severity: high (unverified)
---

<intent-contract>

## Intent

**Problem:** The snapshot already reports the active device's volume, but nothing can change it. The Pico has no `POST /api/volume`, a queued `volume` command fails `unsupported` without reaching Spotify, and the console has no Volume card, so nobody can turn the shared music up, down or off.

**Approach:**
- **Core.** `check_volume` validates a volume command against the cached model: transport's rules, then volume support. `CommandQueue` carries a volume command's level.
- **HTTP adapter.** `POST /api/volume?percent=<0–100>` validates and queues, answering `202 {"v":1,"command_id":n}` or an AD-5 error.
- **Spotify adapter.** The dispatcher revalidates a queued volume command and sends it as `PUT /v1/me/player/volume?volume_percent=<n>`.
- **Browser.** A Volume card (readout, `M` mute key, fader, helper line) sits between the Controls and Devices cards. The fader follows the hand or keys at once and stays pending until a later snapshot confirms the level. Mute is a browser-side volume command (AD-4).

## Boundaries & Constraints

**Always:**
- **Layering** (as in stories 1.7 and 1.8). Core decides and adapters act: new core code includes only standard and `core/` headers; `Poller` stays the model's only writer; the console server only validates and queues; only the dispatcher sends.
- **Acceptance (AD-4, AD-5).** `POST` to `uri` `/api/volume` is checked in this order; the body is ignored:
  1. the `percent` query parameter, read with `mg_http_get_var` into a 4-byte buffer and taken with its returned length, is missing, empty, undecodable, longer than 3 bytes, not all ASCII digits, or above 100 → `400 BAD_REQUEST`;
  2. `check_transport`'s rules: status `unprovisioned`, `auth_expired`, `starting` or `offline` → `503` with that code; `rate_limited` → `429 RATE_LIMITED` with the `Retry-After` header and `retry_after_s`; status `no_active_device`, or no active device → `404 NO_ACTIVE_DEVICE`; a restricted active device → `409 RESTRICTED_DEVICE`;
  3. `volume.supported` false, or `volume.percent` none → `409 VOLUME_UNSUPPORTED`;
  4. otherwise a `volume` command for that level is queued: `202 {"v":1,"command_id":<id>}`.

  Replies carry story 1.7's headers and error envelope. Other methods on `/api/volume` keep today's `404`.
- **The queue.** A volume command stores its level; other kinds store 0. `commands.volume` prints `{"id","kind":"volume","state","error"}`, without the level. IDs, supersession, in-flight survival and the 5 s send deadline work as for transport.
- **The send.**
  - Before its first send, the command is revalidated against the model, and fails unsent: no active device → `NO_ACTIVE_DEVICE`, `reason=no_active_device`; restricted → `RESTRICTED_DEVICE`, `reason=restricted_device`; volume unsupported or unknown → `VOLUME_UNSUPPORTED`, `reason=volume_unsupported`.
  - The request is `PUT /v1/me/player/volume?volume_percent=<level>` to `Host::kApi`, with only `build_bearer_header`'s line (zeroed after `send`), no body and no `device_id`. A replay after a `401` sends the same request.
  - Outcomes follow story 1.7's command table: `2xx` → `done`, then `poll_now`; `404` → `NO_ACTIVE_DEVICE`; `429` → `RATE_LIMITED`; anything else → `UPSTREAM_REJECTED`; timeouts, lost connections, renewals and expiry as there. No command fails `unsupported` any more.
- **USB.** The only change is the command line's reasons: `volume_unsupported` is added and `unsupported` goes.
- **Browser — availability.** Volume is available when the snapshot's status is `playing`, `paused` or `idle`, its active device exists and is not restricted, `volume.supported` is `true` and `volume.percent` is an integer from 0 to 100. Otherwise, before the first snapshot too:
  - mute and fader are disabled, the mute key not pressed, the readout says `—`, the helper `Volume not available on this device.` shows, and the fill sits at 0;
  - the slider is `aria-disabled="true"`, out of the tab order, described by the helper, and has no `aria-valuenow` or `aria-valuetext`;
  - no send goes out: input is ignored, a waiting send is dropped, and a drag in progress ends at once, releasing the capture without a send; a change with nothing sent ends silently, and one with a send settles as usual.
- **Browser — display.** One displayed level drives the card: this console's unsettled change while it has one, else the snapshot's `volume.percent`.
  - The readout says `N%`, or `Muted` for 0. It is peach while a change is unsettled, else mauve, or red for `Muted`.
  - The fill and cap sit at N%. The slider has `aria-valuenow` N and `aria-valuetext` `N percent`, or `Muted` for 0, and is in the tab order.
  - The mute key is `aria-pressed="true"`, with a red border and the muted icon, when the level is 0. It is `aria-busy="true"` (peach border) while its own mute or unmute is unsettled.
- **Browser — input** (only while available):
  - **Drag.** A primary-button `pointerdown` on the fader captures the pointer. It, and each `pointermove` of that pointer, sets the level at once from the pointer's x across the fader, rounded and clamped to 0–100. A send goes 120 ms after the last movement. `pointerup`, `pointercancel` or `lostpointercapture` ends the drag: the capture is released, the final level is sent at once, and the fader is left unfocused. Snapshots never move the fader during a drag.
  - **Keys** on the focused fader: `ArrowLeft`/`ArrowDown` −5, `ArrowRight`/`ArrowUp` +5, `Home` 0 and `End` 100, from the displayed level and clamped. The default is prevented, the arrows never reach Previous or Next, repeats count, and the send goes 120 ms after the last key. A key that leaves the level unchanged sends nothing. With Ctrl, Cmd or Alt held, they are left to the browser.
  - **Mute.** A click on the mute key, or `m`/`M` outside form fields, without Ctrl, Cmd or Alt and not repeated (even while a button has focus): a nonzero level goes to 0, remembering that level; 0 goes to the remembered level, else 50. It is sent at once, and ignored during a drag.
  - The remembered level is the last nonzero level shown from a snapshot while no change was unsettled, or the level showing when Mute was pressed.
- **Browser — sending and settling.**
  - Each send is `POST /api/volume?percent=<n>` through `postCommand` (`cache: "no-store"`, aborted after 5 s) and replaces this console's previous send. An accepted `202` records the command ID and requests a state read at once. A change's baseline is the snapshot's level when the change began.
  - The latest send settles, by a snapshot, its reply or its 10 s deadline, only while no drag is in progress and no send is waiting. Once its `202` has given it an ID, each new snapshot checks, in this order:
    - confirmed when `commands.volume` has its ID in state `done` and the snapshot has a level (as in availability) that equals the sent level or differs from the baseline: the change ends and the card shows the snapshot's level. A mute or unmute also shows a green toast, `Muted` for 0, else `Volume N%`;
    - failed when it has its ID in state `failed`;
    - superseded when `commands.volume.id` is higher: the change ends silently;
    - else it keeps waiting.
  - A refused `POST` fails at once, and 10 s after the send without confirmation it fails with `Spotify didn't confirm it.` A failure ends the change, so the card returns to the snapshot's level, and shows a red toast `<Action> didn't go through — <message>`. `<Action>` is `Volume change`, `Mute` or `Unmute`; `<message>` is the command's or the envelope's message, else `PicoLoco didn't answer.`
  - A reply or timer of a replaced send is ignored.
- **AD-10 and secrets in `src/`** (as in story 1.8).
  - No new `expose()` call sites. Nothing prints, logs or serves a token, the `Authorization` header or an upstream body.
  - No heap, `std::string`, `std::vector`, `std::function`, exceptions or RTTI, and new frames stay under 256 bytes. The volume target lives in the dispatcher.
- **Local only.** The console loads nothing new from outside the Pico.

**Never:**
- On the Pico, never let a browser read cause an upstream request, never send upstream from an HTTP handler or a timer, and never have two upstream requests in flight.
- Never send a volume request with a `device_id`, a body or a level above 100, and never keep mute state on the Pico (AD-4).
- Never show a level as confirmed from a `202` or a `done` alone, and never show or send an invented level while volume is unavailable.
- Never assign `innerHTML` in new browser code: the mute icons are static markup.
- Never call `mg_json_get_str` or `mg_json_unescape`.
- Do not change the AD-5 field set or `v`, `core::Status`, the polls, renewals, the transfer, the transport keys' rules or the failure note.
- Out of scope:
  - `POST /api/sync`, the hidden-tab pause and Simulator (story 1.10); `/api/diag` and the drawer (story 1.11);
  - producing the `offline`, `spotify_unavailable`, `rate_limited` and `no_active_device` statuses, and the restricted-active-device explanation (story 1.12);
  - Latte, the two-bay layout and a themed focus ring (story 1.13); the reading-order audit, announcements beyond the toast region and the `T` key (story 1.14).

## I/O & Edge-Case Matrix

The Pico:

| Scenario | Input / State | Expected Output / Behavior | Error Handling |
|----------|--------------|---------------------------|----------------|
| Accepted | `POST /api/volume?percent=30`, playing on an active, unrestricted device with a known volume | `202 {"v":1,"command_id":n}`; `commands.volume` is `{id:n, kind:"volume", state:"queued", error:null}`; the queue holds 30; `seq` goes up | No error expected |
| Edges | `percent=0`, `100`, `007`, `%33%30` | Accepted as 0, 100, 7 and 30 | No error expected |
| Malformed | No `percent`, `percent=`, `-1`, `+5`, `5.0`, `abc`, `101`, `999`, `0100`, a bad `%` escape | `400 BAD_REQUEST`; nothing is queued | No error expected |
| Not ready | `starting`, `unprovisioned`, `auth_expired` or `offline`; `rate_limited` | `503` with that code; `429 RATE_LIMITED` with `Retry-After` | No error expected |
| No target | Status `no_active_device`, or no active device; a restricted active device | `404 NO_ACTIVE_DEVICE`; `409 RESTRICTED_DEVICE` | No error expected |
| Unsupported | `supports_volume` false; `volume_percent` null | `409 VOLUME_UNSUPPORTED` | No error expected |
| Sent | `kCommand` with a volume command for 30 | Revalidated, then `PUT /v1/me/player/volume?volume_percent=30` with the bearer line only and no body; state `sent` | `kBusy` or `kNotTrusted`: stays queued |
| Revalidation | At dispatch: no active device; restricted; unsupported or unknown volume | `failed` with `NO_ACTIVE_DEVICE`, `RESTRICTED_DEVICE` or `VOLUME_UNSUPPORTED`, never sent | Prints `reason=no_active_device`, `restricted_device` or `volume_unsupported` |
| Answered | `2xx`; `404`, `429` or another status; no reply; a `401` | As story 1.7's command outcomes; a `2xx` makes both polls due, and a `401` replays the same `PUT` | Story 1.7's reasons |
| Latest wins | A second volume command while the first is queued; while it is in flight | The first is superseded unsent; an in-flight one finishes, then the second goes | No error expected |

The browser:

| Scenario | Input / State | Expected Output / Behavior | Error Handling |
|----------|--------------|---------------------------|----------------|
| Unavailable | No snapshot; a status other than `playing`, `paused` or `idle`; no active device; a restricted active device; `supported: false`; `percent: null` | Mute and fader disabled; readout `—`; helper shown; fill 0; slider `aria-disabled="true"`, `tabindex="-1"`, no value attributes | Input ignored; nothing sent |
| Level | Available, `percent: 74` | Readout `74%` (mauve); fill 74%; `aria-valuenow="74"`, `aria-valuetext="74 percent"`, `tabindex="0"`; mute enabled, not pressed; helper hidden | No error expected |
| Muted | Available, `percent: 0` | Readout `Muted` (red); `aria-valuetext="Muted"`; mute `aria-pressed="true"` with the muted icon | No error expected |
| Drag | `pointerdown` at 70 %, moves, release at 30 % | The capture is taken and released; fader and peach readout follow at once; a send 120 ms after a pause; `percent=30` at release; the fader ends unfocused | A non-primary button does nothing |
| Drag vs poll | A snapshot with another level during the drag | The fader stays under the pointer | No error expected |
| Keys | Focused fader at 50: Right, Up, Left, Down, Home, End | 55, 60, 55, 50, 0 and 100 at once, the default prevented, no Next or Previous; one send 120 ms after the last key | At 100, Right sends nothing |
| Mute | Level 40: a click on Mute, or `M` | Readout `Muted` (peach), mute `aria-busy`; `percent=0` at once | `M` with a modifier, repeated or in a form field does nothing |
| Unmute | Level 0 after muting from 40; level 0 with nothing remembered | `percent=40`; `percent=50` | No error expected |
| Confirmed | Its ID `done` with the sent level, or with a level other than the baseline | The card shows the snapshot's level; after a mute or unmute, a green toast `Muted` or `Volume N%` | No error expected |
| Done, unchanged | Its ID `done` while the level is still the baseline | Keeps waiting, peach | Fails after 10 s |
| Failed | Its ID `failed`; a refused `POST`; 10 s without confirmation | The card returns to the snapshot's level; red toast `Volume change didn't go through — <message>`, or `Mute`/`Unmute` | `PicoLoco didn't answer.` without a usable envelope; `Spotify didn't confirm it.` after 10 s |
| Superseded | A higher `commands.volume.id` | The change ends silently; the card shows the snapshot | No error expected |
| Ignored outcomes | A refusal, snapshot or timeout during a drag, while a send waits, or for a replaced send | Nothing changes; the later send decides | No error expected |
| Elsewhere | No change unsettled; a snapshot with a new level | The card follows it; a nonzero level is remembered | No error expected |

</intent-contract>

## Code Map

**Core:**
- `src/core/command.{hpp,cpp}` -- `check_transport` (hpp:161, cpp:69-75) and `check_transport_target` (hpp:163-165, cpp:77-85) are the rules `check_volume` builds on; `check_device` (hpp:171-177, cpp:97-100) is the pattern for a new public check. `ApiError::kVolumeUnsupported` already exists (hpp:54).
- `src/core/command_queue.{hpp,cpp}` -- the class comment (hpp:15-22); `Command` (hpp:29-38), whose `device_id` (:36-37) the level joins; `enqueue_device` (hpp:56-57, cpp:21-27) is the pattern for `enqueue_volume`. `finished` (cpp:60-72) copies the in-flight command back only while the IDs match, so the level travels with it.
- `src/core/playback_model.hpp` -- `Volume` (:54-60) and `volume()` (:72); unchanged. `src/core/poller.cpp:205-207` takes the volume from the playback poll's device; unchanged.

**Spotify adapter:**
- `src/adapters/spotify/player_endpoint.{hpp,cpp}`
  - `TransportRequest` and `transport_request` (hpp:50-60, cpp:226-241): volume keeps `nullopt`, and the comment points at the new builder.
  - `kTransferTarget`, `TransferBody` and `build_transfer_body` (hpp:62-75, cpp:243-260), with its capacity `static_assert` (cpp:34-37), are the pattern for `VolumeTarget` and `build_volume_target`.
  - `command_reply_error` (hpp:77-80, cpp:262-274) maps a volume reply as any other; unchanged.
- `src/adapters/spotify/upstream_dispatcher.{hpp,cpp}`
  - The class comment is at hpp:23-38, and `transfer_body_` at hpp:95-96, where `volume_target_` joins it.
  - `send_command` (cpp:251-313): the request choice and the `unsupported` branch (:264-271), revalidation and its reasons (:272-282), and the body and header build (:284-292).
  - `print_command_failed` (cpp:42-47) prints every command's line.

**HTTP adapter and app:**
- `src/adapters/http/console_server.{hpp,cpp}` -- the class comment (hpp:16-28). `queue_device` (hpp:57, cpp:144-167) is the pattern for `queue_volume`: `mg_http_get_var` with its returned length, `reply_error` (cpp:45-51) and the `202` reply. Routing is in `answer()` (cpp:105-130).
- `src/adapters/http/api_error.hpp` -- `VOLUME_UNSUPPORTED` already answers `409` (:43-45) with `Spotify can't set this device's volume.` (:70-71); unchanged.
- `src/adapters/http/state_json.cpp:77-86` -- `print_commands` already prints `commands.volume`; unchanged.
- `src/app/main.cpp:79-81` -- the static-storage comment.
- `third_party/mongoose/mongoose.c` (read only) -- `mg_http_get_var` (:4289-4309) returns at most 0 for a missing, empty, undecodable or over-long value; `mg_url_decode` (:4316) reads `+` as a space.

**Tests and build:**
- `tests/core/command_test.cpp` -- `device(active, restricted)` (:20-27); the transport status tests (:78-111) and device status tests (:185-214) are the pattern.
- `tests/core/command_queue_test.cpp` -- the fixture (:16-31); the device-target tests (:220-274) are the pattern.
- `tests/adapters/player_endpoint_test.cpp` -- `PlayerCommandTest.VolumeHasNoRequestYet` (:323-325) changes; the transfer-body tests start at :478.
- `tests/adapters/upstream_dispatcher_test.cpp`
  - `command_failed` (:100-103) and `is_fixed_line` (:107-123).
  - `UpstreamDispatcherCommandTest` (:1120-1184): `start_playing` (volume 59 on a device that supports volume), `enqueue`, `latest`, `expect_sent` (bearer line only, empty body, no `device_id`, header zeroed), `hold_command` and `expect_no_replay`.
  - `RenewalThenReplayThenCommandsOldestFirstThenThePoll` (:1286-1322) expects the volume command to fail `unsupported` (:1309), and `VolumeCommandsFailWithoutBeingSent` (:1325-1332): both change.
  - `UpstreamDispatcherTransferTest` (:2024-2063) is the pattern for a volume fixture.
- `tests/adapters/console_server_test.cpp`
  - `ConsoleServerTest` (:130-254): `post` (:170-174), `poll_with(device, now)` (:178-190), which sets no `volume_percent`, and `speaker(active, restricted)` (:192-199), which sets no `supports_volume`. The constructor takes a boot status.
  - The device acceptance tests (:500-596), `ConsoleDeviceStatusTest` (:598-649) and `IdlePausedAndPlayingAcceptDeviceCommands` (:651) are the pattern.
  - `ConsoleEndToEndTest` (:695-760): `loop`, `respond`, `start_playing` (volume 59) and `answer_device_poll`.
- `tests/adapters/state_json_test.cpp` -- `CommandsShowTheLatestOfEachClassAndItsState` (:234-255).
- `tests/fixtures/spotify/player_playing.json:2-11` -- the device with `supports_volume: true` and `volume_percent: 59`; `player_null_volume_and_id.json` has a null volume.
- `tests/CMakeLists.txt` -- new tests go into existing files, so no CMake change is needed.
- `tools/check_layering.py` -- core may include only standard and `core/` headers.

**Browser:**
- `web/app.mjs`
  - The header comment is at :1-7, the imports at :9-41, `el` at :78-99 and the state at :101-117.
  - `render()` is at :185-199 and `showToast` at :286-293. `press()` (:344) and `tap()` (:432) are the token and late-reply pattern.
  - `poll()` (:479-495) renders, then settles; `requestPoll()` is at :497; `onKeydown` (:508-516) and `start()` (:518-531) wire the keys.
- `web/transport.mjs` -- `COMMAND_TIMEOUT_MS` (:11), `UNCONFIRMED_MS` (:15), `TRANSPORT_COPY` (:24-32, with `unconfirmed` and `noAnswer`), `messageOf` (:110), `shortcutFor` (:158-178) and `postCommand` (:182-207).
- `web/snapshot.mjs:54-58` -- `activeDevice`. `web/devices.mjs` -- the pattern for a pure rules module.
- `web/index.html:114-122` -- the failure note and the Devices card; the Volume card goes between them.
- `web/console.css`
  - Tokens are at :6-76 and the global `box-sizing: border-box` at :86.
  - `.card-label-row` is at :572; the `.hw-key` pending (:727-735) and disabled (:737-755) looks are the ones to mirror; reduced motion is at :965-981. Nothing sets `outline: none`.
- `mockups/picoloco_rp2350_spotify_connect_console.html` -- port its look, not its logic.
  - Volume CSS: :946-1099. Markup: :1694-1734. Muted icon: :2413-2425.
  - Its `setVolume` and `toggleMute` (:2539-2568) confirm optimistically, and its poll overwrites under a 1.2 s lock (:2741-2749): port neither.
- `docs/planning-artifacts/ux-designs/ux-picoloco-2026-11-29/mockups/key-states.html` -- the disabled Volume card (:1531-1554) and its CSS (:1234-1300: focus, disabled, `.fader-housing.is-disabled`, `.vol-helper`).
- UX rules: `EXPERIENCE.md` Volume fader and Mute (:65-66), Volume unavailable (:90), shortcuts (:106-112), labels (:120-126) and 44 px targets (:133); `DESIGN.md` volume (:312), pending (:325) and disabled (:327).
- `tests/web/console_test.mjs`
  - `ELEMENT_IDS` is at :52-75 and `KEY_IDS` at :77. `FakeElement` (:79-196) has no pointer capture and no `getBoundingClientRect`.
  - `fakeDocument` (:199-244) dispatches `keydown` at the root and keeps `activeElement`; `fakeEnv` is at :246-293.
  - `snapshot()` (:296-318) has volume 59, supported, and `commands.volume` null; `started` is at :342.
  - `flush` (:722), `accepts` and `refuses` (:724-727), `liveTimers` and `fire` (:744-755), `commandRequests` (:757) and `toast` (:765).
  - The asset list is at :1826-1843, and the markup tests at :1845-1887.
- `README.md` -- the USB command row (:100), `### Console` (:285-401), the state paragraph (:403-421, with "`commands.volume` is always `null`" at :417), the transport API paragraph (:423-451) and the device API paragraph (:453-472).

## Tasks & Acceptance

**Execution:**
- `src/core/command.{hpp,cpp}`, `tests/core/command_test.cpp`
  - Add `check_volume_target(const Device* active, const PlaybackModel::Volume& volume)`: `check_transport_target(active)`, then `VOLUME_UNSUPPORTED` unless `volume.supported` and `volume.percent` are set.
  - Add `check_volume(Status, const Device* active, const PlaybackModel::Volume&)`: `check_transport`'s rules, then `check_volume_target`.
  - Test every status; no active device, a restricted one, `supported` false and an unknown level; and an accepted one.

  -- AD-4's volume validation, shared by the server and the dispatcher.
- `src/core/command_queue.{hpp,cpp}`, `tests/core/command_queue_test.cpp` -- `Command` gains `std::uint8_t volume_percent`, 0 for other kinds; add `enqueue_volume(std::uint8_t percent, std::uint64_t now_ms)` and update the class comment. Test that the level survives `sent` and `finished`, that a newer volume command supersedes a queued one and carries its own level, and that an in-flight one keeps its level. -- The level travels with its command.
- `src/adapters/spotify/player_endpoint.{hpp,cpp}`, `tests/adapters/player_endpoint_test.cpp`
  - Add `VolumeTarget` (a 48-byte array) and `build_volume_target(std::uint8_t percent, VolumeTarget&)`, which writes `/v1/me/player/volume?volume_percent=<n>` and returns a view of it. A `static_assert` checks that the longest one fits.
  - `transport_request`'s comment says that volume and device commands use their own builders.
  - Test 0, 59 and 100 exactly, and that no target holds `device_id`. `VolumeHasNoRequestYet` becomes a test that `transport_request` covers only the transport kinds.

  -- The only place the Spotify volume request is written down.
- `src/adapters/spotify/upstream_dispatcher.{hpp,cpp}`, `tests/adapters/upstream_dispatcher_test.cpp`
  - Add the member `VolumeTarget volume_target_`.
  - `send_command` gains the volume branch: revalidate with `check_volume_target(active_device(model), model.volume())`, where `VOLUME_UNSUPPORTED` prints `reason=volume_unsupported`, then send the `PUT` with the built target, the bearer line only and no body.
  - Every kind now has a request, so the `unsupported` failure goes. Update the class comment.
  - `is_fixed_line` accepts `volume_unsupported` and no longer `unsupported`.
  - Test through the fake sender:
    - the request: method, target, bearer line only, empty body, no `device_id`, and the header zeroed;
    - a `2xx`: `done`, then the device poll, then the playback poll;
    - `404`, `429`, `403`, a timeout and a lost connection;
    - each revalidation failure, unsent, with its line;
    - a `401` replay of the same target, and a newer volume command superseding a queued one.
  - Replace `VolumeCommandsFailWithoutBeingSent`, and make `RenewalThenReplayThenCommandsOldestFirstThenThePoll` send the older volume command before Next.

  -- The only code that sends.
- `src/adapters/http/console_server.{hpp,cpp}`, `tests/adapters/console_server_test.cpp`, `tests/adapters/state_json_test.cpp`
  - Route `POST /api/volume` to a new `queue_volume`, which reads `percent` and checks in Always's order. Update the class comment.
  - `poll_with` gains the reply's `volume_percent`, and `speaker` a `supports_volume` flag.
  - Loopback tests:
    - every Pico matrix row from Accepted to Unsupported, with a status table like `ConsoleDeviceStatusTest`;
    - the `202` body and headers, and `commands.volume` queued with `kind` `volume` and the level in the queue;
    - `GET` and `PUT /api/volume` → `404`, and nothing sent from the handler.
  - `ConsoleEndToEndTest`: the volume AC below.
  - A `state_json` test prints a queued volume command without its level.

  -- The outermost HTTP surface.
- `src/app/main.cpp` -- The static-storage comment (:79-81) names the volume target too. -- The composition root stays accurate.
- `web/volume.mjs` (new, pure)
  - `VOLUME_COPY`: `—`, `Muted`, the helper, `Volume N%` and the actions `Volume change`, `Mute` and `Unmute`.
  - `VOLUME_STEP` (5), `SEND_DEBOUNCE_MS` (120) and `UNMUTE_DEFAULT` (50).
  - `volumeUrl(percent)`; `availableLevel(snapshot)`, the integer level when volume is available, else `null`; `levelAt(clientX, rect)`; `keyLevel(event, level)`, the level a fader key gives, or `null` for other keys or with a modifier.
  - `readoutText(level)`, `valueText(level)`, `muteTarget(level, remembered)`, `volumeOutcomeOf(snapshot, change)`, `volumeFailedText(action, message)` and `volumeConfirmedText(level)`.

  -- The volume rules, testable without a DOM.
- `web/transport.mjs` -- `shortcutFor` returns `"mute"` for `m` or `M`, and `null` for `ArrowLeft` and `ArrowRight` while the focused element has `role="slider"`; its comment says so. -- The `M` shortcut, and a focused fader owning the arrows.
- `web/app.mjs`
  - Add the Volume elements to `el`, and call `renderVolume()` from `render()`.
  - Keep the change, the drag and the remembered level as in Design Notes. Wire the pointer events on the fader and the mute key's click. `onKeydown` handles the fader keys first while the fader has focus, then `mute`.
  - Call `settleVolume()` after `settleTransfer()` in `poll()`, and update the header comment.

  -- The browser rows of the matrix.
- `web/index.html` -- After the failure note, add the Volume card from Design Notes. Keep one `h1`. -- The Volume card.
- `web/console.css`
  - Port the mockup's volume CSS: `.volume-deck`, `.vol-mute-btn`, `.mute-key-tag`, `.fader-housing`, `.fader-hit-area` (with `touch-action: none`, `user-select: none` and `min-height: 44px`), `.fader-ticks`, `.fader-slot`, `.fader-active-bar` and `.fader-cap` (both at `var(--volume, 0%)`) and `.vol-readout`.
  - Add `.vol-readout.is-muted` (red) and `.is-pending` (peach, which wins); `.vol-mute-btn[aria-pressed="true"]` (red) and `[aria-busy="true"]` (a 1.5px peach border, which wins, and the tag at 60%); the icon swap on `aria-pressed`.
  - Add key-states' disabled looks for `.vol-mute-btn:disabled` and `.fader-housing.is-disabled`, `.vol-helper` with its `[hidden]`, and `.vol-mute-btn` in reduced motion. Never `outline: none`.

  -- DESIGN.md's Volume card.
- `tests/web/console_test.mjs`
  - `FakeElement` gains `setPointerCapture`, `releasePointerCapture`, `hasPointerCapture` and `getBoundingClientRect`, with a settable rect.
  - `volReadout`, `btnMute` (a disabled `BUTTON`), `volHousing`, `volFader` and `volHelper` join `ELEMENT_IDS`, with `index.html`'s initial state; `volume.mjs` joins the asset list.
  - Test every browser row of the matrix, plus:
    - `shortcutFor`'s `mute` and slider rules, and `Space` on the focused fader still pressing Play/Pause;
    - a drag from 40 down to 0, after which unmute restores 40;
    - a waiting send dropped and a drag ended when volume becomes unavailable;
    - the Volume card's markup in `index.html`, between the failure note and the Devices card (the Devices markup test changes to match).

  -- The browser rows under test.
- `README.md`
  - `### Console`: the Volume card (readout, drag, keys, Mute and `M`), pending and confirmation, the failure toasts and the unavailable state.
  - Known limits: confirmation reads the level, so a device that rounds a level confirms the rounded one, one that ignores it fails after 10 s, and a change made elsewhere at the same moment can confirm it.
  - API: `POST /api/volume?percent=<n>` with its order and errors, `commands.volume` and the Spotify request; drop "`commands.volume` is always `null`".
  - USB table: `volume_unsupported`, and no `unsupported`.

  -- User documentation.
- `docs/implementation-artifacts/sprint-status.yaml` -- At finalization, set `1-9-adjust-volume-and-mute-playback` to the run's final status. -- Sprint tracking, as for stories 1.2 to 1.8.

**Acceptance Criteria:**
- Given the host preset, when `cmake --preset host`, `cmake --build --preset host` and `ctest --preset host` run, then every test passes, including `layering`, the core, Spotify and HTTP tests, and `web_console` when Node.js is on the `PATH`.
- Given the `pico2_w` preset, when the firmware is built, then it links, and the flash-reserve and lwIP checks pass.
- Given `ConsoleEndToEndTest` playing at volume 59 on a device that supports volume, when a client sends `POST /api/volume?percent=30`, then:
  - it gets `202 {"v":1,"command_id":1}`, and the handler sends nothing upstream;
  - `/api/state` shows `commands.volume` `queued`; after the next loop pass, `sent`, with `PUT /v1/me/player/volume?volume_percent=30`, the bearer line only and no body at the fake sender;
  - after a `204` it shows `done` while `volume.percent` is still 59;
  - the next passes send the device poll, then the playback poll, and once that reports 30, `volume.percent` is 30.
- Given `src/`, `web/` and `README.md` after the change, when they are searched, then `.expose()` matches only `wifi_link.cpp`, `flash_config_store.cpp`, `token_endpoint.cpp` and `bearer_header.cpp`; `client_secret`, `mg_log_set_fn`, `mg_json_get_str`, `mg_json_unescape` and `device_id=` match nothing in `src/`; `innerHTML` in `web/` is assigned only `DEVICE_ICONS` entries and `LOCK_ICON`; and the README's USB table no longer lists `unsupported`.
- Given a browser opened on `web/` against a stub API, when its Volume card is used, then: a drag moves the fader at once under a peach readout and posts one level per 120 ms pause plus the release; the stub's confirmation turns the readout mauve; `M` mutes to a red `Muted` and unmutes to the level before; a refused change snaps back with a red toast; a device without volume shows `—`, the helper and the disabled look; and the focused fader shows a focus ring and takes the arrows.
- Given the README, when a user reads it, then it explains the Volume card, mute and `M`, confirmation and failures, `POST /api/volume` and its errors, `commands.volume` and the new USB reason.

## Spec Change Log

## Review Triage Log

### 2026-12-06 — Review pass
- verdicts: 41 findings — high 0, medium 7, low 15, false 17, maybe-false 2
- findings:
  - `false` `reject` The 0–100 limit is defined three times (`console_server.cpp`, `player_endpoint.cpp`, `web/volume.mjs`), and `volume_level()` re-implements `parse_digits()` — No caller can diverge: the range is fixed by Spotify's API and AD-5, every copy agrees, the browser and firmware copies cannot share a definition, and reusing the Spotify adapter's parser would make the HTTP adapter include it.
  - `false` `reject` A level above 100 is reported as `OFFLINE` with `reason=connection` — Unreachable: `enqueue_volume`'s only caller, `ConsoleServer::queue_volume`, refuses anything above 100 with `400` first; only a test enqueues 101 directly.
  - `false` `reject` Request selection lost the explicit "no request" failure, so a kind without a builder would fail as `OFFLINE`, and `invalid_reason()` maps unexpected errors to `restricted_device` — No kind lacks a request (transport kinds from `transport_request`, device and volume from their builders), and `revalidate()` returns only `NO_ACTIVE_DEVICE`, `RESTRICTED_DEVICE` and `VOLUME_UNSUPPORTED`, which `invalid_reason()` maps one to one.
  - `maybe-false` `reject` Nothing limits how often volume is sent: each debounced step can cost a command and both polls, and a `429` would hold both polls — Commands go before polls and supersede queued ones, so a burst yields one pair of polls; whether stepping ever reaches Spotify's rate limit needs a live run. The fix (a minimum gap, or one send at a time) edits this build's spec: the 120 ms debounce and the immediate release and mute sends are the intent contract's, and both polls after a command are AD-3's.
  - `medium` `reject` A later send in the same change can be confirmed by an earlier send's level (55 then 60, confirmed at 55; a quick mute then unmute toasts a green `Muted`) — Real: the baseline is fixed when the change begins, and the Pico shows `done` before the playback poll that reports the new level. The fix edits this build's spec: the code implements the intent contract's rule ("equals the sent level or differs from the baseline", the baseline being "the snapshot's level when the change began"). Recorded under residual risks for a follow-up spec change that also excludes the levels the change already sent.
  - `low` `reject` Overlapping POSTs can be reordered, so the release level gets the lower ID and is superseded silently — Needs an earlier POST retransmitted on the LAN and overtaken by one sent at least 120 ms later, and the fader then shows the level the Pico kept. Serializing sends is more than a direct correction and would delay the intent contract's "at once" release and mute sends.
  - `low` `patch` An accepted `202` that arrives during a drag or while a send waits is thrown away with its ID, so a drag that `holdVolume()` ends without a send fails 10 s later although its level landed — Real, and a deviation from the spec's "An accepted `202` records the command ID and requests a state read at once". Fixed in `web/app.mjs` `send()`: an accepted reply always records the ID and requests a read, and only a refusal waits for `settleable()`. The new test "a send accepted during a drag keeps its command ID…" fails without the fix.
  - `low` `reject` A mute that Spotify confirms at a nonzero level ends with a green `Volume N%` toast — The intent contract prescribes exactly this ("`Muted` for 0, else `Volume N%`"), and the toast states the level Spotify reports; requiring 0 for a mute edits this build's spec.
  - `low` `reject` The remembered unmute level belongs to the console, not the output, so a device sitting at 0 unmutes to another device's last level — The intent contract defines it as the last nonzero level shown, whatever the device; per-device memory edits this build's spec. It needs a transfer onto a device at 0.
  - `low` `patch` A focused but disabled fader keeps ← and → from Previous and Next: a mouse click focuses it (`tabindex="-1"` stays click-focusable), and keyboard focus survives volume becoming unavailable — The click path is real (Chrome: a click focused the disabled fader, and ArrowRight then sent nothing) and shares the touch-tap row's root cause; fixed by its patch (Chrome after the fix: focus stays on the body, and ArrowRight sends `/api/next`). The keyboard-focus path remains: it needs the fader focused from the keyboard when volume goes away, and blurring it then is a new guard (residual risk).
  - `medium` `reject` The unavailable slider has no `aria-valuenow`, so browsers expose an implicit midpoint — Verified: Chrome's accessibility tree gives the disabled slider the value 50. The intent contract prescribes "no `aria-valuenow` or `aria-valuetext`" while unavailable (from key-states.html), so the fix edits this build's spec; story 1.14 owns the slider's screen-reader semantics. Recorded under residual risks.
  - `low` `reject` `M` does nothing on non-Latin keyboard layouts, where `event.key` is `μ` or `ь` — Real; the intent contract defines the shortcut as `m`/`M`, so a `code === "KeyM"` fallback edits this build's spec, and story 1.14 owns the shortcut map. The mute key works on every layout. Recorded under residual risks.
  - `false` `reject` A failed command without a message falls back to `PicoLoco didn't answer.`, unlike transport and devices, and `messageOf()` is copied three times — Unreachable: `print_error_fields` always prints `message(error)`, which is non-empty for all 11 codes, so a `failed` command from the Pico always carries a message; no caller of the copies can diverge.
  - `medium` `reject` A second send within one change is confirmed by an earlier send's level (`web/volume.mjs:129`) — Same root cause and route as the stale-level row above: the intent contract's confirmation rule.
  - `low` `patch` A `202` arriving mid-drag or mid-debounce is dropped, and the change never learns its ID (`web/app.mjs:674-681`) — Same defect as the dropped-`202` row above; fixed by the same `send()` patch.
  - `low` `reject` Pressing the cap off its centre and releasing without moving jumps the level (59 → 63) — The intent contract sets the level from the pointer's x on `pointerdown`; keeping a grab offset edits this build's spec. The jump is at most half the cap's width, about 5 %.
  - `low` `reject` `M` fails on Cyrillic, Greek and similar layouts (`web/transport.mjs:178`) — Same root cause and route as the non-Latin `M` row above.
  - `low` `patch` A touch tap's compatibility `mousedown` focuses the fader again after `pointerup`'s blur, so a hardware keyboard's arrows then move the volume — Verified in Chrome with touch emulation: after a tap, the fader had focus. Fixed: `onPointerDown` cancels the press's default before any early return, so no press focuses the fader; Chrome after the fix: focus stays on the body. Tests assert the default is prevented while available and while unavailable; both fail without the call.
  - `low` `patch` A click on the disabled fader focuses it, so ← and → stop pressing Previous and Next — Same root cause and patch as the touch-tap row; checked in Chrome before and after.
  - `medium` `reject` Claim: the fader "stays pending until a later snapshot confirms the level", but stale levels confirm it and mid-drag `202`s are dropped — Its stale-level half shares the stale-level row's root cause and route (the intent contract's rule); its dropped-`202` half is fixed by the `send()` patch.
  - `medium` `reject` Claim: "`M` mutes … and unmutes to the level before", but a quick mute then unmute is confirmed by the mute's stale 0 — Same root cause and route as the stale-level row.
  - `low` `patch` Nothing checks that a pointer click on the mute key gives up focus — Pre-verified gap. Added "a pointer click blurs the mute key, so Space then presses Play/Pause", which fails when `el.btnMute.blur()` is deleted.
  - `low` `patch` Nothing checks that the mute key stays not busy during a fader drag or a fader-key change — Pre-verified gap. The drag and keys tests now assert `mute.busy === null`; both fail when the condition becomes `pending ? "true" : null`.
  - `low` `patch` Nothing checks that a new send clears the replaced send's command ID and overdue mark — Pre-verified gap. Added "a snapshot of the replaced send's command leaves the newer send waiting", which fails without `current.id = null`, and extended "a change that already sent settles as usual while volume is unavailable" with a release that sends again after the overdue deadline, which fails without `current.overdue = false`.
  - `low` `patch` Nothing checks that the remembered unmute level survives a stretch without volume — Pre-verified gap. Extended "with no change unsettled the card follows each snapshot…" with a `starting` snapshot between two snapshots at 0; it fails when `available &&` is dropped.
  - `medium` `reject` A later send can be confirmed by an earlier send's level (a release at 30 confirmed at 50; a Mute press toasting `Volume 50%`) — Same root cause and route as the stale-level row.
  - `false` `reject` Finalization is absent from the diff: sprint status, the spec and the commit — These are this workflow's finalization steps, after review, and the spec was left out of the review diff on purpose.
  - `false` `reject` Volume is disabled in more statuses than the story's three device conditions — EXPERIENCE.md's state patterns disable "transport, mute and fader" in every blocking state (first load, unreachable, Spotify unavailable, rate limited, authorization expired); the story's three conditions are the device-level ones, and the transport keys follow the same statuses.
  - `false` `reject` Level 0 reads `Muted`, not `0%` — UX-DR15 and DESIGN.md specify the readout as `74%`, red `Muted` or `—`, and AD-4 keeps no mute state, so muted is level 0.
  - `false` `reject` The fader keys are debounced — Each key moves the fader and readout by 5 at once (Chrome: 59 → 64 immediately); only the POST waits 120 ms after the last key, as for a drag.
  - `false` `reject` "Last nonzero value" becomes the last confirmed level or the level when Mute was pressed — Mute remembers the level showing when it is pressed, which is the story's "remembers the last nonzero value"; the snapshot rule only covers a 0 reached another way.
  - `false` `reject` A failure shows only a temporary red toast — The story asks for "a visible failure message"; UX-DR15 prescribes the red toast with the fader snapping back, as story 1.8 settled for transfers.
  - `false` `reject` Visible focus relies on the browser's default ring — Chrome: the Tab-focused fader matches `:focus-visible` with an `auto 1px` outline, and nothing in `console.css` removes outlines; the themed ring is stories 1.13 and 1.14's.
  - `false` `reject` Dragging and touch are tested only on a fake DOM — Exercised in Chrome: a mouse drag captured the pointer and posted at pauses and at release, and an emulated touch drag from 30 % to 70 % showed 70 %, posted once and did not scroll the page.
  - `false` `reject` The keyboard is tested only on a fake document — Chrome: Tab reaches Previous, Play/Pause, Next, Mute, then the fader; ArrowRight moved 59 → 64 in peach and posted `percent=64` with no `/api/next`; `M` muted and unmuted.
  - `false` `reject` Colours and the disabled look are checked only through class names — Chrome: the readout is mauve `rgb(198, 160, 246)`, peach while pending and red for `Muted`; the mute key's border is peach while busy and red when muted; the disabled housing and key are at opacity 0.4, and the cap's border goes back to the glass colour.
  - `medium` `reject` The accessibility tree, the 44 px target and the focus ring are never exercised — Exercised in Chrome: the hit area is 44 px (at 320 px too), the mute key 46 × 46 and the focus ring visible; the tree showed the unavailable slider's implicit value 50, the same root cause and route as the `aria-valuenow` row.
  - `maybe-false` `defer` The speaker's level changing is never verified: the tests reach a fake sender, and the hardware check is deferred — True of the evidence; whether Spotify's Set Playback Volume and real devices' reported levels behave as assumed cannot be checked unattended. High (unverified), recorded in `deferred`; settle it with the spec's hardware check.
  - `false` `reject` The browser and firmware tests never meet — Both sides use one contract: the end-to-end test checks the Pico's `commands.volume` and `volume` shapes, which the browser tests' snapshots and the Chrome stub run use.
  - `false` `reject` The firmware accepts volume while `spotify_unavailable`, and the browser disables it — The same split as transport (story 1.7): the Pico lets Spotify answer, and the console disables its controls in that state, per EXPERIENCE.md; the status is not produced before story 1.12.
  - `false` `reject` A test covers the unreachable level-101 path and its `connection` reason — Same as the level-above-100 row: unreachable through the API; the test only pins the dispatcher's guard.
## Design Notes

**Flow.**
1. The browser sends `POST /api/volume?percent=30`. `ConsoleServer` runs `check_volume` and `enqueue_volume`, then answers `202`.
2. On the next loop pass, `dispatcher.poll()` gets `kCommand`, revalidates and sends the `PUT`, and the command becomes `sent`.
3. Spotify answers `204`, so the command becomes `done` and `poller.poll_now()` makes both polls due.
4. The device poll goes, then the playback poll, whose device reports `volume_percent` 30, so `volume.percent` becomes 30.
5. The browser's next read sees `done` and 30, so the change is confirmed.

**The browser's change**, one per console:

```js
// From the first input until the latest send settles.
change = { action /* "volume" | "mute" | "unmute" */, level, baseline,
           token /* of the latest send, or null before it */, id /* its command ID, or null */,
           sendTimer /* the 120 ms debounce, or null */, deadline /* the send's 10 s timer */ };
drag = { pointerId } | null;  // a drag always has a change
remembered = null;            // the last nonzero level (FR4)
shown = available ? (change?.level ?? snapshotLevel) : null;
```

A drag or a key sets `change.level` and restarts `sendTimer`; a release or a mute clears it and sends at once. `send()` bumps the token, sets `id` to `null` and restarts `deadline`. A reply, a snapshot or the deadline counts only for the latest token, and only while `drag` and `sendTimer` are both null.

**Why muted is level 0.** AD-4 keeps no mute state on the Pico, so the console derives it: muted means the level is 0, wherever the 0 came from. The mockup's poll does the same (`muted = vol === 0`), and FR4's "50% when none is known" covers a console opened on a muted device.

**Why the remembered level skips drags.** A drag down to 0 passes 1 % on the way, and restoring that would be useless. Only settled levels, from snapshots, and the level showing when Mute is pressed are remembered, so muting from 40 and dragging from 40 to 0 both unmute to 40.

**Why confirmation compares with the baseline.** Some Connect devices round a requested level to their own steps, so 70 may come back as 69, and requiring the exact level would report a false failure. A `done` command whose snapshot shows the level moved from the baseline is confirmed, and the card then shows the level Spotify reports. A level that never moves fails after 10 s.

**Why toasts only for mute and failures.** UX-DR15 gives the fader a peach readout and a red failure toast, and nothing more; the readout sits under the hand. Mute can be pressed with `M` from anywhere, so its confirmation is a toast, using the mockup's own strings, `Muted` and `Volume N%`, shown only once confirmed. As for transfers (story 1.8), volume failures use the toast and leave the transport failure note alone.

**Why a disabled fader leaves the tab order, and a drag leaves it unfocused.** key-states.html's disabled slider has no tab stop, like the disabled keys. A pointer drag ends unfocused for the reason a pointer click blurs a key: so the arrows go back to Previous and Next.

**Volume card markup**, after the failure note:

```html
<div class="control-card">
  <div class="card-label-row">
    <span>Volume</span>
    <span class="vol-readout" id="volReadout" aria-hidden="true">—</span>
  </div>
  <div class="volume-deck">
    <button type="button" class="vol-mute-btn" id="btnMute" aria-label="Mute" aria-pressed="false"
            title="Mute (M)" aria-keyshortcuts="M" disabled>
      <svg class="icon-volume" …><!-- mockup :1702-1706 --></svg>
      <svg class="icon-muted" …><!-- mockup :2414-2418 --></svg>
      <span class="mute-key-tag">M</span>
    </button>
    <div class="fader-housing is-disabled" id="volHousing">
      <div class="fader-hit-area" id="volFader" role="slider" tabindex="-1" aria-label="Volume level"
           aria-valuemin="0" aria-valuemax="100" aria-disabled="true" aria-describedby="volHelper">
        <div class="fader-slot"><div class="fader-active-bar"></div><div class="fader-cap"></div></div>
      </div>
      <div class="fader-ticks" aria-hidden="true"><!-- 21 <span></span> --></div>
    </div>
  </div>
  <p class="vol-helper" id="volHelper">Volume not available on this device.</p>
</div>
```

The level reaches the fill and the cap through `volHousing.style.setProperty("--volume", "<n>%")`. The readout is `aria-hidden`, as the progress card's time row is, since the slider's `aria-valuetext` carries the level.

**Accepted limits:**
- A change made elsewhere at the same moment can confirm a change of this console's, as for transport.
- A device that reports volume support but ignores the commands ends each change with a failure.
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
- `grep -rnF '"unsupported"' src; grep -nF -e '\|unsupported' -e '`unsupported`' README.md` -- expected: no matches (the bare `unsupported` reason is gone; `volume_unsupported` remains).

**Manual checks (if no CLI):**
- Serve `web/` with a throwaway stub that answers `/api/state` and `POST /api/volume`, and open it in Chromium. Expect:
  - before the first snapshot, and on a device without volume: `—`, the helper, and the fader and mute at 40 % opacity, the cap without its mauve border;
  - a drag: the fader under the pointer with a peach readout, one `POST` per pause and one at release, then a mauve readout once the stub confirms;
  - `M`: a peach `Muted`, then a red `Muted`, the pressed mute key and the green toast `Muted`; `M` again: the level before, and `Volume N%`;
  - a stub that refuses: the fader snaps back with the red toast `Volume change didn't go through — <message>`;
  - Tab to the fader: a focus ring; the arrows, `Home` and `End` move it, and Next is not pressed;
  - at 320 px, no horizontal overflow, and the fader hit area 44 px tall.
- Hardware check (deferred): on a provisioned Pico 2 W playing on a device that supports volume, open `http://picoloco.local/`, drag the fader and press `M`. Expect the speaker's level to follow within about 3 s, and the console to confirm it.

## Auto Run Result

Status: done

### Summary

The console now has a Volume card that sets the active output's volume and mutes it, and shows a level as settled only once a later poll confirms it.

- **Pico, core.** `check_volume` validates a volume command against the cached model: transport's status and device rules, then volume support (`VOLUME_UNSUPPORTED` when the active device can't set its volume or reports none). `CommandQueue` commands carry `volume_percent`, through `enqueue_volume`.
- **Pico, HTTP API.** `POST /api/volume?percent=<0–100>` answers `400`, `503`, `429`, `404`, `409 RESTRICTED_DEVICE` or `409 VOLUME_UNSUPPORTED` in that order, or `202 {"v":1,"command_id":n}`. `commands.volume` follows the command, without its level.
- **Pico, Spotify adapter.** A volume command is revalidated (new reason `volume_unsupported`), then sent as `PUT /v1/me/player/volume?volume_percent=<n>` with only the bearer header, no body and no `device_id`. No command fails `unsupported` any more.
- **Console.**
  - The Volume card sits between the Controls and Devices cards: a mono readout (`74%`, red `Muted`, `—`), a 46 px mute key with its `M` tag, and the fader with a 44 px hit area.
  - The fader follows a pointer drag (with capture), and the focused fader's arrows, `Home` and `End`, at once in peach. Sends go 120 ms after the last movement or key, and at once on release. A drag ends unfocused, and no press focuses the fader.
  - The mute key and `M` mute to 0 and unmute to the remembered level, else 50%. A confirmed mute or unmute toasts `Muted` or `Volume N%`.
  - A change settles when a later snapshot shows its command `done` at the sent level, or at another level than before the change. A failure, a refusal or 10 s without confirmation snaps the card back with a red toast such as `Volume change didn't go through — <reason>`.
  - With no active device, a restricted one, no volume support, an unknown level, or a status other than playing, paused or idle, the card is disabled with `—` and `Volume not available on this device.`

### Files changed

- `README.md`: the Volume card, its known limits, `POST /api/volume` and its errors, `commands.volume`, and the `volume_unsupported` USB reason in place of `unsupported`.
- `docs/implementation-artifacts/spec-1-9-adjust-volume-and-mute-playback.md`: this spec.
- `docs/implementation-artifacts/sprint-status.yaml`: story 1.9 marked `done`.
- `src/adapters/http/console_server.{cpp,hpp}`: `POST /api/volume` and `queue_volume`.
- `src/adapters/spotify/player_endpoint.{cpp,hpp}`: `VolumeTarget` and `build_volume_target`.
- `src/adapters/spotify/upstream_dispatcher.{cpp,hpp}`: the volume request, `revalidate()` with `volume_unsupported`, and no `unsupported` failure.
- `src/app/main.cpp`: the static-storage comment names the volume target.
- `src/core/command.{cpp,hpp}`: `check_volume` and `check_volume_target`.
- `src/core/command_queue.{cpp,hpp}`: `Command::volume_percent` and `enqueue_volume`.
- `tests/adapters/console_server_test.cpp`: the `/api/volume` rules over loopback, a status table, and the end-to-end volume flow.
- `tests/adapters/player_endpoint_test.cpp`: the volume target; transport requests cover only the transport kinds.
- `tests/adapters/state_json_test.cpp`: volume commands print without their level.
- `tests/adapters/upstream_dispatcher_test.cpp`: the volume request, its outcomes, revalidation, `401` replay and supersession; the ordering test now sends the volume command.
- `tests/core/command_queue_test.cpp` and `tests/core/command_test.cpp`: the level, and the volume rules for every status.
- `tests/web/console_test.mjs`: pointer capture and a settable box in the fake DOM, and every browser row of the matrix.
- `web/app.mjs`: the Volume card's rendering, drag, keys, mute, sending and settling.
- `web/console.css`: the Volume card's styles.
- `web/index.html`: the Volume card.
- `web/transport.mjs`: `shortcutFor` maps `m`/`M` to mute and leaves ← and → to a focused slider.
- `web/volume.mjs` (new): the volume rules and copy.

### Review findings

**Pass 1** (41 findings: high 0, medium 7, low 15, false 17, maybe-false 2). No `intent_gap` and no `bad_spec`.

Patches applied (6 entries, all `low`), each in `web/app.mjs` or its tests:
- `send()` records an accepted `202`'s ID and requests a read even during a drag or while a send waits; only a refusal waits to settle. So a drag that losing volume ends can still be confirmed.
- `onPointerDown` cancels the press's default, so neither a click on the disabled fader nor a touch tap's compatibility `mousedown` focuses it. Before the fix, Chrome showed both taking focus and ← → going dead; after it, focus stays on the body and ArrowRight reaches Next.
- Tests for four verification gaps: the mute key's blur after a pointer click; the mute key not busy during fader changes; a new send clearing the replaced send's ID and overdue mark; the remembered level surviving a stretch without volume.
- Each new assertion was mutation-checked: it fails without the behaviour it guards.

Deferred (in frontmatter `deferred`): no run on a provisioned Pico 2 W against live Spotify. High (unverified).

Rejected findings, with the reasons recorded in the triage log:
- A later send confirmed by an earlier send's level (5 rows; medium): real, but the code implements the intent contract's confirmation rule, so the fix edits this build's spec.
- The unavailable slider exposed with an implicit value of 50 (2 rows; medium): verified in Chrome, but the intent contract prescribes no `aria-valuenow` while unavailable; story 1.14 owns the slider's screen-reader semantics.
- `M` on non-Latin layouts (2 rows): the contract defines the shortcut as `m`/`M`; story 1.14 owns the shortcut map.
- A mute confirmed at a nonzero level toasts `Volume N%`; the remembered level is per console, not per output; grabbing the cap off-centre jumps up to about 5 %: each is the contract's prescribed behaviour.
- The send rate and its polls: the debounce and immediate sends are the contract's, and the polls after a command are AD-3's; whether it ever hits a rate limit is unverified.
- Overlapping POSTs reordered on the LAN: rare, and serializing sends is more than a direct correction.
- The 0–100 limit defined three times, a level above 100 reported as `OFFLINE`, the lost explicit "no request" failure, and the fallback failure text: false; nothing can diverge or reach them.
- The intent-alignment divergences (statuses that disable volume, `Muted` at 0, debounced keys, the remembered level, toast-only failures, the default focus ring, fake-DOM-only input, colours, the browser and firmware contract, `spotify_unavailable`, finalization): false. Each is prescribed by the UX documents or AD-4/AD-5, or was checked in Chrome during this review.

### Follow-up review recommendation

`followup_review_recommended: false`. This run started fresh (`followup_pass` is empty), so the first-pass rule applies. The pass patched 0 `high`, 0 `medium` and 6 `low` entries, which does not meet that rule's bar.

### Verification performed

- After the patches, `C=~/.pico-sdk/cmake/v4.3.4/bin; $C/cmake --preset host && $C/cmake --build --preset host && $C/ctest --preset host`: 505 of 505 tests passed, including `layering`, `console_http_test`, `spotify_upstream_test` and `web_console`.
- `node --test tests/web/console_test.mjs`: 124 of 124 passed.
- `C=~/.pico-sdk/cmake/v4.3.4/bin; $C/cmake --preset pico2_w && $C/cmake --build --preset pico2_w`, relinked after deleting `picoloco.elf` and `.uf2`: the firmware linked. `check_flash_reserve` reported that the image ends at `0x1007949c`, clear of the config sectors at `0x103FD000`, and the lwIP and mbedTLS link-map check passed.
- The greps:
  - `.expose()` matches only in `wifi_link.cpp`, `flash_config_store.cpp`, `token_endpoint.cpp` and `bearer_header.cpp`;
  - the credential grep (`client_secret|mg_log_set_fn|mg_json_get_str|mg_json_unescape|device_id=`) and the remote-URL grep in `web` find nothing;
  - `innerHTML` in `web/*.mjs` is assigned only `LOCK_ICON` and `DEVICE_ICONS[…]`;
  - neither `"unsupported"` in `src` nor the old reason in the README's USB table remains.
- Matrix audit: every Pico and browser row has a covering test that ran and passed, including all seven outcomes of story 1.7's failure table for volume.
- In Chrome, against a throwaway stub API:
  - Tab order is Previous, Play/Pause, Next, Mute, then the fader, which shows an `auto` focus ring.
  - ArrowRight moved 59 → 64 at once in peach, posted `percent=64` once and never `/api/next`; the readout turned mauve on confirmation.
  - `M` showed a peach `Muted` with the mute key's peach border, then a red `Muted`, a red border and the toast `Muted`. `M` again posted the level before and toasted `Volume 64%`.
  - A mouse drag captured the pointer, posted at pauses and at release, and ended unfocused. A pointer click on Mute left it unfocused, so Space paused.
  - Unavailable: `—`, the helper, opacity 0.4 on the housing and mute key, and the cap's mauve border gone.
  - Emulated touch: a drag posted 70 once without scrolling the page, and a tap no longer focuses the fader.
  - The hit area is 44 px and the mute key 46 × 46. At 320 px there is no horizontal overflow.
- Not performed: the hardware check on a provisioned Pico 2 W against live Spotify (deferred).

### Residual risks

- The volume `PUT` has not run against live Spotify on a Pico 2 W, and how real devices report their level after a change (exactly, rounded or unchanged) is unknown. High (unverified), deferred.
- A later send within one change can be confirmed by an earlier send's level when a read lands between its `done` and the next playback poll. The fader then shows the earlier level until the next poll, and a quick mute then unmute can toast a green `Muted`. A follow-up spec change should also exclude the levels the change already sent.
- In Chrome's accessibility tree, the unavailable slider has an implicit value of 50, which a screen reader may announce; story 1.14 should give it a non-numeric value text.
- `M` does nothing while a non-Latin keyboard layout, such as Greek, is active; the mute key still works.
- If the fader has keyboard focus when volume becomes unavailable, ← and → do nothing until focus moves.
- Unmuting a device that sits at 0 after a transfer restores the previous device's last level.
- Each accepted volume command makes both polls due (AD-3), so fast stepping costs Spotify requests; whether it can reach a rate limit is unverified.
