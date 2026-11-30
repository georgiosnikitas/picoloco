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

### Pico 2 W firmware

```sh
$CMAKE/cmake --preset pico2_w
$CMAKE/cmake --build --preset pico2_w
```

This produces `build/pico2_w/picoloco.uf2` (and `.elf`) for flashing. The
build fails if the link map references lwIP or mbedTLS. To flash, hold
BOOTSEL while plugging in the board and copy the `.uf2` to the `RP2350`
drive; the firmware then prints `picoloco: status=<name>` on its USB serial
console every 5 seconds.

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
