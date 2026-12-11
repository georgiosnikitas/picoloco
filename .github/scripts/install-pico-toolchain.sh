#!/usr/bin/env bash
# Install PicoLoco's pinned toolchain on a Linux x86_64 CI runner, in the same
# ~/.pico-sdk layout as the Raspberry Pi Pico VS Code extension, so that
# CMakePresets.json works unchanged. Every download is checked against a
# pinned SHA-256, and the Pico SDK against its pinned tag commit.
set -euo pipefail

SDK_HOME="${HOME}/.pico-sdk"
WORK="$(mktemp -d)"
trap 'rm -rf "${WORK}"' EXIT

fetch() {  # url sha256 file
  curl --fail --location --silent --show-error --retry 3 --output "${WORK}/$3" "$1"
  echo "$2  ${WORK}/$3" | sha256sum --check --strict
}

fetch https://github.com/Kitware/CMake/releases/download/v4.3.4/cmake-4.3.4-linux-x86_64.tar.gz \
  ca6f08ccbd5e6b0a9068d33317d0d1aff7278d08cccaed4529b8fbead7942a68 cmake.tar.gz
mkdir -p "${SDK_HOME}/cmake/v4.3.4"
tar -xzf "${WORK}/cmake.tar.gz" -C "${SDK_HOME}/cmake/v4.3.4" --strip-components=1

fetch https://github.com/ninja-build/ninja/releases/download/v1.13.2/ninja-linux.zip \
  5749cbc4e668273514150a80e387a957f933c6ed3f5f11e03fb30955e2bbead6 ninja.zip
mkdir -p "${SDK_HOME}/ninja/v1.13.2"
unzip -q -o "${WORK}/ninja.zip" -d "${SDK_HOME}/ninja/v1.13.2"

fetch https://developer.arm.com/-/media/Files/downloads/gnu/15.2.rel1/binrel/arm-gnu-toolchain-15.2.rel1-x86_64-arm-none-eabi.tar.xz \
  597893282ac8c6ab1a4073977f2362990184599643b4c5ee34870a8215783a16 toolchain.tar.xz
mkdir -p "${SDK_HOME}/toolchain/15_2_Rel1"
tar -xJf "${WORK}/toolchain.tar.xz" -C "${SDK_HOME}/toolchain/15_2_Rel1" --strip-components=1

fetch https://github.com/raspberrypi/pico-sdk-tools/releases/download/v2.3.1-0/picotool-2.3.1-x86_64-lin.tar.gz \
  878a1a1e7d8336b8be60300c7218f366d9790c0d3a211b181d6d172e80b1248e picotool.tar.gz
mkdir -p "${SDK_HOME}/picotool/2.3.1"
tar -xzf "${WORK}/picotool.tar.gz" -C "${SDK_HOME}/picotool/2.3.1"

fetch https://github.com/raspberrypi/pico-sdk-tools/releases/download/v2.3.1-0/pico-sdk-tools-2.3.1-x86_64-lin.tar.gz \
  39758f147a8e615f8c77586ce3c85a25c6728910a86612eea184fc86eb606992 pico-sdk-tools.tar.gz
mkdir -p "${SDK_HOME}/tools/2.3.1"
tar -xzf "${WORK}/pico-sdk-tools.tar.gz" -C "${SDK_HOME}/tools/2.3.1"

git clone --quiet --depth 1 --branch 2.3.1 --recurse-submodules --shallow-submodules \
  https://github.com/raspberrypi/pico-sdk.git "${SDK_HOME}/sdk/2.3.1"
test "$(git -C "${SDK_HOME}/sdk/2.3.1" rev-parse HEAD)" = 079c6f39023649b154152db30f1d781e884879bc

"${SDK_HOME}/cmake/v4.3.4/bin/cmake" --version
"${SDK_HOME}/toolchain/15_2_Rel1/bin/arm-none-eabi-g++" --version
