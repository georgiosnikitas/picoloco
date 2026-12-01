---
title: 'Story 1.4: Preserve provisioned credentials safely across restarts'
type: 'feature'
created: '2026-12-01'
status: 'done'
baseline_revision: '514c8ef921c386357752f550905c10b55af371ca'
review_loop_iteration: 0
followup_review_recommended: true
context:
  - '{project-root}/docs/implementation-artifacts/epic-1-context.md'
  - '{project-root}/docs/planning-artifacts/epics.md'
warnings: [oversized]
deferred:
  - summary: >-
      Slot B (0x3FF000) is the sector that the Pico SDK's RP2350-E10 UF2 workaround block can erase on A2-stepping chips, so copying a UF2 can drop the newest record.
    evidence: |-
      build/pico2_w/picoloco.uf2 starts with an absolute-family (0xe48bff57) block at 0x10FFFF00, added by `picotool uf2 convert --abs-block` because PICO_RP2350_A2_SUPPORTED is set (Pico SDK 2.3.1 tools/CMakeLists.txt:615-619). On a 4 MB part it lands in the last sector, and the SDK moves its own BTstack storage off that sector for this erratum (pico_btstack/include/pico/btstack_flash_bank.h:36-38). The store then falls back to slot A, whose refresh token may be older. The ELF-based reserve check cannot see the block.
      The slot offsets are fixed by the intent contract, epic story 1.4 and AD-8, so this needs a planning decision. One option is to move the slots one sector down (0x3FD000/0x3FE000), updating together AD-8, the epic AC, kSlotAOffset/kSlotBOffset, tools/check_flash_reserve.cmake, tests/tools/test_check_flash_reserve.py, tests/adapters/flash_config_store_test.cpp and README. The other is to drop the A2 workaround block.
      The README now documents the caveat and `picotool load` of the ELF as a reflash that writes no such block.
    location: >-
      src/adapters/store/flash_config_store.cpp:22
    severity: medium
  - summary: >-
      The planning docs describe a different store from the one built: AD-8's record also lists wifi_ssid, wifi_password and client_id, and AD-6 persists the refresh token through ports::ConfigStore.
    evidence: |-
      ARCHITECTURE-SPINE.md:98 (AD-6) and :110 (AD-8), plus the AD-8 summary at docs/planning-artifacts/epics.md:70, differ from what this story built: the token-only record that the intent contract defines (src/core/config_record.hpp) and the separate ports::ConfigWriter (src/ports/config_writer.hpp).
      Behavior is the same, because a matching generation implies identical compiled values. Even so, story 1.5 planning that follows AD-6 would look for persistence on ConfigStore. Update AD-6, AD-8, the epics.md summary and epic-1-context.md, or run correct-course.
    location: >-
      docs/planning-artifacts/architecture/architecture-picoloco-2026-11-29/ARCHITECTURE-SPINE.md:110
    severity: medium
---

<intent-contract>

## Intent

**Problem:** The firmware reads provisioning only from the compiled `picoloco_config.h`. A rotated refresh token has nowhere to persist, and a power cut during a future write could corrupt the only copy. Redeployments also have no defined rule for when compiled values should override stored ones.

**Approach:** Keep two reserved 4 KB flash sectors as an A/B record store. Each record carries magic, layout version, sequence, the config generation, the refresh token and a CRC32. Boot selects the highest-sequence valid record. A changed compiled generation supersedes storage. A matching generation keeps the stored refresh token. Record encoding, CRC and boot resolution live in host-tested `core`. Only the flash adapter touches flash, and only inside `flash_safe_execute` with RAM-resident code.

## Boundaries & Constraints

**Always:**
- Existing conventions still apply:
  - C++20 with `-fno-exceptions -fno-rtti` and fixed-capacity types.
  - No `new`, `malloc`, `std::string`, `std::vector` or `std::function` in firmware code.
  - One primary type per file.
  - `src/core` uses only the standard library and stays host-testable.
- Record layout is little-endian, 560 bytes, with fields in this order:
  - magic `0x50434C43` (u32)
  - layout version `1` (u16)
  - refresh token length (u16, at most 512)
  - sequence (u32)
  - generation (32 bytes)
  - refresh token (512 bytes, zero-padded past its length)
  - CRC32 (u32, IEEE 802.3, over the preceding 556 bytes)
- The adapter programs a record padded with `0xFF` to 768 bytes, a multiple of the 256-byte flash page. The sector is erased first.
- Reserved sectors are flash offsets `0x3FE000` (slot A) and `0x3FF000` (slot B). The build fails if any loadable section reaches `0x103FE000` (XIP base plus `0x3FE000`).
- A write always goes to the slot that does not hold the active record, with `seq + 1`. With no valid record, it goes to slot A with sequence `1`.
- A writer refuses to write when the sequence is `UINT32_MAX` or the token exceeds 512 bytes.
- Only the flash adapter calls `flash_erase`/`flash_program`, and only inside `flash_safe_execute`. The callback and its helpers are `__not_in_flash_func`.
- Persisted and boot-time values are never logged. Status output still prints only the status name and IP.

**Never:**
- No sector wear leveling beyond A/B, no encryption, and no reserved-record fields beyond the layout above.
- Do not write the refresh token from `main.cpp` or from any caller in this story. The write path is exposed as a port for story 1.5.
- Do not serialize or print the generation or any `Secret` contents other than through `expose()` inside the adapter.
- Do not change `CompiledConfigStore`'s compile-time values or `tools/gen_config.py` output.

## I/O & Edge-Case Matrix

| Scenario | Input / State | Expected Output / Behavior | Error Handling |
|----------|--------------|---------------------------|----------------|
| Round trip | Record with seq, generation, token | Decodes to identical fields | None |
| Erased sector | All bytes `0xFF` | Invalid record | Treated as absent |
| Bad magic | Valid record, magic altered | Invalid record | Treated as absent |
| Bad layout version | Version field `2` with fresh CRC | Invalid record | Treated as absent |
| Bad CRC / torn record | One payload byte flipped | Invalid record | Treated as absent |
| Oversize token length | Length field `513`, fresh CRC | Invalid record | Treated as absent |
| Two valid slots | Seq 4 in A, seq 5 in B | B selected | None |
| Torn newer slot | Seq 5 in B invalid, seq 4 in A valid | A selected | Previous record survives |
| No valid slot | Both invalid or erased | No active record | Compiled values written to A, seq 1 |
| Generation changed | Stored generation differs from compiled | Compiled values and token effective; new record at `seq+1` in other slot | Write failure leaves compiled values in RAM and reports failure |
| Generation matches | Stored generation equals compiled, valid record | Stored refresh token effective; compiled token ignored; no write | None |
| Generation matches, no valid record | Compiled generation, no valid slot | Treated as changed: compiled values written | None |
| Persist token | Token of 512 bytes, active seq 9 in A | Record seq 10 written to B | Token over 512 bytes or seq `UINT32_MAX` returns failure, flash untouched |

</intent-contract>

## Code Map

- `src/ports/config_store.hpp:7` -- read-only `ConfigStore` port; unchanged, the new flash store implements it.
- `src/ports/config_writer.hpp` -- new port `ports::ConfigWriter` with `persist_refresh_token(std::string_view)`.
- `src/core/provisioned_config.hpp:8` -- `ProvisionedConfig` fields and `kGenerationSize`; reuse for record and resolution.
- `src/core/secret.hpp:13` -- `Secret<N>::assign` returns false on overflow; use for token length checks.
- `src/core/boot_status.cpp` -- pure boot status reference; `is_complete()` gating stays as is.
- `src/adapters/store/compiled_config_store.cpp:31` -- copies `kConfigGeneration` into `config_`; the seed source for the flash store.
- `src/app/main.cpp:21` -- `const CompiledConfigStore config_store` to be replaced with the flash store seeded from it.
- `tools/gen_config.py:97` -- `config_generation()` already produces the 32-byte generation; no change.
- `tools/check_no_lwip.cmake` -- existing map-file check pattern for the new reserve check.
- `CMakeLists.txt:26` -- `picoloco_core` source list; add new core files here. Firmware `picoloco` target lists adapter sources around line 120.
- `tests/CMakeLists.txt:12` -- `host_tests` sources; add the new core test file here.
- `tests/fakes/fake_config_store.hpp` -- existing fake; a fake writer is not needed because the core is tested directly.
- Pico SDK: `flash_range_erase`, `flash_range_program`, `flash_safe_execute` (`pico/flash.h`), `XIP_BASE`, `FLASH_SECTOR_SIZE`, `FLASH_PAGE_SIZE`.

## Tasks & Acceptance

**Execution:**
- `src/core/config_record.hpp` and `.cpp` -- add `crc32`, `ConfigRecord`, `encode_record` and `decode_record` for the layout above -- keeps format and integrity checks host-testable.
- `src/core/config_boot.hpp` and `.cpp` -- add `select_active_slot` and `resolve_boot_config` (returns effective config, active sequence and a must-write flag) -- keeps the selection and generation rules in one tested place.
- `src/ports/config_writer.hpp` -- add `ports::ConfigWriter` -- the write path that story 1.5 will use.
- `src/adapters/store/flash_config_store.hpp` and `.cpp` -- add the adapter implementing `ConfigStore` and `ConfigWriter`; read sectors via XIP, write via `flash_safe_execute` with RAM-resident helpers -- the only flash-touching code.
- `src/app/main.cpp` -- seed `FlashConfigStore` from `CompiledConfigStore` instead of using the compiled store directly -- wires the new adapter into boot.
- `CMakeLists.txt` -- add the core sources, the flash adapter, and a post-build reserve check -- enforces the layout and the no-overlap rule.
- `tools/check_flash_reserve.cmake` -- new script that fails when any loadable section reaches `0x103FE000` -- prevents firmware overlap with the reserved sectors.
- `tests/core/config_record_test.cpp` -- cover the codec and CRC rows of the matrix -- covers the format rules.
- `tests/core/config_boot_test.cpp` -- cover selection, generation and persist-rule rows of the matrix -- covers the boot rules.
- `tests/CMakeLists.txt` -- register the two new test files in `host_tests` -- so the matrix rows run.

**Acceptance Criteria:**
- Given two reserved sectors, when boot selects a record, then the highest-sequence valid record is chosen and invalid records are ignored by magic, version and CRC.
- Given the firmware build, when the link output is checked, then no loadable section reaches `0x103FE000`, and the build fails if one does.
- Given a compiled generation absent or different from storage, when the store initializes, then compiled values are effective and a new record is written to the other slot with `seq + 1`.
- Given matching generations, when the store initializes, then the stored refresh token is effective and nothing is written.
- Given a torn write in the newer slot, when the Pico reboots, then the previous valid record is effective.
- Given a refresh token persist call, when it succeeds, then only the other slot is erased and programmed, and only inside `flash_safe_execute`.

## Spec Change Log

## Review Triage Log

### 2026-12-01 — Review pass
- verdicts: 32 findings — high 0, medium 10, low 17, false 4, maybe-false 1
- findings:
  - `medium` `defer` Slot B (`0x3FF000`) is the sector the SDK's RP2350-E10 UF2 block erases on A2 chips. A UF2 reflash can drop the newest record, the README's "does not erase" claim is wrong, and the ELF-only check can't see it.
    - Verified: `picoloco.uf2` block 0 is an absolute-family block at `0x10FFFF00`, and the SDK keeps BTstack off the last sector for E10.
    - The slot offsets are fixed by the intent contract, the epic acceptance criteria and AD-8, so moving them needs a planning decision. Deferred.
    - The README's false guarantee was replaced with the A2 caveat and the `picotool load` alternative.
  - `low` `reject` The boot write needs about 4.7 KB of stack against a 2 KB reservation.
    - Measured with `-fstack-usage`.
    - The stack grows from `0x20082000` through the empty `.scratch_y` and `.scratch_x`; core 1 never runs, per AD-2. Nothing is overwritten before the `0x20080000` heap limit in v1.
    - Cutting it needs restructured core buffers. Listed as a residual risk.
  - `low` `reject` `persist_refresh_token` writes even when the token is unchanged, which AD-8 rules out.
    - True, but nothing calls it in this story, and an extra write costs only one sector erase.
    - Skipping unchanged tokens needs a guard tied to the boot-write state. Story 1.5's caller must skip them (residual risk).
  - `low` `patch` The overlap check ran after `pico_add_extra_outputs`, so a failing image still produced a UF2.
    - Verified in `build.ninja`.
    - Fix: the check's POST_BUILD step is now registered before `pico_add_extra_outputs`, and `build.ninja` runs it before objcopy and uf2 convert.
  - `medium` `defer` The planning docs describe a different store.
    - Verified at ARCHITECTURE-SPINE.md:98 and :110 and epics.md:70: AD-8's record lists Wi-Fi and client ID, and AD-6 persists through `ports::ConfigStore`.
    - Behavior is the same, because matching generations imply identical compiled values.
    - The fix edits planning and agent-context docs. Deferred.
  - `medium` `patch` The only-slot-B-valid branch, the tie rule and a torn write into slot A were untested.
    - Fix: added `ConfigBootTest.TornSlotALeavesTheRecordInSlotBActive`, `ConfigBootTest.EqualSequencesSelectSlotA` and `FlashConfigStoreTest.TornWriteIntoSlotALeavesSlotBAfterReboot`.
    - Deleting the slot-B branch now fails both torn-slot-A tests.
  - `medium` `patch` The reserve check's failure path had no test.
    - Fix: added `tests/tools/test_check_flash_reserve.py` (ctest `check_flash_reserve`), which feeds the check through a stub readelf:
      - an image ending exactly at the boundary passes;
      - an image crossing the boundary fails;
      - RAM data loaded from flash across the boundary fails;
      - empty segments are ignored;
      - an image with no flash segment fails.
    - Comparing segment starts instead of ends now fails two cases.
  - `low` `reject` No tool enforces that only the store adapter erases or programs flash.
    - True: `check_layering.py` covers only core and ports.
    - The rule holds by grep: only `flash_config_store.cpp` calls `flash_range_*`. A new layering rule with its tests is complexity for a violation nobody makes.
  - `low` `patch` The README didn't say that changing any `config.local` value, even only Wi-Fi, replaces the saved token with the compiled one.
    - Fix: README now states this and says to re-run `tools/auth_helper.py` first.
  - `low` `patch` The README gave no way to wipe the board.
    - Fix: README says to erase all flash with `picotool erase` in BOOTSEL mode. picotool 2.3.1 erases all of flash by default.
  - `low` `reject` The boot-write failure line prints once, before USB CDC connects.
    - True, but the failure is rare and self-healing: compiled values stay in effect and the next boot retries.
    - Keeping the line visible needs new state plumbed into `report_status`.
  - `low` `reject` Nothing on the device shows which record was used.
    - True. Host tests cover the selection, and a boot line would add code and, printed at boot, would be lost like the failure line above.
  - `low` `reject` The slot constants are repeated in the adapter, check script, tests and README.
    - They change only with the deferred E10 relocation, which must update them together; the deferred item lists every copy.
    - A single source defined in CMake adds parameters.
  - `low` `reject` `config_boot.hpp` declares three top-level types.
    - `ConfigSlot`, `BootConfig` and `RecordWrite` are the parameter and result types of that header's boot-resolution API.
    - Splitting them into three headers is restructuring with no behavior gain.
  - `false` `reject` `flash_safe_execute` could time out after the callback wrote.
    - Without `pico_multicore` or FreeRTOS, `default_exit_safe_zone_timeout_ms` only restores interrupts and returns `PICO_OK`. A non-OK result comes only from entry, before the callback runs.
  - `false` `reject` The image could boot from a partition with translated XIP addresses.
    - The project has no partition table and links for absolute `0x10000000`.
    - Its UF2 is an absolute download that rewrites flash from offset 0, where a partition table would live.
  - `low` `reject` `persist_refresh_token("")` makes an empty token effective.
    - True, but nothing calls it in this story, and AD-6 already has 1.5's TokenManager keep the old token when Spotify omits a new one.
    - The guard would cover a state nothing shows to be reachable.
  - `low` `reject` The boot write needs about 4.7 KB of stack.
    - Same entry as the stack finding above.
  - `low` `reject` The boot failure notice prints once, before USB connects.
    - Same entry as the failure-line finding above.
  - `low` `patch` The reserve check failed only after the UF2 and `.bin` were written.
    - Fixed by the POST_BUILD reorder above.
  - `medium` `patch` A torn write into slot A was never tested.
    - Same entry as the slot-selection test gap. The reviewer's demonstration, deleting the slot-B branch, now fails those tests.
  - `medium` `defer` The reserve check reads the ELF, not the UF2 whose E10 block erases slot B.
    - A UF2 scan would fail the build on the intent-mandated layout until the relocation decision. Deferred with the E10 entry.
  - `medium` `patch` No test showed the reserve check failing on overlap.
    - Same entry as the reserve-check test gap; patched by `test_check_flash_reserve.py`.
  - `medium` `defer` Slot B being erased by the E10 block contradicts the README.
    - Deferred with the E10 entry; README corrected.
  - `medium` `defer` Surviving a redeploy depends on the device and UF2 path, where slot B can be erased.
    - Deferred with the E10 entry.
  - `low` `reject` "Reports failure" reaches the console only once, before USB connects.
    - Same entry as the failure-line finding.
  - `false` `reject` The flash-safety evidence came from a stale ELF.
    - Firmware was rebuilt at 23:06 after the last adapter change. `erase_and_program` is at `0x20000120` and `flash_range_erase`/`flash_range_program` are at `0x20000648`/`0x200006f4`, all in RAM.
    - The tooling part is the layering finding above.
  - `medium` `patch` For the build gate, only the passing path had ever run, the check ran after UF2 conversion, and UF2-only blocks went unseen.
    - Failure path now tested; ordering fixed; the UF2 block deferred with the E10 entry.
  - `low` `reject` Several cases are untested: different generations in the two slots, `UINT32_MAX` on the boot path, a boot read-back mismatch and a power cut during erase. Each follows from tested behavior:
    - the generation compare uses the active record, as AD-8's "the stored one" says;
    - the boot write uses the same `plan_record_write` refusal;
    - both torn-write tests exercise the same `program_slot` read-back;
    - a partly erased slot fails its CRC like the tested torn record.
  - `maybe-false` `reject` The port takes `std::string_view`, so a 1.5 caller holding a `Secret` would expose it outside an adapter.
    - Whether this happens depends on 1.5's design: the Spotify adapter can pass the response bytes directly.
    - If true, the fix is a cheap port-signature change (low).
  - `false` `reject` The boot write that carries the token starts from `main.cpp`.
    - The matrix requires the store to write compiled values at boot.
    - `main.cpp` only constructs the store, and `persist_refresh_token` has no caller.
  - `low` `reject` `config_boot.hpp` has three top-level types.
    - Same entry as the earlier three-types finding.

## Design Notes

Why generation mismatch writes instead of only overriding in RAM: without a write, a reboot after a torn write would fall back to stale stored tokens. Writing the compiled record makes the new provisioning durable with the same A/B protection.

Golden sequence for a persist:

```text
active = slot holding max valid seq (or none)
target = other slot (or A when none)
record = { seq: active.seq + 1, generation, token }
flash_safe_execute(erase(target sector); program(target, record padded 0xFF to 768))
```

The record is written only after the erase completes. A power cut before the program leaves the target invalid and the active slot untouched.

## Verification

**Commands:**
- `~/.pico-sdk/cmake/v4.3.4/bin/cmake --preset host && ~/.pico-sdk/cmake/v4.3.4/bin/cmake --build --preset host && ~/.pico-sdk/cmake/v4.3.4/bin/ctest --preset host` -- expected: all tests pass, including every matrix row in `config_record_test` and `config_boot_test`.
- `~/.pico-sdk/cmake/v4.3.4/bin/cmake --preset pico2_w && ~/.pico-sdk/cmake/v4.3.4/bin/cmake --build --preset pico2_w` -- expected: firmware builds and the reserve check passes.
- Covered by the host ctest run above: the `check_layering` test confirms `src/core` includes stay standard-library or `core/` only.

**Manual checks (if no CLI):**
- Flash the firmware, provision values, power-cycle twice, and confirm the status line still reports the same IP and status.
- Confirm on the Pico that the `picoloco: status=` line never prints the refresh token or generation.

## Auto Run Result

**Status:** done

**Summary:**
- **Store.** Two reserved 4 KB sectors hold one record each: slot A at flash offset `0x3FE000` and slot B at `0x3FF000`.
  - A record holds magic, layout version 1, token length, sequence, config generation, refresh token and an IEEE CRC-32.
  - The store erases the sector, then programs the record as a 768-byte image padded with `0xFF`.
- **Boot.** Boot uses the highest-sequence valid record; on a tie it uses slot A.
  - A matching compiled generation keeps the stored refresh token.
  - A changed generation, or no valid record, puts the compiled values in effect and writes them to the other slot with `seq + 1`. With no valid record, that is slot A with sequence 1.
  - A failed boot write keeps the compiled values in RAM, sets `boot_write_failed()` and prints one USB line.
- **Write path.** `ports::ConfigWriter::persist_refresh_token` is for story 1.5.
  - It writes the next record to the other slot, and only then makes the token effective.
  - It refuses a token over 512 bytes, or a sequence already at `UINT32_MAX`, without touching flash.
  - Nothing calls it yet.
- **Flash safety.**
  - Only `FlashConfigStore` calls `flash_range_erase`/`flash_range_program`, from a `__not_in_flash_func` callback inside `flash_safe_execute`.
  - A post-build check fails the firmware build if any flash-loaded ELF segment reaches `0x103FE000`. It runs before any UF2 is written.
- **Who made the changes.**
  - This run resumed an interrupted session at step 3.
  - The relaunched implementation subagent wrote the implementation and ran the builds, then stopped responding for over an hour. The parent did the verification, the matrix-audit fixes and the review patches directly.
  - The step-3 matrix audit found that no test covered the write-failure handling in the "generation changed" row, and that the flash adapter had no host tests at all.
    - The parent added `FlashConfigStoreTest`, which runs over a fake 4 MB NOR flash with host stand-ins for the SDK flash headers.
    - The parent made the bad-magic test refresh the CRC, so it isolates the magic check.

**Files changed:**
- Core:
  - `src/core/config_record.{hpp,cpp}`: record layout, CRC-32, `encode_record`/`decode_record`.
  - `src/core/config_boot.{hpp,cpp}`: slot selection, boot resolution by generation, and planning the next write.
- Ports:
  - `src/ports/config_writer.hpp`: `ConfigWriter::persist_refresh_token` for story 1.5.
- Adapters:
  - `src/adapters/store/flash_config_store.{hpp,cpp}`: XIP reads, a RAM-resident erase and program inside `flash_safe_execute`, and a read-back check.
- Firmware entry point:
  - `src/app/main.cpp`: builds `FlashConfigStore` from the compiled config before USB stdio starts, and prints the boot-write failure line.
- Build:
  - `CMakeLists.txt`: new core and adapter sources, `hardware_flash` and `pico_flash`, and the reserve check registered before `pico_add_extra_outputs`.
  - `tools/check_flash_reserve.cmake`: fails when a flash-loaded segment reaches `0x103FE000`.
- Tests:
  - `tests/core/config_record_test.cpp`, `tests/core/config_boot_test.cpp`: the codec, CRC and boot-rule matrix rows, including torn slot A and the tie rule.
  - `tests/adapters/flash_config_store_test.cpp`, `tests/fakes/fake_flash.{hpp,cpp}`, `tests/fakes/pico_sdk/{hardware/flash.h,pico/flash.h,pico/platform.h}`: the adapter over a fake NOR flash, with power-cut and `flash_safe_execute` failure injection.
  - `tests/tools/test_check_flash_reserve.py`: the reserve check fed stub `readelf` output.
  - `tests/CMakeLists.txt`: registers the new core tests, `flash_config_store_test` and `check_flash_reserve`.
- Documentation and tracking:
  - `README.md`: the store, the new USB line, what a `config.local` change does to a saved token, the RP2350-E10 reflash caveat, and how to wipe the board.
  - `docs/implementation-artifacts/sprint-status.yaml`: story 1-4 marked done.

**Review findings:** 32 in total (high 0, medium 10, low 17, false 4, maybe-false 1).
- **Patched, medium (2 entries):**
  - Tests for a torn slot A with slot B valid, and for the tie rule.
  - Tests for the reserve check's failure path.
- **Patched, low (3 entries):**
  - The reserve check now runs before the UF2 is written.
  - The README warns that any `config.local` change replaces a saved token.
  - The README says how to wipe the board.
- **Deferred (2, medium):**
  - Slot B sits in the sector that the RP2350-E10 UF2 block erases on A2 chips. The README now documents this; moving the slots needs a planning decision.
  - AD-6 and AD-8 describe a different record and port from the ones built.
- **Rejected, low:**
  - Boot-write stack depth of about 4.7 KB: it stays inside empty scratch memory in v1.
  - Writing an unchanged token: nothing calls the write path yet.
  - No tool enforces the flash-call rule: it holds by grep.
  - The boot failure line is lost before USB connects: the failure is rare and self-healing.
  - No device output shows which record was used: host tests cover the selection.
  - Repeated slot constants: they only move with the deferred relocation.
  - Three types in `config_boot.hpp`: they are the parameter and result types of its API.
  - Persisting an empty token: nothing calls it, and AD-6 keeps the old token.
  - Untested rare cases: each follows from tested rules.
- **Rejected, false (4):**
  - An exit timeout after the callback writes: without multicore, exit always returns `PICO_OK`.
  - A partition-translated boot: the image is an absolute download with no partition table.
  - Flash-safety evidence from a stale ELF: rebuilt and re-checked.
  - The boot write starting from `main.cpp`: the matrix requires the store to do it.
- **Rejected, maybe-false (1):**
  - The `std::string_view` port forcing story 1.5 to expose a `Secret`. That depends on 1.5's design, and if true it is a cheap signature change.

**Follow-up review:** recommended (`true`). This pass patched 2 medium entries and 3 low ones. Specific unverified risk:
- These review-stage additions were written after the review layers ran, and only tests have checked them:
  - the stub-`readelf` test harness;
  - the moved POST_BUILD step;
  - the new README paragraphs.
- No independent reviewer has looked at them.

**Verification:**
- **Host:**
  - Ran `cmake --preset host`, `cmake --build --preset host` and `ctest --preset host`: 98 of 98 passed (the baseline had 66), with no compiler warnings.
  - That includes every `ConfigRecordTest`, `ConfigBootTest`, `FlashConfigStoreTest`, `check_flash_reserve` and `check_layering` case.
- **Firmware:**
  - Ran `cmake --preset pico2_w` and `cmake --build --preset pico2_w`: it builds and relinks.
  - The reserve check reports that the image ends at `0x10063bb8`, and it runs before objcopy and `uf2 convert`. The lwIP map check still passes.
- **Flash safety on the fresh ELF:**
  - `nm` puts `erase_and_program` at `0x20000120` and `flash_range_erase`/`flash_range_program` at `0x20000648`/`0x200006f4`, all in RAM.
  - The firmware doesn't link `pico_multicore`, so `flash_safe_execute` takes its interrupts-only path.
- **Mutation checks:** each new test group fails on the regression it targets:
  - zero padding instead of `0xFF`;
  - an unreported boot-write failure;
  - a missing magic check;
  - a missing slot-B branch;
  - comparing segment starts instead of ends.
- **Matrix audit:** every row of the I/O & Edge-Case Matrix is covered by a core or adapter test that ran and passed.
- **Manual checks:** the spec's checks (flash, power-cycle twice, watch the status line) were not performed, because this run had no hardware.

**Residual risks:**
- No flash write has run on a real Pico 2 W. The adapter has only been checked against a fake NOR flash and the linked image.
- On A2-stepping boards, copying a UF2 can erase slot B (deferred). Until the slots move, load the ELF with `picotool load` instead.
- The boot-write stack peak is about 4.7 KB against a 2 KB reservation. That is harmless while core 1 and stack guards stay unused (AD-2), but story 1.5's persist call from the event loop adds to it.
- Story 1.5 must persist only a new, non-empty refresh token from Spotify (AD-6, AD-8). The store writes whatever it is given.
