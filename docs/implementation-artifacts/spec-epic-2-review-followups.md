---
title: 'Close accepted Epic 2 review findings'
type: 'feature'
created: '2026-12-11'
status: 'done'
route: 'dispatch'
review_loop_iteration: 0
baseline_commit: '57d8fc0042287f313a04408425691a40dc7af5b4'
context:
  - '{project-root}/docs/implementation-artifacts/epic-2-context.md'
---

<frozen-after-approval reason="human-owned intent — do not modify unless human renegotiates">

## Intent

**Problem:** The current Epic 2 work covers one-command flashing, tag-triggered releases, zero code-scanning findings, a shorter README, and installability planning, but review found gaps in release integrity, deployment errors, test registration, and PWA acceptance.

**Approach:** Close all accepted review findings as one Epic 2 readiness pass. Preserve existing user changes, keep the PWA decision deferred, and do not alter GitHub repository settings, publish releases, or push changes.

## Boundaries & Constraints

**Always:** Preserve the existing release/build safeguards; fail safely before flashing; run browser tests in release verification; validate that the tag being published is the commit that passed the gate; document repository-level tag protection needed for a gated release.

**Never:** Attach firmware or credentials to a release; claim GitHub default-branch alerts are closed before GitHub rescans; choose or implement a PWA option without a decision; overwrite or discard existing working-tree changes; mutate remote repository settings.

## I/O & Edge-Case Matrix

| Scenario | Input / State | Expected Output / Behavior | Error Handling |
|----------|--------------|---------------------------|----------------|
| Explicit relative tool path | `--cmake` or `--picotool` supplied relative to caller's directory | Resolve once and execute the same absolute file | Report a useful non-zero failure if it cannot be launched |
| Pre-existing release or moved tag | Release exists before gate, or tag no longer identifies verified commit | Do not treat it as a successful workflow-published release | Fail with a specific diagnostic |
| Missing browser-test runtime | Node unavailable or CMake omits `web_console` | Release verification fails rather than silently skipping the suite | Identify missing runtime/test registration |

</frozen-after-approval>

## Code Map

- `tools/flash.py` — current `find_tool`, `run`, and `main` paths; normalize explicit paths and report launch-time `OSError`.
- `tests/tools/test_flash.py` — mocked command-path coverage; add relative-path and launch-failure cases.
- `tests/CMakeLists.txt` — browser suite is optional at configure time; preserve local optional behavior while requiring it in release CI.
- `.github/workflows/release.yml` — tag verification, host/Pico builds, checksums, history scan, and source-only publication.
- `.github/scripts/install-pico-toolchain.sh` — pinned toolchain installer; leave downloaded versions and checksum validation unchanged.
- `docs/reference.md` — release runbook and detailed operating notes; add tag/release ordering and repository-protection instructions.
- `README.md` — concise front door; project-layout details may move to the reference.
- `docs/planning-artifacts/prds/prd-picoloco-2026-11-29/prd.md`, `docs/planning-artifacts/epics.md` — Epic 2 acceptance criteria, CodeQL query scope, and deferred PWA language.
- `docs/implementation-artifacts/sprint-status.yaml` — existing Epic 2 story states; update only states supported by verified implementation.

## Tasks & Acceptance

**Execution:**
- [x] `tools/flash.py` and `tests/tools/test_flash.py` — resolve relative tool paths consistently and handle subprocess launch errors.
- [x] `.github/workflows/release.yml` — verify the release tag matches the tested commit, fail on releases created before the gate, scan all reachable history including merge-introduced prohibited files, and require the browser-console suite.
- [x] `docs/reference.md` — document tag-first release use and the GitHub tag ruleset/permissions required to prevent tag mutation; do not imply workflow YAML can enforce repository settings.
- [x] `.github/workflows/codeql.yml` and planning criteria — run GitHub CodeQL's supported `security-and-quality` suite for C/C++, JavaScript/TypeScript, and Python on PRs, main, and release tags; fail CI when the generated SARIF contains findings, while retaining SARIF upload for GitHub alerts.
- [x] `README.md` and `docs/reference.md` — keep the front door compact; move the project-layout table if it improves brevity without hiding the entry points.
- [x] PRD and Epic 2 story — distinguish PWA installability from optional service-worker/offline behavior; require actual install and relaunch checks after the user selects an option.
- [x] Relevant tests — cover new failure branches and release-history/tag guards without using firmware or credentials.

**Acceptance Criteria:**
- Given a relative executable path or an executable that cannot launch, when the flash helper runs, then it either uses the resolved executable or exits with a clear error before flashing.
- Given a tag-triggered release run, when the release already exists or its tag points somewhere other than the verified commit, then the workflow fails without claiming to have published a gated release.
- Given any reachable commit history, when a prohibited firmware or credential path appears, including through a merge, then the release gate detects it.
- Given Node or the browser-console test registration is absent, when release verification runs, then it fails rather than silently omitting those tests.
- Given CodeQL analyzes a pull request, the default branch, or a release tag, when the `security-and-quality` suite completes, then findings fail the check and are uploaded for GitHub alert tracking.
- Given no PWA option has been selected, when Epic 2 documentation is read, then installability remains deferred and its acceptance checks cover install/relaunch as well as connection limits.

## Implementation Notes

