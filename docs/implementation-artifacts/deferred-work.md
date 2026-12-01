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
