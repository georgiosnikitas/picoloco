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
`SPOTIFY_REFRESH_TOKEN`. Without it, the firmware builds with an empty
configuration and reports `picoloco: status=unprovisioned` on USB serial. The
build generates `picoloco_config.h` only inside `build/<preset>/generated/`;
never commit `config.local`, generated headers or credential-bearing binaries.

## License

The firmware links [Mongoose](third_party/mongoose/), which is licensed under
GPLv2 (see `third_party/mongoose/LICENSE`), so firmware binaries are
GPLv2-encumbered.
