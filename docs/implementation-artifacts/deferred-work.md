# Deferred work

- source_spec: `docs/implementation-artifacts/spec-1-4-close-config-store-review-follow-ups.md`
  summary: Confirm on an A2-stepping Pico 2 W that copying a UF2 leaves the config records at `0x3FD000` and `0x3FE000` intact.
  evidence: |-
    Status: maybe-false; medium if the premise turns out to be wrong.

    Why it's open:
    - Moving the slots relies on the RP2350-E10 block (the absolute UF2 block at `0x10FFFF00`) wrapping into the last sector of the 4 MB flash.
    - The Pico SDK makes the same assumption for BTstack (`pico_btstack/include/pico/btstack_flash_bank.h:36-38`).
    - No host test can show what the A2 bootrom actually erases.

    How to settle it:
    1. Save `0x103FD000`–`0x103FF000` with `picotool save -r`.
    2. Copy a UF2 onto an A2 board.
    3. Save the range again and compare it with the first copy.
  status: resolved
  resolution: |-
    Settled on 2026-12-07 on an A2-stepping Pico 2 W (`SYSINFO.CHIP_ID` revision 2).
    - Before: slot A held a valid record (sequence 1) and slot B was erased.
    - Copying the Release `picoloco.uf2` onto the `RP2350` drive left `0x103FD000`–`0x103FF000` byte-identical; slot A was still valid with sequence 1.
    - The last sector (`0x3FF000`) was unchanged too.
    - The dumps held the refresh token and were deleted once compared.
    See the 2026-12-07 entries under Results in `docs/verification/pico-resource-budgets.md`.
