---
title: 'Story 1.15: Verify Pico resource budgets and reliability'
type: 'feature'
created: '2026-12-07'
status: 'done'
baseline_revision: '29cc82d702f0281dfe78c637aec478863726ce71'
review_loop_iteration: 2
followup_review_recommended: false
context:
  - '{project-root}/docs/implementation-artifacts/epic-1-context.md'
  - '{project-root}/docs/planning-artifacts/architecture/architecture-picoloco-2026-11-29/ARCHITECTURE-SPINE.md'
warnings: [multiple-goals, oversized]
deferred:
  - summary: >-
      Nothing in this story has run on a Pico 2 W, so peak RAM, the 48-hour soak, watchdog recovery and the prototype checks are unverified on hardware.
    evidence: |-
      No Pico 2 W was attached: picotool found no device in BOOTSEL mode, and there was no USB serial port. The watchdog's arming and feeding and the Debug spin in main.cpp are built into the firmware only, so no host test runs them.
      Settle it on a Pico 2 W by running the evidence record's checks and recording each under Results:
      - verify_pico.py soak, for 48 h on the Release build;
      - verify_pico.py hang, on the Debug build;
      - the A/B power-cut procedure, with verify_pico.py slots;
      - the record's other rows.
    location: >-
      docs/verification/pico-resource-budgets.md (Checks on a Pico); src/app/main.cpp
    severity: medium
  - summary: >-
      Vendored Mongoose compiles its Pico-SDK OTA rollback code in despite MG_OTA_NONE, so mg_ota_poll() can call watchdog_update() while watchdog scratch 0 holds 2.
    evidence: |-
      Why it compiles in: mongoose.h:521 tests MG_OTA == MG_OTA_PICOSDK before MG_OTA_NONE (:4185) and MG_OTA_PICOSDK (:4204) are defined. Both read as 0, so the macros at :535-545 apply, and mongoose.c.o has U watchdog_update, from mg_ota_poll (mongoose.c:12504).
      Why it is dormant: only Mongoose's unused MG_OTA_BOOT_CHECK() sets scratch 0 to MG_OTA_FAILED (2). The feed also runs inside mg_mgr_poll, so it cannot hide a hung main loop.
      How to settle it: fix the test's order upstream, or stub MG_OTA_ROLLBACK_TIMER_FEED and MG_OTA_ROLLBACK_TIMER_START in mongoose_config.h. This story's contract keeps that file unchanged.
    location: >-
      third_party/mongoose/mongoose.h:521
    severity: low
  - summary: >-
      The lwIP and mbedTLS link-map check still runs after pico_add_extra_outputs, so an image that fails it has already been given a fresh UF2.
    evidence: |-
      CMakeLists.txt registers check_no_lwip.cmake as a POST_BUILD command after pico_add_extra_outputs(picoloco) (:207-211), just where baseline 29cc82d had it (:189-192). This story registers check_flash_reserve and check_firmware before it, so that a failing image gets no new UF2.
      The build still fails loudly. The README names this check apart from the ones that run before the UF2 is made, so it claims no missing UF2 for it.
      How to settle it: move the check above pico_add_extra_outputs, beside the other two. The map comes from a link option, so it already exists when the checks run.
    location: >-
      CMakeLists.txt:207-211
    severity: low
---

<intent-contract>

## Intent

**Problem:** NFR-1, NFR-2 and AD-10/AD-11 set budgets and a reliability bar that nothing checks or exercises yet:
- **Budgets.** Flash: image plus packed console ≤ 2 MB of 4 MB. RAM: peak (static + stack high-water + heap high-water) ≤ 400 KB of 520 KB. Limits: 6 inbound and 2 outbound connections, `MG_IO_SIZE` 2048, `MG_MAX_RECV_SIZE` 20480. Build: `-fno-exceptions -fno-rtti`, and no allocation by PicoLoco's own code. The build only guards the config sectors and lwIP.
- **Watchdog.** The firmware never arms one. README even says a `watchdog` reset "does not occur". `POST /api/debug/hang` doesn't exist.
- **Evidence.** There is no way to run, judge or record a 48-hour endurance run, a watchdog recovery or the prototype checks (TLS, `/me/player` size, mDNS).

**Approach:**
- **Firmware.** Arm the 8 s watchdog just before the main loop, and feed it only at the loop's top. A Debug build alone answers `POST /api/debug/hang` with `202`; once that answer is sent, the loop spins until the watchdog resets the Pico.
- **Build gate.** A post-build check measures and enforces the flash and static-RAM budgets, the C++ flags, allocation-free PicoLoco objects and the hang route's Release/Debug split, and prints the measurements.
- **Device tool.** `tools/verify_pico.py` runs:
  - the soak: endurance, RAM, growth and counter-metric checks, and whether polling, commands and renewals kept running;
  - the watchdog check;
  - a rerun of a soak's reports;
  - and a decode of the two config sectors, for the power-cut check.
- **Evidence record.** A committed document holds this run's build measurements and, for every on-device check, its procedure and status.

No Pico 2 W is attached to this run, so the on-device checks are recorded as not performed, owner George. Stories 1.3, 1.4 and 1.11 did the same.

## Boundaries & Constraints

**Always:**
- **Watchdog.**
  - `watchdog_enable(8000, true)` once, immediately before `for (;;)` in `main()`. `true` pauses it while a debugger halts the core.
  - `watchdog_update()` once, as the loop's first statement, and nowhere else.
  - Everything that runs before the loop stays before arming: the config write, `stdio_init_all()` and `wifi.start()` with its blocking `cyw43_arch_init()`.
- **Debug hang route.** Only where `PICOLOCO_DEBUG_BUILD` is defined (the Debug firmware's existing define).
  - `POST /api/debug/hang`, on that exact path with the query and body ignored, answers `202` `{"v":1}` with `kJsonHeaders`, and its slot remembers the request.
  - When that connection closes, `ConsoleServer::hang_requested()` becomes true for good.
  - Any other method on the path falls through to the packed files' `404`.
  - `hang_requested()` exists in every build and is always false outside Debug.
  - `main()`, in Debug only, checks it after `dispatcher.poll(...)` and then spins forever. The spin has a side effect (e.g. `__asm volatile("")`), so the compiler keeps it and nothing feeds the watchdog.
- **Mongoose limits.** `main.cpp` asserts `MG_IO_SIZE == 2048` and `MG_MAX_RECV_SIZE == 20480`, next to the `MG_ENABLE_POSIX_FS` assert. Host builds of Mongoose ignore `mongoose_config.h`, so only the firmware can show it sees these values.
- **`tools/check_firmware.py`** (Python ≥ 3.9, stdlib only).
  - **Registration.** It runs as a `POST_BUILD` command of `picoloco`, after the reserve check and before `pico_add_extra_outputs`, so a failing image gets no UF2. The three post-build scripts (`tools/check_flash_reserve.cmake`, `tools/check_firmware.py` and `tools/check_no_lwip.cmake`) are `LINK_DEPENDS` of `picoloco`, so editing one relinks the firmware and runs every check again.
  - **Arguments:**
    - `--elf $<TARGET_FILE:picoloco>`, `--readelf ${CMAKE_READELF}`, `--nm ${CMAKE_NM}`;
    - `--compile-commands ${CMAKE_BINARY_DIR}/compile_commands.json`;
    - `--build-type $<CONFIG>`;
    - `--objects $<TARGET_OBJECTS:picoloco> $<TARGET_OBJECTS:picoloco_core>`, with `COMMAND_EXPAND_LISTS`.
  - **Failure.** At the first violation below, it prints one `check_firmware: <reason>` line to stderr and exits 1.
  - **Flash.**
    - The image ends at the highest `load address + file size` among `readelf --program-headers --wide` `LOAD` lines with a non-zero file size and a load address in `[0x10000000, 0x20000000)`. This is how `tools/check_flash_reserve.cmake` measures it.
    - Image bytes = end − `0x10000000`, at most `0x200000` (2 MiB).
    - The packed console's bytes are the sum of the `nm --print-size` sizes of the symbols `picoloco_web_<digits>`. Finding none is a violation.
  - **Static RAM** = (`end` − `0x20000000`) + (`__scratch_x_end__` − `__scratch_x_start__`) + (`__scratch_y_end__` − `__scratch_y_start__`), at most 409,600 bytes (400 KiB). This is `chip_diagnostics.cpp`'s `static_bytes` formula.
  - **C++ flags.** Every `compile_commands.json` entry whose file ends in `.cpp`, `.cc` or `.cxx` must have `-fno-exceptions` as the last of `-fexceptions`/`-fno-exceptions`, and `-fno-rtti` as the last of `-frtti`/`-fno-rtti`. A missing flag is a violation, and so is finding no such entry. A missing or unreadable input file is a violation, named in the line.
  - **Allocation.**
    - PicoLoco objects are the `--objects` whose path contains `.dir/src/`: 34 today. SDK objects sit under `.dir/Users/…`, Mongoose's under `.dir/third_party/` and the packed console's under `.dir/generated_web/`.
    - No PicoLoco object may have an undefined (`nm -u`) symbol that matches `^_Zn[wa]` (any `operator new` or `new[]`), or is exactly one of these:
      - C allocators: `malloc`, `calloc`, `realloc`, `_malloc_r`, `_calloc_r`, `_realloc_r`, `memalign`, `_memalign_r`, `aligned_alloc`, `posix_memalign`, `valloc`, `pvalloc`, `reallocarray`, `free`, `_free_r`;
      - functions that return heap memory: `strdup`, `strndup`, `_strdup_r`, `_strndup_r`, `asprintf`, `vasprintf`, `_asprintf_r`, `_vasprintf_r`, `getline`, `getdelim`, `open_memstream`;
      - Mongoose's heap helpers: `mg_calloc`, `mg_free`, `mg_mprintf`, `mg_vmprintf`, `mg_strdup`, `mg_json_get_str`, `mg_json_get_b64`, `mg_json_get_hex`, `mg_file_read`, `mg_iobuf_init`, `mg_iobuf_add`, `mg_iobuf_resize`, `mg_iobuf_free`, `mg_rpc_add`.

      Mongoose's own buffers, connections, timers and TLS stay its business: PicoLoco reaches them only through calls that reference none of these.
    - `_Zdl…` (`operator delete`, from virtual destructors) and `__cxa_guard_*` are fine.
    - Finding no PicoLoco object is a violation.
    - **Completeness.** Every `compile_commands.json` entry whose object (its `output`, resolved against its `directory`) lies under `.dir/src/` must be among the PicoLoco objects. A missing one is a violation that names it, so no `src/` file can escape the check.
  - **Route split.** The bytes `/api/debug/hang` appear in the ELF exactly when `--build-type` is `Debug`.
  - **On success** it prints four `check_firmware:` lines:
    1. the image bytes and the packed console's share, against 2 MiB and the 4 MB flash;
    2. the static RAM against 400 KiB, noting that the runtime peak adds the stack and heap high-water marks of `GET /api/diag`;
    3. how many C++ files and PicoLoco objects were checked;
    4. the hang route: `compiled out (Release)` or `present (Debug)`.
- **`tools/verify_pico.py`** (Python ≥ 3.9, stdlib only).
  - **Interface.** Subcommands `soak`, `hang`, `report` and `slots`. `soak` and `hang` take:
    - `--host` (default `picoloco.local`);
    - `--out DIR` (default `<repo>/build/verify_pico/<soak|hang>-<UTC YYYYmmddTHHMMSSZ>`).

    `soak`, `hang` and `report` exit 0 only on `PASS`.
  - **Requests.** Each request times out after 5 s, or 2 s while `hang` waits for the reboot. It stores and prints only what `/api/state`, `/api/diag` and its own requests return; none of them holds a credential.
  - **`soak`** takes `--hours 48 --read-every 2.5 --diag-every 15 --command-every 600`, all floats; `--command-every 0` sends no commands. While it runs:
    - every `read-every` seconds it reads `GET /api/state`, as an open console does, which keeps the polls running;
    - every `diag-every` seconds it samples `GET /api/diag`;
    - a failed state read clears the last state;
    - every `command-every` seconds, it reads `GET /api/state` once more, counted like any read. When that read shows `volume.supported` `true` and an integer `volume.percent`, it posts `POST /api/volume?percent=<that level>`, which sounds the same. When the read fails, or the volume can't be set, it skips the command;
    - Ctrl-C ends the run early.

    `t` is the wall-clock seconds since the start, taken when each reply arrives. It appends each line to `samples.jsonl` as it goes:
    - first, `{"run":{...}}`: the host, the four settings, the UTC start, and the IPv4 lookup of `picoloco.local` (its addresses, or the error);
    - `{"t":…,"diag":{…}}` or `{"t":…,"diag_error":"…"}`;
    - `{"t":…,"command":{"percent":n,"status":code|null,"error":text|null}}`, or `{"t":…,"command":{"skipped":"volume unavailable"}}` or `{"t":…,"command":{"skipped":"state read failed"}}`;
    - last, `{"end":{"t":…,"reads_ok":n,"reads_failed":n,"stopped_early":bool}}`.

    It then writes `report.json` and `report.md`, and prints `report.md`.
  - **`report DIR`** rebuilds both reports from `DIR/samples.jsonl`. With no `end` line, the run stopped early at its last `t`.
  - **Request kinds**, from each upstream outcome's method and path:
    - a playback poll is `GET /v1/me/player`;
    - a device poll is `GET /v1/me/player/devices`;
    - a renewal is `POST /api/token`;
    - a command is any `PUT` or `POST` to a `/v1/` path.

    An outcome succeeded when its status is 2xx. It was unsuccessful when it has a `failure`, or a status of 400 or more.
  - **Outcome times.** An outcome's time on the run's clock is the `t` of the first sample that holds it, minus (that sample's `uptime_ms` − the outcome's `at_ms`) / 1000.
  - **Continuity caps.** For each request kind, take the run's start, the times of its successful outcomes clamped to the run, and the run's end. The longest stretch between consecutive points must not exceed the kind's cap:
    - renewals: 3,900 s (a renewal is due about every 3,300 s: 300 s before each 3,600 s token expires);
    - playback polls: 600 s;
    - device polls: 600 s;
    - commands: three times `--command-every`, or 1,800 s when it is 0.
  - **Verdict.** `FAIL` if there is any failure; otherwise `INCOMPLETE` if there is any shortfall; otherwise `PASS`. The rules are in the matrix and the Design Notes.
    - Samples keep their order in `samples.jsonl`; they are never sorted.
    - "Previous sample" means the previous successful diag sample.
    - The quarters split the time between the first and last successful samples into four equal parts. Growth compares the second, third and last.
    - A run lasts until its `end` `t`. It stopped early when its `end` says so, when it has no `end` line, or when it is more than 1 ms short of the hours requested.
    - The share of failed state reads comes from the `end` line; without one, it is unknown and judged by nothing.
  - **`report.md` and `report.json`** hold:
    - the verdict, with every failure and shortfall;
    - the host and the run's start and length, against the hours requested;
    - the diag samples and state reads, each counted as successful or failed, the share of failed state reads, and the longest gap;
    - how many samples showed each `spotify` status;
    - reboots;
    - the peak RAM (static, stack and heap high-water) against 409,600 bytes and 532,480 bytes (520 KiB);
    - the growth: for each connection shape in the second, third and last quarters, its lowest heap in use in each, and the two rises between them. Also the heap high-water mark at mid-run and at the end;
    - each request kind, counted as succeeded or unsuccessful, with its longest stretch without a success against its cap;
    - overlaps, pace violations and coverage gaps;
    - the prototype observations.
  - **`hang --timeout 120`:**
    1. reads `/api/diag`;
    2. posts `/api/debug/hang`;
    3. polls `/api/diag` every second until a reply's `uptime_ms` is below the milliseconds since the `202`.

    It writes `hang.json`, with the uptime and reset reason before and after, the seconds until the Pico stopped answering and answered again, and the verdict, and prints a summary.
  - **`slots DUMP`** decodes the two config sectors, as `picotool save -r 0x103FD000 0x103FF000 DUMP` saves them from a Pico in BOOTSEL mode: 8,192 bytes, slot A (flash `0x3FD000`) first and slot B (`0x3FE000`) at offset 4096.
    - **Decoding.** It reads the first 560 bytes of each slot with `core::ConfigRecord`'s documented layout. Little-endian, in order: magic `u32` `0x50434C43`, layout version `u16` 1, token length `u16`, sequence `u32`, generation (32 bytes), token (512 bytes), then the IEEE CRC-32 (`zlib.crc32`) of the first 556 bytes.
    - **Each slot's state** is one of:
      - `erased`, when all 560 bytes are `0xFF`;
      - `invalid (<reason>)`, at the first failing check of magic, layout version, token length (at most 512) and CRC;
      - `valid, sequence <n>`.
    - **Output.** It prints each slot's state, the newest valid record (the highest sequence) or that there is none, and a reminder that the dump holds the refresh token in plain text, to be kept private and deleted. It never prints the token, the token's length or the generation, and it writes no file.
    - **Exit status.** 0 once it has decoded; 2 when the file is missing, unreadable or not 8,192 bytes.
- **Tests.**
  - **Python.** `unittest`, each registered in `tests/CMakeLists.txt` like `check_flash_reserve` (with `PICOLOCO_TEST_WORK_DIR`).
  - **`check_firmware.py`.** Fake `readelf` and `nm` executables, as in `tests/tools/test_check_flash_reserve.py`.
  - **`verify_pico.py`.**
    - The analysis is tested as pure functions over synthetic samples.
    - The commands run end to end against a threaded `http.server` fake Pico, with sub-second settings.
  - **C++.** A second `console_http_test` build, with `PICOLOCO_DEBUG_BUILD`, runs only the `*DebugHang*` tests, under the prefix `debug.`.
- **Docs.** The docs describe what the firmware and tools do now. An on-device result is recorded only from a real run.

**Never:**
- Change the `/api/state` or `/api/diag` schema, `web/`, `src/core`, the poll schedule, the connection caps or Mongoose's configuration values.
- Feed the watchdog anywhere but the loop's top; add work on core 1 or an RTOS; allocate in PicoLoco code.
- Leave the hang route, `main()`'s `hang_requested()` check or the spin reachable in a Release build.
- Add a third-party Python or C++ dependency.
- Claim an on-device measurement, a `PASS` or "verified on hardware" without a Pico 2 W run.

## I/O & Edge-Case Matrix

| Scenario | Input / State | Expected Output / Behavior | Error Handling |
|----------|--------------|---------------------------|----------------|
| Gate passes | The Release and Debug builds | Four `check_firmware:` lines: Release says `compiled out (Release)` and Debug `present (Debug)`; the UF2 is produced | No error expected |
| Flash over budget | `LOAD` segments end past `0x10200000` | The build fails before the UF2 | The line names the image bytes and 2 MiB |
| Static RAM over budget | The static sum is above 409,600 | The build fails | The line names the bytes |
| C++ flags | A `.cpp` entry lacks `-fno-rtti`, or ends with `-fexceptions` | The build fails | The line names the file |
| Allocation | An object under `.dir/src/` has `U _Znwj`, `U malloc` or `U mg_mprintf` | The build fails | The line names the object and the symbol |
| Not PicoLoco's | Only `.dir/third_party/…` references `malloc`; `.dir/src/` objects have `U _ZdlPvj` and `U __cxa_guard_acquire` | It passes | No error expected |
| Object missing | A `compile_commands.json` entry whose `output` lies under `.dir/src/` isn't among `--objects` | The build fails | The line names the missing object |
| Route split | A Release ELF that contains `/api/debug/hang`, or a Debug ELF that doesn't | The build fails | The line names the build type |
| Hang, Debug | `POST /api/debug/hang` | `202` `{"v":1}`; `hang_requested()` true once that connection closes. On the Pico, the loop spins, the watchdog resets it about 8 s later, and `/api/diag` reports `reset_reason` `watchdog` | No error expected |
| Hang, other requests | `GET /api/debug/hang`, `POST /api/debug/hang/x`, and the other routes | `404`, or each route's usual answer; the flag stays false | No error expected |
| Hang, Release | `POST /api/debug/hang` | `404`; the flag stays false | No error expected |
| Soak passes | The full duration; samples that show no reboot; paced outcomes that don't overlap; at least one successful command, playback poll and device poll; no request kind without a success for longer than its cap; at most 1 % of state reads failed | `PASS`, exit 0 | No error expected |
| Reboot | Some sample's `uptime_ms` is lower than the previous sample's; or its `reset_reason` differs from the previous sample's; or `uptime_ms` + 30,000 < the previous sample's `uptime_ms` + Δt × 1000 | `FAIL`: it rebooted, with the new `reset_reason` | No error expected |
| RAM over budget | Some sample's static + stack high-water + heap high-water exceeds 409,600 | `FAIL`, with the peak | No error expected |
| Growth | For one (inbound, outbound) connection shape present in the second, third and last quarters, the lowest `heap_in_use_bytes` rises by more than 4,096 from the second quarter to the third, and again from the third to the last | `FAIL`: the heap keeps growing | A single rise is not growth: Mongoose keeps a reused connection's buffers at the size of its largest reply. A difference only between different shapes isn't growth either |
| Overlap | Within one sample, an outcome's `at_ms − duration_ms` is below the previous outcome's `at_ms` | `FAIL`: overlapping upstream requests | No error expected |
| Pace | Within one sample, there are more than ⌊span/2500⌋ + 1 + E playback polls, or more than ⌊span/10000⌋ + 1 + E device polls. The span is the window's last `at_ms` minus its first outcome's `at_ms − duration_ms` | `FAIL`: polls faster than the schedule, with the sample's `t` | E counts that sample's commands and unsuccessful outcomes |
| Shortfalls | It stopped early; no successful command, playback poll or device poll; a request kind without a success for longer than its cap, counting from the run's start to its end (for example, authorization expiring at hour 2, or the output going inactive so every later command is skipped); more than 1 % of the state reads failed; no successful diag sample; more than 600 s without one, counting from the run's start to its end; no connection shape present in all three of the second, third and last quarters | `INCOMPLETE`, with each reason; a cap's reason names the kind, the stretch and its start and end `t` | No error expected |
| Hang passes | `202`, then a reply with a lower uptime and `reset_reason` `watchdog` | `PASS` | No error expected |
| Hang fails | `404`; the Pico comes back with another reason; it answers without rebooting; no reply before the timeout; the first diag is unreachable | `FAIL`, with the reason | A `404` says to flash the `pico2_w_debug` build |
| Slots, torn write | A dump with slot A valid at sequence 7 and slot B whose CRC fails | `slot A: valid, sequence 7`, `slot B: invalid (CRC)`, newest valid record slot A, sequence 7, and the reminder; exit 0 | No error expected |
| Slots, other states | Slots that are erased, or have a bad magic, layout version or token length, or both valid at sequences 7 and 8 | Each slot's state, and the newest valid record or `no valid record`; no token, token length or generation is printed | No error expected |
| Slots, bad input | A missing file, or one that isn't 8,192 bytes | A `verify_pico:` usage message on stderr | Exit 2 |

</intent-contract>

## Code Map

**The saved attempts:**
- [spec-1-15-verify-pico-resource-budgets-and-reliability-attempt-2.patch](spec-1-15-verify-pico-resource-budgets-and-reliability-attempt-2.patch)
  - It holds the tree reviewed in loopback 1, which is the first attempt plus loopback 1's tasks. It applies cleanly to the baseline with `git apply`.
  - Its 13 files are the change set: the eight modified files below, plus `tools/check_firmware.py`, `tools/verify_pico.py`, `tests/tools/test_check_firmware.py`, `tests/tools/test_verify_pico.py` and `docs/verification/pico-resource-budgets.md`.
  - **In it, `verify_pico.py` has:**
    - `find_reboots` (drop or lag);
    - `heap_growth`, which compares the second and last quarters, with `GROWTH_TOLERANCE_BYTES` 4,096;
    - `coverage_gaps`, `success_times`, `continuity`, `spotify_statuses`, `analyze` and `render_markdown`;
    - the I/O: `soak_loop`, whose command branch uses the last successful `state`; `observe_hang`; `run_slots`; `build_parser`.
  - **In it, `check_firmware.py` has** `ALLOCATORS`, `FREES` and `check_allocation`, which takes the PicoLoco objects from `--objects`.
- [spec-1-15-verify-pico-resource-budgets-and-reliability-attempt-1.patch](spec-1-15-verify-pico-resource-budgets-and-reliability-attempt-1.patch) -- the first attempt; superseded by attempt-2.

**Firmware:**
- `src/app/main.cpp`
  - **Includes and asserts:** `#include "pico/stdlib.h"` (:30), and the `static_assert(MG_ENABLE_POSIX_FS == 0, …)` (:39) that the new asserts join.
  - **`PICOLOCO_DEBUG_BUILD`** (:43) already gates `kLogEcho`. `kPollTimeoutMs` (:51).
  - **`main()`** (:104): `start_memory_marks()` and `read_reset_reason()` come first (:110–111); `wifi.start()` is at about :143. The loop (:148–152) holds `mg_mgr_poll` (:149) and `dispatcher.poll(...)` (:151).
  - `console` is a function-local `static` (:135–137), so the loop can call `console.hang_requested()`.
- `src/adapters/http/console_server.hpp`
  - **The class comment** (:20–44) lists every route; add the Debug route.
  - `kMaxConnections = 6` (:46), `Slot {connection, answered}` (:66–69), `slots_` (:93).
- `src/adapters/http/console_server.cpp`
  - **Routing.** `answer()` (:137): the route chain ends with `/api/diag` → `diagnose(c)` (:159–161), then `else` → `mg_http_serve_dir` (:162–168).
  - **Model to copy.** `sync()` (:242) is the model: `mg_http_reply(c, kAccepted, kJsonHeaders, "{\"v\":1}")`.
  - **Connections.** `closed()` (:269) resets the slot of an accepted connection, and `slot_of()` (:282).
  - `kJsonHeaders` is in `src/adapters/http/api_error.hpp:14`.
- `src/adapters/platform/chip_diagnostics.cpp` (read only)
  - `memory_marks()` (:77): the static-bytes formula the gate repeats.
  - `read_reset_reason()` (:96) already returns `watchdog` when `watchdog_enable_caused_reboot()`.
  - `hardware/watchdog.h` is already linked through `pico_stdlib`.
- **Read only:**
  - `src/adapters/mongoose_config.h:14–15` (`MG_IO_SIZE`, `MG_MAX_RECV_SIZE`) and `:19` (`MG_ENABLE_CHACHA20 0`: AES-128-GCM is the only cipher).
  - `src/adapters/spotify/upstream_transport.hpp` (one slot per host, `kHostCount` 2).
  - `src/core/upstream_scheduler.hpp:11` (at most one request in flight).
  - `src/core/poller.hpp:46–48` (2500, 10000 and 60000 ms).
  - `src/core/upstream_outcomes.hpp` (`at_ms` = when it was recorded, i.e. completed; `duration_ms` counts from the accepted send; 20 kept).
  - `src/adapters/spotify/player_endpoint.hpp:19–80` and `token_endpoint.hpp:17` (the paths).
  - The Mongoose Pico W driver: `third_party/mongoose/mongoose.c:34174` (`cyw43_arch_init`, at init) and `:34300` (an async connect).
  - `src/core/token_manager.hpp:29` -- `kRenewEarlyS` is 300, and Spotify's tokens last 3,600 s, so a healthy Pico renews about every 3,300 s. The renewal cap rests on this.
- **Mongoose's connection buffers (read only), for the growth rule:**
  - `third_party/mongoose/mongoose.c:5484` -- `mg_iobuf_del` moves the data down but never shrinks the buffer, and the shrink at `:16240` is commented out.
  - `:9500–9502` -- a connection's `recv`, `send` and `rtls` buffers are freed only when it closes.
  - The upstream transport reuses one connection per host, so the api host's connection keeps its buffers at the size of its largest reply so far. A larger reply, such as a new device in the device list, steps the heap in use up once.
- **The A/B store, for `slots` and the power-cut procedure (read only):**
  - `src/core/config_record.hpp` -- the documented 560-byte layout, `kMagic` `0x50434C43`, `kLayoutVersion` 1 and the CRC-32. `tests/core/config_record_test.cpp:63` pins the IEEE check value `0xCBF43926`, which `zlib.crc32` matches.
  - `src/adapters/store/flash_config_store.cpp:22–23` -- slot A is at `0x3FD000` and slot B at `0x3FE000`.
    - Each record is written padded with `0xFF` to 768 bytes. A write erases the slot that doesn't hold the newest valid record, then programs it.
    - The boot-time write runs in `main()` before USB stdio starts, so within a few hundred milliseconds of power-up.
  - `tools/gen_config.py:97` -- the generation is a SHA-256 over the four config values, so a new refresh token changes it, and the next first boot writes a record. Comments don't change it.
  - `tools/auth_helper.py:228` -- `--output` writes a second config without touching `config.local`.

**Build:**
- `CMakeLists.txt`
  - The post-build steps: `check_flash_reserve.cmake` (:182–188), `pico_add_extra_outputs` (:189) and `check_no_lwip.cmake` (:190–196).
  - The Debug define (:161–164); `-fno-exceptions -fno-rtti` (:73, :159).
  - The cache sets `CMAKE_NM` and `CMAKE_READELF`.
- `tools/check_flash_reserve.cmake` -- the `LOAD` parsing to mirror.
- **Today's measurements** (`build/pico2_w`):
  - the image ends at `0x10080c40` (527,424 bytes);
  - the packed console is 51,242 bytes;
  - `end` is `0x2000b7f0`, so static RAM is 47,088 bytes, and both scratch sections are empty;
  - all 35 C++ entries carry both flags;
  - the 34 PicoLoco objects reference only `_ZdlPvj` and `__cxa_guard_*`.
- `$<TARGET_OBJECTS:picoloco>` also lists the ~101 SDK objects, under `picoloco.dir/Users/…`.
- `build/pico2_w/compile_commands.json` -- each of its 34 entries under `src/` has an absolute `output`, e.g. `…/CMakeFiles/picoloco_core.dir/src/core/backoff.cpp.o`. That is what the completeness check compares with `--objects`.
- `CMakeLists.txt` -- `picoloco` has no `LINK_DEPENDS` yet, so editing a post-build script doesn't relink it.

**Tests:**
- `tests/adapters/console_server_test.cpp`
  - **The fixture** (:158–292): `post()` (:202) waits for the server to close; `expect_api_reply()` checks the JSON headers.
  - **The diag route tests end at** :1130; add the hang tests after them.
- `tests/CMakeLists.txt`
  - `console_http_test` (:186–206): copy it for `console_debug_http_test`.
  - The Python tests (:232–288). `gtest_discover_tests` takes `TEST_PREFIX` and `TEST_FILTER`.
- `tests/tools/test_check_flash_reserve.py` -- the fake-tool pattern.
- **Existing coverage to cite:**
  - the 7th inbound connection is closed (`console_server_test.cpp:379`);
  - one connection per host (`upstream_transport_test.cpp:168–183`);
  - torn A/B writes (`flash_config_store_test.cpp:195`, `:212`);
  - live AES-128-GCM TLS (`spotify_tls_live_test`, labelled `network`).

**Docs:**
- `README.md`
  - `### Pico 2 W firmware` (:47–73), whose "The build fails if…" sentence is at :53.
  - `### Wi-Fi, mDNS and time` (:75).
  - The `GET /api/diag` paragraph (:826–864), where `reset_reason` says "it arms none yet, so this does not occur" (:832).
  - `## License` (:865).
- `docs/implementation-artifacts/deferred-work.md` -- the open A2 UF2 check, which the evidence record links.
- `docs/implementation-artifacts/spec-1-6-see-live-playback-and-progress.md:437` -- story 1.6 left a live capture of the Spotify fixtures "to the first hardware run (story 1.15)".
- `docs/planning-artifacts/prds/prd-picoloco-2026-11-29/prd.md:75` -- the PRD's first-prototype checks: device restrictions, token persistence, mDNS, and TLS/JSON memory demand.
- `web/app.mjs:1161`, `:1306` -- only the ↻ Sync button posts `/api/sync`. An open console adds no polls on its own.

## Tasks & Acceptance

**Execution:**
- `docs/implementation-artifacts/spec-1-15-verify-pico-resource-budgets-and-reliability-attempt-2.patch` -- From the repository root, apply it with `git apply` before anything else. Keep its 13 files as they are, except where a task below changes them. -- The tree reviewed in loopback 1; see the Spec Change Log's KEEP.
- `CMakeLists.txt` -- Add `tools/check_flash_reserve.cmake`, `tools/check_firmware.py` and `tools/check_no_lwip.cmake` to the `LINK_DEPENDS` of `picoloco`, with a comment. -- Editing a check runs it again.
- `tools/check_firmware.py`:
  - Add `mg_file_read`, `mg_iobuf_init`, `mg_iobuf_add`, `mg_iobuf_resize`, `mg_iobuf_free` and `mg_rpc_add` to `ALLOCATORS`, and `mg_iobuf_free` to `FREES`.
  - Add the completeness check: every `compile_commands.json` entry whose `output`, resolved against its `directory` and normalized, lies under `.dir/src/` must be among the normalized PicoLoco objects. A missing one is a violation that names it.
  - Update the module docstring.

  -- The contract's widened list and completeness rule.
- `tools/verify_pico.py`:
  - **Reboots.** `find_reboots` also flags a sample whose `reset_reason` differs from the previous sample's.
  - **Growth.**
    - `heap_growth` takes, for each (inbound, outbound) shape present in the second, third and last quarters, the lowest heap in use in each.
    - It flags the heap as growing when it rises by more than 4,096 bytes from the second to the third, and again from the third to the last.
    - It reports both rises.
    - With no shape in all three quarters, growth is unmeasured, which is a shortfall.
    - Correct `GROWTH_TOLERANCE_BYTES`'s comment: a reused connection keeps its buffers at its largest reply's size, so the baseline can step up once; a leak keeps rising.
  - **Commands.**
    - A failed state read clears `state`.
    - When a command falls due, it reads `GET /api/state` once more, counting the read as usual. It posts the level that read shows, or records `{"skipped": "state read failed"}` or `{"skipped": "volume unavailable"}`.
  - **Help.** Update the module docstring and the `soak` help. The `INCOMPLETE` list names every shortfall, including the three-quarter one, and the `FAIL` list gives the new reboot and growth rules.

  -- The contract's amended rules, and the review's findings.
- `tests/tools/test_check_firmware.py`:
  - A PicoLoco object that references `mg_file_read`, `mg_iobuf_init` or `mg_rpc_add` fails, and one that references `mg_iobuf_free` "frees heap memory".
  - A `compile_commands.json` entry under `.dir/src/` whose object isn't among `--objects` fails, naming it. An entry for a SDK or Mongoose object outside `.dir/src/` needs no object.

  -- The widened list and completeness.
- `tests/tools/test_verify_pico.py`:
  - **Reboots.** A reset with no drop and no 30 s lag, but a changed `reset_reason` (uptime 10 s with `reboot`, then 20 s with `watchdog`, 30 s apart), fails.
  - **Growth.**
    - A single rise of more than 4,096 bytes, into the third or into the last quarter only, doesn't fail.
    - Rises of more than 4,096 bytes into both fails, naming the shape and both rises.
    - A shape missing from the third quarter is the unmeasured-growth shortfall.
    - Update the existing growth tests to the three-quarter rule.
  - **Commands.**
    - A command whose fresh read fails is skipped as `state read failed`, and posts nothing.
    - After a failed read, no command uses the older state.
  - **Failed reads, end to end.** The stand-in Pico fails every Nth `GET /api/state` with a 503. The `end` line's `reads_ok` and `reads_failed` match the stand-in's counts, and `report.json` shows the share. Above 1 %, the run has the shortfall.
  - **Help.** `soak --help` lists the connection-shape shortfall.

  -- The new rules.
- `README.md`:
  - **`### Verifying on a Pico`:**
    - the reboot rule, with a changed `reset_reason`;
    - the growth rule: two rises in a row, why a single rise isn't growth, and the three-quarter shortfall;
    - the command's fresh read. A volume change made in the seconds before a command can still be undone by it, because the Pico reports Spotify's level up to a poll late.
  - **The valid-soak list:** starting right after flashing makes the run cover the new firmware from its first boot. On a Pico that was already running, check the first sample's uptime and reset reason in the report.

  -- User documentation.
- `docs/verification/pico-resource-budgets.md`:
  - **The Watchdog budget row's "Checked by" cell:** recovery by `verify_pico.py hang` on the Debug build; the 8 s timeout and the feed at the loop's top by `src/app/main.cpp` and the `src/` search.
  - **The Endurance budget row and the soak row:** the growth rule.
  - **"A valid soak":** the first-sample wording.
  - **Build measurements and host-evidence counts:** record them again, from this run's final builds and tests.

  -- The evidence record.
- `docs/implementation-artifacts/sprint-status.yaml` -- At finalization, set `1-15-verify-pico-resource-budgets-and-reliability` to the run's final status. -- Sprint tracking.

**Acceptance Criteria:**
- Given the host preset, when it is configured, built and tested, then every test passes. That includes `check_firmware`, `verify_pico`, `debug.*DebugHang*` (with `DebugHangIsNotRequestedWhileItsConnectionIsOpen`), `console_http_test`, `layering`, `check_flash_reserve` and `web_console`.
- Given the `pico2_w` and `pico2_w_debug` presets, when both are built from clean, then:
  - both link;
  - the reserve and lwIP checks pass;
  - each prints its four `check_firmware:` lines: the Release image within 2 MiB and `compiled out (Release)`, the Debug image `present (Debug)`;
  - both UF2 files exist.
- Given the Debug ELF, when `check_firmware.py` runs on it by hand with `--build-type Release` and the other arguments as CMake passes them, then it exits 1 and names the hang route.
- Given `src/`, when it is searched, then:
  - `watchdog_update` and `watchdog_enable` each appear once, in `main()`'s loop top and just before the loop;
  - `/api/debug/hang` appears in code only inside `#ifdef PICOLOCO_DEBUG_BUILD`.
- Given `tools/verify_pico.py`, when `soak --help`, `hang --help`, `report --help` and `slots --help` run, then each documents its arguments and defaults.
- Given the README and the evidence record, when they are read, then they:
  - match the firmware and tools, including a valid soak's prerequisites and caps;
  - no longer say the watchdog is unarmed;
  - hold this run's real build measurements;
  - mark every on-device check as not performed, including the three new rows.

## Spec Change Log

### 2026-12-07 — Loopback 1: the intent gap resolved, the power-cut procedure redesigned
- **Trigger.** The review pass of 2026-12-07 (see the triage log):
  - **`intent_gap`** (Blind Hunter 2 and 4, Intent Alignment f): a soak passed with one success of each request kind anywhere in the run. The run halted with three questions. George answered "you decide for the best answer", so the decisions below amend the intent contract.
  - **`bad_spec`** (Blind Hunter 12): Verification's manual check 3, and so the evidence record's A/B row, couldn't show which record survived a torn write.
  - **Patch-class findings, folded in as tasks:**
    - Edge Case Hunter 1: a reboot on any drop in uptime;
    - Verification Gap 1: the latch-on-close test;
    - Edge Case Hunter 3, with Verification Gap's other finding: the `--hours` tolerance;
    - Edge Case Hunter 5 and 19: coverage gaps;
    - Blind Hunter 6, with Edge Case Hunter 13: the allocator list;
    - Blind Hunter 10: a soak's prerequisites;
    - Blind Hunter 13: the heap's users;
    - Intent Alignment b: the checks handed to this story.
- **Decisions:**
  1. **Continuity.** Option (c): a cap per kind, derived from the firmware's schedules. Renewals 3,900 s; playback and device polls 600 s each; commands three times `--command-every`, or 1,800 s when it is 0.
  2. **No active output.** A run whose output goes inactive is `INCOMPLETE` through the command cap. A valid soak keeps music playing on one output whose volume Spotify can set.
  3. **Degraded stretches.** The caps judge them, and more than 1 % failed state reads also makes a run `INCOMPLETE`. Never `FAIL`, since the soak can't tell a Pico fault from a network or Spotify one. The report counts each `spotify` status.
- **Amended inside the contract:**
  - the Approach's device-tool bullet;
  - the allocator list;
  - `verify_pico.py`'s interface (with `slots`), outcome times, continuity caps, verdict details and report contents, and the `slots` subcommand;
  - the matrix rows Allocation, Soak passes, Reboot and Shortfalls, and three Slots rows.
- **Amended outside it:** the Code Map, the Tasks (which now start from the saved attempt), the ACs, the Design Notes (continuity, failed reads, coverage gaps, reboot, the power-cut procedure, the three new on-device rows) and Verification.
- **Known-bad states this avoids:**
  - `PASS` for a run whose polling, commands or renewals stopped early;
  - a watchdog boot loop faster than 30 s passing as no reboot;
  - a power-cut procedure whose "still renews" holds even with a broken A/B scheme;
  - a full fractional-hour run reported as stopped early;
  - heap-returning Mongoose helpers passing the allocation gate;
  - a coverage-gap rule that missed gaps after a window that wasn't full.
- **KEEP**, from the saved and reviewed first attempt:
  - the watchdog's arming and feeding, and the Debug spin, in `main.cpp`;
  - the route and its latch on close in `console_server.*`;
  - `check_firmware.py`'s rules, their order, its four output lines, and its CMake registration;
  - from `verify_pico.py`:
    - its structure: pure analysis, then I/O;
    - the `samples.jsonl` format;
    - the overlap, pace, growth, RAM and 600 s diag-gap rules;
    - `hang` and `report`;
    - refusing to overwrite an earlier run, and tolerating a cut-short last line;
  - the `debug.` console test build;
  - the structure of the README sections and the evidence record;
  - every existing test, except where a task changes the rule it pins.

### 2026-12-07 — Loopback 2: the growth rule redecided, and the second review's findings folded in
- **Trigger.** The review pass of loopback 1 (see the triage log):
  - **`intent_gap`** (Blind Hunter 3): the contract's growth rule could `FAIL` a healthy run, because Mongoose keeps a reused connection's buffers at its largest reply's size. Resolved under George's standing instruction, "you decide for the best answer", as before.
  - **Patch-class findings, folded in as tasks:**
    - Blind Hunter 1 and Edge Case Hunter 9: a reboot shown by a changed `reset_reason`;
    - Verification Gap 2 and Edge Case Hunter 4: the gate's object completeness;
    - Verification Gap 3: an end-to-end test of failed state reads;
    - Edge Case Hunter 10: the command's fresh read;
    - Blind Hunter 5 and Edge Case Hunter 5: the widened list;
    - Blind Hunter 11 and Edge Case Hunter 2: `LINK_DEPENDS`;
    - Edge Case Hunter 16: `soak --help`;
    - Blind Hunter 2: the first-sample wording;
    - Blind Hunter 7: the evidence record's Watchdog row.
- **Decision.** Growth means continuing growth: for one connection shape, the lowest heap in use rises by more than 4,096 bytes from the second quarter to the third, and again from the third to the last. A single step, of any size, is a buffer that grew once and stays. With no shape present in all three quarters, growth is unmeasured, which is a shortfall.
- **Amended inside the contract:**
  - the gate's registration (`LINK_DEPENDS`);
  - the allocator list, and the gate's completeness rule;
  - the soak's command (a fresh read, and a failed read clears the state), with its `samples.jsonl` skip reason;
  - the quarters and the growth part of the report;
  - the matrix rows Reboot, Growth and Shortfalls, and a new row, Object missing.
- **Amended outside it:** the Code Map (attempt-2 as the base, Mongoose's buffer facts, `compile_commands.json` outputs, `LINK_DEPENDS`), the Tasks, the Design Notes (completeness, reboot, growth, commands) and Verification.
- **Known-bad states this avoids:**
  - a `FAIL` for a healthy 48-hour run after one larger reply;
  - an early reboot passing unnoticed;
  - a gate that silently checks fewer objects;
  - a soak command that sets a stale volume;
  - a gate change that never runs on an up-to-date ELF;
  - a failed-read counter that no test pins.
- **KEEP**, from the attempt-2 tree reviewed in loopback 1:
  - everything loopback 1 kept, and the loopback 1 work: the continuity caps, failed reads, statuses, the reboot rule on any drop with file order, the `--hours` tolerance, coverage gaps, `slots` and its tests, the latch-on-close test, and the widened list;
  - the README sections and the evidence record as amended in loopback 1, including the power-cut procedure and the three new rows;
  - every test, except where a task changes the rule it pins: the growth tests move to the three-quarter rule.

## Review Triage Log

### 2026-12-07 — Review pass
- verdicts: 50 findings — high 1, medium 8, low 32, false 9, maybe-false 0
- outcome: an `intent_gap` entry (BH2, BH4, IA-f) halts this pass. The attempted change is saved as [spec-1-15-verify-pico-resource-budgets-and-reliability-attempt-1.patch](spec-1-15-verify-pico-resource-budgets-and-reliability-attempt-1.patch), and the code changes were reverted. The `bad_spec`, `patch` and `defer` entries below are moot this pass: none was applied or deferred.
- findings:
  - `[low]` `[defer]` (Blind Hunter 1) Mongoose's OTA rollback code compiles into the firmware and can call `watchdog_update()`, so "the loop feeds it … and nothing else does" is inaccurate.
    - **Verified.**
      - `mongoose.h:521` tests `MG_OTA == MG_OTA_PICOSDK` before either name is defined (`:4185`, `:4204`). Both evaluate to 0, so the Pico-SDK macros apply.
      - `mg_ota_poll()` (`mongoose.c:12504`, called from every `mg_mgr_poll`) feeds the watchdog while scratch 0 holds `MG_OTA_FAILED` (2).
      - `mongoose.c.o` has `U watchdog_update`.
    - **Dormant.** Only Mongoose's unused `MG_OTA_BOOT_CHECK()` sets that state. The feed runs inside `mg_mgr_poll`, so it cannot mask a hung loop.
    - **Route.** Pre-existing in the vendored Mongoose. Moot this pass.
  - `[medium]` `[intent_gap]` (Blind Hunter 2) A soak passes with one success of each request kind anywhere in the run.
    - **Verified.** In `analyze()`, a shortfall fires only on zero successes, and `wifi`, `sntp` and `spotify` are never read. So `PASS` goes to a Pico that reaches `auth_expired` at hour 2 (polls and renewals then stop for the boot), and to one whose output goes inactive overnight (every later volume command is skipped).
    - **Why it's an intent gap.** AC4 needs polling, periodic commands and renewals to "run for 48 hours". The contract's PASS and Shortfalls rows fix "at least one". A continuity rule has several defensible forms, and the contract can't change without George.
    - The patch is saved as above.
  - `[low]` `[reject]` (Blind Hunter 3) `hang` never checks that the reset came about 8 s after the `202`.
    - True, but AC5 asks for the reboot and the reset reason.
    - `hang.json` records both times, and the timeout is a single reviewed constant.
    - A timing rule adds a branch against an unlikely mistake.
  - `[medium]` `[intent_gap]` (Blind Hunter 4) Failed state reads are only totalled and never judged, so a run where half the `GET /api/state` reads failed passes.
    - **Verified.** `end.reads_failed` feeds no rule.
    - **Root cause.** The same as Blind Hunter 2: the run-health rules only check for presence. `--read-every ≥ 60` falls under the same question.
  - `[low]` `[reject]` (Blind Hunter 5) Coverage gaps don't affect the verdict, and `--diag-every` is unbounded.
    - At the default 15 s, 20 outcomes cover ≥ 40 s, so the windows overlap.
    - Only a non-default setting weakens the checks, and a bound adds validation.
  - `[low]` `[patch]` (Blind Hunter 6) The allocator list misses helpers that return heap memory, and `free`.
    - **Missing:** `mg_mprintf`, `mg_vmprintf`, `mg_json_get_str`, `mg_calloc`, `mg_strdup`, `asprintf`, `_memalign_r`, `free`, `_free_r`, `mg_free` and others.
    - **Verified.** No PicoLoco object references any of them today, so widening `ALLOCATORS` (with the README list and a test) is a safe data change.
    - Moot this pass.
  - `[low]` `[reject]` (Blind Hunter 7) The flag check can't see exception machinery linked in through `std::__throw_*`.
    - AC3 asks for the flags, and the image holds none of those symbols.
    - A new ELF rule goes beyond a direct correction, for an unlikely future call.
  - `[low]` `[reject]` (Blind Hunter 8) The `.dir/src/` substring misclassifies objects when the SDK lives under `/src/`, or the checkout path contains `.dir/src/`.
    - Neither layout is in use (the SDK is in `~/.pico-sdk`), and the result is a loud false failure.
    - The suggested regex doesn't fix the `/src/` SDK case, and deriving the objects from `compile_commands.json` adds machinery.
  - `[low]` `[reject]` (Blind Hunter 9) A step of the host's wall clock can fake a reboot, or reorder samples.
    - True for steps over 30 s, but macOS slews small offsets, and the wall clock handles a sleep correctly.
    - A clock that runs through sleep takes platform-specific code.
  - `[low]` `[patch]` (Blind Hunter 10) The README doesn't say what a valid soak needs: a host that stays awake, a terminal that survives, an active output whose volume can be set, and music playing.
    - **Verified missing.** A laptop sleep alone makes a 48-hour run `INCOMPLETE`, so it is likely to happen.
    - The fix is README text. Moot this pass.
  - `[low]` `[reject]` (Blind Hunter 11) A failed gate leaves the previous UF2 in place.
    - True, and pre-existing for `check_flash_reserve`, which registers its check before the UF2 step for the same reason.
    - The failure is loud, and a PRE_LINK cleanup step adds build machinery for a rare case.
  - `[medium]` `[bad_spec]` (Blind Hunter 12) The power-cut procedure can't show that the A/B scheme recovers the last valid record.
    - **Verified.** A torn provisioning write heals itself: the compiled values are used and rewritten at the next boot. So "still renews" holds even with a broken A/B scheme, and nothing inspects which record survived.
    - **Source.** The spec's Verification, manual check 3.
    - **A sound procedure needs spec design:** dumps of both slots before and after, the sequence and CRC inspected, and a runtime save of a refresh token.
    - Moot this pass.
  - `[low]` `[patch]` (Blind Hunter 13) The evidence record says Mongoose's I/O buffers and TLS are the heap's only users.
    - That's wrong: `mg_alloc_conn()` and `mg_timer_add()` allocate too (`mongoose.c:9475`, `:9578`).
    - A one-sentence correction. Moot this pass.
  - `[low]` `[reject]` (Blind Hunter 14) The soak doesn't report the connection maxima against 6 and 2.
    - The diagnostics count from the fixed arrays that enforce the caps (6 slots, and one per host), so a maximum would restate the code.
    - Host tests cover the 7th connection being closed.
  - `[low]` `[reject]` (Blind Hunter 15) The mDNS observation is weak: one lookup at the start, never compared with the Pico's address.
    - With the default `--host picoloco.local`, every request of the run resolves the name.
    - A comparison adds logic for the rare `--host <ip>` case.
  - `[low]` `[reject]` (Blind Hunter 16) Nothing survives a watchdog reset to show where the loop hung.
    - That is a new diagnostics feature, not a defect of this change: before it, a hang never recovered.
    - A soak still reports the reboot.
  - `[low]` `[reject]` (Blind Hunter 17) The soak's files don't record which firmware was tested.
    - The evidence record's Results template asks for the revision and the build type by hand.
    - Recording git state at run time wouldn't identify what was flashed.
  - `[high]` `[patch]` (Edge Case Hunter 1) A reboot whose uptime drops by less than 30 s − Δt goes undetected.
    - **Verified** against `find_reboots()`: a Pico that reboots every 25 s, sampled every 15 s, is never flagged, so a watchdog boot loop can `PASS`.
    - **Fix.** Also flag any drop in uptime: within a boot uptime never drops, so there are no false positives. Keep the samples in file order, so that a host clock step can't fake a drop.
    - Moot this pass.
  - `[low]` `[reject]` (Edge Case Hunter 2) Steps of the host's wall clock. Same root cause and reason as Blind Hunter 9.
  - `[low]` `[patch]` (Edge Case Hunter 3) A fractional `--hours`, such as 0.1 or 1.1, marks a full run `INCOMPLETE`.
    - **Verified.** `end.t` is rounded to 3 decimals and compared with `hours * 3600`, which is 360.00000000000006 for 0.1.
    - **Fix.** Compare with a one-millisecond tolerance. Moot this pass.
  - `[false]` `[reject]` (Edge Case Hunter 4) `--command-every 0`, or a volume that can never be set, makes every run `INCOMPLETE`.
    - That is intended: AC4 requires periodic commands, and the contract's Shortfalls row lists "no successful command".
    - Commands sent from a console count.
  - `[low]` `[patch]` (Edge Case Hunter 5) A coverage gap is missed when the previous window held fewer than 20 outcomes.
    - **Verified.** `len(previous) < WINDOW_CAPACITY` skips it.
    - **Fix.** Flag any window that shares none of the outcomes of a non-empty previous window in the same boot. Moot this pass.
  - `[low]` `[reject]` (Edge Case Hunter 6) A stalled lookup of `picoloco.local` can stretch a request past its timeout.
    - The verdicts stay correct, since they rest on uptimes; only the waiting gets longer.
    - Resolving once would change how the tool connects.
  - `[low]` `[reject]` (Edge Case Hunter 7) `204` replies to `GET /v1/me/player` don't appear in the `/me/player` observation.
    - They have no body, so they say nothing about the receive limit.
    - They are counted in the playback-poll totals.
  - `[low]` `[reject]` (Edge Case Hunter 8) An `--out` that is a file, or can't be written, ends in a traceback. That is an operator error that fails loudly, and a guard is code for a rare mistake.
  - `[low]` `[reject]` (Edge Case Hunter 9) A hand-edited run line without numeric settings crashes `report`. The tool always writes numbers, so only a corrupted file gets there.
  - `[low]` `[reject]` (Edge Case Hunter 10) A disk error during a soak aborts it without reports. `samples.jsonl` is flushed after every line, and `report DIR` rebuilds a killed run, as the README says.
  - `[low]` `[reject]` (Edge Case Hunter 11) `--read-every` of 60 s or more, or `--diag-every` over 600 s, defeats the run. These are non-default settings, and validating them is code against a deliberate misuse.
  - `[low]` `[reject]` (Edge Case Hunter 12) The `.dir/src/` substring. Same root cause and reason as Blind Hunter 8.
  - `[low]` `[patch]` (Edge Case Hunter 13) Allocating through `mg_mprintf`, `mg_json_get_str`, `mg_calloc` or `asprintf` passes the gate. Same root cause as Blind Hunter 6. Moot this pass.
  - `[low]` `[reject]` (Edge Case Hunter 14) A C++ file named `.C`, `.c++` or `.cp`, or a `.c` file built with `LANGUAGE CXX`, would be skipped. The repository and the SDK use `.cpp`, and classifying by compiler adds logic for files that don't exist.
  - `[low]` `[reject]` (Edge Case Hunter 15) Unbalanced quoting in `compile_commands.json` raises a traceback. CMake writes valid quoting here, and a malformed file fails loudly either way.
  - `[false]` `[reject]` (Edge Case Hunter 16) A second symbol named `end` or `__scratch_*` would skew the static RAM. `nm` on the Release ELF lists exactly one `end` and one of each scratch symbol.
  - `[low]` `[reject]` (Edge Case Hunter 17) A stale UF2 after a failed gate. Same root cause and reason as Blind Hunter 11.
  - `[false]` `[reject]` (Edge Case Hunter 18) A hang request whose client resets before the `202` still hangs the Pico.
    - That is intended: the Design Notes say a client that drops early still gets its hang, because its request was whole.
    - `DebugHangIsRequestedWhenTheClientDropsEarly` pins it.
  - `[low]` `[patch]` (Edge Case Hunter 19) The README describes a coverage gap as "more than twenty requests … some went unseen", but exactly 20 also counts.
    - Same root cause as Edge Case Hunter 5.
    - **Fix.** Reword to "twenty or more … may have gone unseen". Moot this pass.
  - `[false]` `[reject]` (Edge Case Hunter 20) `/api/debug/hang` appears outside the `#ifdef`, in the class comment.
    - The spec requires the route documented there. The code is only under the guard, and the gate proves that the Release ELF lacks the bytes.
    - The fix would edit this build's spec.
  - `[false]` `[reject]` (Edge Case Hunter 21) Run by hand without `--objects`, the gate fails on the objects before it reaches the route.
    - The spec's command passes the objects "as CMake passes them".
    - Run that way on the Debug ELF with `--build-type=Release`, it exits 1 and names `/api/debug/hang` (verified).
  - `[medium]` `[patch]` (Verification Gap 1) The DebugHang tests can't tell a latch on close from a latch in the handler.
    - **Pre-verified.** A mutant that sets the flag in the handler passed all five tests.
    - **Fix.** Add a test that waits for `hang_requested()`, then expects no open connection. Moot this pass.
  - `[medium]` `[defer]` (Verification Gap 2) Arming and feeding the watchdog, and the Debug spin, have no executed verification.
    - **Pre-verified.** `main.cpp` is built into the firmware only, and no Pico 2 W is attached.
    - Closing it needs `verify_pico.py hang` and a soak on hardware, which the evidence record tracks. Moot this pass.
  - `[low]` `[patch]` (Verification Gap, other 1) `--hours 1.1` reports a full run as `INCOMPLETE`. Same root cause as Edge Case Hunter 3. Moot this pass.
  - `[medium]` `[defer]` (Intent Alignment a) The on-device outcomes of AC2, AC4, AC5 (the reboot), AC6 (endurance) and AC7 are never observed.
    - Same root cause as Verification Gap 2: no Pico 2 W.
    - The intent gives the prototype checks to George: AC7 says "Given the first hardware prototype is available", and AD-10 says to re-measure on the first prototype.
  - `[low]` `[patch]` (Intent Alignment b) Checks handed to this story are missing from the evidence record (verified):
    - story 1.6's live capture of Spotify fixtures, "left to the first hardware run (story 1.15)" (`spec-1-6-see-live-playback-and-progress.md:437`);
    - the PRD's first-prototype checks of device restrictions and token persistence.

    Add a row for each. Moot this pass.
  - `[false]` `[reject]` (Intent Alignment c) NFR-3, SM2's "usable with external artwork unavailable" and the counter-metric's false success are absent.
    - Story 1.15's ACs put its requirements line into practice.
    - The artwork fallback is covered by the existing console tests, e.g. "tracks that share a failing cover URL each fall back to their own design". False success is covered by stories 1.7 to 1.12.
  - `[false]` `[reject]` (Intent Alignment d) The 400 KB target becomes a hard FAIL. AD-10 calls it a "Budget gate: peak RAM … ≤ 400 KB".
  - `[low]` `[reject]` (Intent Alignment e) "After initialization" becomes a link-time check, fixed capacity is only inferred, and the caps are never observed on a device.
    - PicoLoco objects that reference no allocator are a stricter guarantee than "after init".
    - The caps part shares the root cause and reason of Blind Hunter 14.
  - `[medium]` `[intent_gap]` (Intent Alignment f) AC4's run conditions are narrowed: the periodic commands become a same-level volume POST, renewals are only watched for, and Sync is ruled out. Its continuity part, for renewals and commands, has the same root cause as Blind Hunter 2.
  - `[medium]` `[defer]` (Intent Alignment g) No test covers `main.cpp`'s arming, feeding and spin, and the route answers `202` before it spins.
    - The untested part has the same root cause as Verification Gap 2.
    - Answering first fits AD-11's "spins forever", since the loop spins right after. It also lets the tool tell a hang from a `404`.
  - `[false]` `[reject]` (Intent Alignment h) AES-128-GCM and the `/me/player` size are inferred from statuses, mDNS from the tool host's lookup, and the power cut is manual.
    - With `MG_ENABLE_CHACHA20 0`, AES-128-GCM is the firmware's only cipher.
    - A `200` means the whole reply fit within `MG_MAX_RECV_SIZE`.
    - A LAN host resolving `picoloco.local` is what "mDNS works" means.
    - A power cut is necessarily manual; Blind Hunter 12 covers the procedure.
  - `[false]` `[reject]` (Intent Alignment i) `sprint-status.yaml` still says `backlog`. Finalization sets it, and this pass halts before finalization.

### 2026-12-07 — Review pass (loopback 1)
- verdicts: 42 findings — high 0, medium 7, low 29, false 6, maybe-false 0
- outcome:
  - **Intent gap resolved.** The `intent_gap` entry (Blind Hunter 3) is resolved under George's standing instruction, "you decide for the best answer". It amends the contract; see Spec Change Log, loopback 2.
  - **The code is saved and reverted.** The tree reviewed here is saved as [spec-1-15-verify-pico-resource-budgets-and-reliability-attempt-2.patch](spec-1-15-verify-pico-resource-budgets-and-reliability-attempt-2.patch), and the code changes were reverted for re-derivation.
  - **Patches become tasks.** The `patch` entries are folded into the amended Tasks rather than patched in place.
  - **Defers are already on record.** The `defer` entries are carried, and are already in frontmatter `deferred`.
  - **Not reviewed.** The review diff left out this spec (the claims file) and the attempt-1 patch, a stale copy of code this tree already holds.
- findings:
  - `[medium]` `[patch]` (Blind Hunter 1) `find_reboots` ignores `reset_reason`, so an early reboot can go unflagged.
    - **Verified.** Suppose the previous sample's uptime was low and the next successful sample came late. Then a reset at uptime ≤ 30 s gives neither a drop nor a 30 s lag. Example: uptime 10 s with `reboot`, then 20 s with `watchdog`, 30 s apart. Yet `reset_reason` is read once per boot, so any change proves a reboot.
    - **Folded in:** a changed `reset_reason` is also a reboot (Reboot row).
  - `[low]` `[patch]` (Blind Hunter 2) "Start right after flashing" is documented as a condition of a valid soak, but never checked.
    - Verified: the first sample's uptime and `reset_reason` are reported but not judged.
    - A soak on a Pico that is already running still measures its own 48 hours, so the README's "valid only when" overstates.
    - **Folded in:** say what starting right after flashing buys, and that the report's first sample shows the starting uptime and reset reason.
  - `[medium]` `[intent_gap]` (Blind Hunter 3) The growth rule can `FAIL` a healthy run.
    - **Verified in Mongoose 7.24.**
      - `mg_iobuf_del` never shrinks a buffer (`mongoose.c:5484`), and its shrink is commented out (`:16240`).
      - A connection's `recv`, `send` and `rtls` buffers are freed only when it closes (`:9500–9502`).
      - The upstream transport reuses its connections.
    - **So one late larger reply is enough.** A new device in the device list, say, lifts the baseline at the same connection shape by more than 4,096 bytes, with no leak. The contract's Growth row fixes that rule.
    - **Resolved under George's standing instruction.** Growth must continue: it rises more than 4,096 bytes from the second quarter to the third, and again from the third to the last.
  - `[low]` `[reject]` (Blind Hunter 4) `window_pace` judges whole windows, so a short burst inside a window that is otherwise slow can pass.
    - The window bound already caps the request rate, which is what the counter-metric is about.
    - The host tests pin the poller's spacing.
    - A pairwise rule is new machinery, against a burst the rate bound already limits.
  - `[low]` `[patch]` (Blind Hunter 5) `ALLOCATORS` misses Mongoose functions that hand heap memory to the caller: `mg_file_read`, `mg_iobuf_init`, `mg_iobuf_add`, `mg_iobuf_resize` and `mg_iobuf_free`, and `mg_rpc_add`.
    - Verified: no PicoLoco object references them today (only `mg_timer_add`, at init, and `mg_fs_packed`).
    - **Folded in:** add them; `mg_iobuf_free` also goes to `FREES`.
  - `[low]` `[defer]` (Blind Hunter 6) carried — the same claim as the first pass's Blind Hunter 1: "nothing else feeds the watchdog" overlooks Mongoose's dormant OTA feeder. It is already in `deferred`.
  - `[low]` `[patch]` (Blind Hunter 7) The evidence record's Watchdog row says `hang` checks "8 s, fed only at the top of the main loop".
    - Verified: `hang` judges only recovery with `reset_reason` `watchdog`.
    - **Folded in:** narrow the row's "Checked by" cell.
  - `[low]` `[reject]` (Blind Hunter 8) The route check searches the ELF for the route's bytes. It can't see `main()`'s Debug `#ifdef`, and a route path built from pieces would evade it.
    - The bytes come only from the route's own literal, and the gate pins that literal in Debug.
    - A Release `main()` without the `#ifdef` would still have no route to set the flag.
    - Checking defines through `compile_commands.json` adds machinery for an unlikely edit.
  - `[low]` `[reject]` (Blind Hunter 9) The soak doesn't surface the log's `refresh token saved`, the devices' `restricted` flags, or the `wifi` and `sntp` statuses.
    - The manual rows say where to look.
    - The `spotify` statuses already tell a network outage (`offline`) from a Spotify one.
    - These are report features, not defects.
  - `[low]` `[reject]` (Blind Hunter 10) carried — the stale UF2 after a failed gate. The same claim as the first pass's Blind Hunter 11 and Edge Case Hunter 17.
  - `[low]` `[patch]` (Blind Hunter 11) Editing the gate doesn't re-run it.
    - Verified: `picoloco` has no `LINK_DEPENDS` on `tools/check_firmware.py` or on the CMake checks, so the existing ELF stays "up to date".
    - **Folded in:** add the three post-build scripts to `LINK_DEPENDS`.
  - `[low]` `[reject]` (Blind Hunter 12) The build measurements aren't tied to a commit.
    - The measured tree is the story's commit, and a file can't record its own commit's hash.
    - Finalization re-measures if a later patch changes firmware sources.
  - `[low]` `[reject]` (Blind Hunter 13) carried — the soak schedules on the wall clock, so a backward step stalls it. The same claim as the first pass's Blind Hunter 9.
  - `[low]` `[reject]` (Edge Case Hunter 1) carried — the stale UF2. The same claim as the first pass's Blind Hunter 11 and Edge Case Hunter 17.
  - `[low]` `[patch]` (Edge Case Hunter 2) Editing the gate doesn't re-run it. The same root cause as Blind Hunter 11; folded in.
  - `[low]` `[reject]` (Edge Case Hunter 3) carried — an SDK under `/src/` would be misclassified. The same claim as the first pass's Blind Hunter 8.
  - `[low]` `[patch]` (Edge Case Hunter 4) A `src/` source compiled into another target would go unchecked. The same root cause as Verification Gap 2: the object set's completeness is never checked. Folded in.
  - `[low]` `[patch]` (Edge Case Hunter 5) `mg_file_read` and the `mg_iobuf_*` functions are missing from `ALLOCATORS`. The same root cause as Blind Hunter 5; folded in.
  - `[false]` `[reject]` (Edge Case Hunter 6) carried — a duplicate symbol named `end` or `__scratch_*`. The same claim as the first pass's Edge Case Hunter 16: the ELF holds exactly one of each.
  - `[low]` `[reject]` (Edge Case Hunter 7) carried — C++ files with other extensions. The same claim as the first pass's Edge Case Hunter 14.
  - `[low]` `[reject]` (Edge Case Hunter 8) carried — steps of the host's wall clock. The same claim as the first pass's Blind Hunter 9 and Edge Case Hunter 2.
  - `[medium]` `[patch]` (Edge Case Hunter 9) A reboot early in a young boot can go uncounted. The same root cause as Blind Hunter 1; folded in.
  - `[low]` `[patch]` (Edge Case Hunter 10) The soak's command uses the last successful read, so it can undo a volume change made since.
    - **Verified.** A failed read keeps the older state. Even without failures, the level is up to `--read-every` old.
    - **Folded in:** a failed read clears the state, and each command first reads the state again, skipping the command when that read fails or the volume can't be set.
  - `[low]` `[reject]` (Edge Case Hunter 11) carried — a run line without numeric settings. The same claim as the first pass's Edge Case Hunter 9.
  - `[low]` `[reject]` (Edge Case Hunter 12) carried — `--diag-every` over 600 s. The same claim as the first pass's Edge Case Hunter 11.
  - `[low]` `[reject]` (Edge Case Hunter 13) carried — an `--out` that is a file. The same claim as the first pass's Edge Case Hunter 8.
  - `[low]` `[reject]` (Edge Case Hunter 14) The fake tools' shebang breaks on an interpreter path with spaces, or over the kernel's limit.
    - It uses the same pattern as the existing `test_check_flash_reserve.py`, and no supported setup trips it.
    - A shell wrapper is more than a direct fix.
  - `[low]` `[defer]` (Edge Case Hunter 15) carried — Mongoose's OTA watchdog feed. The same claim as the first pass's Blind Hunter 1; already in `deferred`.
  - `[low]` `[patch]` (Edge Case Hunter 16) `soak --help` omits the connection-shape shortfall from its `INCOMPLETE` list.
    - Verified: it ends "or too few diagnostics samples".
    - **Folded in:** list every shortfall, including the new three-quarter wording.
  - `[medium]` `[defer]` (Verification Gap 1) carried — the watchdog's arming and feeding and the Debug spin are unverified. The same claim as the first pass's Verification Gap 2; already in `deferred`.
  - `[low]` `[patch]` (Verification Gap 2) Nothing checks that the gate gets every `src/` object.
    - **Pre-verified.** With `picoloco_core`'s objects left out, the gate passed with 18 objects.
    - **Folded in:** each `compile_commands.json` entry whose `output` lies under `.dir/src/` must be among `--objects`.
  - `[medium]` `[patch]` (Verification Gap 3) No test makes a soak's state read fail.
    - **Pre-verified.** Replacing `reads["failed"] += 1` with `pass` passed all 49 tests.
    - **Folded in:** an end-to-end soak against a stand-in that fails every Nth state read.
  - `[medium]` `[defer]` (Intent Alignment a) carried — the on-device ACs aren't observed. The same claim as the first pass's Intent Alignment a; already in `deferred`.
  - `[false]` `[reject]` (Intent Alignment b) carried — SM2's artwork part and NFR-3 are absent. The same claim as the first pass's Intent Alignment c.
  - `[false]` `[reject]` (Intent Alignment c) The budgets are read in binary units and enforced as gates.
    - The architecture's flash map gives 2 MB as `0x000000–0x1FFFFF`, and the RP2350's 520 KB of SRAM is 532,480 bytes, so KB means KiB.
    - AD-10 says "Budget gate".
  - `[low]` `[reject]` (Intent Alignment d) carried — allocation is checked only in PicoLoco's code. The same claim as the first pass's Intent Alignment e; AD-10 limits its rule to the core and adapters.
  - `[false]` `[reject]` (Intent Alignment e) "Normal use" is narrowed: the volume command, no Sync, stalls `INCOMPLETE`. That is the design George delegated and the spec records (Spec Change Log, loopback 1), not a divergence.
  - `[low]` `[defer]` (Intent Alignment f) carried — the watchdog is checked by a grep of `src/`, while Mongoose also references `watchdog_update`. The same claim as the first pass's Blind Hunter 1.
  - `[false]` `[reject]` (Intent Alignment g) carried — the AC7 inferences. The same claim as the first pass's Intent Alignment h.
  - `[low]` `[reject]` (Intent Alignment h) "Compiled out" is checked only by the route's bytes, and `main()`'s check only by its `#ifdef`. The same root cause and reason as Blind Hunter 8.
  - `[medium]` `[defer]` (Intent Alignment i) carried — the hardware checks handed to this story now go to a person. The same claim as the first pass's Intent Alignment a.
  - `[false]` `[reject]` (Intent Alignment j) The diff goes well beyond reading R3. R3 leaves out AC4 and AC6's endurance evidence, which the soak tool exists to produce; the scope follows the ACs.

### 2026-12-07 — Review pass (loopback 2)
- verdicts: 43 findings — high 0, medium 7, low 27, false 9, maybe-false 0
- outcome:
  - **No intent gap or bad spec.** 10 entries are patched (3 medium, 7 low) and 1 is deferred (Blind Hunter 6, low). The carried defers are already in frontmatter `deferred`, and the rest are rejected.
  - **Patched by the orchestrator.** The loopback 2 implementer ran in sync mode and can't take a follow-up message, so the patches were applied directly.
  - **Verified after patching.**
    - 584 of 584 host tests pass, and 86 tool tests.
    - Both firmware builds pass the gate with the same measurements.
    - Both negative gate checks exit 1.
    - Each mutant this pass's Verification Gap layer showed surviving now fails its new test. So does each copied constant or allocator name changed in a scratch copy: 8 of 8. A control copy passes.
  - **Not reviewed.** As before, the review diff left out this spec and both attempt patches.
- findings:
  - `[low]` `[patch]` (Blind Hunter 1) The evidence record cites two transport tests for "a host's second request is refused while its one connection is still open", but neither asserts a refusal.
    - **Verified.**
      - `ARequestWithoutAResponseTimesOutOnceAfterTenSeconds` only polls until a send stops being busy.
      - `OpenConnectionsCountsAConnectionUntilItCloses` never makes a second request.
      - The Code Map's pointer (`upstream_transport_test.cpp:168–183`) led there.
    - **Patched.** The bullet now cites `UpstreamChannelTest.AllowsOneOutstandingRequest` and `SequentialRequestsReuseOneConnection`. That is the rule the transport applies to each host: it maps the channel's `kBusy` to `SendResult::kBusy`. The transport test is kept for what it shows: it counts the open connection until it closes.
  - `[medium]` `[defer]` (Blind Hunter 2) carried — nothing shows that the image arms and feeds the watchdog. The same claim as the first pass's Verification Gap 2; already in `deferred`.
  - `[low]` `[patch]` (Blind Hunter 3) `ALLOCATORS` misses some names: `sbrk`, `reallocf`, their `_r` forms, `mg_fs_open`, `mg_fs_close` and `mg_rpc_del`. And the README says PicoLoco's code "may neither allocate nor own heap memory", while the check sees only the names an object references.
    - **Verified.**
      - `nm -u` on all 34 PicoLoco objects finds none of these names, and no `strtod` or the like either.
      - `mg_fs_open` `mg_calloc`s its `mg_fd` (`mongoose.c:3235`), and `mg_fs_close` and `mg_rpc_del` free memory.
      - Newlib's `strtod` reaches `_calloc_r` through `_Balloc`.
    - **Patched.**
      - The seven names are added to `ALLOCATORS`, and `mg_fs_close` and `mg_rpc_del` to `FREES` too.
      - The heap-helpers test covers them.
      - The README now says the check sees only the names an object references directly, so a library function that allocates inside, such as `strtod`, would pass it.
    - **Not done.** Following the link map into libc is more than a direct correction, for a call that doesn't exist.
  - `[false]` `[reject]` (Blind Hunter 4) The completeness rule would pass vacuously if `compile_commands.json` left out `output`.
    - `cmake_minimum_required(VERSION 4.3)` and the presets' `cmakeMinimumRequired` 4.3.0 rule out a CMake that leaves it out.
    - The negative check names `backoff.cpp.o` from its `output` (verified).
    - A generator that writes no compile commands fails the gate's missing-file check.
  - `[low]` `[reject]` (Blind Hunter 5) carried — a failed incremental build keeps the previous UF2. The same claim as the first pass's Blind Hunter 11.
  - `[low]` `[defer]` (Blind Hunter 6) The lwIP and mbedTLS map check runs after `pico_add_extra_outputs`, so an image that fails it still gets a fresh UF2.
    - **Verified, and pre-existing.** Baseline `CMakeLists.txt:189-192` had it there. The README names this check apart from those that run before the UF2 is made.
    - Deferred to frontmatter (low).
  - `[low]` `[patch]` (Blind Hunter 7) The README gives `reset_reason` `watchdog` as a hung loop, but a crash ends the same way.
    - **Verified in SDK 2.3.1.** `isr_hardfault` is `bkpt #0` (`crt0.S:349`), and `_exit` spins on `__breakpoint()`. So without a debugger, a `panic()` or a fault locks the core up, and the armed watchdog resets it.
    - The Release serial note (the SDK's panic message) still holds.
    - **Patched.** The watchdog paragraph and the `reset_reason` description now say a pass that hung or crashed.
  - `[low]` `[patch]` (Blind Hunter 8) The hang route's docs say the loop stops once the `202` is sent. But `closed()` latches once a whole request's connection closes, even when the client left first (`DebugHangIsRequestedWhenTheClientDropsEarly`).
    - **Patched.** Both README passages and the header comment now say it happens once that connection closes, whether or not the answer reached the client.
  - `[low]` `[reject]` (Blind Hunter 9) Nothing measures how close a main-loop pass comes to the 8 s timeout.
    - A pass over 8 s shows in the soak as a reboot.
    - Measuring the longest pass is a new diagnostics feature, more than a direct correction.
  - `[low]` `[patch]` (Blind Hunter 10) Firmware values the tool copies aren't tied to their source.
    - **Verified.** Only `kMagic`, `kLayoutVersion` and `kSize` were checked. A changed `Poller::kPollDelayMs` would leave the pace rule silently out of step.
    - **Patched.**
      - A `declared()` helper reads a constant from a header.
      - The layout test now also checks `kRefreshTokenCapacity`.
      - `test_the_pace_rule_uses_the_pollers_own_delays` checks both poll delays.
    - **Left as they are.** The renewal cap and the RAM budget are the contract's own numbers. The slot addresses appear only in the docs' `picotool` command.
  - `[low]` `[reject]` (Blind Hunter 11) Failed state reads are kept only as totals.
    - The verdict doesn't change: the 1% rule needs only the totals, and a killed run is `INCOMPLETE` anyway, for stopping early.
    - The timestamped `diag_error` lines place an outage of the Pico or the LAN.
    - A line per failed read changes the samples' format, more than a direct correction.
  - `[low]` `[reject]` (Blind Hunter 12) `TEST_FILTER "*DebugHang*"` also matches `DebugHangIsNotInThisBuild`.
    - So without `PICOLOCO_DEBUG_BUILD`, `console_debug_http_test` would still show a passing `debug.` test.
    - Dropping that define is an unlikely edit.
    - A rename alone would only make the filter find nothing, just as silently, and a build-time guard is more than a direct correction.
  - `[low]` `[reject]` (Blind Hunter 13) The soak's conditions are written out in the README, the evidence record, the module docstring and `--help`.
    - The copies agree on every rule, and differ only in how much they explain.
    - The evidence record has to stand alone for whoever runs the checks.
    - Merging the copies is a restructure, not a direct correction.
  - `[low]` `[reject]` (Edge Case Hunter 1) carried — an SDK under `/src/`. The same claim as the first pass's Blind Hunter 8.
  - `[low]` `[reject]` (Edge Case Hunter 2) A `src/` source built by a target declared in a subdirectory's `CMakeLists.txt` would escape both the scan and the completeness rule.
    - There is no `CMakeLists.txt` under `src/`, and every firmware target is declared at the top level (`CMakeLists.txt:54`, `:125`).
    - Classifying by source file needs a new `--source-dir` argument, more than a direct correction.
  - `[low]` `[reject]` (Edge Case Hunter 3) carried — C++ files with other suffixes. The same claim as the first pass's Edge Case Hunter 14.
  - `[low]` `[reject]` (Edge Case Hunter 4) carried — a forward step of the host's wall clock fakes a reboot. The same claim as the first pass's Blind Hunter 9.
  - `[low]` `[reject]` (Edge Case Hunter 5) carried — a backward step of the wall clock stalls the soak. The same claim as the loopback 1 pass's Blind Hunter 13.
  - `[low]` `[reject]` (Edge Case Hunter 6) carried — `--diag-every` over 600 s. The same claim as the first pass's Edge Case Hunter 11.
  - `[false]` `[reject]` (Edge Case Hunter 7) A run shorter than `--command-every` sends no command and ends `INCOMPLETE`.
    - That is the contract's Shortfalls row: a run without a successful command hasn't verified commands.
    - The first command is due at `--command-every` (`verify_pico.py:1066`), which `--help` and the README document.
  - `[low]` `[reject]` (Edge Case Hunter 8) A `--host` with an empty or over-long label, such as `pico..local`, raises `UnicodeEncodeError` (verified) and ends in a traceback.
    - It fails loudly at the first request, before any data is lost.
    - Catching the error would turn a typo into 48 hours of failed reads, and validating `--host` is a guard for a rare typo.
  - `[low]` `[reject]` (Edge Case Hunter 9) carried — an unanswered lookup of `picoloco.local` stretches a request past its timeout. The same claim as the first pass's Edge Case Hunter 6.
  - `[low]` `[reject]` (Edge Case Hunter 10) carried — a run line without numeric settings crashes `report`. The same claim as the first pass's Edge Case Hunter 9.
  - `[low]` `[reject]` (Edge Case Hunter 11) carried — an `--out` that is a file. The same claim as the first pass's Edge Case Hunter 8.
  - `[low]` `[reject]` (Edge Case Hunter 12) carried — the fake tools' shebang. The same claim as the loopback 1 pass's Edge Case Hunter 14.
  - `[low]` `[reject]` (Edge Case Hunter 13) With SIGINT ignored, as for a background job of a non-interactive shell, `_thread.interrupt_main()` does nothing, so the Ctrl-C test fails.
    - ctest and CI run the suite with SIGINT handled; it passed in every run here.
    - Installing a handler in `setUp` is a guard for an unusual way of launching it.
  - `[low]` `[patch]` (Edge Case Hunter 14) The README says each request times out after 5 s (2 s in `hang`), but that timeout doesn't cover the name lookup.
    - **Verified.** `http_request` relies on the socket timeout, which `getaddrinfo` ignores. The layer measured 5.0 s for an unanswered `.local` lookup against a 2 s timeout.
    - Edge Case Hunter 9 asks to change the tool; this finding is about the README's claim.
    - **Patched.** Both passages now say the limit doesn't cover looking up the host's name.
  - `[medium]` `[patch]` (Verification Gap 1) The lag reboot rule had no test of its own. The test named for it also changed `reset_reason`, so deleting the rule passed every test.
    - **Patched.** `test_a_reboot_that_comes_back_with_a_higher_uptime_still_counts` keeps the reset reason, and asserts `it rebooted before t=3600.0 s: uptime 200000 ms, reset_reason power_on`.
    - The mutant now fails it.
  - `[medium]` `[patch]` (Verification Gap 2) No test sent a command as `POST`.
    - Reducing `outcome_kind` to `PUT` passed every test. It would make a Next pressed in a console during a soak a false `FAIL`.
    - **Patched.** `test_commands_and_unsuccessful_outcomes_each_allow_one_earlier_poll` now has a successful `POST /v1/me/player/next`. It asserts that the POST counts as a command and leaves no pace violation.
    - The mutant now fails it.
  - `[medium]` `[patch]` (Verification Gap 3) No test had a tool that starts but fails. Without `run_tool`'s exit-status check, a failing `nm -u` let the allocation check pass.
    - **Patched.** The fake tool now fails with the text of a `.fail` file stored beside its input, and `test_a_failing_tool_fails` expects exit 1, naming the failed `nm -u`.
    - The mutant now fails it.
  - `[low]` `[patch]` (Verification Gap 4) No soak test had a command refused or unanswered. Swapping the two counters, or dropping the refusal's error code, passed every test.
    - **Patched.**
      - `FakePico.volume_answers` refuses the next volume POST with `429` `RATE_LIMITED`, or drops it.
      - `test_refused_and_unanswered_commands_are_recorded_and_counted_apart` asserts the command records, and one refused against two unanswered, so a swap shows.
    - Both mutants now fail it.
  - `[medium]` `[defer]` (Verification Gap 5) carried — the watchdog's arming, feeding and Debug spin never run in a test. The same claim as the first pass's Verification Gap 2; already in `deferred`.
  - `[medium]` `[defer]` (Intent Alignment a) carried — the on-device outcomes of AC2, AC4, AC5's reboot, AC6's results and AC7 aren't observed. The same claim as the first pass's Intent Alignment a; already in `deferred`.
  - `[low]` `[reject]` (Intent Alignment b) carried — "after initialization" is checked as link-time allocator references, and the caps rest on host tests. The same claim as the first pass's Intent Alignment e.
  - `[medium]` `[defer]` (Intent Alignment c) carried — no test covers `main.cpp`'s watchdog code; the evidence cites a source search. The same claim as the first pass's Intent Alignment g; already in `deferred`.
  - `[false]` `[reject]` (Intent Alignment d) The diff adds things the ACs don't ask for. Each serves an AC or a handoff:
    - the stricter allocation ban makes AC3's rule checkable (first pass, Intent Alignment e);
    - the completeness rule and the relink close gaps in that check (loopback 1, Verification Gap 2 and Blind Hunter 11);
    - `slots` serves AC7's interrupted A/B write (first pass, Blind Hunter 12);
    - the inherited rows were handed to this story (first pass, Intent Alignment b).
  - `[false]` `[reject]` (Intent Alignment e) carried — 2 MB and 400 KB are read as MiB and KiB. The same claim as the loopback 1 pass's Intent Alignment c.
  - `[false]` `[reject]` (Intent Alignment f) The growth threshold is the diff's own: two rises over 4,096 bytes, so a leak under about 340 bytes an hour passes.
    - AC4 asks for no continuing growth, which is what two rises in a row measure.
    - The threshold is the design George delegated (Spec Change Log, loopback 2), and the README states the floor.
  - `[false]` `[reject]` (Intent Alignment g) carried — "normal connected use" is narrowed, and outages end `INCOMPLETE`. The same claim as the loopback 1 pass's Intent Alignment e.
  - `[false]` `[reject]` (Intent Alignment h) carried — AC7's checks are inferred from statuses, and the TLS result comes from a Mac. The same claim as the first pass's Intent Alignment h.
  - `[false]` `[reject]` (Intent Alignment i) The hang spins in `main()` after the `202`, where AD-11 says the endpoint spins forever.
    - The firmware spins as soon as that connection closes.
    - Answering first lets `hang` tell a hang from a `404`, which the first pass's Intent Alignment g found fits AD-11.
  - `[low]` `[reject]` (Intent Alignment j) The CMake wiring has no automated test, only notes of manual runs. That wiring is the gate running before the UF2 is made, and the relink when a check changes.
    - Verified, and re-checked here: after `tools/check_firmware.py` was touched the firmware relinked, and a build with nothing changed did not.
    - An automated test of the wiring is new machinery, against an unlikely edit to these lines.
  - `[false]` `[reject]` (Intent Alignment k) `sprint-status.yaml` says `in-progress`, not `done`. Finalization sets it, after this pass.

## Design Notes

**Arming and feeding.** Everything that blocks happens at boot: the config write, `cyw43_arch_init()` inside `wifi.start()` (it loads the Wi-Fi chip's firmware), and `stdio_init_all()`. The loop only polls: rejoins are `cyw43_arch_wifi_connect_async`, and a flash write takes tens of milliseconds. So arming just before the loop keeps a slow boot from tripping the watchdog, and an 8 s hang anywhere in the loop still resets the Pico. The reset reason is read before arming, as it is today.

**Hanging only after the answer is sent.** A hang straight from the handler would leave the client with no answer, so it couldn't tell a hang from a Release build's `404` or a network fault. Latching on `MG_EV_CLOSE` is enough: the server closes only after draining the reply (`is_draining`), and a client that drops early still gets its hang.

```cpp
// main(), Debug only, after dispatcher.poll(...):
if (console.hang_requested()) {
  for (;;) { __asm volatile(""); }  // nothing feeds the watchdog any more
}
```

**Why objects and not a grep for allocation.** C++ text has `= delete`, comments and `new` in prose. An undefined reference to `operator new` or `malloc` in a PicoLoco object is exactly a call that can allocate. It catches `std::string`, `std::vector` and `std::function` too, wherever they could allocate. The list also names the functions that hand heap memory to their caller, and `free`: a reference to any of them means PicoLoco code owns heap memory. Mongoose's connections, timers, I/O buffers and TLS remain the heap's users, and the soak watches them. `compile_commands.json` lists every PicoLoco source with its object, so the gate can also check that `--objects` holds them all: a dropped `$<TARGET_OBJECTS:…>`, or a new library target, can't silently shrink what it checks. `LINK_DEPENDS` relinks the firmware when a check changes, so a tighter budget is never skipped by an up-to-date ELF.

**Soak rules.** One request is in flight at a time (`UpstreamScheduler`), and `at_ms − duration_ms` is when it was sent. So, within one `/api/diag` sample:
- **Overlap.** An outcome that starts before the previous one ended breaks AD-4.
- **Pace.**
  - Playback polls go ≥ 2500 ms after the last one settles, and device polls ≥ 10000 ms apart. So *k* polls need a span of at least (*k*−1) × the delay.
  - Each command, and each unsuccessful outcome (a failure, or a status ≥ 400: retries and 401 replays come sooner), may bring one poll forward. Those are E.
  - Comparing each 20-outcome window on its own needs no deduplication. Windows sampled every 15 s overlap, since at ≤ 30 polls a minute 20 outcomes cover ≥ 40 s.
  - A ↻ Sync is invisible in the outcomes, so the README says not to press it.
- **Totals** for the report deduplicate outcomes on (boot, every field).
- **Coverage gaps.** A coverage gap is a window that shares none of the outcomes of the previous non-empty window in the same boot. Within a boot, that happens only when twenty or more requests came between the two samples, so some may have gone unseen. Whether the earlier window was full doesn't matter.
- **Reboot.**
  - Within a boot, uptime never drops, so any drop is a reboot, however short the boot loop.
  - `reset_reason` is read once per boot, so a sample whose reason differs from the previous sample's has rebooted. This catches a reset early in a young boot, when the next successful sample shows neither a drop nor a 30 s lag.
  - `t` uses the wall clock, so a sleeping laptop still shows the gap. Uptime advancing less than the elapsed time, by more than 30 s, also means a reboot, including one that came back with a higher uptime.
  - Samples keep their file order, so a host clock that steps back can't fake a drop.
- **Growth.**
  - **The baseline.** The lowest heap in use at a fixed connection shape is the leak baseline. Different connection counts hold different Mongoose buffers.
  - **Why one rise isn't growth.** Mongoose never shrinks a connection's buffers while it stays open, and the transport reuses its connections. So the first larger reply on a connection, such as a new device in the device list, steps the baseline up once, by up to a few `MG_IO_SIZE` steps for `recv` and `rtls` each, and it stays up.
  - **What growth is.** It keeps rising: by more than 4,096 bytes (two `MG_IO_SIZE` steps) from the second quarter to the third, and again from the third to the last. A single step passes, wherever it falls. A leak of more than about 340 bytes an hour over a 48-hour run fails.
  - The report also gives the heap high-water mark at mid-run and at the end.
- **Prototype observations** are reported, not judged:
  - each host answering with an HTTP status: `POST /api/token` for accounts, `/v1/…` for api. AES-128-GCM is the only cipher the firmware offers;
  - the `GET /v1/me/player` 200s and its failures;
  - the mDNS lookup.

- **Continuity.** AC4 asks for polling, periodic commands and renewals that "run for 48 hours", so presence alone isn't enough. Each cap sits above the firmware's own cadence plus its retry backoff (at most 60 s):
  - **Renewals.** A renewal comes about every 3,300 s; the cap of 3,900 s leaves 10 minutes.
  - **Playback and device polls.** They come every 2.5 s and 10 s while a reader reads; the cap of 600 s also absorbs short Wi-Fi or Spotify outages. A longer outage, a rate-limit wait over 10 minutes, or `auth_expired` stops them, and the run becomes `INCOMPLETE`.
  - **Commands.** The tool sends one every `--command-every`. Three periods tolerate two failed or skipped commands in a row. An output that goes inactive skips every command after it, so a valid soak keeps music playing on one output whose volume Spotify can set.
  - Start and end count as stretch ends: a run shorter than a cap needs nothing of that kind beyond the presence rule. An outcome from before the run counts at its start.
  - The soak judges these stretches as `INCOMPLETE`, never `FAIL`: it can't tell a Pico fault from a network or Spotify one. The `spotify` statuses in the report show which it was.
- **Failed reads.** More than 1 % failed state reads, about 29 minutes of a 48-hour run, means the console wasn't reliably reachable. That is not normal connected operation, so the run is `INCOMPLETE`.

- **Commands.**
  - A command must set the level the output has now, or a "harmless" command undoes a change.
  - So each command reads the state once more, and a failed read clears the last state.
  - What's left is the Pico's own staleness: Spotify's level as of its last playback poll, a few seconds old. The README says so.

**Hang check.** Before a reboot, uptime always exceeds the time since the `202`. After the watchdog reset, it is below it.

**The power-cut procedure.** The A/B property is that a torn write leaves the previous valid record intact and in use. On a Pico, the only write a person can trigger on demand is the boot-time write after a change of generation. A torn write of that kind heals at the next boot, so "it still renews" proves nothing. Only a dump of both slots, taken right after the cut, shows which record survived. The evidence record's A/B row says:
1. **Two configs.** Make a second config with a new refresh token: `python3 tools/auth_helper.py --output build/config-b.local`. Build a Release UF2 from each config, swapping each in as `config.local`, and keep both, e.g. `build/picoloco-a.uf2` and `build/picoloco-b.uf2`. Their generations differ, so each one's first boot writes a record.
2. **Before.** Flash A and let it come online. Then hold BOOTSEL while plugging in, and run `picotool save -r 0x103FD000 0x103FF000 build/slots-before.bin` and `python3 tools/verify_pico.py slots build/slots-before.bin`. Note the newest valid record.
3. **Load B.** In BOOTSEL, run `picotool load build/picoloco-b.uf2` without `-x`, then unplug.
4. **Cut.** Plug in, and cut the power within about the first 0.3 s, while B's first boot rewrites the other slot. By hand it can take many tries. A hub whose port power `uhubctl` switches makes the delay repeatable.
5. **After.** Hold BOOTSEL, plug in, save `build/slots-after.bin` and decode it:
   - the other slot is `erased` or `invalid`, and the newest valid record is unchanged: the cut tore the write and the last valid record survived; go to 6;
   - nothing changed: the cut came before the write; repeat 4;
   - a valid record has the next sequence: the write finished; flash A again (step 2) and retry.
6. **Recovery.** Plug in normally. The Pico must come online, and its boot writes B's record again: a new dump shows it valid, with the next sequence. With B's token it renews: `GET /api/diag` lists `POST /api/token` with `200`.
7. **Clean up.** Delete the dumps and `build/config-b.local`: they hold refresh tokens.

**The three new on-device rows of the evidence record:**
- **Live fixture capture (story 1.6).**
  - Use a token from a separate authorization: `python3 tools/auth_helper.py --output build/capture.local`. Refreshing the Pico's own token elsewhere can rotate it away from the Pico.
  - Exchange it for an access token at `https://accounts.spotify.com/api/token` (`grant_type=refresh_token`, with the client ID).
  - While a track plays, fetch `GET /v1/me/player?market=from_token&additional_types=track` and `GET /v1/me/player/devices`. Record each body's size against `MG_MAX_RECV_SIZE` (20480 bytes).
  - Redact names and IDs, and compare the fields with `tests/fixtures/spotify/`.
  - Never commit an unredacted capture, and delete `build/capture.local` afterwards.
- **Device restrictions.**
  - If Spotify lists an output as restricted (`restricted: true` among `GET /api/state`'s `devices`), check three things: its card shows the lock; `POST /api/device?id=<its id>` is refused with `RESTRICTED_DEVICE`; and `GET /api/diag` shows no Spotify request for it.
  - If no output is restricted, record that.
- **Token persistence.**
  - After a renewal that saved a rotated refresh token (`GET /api/diag`'s log shows `refresh token saved`), power-cycle the Pico. Without a reflash, it must renew again: `POST /api/token` with `200`.
  - If no `refresh token saved` line appears during a soak, Spotify isn't rotating the token: record that.

## Verification

**Commands:**
- `C=~/.pico-sdk/cmake/v4.3.4/bin; $C/cmake --preset host && $C/cmake --build --preset host && $C/ctest --preset host` -- expected: every test passes, including `check_firmware`, `verify_pico` and `debug.*DebugHang*`.
- `cd tests/tools && python3 -B -m unittest -v test_check_firmware test_verify_pico` -- expected: OK.
- `C=~/.pico-sdk/cmake/v4.3.4/bin; rm -f build/pico2_w/picoloco.elf build/pico2_w/picoloco.uf2; $C/cmake --preset pico2_w && $C/cmake --build --preset pico2_w` -- expected: it links; four `check_firmware:` lines, including `compiled out (Release)`; the reserve and lwIP checks pass; the UF2 exists.
- The same for `pico2_w_debug` -- expected: `present (Debug)`, and the UF2 exists.
- `python3 tools/check_firmware.py --elf build/pico2_w_debug/picoloco.elf --build-type Release …` (the other arguments as CMake passes them) -- expected: exit 1, naming `/api/debug/hang`.
- `grep -rn "watchdog_update\|watchdog_enable(" src; grep -n "debug/hang" src -r` -- expected: one of each, in `main.cpp`; the route only under the Debug `#ifdef`.
- `python3 tools/verify_pico.py soak --help; python3 tools/verify_pico.py hang --help; python3 tools/verify_pico.py report --help; python3 tools/verify_pico.py slots --help` -- expected: usage with the defaults.
- `git apply --check docs/implementation-artifacts/spec-1-15-verify-pico-resource-budgets-and-reliability-attempt-2.patch` before the first task -- expected: it applies cleanly to the baseline.
- `C=~/.pico-sdk/cmake/v4.3.4/bin; $C/ctest --preset host-network` (optional, needs internet) -- expected: the live AES-128-GCM TLS tests pass. Record the outcome as host evidence, or record that it was not run.

**Manual checks (if no CLI):**
- On a Pico 2 W (none is attached to this run, so record these as not performed):
  1. Flash the Release UF2, then run `python3 tools/verify_pico.py soak` for 48 h.
  2. Flash `pico2_w_debug`, then run `python3 tools/verify_pico.py hang`.
  3. Run the power-cut procedure in the Design Notes, using `verify_pico.py slots`.
  4. Run the A2 UF2 check in `deferred-work.md`.

## Auto Run Result

### Summary

Story 1.15 makes the Pico 2 W's resource budgets and reliability checkable, and records what could be checked without hardware.

- **Firmware.** An 8-second watchdog is armed just before the main loop and fed at the top of each pass. A Debug-only `POST /api/debug/hang` answers `202`; once that request's connection closes, the loop stops, so the watchdog resets the Pico. Mongoose's 2048 / 20480 I/O limits are pinned by `static_assert`s.
- **Build gate.** `tools/check_firmware.py` runs after every firmware link, before the UF2 is made. It fails the build on any of these:
  - a flash image over 2 MiB, or static RAM over 400 KiB;
  - a C++ file built with exceptions or RTTI;
  - an object from `src/` that references an allocator, or that is missing from the objects checked;
  - the hang route in the wrong build type.

  Editing any check relinks the firmware.
- **Device tool.** `tools/verify_pico.py` has four commands:
  - `soak`: the 48-hour run, judged `PASS`, `FAIL` or `INCOMPLETE` on reboots, peak RAM, continuing heap growth, polling overlap and pace, and each request kind's continuity cap;
  - `report`: rebuilds a soak's reports from its samples;
  - `hang`: watchdog recovery;
  - `slots`: decodes the A/B config sectors for the power-cut check.
- **Evidence.** [pico-resource-budgets.md](../verification/pico-resource-budgets.md) records the budgets, the build measurements and the host evidence:
  - Release: 527,600 B of flash, 47,092 B of static RAM;
  - Debug: 547,412 B and 50,800 B.

  Every check on a Pico is "Not performed": no Pico 2 W was attached (owner: George).
- **Decided on George's behalf** ("you decide for the best answer"): the continuity caps per request kind (loopback 1) and growth as two rises in a row (loopback 2). See the Spec Change Log.

### Files changed

- `CMakeLists.txt`: runs `check_firmware.py` after linking and before the UF2, and relinks when any of the three check scripts changes.
- `src/app/main.cpp`: arms and feeds the watchdog, spins in a Debug build once a hang is requested, and pins Mongoose's I/O limits.
- `src/adapters/http/console_server.{hpp,cpp}`: the Debug-only hang route, its latch on close and `hang_requested()`.
- `src/adapters/platform/chip_diagnostics.hpp`: the reset-reason comment names the watchdog that `main()` arms.
- `tools/check_firmware.py`: the post-build gate.
- `tools/verify_pico.py`: `soak`, `report`, `hang` and `slots`.
- `tests/CMakeLists.txt`: registers `console_debug_http_test` and the two Python suites.
- `tests/adapters/console_server_test.cpp`: the hang route's tests, Debug and not.
- `tests/tools/test_check_firmware.py`, `tests/tools/test_verify_pico.py`: the gate's and the tool's tests (86).
- `README.md`: the firmware gate, the watchdog, Verifying on a Pico, and the hang route.
- `docs/verification/pico-resource-budgets.md`: the evidence record.
- `docs/implementation-artifacts/sprint-status.yaml`: story 1-15 `done`.
- This spec, and the trees reviewed at the first two passes: `…-attempt-1.patch` and `…-attempt-2.patch`.

### Review findings

There were three review passes:

- the first (50 findings) halted on an intent gap;
- loopback 1 (42) resolved a second intent gap;
- this pass (43) found no intent gap or bad spec.

The earlier passes' patch rows were folded into the re-derived code: 11, and Blind Hunter 12's power-cut redesign, at loopback 1; then 13 at loopback 2.

**Patched this pass:** 10 entries, 3 medium and 7 low.

- Medium: tests for the lag reboot rule, a `POST` command and a gate tool that fails (Verification Gap 1–3).
- Low:
  - a soak test for refused and unanswered commands;
  - the poll delays and token capacity checked against the firmware's headers;
  - seven allocator names, and the README's account of what the allocation check sees;
  - the evidence record's one-connection citations;
  - `watchdog` documented as a hang or a crash;
  - the hang documented as starting when the connection closes;
  - the request timeouts documented as not covering the name lookup.

**Deferred**, in frontmatter:

- no run on a Pico 2 W (medium);
- Mongoose's dormant OTA watchdog feeder (low);
- the lwIP map check after the UF2 step (low, pre-existing, added this pass).

**Rejected**, with their reasons. Each finding is listed once, with the passes that raised it; the triage log has every row.

- **The gate and the build.**
  - An SDK installed under `/src/` would be misclassified (first pass, carried in both later passes). No such layout is in use, and it would fail loudly.
  - C++ files with other suffixes would go unchecked (first pass, carried). The repository and the SDK use `.cpp`.
  - Exception machinery linked in through `std::__throw_*` (first pass). AC3 asks for the flags, and the image holds none of it.
  - Unbalanced quoting in `compile_commands.json` (first pass). CMake writes valid quoting, and bad quoting fails loudly.
  - Duplicate `end` or `__scratch_*` symbols (first pass, loopback 1; false). The ELF has one of each.
  - The route's name in the class comment (first pass; false). The spec requires it there, and the gate proves the Release ELF lacks the route.
  - The gate run by hand without `--objects` (first pass; false). Run with the arguments CMake passes, it names the route.
  - The route check sees bytes, not `main()`'s `#ifdef` (loopback 1). The bytes come only from the route's literal.
  - A stale UF2 after a failed gate (first pass, carried). This is the existing pattern, and the failure is loud.
  - Measurements not tied to a commit (loopback 1). A file can't record its own commit.
  - A vacuous completeness rule without `output` (false). CMake 4.3 is required, and it writes `output`.
  - A `src/` target in a subdirectory (this pass). None exists, and handling it needs a new argument.
  - The Debug test filter also matches a non-Debug test (this pass). Only an unlikely edit triggers it, and the guard needed is more than a direct correction.
  - The CMake wiring isn't tested automatically (this pass). It was checked by hand, and a test would be new machinery for an unlikely edit.
- **The soak and the device tool.**
  - `hang` doesn't check that the reset comes about 8 s after the `202` (first pass). AC5 asks for the reboot and its reason, and `hang.json` keeps both times.
  - Coverage gaps don't affect the verdict (first pass). At the defaults, the windows overlap.
  - Connection maxima aren't reported (first pass). The fixed arrays enforce the caps, and host tests cover them.
  - The mDNS observation is weak (first pass). With the default host, every request resolves the name.
  - The firmware revision isn't recorded (first pass). The Results template asks for it.
  - Steps of the host's wall clock fake a reboot or stall the soak (first pass, carried, and again this pass). macOS slews small offsets, and a clock that runs through sleep is platform-specific.
  - A stalled name lookup stretches a request (first pass, carried). The verdicts rest on uptimes, and the README now says the timeout doesn't cover the lookup.
  - `204`s from `/me/player` aren't in the observation (first pass). They have no body.
  - Operator mistakes that fail loudly, where a guard is code for a rare mistake (the first three from the first pass and carried, the last this pass):
    - an `--out` that names a file;
    - a hand-edited run line;
    - non-default `--read-every` or `--diag-every` settings that defeat the run;
    - a malformed `--host`.
  - A disk error mid-soak (first pass). Each line is flushed, and `report` rebuilds the reports.
  - Runs that end `INCOMPLETE` for want of a command (first pass and this pass; false). That covers `--command-every 0`, a volume that can't be set, and a run shorter than `--command-every`; it is the contract's shortfall.
  - Pace is judged per window (loopback 1). The window bound already caps the rate.
  - Token saves, `restricted` flags, and the `wifi` and `sntp` statuses aren't surfaced (loopback 1). The manual rows say where to look.
  - The fake tools' shebang (loopback 1, carried). It is the existing tests' pattern.
  - The Ctrl-C test fails with SIGINT ignored (this pass). That needs an unusual way of launching the tests.
  - Failed state reads are kept only as totals (this pass). The verdict doesn't change.
  - The soak's conditions are written out four times (this pass). The copies agree.
  - The watchdog's margin isn't measured (this pass), and nothing survives a reset to show where the loop hung (first pass). Both are new diagnostics features, and a pass over 8 s already shows as a reboot.
- **The firmware.**
  - A client that drops before the `202` still hangs the Pico (first pass; false). That is intended, and a test pins it.
- **The intent.**
  - NFR-3, SM2's artwork part and the counter-metric are absent (first pass, carried; false). They fall outside 1.15's ACs and are covered by other stories.
  - The 400 KB target is a hard `FAIL` (first pass; false). AD-10 calls it a budget gate.
  - KB and MB are read as KiB and MiB (loopback 1, this pass; false). That follows the architecture's flash map and the 520 KB SRAM.
  - "After initialization" is checked at link time (first pass, carried). That is a stricter guarantee.
  - AC7's results are inferred (first pass, carried; false). AES-128-GCM is the only cipher, and a `200` means the reply fit.
  - "Normal use" is narrowed, and growth needs two rises in a row (loopback 1, this pass; false). Both are designs George delegated.
  - The scope goes beyond an audit, with extras the ACs don't name (loopback 1, this pass; false). Each extra serves an AC or a handoff.
  - The hang spins in `main()` after the `202` (this pass; false). That fits AD-11.
  - `sprint-status.yaml` isn't yet `done` (first pass, this pass; false). Finalization sets it.

### Follow-up review recommendation

`followup_review_recommended: false`.

- This is a first pass: `followup_pass` is empty. This pass patched 10 entries: high 0, medium 3, low 7.
- Three patched mediums give `true` by count. But each was a missing test (Verification Gap 1–3), and each new test fails the mutant that layer showed surviving. With the five other changes made in a scratch copy, 8 of 8 mutants fail their tests, and an unmutated copy passes.
- The low patches are wording, list additions and tests. Both suites (on Python 3.9.6 too) and both firmware builds check them.
- No specific unverified risk can be named for the patched entries, so the recommendation is `false`.

### Verification

- `ctest --preset host`: 584 of 584 passed, including `check_firmware`, `verify_pico`, the hang route's test in the default build and the six `debug.ConsoleServerTest.DebugHang*` tests.
- `python3 -B -m unittest test_check_firmware test_verify_pico`: 86 tests OK, on Python 3.15.2 and 3.9.6.
- Both firmware builds, from a deleted ELF and UF2, pass every check, the reserve and lwIP/mbedTLS checks included, and make their UF2:
  - `pico2_w`: 527,600 B of flash, 47,092 B of static RAM, the route `compiled out (Release)`;
  - `pico2_w_debug`: 547,412 B and 50,800 B, the route `present (Debug)`.
- The gate by hand:
  - on the Debug ELF with `--build-type=Release`, it exits 1, naming `/api/debug/hang`;
  - without `picoloco_core`'s objects, it exits 1, naming `backoff.cpp.o`.
- Touching `tools/check_firmware.py` relinked the firmware and ran the gate again; a build with nothing changed did not relink.
- The searches find `watchdog_enable` and `watchdog_update` once each, at `main.cpp:169` and `:172`, and the route only at `console_server.cpp:163`, under the Debug `#ifdef`. All four `--help` outputs print.
- **Matrix audit.** Each of the 23 rows is covered by a test that ran and passed.
- **Mutation checks.** Each of the 8 scratch-copy changes fails its test.
- `ctest --preset host-network`: 4 of 4 passed (2026-12-07, before the loopbacks; no TLS code changed since).

### Residual risks

- **Nothing has run on a Pico 2 W** (deferred, medium; George). That covers peak RAM at runtime, the 48-hour soak, watchdog recovery, the A/B power-cut check, the A2 UF2 check and the prototype checks.
- **The soak's thresholds are tested only on synthetic samples and a stand-in Pico.** These are the pace allowance, the continuity caps, the two-rises growth rule and the 30 s lag slack, and real traffic could still find a false `FAIL` or `INCOMPLETE`. A Sync pressed during a soak is a documented one.
- **The watchdog's 8 s margin is unmeasured.** A slow TLS handshake or flash erase near it would show only as a reboot.
- **The allocation check sees direct references only.** A libc function that allocates inside, such as `strtod`, would pass it, as the README says.
- **Two low items are deferred:** Mongoose's dormant OTA watchdog feeder, and the lwIP map check after the UF2 step.
