#!/usr/bin/env python3
"""Build the PicoLoco firmware and flash it onto a USB-connected Pico 2 W (FR-14).

Usage:
  python3 tools/flash.py [--debug] [--no-build] [--cmake PATH] [--picotool PATH]

It configures and builds the `pico2_w` preset (`pico2_w_debug` with --debug),
then runs `picotool load -f -x build/<preset>/picoloco.uf2`: picotool reboots
a Pico that runs PicoLoco into BOOTSEL itself (-f), writes the UF2 and starts
it (-x). A Pico with other firmware must be put in BOOTSEL by hand: hold
BOOTSEL while plugging it in. --no-build flashes the last build as it is.

CMake and picotool are taken from --cmake and --picotool, else from where the
Raspberry Pi Pico VS Code extension installs them under ~/.pico-sdk, else
from PATH. A failed build, a missing UF2 or a missing tool stops the script
with a reason and a non-zero exit, before anything is flashed. The UF2 holds
the credentials of config.local when there is one: never share it.
"""

from __future__ import annotations

import argparse
import shutil
import subprocess
import sys
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parent.parent
PICO_SDK_HOME = Path.home() / ".pico-sdk"
CMAKE_VERSION = "v4.3.4"
PICOTOOL_VERSION = "2.3.1"
_EXE = ".exe" if sys.platform == "win32" else ""


class FlashError(Exception):
    """A reason to stop before flashing."""


def find_tool(name: str, explicit: str | None, bundled: Path) -> str:
    """The explicit path, else the extension's copy, else the one on PATH."""
    if explicit:
        path = Path(explicit)
        if not path.is_file():
            raise FlashError(f"{name} not found at {explicit}")
        try:
            return str(path.resolve(strict=True))
        except OSError as error:
            reason = error.strerror or str(error)
            raise FlashError(f"could not resolve {name} path {explicit}: {reason}") from error
    if bundled.is_file():
        return str(bundled)
    on_path = shutil.which(name)
    if on_path is None:
        raise FlashError(
            f"{name} not found in {bundled.parent} or on PATH; install the toolchain with the "
            "Raspberry Pi Pico VS Code extension, or pass --" + name)
    return on_path


def run(command: list[str]) -> None:
    print("+ " + " ".join(command), flush=True)
    try:
        result = subprocess.run(command, cwd=REPO_ROOT, check=False)
    except OSError as error:
        reason = error.strerror or str(error)
        raise FlashError(f"could not launch {Path(command[0]).name}: {reason}") from error
    if result.returncode != 0:
        raise FlashError(f"{Path(command[0]).name} exited with {result.returncode}")


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--debug", action="store_true", help="build and flash the Debug firmware")
    parser.add_argument("--no-build", action="store_true", help="flash the last build without rebuilding")
    parser.add_argument("--cmake", help="path to cmake")
    parser.add_argument("--picotool", help="path to picotool")
    args = parser.parse_args(argv)

    preset = "pico2_w_debug" if args.debug else "pico2_w"
    uf2 = REPO_ROOT / "build" / preset / "picoloco.uf2"
    try:
        picotool = find_tool("picotool", args.picotool,
                             PICO_SDK_HOME / "picotool" / PICOTOOL_VERSION / "picotool" / f"picotool{_EXE}")
        if not args.no_build:
            cmake = find_tool("cmake", args.cmake, PICO_SDK_HOME / "cmake" / CMAKE_VERSION / "bin" / f"cmake{_EXE}")
            run([cmake, "--preset", preset])
            run([cmake, "--build", "--preset", preset])
        if not uf2.is_file():
            raise FlashError(f"no firmware at {uf2.relative_to(REPO_ROOT)}; build it first")
        run([picotool, "load", "-f", "-x", str(uf2)])
    except FlashError as error:
        print(f"flash: {error}", file=sys.stderr)
        return 1
    print(f"flash: {preset} firmware loaded and started")
    return 0


if __name__ == "__main__":
    sys.exit(main())
