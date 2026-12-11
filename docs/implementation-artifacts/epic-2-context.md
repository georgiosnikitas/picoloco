# Epic 2 Context: Build, release and maintain PicoLoco

<!-- Compiled from planning artifacts. Edit freely. Regenerate with compile-epic-context if planning docs change. -->

## Goal

Make PicoLoco straightforward to build, flash, release and understand: provide a reliable one-command USB deployment path, gate and publish source-only releases automatically, keep code and secret scanning clear, and make the README a concise entry point. The console installation request remains deferred until George chooses an approach.

## Stories

- Story 2.1: Build and flash the Pico with one command
- Story 2.2: Gate and publish releases from tags
- Story 2.3: Keep code scanning at zero findings
- Story 2.4: Make the README a short front door
- Story 2.5: Decide how the console can be installed on devices (deferred)

## Requirements & Constraints

- Deployment must configure/build the appropriate firmware preset and flash a connected Pico 2 W; a failed build or missing UF2/tool must stop safely with a useful error. Support Debug builds and flashing the last build without rebuilding.
- A `v*` tag must pass host tests, unprovisioned Release and Debug firmware builds, all existing post-build budget/layering/dependency gates, notice checksums, and checks that prohibited generated or secret-bearing files are not committed. The release job must also wait for the `security-and-quality` CodeQL scan of that tag. Only then publish a GitHub release with generated notes and no attachments. Manual runs check without publishing.
- Keep CodeQL and secret scanning at zero open findings on the default branch. Run CodeQL's `security-and-quality` suite for C/C++, JavaScript/TypeScript, and Python on all PRs, `main`, and release tags; fail CI on any SARIF result and upload SARIF when the workflow has write permission. Fork PRs are still scanned and fail on findings but cannot upload SARIF with GitHub's read-only token. Verify repository-level secret scanning in GitHub. Fix findings in code without weakening test coverage; new scripts and workflows must add none.
- README should briefly explain the project, hardware/features, provisioning/build/flash/test/release paths, documentation links and license. Put detailed operating instructions in `docs/reference.md`; keep requirements and architecture decisions in planning documents.
- Never commit or publish firmware binaries, `config.local`, or generated configuration headers. CI builds must work without provisioned secrets.

## Technical Decisions

- Use `python3 tools/flash.py` for deployment, the `pico2_w` preset by default and `pico2_w_debug` for `--debug`; use `picotool load -x` and allow `-f` reboot into BOOTSEL. `--no-build` flashes the existing UF2. The expected SDK location is `~/.pico-sdk`.
- The existing CMake presets are `host`, `pico2_w`, and `pico2_w_debug`. Preserve current CI build gates and build firmware with empty configuration so it boots unprovisioned.
- Tag releases only after the complete gate succeeds. Use least-privilege workflow permissions and third-party actions pinned to commit SHAs; do not upload firmware artifacts. Release notes are generated, releases contain no attached files, and the workflow must fail if attachments exist. `workflow_dispatch` never publishes.
- Existing release checks also depend on Story 1.16's notice/credential safeguards and the established build-budget checks; do not relax these to make the workflow pass.

## UX & Interaction Patterns

- Deployment should replace extension-UI steps and manual BOOTSEL entry when PicoLoco is already running. README quick-start instructions should lead newcomers through provisioning, building, flashing, testing and release guidance, with links for detail.
- Story 2.5 is a decision, not an implementation commitment. Options are home-screen-lite, a full PWA, or bookmarks only. Plain-HTTP LAN hosting does not provide the trusted HTTPS context required for installation; service-worker/offline behavior is a separate choice. Extra manifest/icon requests also consume the Pico's six-connection capacity. Once George chooses, record the decision in UX-DR29 and EXPERIENCE.md, recheck page-load requests against the connection cap with a two-browser reload test, and align console tests.

## Cross-Story Dependencies

- Story 2.2 relies on Story 1.16's release/credential protections and existing build gates.
- Story 2.5 is blocked pending George's option choice; afterward its UX records, request-cap verification and console tests must agree.
