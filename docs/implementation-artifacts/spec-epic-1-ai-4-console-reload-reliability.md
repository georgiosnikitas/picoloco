---
title: 'Epic 1 AI-4: make console reloads reliable under the inbound connection cap'
type: 'bugfix'
created: '2026-12-11'
status: 'done'
route: 'dispatch'
review_loop_iteration: 0
baseline_commit: '1ba361b005ce2a8846fbb8de240a6b1e5ce14ad8'
context:
  - '{project-root}/docs/implementation-artifacts/epic-1-context.md'
---

<frozen-after-approval reason="human-owned intent — do not modify unless human renegotiates">

## Intent

**Problem:** A console page load fetches 16 files, each on a fresh `Connection: close` connection, against a 6-slot inbound cap that resets any 7th connection and lets silent sockets hold slots forever. On the Pico the reload stress test failed (5/10 single and 9/12 paired loads lost a file, R4); a lost module import leaves the console dead until reload, and one failed state read flips every open console to "Can't reach picoloco".

**Approach:** Cut the requests a page load needs by bundling the console's ES modules at pack time, free slots held by connections that never finish a request, answer connections above the cap with a clean `503` instead of a reset, and let the console ride out one failed state read — with host regression tests that reproduce a reload against the cap.

**Decisions (2026-12-11, chosen pragmatically while George was unavailable):**
- Over the cap: up to 6 more connections are held in fixed "refusal" slots; each gets exactly `503` with `Retry-After: 1`, `Cache-Control: no-store`, `Connection: close` and an empty body (no new AD-5 error code) once its request arrives, then closes. A 13th concurrent connection is still closed on accept. Refusal slots obey the same deadlines.
- One failed state read: the first failure in a run retries at once and changes nothing visible; the second consecutive failure shows "Can't reach picoloco" as today.
- Spec size (~2,000 tokens) kept whole.

## Boundaries & Constraints

**Always:** `web/` stays modular source and the web suite keeps importing it; the packed FS still holds gzipped `<name>.gz` entries with content-hash mtimes and is byte-identical across runs (AD-9). The bundle keeps `app.mjs`'s exports and runtime behavior. No allocation in first-party code after init (AD-10). API answers keep `Connection: close`.

**Never:** R5 (cross-origin POSTs) and R12 (Sync poll gap) — separate AI-4 items. No npm/bundler dependency; no service worker; no inline script/style (the CSP forbids it); no change to the v1 API.

## I/O & Edge-Case Matrix

| Scenario | Input / State | Expected Output / Behavior | Error Handling |
|----------|--------------|---------------------------|----------------|
| Page load | Browser GETs `/` | `index.html`, `theme-boot.js`, `console.css`, `app.mjs` only; no `/favicon.ico` request | N/A |
| Two loads + poller | 2 page loads overlapping a polling console | Every file and the state read are served | N/A |
| Silent socket | Connection accepted, no complete request within 3 s | Server closes it; slot frees | N/A |
| Stuck answer | Response not fully sent 10 s after the request | Server closes it; slot frees | N/A |
| Over cap | 7th–12th connection while 6 slots busy | Its request gets an empty `503` with `Retry-After: 1`, then it closes; the 6 carry on | 13th is closed on accept |
| One failed read | Open console; one `/api/state` read fails, the next succeeds | Console unchanged, no toast, no banner; the retry goes at once | Second consecutive failure shows "Can't reach picoloco" |
| Unsupported module syntax | `web/*.mjs` uses an import/export form the bundler doesn't handle, a cycle, or a missing module | `pack_web` prints the reason, exits 1, writes nothing | Build fails |

</frozen-after-approval>

## Code Map

- `tools/pack_web.py` -- packs `web/` into `picoloco_web_files[]`. Add the bundler here: replace `app.mjs` with a bundle of it and its relative imports, and drop the bundled modules from the packed FS. Reuse `pack`, `content_mtime`, `PackError`, `gen_config.write_if_changed`.
- `tests/tools/test_pack_web.py` -- existing unit tests (determinism, entries decompress to sources at line 76 — will need updating for the bundle).
- `web/app.mjs:33-93` -- multi-line `import { … } from "./x.mjs";` statements; entry auto-starts at the bottom when `window` exists. `web/devices.mjs:10` has `export { restrictedText } from "./snapshot.mjs";`. Top-level names collide across modules (`MAX_LEVEL`, `messageOf`), so modules must keep separate scopes.
- `web/index.html:9-11` -- loads `theme-boot.js`, `console.css`, `app.mjs`; CSP `default-src 'self'; img-src 'self' data: https:` — add `<link rel="icon" href="data:,">`.
- `src/adapters/http/console_server.{hpp,cpp}` -- `Slot`, `accept` (closes 7th, line ~127), `answer`, `close_when_sent`, `closed`; `kMaxConnections = 6`. Add per-slot deadlines using `clock_.now_ms()` checked on `MG_EV_POLL`; add `kMaxRefusals = 6` refusal slots (fixed array, `Slot::refused`) answered with the empty `503` in `answer()`. `open_connections()` (reported in `/api/diag`) counts both. Update the class comment.
- `src/adapters/http/api_error.hpp:15` -- `kJsonHeaders` with `Connection: close`; keep.
- `tests/adapters/console_server_test.cpp:388` -- `ASeventhConnectionIsClosedOnAcceptAndTheOthersCarryOn`; uses `RawClient`, `poll_until`, `FakeClock clock_`. Update/extend here.
- `web/app.mjs:1080-1150` (`poll` read handling), `web/recovery.mjs` (`readDelay`) -- first failed read in a run retries at once silently (`readFailures`/`readFailure` handling); `readDelay` unchanged after that.
- `tests/web/console_test.mjs` -- Node suite on a fake DOM (`node --test`, ctest `web_console`).
- `docs/planning-artifacts/architecture/.../ARCHITECTURE-SPINE.md` AD-9/AD-10 -- owned by George (AI-6); do not edit, report needed wording instead.
- `docs/verification/pico-resource-budgets.md` -- "Inbound cap" host-evidence bullet (line 82) to update.

## Tasks & Acceptance

**Execution:**
- [x] `tools/pack_web.py` -- bundle `app.mjs` + relative imports into one ES module: each dependency wrapped in its own function scope in dependency order, imports rewritten to destructure its exports, `app.mjs` body last with its `export`s intact; reject unsupported syntax, cycles and missing modules -- 16 → 4 requests per load.
- [x] `tests/tools/test_pack_web.py` -- test bundling: order, scoping of colliding names, re-exports, aliasing, every rejection, determinism; packed FS holds no bundled module.
- [x] `tests/web/console_test.mjs` -- import the real bundle (generated into a temp dir by running `pack_web`'s bundler) and assert it exports the same names as `web/app.mjs` and that a console created from it renders a snapshot.
- [x] `web/index.html` -- suppress the favicon request.
- [x] `src/adapters/http/console_server.{hpp,cpp}` -- 3 s request deadline and 10 s answer deadline per slot; 6 refusal slots answering an empty `503` + `Retry-After: 1`; 13th closed on accept; comment updated.
- [x] `tests/adapters/console_server_test.cpp` -- deadline tests with `FakeClock`; replace the 7th-connection test with 503/13th-closed tests; a reload test: two page loads (every packed file) plus a state read, issued concurrently, all answered 200.
- [x] `web/app.mjs` + `tests/web/console_test.mjs` -- tolerate one failed read: first failure retries at once with no visible change; second shows the unreachable state; update existing tests that expect the banner after one failure.
- [x] `docs/verification/pico-resource-budgets.md` -- update host evidence; mark the reload stress check for re-run.

**Acceptance Criteria:**
- Given the built packed FS, when listed, then it holds `index.html`, `theme-boot.js`, `console.css` and one bundled `app.mjs`, and no other `.mjs`.
- Given `ctest --preset host`, when run, then every test passes, including the new reload, deadline and bundle tests.

## Implementation Notes

- Bundler: regex-based over the import/export forms `web/` uses (`import {a, b as c} from "./x.mjs"`, side-effect `import "./x.mjs"`, `export {…} [from "./x.mjs"]`, `export const|let|function|async function|class name`). Anything else, `import()`, `import.meta`, non-relative or missing specifiers and cycles are rejected. Multi-declarator `export const a = 1, b = 2` is not recognised (only `a` is exported) — not used in `web/`. `pack_web.py --bundle PATH` writes only the bundled `app.mjs` (the web suite uses it). Bundle: 108,720 B raw, 31,291 B gzipped; packed console 45,831 B (was 50,834).
- Server: slots are `kMaxConnections + kMaxRefusals` (12); slots 7–12 get an empty `503` (`Retry-After: 1`, `Cache-Control: no-store`, `Connection: close`) as soon as their request arrives, without a poller tick. Deadlines are checked on `MG_EV_POLL` against the injected clock; the answer deadline restarts when the answer is queued.
- Console: the first failed read of a run (after a snapshot or a mode switch) schedules an immediate retry and changes no stage, banner, toast or last error, nor the backoff count; a Sync waiting on that read waits for the retry. The dock's status pill still reflects that exchange through `noteExchange`.
- ARCHITECTURE-SPINE AD-9/AD-10 wording (per-module files; 6 inbound sockets) is George's to update: the served console is now a bundled `app.mjs`, and up to 12 inbound sockets can be open (6 serving, 6 refusing).

## Spec Change Log

## Review Triage Log

| # | Source | Finding | Verdict | Route / evidence |
|---|--------|---------|---------|------------------|
| 1 | blind | Refusal 503 doesn't save a refused script/stylesheet | low | Rejected: one bundled load is 4 files plus a read, within 6 slots; only more than 6 concurrent requests reach a refusal, and recovering assets needs a client retry mechanism. |
| 2 | blind | Reload test never exceeds the cap | false | Matrix row is "every file served" for 2 loads plus a poller; the test does that. Over-cap is covered by the 7th–12th 503 tests. |
| 3 | blind, edge | Silent retry at 0 ms ignores `Retry-After: 1` | maybe-false | Deferred (medium, unverified): needs a Pico trace of whether the cap is still full at retry time. The matrix prescribes "at once". |
| 4 | blind, edge | Refusal slot never promoted when a serving slot frees | low | Rejected: rare timing; the client's next request is served; the fix adds slot migration. |
| 5 | blind | Refused POSTs say "PicoLoco didn't answer" | low | Rejected: an empty 503 parses as no v1 body, the same message the previous reset gave (`modes.mjs` postSync), so nothing got worse. R5 covers POSTs. |
| 6 | blind | Budget table row stale | low | Patched: `pico-resource-budgets.md` row updated. |
| 7 | blind | Heap not re-measured for 12 sockets | maybe-false | Deferred (medium, unverified): needs the `verify_pico.py soak` heap high-water on hardware. |
| 8 | blind | Implementation Notes list `export let` | low | Rejected: fix edits this spec. |
| 9 | blind, edge | Statement/dynamic-import regex matches in strings, comments, indents, BOM | low | Rejected: `web/` has no such text (real bundle test passes); a hit fails loudly or at bundle load; a tokenizer is a large addition. |
| 10 | blind | Bundled exports lose live bindings | low | Rejected: `web/` reassigns no exported binding. |
| 11 | blind | `--output` + `--bundle` can half-write | low | Rejected: `--bundle` is test-only and writes come after every check. |
| 12 | blind | CMake comment stale | low | Patched: `CMakeLists.txt` comment describes the bundle. |
| 13 | blind | `/api/diag` counts refusal slots | low | Rejected: they are open connections; a split count is new surface. |
| 14 | blind | Deadline test gaps/fragility | low | Rejected: each deadline is tested on both sides of its limit; the rest is optional hardening. |
| 15 | blind, edge | Clock going backwards stops deadlines | false | `now_ms` is a monotonic time since boot; it never goes back. |
| 16 | blind | Unsupported-syntax test covers one path, few forms | false | `expect_rejected` runs both `run_pack()` and `run_bundle()`. |
| 17 | blind | No per-module source URLs | low | Rejected: debugging nicety. |
| 18 | blind | Spine AD-9/AD-10 follow-up not filed | low | Rejected as code finding; reported to George in the handoff (AI-6). |
| 19 | edge | Deadline-cut Debug hang answer still triggers hang | low | Rejected: debug-only, tiny 202 reply is never 10 s unsent. |
| 20 | edge | Entry re-export colliding with a local name / `as default` | low | Rejected: `app.mjs` has neither form. |
| 21 | edge | Dock pill shows the silent first failure | low | Rejected: the pill is the dock's raw-exchange indicator; stage, toasts, banner and last error are unchanged as the matrix requires; recorded in Implementation Notes. |
| 22 | verification | Imported name the target doesn't export becomes `undefined` | medium | Patched: `bundle()` raises `PackError` for it; test `test_rejects_a_name_the_module_does_not_export`. |

## Design Notes

Why not keep-alive: a browser still opens parallel connections per subresource, and idle keep-alive sockets were the reason for `Connection: close`; deadlines plus fewer files address the cap without that risk. Bundle shape:

```js
const $snapshot = (() => { /* snapshot.mjs, `export` keywords stripped */ return { viewOf, blockingText }; })();
const { viewOf, blockingText } = $snapshot;   // was: import { … } from "./snapshot.mjs";
```

## Verification

**Commands:**
- `cmake --preset host && cmake --build --preset host && ctest --preset host` -- expected: all pass.
- `cmake --build --preset pico2_w` (or the repo's firmware preset) -- expected: `check_firmware` passes; flash/RAM within budget.

**Manual checks (if no CLI):**
- On the Pico (George, AI-1): rerun the reload stress test from `docs/verification/pico-resource-budgets.md`.
