---
title: 'Story 1.4 follow-up: config slots off the RP2350-E10 sector, planning docs aligned'
type: 'bugfix'
created: '2026-12-01'
status: 'done'
baseline_commit: '0d1909ef544a7f2d352807d945929e526c45fca3'
route: 'dispatch'
review_loop_iteration: 0
context: []
---

<frozen-after-approval reason="human-owned intent — do not modify unless human renegotiates">

## Intent

**Problem:** Slot B is the last flash sector (`0x3FF000`). Every UF2 carries the Pico SDK's RP2350-E10 workaround block, which can erase that sector on A2-stepping chips and drop the newest token record. The planning docs also describe a different store from the one built: old addresses, Wi-Fi and client-ID record fields, and token writes through `ports::ConfigStore`.

**Approach:** Move slots A and B to `0x3FD000` and `0x3FE000`, keep `0x3FF000` free as the SDK does for BTstack, and lower the build's overlap limit to `0x103FD000`. Bring the planning docs in line with the store as built.

## Boundaries & Constraints

**Always:**
- Only the slot addresses move. The record format, layout version 1, and the boot and write rules stay the same.
- The store never erases or programs `0x3FF000`.
- Code, tests, README and planning docs agree; doc edits change nothing else.

**Never:**
- Remove the SDK's E10 block.
- Migrate or erase records left by the earlier layout.
- Edit story 1.4's spec.
- Take on findings rejected in story 1.4's review. Decided: this covers only its two deferred items.

## I/O & Edge-Case Matrix

| Scenario | Input / State | Expected Output / Behavior | Error Handling |
|----------|--------------|---------------------------|----------------|
| Fresh flash | Both slots erased | Compiled values written to `0x3FD000` with seq 1; nothing else written | N/A |
| Alternation | Active record in slot A | Next record goes to `0x3FE000` | N/A |
| Earlier layout | Valid record at `0x3FE000` with the compiled generation | Its token is in effect, with no write; next write goes to `0x3FD000` with seq + 1 | N/A |
| E10 sector | Valid record with a higher seq at `0x3FF000` | Ignored and never written | N/A |
| Image limit | Segment ends at `0x103FD000` / past it | Build passes / fails before the UF2 is written | Error names the segment |

</frozen-after-approval>

## Code Map

- `src/adapters/store/flash_config_store.cpp:22-27` -- the slot constants, and static asserts tying them to the last two sectors.
- `tools/check_flash_reserve.cmake:2,16,52,63` and `CMakeLists.txt:134` -- the `0x103FE000` limit, its messages and a comment.
- `tests/adapters/flash_config_store_test.cpp:26-27` -- the slot constants; reuse the file's helpers.
- `tests/tools/test_check_flash_reserve.py:55-69` -- boundary segments.
- `README.md:52-53,145-168` -- build note, store paragraph and E10 paragraph.
- `docs/planning-artifacts/architecture/architecture-picoloco-2026-11-29/ARCHITECTURE-SPINE.md`:
  - `:98` -- AD-6 persist port;
  - `:108-110` -- AD-8 Prevents and Rule;
  - `:151` -- Config row;
  - `:208` -- flash map.
- `docs/planning-artifacts/epics.md`:
  - `:70` -- AD-8 summary;
  - `:264` -- story 1.4 AC;
  - `:303` -- story 1.5 AC.
- `docs/implementation-artifacts/epic-1-context.md:43-44` -- cached context; must stay newer than every planning artifact.
- `src/core/config_record.hpp:16-29` and `src/ports/config_writer.hpp` -- the as-built record and write port; read-only.

## Tasks & Acceptance

**Execution:**
- [x] `src/adapters/store/flash_config_store.cpp` -- Move the slots. Assert that slot B ends one sector before the end of flash.
- [x] `tools/check_flash_reserve.cmake`, `CMakeLists.txt` -- Set the limit to `0x103FD000`, and update the messages and comment.
- [x] `tests/adapters/flash_config_store_test.cpp`, `tests/tools/test_check_flash_reserve.py` -- Use the new addresses, and cover every matrix row.
- [x] `README.md` -- New offsets. State that the last sector is kept free, and that earlier-layout boards may keep an old record at `0x3FF000` until `picotool erase`.
- [x] `ARCHITECTURE-SPINE.md` -- AD-6 persists through `ports::ConfigWriter`. AD-8 Prevents adds the UF2 erase. AD-8 Rule gives:
  - the new addresses and the free E10 sector;
  - the record `{magic, layout_version, token_length, seq, config_generation, refresh_token, crc32}`, with Wi-Fi and client ID always compiled;
  - "the firmware build fails".

  The Config row and the flash map match.
- [x] `epics.md` -- Update the AD-8 summary, the story 1.4 AC sectors and the story 1.5 AC port.
- [x] `epic-1-context.md` -- Update the matching lines. Edit this file last.

**Acceptance Criteria:**
- Given the firmware build, when the reserve check runs, then it reports the image clear of `0x103FD000`.
- Given the planning docs, when compared with the record, the write port and the adapter constants, then they agree.
- Given `epic-1-context.md`, when a later BMAD run checks it, then it is newer than every planning artifact.

## Implementation Notes

- Store: `kSlotAOffset`/`kSlotBOffset` are now `0x3FD000`/`0x3FE000`. A static assert pins slot B's end to `PICO_FLASH_SIZE_BYTES - FLASH_SECTOR_SIZE`. The class comment in `flash_config_store.hpp` still said "last two 4 KB flash sectors", so it changed too.
- Build: the limit is `0x103FD000` in the script's comment, its check and both messages. The `CMakeLists.txt` comment now names the free last sector.
- Matrix coverage. Each row's tests fail against the old store and script, restored with `git stash` as a check:
  - Fresh flash: `ErasedFlashStoresTheCompiledValuesInSlotA` now also expects one erase and one program, with slot B and `0x3FF000` erased.
  - Alternation: `PersistWritesTheNextSequenceToTheOtherSlot` (with `0x3FF000` still erased after A→B→A) and `ChangedGenerationStoresTheCompiledValuesInTheOtherSlot`.
  - Earlier layout: new `EarlierLayoutRecordStaysInEffectAsSlotB`.
  - E10 sector: new `RecordInTheE10SectorIsIgnoredAndNeverWritten`.
  - Image limit: `test_segment_ending_at_the_reserve_passes` now asserts the report clear of `0x103FD000`, and `test_segment_crossing_into_the_reserve_fails` asserts that the error names the segment. The empty-segment case uses `0x103fe000`, so it still lies past the limit.
- Docs outside the listed lines, needed so the planning docs agree with the write port:
  - `epics.md:68`: the AD-6 summary also said `ports::ConfigStore`.
  - `ARCHITECTURE-SPINE.md:217`: the seed's port list now includes `ConfigWriter`.
  - README: the `picotool load` workaround sentence went with the fallback it worked around.
- Left as they were: the `.memlog.md` decision logs, the brief and PRD (AD-8 supersedes them), the spine's `updated:` date, and AD-8's "Writes happen only when the refresh token changes".
- Firmware checks:
  - The store code in the ELF references only `0x3FD000`/`0x3FE000` and their XIP addresses.
  - The UF2's only absolute-family block is the E10 block at `0x10FFFF00`, and its image blocks end at `0x10063C00`.
  - The reserve check runs before `picotool uf2 convert`.
- `epic-1-context.md` was edited after both planning docs; `find docs/planning-artifacts -newer` it returns nothing.
- Parent check: in the generated `build.ninja` the reserve check runs before objcopy and `picotool uf2 convert`, so a failing image gets no UF2 (Image limit row).
- Review patches were applied by the parent: the implementer ran in sync mode, so it could not receive follow-up messages.

## Spec Change Log

## Review Triage Log

### 2026-12-01 — Review pass
- verdicts: 15 findings — high 0, medium 0, low 12, false 2, maybe-false 1
- findings (blind hunter, then edge-case hunter, then verification gap):
  - `low` `patch` The new slots are also the SDK's default BTstack flash-bank sectors, and nothing says so.
    - Verified: with `PICO_RP2350_A2_SUPPORTED`, the bank sits three sectors from the end, at `0x3FD000`–`0x3FEFFF` (`btstack_flash_bank.h:36-38`).
    - Nothing links BTstack today, but adding Bluetooth would silently share these sectors with the store.
    - Fix: AD-8 and the adapter comment now say so.
  - `low` `reject` The reserve boundary is copied by hand into the adapter, script, tests and docs.
    - A slot moved in only one place fails the build or the tests: the adapter's static assert pins slot B to one sector before the end, and the reserve tests pin `0x103FD000`.
    - The message-address part is covered by the last finding below.
    - A single CMake definition would add parameters.
  - `low` `reject` The UF2 itself is never scanned.
    - In the current UF2, the image blocks end at `0x10063C00` and the only absolute block is at `0x10FFFF00`, which falls in the free last sector.
    - A scan step plus a fixture is new machinery for a speculative change to picotool's block address.
  - `low` `reject` "Never touches `0x3FF000`" is only checked by looking at contents.
    - `RecordInTheE10SectorIsIgnoredAndNeverWritten` puts a record there, then runs boot and one persist into each slot. Any erase or program of that sector would destroy the record and fail the test.
    - The failure and torn-write paths use the same `program_slot`, so a fake-flash rule would only add machinery.
  - `low` `patch` The README didn't say which builds used the earlier layout, and offered only a full-chip erase.
    - Fix: it now names commit `0d1909e` (story 1.4) and gives `picotool erase -r 0x103FF000 0x10400000`.
  - `low` `patch` AD-8's "Writes happen only when the refresh token changes" didn't match the store as built, which writes at provisioning and on every persist call. Story 1.5 couldn't tell who skips unchanged tokens.
    - Fix: AD-6, AD-8 and the epics AD-8 summary now say the store writes at provisioning and on each persist call, and that `TokenManager` persists only a changed token.
  - `low` `patch` The conventions line in `epics.md` named only the read port.
    - Fix: it now adds that a rotated token is written only through `ports::ConfigWriter`, mirroring the spine's Config row.
  - `low` `patch` Story 1.4's acceptance criteria didn't state the free-last-sector rule.
    - Fix: added an **And** clause.
  - `maybe-false` `defer` No hardware check confirms that the E10 block erases only the last sector.
    - Settled by copying a UF2 onto an A2-stepping board and checking both slots survive. If the premise is wrong, this is medium. Added to `deferred-work.md`.
  - `low` `patch` The spine's front matter still said `updated: '2026-11-29'`.
    - Fix: set to `2026-12-01`.
    - The brief addendum's "last 4 KB sector" is a phase-1 proposal that the PRD addendum and AD-8 supersede by design, so it was left alone.
  - `false` `reject` An upgraded board whose newest record sits at `0x3FF000` would lose its token.
    - At `0d1909e` nothing calls `persist_refresh_token` (`git grep`), so every record that layout wrote holds the compiled token for its generation.
    - After the upgrade, boot uses that same compiled token, so ignoring `0x3FF000` loses nothing.
  - `low` `reject` Downgrading below the layout change, then re-upgrading.
    - This needs token rotation (story 1.5 and later) followed by a downgrade to a build that never rotates tokens.
    - On re-upgrade, boot takes the highest sequence of the two new slots, which the old build never writes.
    - Documenting unsupported downgrade paths would only add caveats.
  - `false` `reject` The README promises the latest token, while the test shows a newer `0x3FF000` record ignored.
    - On `0d1909e` boards that record holds only a compiled token, the same one the new firmware uses for its generation, so nothing reverts.
    - Ignoring that sector is the spec's E10 matrix row.
  - `low` `patch` A `TokenManager` author trusting AD-8 would persist on every refresh.
    - Same entry as the AD-8 write-rule finding; fixed by the same doc change.
  - `low` `patch` The overlap error's address was not pinned by any test.
    - Fix: `test_segment_crossing_into_the_reserve_fails` now expects "past the reserved config sectors at 0x103FD000".

## Design Notes

The SDK leaves the last sector free for the E10 block in the same way, keeping BTstack in these two sectors when `PICO_RP2350_A2_SUPPORTED` is set (`pico_btstack/include/pico/btstack_flash_bank.h:36-38`). The record format is unchanged, so an earlier-layout record at `0x3FE000` reads as the new slot B. That needs no version bump and no migration code.

## Verification

**Commands:**
- `C=~/.pico-sdk/cmake/v4.3.4/bin; $C/cmake --preset host && $C/cmake --build --preset host && $C/ctest --preset host` -- expected: all tests pass.
- `C=~/.pico-sdk/cmake/v4.3.4/bin; $C/cmake --preset pico2_w && $C/cmake --build --preset pico2_w` -- expected: the build succeeds, and the reserve check reports the image clear of `0x103FD000`.
- `grep -rn "103FE000" src tools tests; grep -rn "last two 4 KB" docs/planning-artifacts` -- expected: no output.
