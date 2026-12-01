# picoloco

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

The `host` test preset runs offline. Tests that talk to the real Spotify
hosts are labelled `network` and run only when you ask for them, from the
same build and with internet access:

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

This produces `build/pico2_w/picoloco.uf2` (and `.elf`) for flashing. The
build fails if the link map references lwIP or mbedTLS, or if any loadable
part of the image reaches the config sectors at flash offset `0x3FD000` (see
[Configuration](#configuration)). To flash, hold BOOTSEL while plugging in
the board and copy the `.uf2` to the `RP2350` drive; the firmware then
prints `picoloco: status=<name>` on its USB serial console every 5 seconds,
followed by ` ip=<a.b.c.d>` while it is online.

### Wi-Fi, mDNS and time

When `WIFI_SSID` and `WIFI_PASSWORD` are both set, the firmware joins that
network (WPA2) and gets its address over DHCP, sending the hostname
`picoloco`. It answers mDNS queries, so the LAN can reach it as
`picoloco.local`; if a client or network does not support mDNS, use the IP
address printed on the USB serial console instead. Without both values it
never starts Wi-Fi and reports `unprovisioned`.

A failed join, a join that brings no link within 30 seconds, and a lost link
are all retried after a jittered backoff that grows from 1 to 60 seconds and
resets once the link is back. Once online, the Pico syncs its clock with
`pool.ntp.org` over SNTP straight away and every 6 hours after that,
retrying failures with the same backoff. No Spotify TLS connection starts
before the first successful sync, because certificate dates cannot be
checked without it.

Besides the status line, the firmware prints these lines on USB serial:

| Line | When |
| --- | --- |
| `picoloco: online ip=<a.b.c.d> host=picoloco.local` | Each time the network becomes ready |
| `picoloco: wifi link lost` | The access point went away; a rejoin follows |
| `picoloco: wifi join failed reason=<no_network\|bad_auth\|failed>` | A join failed: SSID not found, authentication refused, or any other error; a rejoin follows |
| `picoloco: wifi driver init failed` | The Wi-Fi chip could not start; Wi-Fi stays off until reboot |
| `picoloco: time synced` | An SNTP sync succeeded |
| `picoloco: time sync failed` | An SNTP attempt failed or timed out; it is retried |
| `picoloco: config record write failed; using compiled values` | At boot, the compiled configuration could not be saved to flash; it is used anyway and the next boot tries again |

Mongoose adds its own information and error messages, such as
`Network is down` every second while the link is down. Its debug level,
which would print the SSID while joining, is switched off, and neither
PicoLoco nor Mongoose prints credentials or the config generation. The one
exception to "no upstream data on the console" is Mongoose's reaction to an
HTTP reply it cannot parse: it hex-dumps that reply's first 16 bytes.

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
configuration and reports `picoloco: status=unprovisioned` on USB serial. The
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
`SPOTIFY_REFRESH_TOKEN`; if that one may be outdated, run
`tools/auth_helper.py` again before rebuilding.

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

## License

The firmware links [Mongoose](third_party/mongoose/), which is licensed under
GPLv2 (see `third_party/mongoose/LICENSE`), so firmware binaries are
GPLv2-encumbered.
