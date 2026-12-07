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
| Inbound HTTP connections | 6; a 7th is closed on accept | host tests |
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
2026-12-07):

- **Inbound cap.** `ConsoleServerTest.ASeventhConnectionIsClosedOnAcceptAndTheOthersCarryOn`
  (`tests/adapters/console_server_test.cpp`): a 7th connection is closed on
  accept, and the other 6 are still served.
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
| 48-hour soak: no reboot, peak RAM within 400 KiB, no heap that keeps growing (two rises in a row of more than 4,096 bytes, at one connection shape, from the second quarter to the third and from the third to the last; a single rise is a buffer that grew once), the polling counters (no overlap, polls on schedule), and polling, commands and renewals that keep running | Under the conditions of [a valid soak](#a-valid-soak): flash `build/pico2_w/picoloco.uf2`, then right away run `python3 tools/verify_pico.py soak` (its defaults: 48 h, state every 2.5 s, diagnostics every 15 s, and every 600 s a fresh state read and a volume command at the level it shows). Its caps without a success: renewals 3900 s, playback polls and device polls 600 s each, commands 1800 s (three times 600 s); and at most 1% of the state reads may fail. Record its `report.md` verdict, the first sample's uptime and reset reason, peak RAM, growth, counters, `spotify` statuses and each kind's longest stretch without a success. | Not performed — no Pico 2 W attached to this run (owner: George) |
| Watchdog recovery | Flash `build/pico2_w_debug/picoloco.uf2`, then run `python3 tools/verify_pico.py hang`. It must come back with `reset_reason` `watchdog`. | Not performed — no Pico 2 W attached to this run (owner: George) |
| TLS to both hosts with AES-128-GCM | From the soak's report, under "Prototype observations": `accounts.spotify.com` and `api.spotify.com` each answered with an HTTP status. | Not performed — no Pico 2 W attached to this run (owner: George) |
| `/me/player` within `MG_MAX_RECV_SIZE` | From the soak's report: `GET /v1/me/player` got `200`s while a track played. A reply over `MG_MAX_RECV_SIZE` fails its connection, so it would show as `connection` failures instead. | Not performed — no Pico 2 W attached to this run (owner: George) |
| mDNS | From the soak's report: `picoloco.local` resolved to the Pico's address. | Not performed — no Pico 2 W attached to this run (owner: George) |
| A/B write interrupted by a power cut: the last valid record survives and stays in use | The [power-cut procedure](#power-cut-procedure) below, with `python3 tools/verify_pico.py slots`. | Not performed — no Pico 2 W attached to this run (owner: George) |
| A2 UF2 leaves the config sectors intact | The open item in [`deferred-work.md`](../implementation-artifacts/deferred-work.md): save `0x103FD000`–`0x103FF000` with `picotool save -r`, copy a UF2 onto an A2 board, save the range again and compare. | Not performed — no Pico 2 W attached to this run (owner: George) |
| Live capture of the Spotify fixtures (left by story 1.6), each reply's size against `MG_MAX_RECV_SIZE` | The [live fixture capture](#live-fixture-capture) below. | Not performed — no Pico 2 W attached to this run (owner: George) |
| Device restrictions | If Spotify lists an output as restricted (`restricted: true` among `GET /api/state`'s `devices`), check three things: its card shows the lock; `POST /api/device?id=<its id>` is refused with `RESTRICTED_DEVICE`; and `GET /api/diag` shows no Spotify request for it. If no output is restricted, record that. | Not performed — no Pico 2 W attached to this run (owner: George) |
| Token persistence across a restart | After a renewal that saved a rotated refresh token (`GET /api/diag`'s log shows `refresh token saved`), power-cycle the Pico. Without a reflash, it must renew again: `POST /api/token` with `200`. If no `refresh token saved` line appears during a soak, Spotify isn't rotating the token: record that. | Not performed — no Pico 2 W attached to this run (owner: George) |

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

None yet. Add one entry per run, newest first, with these fields:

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
