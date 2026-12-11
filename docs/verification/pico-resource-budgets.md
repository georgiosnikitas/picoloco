# Pico resource budgets and reliability: evidence record

This record holds what NFR-1, NFR-2, AD-10 and AD-11 require of the Pico 2 W
firmware, what the build measured, and every check that needs a Pico, with
its command or procedure and its status. A check on a Pico counts only from
a real run on a Pico 2 W: add each run under [Results](#results).

## Budgets

From the architecture (AD-7, AD-10, AD-11) and the PRD (NFR-1, NFR-2):

| Budget | Limit | Checked by |
| --- | --- | --- |
| Flash: the image, packed console included | at most 2 MiB (2,097,152 bytes) of the 4 MB flash | the build, `tools/check_firmware.py` |
| Config sectors | the image stays clear of `0x3FD000`–`0x3FFFFF` | the build, `tools/check_flash_reserve.cmake` |
| RAM: peak static + stack high-water + heap high-water | at most 400 KiB (409,600 bytes) of the 520 KiB (532,480 bytes) SRAM | static part: the build; the peak: `verify_pico.py soak` |
| Inbound HTTP connections | 6 served; the 7th–12th get an empty `503` with `Retry-After: 1`; a 13th is closed on accept; each closes 3 s after accept without a full request, or 10 s after its request without its answer sent | host tests |
| Outbound Spotify connections | 2, one per host | host tests |
| `MG_IO_SIZE` | 2048 | `static_assert` in `src/app/main.cpp` |
| `MG_MAX_RECV_SIZE` | 20480 | `static_assert` in `src/app/main.cpp` |
| C++ build flags | `-fno-exceptions -fno-rtti` on every C++ file | the build, `tools/check_firmware.py` |
| Allocation | none by PicoLoco's own code (`src/`); Mongoose's connections, timers, I/O buffers and TLS are the heap's users | the build, `tools/check_firmware.py`; growth: `verify_pico.py soak` |
| Polling | one upstream request at a time; playback polls 2.5 s and device polls 10 s after the previous one | `verify_pico.py soak` |
| Endurance | 48 hours without a reboot or a heap that keeps growing (at one connection shape, the lowest heap in use rising more than 4,096 bytes from the second quarter to the third, and again from the third to the last), with polling, commands and renewals that keep running: no kind of request without a success for longer than its cap, and at most 1% of the state reads failed | `verify_pico.py soak` |
| Watchdog | 8 s, fed only at the top of the main loop; recovery reported as `reset_reason` `watchdog` | recovery: `verify_pico.py hang`, on the Debug build; the 8 s timeout and the feed at the loop's top: `src/app/main.cpp`, and a search of `src/` that finds `watchdog_enable` and `watchdog_update` once each, there |

## Build measurements

- Date: 2026-12-07.
- Source: baseline 29cc82d702f0281dfe78c637aec478863726ce71 plus story 1.15's
  changes, as built for this record.
- Toolchain: Pico SDK 2.3.1, Arm GNU Toolchain 15.2.Rel1 (`arm-none-eabi-g++`
  15.2.1 20251203), CMake 4.3.4, Ninja 1.13.2, on macOS.
- Each build was built from clean
  (`cmake --build --preset <preset> --clean-first`, 139 objects each), and
  also relinked after deleting `picoloco.elf` and `picoloco.uf2`, with the
  same measurements. Both passed every check, the config-sector and
  lwIP/mbedTLS checks included, and produced their `.uf2`.
- Touching any one of `tools/check_flash_reserve.cmake`,
  `tools/check_firmware.py` and `tools/check_no_lwip.cmake` relinked the
  Release firmware and ran every check again; a build with nothing changed
  did not relink.

| Build | Image bytes | Packed console bytes | Static RAM bytes | Gate |
| --- | ---: | ---: | ---: | --- |
| Release (`pico2_w`) | 527,600 | 50,834 | 47,092 | passed; hang route compiled out |
| Debug (`pico2_w_debug`) | 547,412 | 50,834 | 50,800 | passed; hang route present |

The Release build's lines:

```text
check_firmware: flash image 527600 bytes, 25.2% of the 2 MiB budget (2097152 bytes) and 12.6% of the 4 MB flash; the packed console is 50834 bytes of it (9.6%)
check_firmware: static RAM 47092 bytes, 11.5% of the 400 KiB budget (409600 bytes); the runtime peak adds the stack and heap high-water marks that GET /api/diag reports
check_firmware: 35 C++ files built with -fno-exceptions -fno-rtti, and 34 PicoLoco objects that reference no allocator
check_firmware: hang route /api/debug/hang compiled out (Release)
```

The Debug build's lines:

```text
check_firmware: flash image 547412 bytes, 26.1% of the 2 MiB budget (2097152 bytes) and 13.1% of the 4 MB flash; the packed console is 50834 bytes of it (9.3%)
check_firmware: static RAM 50800 bytes, 12.4% of the 400 KiB budget (409600 bytes); the runtime peak adds the stack and heap high-water marks that GET /api/diag reports
check_firmware: 35 C++ files built with -fno-exceptions -fno-rtti, and 34 PicoLoco objects that reference no allocator
check_firmware: hang route /api/debug/hang present (Debug)
```

Run by hand on the Debug ELF with `--build-type Release` and the other
arguments as CMake passes them, the gate exits 1 with
`check_firmware: the Release build contains /api/debug/hang, which only a
Debug build may`. Run by hand on the Release ELF without
`picoloco_core`'s objects, it exits 1, naming the first of them that
`compile_commands.json` builds from `src/`:
`…/CMakeFiles/picoloco_core.dir/src/core/backoff.cpp.o, built from
…/src/core/backoff.cpp, is not among the --objects, so its allocation would
go unchecked`.

## Host evidence

From the `host` preset (`ctest --preset host`, 584 of 584 passed on
2026-12-07; 589 of 589 after the AI-4 reload fix below):

- **Inbound cap.** In `tests/adapters/console_server_test.cpp`:
  `ConsoleServerTest.ConnectionsBeyondTheSixGetAnEmpty503AndTheSixCarryOn`
  (the 7th to 12th connections get an empty `503` with `Retry-After: 1`,
  and the 6 are still served) and
  `ConsoleServerTest.AThirteenthConnectionIsClosedOnAccept`.
- **Connection deadlines.** `ConsoleServerTest.AConnectionWithoutAWholeRequestWithin3sIsClosed`,
  `ConsoleServerTest.ASilentRefusedConnectionIsClosedAfter3sToo` and
  `ConsoleServerTest.AnAnswerNotAllSentWithin10sOfItsRequestIsClosed`.
- **Reload.** `ConsoleServerTest.TwoReloadsAndAStateReadAreAllServed`: two
  page loads and a state read at once, then both pages' 3 other files at
  once, all served whole. `pack_web` bundles `app.mjs` and its imports, so
  the packed console is 4 files (`index.html`, `theme-boot.js`,
  `console.css`, `app.mjs`) and a load is 4 requests instead of 16
  (`tests/tools/test_pack_web.py`; `web_console` imports the real bundle).
- **One connection per host.** `UpstreamChannelTest.AllowsOneOutstandingRequest`
  and `UpstreamChannelTest.SequentialRequestsReuseOneConnection`
  (`tests/core/upstream_channel_test.cpp`), the rule the upstream transport
  applies to each host: a host's second request is refused while its first
  is outstanding, and the requests after it reuse its one connection.
  `UpstreamTransportTest.OpenConnectionsCountsAConnectionUntilItCloses`
  (`tests/adapters/upstream_transport_test.cpp`) counts that connection as
  open until it closes.
- **Torn A/B writes.** `FlashConfigStoreTest.TornWriteLeavesThePreviousRecordAfterReboot`
  and `FlashConfigStoreTest.TornWriteIntoSlotALeavesSlotBAfterReboot`
  (`tests/adapters/flash_config_store_test.cpp`), over a fake flash.
- **The Debug hang route.** `debug.ConsoleServerTest.DebugHang*`, built with
  `PICOLOCO_DEBUG_BUILD` (the `202`, the hang requested once the connection
  closes and not while it is open, a client that drops early, partial
  requests, other methods and paths), and
  `ConsoleServerTest.DebugHangIsNotInThisBuild` (`404` in any other build).
- **The gate and the device tool.** `check_firmware` (every gate rule, its
  output, missing inputs and a tool that fails, and that every object
  `compile_commands.json` builds from `src/` is among the objects checked)
  and `verify_pico` (each soak rule over synthetic samples, the reboots shown
  only by a changed `reset_reason` or only by the uptime falling behind, the
  three-quarter growth rule, Next and Previous counted as commands, the
  continuity caps and failed state reads included; each command's fresh
  state read over a scripted Pico; `soak`, `report` and `hang` end to end
  against a stand-in Pico, a soak whose state reads fail and one whose
  commands are refused or go unanswered included; `slots` over dumps built
  from the record layout; and the record layout, token capacity and poll
  delays the tool copies, checked against the firmware's headers).
- **Live TLS.** `ctest --preset host-network` passed 4 of 4 on 2026-12-07,
  from this Mac, not a Pico: `SpotifyTlsLiveTest` completed verified TLS
  exchanges over AES-128-GCM with `api.spotify.com` and
  `accounts.spotify.com`, two requests on one connection per host, using only
  the embedded roots, and rejected a wrong host name and a bundle without the
  issuing root.

## Checks on a Pico

| Check | Command or procedure | Status |
| --- | --- | --- |
| 48-hour soak: no reboot, peak RAM within 400 KiB, no heap that keeps growing (two rises in a row of more than 4,096 bytes, at one connection shape, from the second quarter to the third and from the third to the last; a single rise is a buffer that grew once), the polling counters (no overlap, polls on schedule), and polling, commands and renewals that keep running | Under the conditions of [a valid soak](#a-valid-soak): flash `build/pico2_w/picoloco.uf2`, then right away run `python3 tools/verify_pico.py soak` (its defaults: 48 h, state every 2.5 s, diagnostics every 15 s, and every 600 s a fresh state read and a volume command at the level it shows). Its caps without a success: renewals 3900 s, playback polls and device polls 600 s each, commands 1800 s (three times 600 s); and at most 1% of the state reads may fail. Record its `report.md` verdict, the first sample's uptime and reset reason, peak RAM, growth, counters, `spotify` statuses and each kind's longest stretch without a success. | Not performed: George chose to skip it on 2026-12-07 (owner: George). A 5-minute smoke soak ran instead; see [Results](#results). |
| Watchdog recovery | Flash `build/pico2_w_debug/picoloco.uf2`, then run `python3 tools/verify_pico.py hang`. It must come back with `reset_reason` `watchdog`. | **PASS**, 2026-12-07; see [Results](#results). |
| TLS to both hosts with AES-128-GCM | From the soak's report, under "Prototype observations": `accounts.spotify.com` and `api.spotify.com` each answered with an HTTP status. | **Observed**, 2026-12-07: both hosts answered over the built-in TLS; see [Results](#results). |
| `/me/player` within `MG_MAX_RECV_SIZE` | From the soak's report: `GET /v1/me/player` got `200`s while a track played. A reply over `MG_MAX_RECV_SIZE` fails its connection, so it would show as `connection` failures instead. | **PASS**, 2026-12-07: about 3.6 KB of 20,480 bytes; see [Results](#results). |
| mDNS | From the soak's report: `picoloco.local` resolved to the Pico's address. | **PASS, with a finding**, 2026-12-07: `picoloco.local` resolves, but AAAA queries go unanswered; see [Results](#results). |
| A/B write interrupted by a power cut: the last valid record survives and stays in use | The [power-cut procedure](#power-cut-procedure) below, with `python3 tools/verify_pico.py slots`. | Not performed: George chose to skip it on 2026-12-07 (owner: George). |
| A2 UF2 leaves the config sectors intact | The open item in [`deferred-work.md`](../implementation-artifacts/deferred-work.md): save `0x103FD000`–`0x103FF000` with `picotool save -r`, copy a UF2 onto an A2 board, save the range again and compare. | **PASS**, 2026-12-07, on an A2 board; see [Results](#results). |
| Live capture of the Spotify fixtures (left by story 1.6), each reply's size against `MG_MAX_RECV_SIZE` | The [live fixture capture](#live-fixture-capture) below. | **Performed**, 2026-12-07; see [Results](#results). |
| Device restrictions | If Spotify lists an output as restricted (`restricted: true` among `GET /api/state`'s `devices`), check three things: its card shows the lock; `POST /api/device?id=<its id>` is refused with `RESTRICTED_DEVICE`; and `GET /api/diag` shows no Spotify request for it. If no output is restricted, record that. | Nothing to check, 2026-12-07: Spotify listed no restricted output; see [Results](#results). |
| Token persistence across a restart | After a renewal that saved a rotated refresh token (`GET /api/diag`'s log shows `refresh token saved`), power-cycle the Pico. Without a reflash, it must renew again: `POST /api/token` with `200`. If no `refresh token saved` line appears during a soak, Spotify isn't rotating the token: record that. | **PASS**, 2026-12-07; Spotify did not rotate the token; see [Results](#results). |

### A valid soak

For a soak to show what the firmware does over 48 hours:

- start it right after flashing, which makes the run cover the new
  firmware from its first boot. On a Pico that was already running, check
  the first sample's uptime and reset reason in the report: they show how
  long the firmware had been running, and why it last started;
- keep the host awake for the whole run, for example under `caffeinate -i`
  on macOS: a host that sleeps misses its samples and state reads;
- run it where closing a window won't stop it, such as `tmux`, `screen` or
  `nohup`;
- keep music playing on repeat for the whole run, on one output whose
  volume Spotify can set: an output that goes inactive skips every later
  command, and the run ends `INCOMPLETE` through the command cap;
- don't press `↻ Sync` in a console: its polls leave no trace in the
  diagnostics, so the soak would count them as too fast.

A kind of request over its cap, or more than 1% of failed state reads, makes
a run `INCOMPLETE`, never `FAIL`: the soak can't tell a fault of the Pico
from one of the network or of Spotify. The report's `spotify` statuses show
which it was.

### Power-cut procedure

The A/B property is that a torn write leaves the previous valid record intact
and in use. On a Pico, the only write a person can trigger on demand is the
boot-time write after a change of generation. A torn write of that kind
heals at the next boot, so "it still renews" proves nothing: only a dump of
both slots, taken right after the cut, shows which record survived.

1. **Two configs.** Make a second config with a new refresh token:
   `python3 tools/auth_helper.py --output build/config-b.local`. Build a
   Release UF2 from each config, swapping each in as `config.local`, and
   keep both, e.g. `build/picoloco-a.uf2` and `build/picoloco-b.uf2`. Their
   generations differ, so each one's first boot writes a record.
2. **Before.** Flash A and let it come online. Then hold BOOTSEL while
   plugging in, and run
   `picotool save -r 0x103FD000 0x103FF000 build/slots-before.bin` and
   `python3 tools/verify_pico.py slots build/slots-before.bin`. Note the
   newest valid record.
3. **Load B.** In BOOTSEL, run `picotool load build/picoloco-b.uf2` without
   `-x`, then unplug.
4. **Cut.** Plug in, and cut the power within about the first 0.3 s, while
   B's first boot rewrites the other slot. By hand it can take many tries. A
   hub whose port power `uhubctl` switches makes the delay repeatable.
5. **After.** Hold BOOTSEL, plug in, save `build/slots-after.bin` and decode
   it:
   - the other slot is `erased` or `invalid`, and the newest valid record is
     unchanged: the cut tore the write and the last valid record survived;
     go to 6;
   - nothing changed: the cut came before the write; repeat 4;
   - a valid record has the next sequence: the write finished; flash A again
     (step 2) and retry.
6. **Recovery.** Plug in normally. The Pico must come online, and its boot
   writes B's record again: a new dump shows it valid, with the next
   sequence. With B's token it renews: `GET /api/diag` lists
   `POST /api/token` with `200`.
7. **Clean up.** Delete the dumps and `build/config-b.local`: they hold
   refresh tokens. So do the two UF2 files, which embed the configs: keep
   them private, or delete them too.

### Live fixture capture

Story 1.6 left a live capture of the Spotify fixtures to the first hardware
run.

- Use a token from a separate authorization:
  `python3 tools/auth_helper.py --output build/capture.local`. Refreshing
  the Pico's own token elsewhere can rotate it away from the Pico.
- Exchange it for an access token at `https://accounts.spotify.com/api/token`
  (`grant_type=refresh_token`, with the client ID).
- While a track plays, fetch
  `GET /v1/me/player?market=from_token&additional_types=track` and
  `GET /v1/me/player/devices`. Record each body's size against
  `MG_MAX_RECV_SIZE` (20480 bytes).
- Redact names and IDs, and compare the fields with `tests/fixtures/spotify/`.
- Never commit an unredacted capture, and delete `build/capture.local`
  afterwards.

## Results

Add one entry per run, newest first, with these fields:

- **Date:**
- **Check:** (a row of [Checks on a Pico](#checks-on-a-pico))
- **Board:** Pico 2 W, its RP2350 stepping (A2 or A4)
- **Firmware:** the source revision, Release or Debug, and its four
  `check_firmware:` lines
- **Command or procedure:** as run, with any options
- **Output:** the `--out` directory, or the files kept
- **Verdict:** `PASS`, `FAIL` or `INCOMPLETE`, with its failures and
  shortfalls
- **Measurements:** for a soak, its length, the first sample's uptime and
  reset reason, the share of failed state reads, the `spotify` statuses,
  reboots, peak RAM (static, stack and heap high-water), heap growth (each
  connection shape's lowest heap in use in the second, third and last
  quarters, and the two rises) and the high-water marks at mid-run and at
  the end, the request counts with each kind's longest stretch without a
  success, overlaps, pace violations and coverage gaps, and the prototype
  observations; for `hang`, the uptimes and reset reasons before and after,
  and the seconds until the Pico stopped answering and answered again; for
  the power-cut procedure, what `slots` printed before the cut, after it and
  after the recovery
- **Notes:**

### 2026-12-07: first run on a Pico 2 W

These apply to every entry below:

- **Board:** Pico 2 W with an **A2**-stepping RP2350 (`SYSINFO.CHIP_ID` revision 2) and 4 MB of flash. It ran MicroPython before; that firmware and its files were overwritten, and the flash backup taken first has been deleted.
- **Firmware:** source `9d20557` plus an uncommitted fix in `src/app/main.cpp` that starts Wi-Fi (`mg_tcpip_init()`) before the console's listener (see *Bring-up*). It was built from a `config.local` that `tools/auth_helper.py` wrote. Both builds passed every check:
  - Release: flash image 527,912 bytes (25.2%) and static RAM 47,092 bytes; hang route compiled out.
  - Debug: 547,612 bytes (26.1%) and 50,800 bytes; hang route present.
- **Network:** 2.4 GHz WPA2 with DHCP. The Mac running the tools was on the same /24.

#### Smoke soak (5 minutes, Release)

The 48-hour soak was skipped; this short run stands in for it.

- **Command:** `caffeinate -i python3 tools/verify_pico.py soak --host 192.168.1.124 --hours 0.0834 --command-every 60`
- **Output:** `build/verify_pico/soak-20261207T213439Z`
- **Verdict:** `PASS` for 300 s. It is not the 48-hour evidence.
- **Measurements:**
  - Reads and samples: 124 of 124 state reads and 19 of 20 diagnostics samples succeeded. No reboots.
  - Peak RAM: 112,164 bytes (static 47,092, stack 5,668, heap 59,404), 27.4% of the budget.
  - Heap: the lowest heap in use at one connection shape went 45,980 → 45,980 → 45,948 bytes, so no growth.
  - Upstream: 111 of 111 playback polls, 30 of 32 device polls (2 timed out at the 10 s deadline) and 4 of 4 commands succeeded. No renewal was due. No overlaps, early polls or coverage gaps.
  - Prototype observations: `api.spotify.com` answered 145 requests (`200` ×141, `204` ×4) over AES-128-GCM. Every `GET /v1/me/player` arrived whole within 20,480 bytes. `picoloco.local` resolved to the Pico's address.

#### Live fixture capture

- **Procedure:** as documented, with a separate authorization (`--output build/capture.local`), deleted afterwards.
- **Measurements:**
  - `GET /v1/me/player` returned a 3,057-byte body both playing and paused, about 3.6 KB with headers (17% of 20,480).
  - `GET /v1/me/player/devices` returned a 492-byte body listing two outputs.
- **Comparison with `tests/fixtures/spotify/`:**
  - The capture has no field or type that the fixtures lack.
  - The fixtures carry two fields that Spotify no longer sends: `item.popularity` and `item.external_ids.isrc`.
  - `device.type` is capitalized (`Computer`), `actions` nests as `{"disallows": {…}}`, and the album images are 640, 300 and 64 px.
- **Output:** redacted copies in `build/capture/` (git-ignored). The fixtures are unchanged.

#### A2 UF2 leaves the config sectors intact

- **Verdict:** `PASS`.
- **Procedure:** `picotool save` of `0x103FD000`–`0x103FF000` and of the last sector; copy the Release UF2 onto the `RP2350` drive; save both again and compare.
- **Measurements:**
  - The config sectors were byte-identical before and after. Slot A held a valid record with sequence 1 both times, and slot B was erased.
  - The last sector was unchanged. It holds 256 bytes left by an earlier UF2.
- **Notes:** the dumps held the refresh token and were deleted.

#### Token persistence across a restart

- **Verdict:** `PASS`.
- **Measurements:** no `refresh token saved` line appeared, so Spotify isn't rotating this app's token. After a `picotool reboot`, and again after the watchdog reset below, the Pico renewed with its stored token without a reflash: `POST /api/token` returned `200` in 291 ms, and the log said `spotify token renewed`.

#### Watchdog recovery (Debug)

- **Command:** `python3 tools/verify_pico.py hang --host 192.168.1.124`
- **Output:** `build/verify_pico/hang-20261207T212737Z/hang.json`
- **Verdict:** `PASS`.
- **Measurements:** the Pico stopped answering 0 s after the `202` and answered again after 12.1 s, with `reset_reason` `watchdog`.

#### Console, commands and reload stress (Debug)

The stories' manual checks, run against live Spotify.

- **Live render:** 0.94 s after a reload, with title, artist, cover (from `i.scdn.co`), output, progress and volume.
- **Confirmed commands:**
  - Pause took 5.7 s, play 2.9 s, previous 2.6 s and next 2.9 s.
  - Volume ±5, mute and unmute were all confirmed.
  - Tapping the active output sent nothing.
  - `POST /api/sync` answered `202`.
  - Simulator mode sent nothing to the Pico.
- **A false failure:**
  - Spotify accepted a `next`, but after 10 s the console said `Next didn't go through`. A device poll had timed out (`spotify device poll failed reason=timeout`) while holding the single upstream channel.
  - The console also briefly showed `Can't reach picoloco`, because a state read was aborted after 5 s, and `spotify_unavailable`.
  - Over about 13 minutes the Debug build logged 9 upstream timeouts, several of them during the stress test below.
- **Reload stress:** `FAIL`.
  - A scripted browser fetched the 16 console files over 6 connections, with no retries.
  - 5 of 10 single loads and 9 of 12 paired loads lost at least one file, to resets and 8 s timeouts.
  - Fixed on the host by AI-4 (a bundled 4-file console, refusal `503`s and connection deadlines; see Host evidence). Re-run on the Pico pending.
- **Device restrictions:** none of the listed outputs, a computer and a TV, was restricted.
- **Unexplained:** one `pause` failed with HTTP 403. Its log was lost at the next reboot.
- **USB:** the Release firmware printed 0 bytes on USB serial in 12 s.
- **Peak RAM on Debug:** 123,884 bytes (static 50,800, stack 5,124, heap 67,984), 29.5% of the budget.
  - The stack's high-water mark, 5.1–5.7 KB, is above the SDK's 2 KB `PICO_STACK_SIZE`.
  - The excess spills into scratch X, core 1's stack, which is unused.
- **mDNS:** an A query is answered at once, but AAAA queries get no answer, so dual-stack lookups wait 2.7–5.2 s.

#### Bring-up

- **Verdict:** `FAIL`, then fixed.
- **Symptom:** the first build reset about every 13 s. It joined Wi-Fi, then hard-faulted on its first DNS query (`pool.ntp.org`) in `mg_bzero` ← `mg_iobuf_resize` ← `close_conn` ← `mg_mgr_poll`, and the watchdog reset it.
- **Cause:**
  - `console.start()` created the console's listener before `wifi.start()` ran `mg_tcpip_init()`, which is what sets `mgr.extraconnsize`. So the listener had no per-connection state.
  - `mg_mgr_poll()` then read the Wi-Fi transmit buffer as that state (`s->is_closing`, `s->txq`), and the DNS name's bytes became a buffer's pointer and size.
  - A temporary fault probe, since reverted, recorded the fault address `0x0370746e`, which is `"ntp\x03"`.
- **Fix:** start Wi-Fi before the console's listener (uncommitted).
- **After the fix:** online at 3.8 s, time synced at 4.8 s, TLS handshake in 173 ms (145 ms of CPU), token renewed at 5.1 s.
