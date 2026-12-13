# PicoLoco

[![Host tests: CTest](https://img.shields.io/badge/Host%20tests-CTest-blue)](#build-and-test-by-hand)
[![CodeQL workflow status on main](https://github.com/georgiosnikitas/picoloco/actions/workflows/codeql.yml/badge.svg?branch=main&event=push)](https://github.com/georgiosnikitas/picoloco/actions/workflows/codeql.yml)
[![Advanced Security: GitHub dashboard](https://img.shields.io/badge/Advanced%20Security-GitHub-24292f)](https://github.com/georgiosnikitas/picoloco/security)
[![Release workflow status](https://github.com/georgiosnikitas/picoloco/actions/workflows/release.yml/badge.svg?event=push)](https://github.com/georgiosnikitas/picoloco/actions/workflows/release.yml)

[![Hardware: Raspberry Pi Pico 2 W](https://img.shields.io/badge/Hardware-Pico%202%20W-c51a4a)](https://www.raspberrypi.com/products/raspberry-pi-pico-2/)
[![Firmware stack: C++20, Pico SDK 2.3.1 and Mongoose](https://img.shields.io/badge/Firmware-C%2B%2B20%20%7C%20Pico%20SDK%202.3.1%20%7C%20Mongoose-00599c)](docs/reference.md#pico-2-w-firmware)
[![Console: HTML, CSS and JavaScript](https://img.shields.io/badge/Console-HTML%20%7C%20CSS%20%7C%20JavaScript-f7df1e)](docs/reference.md#console)
[![Integration: Spotify Web API](https://img.shields.io/badge/Integration-Spotify%20Web%20API-1db954)](docs/reference.md#spotify-access)
[![Project code license: MIT](https://img.shields.io/badge/Project%20code-MIT-blue)](LICENSE)
[![Firmware binaries: GPLv2-encumbered](https://img.shields.io/badge/Firmware%20binaries-GPLv2--encumbered-orange)](#license)
[![Buy me a coffee](https://img.shields.io/badge/Buy%20me%20a%20coffee-support-ffdd00?logo=buymeacoffee&logoColor=black)](https://buymeacoffee.com/georgiosnikitas)

PicoLoco turns a bare **Raspberry Pi Pico 2 W** into a Spotify remote for
your home network. The Pico joins your Wi-Fi, talks to the Spotify Web API
over verified TLS, and serves a polished browser console at
`http://picoloco.local/`: anyone on the LAN can see what is playing, skip,
pause, change the volume and move playback to another Spotify Connect device,
from a phone or a computer, with no app to install and no login.

It is a hobby project about fitting a rich, honest console into 520 KB of RAM
and 4 MB of flash: no extra computer, no cloud relay, and no false success
(a command is shown as done only once Spotify's own state confirms it).

## Gallery

### PicoLoco console

![Screenshot of the PicoLoco Spotify remote in a browser](images/picolo.jpeg)

### Hardware

![The Raspberry Pi Pico 2 W board that hosts PicoLoco](images/raspberry-pi-pico-2-w.jpg)

## Features

- Now playing with cover art (or a generated cover), progress and status
- Play/pause, previous, next, volume and mute, by mouse, touch or keyboard
- Spotify Connect device list and playback transfer
- Catppuccin Macchiato and Latte themes, responsive from 320 px to desktop
- Diagnostics drawer, a Simulator mode, and automatic recovery from Wi-Fi,
  Spotify and rate-limit failures
- Firmware in C++20 on the Pico SDK with [Mongoose](https://mongoose.ws/)
  for networking, TLS and HTTP; the console is plain HTML, CSS and JavaScript
  packed into the firmware

## What you need

- A Raspberry Pi Pico 2 W and a USB cable
- A Spotify Premium account and a free Spotify developer app
- The toolchain, installed by the
  [Raspberry Pi Pico VS Code extension](https://marketplace.visualstudio.com/items?itemName=raspberry-pi.raspberry-pi-pico)
  under `~/.pico-sdk` (Pico SDK 2.3.1, Arm GNU Toolchain 15.2.Rel1,
  CMake 4.3.4, Ninja 1.13.2, picotool 2.3.1)
- Python 3.9 or later; Node.js 18 or later for the console's tests

## Quick start

1. **Provision.** Create a Spotify app with the redirect URI
   `http://127.0.0.1:8888/callback`, then run the helper. It asks for the
   app's client ID and your Wi-Fi details, opens Spotify to authorize, and
   writes the private, git-ignored `config.local`:

   ```sh
   python3 tools/auth_helper.py
   ```

   If the Spotify app is in development mode, add your Premium account under
   the app's User Management in the developer dashboard.

2. **Build and flash.** Connect the Pico over USB and run:

   ```sh
   python3 tools/flash.py            # Release firmware
   python3 tools/flash.py --debug    # Debug firmware, logs on USB serial
   ```

   The script builds the `pico2_w` (or `pico2_w_debug`) CMake preset, then
   loads `build/<preset>/picoloco.uf2` with picotool, rebooting a Pico that
   already runs PicoLoco into BOOTSEL by itself. For a new board, hold BOOTSEL
   while plugging it in. `--no-build` flashes the last build.

3. **Open the console** at `http://picoloco.local/` (or the Pico's IP
   address) from any browser on the same network.

   On iPhone or iPad, use Safari's **Share → Add to Home Screen** for an
   app-like shortcut. Other browsers may offer a shortcut that opens a tab.
   The shortcut still needs the Pico to be reachable on the LAN.

Without `config.local` the firmware still builds and boots, and reports
`unprovisioned`. See the [technical reference](docs/reference.md) for
[provisioning](docs/reference.md#provisioning-spotify),
[configuration](docs/reference.md#configuration) and
[the console API](docs/reference.md#console).

## Build and test by hand

```sh
CMAKE=~/.pico-sdk/cmake/v4.3.4/bin

$CMAKE/cmake --preset host && $CMAKE/cmake --build --preset host
$CMAKE/ctest --preset host             # offline host tests
$CMAKE/ctest --preset host-network     # live TLS tests against Spotify

$CMAKE/cmake --preset pico2_w && $CMAKE/cmake --build --preset pico2_w
```

The firmware build fails if the image breaks its flash or RAM budget,
allocates heap memory in PicoLoco's code, or links lwIP or mbedTLS
([details](docs/reference.md#pico-2-w-firmware)). `tools/verify_pico.py`
checks a running Pico on the LAN, including a 48-hour soak and the watchdog
([details](docs/reference.md#verifying-on-a-pico)).

## Releases

Push a tag such as `v1.0.0` to release. The
[release workflow](.github/workflows/release.yml) runs the host tests,
builds the Release and Debug firmware without credentials, requires a passing
CodeQL security-and-quality scan, checks the licence notices and that no
firmware binary, `config.local` or `picoloco_config.h` appears in reachable
history, then publishes a
**source-only** GitHub release; tags with a `-` (such as
`v1.0.0-rc.1`) become pre-releases. Run it by hand from the Actions tab for
the checks alone. Complete the
[release checklist](docs/reference.md#before-a-release) and the
[on-device checks](docs/verification/pico-resource-budgets.md) before tagging.

## Documentation

- [Technical reference](docs/reference.md): build gates, verification, Wi-Fi,
  log, TLS trust bundle, configuration, Spotify access, console API and the
  release checklist
- [Product brief](docs/planning-artifacts/briefs/brief-picoloco-2026-11-29/brief.md)
  and [PRD](docs/planning-artifacts/prds/prd-picoloco-2026-11-29/prd.md)
- [Architecture](docs/planning-artifacts/architecture/architecture-picoloco-2026-11-29/ARCHITECTURE-SPINE.md)
- UX: [design](docs/planning-artifacts/ux-designs/ux-picoloco-2026-11-29/DESIGN.md)
  and [experience](docs/planning-artifacts/ux-designs/ux-picoloco-2026-11-29/EXPERIENCE.md)
- [Epics and stories](docs/planning-artifacts/epics.md) and
  [sprint status](docs/implementation-artifacts/sprint-status.yaml)
- [Pico resource budgets and checks](docs/verification/pico-resource-budgets.md)

## Security

`config.local`, generated headers and any firmware built with credentials
hold your Wi-Fi password and Spotify refresh token: never commit or share
them. The console has no login; your LAN is the access boundary, and
everyone on it shares control of the account.

## Support

PicoLoco is a hobby project. If it makes your evenings a little better,
you can [buy me a coffee](https://buymeacoffee.com/georgiosnikitas). ☕

## License

PicoLoco's own code is under the [MIT License](LICENSE). The firmware links
Mongoose, which PicoLoco uses under the GNU GPL version 2, so **every firmware
binary built from this repository is GPLv2-encumbered**
([full text](LICENSES/GPL-2.0-only.txt)). The firmware also contains parts of
the Pico SDK, the Wi-Fi driver, toolchain libraries, CA roots and icons, each
under its own terms; PicoLoco has not determined that all of them can be met
together, so it publishes source only, never firmware binaries. See the
[full license notes](docs/reference.md#license).
