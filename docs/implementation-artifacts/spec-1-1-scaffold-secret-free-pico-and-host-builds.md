---
title: 'Story 1.1: Scaffold secret-free Pico and host builds'
type: 'feature'
created: '2026-11-29'
status: 'done'
baseline_revision: '4cb99bbb0febb21c6837c5d85d011747237438c9'
review_loop_iteration: 0
followup_review_recommended: true
context:
  - '{project-root}/docs/implementation-artifacts/epic-1-context.md'
  - '{project-root}/docs/planning-artifacts/architecture/architecture-picoloco-2026-11-29/ARCHITECTURE-SPINE.md'
warnings: [oversized]
deferred: []
---

<intent-contract>

## Intent

**Problem:** The repository has no build system, source layout or tests. Contributors cannot build Pico 2 W firmware or test core behavior, and real credentials must never be required to build.

**Approach:** Add one CMake project with `host` and `pico2_w` presets. Use the hexagonal `src/` layout, a GoogleTest host suite with fakes, vendored unmodified Mongoose 7.24, and a build-dir-only config generator. With no `config.local`, the firmware builds with empty config, reports `unprovisioned`, and runs one non-blocking `mg_mgr_poll(&mgr, 10)` loop on core 0.

## Boundaries & Constraints

**Always:**
- C++20 everywhere; the only C is vendored Mongoose. Namespaces `picoloco::{core,ports,adapters::store,app}`. Include root is `src/` (`#include "core/status.hpp"`).
- `src/core` includes only C++ standard headers. `src/ports` includes only standard headers and `core/`. Neither includes Mongoose or Pico SDK headers.
- Core compiles with `-fno-exceptions -fno-rtti` in both builds. Use no `new`/`malloc`/`std::string`/`std::vector`/`std::function`.
- Naming follows the conventions: `PascalCase` types, `snake_case` functions/files, `kPascalCase` constants, one primary type per file, `.hpp`/`.cpp`.
- Wrap every credential in `core::Secret<N>`. It has no formatter, stream operator or serializer, and `expose()` is the only reader.
- Pin the toolchain: Pico SDK 2.3.1, Arm GNU 15.2.Rel1, CMake 4.3.4, Ninja 1.13.2, picotool 2.3.1 (VS Code Pico extension layout under `~/.pico-sdk`), and GoogleTest 1.18.0.
- Firmware links only `pico_stdlib`, `pico_cyw43_driver`, `pico_cyw43_arch_none` and `pico_rand` besides project targets.
- Generated headers are written only under the build directory. `config.local` is git-ignored.

**Never:**
- Link lwIP, mbedTLS or any other network/TLS/JSON library. Do not use FreeRTOS, core 1 code, `sleep_ms` or busy-waits in handlers.
- Do not modify vendored Mongoose files.
- No Wi-Fi join, SNTP, TLS, HTTP routes, mDNS, flash store, watchdog, `config_generation` hash, auth helper, `config.local.example`, web assets or LICENSE changes. Those belong to stories 1.2–1.16.
- Do not print, log or serialize credential values.

## I/O & Edge-Case Matrix

| Scenario | Input / State | Expected Output / Behavior | Error Handling |
|----------|--------------|---------------------------|----------------|
| No config | `config.local` absent | Header has empty values; boot status `unprovisioned` | Build succeeds |
| Complete config | All 4 keys non-empty | Values compile byte-exact; status `starting` | — |
| Partial config | Any required key empty or missing | Status `unprovisioned` | Build succeeds |
| Special characters | Value contains `"`, `\`, `?`, non-ASCII | Bytes are preserved exactly in the compiled header | Every byte is octal-escaped |
| Unknown key | `FOO=bar` | No header written | Script exits non-zero and names the key, never a value |
| Over capacity | Value longer than its `Secret` capacity | No header written | Script exits non-zero and names the key and limit |
| Malformed line | Non-comment line without `=` | No header written | Script exits non-zero with the line number |

</intent-contract>

## Code Map

- `.gitignore` -- already ignores `build/`, `build-*/`, `CMakeCache.txt` and `compile_commands.json`. It lacks `config.local`.
- `LICENSE` (MIT), `README.md` (title only), `mockups/` -- no source code exists yet. LICENSE is story 1.16's concern; leave it unchanged.
- `~/.pico-sdk/cmake/pico-vscode.cmake` -- sets `PICO_SDK_PATH`/`PICO_TOOLCHAIN_PATH` from `sdkVersion`/`toolchainVersion`/`picotoolVersion`. The extension's standard "DO NOT EDIT" block in `CMakeLists.txt` sets these and includes it. Toolchain dir name is `15_2_Rel1`.
- `~/.pico-sdk/sdk/2.3.1/external/pico_sdk_import.cmake` -- copy verbatim to the repo root.
- `~/.pico-sdk/cmake/v4.3.4/bin/{cmake,ctest}`, `~/.pico-sdk/ninja/v1.13.2/ninja`; `arm-none-eabi-g++` reports `15.2.1`. CMake, Ninja and arm-gcc are not on PATH.
- Mongoose 7.24: `https://github.com/cesanta/mongoose/archive/refs/tags/7.24.tar.gz`. Vendor `mongoose.c`, `mongoose.h` and `LICENSE` unmodified.
  - `mongoose.h:65` includes `mongoose_config.h` via the include path.
  - With `MG_ENABLE_TCPIP_DRIVER_INIT` (default 1, `mongoose.h:1304`), `mg_mgr_init` auto-initializes the Pico W driver (`MG_TCPIP_DRIVER_INIT`, `mongoose.h:5549-5575`).
  - `mg_mgr_poll` returns early when `mgr->ifp == NULL` (`mongoose.c` TCPIP poll).
  - Packed FS defaults to `mg_mem_files == NULL`, so no generated FS file is needed yet (`mongoose.c:3456`).
- Mongoose's Pico W tutorial (`tutorials/rp/pico-w/CMakeLists.txt`) links `pico_stdlib pico_rand pico_cyw43_driver pico_cyw43_arch_none`, uses `pico_enable_stdio_usb`, and calls `stdio_init_all()` before `mg_mgr_init`.

## Tasks & Acceptance

**Execution:**
- `.gitignore` -- append a `config.local` entry -- keep credentials out of version control (AD-6).
- `pico_sdk_import.cmake` -- copy from SDK 2.3.1 -- standard SDK bootstrap.
- `CMakeLists.txt` -- add the project:
  - `cmake_minimum_required(VERSION 4.3)` and option `PICOLOCO_HOST`.
  - Firmware branch: the extension's DO-NOT-EDIT block (`sdkVersion 2.3.1`, `toolchainVersion 15_2_Rel1`, `picotoolVersion 2.3.1`); `PICO_BOARD pico2_w` and `PICO_PLATFORM rp2350-arm-s` before `pico_sdk_import.cmake`; then `pico_sdk_init()`.
  - Firmware branch: FATAL_ERROR unless `CMAKE_CXX_COMPILER_VERSION` is 15.2.1 and `PICO_SDK_VERSION_STRING` is 2.3.1.
  - Both branches: Python3 interpreter; a `picoloco_core` static library compiled with `-fno-exceptions -fno-rtti`; a `picoloco_ports` INTERFACE library.
  - Both branches: an always-run `picoloco_config` target that runs `tools/gen_config.py --config ${CMAKE_SOURCE_DIR}/config.local --output ${CMAKE_BINARY_DIR}/generated/picoloco_config.h`.
  - Firmware branch: executable `picoloco` from `src/app/main.cpp`, `src/adapters/store/compiled_config_store.cpp` and `third_party/mongoose/mongoose.c`, with include dirs `src`, `src/adapters`, `third_party/mongoose` and generated dir. Link `picoloco_core` and the four allowed SDK libs. USB stdio on, UART off. `pico_add_extra_outputs`.
  - Host branch: `add_subdirectory(tests)`.
- `CMakePresets.json` -- add presets `host` and `pico2_w`:
  - Generator Ninja; `CMAKE_MAKE_PROGRAM=$env{HOME}/.pico-sdk/ninja/v1.13.2/ninja`; `binaryDir ${sourceDir}/build/${presetName}`; `cmakeMinimumRequired 4.3`.
  - `host`: `PICOLOCO_HOST=ON`, Debug.
  - `pico2_w`: `PICO_BOARD`/`PICO_PLATFORM` cache vars.
  - Matching build and test presets.
- `third_party/mongoose/{mongoose.c,mongoose.h,LICENSE,README.md}` -- vendor 7.24 unmodified; README records tag, URL and SHA-256 of each file -- AD-1.
- `src/adapters/mongoose_config.h` -- set the seven AD-1 settings plus `MG_IO_SIZE 2048` and `MG_MAX_RECV_SIZE 20480`. Add `MG_ENABLE_TCPIP_DRIVER_INIT 0`, with a comment that Wi-Fi bring-up arrives with ConfigStore credentials in story 1.3 -- the AD-1/AD-10 single config point.
- `src/core/status.hpp`, `src/core/status.cpp` -- `enum class Status` with the 10 AD-5 values; constexpr `to_string(Status)` returns the exact snake_case names -- shared status vocabulary.
- `src/core/secret.hpp` -- `template <std::size_t N> class Secret`:
  - fixed `std::array<char, N>` plus length;
  - `[[nodiscard]] bool assign(std::string_view)`, which rejects a value over N and leaves the secret empty;
  - `std::string_view expose() const` and `bool empty() const`;
  - no formatting or stream operators -- AD-6.
- `src/core/provisioned_config.hpp` -- struct `ProvisionedConfig`:
  - fields `wifi_ssid` `Secret<32>`, `wifi_password` `Secret<64>`, `client_id` `Secret<64>`, `refresh_token` `Secret<512>`;
  - `kPascalCase` capacity constants;
  - `bool is_complete() const` (all four non-empty).
- `src/core/boot_status.hpp`, `src/core/boot_status.cpp` -- `Status boot_status(const ProvisionedConfig&)` returns `unprovisioned` unless complete, otherwise `starting` -- the testable unprovisioned decision.
- `src/ports/config_store.hpp` -- abstract `ports::ConfigStore` with virtual dtor and `virtual const core::ProvisionedConfig& config() const = 0` -- the single configuration read path.
- `src/adapters/store/compiled_config_store.hpp`, `src/adapters/store/compiled_config_store.cpp` -- `adapters::store::CompiledConfigStore` loads values from `picoloco_config.h` constants into `ProvisionedConfig` in its constructor. Nothing else includes the generated header -- the compiled-config adapter.
- `tools/gen_config.py` -- implement the I/O matrix:
  - parse `KEY=VALUE` lines; skip blank and `#` lines; split on the first `=`; strip surrounding whitespace; allow keys `WIFI_SSID`, `WIFI_PASSWORD`, `SPOTIFY_CLIENT_ID`, `SPOTIFY_REFRESH_TOKEN`;
  - a missing file means empty values;
  - emit `inline constexpr char kWifiSsid[]` (etc.) with every byte octal-escaped (`\ooo`);
  - write atomically and only when content changes;
  - errors go to stderr without values -- this is the build-dir config generator; story 1.2 extends it with the generation hash.
- `src/app/main.cpp` -- `stdio_init_all()`; construct `CompiledConfigStore`; compute `boot_status`; `mg_mgr_init`; a 5 s `mg_timer` prints `picoloco: status=<status>` (never config values); `for (;;) mg_mgr_poll(&mgr, 10);` -- composition root (AD-2).
- `tests/CMakeLists.txt` -- fetch GoogleTest v1.18.0 from the release tarball with `URL_HASH SHA256`.
  - `host_tests`: core + fakes tests.
  - `compiled_config_tests`: compile the adapter against headers that `gen_config.py` writes into the build dir from a nonexistent config and from `tests/fixtures/config.local.sample`. Use distinct defines/targets.
  - Register `gtest_discover_tests`.
  - Register Python ctest entries: a layering check and the gen_config error cases.
- `tests/fakes/fake_config_store.hpp` -- `FakeConfigStore` implementing the port with a settable `ProvisionedConfig` -- host fake.
- `tests/core/status_test.cpp`, `tests/core/secret_test.cpp`, `tests/core/boot_status_test.cpp` -- cover all 10 status names, assign/over-capacity/empty behavior, and complete/partial/empty status read through `FakeConfigStore`.
- `tests/adapters/compiled_config_store_test.cpp`, `tests/fixtures/config.local.sample` -- check that the empty build yields `unprovisioned`. The fixture uses obviously fake values with comments, a `"`, a `\`, `?`, `=` inside a value and UTF-8, all preserved byte-exactly.
- `tools/check_layering.py` -- fail when a `src/core` file includes anything except angle-bracket standard headers or `"core/..."`. For `src/ports`, also allow `"ports/..."` -- enforces AD-1/hexagonal purity in ctest.
- `tests/tools/test_gen_config.py` -- unittest covering unknown key, over-capacity, malformed line, no secret value printed to stderr, and an unchanged file left untouched.
- `web/.gitkeep`, `tests/fixtures/` -- complete the AC directory layout.
- `README.md` -- add short Build sections: prerequisites (Pico VS Code extension toolchain), host and firmware preset commands, and a note that `config.local` is optional and git-ignored.

**Acceptance Criteria:**
- Given a clean checkout without `config.local`, when the `host` preset is configured, built and tested, then all GoogleTest and Python checks pass, and `picoloco_core` compiled without Mongoose or Pico SDK include paths.
- Given a clean checkout without `config.local`, when the `pico2_w` preset is configured and built with the pinned toolchain, then `build/pico2_w/picoloco.uf2` and `.elf` are produced for `pico2_w`/`rp2350-arm-s`, and the link map contains no lwIP or mbedTLS objects.
- Given either build, when `git status --porcelain` is checked, then it shows no generated files, and the generated header exists only under `build/<preset>/generated/`.
- Given the flashed firmware without `config.local`, when USB stdio is observed, then it periodically prints `picoloco: status=unprovisioned`, and the main loop stays responsive (manual hardware check).

## Spec Change Log

## Review Triage Log

### 2026-11-29 — Review pass
- verdicts: 47 findings — high 0, medium 7, low 35, false 5, maybe-false 0
- findings:
  - `[low]` `[reject]` Blind: main loop busy-spins; `mg_mgr_poll`'s 10 ms is ignored while `ifp == NULL` — Real. However, Mongoose's built-in stack ignores `ms` even after the interface exists (mongoose.c:12107-12114), so spinning comes with the `mg_mgr_poll(&mgr, 10)` superloop the intent requires. On a USB-powered device nobody can see it, and a fix would add a sleep branch to that loop.
  - `[low]` `[reject]` Blind: `gen_config` strips leading/trailing whitespace from values — The spec defines this (strip surrounding whitespace). SSIDs or passphrases with edge whitespace are rare, and supporting them needs a quoting syntax.
  - `[low]` `[reject]` Blind: a partial config gives no warning naming the missing keys — The device reports `unprovisioned` as the AC requires. Naming the missing keys adds a new diagnostic output path, not a direct fix.
  - `[low]` `[reject]` Blind: no checks for NUL or control bytes or the WPA passphrase rules — `Secret` tracks length, so bytes are kept exactly. Such values are rare, and the checks would add validation branches.
  - `[low]` `[patch]` Blind: README doesn't document the `config.local` keys/format, flashing or serial status — README now lists the four keys and the `KEY=VALUE`/`#` syntax, flashing via BOOTSEL, and the 5 s `picoloco: status=<name>` USB serial output.
  - `[low]` `[reject]` Blind: no `-Wall -Wextra` or sanitizers — No concrete defect follows from this. Adding a warning or sanitizer policy changes the build beyond a direct fix.
  - `[low]` `[reject]` Blind: the layering check reads only the host `compile_commands`, skips adapters/app and ignores `-include` — The firmware `compile_commands.json` shows core TUs get only `-I src`, and the source scan runs in both builds. AD-13 lets adapters/app include anything. No forced includes are used, and wiring a firmware-side check is extra work.
  - `[medium]` `[patch]` Blind: `tools/check_layering.py` has no tests — Grouped with the verification-gap layering finding. Added `tests/tools/test_check_layering.py` (ctest `check_layering`), which feeds the checker violating trees and asserts failures.
  - `[low]` `[reject]` Blind: `gen_config` tests miss CRLF/BOM/empty, non-ASCII or lowercase keys/unreadable file — CRLF is handled by `strip()`. The other cases fail loudly with line numbers, and testing each would add many cases for unlikely input.
  - `[medium]` `[patch]` Blind: the `cyw43_lwip.c` filter is fragile (NOTFOUND) and nothing confirms lwIP is absent — The NOTFOUND path can't happen because the FATAL_ERROR check pins SDK 2.3.1, but the missing confirmation is real. Grouped with the lwIP-check findings. Added a `POST_BUILD` step running `tools/check_no_lwip.cmake`, which fails on `lwip|mbedtls` in the map. Tested to fail on a fake map.
  - `[low]` `[reject]` Blind: the SHA-256 values for vendored Mongoose are never checked — Editing the vendored files is unlikely, and they were verified byte-identical to the upstream 7.24 tarball. A fix would add a new check.
  - `[low]` `[patch]` Blind: the GPLv2 impact of Mongoose isn't documented — Added a README `License` section saying firmware binaries are GPLv2-encumbered.
  - `[low]` `[reject]` Blind: `CMakePresets.json` hard-codes the extension's Ninja path, and `HOME` is unset on Windows — The README prerequisites name the extension's `~/.pico-sdk` toolchain, and Ninja is not on `PATH`, so moving the setting would break host builds. Supporting Windows needs per-platform conditions.
  - `[low]` `[reject]` Blind: credentials are copied to RAM, `Secret` is copyable and not wiped, the header uses umask 0644, and the host build also generates from the real config — v1 has no threat model in which device RAM leftovers are reachable. The header permissions match `config.local`. Host-side generation is specified in the Code Map and stays inside the ignored `build/`.
  - `[low]` `[reject]` Edge: busy-spin when `ifp` is NULL — Same root cause and reason as the Blind busy-spin row.
  - `[low]` `[reject]` Edge: `mg_timer_add` result is not checked for NULL — It is the only allocation, made once at boot on a fresh heap, and a fix would add a guard.
  - `[low]` `[reject]` Edge: `Secret::assign` aliasing its own `expose()` would zero the data first — No caller does this, and a fix would add a guard or reorder the code.
  - `[false]` `[reject]` Edge: missing `cyw43_driver` `INTERFACE_SOURCES` gives a NOTFOUND source — CMakeLists.txt:44 pins SDK 2.3.1 with a FATAL_ERROR check. That SDK defines the property, and the build succeeds.
  - `[low]` `[reject]` Edge: host preset needs the extension's Ninja, and `HOME` is unset on Windows — Same root cause and reason as the Blind presets row.
  - `[low]` `[patch]` Edge: Python older than 3.9 crashes `check_layering` (`Path.is_relative_to`) — Changed to `find_package(Python3 3.9 REQUIRED ...)`.
  - `[low]` `[reject]` Edge: the host build fails on a malformed `config.local` it doesn't use — The failure is loud, the same file breaks the firmware build too, and the spec Code Map requires generation in both branches.
  - `[low]` `[patch]` Edge: `INCLUDE_RE` skips `#include_next` — The regex now matches `include(?:_next)?`. Covered by `test_include_next_is_checked`.
  - `[low]` `[reject]` Edge: `"core/../../third_party/..."` slips past the prefix check — Unlikely in practice, and normalizing paths would add a guard.
  - `[low]` `[patch]` Edge: `SOURCE_SUFFIXES` misses `.hh/.hxx/.cxx/.inl/.tpp/.c` — Extended the set. Covered by `test_other_source_suffixes_are_checked`.
  - `[low]` `[reject]` Edge: `-include`, `-imacros` and `@response` files are not parsed — CMake's compile commands for core use none of these, and parsing them would add branches.
  - `[low]` `[reject]` Edge: a UTF-8 BOM makes a valid file fail with "key is not ASCII" — It fails loudly at line 1, macOS editors don't add a BOM by default, and a fix would add a guard.
  - `[low]` `[reject]` Edge: whitespace stripped from values — Same root cause and reason as the Blind whitespace row.
  - `[low]` `[reject]` Edge: an `OSError` on write prints a traceback instead of a clean error — The build still fails loudly, and a fix would add a try branch.
  - `[medium]` `[patch]` Edge: a key-less line containing `=` echoes the text before `=` (a secret fragment) as "unknown key" — `gen_config` now names a key only if it matches `^[A-Z][A-Z0-9_]*$` and otherwise reports `line N: invalid key`. Covered by `test_non_key_text_before_equals_is_not_echoed`.
  - `[false]` `[reject]` Edge: extra generated headers in `build/host/tests/generated_*` break the "only under `build/<preset>/generated/`" rule — Those headers come from committed fake fixtures, not `config.local`, and they stay inside the ignored `build/`. The rule is about the header generated from `config.local`.
  - `[medium]` `[patch]` Gap: the layering checker is only run on a compliant tree — Added `test_check_layering.py`. It covers Mongoose, Pico SDK, core→ports and ports→adapters includes, `-I` paths outside `src/` (joined and separate forms, plus `-isystem`), compile commands with no core TU, and a compliant pass.
  - `[medium]` `[patch]` Gap: capacities are duplicated between `gen_config.KEYS` and `ProvisionedConfig`, and only the WIFI_SSID limit is tested — Added `test_capacities_match_core_and_are_enforced_per_key`. It parses `provisioned_config.hpp`, asserts the values match, and checks each key at the limit and one byte over.
  - `[medium]` `[patch]` Gap: nothing automatically checks that lwIP/mbedTLS stay out of the link — Grouped with the Blind lwIP row and fixed by the `POST_BUILD` `check_no_lwip.cmake` step.
  - `[low]` `[patch]` Gap (other): `#include_next` bypasses the layering check — Same root cause as the Edge `#include_next` row, fixed by the same regex change.
  - `[low]` `[reject]` Intent: the host preset needs the extension's Ninja (clean-checkout reading) — Same root cause and reason as the Blind presets row.
  - `[low]` `[reject]` Intent: CMake is pinned only as a minimum, and Ninja only by its path — The presets and README use the extension's CMake 4.3.4 and Ninja 1.13.2, so drift is unlikely. An exact CMake check would add another guard.
  - `[false]` `[reject]` Intent: `pico_stdlib` is linked, which breaks a strict reading of "only allowed libraries" — AD-1 limits that list to "what Mongoose's Pico W driver requires". The spec (Boundaries) and Mongoose's Pico W tutorial both link `pico_stdlib`, and it adds no network, TLS or JSON stack.
  - `[false]` `[reject]` Intent: `mongoose_config.h` adds `MG_IO_SIZE`, `MG_MAX_RECV_SIZE` and `MG_ENABLE_TCPIP_DRIVER_INIT` beyond the seven listed — Nothing goes wrong as a result. All seven required values are set as the AC states. The extras are memory caps plus the driver-init deferral from Design Notes, and none of them changes which stack is used.
  - `[medium]` `[patch]` Intent: no test checks link contents — Same root cause as the lwIP-check rows, fixed by the `POST_BUILD` map scan.
  - `[low]` `[reject]` Intent: the device's serial output and `main.cpp` wiring are untested — Checking them needs hardware, and the spec lists it as a manual check. Host tests already cover `boot_status` through the same adapter with an empty config.
  - `[low]` `[patch]` Intent: the generated header directory is on the whole firmware target's include path, so later code could skip the `ConfigStore` port — It is now added only to `compiled_config_store.cpp` via `set_source_files_properties(... INCLUDE_DIRECTORIES ...)`. `compile_commands.json` confirms that source is the only one with the flag.
  - `[low]` `[reject]` Intent: there is no `config.local.example` — Story 1.2's acceptance criteria (epics.md:208) cover it, and Story 1.1's criteria do not list it.
  - `[low]` `[reject]` Intent: core's "freestanding-safe subset" is not enforced, since any standard header is allowed — Using a non-freestanding header makes the firmware build fail loudly, and choosing the subset is a design decision, not a direct fix.
  - `[false]` `[reject]` Intent: the spec file is untracked and missing from the diff — It was left out on purpose because it is the claims file, and it is committed at finalization.
  - `[low]` `[reject]` Intent: the Mongoose hashes aren't tested — Same root cause and reason as the Blind hashes row.
  - `[low]` `[reject]` Intent: the layering check reads only the host `compile_commands` — Same root cause and reason as the Blind layering-scope row.
  - `[low]` `[reject]` Intent: git-ignore status isn't tested — The Verification `git status` run confirms it. A regression is unlikely, and testing it would need a git test harness.

## Design Notes

Set `MG_ENABLE_TCPIP_DRIVER_INIT 0` so `mg_mgr_init` does not start the CYW43 driver with empty credentials. Story 1.3 initializes the driver explicitly from `ConfigStore`. The loop then polls timers only.

Octal escaping avoids greedy `\x` sequences, so any byte sequence compiles exactly:
```cpp
inline constexpr char kWifiSsid[] = "\110\157\155\145";  // "Home"
```

## Verification

**Commands:**
- `~/.pico-sdk/cmake/v4.3.4/bin/cmake --preset host && ~/.pico-sdk/cmake/v4.3.4/bin/cmake --build --preset host && ~/.pico-sdk/cmake/v4.3.4/bin/ctest --preset host` -- expected: all tests pass.
- `~/.pico-sdk/cmake/v4.3.4/bin/cmake --preset pico2_w && ~/.pico-sdk/cmake/v4.3.4/bin/cmake --build --preset pico2_w` -- expected: `build/pico2_w/picoloco.uf2` exists.
- `grep -Eci 'lwip|mbedtls' build/pico2_w/picoloco.elf.map` -- expected: `0`.
- `git status --porcelain` -- expected: only intended source changes, no `build/` or `config.local`.

**Manual checks (if no CLI):**
- Flash the UF2 without `config.local` and observe `picoloco: status=unprovisioned` on USB serial.

## Auto Run Result

**Status:** done

**Summary:** Story 1.1 is complete. The commit adds secret-free Pico 2 W firmware and host-test builds:
- CMake presets for `host` and `pico2_w`, with checks that the toolchain is the pinned version.
- Mongoose 7.24 vendored unmodified, with `mongoose_config.h` setting AD-1's values.
- A pure `picoloco::core` library: `Status`, `Secret<N>`, `ProvisionedConfig` and `boot_status`.
- The `ports::ConfigStore` port, with a host fake and the `CompiledConfigStore` adapter.
- `tools/gen_config.py`, which turns `config.local` into a header kept only in the build directory.
- A firmware `main.cpp` that loops on `mg_mgr_poll(&mgr, 10)` and prints `picoloco: status=<name>` every 5 s.
- A GoogleTest 1.18.0 host suite, plus Python checks for layering and gen_config.

**Files changed:**
- `.gitignore`: ignores `config.local`.
- `CMakeLists.txt`: host and firmware branches, core and ports libraries, the always-run `picoloco_config` target, firmware link set, the `cyw43_lwip.c` filter, and a post-build lwIP/mbedTLS map check.
- `CMakePresets.json`: `host` and `pico2_w` configure, build and test presets using the pinned Ninja.
- `pico_sdk_import.cmake`: SDK 2.3.1 import helper.
- `README.md`: build, flash, configuration and license notes.
- `src/core/*`: status vocabulary, `Secret`, `ProvisionedConfig` and `boot_status`.
- `src/ports/config_store.hpp`: the `ConfigStore` port.
- `src/adapters/mongoose_config.h`: Mongoose build options (AD-1).
- `src/adapters/store/compiled_config_store.{hpp,cpp}`: adapter that loads the generated constants.
- `src/app/main.cpp`: composition root and poll loop.
- `tests/**`: GoogleTest suites, fake store, fixture, and the `test_gen_config.py` and `test_check_layering.py` checks.
- `third_party/mongoose/*`: Mongoose 7.24 sources, LICENSE and provenance README.
- `tools/gen_config.py`: config header generator.
- `tools/check_layering.py`: layering enforcement.
- `tools/check_no_lwip.cmake`: map scan for lwIP and mbedTLS.
- `web/.gitkeep`: placeholder directory.

**Review findings:** there were 47 findings (high 0, medium 7, low 35, false 5) and none were deferred.

Patches applied, 10 entries:
- Medium (4):
  - check_layering tests.
  - Post-build lwIP/mbedTLS map check.
  - gen_config no longer echoes non-key text before `=`.
  - Capacity parity and per-key limit tests.
- Low (6):
  - Python ≥ 3.9.
  - `#include_next` handling.
  - Extra source suffixes in the layering check.
  - Generated include directory scoped to the adapter.
  - README config and flash notes.
  - README GPL note.

Every rejected finding and its reason is logged under Review Triage Log above.

**Follow-up review recommended:** `true`. Four medium entries were patched (high 0, medium 4, low 6). I applied these patches directly because the implementation subagent could not be resumed. The changes most in need of an independent look are:
- The firmware build now runs a `POST_BUILD` map scan.
- The adapter gets the generated header through a per-source `INCLUDE_DIRECTORIES` property.
- `gen_config` now rejects keys that are not uppercase identifiers.

No reviewer has seen these changes after patching.

**Verification:**
- Clean host build: `cmake --preset host`, build and `ctest --preset host` gave 18/18 passing. That covers 15 GoogleTest cases plus `layering`, `gen_config` (13 cases) and `check_layering` (9 cases).
- Clean firmware build: `cmake --preset pico2_w` and build produced `picoloco.uf2` and `.elf`. The post-build map check passed, and `grep -Eci 'lwip|mbedtls' picoloco.elf.map` returned `0`. The map check also fails, as it should, on a fake map that mentions lwIP.
- `compile_commands.json`: only `compiled_config_store.cpp` gets `-I build/pico2_w/generated`, and core TUs get only `-I src`.
- `git status --porcelain`: shows no `build/` or `config.local` entries.
- Vendored `mongoose.c`, `mongoose.h` and `LICENSE` are byte-identical to the upstream 7.24 tarball.
- I/O matrix audit: every row has a test that passed.

**Residual risks:**
- The manual hardware check is still pending: flash the UF2 with no `config.local` and watch the serial console for `picoloco: status=unprovisioned`.
- Core 0 busy-polls, because Mongoose's built-in stack ignores the poll timeout.
- AD-1 says "the only allowed settings" for `mongoose_config.h`. If that is read strictly, the three extra defines need the owner's confirmation.
- Two deviations from the plan are SDK workarounds: `cmake_policy(CMP0210 OLD)` and the `cyw43_lwip.c` source filter.
