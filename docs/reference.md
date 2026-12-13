# PicoLoco technical reference

Detailed notes for building, verifying, operating and releasing PicoLoco. The
[README](../README.md) is the short introduction; requirements, architecture
and design live in [`planning-artifacts/`](planning-artifacts/).

## Project layout

| Path | What it holds |
| --- | --- |
| `src/core/` | Hardware-free logic: polling, commands, tokens, backoff |
| `src/adapters/` | HTTP console server, Spotify client, flash store, Wi-Fi |
| `src/app/main.cpp` | Composition root and main loop |
| `web/` | The browser console, packed into the firmware |
| `tools/` | Provisioning helper, flash script, build checks, Pico verifier |
| `tests/` | GoogleTest, Python and Node.js test suites |
| `docs/` | Planning artifacts, technical reference, verification records |

## Build

### Prerequisites

Install the toolchain with the [Raspberry Pi Pico VS Code extension](https://marketplace.visualstudio.com/items?itemName=raspberry-pi.raspberry-pi-pico),
which places it under `~/.pico-sdk`. The build is pinned to Pico SDK 2.3.1,
Arm GNU Toolchain 15.2.Rel1, CMake 4.3.4, Ninja 1.13.2 and picotool 2.3.1.
The host build also needs Python 3 and a C++20 compiler; GoogleTest 1.18.0
is downloaded at configure time.

CMake and Ninja are not on `PATH` by default, so the commands below call the
extension's CMake directly:

```sh
CMAKE=~/.pico-sdk/cmake/v4.3.4/bin
```

### Host tests

```sh
$CMAKE/cmake --preset host
$CMAKE/cmake --build --preset host
$CMAKE/ctest --preset host
```

The `host` test preset runs offline. Node.js 18 or later is optional for local
development: with `node` on the `PATH`, configuring also registers
`web_console`, the tests of the browser console in `web/`; without it, that
test is left out. Release verification installs Node and requires this test
to be registered and run.

Tests that talk to the real Spotify hosts are labelled `network` and run
only when you ask for them, from the same build and with internet access:

```sh
$CMAKE/ctest --preset host-network
```

They sync time over SNTP, then check that the upstream transport refuses
requests before the first sync, completes verified TLS exchanges with
`api.spotify.com` and `accounts.spotify.com` over AES-128-GCM using only the
embedded roots, reuses one connection per host, and rejects both a wrong
host name and a bundle without the issuing root. They send no credentials,
and they need outbound DNS and SNTP (UDP port 123 to `pool.ntp.org`) as well
as HTTPS: a network that blocks NTP fails them at the time sync.

### Pico 2 W firmware

```sh
$CMAKE/cmake --preset pico2_w
$CMAKE/cmake --build --preset pico2_w
```

This produces a Release firmware, `build/pico2_w/picoloco.uf2` (and `.elf`),
for flashing. To build and flash in one step, connect the Pico over USB and
run `python3 tools/flash.py` (`--debug` for the Debug firmware, `--no-build`
to flash the last build): it builds the preset, then runs
`picotool load -f -x`, which reboots a Pico running PicoLoco into BOOTSEL
itself and starts the new firmware. On Linux, picotool needs the Raspberry Pi
udev rules (or `sudo`) to reach the board. To flash by hand instead, hold
BOOTSEL while plugging in the board and copy the `.uf2` to the `RP2350` drive.

Before it makes the `.uf2`, the build checks the linked image, and fails
without one if:

- any loadable part of the image reaches the config sectors at flash offset
  `0x3FD000` (see [Configuration](#configuration));
- the image, packed console included, is over its 2 MiB budget of the 4 MB
  flash;
- the static RAM, `.data` and `.bss` plus the two scratch sections, is over
  its 400 KiB budget of the 520 KiB SRAM;
- a C++ file in the build's `compile_commands.json` is built without
  `-fno-exceptions` or `-fno-rtti`, or with `-fexceptions` or `-frtti` after
  them;
- an object built from `src/` references `operator new` or `new[]`, a C
  allocator (`malloc`, `free`, `sbrk` and the like), a function that returns
  heap memory (`strdup`, `asprintf`, `getline` and the like) or one of
  Mongoose's heap helpers (`mg_mprintf`, `mg_json_get_str`, `mg_file_read`,
  `mg_fs_open`, the `mg_iobuf_` functions and the like): the Pico SDK and
  Mongoose may allocate, but PicoLoco's own code may neither allocate nor own
  heap memory (`ALLOCATORS` in `tools/check_firmware.py` lists every name).
  The check sees only the names an object references directly, so a library
  function that allocates inside, such as newlib's `strtod`, would pass it;
- an object that the build's `compile_commands.json` compiles from `src/`
  is missing from the objects the allocation check is given, so that no
  source in `src/` escapes that check;
- a Release image contains the Debug-only route below, or a Debug image
  lacks it.

`tools/check_firmware.py` makes all but the first of these checks, and on
success prints four lines, here a Release build's:

```text
check_firmware: flash image 527600 bytes, 25.2% of the 2 MiB budget (2097152 bytes) and 12.6% of the 4 MB flash; the packed console is 50834 bytes of it (9.6%)
check_firmware: static RAM 47092 bytes, 11.5% of the 400 KiB budget (409600 bytes); the runtime peak adds the stack and heap high-water marks that GET /api/diag reports
check_firmware: 35 C++ files built with -fno-exceptions -fno-rtti, and 34 PicoLoco objects that reference no allocator
check_firmware: hang route /api/debug/hang compiled out (Release)
```

The static RAM is only part of the 400 KiB budget: the rest is the stack and
heap the running firmware uses, which only a Pico can measure (see
[Verifying on a Pico](#verifying-on-a-pico)). The build also fails if the
link map references lwIP or mbedTLS. Editing any of these checks relinks the
firmware, so the next build runs the edited check rather than skipping it.

The firmware arms the RP2350's watchdog with an 8-second timeout just before
its main loop starts, once everything that can block at boot is done: the
config write, USB stdio and the start of the Wi-Fi chip. The loop feeds it at
the top of every pass, and nothing else does, so a pass that hangs for 8
seconds resets the Pico, and the next [`GET /api/diag`](#console) reports
`reset_reason` `watchdog`. A crash ends the same way: a `panic()` or a fault
stops the core at a breakpoint, which without a debugger locks it up, so
`watchdog` means a pass that hung or crashed. The watchdog pauses while a
debugger halts the core.

A Release firmware prints nothing on its USB serial console, apart from the
Pico SDK's own message if the firmware ever panics. To see its log there,
build the Debug firmware instead, with the same checks:

```sh
$CMAKE/cmake --preset pico2_w_debug
$CMAKE/cmake --build --preset pico2_w_debug
```

This produces `build/pico2_w_debug/picoloco.uf2`, which prints every line of
[the log](#log) on its USB serial console, and also prints
`picoloco: status=<name>` every 5 seconds, followed by ` ip=<a.b.c.d>` while
it is online. Every build, Release or Debug, keeps the log in RAM, where
[`GET /api/diag`](#console) returns it.

Only the Debug firmware answers `POST /api/debug/hang`, the route that
checks the watchdog (see [Verifying on a Pico](#verifying-on-a-pico)): it
answers `202`, and once the request's connection closes, whether or not that
answer reached the client, the main loop stops, so nothing feeds the
watchdog and it resets the Pico about 8 seconds later. Its build
says so in its last check line, `check_firmware: hang route /api/debug/hang
present (Debug)`. A Release firmware has no such route and answers `404`.

### Verifying on a Pico

`tools/verify_pico.py` (Python 3.9 or later, no packages) checks a running
Pico on the LAN. Its `soak` and `hang` commands take `--host` (default
`picoloco.local`; use the IP address where mDNS does not work) and
`--out DIR` (default `build/verify_pico/soak-<time>` or
`build/verify_pico/hang-<time>`, with the UTC time as `YYYYmmddTHHMMSSZ`),
and never overwrite an earlier run's files. Each request times out after 5
seconds, a limit that doesn't cover looking up the host's name: a lookup of
`picoloco.local` that gets no answer can take longer. The files hold only
what `GET /api/state`, `GET /api/diag` and the
tool's own requests return, so no credential. `soak`, `hang` and `report`
exit with status 0 only for `PASS`.

The soak is the 48-hour endurance run, on the Release firmware:

```sh
python3 tools/verify_pico.py soak
```

For `--hours` (default `48`) it reads `GET /api/state` every `--read-every`
seconds (`2.5`), as an open console does, which keeps the Pico polling
Spotify; samples `GET /api/diag` every `--diag-every` seconds (`15`); and
every `--command-every` seconds (`600`; `0` sends none) reads
`GET /api/state` once more, counted like any other read, and when that read
shows a volume the Pico can set, posts `POST /api/volume?percent=<n>` with
that same level, so a command reaches Spotify but nothing sounds different.
When that read fails, or the volume can't be set, it records the command as
skipped, with `state read failed` or `volume unavailable`. A failed read also
clears the last state, so a command never sets a level from an older read.
The level is still the one the Pico reports, which is Spotify's as of its
last playback poll, up to a poll late: a volume change made in the few
seconds before a command can still be undone by it. Ctrl-C ends it early. It
appends each sample to `samples.jsonl` as it goes, then writes `report.json`
and `report.md`, and prints `report.md`. Its verdict is:

- `FAIL` when the Pico rebooted (between two samples its uptime dropped,
  which never happens within one boot, however short; its `reset_reason`
  changed, which the Pico reads once per boot; or its uptime advanced more
  than 30 seconds less than the wall clock); its peak RAM, the static RAM
  plus the stack and heap high-water marks, went over 400 KiB; its heap kept
  growing: at one connection shape (the inbound and outbound connections
  open), the lowest heap in use rose more than 4096 bytes from the second
  quarter of the run to the third, and again from the third to the last; or,
  among the last 20 upstream requests of one sample, a request was sent
  before the one before it ended, or the playback or device polls came
  faster than every 2.5 or 10 seconds allows, one poll early for each command
  and each unsuccessful request in them;
- otherwise `INCOMPLETE` when it stopped early (Ctrl-C, no last line, or
  more than a millisecond short of its hours); saw no successful command,
  playback poll or device poll; went longer than a kind of request's cap
  without a success of that kind; had more than 1% of its state reads fail;
  saw no successful diagnostics sample, or more than 600 seconds without one;
  or found no connection shape in all three of the second, third and last
  quarters, so that its growth is unmeasured;
- otherwise `PASS`.

A single rise of the heap, of any size, is not growth. Mongoose never
shrinks a connection's buffers while it stays open, and the Pico reuses its
connection to each Spotify host, so the first larger reply on one, such as a
device list with a new device in it, steps the heap in use up once, and it
stays there. A leak keeps rising, quarter after quarter: over 48 hours, one
of more than about 340 bytes an hour fails. A difference between connection
shapes isn't growth either, since each open connection holds buffers of its
own.

The caps keep polling, commands and renewals running for the whole run.
Each sits above the firmware's own cadence plus its retry backoff, of at
most 60 seconds:

| Kind of request | Cap without a success |
| --- | --- |
| Renewal of the access token (`POST /api/token`) | 3900 seconds: one is due about every 3300, 300 seconds before each one-hour token expires |
| Playback poll (`GET /v1/me/player`) | 600 seconds |
| Device poll (`GET /v1/me/player/devices`) | 600 seconds |
| Command (`PUT` or `POST` to `/v1/…`) | three times `--command-every`, or 1800 seconds with `0` |

Each stretch counts from the run's start to its end, and a success from
before the run, such as the renewal at boot, counts at its start, so a run
shorter than a cap needs nothing more of that kind than the one success the
rule above asks for, and no renewal at all. A longer outage, a wait for
Spotify's rate limit of over 10 minutes, an authorization that expired
(`auth_expired`, after which the Pico neither polls nor renews) or an output
that went inactive (after which the soak skips every command) leaves a kind
over its cap. That makes the run `INCOMPLETE`, never `FAIL`, as do failed
state reads: the soak can't tell a fault of the Pico from one of the network
or of Spotify, and the report's `spotify` statuses show which it was.

The report also gives the host and the run's start and length, the samples
and state reads that succeeded and failed and the share of failed state
reads, the first sample's uptime and `reset_reason`, the tool's commands
(sent, accepted, refused, unanswered, and skipped, with why), how many
samples showed each `spotify` status (such as `playing` or `auth_expired`),
the reboots, the peak RAM against the 400 KiB budget and the 520 KiB SRAM,
the heap growth (each connection shape's lowest heap in use in the second,
third and last quarters, and the two rises between them) and the heap
high-water mark at mid-run and at the end, each kind of upstream request
(playback poll, device poll, renewal, command) counted as succeeded or
unsuccessful, with its longest stretch without a success against its cap,
the overlapping requests, the polls that came too fast, the coverage gaps
(twenty or more requests between two samples, so some may have gone unseen)
and the prototype observations: how often `accounts.spotify.com` (renewals)
and `api.spotify.com` answered with an HTTP status, each a TLS exchange over
AES-128-GCM, the only cipher the firmware offers; how many
`GET /v1/me/player` replies arrived whole, within the 20480 bytes Mongoose
accepts, and how the others failed; and what `picoloco.local` resolved to.

For a valid soak:

- start it right after flashing, which makes the run cover the new firmware
  from its first boot. On a Pico that was already running, check the first
  sample's uptime and reset reason in the report: they show how long the
  firmware had been running, and why it last started;
- keep the host awake for the whole run, for example under `caffeinate -i`
  on macOS: a host that sleeps misses its samples and state reads;
- run it where closing a window won't stop it, such as `tmux`, `screen` or
  `nohup`;
- keep music playing on repeat for the whole run, on one output whose volume
  Spotify can set, so that the Pico keeps polling and every command reaches
  Spotify;
- don't press `↻ Sync` in a console: a Sync makes the polls come sooner and
  leaves no trace in the diagnostics, so the soak would count them as too
  fast. Open consoles are fine: they only read the state, which adds no
  polls, and their commands show in the diagnostics.

For example, in a `tmux` session on a Mac:

```sh
caffeinate -i python3 tools/verify_pico.py soak
```

To rebuild the reports from a run's `samples.jsonl`, for example after a run
was killed (without its last line, a run counts as stopped early, at its last
sample):

```sh
python3 tools/verify_pico.py report build/verify_pico/soak-<time>
```

The watchdog check needs the Debug firmware:

```sh
python3 tools/verify_pico.py hang
```

It reads `GET /api/diag`, posts `POST /api/debug/hang`, then polls
`GET /api/diag` every second, each with a 2-second timeout that, as above,
doesn't cover the name lookup, until a reply's uptime
is below the time since the `202`, for up to `--timeout` seconds (`120`). It
writes `hang.json`, with the uptime and reset reason before and after, the
seconds until the Pico stopped answering and answered again, and the
verdict, and prints a summary. It is `PASS` when the Pico comes back with
`reset_reason` `watchdog`, and `FAIL` on a `404` (a Release firmware: flash
`build/pico2_w_debug/picoloco.uf2`), another reset reason, a Pico that keeps
answering without rebooting, no reply before the timeout, or no first report.

`slots` decodes the two config sectors of the A/B store, for the check that
a power cut during a write leaves the last valid record in use. `picotool`
saves them from a Pico in BOOTSEL mode:

```sh
picotool save -r 0x103FD000 0x103FF000 build/slots.bin
python3 tools/verify_pico.py slots build/slots.bin
```

It prints each slot's state, `erased`, `invalid (<check>)` with the first of
the magic, layout version, token length and CRC to fail, or
`valid, sequence <n>`, then the newest valid record, the one the firmware
would use, or `no valid record`. It never prints the refresh token, its
length or the generation, and writes no file, but the dump holds the refresh
token in plain text: keep it private, and delete it once you are done. It
exits with status 0 once it has decoded the dump, and 2 when the file is
missing, unreadable or not 8192 bytes. The power-cut procedure that uses it
is in the A/B row of the evidence record's
[checks on a Pico](verification/pico-resource-budgets.md#checks-on-a-pico).

[`docs/verification/pico-resource-budgets.md`](verification/pico-resource-budgets.md)
records the budgets, the build's measurements and every check on a Pico,
with its command or procedure; add each run's results there.

### Wi-Fi, mDNS and time

When `WIFI_SSID` and `WIFI_PASSWORD` are both set, the firmware joins that
network (WPA2) and gets its address over DHCP, sending the hostname
`picoloco`. It answers mDNS queries, so the LAN can reach it as
`picoloco.local`; if a client or network does not support mDNS, use its IP
address instead: a Debug build prints it on the USB serial console, and your
router's list of DHCP clients shows it for any build. Without both values it
never starts Wi-Fi and reports `unprovisioned`.

A failed join, a join that brings no link within 30 seconds, and a lost link
are all retried after a jittered backoff that grows from 1 to 60 seconds and
resets once the link is back. Once online, the Pico syncs its clock with
`pool.ntp.org` over SNTP straight away and every 6 hours after that,
retrying failures with the same backoff. No Spotify TLS connection starts
before the first successful sync, because certificate dates cannot be
checked without it, so until then the Pico reports `starting`, even while
the syncs fail: [`GET /api/diag`](#console) shows `sntp` as `waiting`, and
the failed syncs and the time to the next one in `backoff.time_sync`. While
Wi-Fi is down nothing reaches Spotify either; a console open meanwhile
cannot reach the Pico, and says so (see [Console](#console)).

### Log

The firmware logs the lines below, each at a level: `error`, `warn` or
`info`. Every build keeps them in a 4 KB log in RAM, each with its level and
the milliseconds since boot, and drops the oldest lines whole to make room for
a new one; [`GET /api/diag`](#console) returns that log. A Debug build (see
[Pico 2 W firmware](#pico-2-w-firmware)) also prints each line on its USB
serial console as `picoloco: <line>`; a Release build prints nothing there.
A line is at most 127 bytes.

| Level | Line | When |
| --- | --- | --- |
| `info` | `online ip=<a.b.c.d> host=picoloco.local` | Each time the network becomes ready |
| `warn` | `wifi link lost` | The access point went away; a rejoin follows |
| `warn` | `wifi join failed reason=<no_network\|bad_auth\|failed>` | A join failed: SSID not found, authentication refused, or any other error; a rejoin follows |
| `error` | `wifi driver init failed` | The Wi-Fi chip could not start; Wi-Fi stays off until reboot |
| `info` | `time synced` | An SNTP sync succeeded |
| `warn` | `time sync failed` | An SNTP attempt failed or timed out; it is retried |
| `error` | `config record write failed; using compiled values` | At boot, the compiled configuration could not be saved to flash; it is used anyway and the next boot tries again |
| `info` | `spotify token renewed` | Spotify issued a new access token |
| `warn` | `spotify token renewal failed reason=<timeout\|connection\|http_<code>\|unusable_reply>` | A token renewal failed: no complete reply within 10 seconds, a DNS, connection or TLS failure, an HTTP error status, or a `200` reply the Pico cannot use; it is retried after a backoff, and the Pico reports `offline` for a connection failure, else `spotify_unavailable` (see [Spotify access](#spotify-access)) |
| `warn` | `spotify token renewal rate limited retry_after_s=<wait>` | Spotify answered a renewal with `429`; nothing goes to Spotify until the shared rate-limit wait ends, and the next renewal waits `<wait>` seconds, rounded up: the `Retry-After`, or without a usable one a backoff delay (see [Spotify access](#spotify-access)) |
| `error` | `spotify authorization expired; reprovision the Pico` | Spotify rejected the refresh token; see [Spotify access](#spotify-access) |
| `info` | `refresh token saved` | Spotify replaced the refresh token, and the new one was saved to flash |
| `error` | `refresh token save failed` | The replacement refresh token could not be saved; it stays in use, and the next successful renewal saves it again |
| `warn` | `spotify playback poll failed reason=<timeout\|connection\|http_<code>\|unusable_reply>` | A playback poll failed: no complete reply within 10 seconds, a DNS, connection or TLS failure, an HTTP error status (including a `401` on the retry after a renewal), or a `200` reply the Pico cannot use; the Pico keeps the last state but reports `offline` for a connection failure, else `spotify_unavailable`, and the next poll waits at least 2.5 seconds (see [Console](#console)) |
| `warn` | `spotify playback poll rate limited retry_after_s=<wait>` | Spotify answered a playback poll with `429`; nothing goes to Spotify until the shared rate-limit wait ends, `<wait>` seconds rounded up for this `429` (the `Retry-After`, or without a usable one a backoff delay), and the next playback poll waits at least 2.5 seconds |
| `warn` | `spotify device poll failed reason=<timeout\|connection\|http_<code>\|unusable_reply>` | A device poll, which lists the outputs Spotify can play on, failed for the same reasons as a playback poll, with the same status; the Pico keeps the last list, and the next device poll waits at least 10 seconds |
| `warn` | `spotify device poll rate limited retry_after_s=<wait>` | Spotify answered a device poll with `429`; nothing goes to Spotify until the shared rate-limit wait ends, `<wait>` seconds rounded up for this `429`, and the next device poll waits at least 10 seconds |
| `warn` | `spotify <play\|pause\|next\|prev\|volume\|device> command failed reason=<http_<code>\|timeout\|connection\|expired\|rate_limited\|no_active_device\|restricted_device\|device_gone\|volume_unsupported\|renewal_failed\|auth_expired>` | A command from the console failed: Spotify answered with an HTTP error status (including a `401` on the retry after a renewal, and a `429`, which also starts the shared rate-limit wait), no complete reply came within 10 seconds, a DNS, connection or TLS failure, it was still waiting to be sent 5 seconds after the Pico accepted it (`rate_limited` when a rate-limit wait held it back), there was no active output or a restricted one when it was about to be sent, the output a `device` command picked was no longer listed (`device_gone`) or had become restricted when it was about to be sent, the active output no longer let Spotify set its volume or reported none when a `volume` command was about to be sent (`volume_unsupported`), the renewal it waited for after a `401` failed or found the authorization expired, or the authorization expired while it was queued. The console shows the failure (see [Console](#console)); a command that succeeds logs nothing |
| `error` | `console listen failed` | At boot, the console's web server could not listen on port 80; the console stays unavailable until the next restart |

A Debug build also prints `picoloco: status=<name>` every 5 seconds, followed
by ` ip=<a.b.c.d>` while it is online. That status line is at the `debug`
level, which the RAM log never keeps, so a Release build has no trace of it.

Mongoose's own log messages reach neither the log nor USB serial, and
neither do the hex dumps it makes of replies it cannot parse: nothing hands
them to the PicoLoco log, Mongoose writes its log to standard output only in
builds with POSIX file support, which the Pico build does not have, and
`src/app/main.cpp` fails to compile if that setting (`MG_ENABLE_POSIX_FS`) is
ever switched on. Its log level is also set to INFO, which keeps out its
debug output, such as the SSID while joining. PicoLoco itself never logs
credentials, tokens, the client ID, the config generation, the
`Authorization` header, or any upstream request or response body. A
successful playback or device poll logs nothing.

### TLS trust bundle

`certs/roots.pem` is the only trust store for Spotify connections. The build
embeds its certificate blocks, not its comments, into
`build/<preset>/generated_certs/picoloco_roots.h`. Every upstream connection
verifies the server's chain against these roots and its certificate against
the host name; verification cannot be turned off. The bundle holds exactly
two roots:

| Root | Anchors | Expires | SHA-256 fingerprint (DER) |
| --- | --- | --- | --- |
| DigiCert Global Root G2 | `api.spotify.com` | 2038-01-15 | `CB3CCBB76031E5E0138F8DD39A23F9DE47FFC35E43C1144CEA27D46A5AB1CB5F` |
| Starfield Root Certificate Authority - G2 | `accounts.spotify.com` | 2037-12-31 | `2CE1CB0BF9D2F9E102993FBE215152C3B2DD0CABDE1C68E5319B839154DBB7F5` |

To update the bundle, for example when Spotify changes certificate
authority:

1. Find the root that anchors the host's chain, for example with
   `openssl s_client -connect api.spotify.com:443 -servername api.spotify.com -showcerts </dev/null`,
   and download that root from its CA's own repository.
2. Compare its fingerprint, from
   `openssl x509 -in root.pem -noout -fingerprint -sha256`, with the value
   the CA publishes and with your operating system's trust store.
3. Add its PEM block to `certs/roots.pem` after `#` comment lines giving its
   subject, fingerprint, expiry and source, and remove roots that no host
   needs any more.
4. Update the fingerprints in `tests/tools/test_tls_trust.py` and this
   table, then rebuild and run both `ctest --preset host` and
   `ctest --preset host-network`. The live test builds its "bundle without
   the issuing root" from the first block, so keep DigiCert Global Root G2
   first, or update `tests/adapters/spotify_tls_live_test.cpp` with it.

The build rejects a bundle that has no certificate, contains any other PEM
block (such as a private key), has base64 that does not decode, or has text
outside `#` comments and PEM blocks.

### Configuration

`config.local` in the repository root is optional and git-ignored. It holds
`KEY=VALUE` lines (blank lines and `#` comments are ignored) for
`WIFI_SSID`, `WIFI_PASSWORD`, `SPOTIFY_CLIENT_ID` and
`SPOTIFY_REFRESH_TOKEN`; `config.local.example` shows the format with
placeholder values only. Without it, the firmware builds with an empty
configuration and reports `unprovisioned`: in the console, in
`GET /api/diag`, and, in a Debug build, as `picoloco: status=unprovisioned` on
USB serial. The
build generates `picoloco_config.h` only inside `build/<preset>/generated/`,
together with `kConfigGeneration`, a SHA-256 fingerprint of the provisioned
values that changes whenever any of them changes. The fingerprint is derived
from the credentials, so treat it as sensitive too. Never commit or share
`config.local`, generated headers or credential-bearing binaries.

The Pico keeps its refresh token across restarts in two 4 KB sectors of its
4 MB flash, at offsets `0x3FD000` and `0x3FE000`, and keeps the last sector
(`0x3FF000`) free. Each of the two holds one CRC-checked record with a
sequence number, and a write always goes to the sector without the newest
valid record, so a power cut mid-write leaves the previous record intact. At
boot the newest valid record supplies the refresh token when it was saved for
the same `kConfigGeneration` as the firmware, so reflashing a build of an
unchanged `config.local` keeps the token the Pico saved. Firmware built from
a changed `config.local` (or a Pico with no valid record) uses the compiled
values instead and saves them as a new record, so reprovisioned credentials
always take effect. Changing any value, even only the Wi-Fi settings,
therefore replaces a token the Pico saved with the compiled
`SPOTIFY_REFRESH_TOKEN`. Once the Pico has logged `refresh token saved`
(see [Spotify access](#spotify-access)), that compiled token is outdated and
Spotify may no longer accept it, so run `tools/auth_helper.py` again before
rebuilding from a changed `config.local`. For the same reason, each Pico
needs its own run of `tools/auth_helper.py`: two Picos built from the same
`config.local` share one refresh token, and a renewal on one of them can
replace the token the other holds.

The firmware image itself stays clear of these sectors. The last sector stays
free because every UF2 the build produces also carries the Pico SDK's
workaround block for erratum RP2350-E10: on boards with an A2-stepping RP2350
that block can make the bootrom erase the last flash sector when you copy the
UF2, so the SDK keeps its own Bluetooth storage off that sector too. Builds of
commit `0d1909e` (story 1.4) kept the records at `0x3FE000` and `0x3FF000`. A
board flashed with one of them still reads its record at `0x3FE000`, but may
keep an old record at `0x3FF000`, which the firmware ignores; to clear just
that sector, run `picotool erase -r 0x103FF000 0x10400000` in BOOTSEL mode.
The record stores the token unencrypted, so treat the board itself as
credential-bearing; to wipe it, erase all of its flash with `picotool erase`
in BOOTSEL mode.

### Provisioning Spotify

PicoLoco plays through one shared Spotify Premium account. There is no login
or setup screen on the device; you provision it once from your PC:

1. In the [Spotify developer dashboard](https://developer.spotify.com/dashboard),
   create an app for the Web API and add the redirect URI
   `http://127.0.0.1:8888/callback` exactly (Spotify rejects `localhost`).
   No client secret is needed. While the app is in development mode, add the
   Premium account under the app's User Management unless it owns the app.
2. Run the helper and answer its hidden prompts for the app's client ID, the
   Wi-Fi SSID and the Wi-Fi password:

   ```sh
   python3 tools/auth_helper.py
   ```

   It opens Spotify in your browser, using Authorization Code with PKCE and
   requesting only `user-read-playback-state` and
   `user-modify-playback-state`. Sign in with the Premium account and
   approve. The helper listens only on `127.0.0.1`, then writes
   `config.local` with owner-only permissions (`0600`; on Windows the file
   mode does not restrict other accounts, so keep the checkout private). It
   never prints credentials and never stores access tokens.
3. Rebuild the `pico2_w` preset and flash the new UF2 (see
   [Pico 2 W firmware](#pico-2-w-firmware)).

If the helper fails (denied consent, timeout, busy port, a network error or
an unusable Spotify response), it exits non-zero with a reason and leaves any
existing `config.local` unchanged; fix the cause and run it again. If Spotify
shows an error page instead of returning to the helper (for example a wrong
client ID or an unregistered redirect URI), press Ctrl-C and run it again.
Use `--port N` if 8888 is busy (register `http://127.0.0.1:N/callback` too)
and `--timeout SECONDS` to wait longer. `--output PATH` writes elsewhere, but
the build only reads `config.local` in the repository root.

### Spotify access

Once the Pico is provisioned, online and its clock has synced, it trades the
refresh token for a Spotify access token: it posts the refresh token and the
client ID, and no client secret, to `https://accounts.spotify.com/api/token`.
The access token stays in RAM and is never written to flash. Spotify usually
grants it for an hour, and the Pico renews it 300 seconds before it expires
(or halfway through its lifetime, if Spotify ever grants less than 10
minutes). Only one Spotify request is in flight at a time, and a due renewal
goes first.

Spotify may send a new refresh token with a renewal. The Pico then uses it
straight away and saves it to flash (see [Configuration](#configuration)) on
its next pass through the main loop, a few milliseconds later, logging
`refresh token saved`. When Spotify sends no refresh token, or the same one,
nothing is written. If the save fails, the new token stays in use and the
next successful renewal saves it again. Until the new token is saved,
though, a restart (or a power cut in those few milliseconds) brings back the
previously saved token, which Spotify may no longer accept.

A failed renewal (no complete reply within 10 seconds, a DNS, connection or
TLS failure, an HTTP error, or a reply the Pico cannot use) is retried after
the same jittered backoff as Wi-Fi, growing from 1 to 60 seconds and
resetting after a success. An access token that has not expired stays in
use meanwhile. Renewals that keep failing with `reason=http_400` usually
mean Spotify no longer accepts the client ID, for example because the app
was deleted from the developer dashboard; the Pico keeps retrying, so
reprovision it with the same steps as for `auth_expired` below.

Spotify limits how often the account's app may call it as a whole, so the
Pico treats every `429 Too Many Requests`, to a renewal, either poll or a
command, as one shared wait: until it ends, the Pico sends nothing to
Spotify at all, no renewal, retry, command or poll. The wait is Spotify's
`Retry-After` in seconds, at least 1 second and at most a day; when a `429`
has none, or one that is not a plain number such as a date, it is a
jittered backoff that grows from 1 second with each `429` in a row (1, 1 to
2, 2 to 4, 4 to 8 seconds, and so on, up to 60) and starts again once a
playback poll succeeds. A later `429` can make the wait longer, never
shorter. Meanwhile the state's `status` is `rate_limited`, and its
`retry_after_s` counts the seconds left; commands are refused with `429`
`RATE_LIMITED`, and a command that was accepted but is still waiting when
its 5 seconds run out fails with `RATE_LIMITED` (see [Console](#console)).
The command that got the `429` fails with `RATE_LIMITED`, and so does one
waiting for a renewal that got one. A renewal's own retry waits its
`Retry-After` too, or without one its own backoff delay, so it can go a
little after the shared wait ends.

If Spotify rejects the refresh token (`invalid_grant`), the Pico logs
`spotify authorization expired; reprovision the Pico`, stops using both
tokens (the saved refresh token stays in flash) and sends nothing more to
Spotify until it restarts. Its status then reads `auth_expired`, and a Debug
build's status line `picoloco: status=auth_expired`. Spotify does this when the app's access was
removed from the Spotify account, and also when the refresh token reaches the
end of its
[lifetime](https://developer.spotify.com/documentation/web-api/tutorials/refreshing-tokens):
refresh tokens expire 6 months after you approve the app in
`tools/auth_helper.py`, and renewals do not extend that, so expect
`auth_expired` about every 6 months even if nothing else changes. To recover:

1. Run `tools/auth_helper.py` again (see
   [Provisioning Spotify](#provisioning-spotify)).
2. Rebuild the `pico2_w` preset and flash the new UF2.

The new `config.local` changes `kConfigGeneration`, so its refresh token
replaces the saved one. A plain restart without reprovisioning keeps the
saved token: the Pico tries it once more, Spotify rejects it again, and the
Pico is back at `auth_expired` with no further attempts.

### Console

Once the Pico is online, open `http://picoloco.local/` in a browser on the
same network, or `http://<a.b.c.d>/` with its IP address where mDNS does not
work (see [Wi-Fi, mDNS and time](#wi-fi-mdns-and-time)). There is no login: anyone on the LAN can
open it. The console shows what the shared Spotify account is playing: the
track's title, artist and cover, whether it is playing or paused, the output
it plays on, and the elapsed time and duration. Progress advances every
second while the track plays and stops at its end. When Spotify has no cover
for the track, or the cover does not load, the console draws a generated
cover in the theme's colors, always the same design for the same track. Use
a current Safari, Chrome or Firefox.

For Home-screen Lite, open the console in iOS Safari, choose **Share → Add to
Home Screen**, and enable **Open as Web App** if offered. Launch PicoLoco from
the resulting icon. On Android or desktop, use the browser's shortcut option
if available; it may open a tab. The LAN HTTP console does not work offline.

To verify on a Pico after flashing, add the shortcut and relaunch it on iOS
and on any other browser that offers one. Clear the cache in two browsers,
reload both consoles at the same time, and check that both render and poll.
Check the network log for failed console requests: the page and its three
core subresources must succeed, and a browser may request up to two more
resources for the shortcut (manifest and icon).

Every mutating console API `POST` must include
`X-PicoLoco-Request: 1`; the console adds it automatically. A cross-origin
browser can send a simple `POST` without the marker, but PicoLoco rejects it
without side effects. A request carrying the marker requires a CORS preflight,
which PicoLoco does not approve. This public marker is only a browser
cross-origin safeguard, not authentication: it does not protect the API from
other LAN clients. API
clients that send these `POST`s directly must include the header too.
Missing-marker `POST`s and `OPTIONS` preflights to mutating routes get an
empty `403` with no CORS permission; other unsupported methods keep their
usual `404`.

At the top of the console, the header shows the PicoLoco name, a "Buy me a
coffee" link (to the author's Buy Me a Coffee page, in a new tab; just the
cup on screens 420 px wide or less) and the theme button. Above the cover, a
status light sits before the `Now Playing` or
`Paused` label and repeats what the lines under the cover say in words (see
below): green and pulsing while a track plays; peach before the first state,
while the Pico is `starting`, while playback is paused, and while Spotify
asks the Pico to slow down; off with nothing playing or no active output;
and red whenever those lines report a failure in red, as while the console
can't reach the Pico, Spotify isn't responding, or the Pico's Spotify access
has expired. It stays red while the failure lasts, and a command or a switch
of output that is still waiting never changes it.

The theme button, or `T`, switches between two Catppuccin themes: Macchiato,
which is dark and the default, and Latte, which is light. The button shows a
moon in Macchiato or a sun in Latte, beside its `T` key, and the message at
the bottom of the page names the theme it switched to, `Catppuccin Macchiato`
or `Catppuccin Latte`. The browser remembers Latte for the address the console
was opened at, so `http://picoloco.local/` and `http://<a.b.c.d>/` each keep
their own choice, and a reload opens straight in it; a browser that blocks
storage starts in Macchiato on every load. The theme is only in the browser,
never sent to the Pico, and the button works in every state and in both
modes. `T` works wherever focus is, even on a button or the fader, except in
a form field, with Ctrl, Cmd or Alt held, or when the key repeats.

On screens 840 pixels wide or wider, the console widens to up to 1040 pixels
and puts its two bays side by side, the stage on the left and the controls
on the right, at equal heights; on narrower screens they stack in one column
up to 440 pixels wide, the stage first. No width from 320 pixels up scrolls
sideways. Where the browser can't blur what is behind the glass, the console
is drawn solid instead.

Behind the console, the cover the sleeve shows fills the window, blurred and
faded, and its color tints the glow under the record, the glow of the
progress bar and the vignette over that backdrop. The color is the generated
cover's own while one shows; otherwise the browser samples it from Spotify's
cover image, which it loads a second time, usually from its cache; until
then, and when it can't, as when the image server doesn't allow reading its
pixels, the color is the theme's mauve. A theme switch redraws a generated
cover, and its color, in the new theme's palette, and moves the mauve with
it, but keeps a sampled color and never reloads Spotify's image. A cover
that fails to load, or can't be sampled, never holds the console up: the
generated cover and its color need nothing from the internet.

The title and artist lines under the cover say what the Pico's state is
when there is no track to show, and when something stops the music, with
the artist line in red for a failure. Unless a track is playing, the vinyl
stays tucked in, the five bars under it rest low and still, and the label
says `Paused`.

- `Connecting…` / `picoloco.local` until the first state, and while the Pico
  is `starting`.
- `Spotify Idle` / `Pick a speaker below to start.` with nothing playing
  (`idle`).
- `Spotify Idle` / `No speaker is active — pick one below.` when no output
  is active (`no_active_device`); the Devices card still works.
- `Spotify isn't responding` / `Retrying…`, in red, while the Pico cannot
  get an answer from Spotify (`offline` or `spotify_unavailable`); the
  transport keys, mute and the fader are disabled. The Pico keeps trying,
  and the console says `Back online` once a poll succeeds.
- `Spotify needs re-authorizing` / `George has to update the Pico.`, in red,
  when the Pico's Spotify access has expired or it was never provisioned
  (`auth_expired` or `unprovisioned`; see
  [Spotify access](#spotify-access)). Every control is disabled, and the
  console keeps reading the state every 2.5 seconds, but nothing on the
  page retries.
- `Can't reach picoloco` / `Check the Wi-Fi. Retrying…`, in red, while the
  console gets no state from the Pico at all: no answer within 5 seconds, an
  error status, or a reply that is not a state. Everything else stays as
  last shown, the progress stops where it was, and every control, the
  device cards included, is disabled. The console asks again 2.5 seconds
  later, then waits twice as long after each further failure, 5, 10 and 20
  seconds, up to 30; `↻ Sync`, or showing the tab again, asks at once. The
  first state that arrives says `Back online` at the bottom of the page,
  unless it is one of the other two failures, which the message names
  instead (see below).
- When the active output is one Spotify won't let PicoLoco control, the
  artist line says `<name> can't be controlled from here.` under the usual
  title, and the transport keys, mute and the fader are disabled.

As the lines turn to one of the three failures in red, the message at the
bottom of the page says them too, in one sentence, such as `Can't reach
picoloco. Check the Wi-Fi. Retrying…` or `Spotify needs re-authorizing.
George has to update the Pico.`, even as the first state after a load, in
place of `Connected to Live Pico API`. It says it once: reads that show the
same lines again add nothing, while a failure that turns into another of
the three is said again.

When Spotify asks the Pico to slow down (`rate_limited`), the track stays
on screen, the message at the bottom says `Spotify asked us to slow down —
retrying in <n>s.` as the wait begins, and the controls and the device
cards stay disabled until it ends.

Below the progress, the Controls card has Previous, Play/Pause and Next.
Click them, or press `Space` for Play/Pause, `←` for Previous and `→` for
Next. The shortcuts do nothing while you type in a form field, while Ctrl,
Cmd or Alt is held, or when a key repeats, and a button you focused with the
keyboard keeps `Space` for its own click; a mouse click leaves no key
focused, so `Space` still means Play/Pause. All three keys work while a track
plays or is paused on an active output that Spotify lets PicoLoco control;
when that output is active with nothing playing, only Play/Pause works, and
at any other time, as with no active output, they are disabled and their
shortcuts do nothing. A press marks its key pending, and a short message at
the bottom of the page says `Sending…`, then `Sent — waiting for Spotify…`
once the Pico has accepted the command. Neither means done: Play/Pause keeps
its icon and label, and nothing else changes, until a later poll shows that
playback changed. The Pico polls as soon as Spotify takes the command, and
the console then confirms it with `Playing`, `Paused`, `Next: <title>` or
`Previous: <title>`. Without confirmation it says `Still waiting for
Spotify…` after 3 seconds; after 10 seconds it gives up and shows a failure
note under the controls, such as `Next didn't go through — Spotify didn't
confirm it.` A command the Pico refuses or Spotify rejects shows the note at
once with the reason, for example `Previous didn't go through — Spotify won't
let PicoLoco control this device.` The exception is a play or pause that
Spotify rejects: Spotify refuses to pause a paused player or resume a playing
one, so the console keeps waiting for the state it asked for, confirms the
press once a poll shows that state, and shows Spotify's refusal only if it
never does, after 10 seconds. The note stays after the message at the
bottom has gone, until this console's next confirmed command. A press while
another is pending replaces it on that console, so the newest press wins, but
a command the Pico has already sent to Spotify still finishes. Spotify shows
a pause a few seconds after it acts on it, so Play/Pause pressed again while
its play or pause is still pending sends the opposite command: the second
press undoes the first rather than repeating it.

The console judges a command by what later polls show, so it can be wrong.
It never confirms Next or Previous on a podcast episode, which the state
shows without a track, nor a Previous that restarts a track it was less than
about 2 seconds into; both end in the failure note even when Spotify did as
asked. A change made elsewhere at the same moment, such as a track ending
just after Next, can confirm a command that changed nothing.

Below the controls, the Volume card shows the active output's volume, such
as `74%`, or `Muted` at 0, with a mute key and a fader. Drag the fader, or
focus it with Tab and press `←` or `↓` for 5% less, `→` or `↑` for 5% more,
`Home` for 0 and `End` for 100; while the fader has focus, the arrows move it
instead of pressing Previous or Next, and a drag leaves it unfocused. Once
the volume can't be set, a fader that still has focus leaves `←` and `→`
to Previous and Next again, as it can't be moved then. Click
the mute key, or press `M`, to mute: muting sets the volume to 0, and
unmuting goes back to the level before, or to 50% when the console knows
none, as when it was opened on a muted output. `M` works wherever focus is,
except in a form field, with Ctrl, Cmd or Alt held, or when it repeats, and
it does nothing in the middle of a drag. The fader and the number follow
your hand or the keys at once, and the console sends the level to the Pico
120 milliseconds after you stop, and at once when you let go or mute. The
number stays peach and underlined with dots, and a mute key you pressed
keeps a peach border, until a
later poll shows Spotify at that level; then the number turns mauve, or red
for `Muted`, and a mute or unmute is confirmed at the bottom of the page with
`Muted` or `Volume <n>%`. A newer change on the same console replaces the
one in progress. If the Pico refuses the change or Spotify rejects it, or no
poll confirms it within 10 seconds, the fader goes back to the level Spotify
reports and the message at the bottom says why, as in `Volume change didn't
go through — Spotify can't set this device's volume.`, or begins `Mute
didn't go through` or `Unmute didn't go through`; a volume failure leaves the
note under the controls alone. Whenever the volume can't be set, the number
reads `—`, the fader and the mute key are disabled, a screen reader hears
the fader's value as `Not available`, and a line under them
says `Volume not available on this device.`: before the first state arrives,
with no active output or a restricted one, when the active output can't have
its volume set or reports none, whenever the state's `status` is anything
but `playing`, `paused` or `idle`, as while the Pico is starting or not
authorized, and while the console can't reach the Pico.

The console confirms a volume change by the level a later poll shows, so it
can be wrong too. An output that rounds levels to its own steps, turning 70
into 69, is confirmed at the level it reports, which the fader then shows;
one that takes the command but ignores it ends with `Spotify didn't confirm
it.` after 10 seconds; and a change made elsewhere at the same moment can
confirm one of this console's.

Below the volume, the Devices card lists the outputs Spotify can play on,
such as phones, computers and speakers with Spotify open, under a count such
as `3 available`, in two columns, or in one on screens 350 pixels wide or
narrower. Each card shows the output's type icon, its name, and a
line that says `Active` for the one playing, `Restricted` for one Spotify
won't let PicoLoco control, or otherwise its type; the active card is mauve
with a green light. Before the first state arrives the card says `Looking for
devices…`, and with no outputs `No devices found — open Spotify on your
phone, computer, or speaker.` Click or tap a card, or press `Space` or
`Enter` on a focused one, to move playback to that output and start it
playing there: the card turns peach and says `Connecting…`, and the message
at the bottom says `Switching to <name>…`. The card becomes `Active`, and the
message says `Playing on <name>`, only once a later poll shows Spotify
playing on it. If the Pico refuses the switch or Spotify rejects it, the
message says why, as in `Couldn't switch to Kitchen — Spotify won't let
PicoLoco control this device.`; with no confirmation within 10 seconds it
says `Couldn't switch to <name>.` Either way the card goes back to how it
was, and the output that was playing stays `Active`. A click on the active
card, or on the one already connecting, does nothing, and one on another
card replaces the switch in progress. A restricted card shows a lock instead
of a light, and a click on it only says `<name> can't be controlled from
here.` A screen reader hears it as unavailable, described by that same
sentence. The cards can't be used while the Pico is offline, rate limited or
not authorized, or while the console can't reach it. While the Pico is not
authorized or not provisioned, the card shows no line and no count: it lists
nothing then, and opening Spotify somewhere would not help.

The list is only as fresh as the Pico's last device poll: an output where
Spotify was just opened can take up to 10 seconds to appear, and one that
closed as long to go. Spotify can list an output without an ID, which
playback cannot be moved to; the console leaves it out unless it is the
active output. And when Spotify gives an output a new ID, as some do when
they restart, a switch to it is never confirmed and ends with `Couldn't
switch to <name>.` even if the music moved.

At the bottom of the console, the `Debug` dock opens and closes a drawer;
while the drawer is closed, Tab skips the buttons in it. The drawer holds a
switch between `Live Pico API` and `Simulator`, `↻ Sync`, a status banner
and `Last Payload` (see below). Every load
starts in Live, where the console shows the Pico's state and its controls
act on Spotify through the Pico: the dock's pill says `Live` in mauve, and
once the first state arrives the message at the bottom says `Connected to
Live Pico API`, unless that state is one of the three failures, which the
message names instead. Simulator is a demo that runs inside the page: the
console talks to a pretend Pico with four demo tracks and six demo outputs,
starting on `Pneuma` by `Tool`, playing on `MacBook Pro M4` at 74%. Every
control works as in Live, with the same pending and confirmation steps, but
nothing reaches the Pico or Spotify. In Simulator the dock's pill says
`Simulator` in green, a `Simulator` tag sits beside the status label so
nobody mistakes it for real playback, and the message says `Simulator mode
active`.
Switching either way quietly drops whatever the old mode had in progress, a
state request, a command, a switch of output, a volume change or a drag, and
clears the failure note, the message at the bottom and the drawer's last
error and payload; the console shows `Connecting…` until the new mode's
first state arrives. The mode is never remembered: reloading the page goes
back to Live.

`↻ Sync` asks for a fresh state now. In Live it first asks the Pico to poll
Spotify straight away (`POST /api/sync`), then reads the state; in Simulator
it asks the pretend Pico the same way. When a read is already on its way,
Sync waits for that one instead, and pressing it again while it waits does
nothing more. Once the state arrives the message says `Synced with
picoloco.local`, or in Simulator `State refreshed`, unless that state begins
one of the three failures, which the message names instead; without it,
`Sync didn't go through — <reason>`, such as `PicoLoco didn't answer.` A
Sync's own read usually shows the Pico's state from just before its polls
finish; what they fetched shows on the next read, about 2.5 seconds later.

Beside the mode pill, the dock's status pill shows the console's last
exchange with the Pico, of any kind: `Connecting…` before the first, then
the answer's code and time, such as `200 OK (12ms)` or `202 Accepted (40ms)`.
It is red for `Unreachable (<ms>ms)`, when no answer came, and for an error
code such as `409 Conflict (35ms)`. After any other answer it names the
state's status instead when that is `unprovisioned`, `auth_expired`,
`offline` or `spotify_unavailable`, in red, or `starting`, in peach; while
Spotify asks the Pico to slow down it reads `Rate limited · <n>s` in peach
and counts down every second. A command's answer stays in the pill until
the next read of the state.

Under the switch and Sync, the drawer's status banner says how the console
stands with the Pico. It reads `Connecting to picoloco.local…` in peach
until the first state, then `Connected to picoloco.local: <status> (seq <n>,
age <ms> ms).` in green; in peach while the Pico is `starting` or rate
limited, with the seconds until its next request; and in red when the last
read of the state failed, as `GET /api/state failed: no answer. The console
keeps trying, waiting longer after each failure, up to 30 s.`, or with
`HTTP <code>` or `not a v1 snapshot`, or when the Pico is `unprovisioned`,
`auth_expired`, `offline` or `spotify_unavailable`, with what to do: for the
first two, run `tools/auth_helper.py` on the PC, then rebuild the `pico2_w`
preset and flash the new UF2. In Simulator it says that nothing is sent to
picoloco.local. Below it, `Last error: <text>` keeps the last thing that went
wrong after its message at the bottom has gone: the text of any red message,
the first of a run of failed reads, as `GET /api/state failed: no answer.`,
or `The Pico reported <status>.` when one of those four statuses begins. The
red message that names a failure on the main surface as it begins, such as
`Can't reach picoloco. Check the Wi-Fi. Retrying…`, is not kept there: the
drawer keeps the detail behind it instead. A success never clears it; only
switching modes does.

`Last Payload`, beside the banner on screens 840 pixels wide or wider and
under it on narrower ones, shows the last body the console read from the
Pico, with its method, path and code, such as `GET /api/state · 200`, but
never a query string. The JSON is indented, with keys in lavender, strings
in green, numbers in peach, and `true`, `false` and `null` in mauve, and
scrolls inside its box. Only a body the console reads appears there, so a
read of the state that gets an error status, or no answer, leaves the last
one. Screen readers skip the status pill, and announce none of the drawer's
changes: the banner and `Last Payload` change quietly. They know the box as
the `Last Payload` region, which Tab reaches while the drawer is open, so it
scrolls from the keyboard too.

The console can be used from the keyboard alone. Tab goes through the
controls in reading order: the theme button; the transport keys and the mute
key while they work, the fader while the volume can be set, and the device
cards while an output can be picked, restricted ones included; then the
`Debug` dock and, while the drawer is open, `Live Pico API`, `Simulator`,
`↻ Sync` and `Last Payload`. Whatever has keyboard focus shows a 2-pixel
ring around it in the theme's focus color, lavender in Macchiato and a
darker blue in Latte; a click or a tap shows none. Screen readers hear each
control's name and state, such as whether Play/Pause plays or pauses, a key
is waiting for Spotify, or mute is on, and the message at the bottom of the
page is the one part of the page they announce as it changes. Besides what
it says of this console's own actions and mode, it says a failure on the
main surface as it begins and `Back online` as it ends (see above), and
`Now playing <title> by <artist>`, or `Now playing <title>` without an
artist, when the track changes without this console asking, as when someone
skips on their own phone or a track ends. That last message waits its turn:
it is not said with the first state after a load or a switch of modes, nor
when the message already says something else for the same state, nor while
one of this console's commands or switches of output is still waiting. Once
a message has gone, it is emptied, so a screen reader finds nothing stale
there and hears the same message again the next time it comes. When the
system asks for reduced motion, nothing on the page moves: the vinyl neither
slides nor spins, the bars and lights stay still, and the keys, the drawer,
the message, the progress bar and theme switches change at once. Latte draws
text in a status color, and secondary text, darker than the palette's own
hues, so they read well on its light glass, while the lights, borders and
glows keep the palette; the drawer's JSON keys and route tag keep their
lavender and pink. Everything you can tap or click is at least 44
pixels each way, except the drawer's mode buttons and `↻ Sync`.

Each open console asks the Pico for the current state about every 2.5
seconds, each time after the previous answer arrived, and once more straight
away when the Pico accepts one of its commands. While it gets no state, it
waits longer after each failure, up to 30 seconds (see above), and goes
back to 2.5 seconds with the first state. While the console's tab is
hidden, as behind another tab or in a minimized window, it asks for nothing,
though an answer already on its way still updates the page; as soon as the
tab is shown again it asks at once. A command still waiting for confirmation
while the tab is hidden is not checked, so it ends as unconfirmed if its 10
seconds pass meanwhile. Browsers never talk to Spotify themselves: the Pico
polls Spotify's playback state about 2.5 seconds after the previous playback
poll finished, and the list of outputs about 10 seconds after the previous
device poll finished, one request at a time and only while a console has
asked for the state in the last 60 seconds. When both are due, the device
poll goes first. With no console open, or with every console's tab hidden,
it stops polling a minute later; the next console to ask starts it again,
and shows the last state the Pico had until the first new polls a moment
later. A failed poll is retried after the same jittered backoff as renewals,
but never sooner than 2.5 seconds, or 10 for the device poll, and a `429` to
any request holds both polls, and everything else, until the shared
rate-limit wait has passed (see [Spotify access](#spotify-access)). Once
Spotify accepts a command, or a console asks for a Sync, both polls are
requested early, with the device poll first when both are due, and they go
after any renewal or command already waiting. A forced request cannot make a
poll send sooner than 2.5 seconds after the previous send of that same kind;
repeated requests coalesce, and the shared rate-limit wait remains the lower
bound, whether set by `Retry-After` or the fallback backoff. This does not
change the normal playback cadence of 2.5 seconds or device cadence of 10
seconds. A poll already on its way counts for its kind: a Sync during the
playback poll sends no second one, and the next playback poll still waits
2.5 seconds after it finishes. Only the playback poll says which output is
active, so the active-output change appears when that poll next runs; the
device poll refreshes the output list. When a request to Spotify fails, the Pico keeps the last
track, outputs and position, so `age_ms` keeps growing, but its `status`
says why: `offline` when it got no answer through a DNS, connection or TLS
failure, or could not connect at all, and `spotify_unavailable` for no
complete answer within 10 seconds, a `5xx`, or any other answer a renewal
or a poll cannot use. The last failure decides which, and only a playback
poll that succeeds ends it, since only that one confirms what is playing; a
command Spotify refuses for its own reasons changes nothing. A Wi-Fi drop
with nothing on its way to Spotify records nothing, so a console that
reaches the Pico again first sees the last state, with its age. A Debug
build's USB serial status line shows the state's `status`, whatever it is,
such as `status=playing` or `status=offline`, so it also changes when a
request fails or a rate-limit wait ends, even with no console open.

The console's files come from `web/`. The build gzips every file there,
except dot files, into `build/<preset>/generated_web/picoloco_web_fs.c` and
links it into the firmware, so flashing a new build also updates the
console. The Pico serves only these gzipped copies, with
`Cache-Control: no-cache` and an ETag that changes with the content, so
browsers check for a newer copy on every load and never keep a stale
console; a browser that does not accept gzip gets `404`. The console loads
nothing from the internet except the cover images Spotify links to: the
page's Content-Security-Policy lets it load only the Pico's own files plus
https images, and it sends no referrer with those cover requests. The Pico
serves at most 6 connections at once and closes each one after its
response.

`GET /api/state` returns the Pico's cached snapshot as JSON, version 1 of the
console API (`"v":1`): `status`, `seq` (goes up whenever the snapshot
changes, commands and the status included), `age_ms` (milliseconds since
the last successful playback poll), `retry_after_s`, `track` (`title`,
`artist`, `cover_url` and `duration_ms`, or `null`), `progress_ms`,
`active_device_id`, `volume` (`supported` and `percent`), `devices` and
`commands` (the newest `transport`, `volume` and `device` command, each
`null` before the first). `devices` is the device
poll's list, at most 16 outputs in Spotify's order, each `{"id","name",
"type","active","restricted","supports_volume"}`; the output the playback
poll reports takes the place of the entry with its ID, or goes first when
none has it, and is the only one that can be `active`. With nothing playing,
none is active. `status` is the first of these that applies:
`unprovisioned` or `auth_expired`, which last until the Pico restarts;
`rate_limited` while the shared rate-limit wait is pending, with
`retry_after_s` the whole seconds left, rounded up (it is `0` in every other
status); `offline` or `spotify_unavailable` after a failed request, until a
playback poll succeeds (see above); `starting` until the first successful
playback poll; and otherwise what the last one showed: `idle` with nothing
playing, `no_active_device` when Spotify reports no active output, with
`track` `null`, `progress_ms` `0`, `volume` `{"supported":false,
"percent":null}` and any output it named listed as not active, or
`playing` or `paused`. `age_ms` is `0` until the first successful playback
poll. It answers only `GET`, any other method gets `404`, and a `GET` always
answers `200` with `Cache-Control: no-store`, never makes the Pico contact
Spotify, and never contains tokens or other credentials.

`POST /api/play`, `/api/pause`, `/api/next` and `/api/prev` ask Spotify to
play, pause, skip to the next track or go back, on whichever output is active
when the command reaches Spotify; the query and the body are ignored. The
Pico checks the command against its cached snapshot and answers at once,
without contacting Spotify: `202` with `{"v":1,"command_id":<n>}` when it
queued the command, where IDs count up from 1 each boot, or an error,
`{"v":1,"error":{"code":"<CODE>","message":"<text>"}}`, whose message is
plain text a person can read. The codes are `503` `STARTING` (no successful
poll yet), `UNPROVISIONED`, `AUTH_EXPIRED` or `OFFLINE`; `429`
`RATE_LIMITED`, with a `Retry-After` header and `retry_after_s` inside
`error`; `404` `NO_ACTIVE_DEVICE`; and `409` `RESTRICTED_DEVICE`, when
Spotify won't let anyone control the active output. `OFFLINE` answers while
the state's `status` is `offline`, and `RATE_LIMITED` while it is
`rate_limited`, its `Retry-After` and `retry_after_s` the seconds left of
the wait, as the state counts them; `spotify_unavailable` refuses nothing,
since Spotify may answer the next request. Only these replies to `POST`
carry `Cache-Control: no-store`: an `OPTIONS` preflight gets an empty `403`
without CORS headers; any other unsupported method on these paths gets the
console's usual `404`, as for a missing file. In the state,
`commands.transport` is `{"id","kind","state","error"}`: `kind` is `play`,
`pause`, `next` or `prev`, and `state` goes from `queued` to `sent` to `done`
or `failed`, or from `queued` straight to `failed` when the Pico never sends
it. `done` means Spotify accepted the command, not that playback changed;
only a later poll shows that. A `failed` command's `error` is
`{"code","message"}`, with one of the codes above or `UPSTREAM_TIMEOUT` or
`UPSTREAM_REJECTED`; otherwise `error` is `null`. A newer command replaces
one that is still queued, which is then never sent, while one already sent
always finishes. The Pico sends one request to Spotify at a time: a due
token renewal first, then the retry of a request that got a `401` and waited
for that renewal, then commands, oldest first, then any due device poll, then
any due playback poll, and none at all during a rate-limit wait. A command not
sent within 5 seconds of being accepted fails with `UPSTREAM_TIMEOUT` rather
than change playback late, even one waiting for its retry after a `401`, or
with `RATE_LIMITED` when a rate-limit wait held it back.

`POST /api/device?id=<id>` asks Spotify to move playback to the listed
output whose ID is exactly `<id>`, URL-encoded as in
`encodeURIComponent()`, and to start playing there; the body is ignored. The
Pico checks it against its cached snapshot in this order and answers at
once, without contacting Spotify: `400` `BAD_REQUEST` when `id` is missing,
empty, badly encoded or longer than 64 bytes; then the status, as for the
other commands, with `503` `STARTING`, `UNPROVISIONED`, `AUTH_EXPIRED` or
`OFFLINE`, or `429` `RATE_LIMITED`; then `404` `NO_ACTIVE_DEVICE` when no
listed output has that ID, or `409` `RESTRICTED_DEVICE` when it is
restricted; otherwise `202` with `{"v":1,"command_id":<n>}`. Unlike the
other commands it needs no active output, and the output that is already
active is accepted too. An `OPTIONS` preflight gets an empty `403` without
CORS headers; other unsupported methods get `404`. In the
state, `commands.device` is `{"id","kind","state","error"}`, with `kind`
`device` and no ID of its own target, and goes through the same states as
`commands.transport`. Just before sending it, the Pico checks that the
output is still listed and not restricted, else it fails unsent with
`NO_ACTIVE_DEVICE` or `RESTRICTED_DEVICE`; then it sends Spotify's Transfer
Playback, `PUT /v1/me/player` with `{"device_ids":["<id>"],"play":true}`.
`done` means Spotify took the transfer; only a later playback poll shows the
output active.

`POST /api/volume?percent=<n>` asks Spotify to set the active output's
volume to `<n>` percent, a whole number from 0 to 100; the body is ignored.
The Pico checks it against its cached snapshot in this order and answers at
once, without contacting Spotify: `400` `BAD_REQUEST` when `percent` is
missing, empty, badly encoded, longer than 3 characters, not all digits or
above 100 (`007` is 7); then the status and the active output, as for the
transport commands, with `503` `STARTING`, `UNPROVISIONED`, `AUTH_EXPIRED` or
`OFFLINE`, `429` `RATE_LIMITED`, `404` `NO_ACTIVE_DEVICE` or `409`
`RESTRICTED_DEVICE`; then `409` `VOLUME_UNSUPPORTED` when the active output
doesn't let Spotify set its volume or reports none, as the state's
`volume.supported` `false` or `volume.percent` `null` shows; otherwise `202`
with `{"v":1,"command_id":<n>}`. An `OPTIONS` preflight gets an empty `403`
without CORS headers; other unsupported methods get `404`.
In the state, `commands.volume` is `{"id","kind","state","error"}`, with
`kind` `volume` and not the level, and goes through the same states as
`commands.transport`. Just before sending it, the Pico checks again that
there is an active output, that it is not restricted, and that its volume
can be set and is known, else the command fails unsent with
`NO_ACTIVE_DEVICE`, `RESTRICTED_DEVICE` or `VOLUME_UNSUPPORTED`; then it
sends Spotify's Set Playback Volume,
`PUT /v1/me/player/volume?volume_percent=<n>`, with no body and no
`device_id`, so it sets whichever output is active when it reaches Spotify.
`done` means Spotify took the level; only a later playback poll shows it in
`volume.percent`. The Pico keeps no mute state: to the Pico, muting is a
volume of 0, and the console remembers the level to unmute to.

`POST /api/sync` asks the Pico to poll Spotify now, as `↻ Sync` does: both
polls are requested early, with the device poll first when both are due, as
when Spotify accepts a command. Neither kind can be sent sooner than 2.5
seconds after its previous send; repeated Syncs coalesce, and the shared
rate-limit wait remains the lower bound, whether set by `Retry-After` or the
fallback backoff. It always answers `202` with `{"v":1}` and `Cache-Control: no-store`,
whatever the state, and the query and the body are ignored; it never contacts
Spotify itself, queues no command, and leaves the state's `seq` alone. A poll
of either kind already in flight counts for its kind, and polling remains
paused while the Pico is `unprovisioned` or `auth_expired`, or unless a
console has read the state with `GET /api/state` in the last 60 seconds: a
Sync is not a read. An `OPTIONS` preflight gets an empty `403` without CORS
headers; other unsupported methods get `404`.

`GET /api/diag` returns the Pico's diagnostics, version 1 of the report
(`"v":1`), as JSON without white space; open `http://picoloco.local/api/diag`
in a browser, or fetch it with `curl`. Its fields, in this order, are
`uptime_ms` (milliseconds since the Pico started); `reset_reason`, why it last
started: `watchdog` after the firmware's 8-second watchdog ran out, because
a pass of its main loop hung or crashed, in a `panic()` or a fault (see
[Pico 2 W firmware](#pico-2-w-firmware)),
`reboot` after any other watchdog reset, `run_pin` after a reset from the
RUN pin, `debugger` after
one from a debugger, `glitch` after a supply glitch,
`brown_out`, `power_on` or `unknown`; `wifi`, which is `off` until Wi-Fi has
started (never without credentials, or after its driver failed), `online`
while the Pico has an address, else `joining`; `sntp`, `synced` once the clock
has synced, else `waiting`; `spotify`, the state's `status`; `backoff`, how
each retry schedule stands: `rate_limit` (the shared wait after a `429`),
`time_sync`, `token` (the renewal), `playback` and `devices` (the two
polls), each `{"failures","retry_in_ms"}`: its failures in a row since its
last success (for `rate_limit`, the `429`s since the last successful
playback poll) and, while there are any, the milliseconds until its own
next attempt is due, `0` once it is; otherwise `0` (while `rate_limit`
counts down nothing goes to Spotify, whatever the other entries say, and
Wi-Fi's own backoff is left out, since nothing can read the report while
Wi-Fi is down); `memory`,
with `static_bytes` (the RAM its static data takes), `stack_high_water_bytes`
(the deepest the main stack has gone since it started), `heap_high_water_bytes`
(the most heap ever taken from the system, which is never given back) and
`heap_in_use_bytes` (the heap in use now); `connections`, with `inbound` (the
console connections open now, the one asking included) and `outbound` (the
connections to Spotify open now, 0 to 2); `upstream`, the last 20 requests to
Spotify, oldest first, each
`{"at_ms","method","path","status","failure","duration_ms"}`: when it ended,
its method and its path without the query, its HTTP status, or `null` with a
`failure` of `timeout` or `connection` (`failure` is `null` otherwise), and
the milliseconds since it was sent, `0` for a connection that could not be
made; and `log`, the 4 KB [log](#log), oldest first, each
`{"at_ms","level","text"}`. It always answers `200` with `Cache-Control:
no-store`, and any other method gets `404`. It is not a read: it never makes
the Pico poll or contact Spotify, and it never contains credentials, tokens,
the client ID, request headers, request or response bodies, or query strings.

`POST /api/debug/hang` exists only in a Debug firmware, to check the
watchdog (see [Verifying on a Pico](#verifying-on-a-pico)). It answers `202`
with `{"v":1}` and `Cache-Control: no-store`, whatever the query and the
body. Once its connection has closed, whether or not that answer reached
the client, the Pico stops serving and polling, and its watchdog resets it
about 8 seconds later; the next `GET /api/diag` then reports `reset_reason`
`watchdog`. A request cut
short does nothing, and any other method on this path gets `404`. A Release
firmware answers `404` to `POST /api/debug/hang` too, as to any unknown
path.

## License

PicoLoco's own code is licensed under the MIT License in [`LICENSE`](../LICENSE).
That license does not cover what comes from other projects, which keeps its
own terms: Mongoose, in [`third_party/mongoose/`](../third_party/mongoose/);
`pico_sdk_import.cmake`, an unmodified copy of the Raspberry Pi Pico SDK's
file, under the BSD-3-Clause notice it carries; the CA root certificates in
`certs/roots.pem`; and the console's icons, described below.

The firmware is not MIT-only. It links Mongoose 7.24, by Sergey Lyubka and
Cesanta Software Limited. Mongoose is dual-licensed under the GNU General
Public License version 2 only or a commercial license from Cesanta, and
PicoLoco uses it under GPLv2. Every firmware binary built from this
repository is therefore **GPLv2-encumbered**. That covers Release and Debug
builds, and a `.uf2`, `.elf`, `.bin` or `.hex` file as well as a Pico flashed
with one. Such a binary may be distributed only under the terms of the
GPLv2, whose full text is in
[`LICENSES/GPL-2.0-only.txt`](../LICENSES/GPL-2.0-only.txt), unless the
distributor holds a commercial Mongoose license. GPLv2 asks a distributor to
give recipients a copy of it, to pass on the license notices and to make the
complete corresponding source code available.

Mongoose's copyright and license notice is
[`third_party/mongoose/LICENSE`](../third_party/mongoose/LICENSE), repeated at
the top of `mongoose.c` and `mongoose.h`. That notice belongs to Mongoose's
authors, not to PicoLoco, and the MIT License does not cover Mongoose. It
stays unmodified, separate from PicoLoco's MIT statement, and the SHA-256
table in [`third_party/mongoose/README.md`](../third_party/mongoose/README.md)
pins the three vendored files. The notice only points to the GPLv2, but the
GPLv2 asks for its full text to go with every copy of the source, so the
repository carries it, unmodified, in `LICENSES/GPL-2.0-only.txt`.

The console's icons, drawn inline in `web/index.html` and `web/devices.mjs`,
come from two icon sets. From
[Feather](https://github.com/feathericons/feather), by Cole Bemis, under the
MIT License: volume-1, volume-2, volume-x, skip-back, skip-forward and
chevron-down on the page, and monitor, smartphone, speaker, cast and lock on
the device cards. From [Lucide](https://github.com/lucide-icons/lucide), by
Lucide Icons and Contributors, under the ISC License: pause, bug, moon,
sun and coffee. Their notices are [`LICENSES/Feather-MIT.txt`](../LICENSES/Feather-MIT.txt)
and [`LICENSES/Lucide-ISC.txt`](../LICENSES/Lucide-ISC.txt), each project's
`LICENSE` file copied unmodified.

A firmware binary also contains other parts, each under its own terms:

- the code that Mongoose bundles for its TLS, from BearSSL by Thomas Pornin
  and from P256-Cortex-M4 by Emil Lenngren and Shortcut Labs AB, both under
  the MIT license, with their notices inside `mongoose.c`;
- the console's Feather and Lucide icons, under the MIT and ISC licenses;
- parts of the Raspberry Pi Pico SDK: the SDK's own code, under BSD-3-Clause
  (`LICENSE.TXT` in the SDK); TinyUSB, under MIT (`lib/tinyusb/LICENSE`); the
  CYW43 Wi-Fi driver, whose license (`lib/cyw43-driver/LICENSE.RP`) allows
  its use and redistribution only with Raspberry Pi chips; and the Wi-Fi
  chip's own firmware, which the SDK supplies only in binary form;
- newlib's C library and libgcc, from the Arm GNU Toolchain: newlib under its
  own licenses, and libgcc under the GPLv3 with the GCC Runtime Library
  Exception;
- the two CA root certificates in `certs/roots.pem`, as DigiCert and
  Starfield publish them (each block's `# Source:` line says where).

A distributor must meet all of these licenses together, and PicoLoco has not
determined whether that is possible. A firmware built with `config.local`
holds its credentials, and so does a Pico that has run one, until its flash
is erased (see [Configuration](#configuration)), so neither may be shared.
PicoLoco itself never publishes firmware binaries.

### Before a release

A release is not ready until all of these hold. Run the commands from the
repository root, on a clean checkout of the commit you will tag:
`git status --porcelain` prints nothing.

Create and protect the tag only after the commit is ready; then push that
tag to run the [release workflow](../.github/workflows/release.yml). The
workflow verifies that the tag still identifies the commit it tested and
fails if a release for the tag already exists before the gate. It repeats
checks 2 and 3 on GitHub, together with host and browser-console tests and an
unprovisioned Release and Debug firmware build; it also waits for the CodeQL
`security-and-quality` scan of that tag. It publishes a source-only release
only when they all pass. It cannot check item 1 or the on-device checks below,
so do those before you tag. Run it by hand from the Actions tab
(`workflow_dispatch`) to get the checks without publishing anything.

CodeQL traces the real host-test and unprovisioned firmware builds for C/C++
and must report zero findings. Its gate ignores only code the project does not
own: vendored `third_party/`, CMake-fetched or generated `build/` sources, and
the static functions GoogleTest's macros generate. The repository's CodeQL
*default setup* must stay disabled, because GitHub rejects this advanced
workflow's results while it is enabled.

CodeQL scans fork pull requests too, but GitHub's read-only fork token cannot
upload SARIF; findings still fail the check. Secret scanning is a repository
feature rather than a workflow job, so keep it enabled and confirm the default
branch has no open alerts in the repository's Security page.

The workflow cannot prevent someone with repository permissions from moving
or deleting a tag. Configure a GitHub tag ruleset for `v*` before using gated
releases: restrict tag creation, updates and deletion to release
maintainers or release automation, and disallow updates and deletion after
creation. Give the release workflow only the `contents: write` permission
needed to create a release; do not grant it permission to change rulesets.
Rulesets and collaborator permissions are repository settings and must be
enforced in GitHub, not in workflow YAML.

1. [`LICENSE`](../LICENSE) and this License section disclose the firmware's
   GPLv2 encumbrance, and they present MIT only as the license of PicoLoco's
   own code.
2. Mongoose's notices are intact, and so are the GPLv2's full text and the
   icons' notices. This command prints the three values in the SHA-256 table
   of [`third_party/mongoose/README.md`](../third_party/mongoose/README.md), then
   `edaef632cbb643e4e7a221717a6c441a4c1a7c918e6e4d56debc3d8739b233f6` for
   `LICENSES/GPL-2.0-only.txt`, the text that gnu.org publishes at
   <https://www.gnu.org/licenses/old-licenses/gpl-2.0.txt>,
   `308028e93fcf84972523cdf6e616f73168546b4953895f516d01287f16fe7bee` for
   `LICENSES/Feather-MIT.txt` and
   `b495047bd93a9b06913511076f504daba17d5bbeb3e0650f3bb53a4220329c57` for
   `LICENSES/Lucide-ISC.txt`.

   ```sh
   shasum -a 256 third_party/mongoose/mongoose.c third_party/mongoose/mongoose.h third_party/mongoose/LICENSE LICENSES/GPL-2.0-only.txt LICENSES/Feather-MIT.txt LICENSES/Lucide-ISC.txt
   ```

3. The release contains source only. Nothing is attached besides GitHub's own
   source archives: no firmware binary, no `config.local`, nothing from
   `build/`. GitHub makes those archives from the tagged commit, and the
   public repository publishes every earlier commit too, so no commit may
   hold a firmware binary, `config.local` or `picoloco_config.h`. These
   commands print nothing: the first checks the commit you will tag, the
   second every reachable commit including files introduced by merges, and
   the third, once the release is drafted, its attached files (replace `TAG`
   with the release's tag).

   ```sh
   git ls-files | grep -iE '\.(uf2|elf|bin|hex)$|(^|/)(config\.local|picoloco_config\.h)$'
   python3 tools/check_release.py history
   gh release view TAG --json assets --jq '.assets[].name'
   ```

   A firmware built with `config.local` embeds the Wi-Fi password and the
   Spotify client ID and refresh token (see [Configuration](#configuration)).
   If one of these commands prints a file, remove it before you publish
   anything. If it was already pushed or published, its credentials are
   public, and deleting the file does not unpublish them: change the Wi-Fi
   password, and remove the app's access in the Spotify account, which
   invalidates its refresh tokens (see [Spotify access](#spotify-access)),
   before running `tools/auth_helper.py` again.

These conditions cover licensing and credentials. A release also needs every
on-device check in
[`docs/verification/pico-resource-budgets.md`](verification/pico-resource-budgets.md)
to have been performed on a Pico 2 W and to have passed.
