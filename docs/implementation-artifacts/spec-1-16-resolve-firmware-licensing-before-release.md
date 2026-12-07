---
title: 'Story 1.16: Resolve firmware licensing before release'
type: 'chore'
created: '2026-12-07'
status: 'done'
baseline_revision: 'c5f136d4fbc5bee966944ba35ce13015ed17935a'
review_loop_iteration: 0
followup_review_recommended: false
context:
  - '{project-root}/docs/implementation-artifacts/epic-1-context.md'
warnings: [oversized]
deferred:
  - summary: >-
      The repository distributes Mongoose's GPLv2 source with no copy of the GPLv2, which GPLv2 section 1 requires with every copy.
    evidence: |-
      No file in the repository holds the GPLv2 text: `git grep "GNU GENERAL PUBLIC LICENSE"` finds nothing. third_party/mongoose/LICENSE is Cesanta's 16-line notice, which only points to gnu.org, and the FSF says a URL does not replace the copy.
      It predates this story: the public repository has carried Mongoose this way since story 1.1 (1530dda), and every GitHub source archive of a release would carry it the same way. Story 1.16's contract excluded adding the text.
      How to settle it: vendor the verbatim GPLv2 text from https://www.gnu.org/licenses/old-licenses/gpl-2.0.txt (for example as LICENSES/GPL-2.0-only.txt). Then point to it from LICENSE and from README's License section, and add its presence to the "Before a release" gate.
    location: >-
      third_party/mongoose/LICENSE; README.md (### Before a release)
    severity: medium
---

<intent-contract>

## Intent

**Problem:** The repository is public, and GitHub reports it as MIT because `LICENSE` is the bare MIT text. But the firmware statically links vendored Mongoose 7.24, which is GPL-2.0-only or commercial, so every firmware binary is GPLv2-encumbered (AD-1). README's three-line `## License` says so, but it doesn't separate PicoLoco's own license from Mongoose's notice. No documented gate stops a release that lacks the disclosure or includes a firmware built with credentials.

**Approach:**
- Keep the MIT License for PicoLoco's own code, word for word.
- Put a licensing statement above it in `LICENSE`. The statement limits MIT to PicoLoco's own code, discloses the GPLv2 encumbrance and points to Mongoose's own notice.
- Rewrite README's `## License` in the same way, and add a `### Before a release` gate. A release needs the disclosure and intact Mongoose notices, and contains source only.
- Make git ignore firmware binaries, and clarify the license sentence of the vendored README.

## Boundaries & Constraints

**Always:**
- **`LICENSE`** starts with a plain-text PicoLoco licensing statement. A separator line follows, then the MIT License, byte-identical to the current file. The statement says:
  - The MIT License below covers PicoLoco's own code. It doesn't cover files that come from other projects, which keep their own terms:
    - Mongoose, in `third_party/mongoose/`;
    - `pico_sdk_import.cmake`, an unmodified copy of the Pico SDK's file, under the BSD-3-Clause notice it carries;
    - the CA root certificates in `certs/roots.pem`.
  - The firmware is not MIT-only. It links Mongoose 7.24, by Sergey Lyubka and Cesanta Software Limited. Mongoose is dual-licensed under the GNU General Public License version 2 only or a commercial license from Cesanta, and PicoLoco uses it under GPLv2.
  - So every firmware binary built from this repository is **GPLv2-encumbered**. That covers Release and Debug builds, and a `.uf2`, `.elf`, `.bin` or `.hex` file as well as a Pico flashed with one. Such a binary may be distributed only under GPLv2's terms (link `https://www.gnu.org/licenses/old-licenses/gpl-2.0.html`), unless the distributor holds a commercial Mongoose license.
  - Mongoose's copyright and license notice is `third_party/mongoose/LICENSE`, repeated at the top of `mongoose.c` and `mongoose.h`. It is not part of PicoLoco's MIT notice, and the MIT License doesn't cover Mongoose.
  - A firmware binary also contains parts of the Raspberry Pi Pico SDK and of the toolchain's runtime libraries, each under its own license.
  - README.md's License section has the details.
- **`README.md`'s `## License`** replaces lines 1117–1121 and says the same in prose. It adds three points:
  - Mongoose's notice stays unmodified, separate from PicoLoco's MIT statement. The SHA-256 table in `third_party/mongoose/README.md` pins the three vendored files.
  - GPLv2 asks a distributor to pass on the license notices and to make the complete corresponding source code available.
  - The Pico SDK's licenses include the CYW43 Wi-Fi driver's, which allows use only with Raspberry Pi chips (`lib/cyw43-driver/LICENSE.RP` in the SDK). A distributor must meet all of these licenses together. PicoLoco itself never publishes firmware binaries.
- **`### Before a release`** sits under `## License`. It says a release is not ready until all of these hold:
  1. `LICENSE` and the License section disclose the GPLv2 encumbrance, and they present MIT only as the license of PicoLoco's own code.
  2. Mongoose's notices are intact: `shasum -a 256 third_party/mongoose/mongoose.c third_party/mongoose/mongoose.h third_party/mongoose/LICENSE` prints the values in `third_party/mongoose/README.md`.
  3. The release contains source only. Nothing is attached besides GitHub's own source archives: no firmware binary, no `config.local`, nothing from `build/`. `git ls-files | grep -E '\.(uf2|elf|bin|hex)$|(^|/)(config\.local|picoloco_config\.h)$'` prints nothing. The reason: a firmware built with `config.local` embeds the Wi-Fi password and the Spotify client ID and refresh token (link [Configuration](#configuration)).
- **`third_party/mongoose/README.md`** -- its sentence "Mongoose is licensed under GPLv2; see `LICENSE`." becomes:
  - Mongoose is dual-licensed under GPLv2 or a commercial license from Cesanta, and PicoLoco uses it under GPLv2.
  - Its notice is `LICENSE` in this directory and the comment at the top of `mongoose.c` and `mongoose.h`.
  - The repository's MIT `LICENSE` doesn't cover these files.

  Everything else in the file stays as it is.
- **`.gitignore`** ignores `*.uf2`, `*.elf`, `*.bin` and `*.hex`, under a comment saying why: a provisioned firmware embeds credentials, and firmware binaries are never published.
- `mongoose.c`, `mongoose.h` and `third_party/mongoose/LICENSE` stay byte-identical.
- The wording follows the README's style: plain, direct sentences, American spelling ("license").

**Never:**
- Relicense PicoLoco's own code, or change the MIT text, its copyright line or its holder.
- Edit a vendored Mongoose file, or copy Mongoose's notice into `LICENSE`. Point to it instead.
- Add any of these: the full GPLv2 text, SPDX headers, new tools or tests, or CI or release automation.
- Change the planning artifacts.
- State a legal conclusion beyond the facts above, for example whether the CYW43 terms and GPLv2 can be met together.
- Publish, attach or commit any firmware binary.

</intent-contract>

## Code Map

- `LICENSE` -- the bare MIT License, 21 lines, `Copyright (c) 2026 Georgios Nikitas`. `gh repo view --json licenseInfo` reports `mit`.
- `README.md`
  - **`## License`** (:1117–1121) is the last section: three lines that say firmware binaries are GPLv2-encumbered.
  - **`### Configuration`** (:419) gives the anchor `#configuration`. It already says "Never commit or share `config.local`, generated headers or credential-bearing binaries" (:432–433), and that the build generates `picoloco_config.h` inside `build/<preset>/generated/`.
- `third_party/mongoose/README.md` -- PicoLoco's own note on the vendored copy, not upstream's README. It holds the license sentence, the do-not-edit rule, tag `7.24`, the source URL, and the SHA-256 table for `mongoose.c`, `mongoose.h` and `LICENSE`. Nothing reads it.
- `third_party/mongoose/LICENSE` (read only) -- Cesanta's notice: © 2004–2013 Sergey Lyubka and © 2013–2026 Cesanta Software Limited, GPLv2 or commercial (<https://mongoose.ws/licensing/>).
  - `mongoose.c:1–18` and `mongoose.h:1–18` repeat it, with © 2013–2025 and `SPDX-License-Identifier: GPL-2.0-only or commercial`.
  - All three files match the table today.
- `pico_sdk_import.cmake` (read only) -- byte-identical to the SDK's `external/pico_sdk_import.cmake`. It carries Raspberry Pi's BSD-3-Clause notice (:6 on).
- `certs/roots.pem` (read only) -- the DigiCert Global Root G2 and Starfield Root CA G2 certificates, with PicoLoco's comments.
- `~/.pico-sdk/sdk/2.3.1` (read only, outside the repository):
  - `LICENSE.TXT`: BSD-3-Clause, Raspberry Pi.
  - `lib/cyw43-driver/LICENSE.RP`: use "solely with the Licensor's microcontroller chip (RP2040) or any other semiconductor device produced by the Licensor".
  - `lib/cyw43-driver/LICENSE`: non-commercial use only.
  - `lib/tinyusb/LICENSE`: MIT.

  The firmware links `pico_cyw43_driver`, `pico_cyw43_arch_none` and `pico_rand` (AD-1), and USB stdio (`CMakeLists.txt:176`).
- `.gitignore` -- ignores `build/` and `config.local` (AD-6), but not a firmware binary copied out of `build/`. Today no tracked file is ignored (`git ls-files -ci --exclude-standard` prints nothing), and none ends in `.uf2`, `.elf`, `.bin` or `.hex`.
- `docs/planning-artifacts/architecture/architecture-picoloco-2026-11-29/ARCHITECTURE-SPINE.md` (read only):
  - :56 (AD-1): "The firmware is GPLv2-encumbered: the repository's `LICENSE`/`README` must say so before the first release."
  - :227: "Firmware binaries embed secrets and are never published."
- `docs/implementation-artifacts/sprint-status.yaml` -- `1-16-resolve-firmware-licensing-before-release: backlog` and `epic-1: in-progress`. Story 1.16 is the epic's last story; every other story is `done`.
- There are no releases or tags (`gh release list`, `git tag`).

## Tasks & Acceptance

**Execution:**
- `LICENSE` -- Add the licensing statement above a separator line and the unchanged MIT text. -- Story AC1 and AC2.
- `README.md` -- Rewrite `## License`, and add `### Before a release` under it. -- Story AC1 to AC3.
- `third_party/mongoose/README.md` -- Replace the license sentence. -- Story AC2.
- `.gitignore` -- Add the firmware-binary block. -- Story AC3.
- `docs/implementation-artifacts/sprint-status.yaml` -- At finalization:
  - set `1-16-resolve-firmware-licensing-before-release` to the run's final status;
  - set `last_updated` to the current time;
  - if the final status is `done`, set `epic-1` to `done` too. Every story is done then, which is how the file defines a finished epic.

  -- Sprint tracking.

**Acceptance Criteria:**
- Given `LICENSE`, when it is read top to bottom, then:
  - its opening statement comes before the MIT text;
  - the statement limits MIT to PicoLoco's own code, names the three kinds of third-party files, calls the firmware GPLv2-encumbered with the GPLv2 link, and places Mongoose's notice outside the MIT License;
  - everything from `MIT License` to the end is byte-identical to the baseline `LICENSE`.
- Given README's `## License`, when it is read, then:
  - it discloses the encumbrance and the Pico SDK's own licenses;
  - it distinguishes Mongoose's notice from PicoLoco's MIT statement;
  - its `### Before a release` lists the three conditions, and their commands and links work.
- Given the vendored Mongoose files, when they are hashed and diffed against the baseline, then they match the table and are unchanged.
- Given files named `picoloco.uf2`, `.elf`, `.bin` and `.hex` in the repository root, when `git check-ignore -v` runs, then the new rule matches each. No tracked file becomes ignored, and `config.local.example` stays unignored.
- Given the finished tree, when the release gate's commands run, then the hashes match and the `git ls-files` check prints nothing.

## Spec Change Log

## Review Triage Log

### 2026-12-07 — Review pass
- verdicts: 38 findings — high 0, medium 1, low 29, false 8, maybe-false 0
- findings:
  - `low` `patch` Blind Hunter 1: `mongoose.c` bundles MIT code (BearSSL, P256-Cortex-M4) whose notices the disclosure never mentions, and "repeated at the top" isn't exact.
    - **Verified:** the MIT notices are at `mongoose.c:23469`, `:26025`, `:28290` and `:29134`, and the Release ELF holds 15 `br_i31` and 45 `P256_` symbols.
    - **Fixed (G1, firmware contents):** README lists both, under MIT, "with their notices inside `mongoose.c`". LICENSE's pointer names "the MIT-licensed code that Mongoose bundles for its TLS".
    - **Left as is:** "repeated". The headers restate the same holders and grant, and differ only in the year range and the URL's form.
  - `low` `patch` Blind Hunter 2: the SDK parts leave out TinyUSB and the binary-only CYW43439 firmware.
    - **Verified:** the image has 26 `tud_` symbols, and `w43439A0_7_95_49_00_combined` takes 225,240 bytes of it.
    - **Fixed (G1):** README lists TinyUSB under MIT (`lib/tinyusb/LICENSE`), and the Wi-Fi chip's firmware, "which the SDK supplies only in binary form".
  - `low` `patch` Blind Hunter 3: LICENSE points to README for the toolchain's libraries, but README never names them.
    - **Verified:** the map pulls 92 members from newlib's `libg.a` and 5 from `libgcc.a`. It pulls none from `libstdc++`, so the finding's `libstdc++` claim is false.
    - **Fixed (G1):** README names newlib's C library, under its own licenses, and libgcc, under the GPLv3 with the GCC Runtime Library Exception. LICENSE says that README "lists them".
  - `false` `reject` Blind Hunter 4: "every firmware binary" implies that host test binaries, which compile `mongoose.c`, are MIT-only.
    - **Refuted:** README's first paragraph limits MIT to PicoLoco's own code and says it doesn't cover Mongoose. Nothing presents a binary that contains Mongoose as MIT-only.
    - Host test binaries are build outputs that are never distributed.
  - `low` `patch` Blind Hunter 5: the GPLv2 duties leave out giving recipients a copy of the license, and the repository holds no GPLv2 text.
    - **Verified:** GPLv2 §1 requires the copy, and `git grep "GNU GENERAL PUBLIC LICENSE"` finds nothing.
    - **Fixed (G2):** the duties now start with "give recipients a copy of the GPLv2".
    - The missing text predates this story, and is deferred under Edge Case Hunter 13.
  - `low` `patch` Blind Hunter 6: README gives only the use limit of `LICENSE.RP`, and "must meet all of these licenses together" implies that this is possible.
    - **Verified:** `LICENSE.RP` condition 1 limits both use and redistribution.
    - **Fixed (G3):** README says "allows its use and redistribution only with Raspberry Pi chips", and "PicoLoco has not determined whether that is possible". It draws no legal conclusion.
  - `low` `patch` Blind Hunter 7: neither file warns that a provisioned firmware, or a Pico that ran one, carries credentials.
    - **Verified:** the License section described distributing binaries and flashed Picos without that warning, which lived only in Configuration.
    - **Fixed (G4):** README adds that such a firmware holds the credentials, and so does such a Pico until its flash is erased, so neither may be shared. LICENSE stays a license file.
  - `low` `patch` Blind Hunter 8: the gate checks the index, not the tagged commit or the published history, and gives no remedy for a hit.
    - **Verified:** `git ls-files` reads the index, but GitHub archives the tag and the public repository serves every commit.
    - **Fixed (G5):** the gate runs on a clean checkout of the commit you will tag. It adds `git log --all --name-only --format= | grep -iE …`, which prints nothing today. It says to change the Wi-Fi password and remove the app's Spotify access before running `tools/auth_helper.py` again.
  - `low` `patch` Blind Hunter 9: nothing checks that nothing is attached to the release.
    - **Verified.**
    - **Fixed (G6):** `gh release view TAG --json assets --jq '.assets[].name'` must print nothing once the release is drafted.
  - `low` `patch` Blind Hunter 10: the name-based guards miss `picoloco_config.h` in `.gitignore`, other names for a credentials file, and uppercase names.
    - **Verified.**
    - **Fixed (G7):** `.gitignore` ignores `picoloco_config.h`, and the gate's greps use `-iE`.
    - Other names for a credentials file stay uncovered: see Edge Case Hunter 4.
  - `low` `reject` Blind Hunter 11: gate item 2 compares the repository with itself, and nothing ties "Mongoose 7.24" to `MG_VERSION`.
    - **Real only after** a deliberate edit of a vendored file and its table row together, which the do-not-edit rule forbids, or an upgrade, which must update the pinned-stack docs anyway.
    - **Not fixed:** the fixes add a network comparison or a version check.
  - `low` `reject` Blind Hunter 12: nothing checks that `pico_sdk_import.cmake` stays an unmodified copy of the SDK's file.
    - It is byte-identical to SDK 2.3.1's `external/pico_sdk_import.cmake` today, and nobody edits SDK boilerplate in everyday work.
    - **Not fixed:** a `cmp` step needs a path outside the repository.
  - `low` `patch` Blind Hunter 13: the CA roots' terms are never named, and the firmware-contents list leaves out the roots, although they are compiled in.
    - **Verified:** they are compiled in through `generated_certs/picoloco_roots.h`.
    - **Fixed (G1):** README lists "the two CA root certificates in `certs/roots.pem`, as DigiCert and Starfield publish them (each block's `# Source:` line says where)". LICENSE's pointer includes them.
  - `false` `reject` Blind Hunter 14: "PicoLoco's own code" leaves the docs, web assets and mockups ambiguous, and excluding `third_party/mongoose/` also catches PicoLoco's README there.
    - **Refuted:** the MIT text itself defines the Software as including "associated documentation files".
    - The statement excludes only "files that come from other projects". PicoLoco's own docs, assets and vendoring note are not such files.
  - `low` `reject` Edge Case Hunter 1: `git ls-files` C-quotes non-ASCII names, so the pattern misses them.
    - **Real only** for firmware or config files with non-ASCII or quote characters in their names, which nothing produces.
    - **Not fixed:** a NUL-delimited pipeline adds complexity.
  - `low` `patch` Edge Case Hunter 2: the gate's grep is case-sensitive, so `PICOLOCO.UF2` or `Config.local` gets through.
    - **Verified.**
    - **Fixed (G7):** both name checks use `grep -iE`.
  - `low` `reject` Edge Case Hunter 3: a renamed or archived firmware (`fw.uf2.old`, `.zip`, `.img`) escapes the extension match.
    - Unlikely in everyday use.
    - **Not fixed:** spotting binaries by their content is a new guard.
  - `low` `reject` Edge Case Hunter 4: credentials under another name (`--output x`, `config.local.orig`, a copied header) escape the gate.
    - Unlikely in the repository root: the README sends `--output` elsewhere, and `config.local` and `build/` are ignored.
    - **Not fixed:** a content scan is a new guard whose exclusions need tuning.
  - `low` `patch` Edge Case Hunter 5: the gate can run on a checkout that differs from the tagged commit.
    - **Verified;** the same root cause as Blind Hunter 8.
    - **Fixed (G5):** the gate runs "on a clean checkout of the commit you will tag: `git status --porcelain` prints nothing", which also ties the hash check to that commit.
  - `low` `patch` Edge Case Hunter 6: no command checks the release's attached files.
    - The same root cause as Blind Hunter 9.
    - **Fixed (G6).**
  - `false` `reject` Edge Case Hunter 7: a CRLF checkout, or a missing `shasum`, changes the hashes.
    - **Refuted:** the gate then fails loudly; it never passes wrongly.
    - The documented setup (macOS and the Pico extension) has `shasum` and checks files out with LF, and nothing rewrites the table.
  - `low` `reject` Edge Case Hunter 8: editing a Mongoose file and its table row together passes item 2.
    - The same root cause as Blind Hunter 11, and rejected with it.
  - `low` `patch` Edge Case Hunter 9: a build directory outside `build/` leaves `generated/picoloco_config.h` unignored.
    - **Verified:** the generator writes it under the build directory.
    - **Fixed (G7):** `.gitignore` ignores `picoloco_config.h`, and `git check-ignore -v out/generated/picoloco_config.h` matches.
  - `low` `reject` Edge Case Hunter 10: on Linux, `*.uf2` misses `PICOLOCO.UF2`.
    - The build writes lowercase names, and macOS clones already ignore case. Nobody renames the firmware to uppercase.
    - **Not fixed:** bracket globs add complexity.
  - `low` `reject` Edge Case Hunter 11: `*.bin` and `*.hex` would silently swallow a future binary test fixture.
    - No such fixture exists, and `git add <path>` warns about an ignored path.
    - **Not fixed:** carving out exceptions for fixtures that don't exist adds rules.
  - `low` `patch` Edge Case Hunter 12: the conflict between CYW43's field-of-use limit and GPLv2 §6 isn't flagged.
    - The same root cause as Blind Hunter 6.
    - **Fixed (G3),** without a legal conclusion.
  - `medium` `defer` Edge Case Hunter 13: a source release redistributes Mongoose's GPLv2 source with no copy of the GPLv2.
    - **Verified:** there is no GPLv2 text anywhere in the repository. GPLv2 §1 requires one with every copy, and the FSF says a URL is not enough.
    - **Pre-existing:** the public repository has distributed Mongoose this way since story 1.1 (1530dda), and this change neither causes nor widens it.
    - **Deferred:** added to `deferred`.
  - `low` `reject` Verification Gap 1: no automated check covers the firmware-binary ignore rules. Its filed disposition was `defer`.
    - Pre-verified. It is not pre-existing, so `defer` doesn't apply.
    - A regression needs someone to delete or negate the rules.
    - **Not fixed:** the fix is a new git test harness, which story 1.1's triage also declined for `config.local`.
  - `low` `patch` Intent Alignment 1: the vendored README still calls the root file "the repository's MIT `LICENSE`".
    - **Verified.**
    - **Fixed (G8):** it now reads "The MIT License in the repository's `LICENSE` does not cover these files."
  - `low` `patch` Intent Alignment 2: no command checks a release's attached files.
    - The same root cause as Blind Hunter 9.
    - **Fixed (G6).**
  - `false` `reject` Intent Alignment 3: the gate is a README subsection that is tied to no tag or tracker, and item 1 has no command.
    - **Refuted:** story AC3 puts the gate in the project documentation ("When project documentation is reviewed for this gate"), and no release tooling exists to tie it to.
    - Item 1 is met by reading two files.
  - `low` `reject` Intent Alignment 4: the ignore rules catch `.bin`, `.hex` and `.elf` files that aren't firmware, `git add -f` gets past them, they reach neither attachments nor history, and the scope widens to all firmware binaries.
    - Its real part is Edge Case Hunter 11's point, rejected there. `-f` is an explicit override.
    - Attachments and history are fixed under G6 and G5.
    - The wider scope follows the architecture: "Firmware binaries embed secrets and are never published."
  - `false` `reject` Intent Alignment 5: nothing checks the license GitHub detects, which still says MIT.
    - **Refuted:** the badge reflects the pushed `LICENSE`.
    - Using an approximation of Licensee's matcher, the new file's word-set similarity to the MIT template is 62.8% (the baseline's is 100%), far below its 98% threshold. So GitHub stops reporting MIT once the commit is pushed.
  - `false` `reject` Intent Alignment 6: the diff goes beyond Mongoose, to the SDK, CYW43, the toolchain, `pico_sdk_import.cmake` and the roots.
    - **Refuted:** the auditor confirmed that each claim matches the files.
    - Describing every license, without a combined conclusion, is what keeps MIT from reading as the firmware's sole license.
  - `low` `patch` Intent Alignment 7: "Before a release" reads as the whole checklist, but the epic also needs live and endurance/watchdog evidence.
    - **Verified:** `epic-1-context.md` says "Release requires integrated live, endurance/watchdog and licensing evidence".
    - **Fixed (G9):** one sentence after the list requires every on-device check in `docs/verification/pico-resource-budgets.md` to have been performed on a Pico 2 W and to have passed.
  - `false` `reject` Intent Alignment 8: the automated checks test bytes and names, not meaning, detection, attachments, history or readiness.
    - **Refuted:** meaning is the spec's manual read, done at step 3 and again in this pass.
    - Detection is settled under Intent Alignment 5, and attachments and history are fixed under G6 and G5.
  - `false` `reject` Intent Alignment 9: the sprint-status update isn't in the diff.
    - **Refuted:** the spec's task makes that update at finalization, which this run does.
  - `low` `patch` Intent Alignment 10: the gate covers tracked files only, not history or the release's attached files.
    - The same root cause as Blind Hunters 8 and 9.
    - **Fixed:** G6 for the attached files and G5 for history.

## Design Notes

**Why MIT stays.**
- Story AC2 asks to tell Mongoose's notice apart from "PicoLoco's own project license statement", and story AC1 asks that MIT not be presented as the firmware's *sole* license. Both assume MIT remains for PicoLoco's code.
- MIT code can be combined with GPLv2 code. GPLv2 governs the combination, which is the firmware, not PicoLoco's own sources.

**Why point to Mongoose's notice instead of copying it.** A copy can drift: `LICENSE` already says 2013–2026, while the headers say 2013–2025.

**Why the CYW43 driver is mentioned.** The firmware statically links it under `LICENSE.RP`. A disclosure that named only MIT and GPLv2 would read as the whole picture. The README states each license's terms and leaves the legal conclusion to the distributor.

**Why the release is source only.**
- The architecture never publishes firmware binaries.
- GitHub's source archives contain only tracked files. `build/`, `config.local` and the binary extensions are ignored, so the archives hold no credentials as long as nothing else is attached.

**GitHub's license detection.** Once `LICENSE` holds more than the MIT text, GitHub stops reporting plain MIT. That's accurate: neither the repository nor its firmware is MIT-only.

The opening of `LICENSE`, as a shape to follow (plain text, wrapped at 79 columns like the MIT text):

```text
PicoLoco licensing

The MIT License below covers PicoLoco's own code. It does not cover files
that come from other projects, which keep their own terms: Mongoose in
third_party/mongoose/, pico_sdk_import.cmake (an unmodified copy of the
Raspberry Pi Pico SDK's file, under the BSD-3-Clause notice it carries) and
the CA root certificates in certs/roots.pem.
```

## Verification

**Commands:**
- `git show c5f136d4fbc5bee966944ba35ce13015ed17935a:LICENSE | diff - <(sed -n '/^MIT License$/,$p' LICENSE)` -- expected: no output.
- `shasum -a 256 third_party/mongoose/mongoose.c third_party/mongoose/mongoose.h third_party/mongoose/LICENSE` -- expected: the table's three values.
- `git diff --exit-code c5f136d4fbc5bee966944ba35ce13015ed17935a -- third_party/mongoose/mongoose.c third_party/mongoose/mongoose.h third_party/mongoose/LICENSE` -- expected: exit 0.
- `git check-ignore -v picoloco.uf2 picoloco.elf picoloco.bin picoloco.hex` -- expected: each line names the new `.gitignore` rule.
- `git check-ignore config.local.example; git ls-files -ci --exclude-standard` -- expected: no output, and the first exits 1.
- `git ls-files | grep -E '\.(uf2|elf|bin|hex)$|(^|/)(config\.local|picoloco_config\.h)$'` -- expected: no output.
- `grep -nE '^### (Configuration|Before a release)$' README.md` -- expected: both headings exist, so the links resolve.

**Manual checks:**
- Read `LICENSE` and README's `## License` as a newcomer would. MIT must never appear to be the firmware's only license, and Mongoose's notice must read as Cesanta's, not PicoLoco's.

## Auto Run Result

### Summary

Story 1.16 makes the release materials disclose the firmware's GPLv2 encumbrance, and adds a release gate.

- **`LICENSE`** now opens with a PicoLoco licensing statement. The MIT text below it is byte-identical. The statement says:
  - MIT covers PicoLoco's own code, but not the files that come from other projects: Mongoose, `pico_sdk_import.cmake` and the CA roots.
  - The firmware links Mongoose 7.24, which is GPL-2.0-only or commercial, so every firmware binary, and every Pico flashed with one, is **GPLv2-encumbered**.
  - Mongoose's own notice is `third_party/mongoose/LICENSE` and the comment at the top of its two source files. It isn't part of PicoLoco's MIT notice.
- **README's `## License`** says the same, and lists the other parts of a firmware binary with their licenses:
  - the MIT code that Mongoose bundles for its TLS: BearSSL, and P256-Cortex-M4;
  - the Pico SDK (BSD-3-Clause), TinyUSB (MIT), and the CYW43 Wi-Fi driver, whose license allows use and redistribution only with Raspberry Pi chips;
  - the Wi-Fi chip's firmware, which comes only as a binary;
  - newlib and libgcc;
  - the CA roots.

  It also says what GPLv2 asks of a distributor, that PicoLoco hasn't determined whether all of these licenses can be met together, and that a provisioned firmware, or a Pico that has run one, carries the credentials.
- **`### Before a release`** is the gate. A release isn't ready until:
  - the disclosure is present;
  - Mongoose's notices are intact, which a `shasum` against the vendoring table checks;
  - the release is source only. No commit, past or present, and no release attachment may hold a firmware binary, `config.local` or `picoloco_config.h`. Three commands check this, run on a clean checkout of the commit you will tag.

  The gate also says what to do if one of those files is found. A release also needs story 1.15's on-device checks to have passed.
- **`.gitignore`** now ignores firmware binaries and `picoloco_config.h` outside `build/` as well.
- **Sprint status:** story 1-16 is `done`, and so is `epic-1`, since this was its last story.

### Files changed

- [LICENSE](../../LICENSE): the licensing statement, above the unchanged MIT License.
- [README.md](../../README.md): `## License` rewritten, and the new `### Before a release` gate.
- [third_party/mongoose/README.md](../../third_party/mongoose/README.md): the license sentence now covers the dual license, where the notice is, and the fact that the root MIT License doesn't cover these files.
- [.gitignore](../../.gitignore): ignores `*.uf2`, `*.elf`, `*.bin`, `*.hex` and `picoloco_config.h` anywhere in the tree.
- [sprint-status.yaml](sprint-status.yaml): `1-16-resolve-firmware-licensing-before-release` and `epic-1` are `done`.
- This spec.

### Review findings

There was one review pass, with four layers and 38 findings:

| Verdict | Findings |
| --- | --- |
| medium | 1 |
| low | 29 |
| false | 8 |
| high or maybe-false | 0 |

No finding was an intent gap or a bad spec.

**Patched:** 9 entries (19 findings), all `low`, applied directly because the implementation subagent had run in sync mode and couldn't be re-engaged.
- **G1. Firmware contents.** BearSSL and P256-Cortex-M4 inside `mongoose.c`, TinyUSB, the binary-only Wi-Fi firmware, newlib and libgcc, and the CA roots are now listed. LICENSE's pointer is updated to match.
- **G2.** The GPLv2 duties include giving recipients a copy of the GPLv2.
- **G3.** The CYW43 license limits use *and* redistribution, and PicoLoco hasn't determined whether all of these licenses can be met together.
- **G4.** A provisioned firmware, or a Pico that has run one, carries the credentials and may not be shared.
- **G5.** The gate runs on a clean checkout of the commit you will tag, also scans every commit (`git log --all`), and says how to rotate exposed credentials.
- **G6.** `gh release view TAG` checks the release's attached files.
- **G7.** The gate's greps use `-iE`, and `.gitignore` ignores `picoloco_config.h`.
- **G8.** The vendored README no longer calls the root file "MIT LICENSE".
- **G9.** The gate adds the epic's on-device evidence as a further release requirement.

**Deferred:** 1, medium, in frontmatter. The repository has distributed Mongoose's GPLv2 source with no copy of the GPLv2 since story 1.1.

**Rejected:** 18.
- **False:** 8.
  - Host test binaries aren't presented as MIT-only (Blind Hunter 4).
  - MIT's "Software" already includes documentation (Blind Hunter 14).
  - A CRLF checkout fails the hash check loudly (Edge Case Hunter 7).
  - The gate is meant to live in documentation (Intent Alignment 3).
  - GitHub will stop detecting MIT: the new `LICENSE` is 62.8% similar to the MIT template, below Licensee's 98% threshold (Intent Alignment 5).
  - The broader license list matches the files (Intent Alignment 6).
  - The manual read covers meaning (Intent Alignment 8).
  - The sprint status is updated at finalization (Intent Alignment 9).
- **Low, unlikely, and only fixable with a new guard or more complexity:** 10.
  - The vendoring hash table checks itself, and the "7.24" literal can go stale (Blind Hunter 11, Edge Case Hunter 8).
  - Nothing checks that `pico_sdk_import.cmake` stays an unmodified copy (Blind Hunter 12).
  - Non-ASCII names are C-quoted (Edge Case Hunter 1).
  - Renamed or archived firmware escapes the match (Edge Case Hunter 3).
  - Credentials under other file names escape it (Edge Case Hunter 4).
  - The ignore rules are case-sensitive on Linux (Edge Case Hunter 10).
  - A future `.bin` fixture would be swallowed (Edge Case Hunter 11, Intent Alignment 4).
  - No automated test covers the ignore rules (Verification Gap 1).

The triage log has every row with its evidence.

### Follow-up review recommendation

`false`. This was the first pass, and it patched no `high` or `medium` entry: 0 high, 0 medium and 9 low.

### Verification

- `git show c5f136d…:LICENSE | diff - <(sed -n '/^MIT License$/,$p' LICENSE)` prints nothing, so the MIT text is unchanged.
- The three vendored Mongoose files match the SHA-256 table, and `git diff --exit-code` against the baseline exits 0.
- `git check-ignore -v` matches `picoloco.uf2`, `.elf`, `.bin`, `.hex` and `out/generated/picoloco_config.h` to the new rules. `config.local.example` isn't ignored (exit 1), and `git ls-files -ci --exclude-standard` prints nothing.
- Of the gate's commands, `git ls-files | grep -iE …` and `git log --all --name-only --format= | grep -iE …` print nothing. `gh release list` shows no releases yet, so the attachments check has nothing to run against.
- The headings `### Configuration`, `### Spotify access` and `### Before a release` exist, and every new link resolves. `pandoc` renders the License section's bullet list and numbered list, with the code blocks inside the list.
- The new `LICENSE` scores 62.8% Dice similarity to the MIT template (the baseline scores 100%), below Licensee's 98% threshold.
- No build or test suite was run: the change is documentation and `.gitignore`, and no test reads these files.

### Residual risks

- **No GPLv2 text** is in the repository yet. This is the deferred item. Vendoring it before the first release closes the gap.
  - **Resolved afterwards, at the maintainer's request:**
    - `LICENSES/GPL-2.0-only.txt` now holds the verbatim text from <https://www.gnu.org/licenses/old-licenses/gpl-2.0.txt>. Its SHA-256 is `edaef632cbb643e4e7a221717a6c441a4c1a7c918e6e4d56debc3d8739b233f6`.
    - `LICENSE`, README's License section and the vendored README point to it.
    - Item 2 of the release gate checks its hash.
- **Combined licenses.** Nobody has determined whether GPLv2, the CYW43 driver's Raspberry-Pi-only terms and the binary-only Wi-Fi firmware can be met together in one distributed binary. The README says so. PicoLoco never publishes firmware, so this matters only to someone who distributes one, including as a flashed Pico.
- **GitHub's license label** changes only after a push, and this run doesn't push.
- **Manual gate.** The gate is a manual checklist, and no automated test covers the new ignore rules.
- **The first release is still blocked.** It now also needs story 1.15's on-device checks, which no Pico 2 W has run yet.

### Blocking condition (resolved)

Status: blocked
Blocking condition: finalization left repository dirty

- **What happened.** Everything was implemented, reviewed, patched and verified. Every changed file is staged, but the commit could not be written.
- **Why.** Git signs commits with an SSH key through 1Password (`gpg.ssh.program` is `op-ssh-sign`), and every earlier commit here is signed. Twice, `git commit` failed with `error: 1Password: failed to fill whole buffer` and `fatal: failed to write commit object`. The signing approval wasn't available to this unattended run, and the run didn't bypass signing.
- **How to finish.**
  1. In this spec's frontmatter, set `status: 'done'`.
  2. In `sprint-status.yaml`, set `1-16-resolve-firmware-licensing-before-release` and `epic-1` to `done`. Story 1.16 is the epic's last story.
  3. Unlock 1Password, then run `git add .gitignore LICENSE README.md third_party/mongoose/README.md docs/implementation-artifacts/sprint-status.yaml docs/implementation-artifacts/spec-1-16-resolve-firmware-licensing-before-release.md`. Then run `git commit`, approve the signing prompt, and use the subject `docs: resolve firmware licensing before release (story 1.16)`. Don't push until you've reviewed the commit.
- **Resolved.** On 2026-12-07 the maintainer asked for the finishing steps above. They landed in one commit, signed after the maintainer approved the 1Password prompt.
