---
title: 'Story 1.2: Generate private Spotify provisioning config'
type: 'feature'
created: '2026-11-29'
status: 'done'
baseline_revision: '1530dda8b932283593ad757c3385f03f42fa4318'
baseline_commit: '1530dda8b932283593ad757c3385f03f42fa4318'
review_loop_iteration: 0
followup_review_recommended: true
context:
  - '{project-root}/docs/implementation-artifacts/epic-1-context.md'
warnings: [oversized]
deferred:
  - summary: >-
      Live Spotify authorization, redirect and token exchange have not been exercised end to end.
    evidence: |-
      Tests use a fake browser and mocked token endpoint; real getpass, webbrowser and TLS urlopen are unexercised. Settled by the owner running tools/auth_helper.py against a real app and Premium account, then rebuilding and flashing.
    location: >-
      tools/auth_helper.py
    severity: medium (unverified)
  - summary: >-
      sprint-status.yaml still lists story 1-1 as backlog although its spec and commit are done.
    evidence: |-
      Pre-existing tracking drift from story 1.1 (commit 1530dda); not caused by this story.
    location: >-
      docs/implementation-artifacts/sprint-status.yaml:41
    severity: low
---

<intent-contract>

## Intent

**Problem:** The build can consume private configuration, but there is no PC helper to obtain a Spotify refresh token or identify changed provisioning. The owner needs to provision the shared account without adding login or setup to the Pico console.

**Approach:** Add a one-off, standard-library Python PKCE helper that writes private `config.local`, a placeholder example, and a deterministic generation fingerprint carried through the existing compiled-config adapter.

## Boundaries & Constraints

**Always:**
- Request exactly `user-read-playback-state` and `user-modify-playback-state` using Authorization Code with PKCE, a cryptographically random verifier/state, and `S256`. Bind the callback only to `127.0.0.1` before opening Spotify authorization. Use the same explicit loopback redirect URI for authorization and token exchange; default to `http://127.0.0.1:8888/callback`.
- Validate callback path, single-valued parameters and matching state before exchanging a code. Authorization waiting and HTTPS token exchange have finite deadlines. Denial, malformed callbacks, timeout and transport failures are explicit, sanitized failures, not success.
- Read the client ID, SSID and password privately, without credential command-line arguments. Write only `WIFI_SSID`, `WIFI_PASSWORD`, `SPOTIFY_CLIENT_ID`, `SPOTIFY_REFRESH_TOKEN` in the existing UTF-8 `KEY=VALUE` format. Reuse generator key/capacity validation; reject values that cannot round-trip through that format, including line breaks, NUL and edge whitespace.
- Atomically publish the complete config with owner-only permissions (`0600` on macOS/POSIX); preserve an existing config on any failed authorization, validation or write. Keep output in the repository-root, already ignored `config.local`.
- Emit a 32-byte SHA-256 `config_generation` from parsed values in `KEYS` order, each framed by its four-byte unsigned big-endian byte length. Formatting, comments and input key order do not affect it; any changed credential value does. Carry this metadata in `ProvisionedConfig` via `ConfigStore`, without adding it to completeness checks.
- Preserve missing/partial-config `unprovisioned` behavior, byte-exact octal escaping and unchanged-header handling. Core remains fixed-capacity C++20 without SDK/Mongoose dependencies, allocation, exceptions or RTTI.
- Never print credentials, callback query strings, authorization URLs or upstream response bodies. Callback pages contain generic outcomes only; suppress HTTP request logging. Client ID appears only where required by Spotify's authorization protocol, never on the Pico console. Do not persist access tokens.

**Never:** Require a client secret, add a Pico login/setup screen, expose credentials to the Pico browser, perform real authorization during unattended verification, change firmware networking/TLS, flash persistence, web assets, vendored code or the completed story 1.1 spec. Use fake credentials and mock Spotify responses in tests.

## I/O & Edge-Case Matrix

| Scenario | Input / State | Expected Output / Behavior | Error Handling |
|----------|---------------|----------------------------|----------------|
| Provisioning succeeds | Valid private input, matching loopback callback, successful token response | Exact four-key config, refresh token only, owner-only file; generic callback and terminal success | No credentials in either output |
| Invalid/denied callback | Wrong path, duplicate/missing parameters, mismatched state or OAuth denial | No exchange of an untrusted code; no config publication | Generic rejection; waiting ends within deadline |
| Authorization cannot finish | Busy callback port, browser launch failure or timeout | No new config; prior config unchanged | Nonzero helper result with sanitized actionable reason |
| Invalid token response | HTTP/network error, invalid JSON, missing/empty/over-capacity refresh token or insufficient granted scopes | No config publication or access-token persistence | Nonzero result without upstream body/values |
| Invalid config input | Missing values, over-capacity UTF-8 bytes or non-round-trippable characters | No partial output; invalid initial input rejected before browser launch | Name the key/reason, not its value |
| Local write failure | Publishing private config fails | Existing config remains intact; temporary output cleaned up | Nonzero result without credentials |
| Generation changes | One parsed value changes, including boundary-shifted value pairs | New, unambiguous 32-byte fingerprint in build header and adapter | Existing invalid-input rejection preserved |
| Equivalent/missing config | Reordered keys/comments, or no config file | Equivalent values yield identical hash/header; missing config still boots unprovisioned | Build succeeds |

</intent-contract>

## Code Map

- `tools/gen_config.py:19,34,76,92` -- `KEYS`, `parse_config`, `render_header`, atomic `write_if_changed`; reuse the four byte capacities and parser. Current writer is ASCII-only with a fixed `.tmp`; adapt it only as needed for safe private UTF-8 publication and shared use.
- `src/core/provisioned_config.hpp:9` -- four `Secret<N>` members; `is_complete()` must retain its existing credential-only meaning. Add fixed-size generation metadata.
- `src/adapters/store/compiled_config_store.cpp:22` -- sole consumer of generated constants; copy the generation metadata here, not in core/app.
- `CMakeLists.txt:65,89` -- generator always runs into `build/<preset>/generated`; generated include directory is scoped to the adapter. Preserve this wiring and the pinned host/Pico toolchains.
- `tests/CMakeLists.txt:25,63` -- empty/sample adapter variants and Python unittest registration; extend this pattern.
- `tests/tools/test_gen_config.py:50-119`, `tests/adapters/compiled_config_store_test.cpp`, `tests/fixtures/config.local.sample` -- existing error/redaction, capacity and byte-preservation coverage; fake fixture only. Baseline targeted ctest passes 5/5.
- `.gitignore:76` -- `config.local` and build directories already ignored; do not read real local config or expose generated credential headers during verification.
- `README.md:43` -- existing config/build/flash notes to extend with the PC workflow.
- `tools/` -- no authorization helper exists. `config.local.example` is also absent.
- `docs/planning-artifacts/epics.md:188-220` -- resolved story intent: PC PKCE, explicit IPv4 loopback, the two scopes, private four-key output, placeholder example and changing generation hash. The cached epic context remains the primary planning context.
- Spotify official PKCE and redirect-URI documentation -- verified `S256`, form-encoded token POST, no client secret, and explicit loopback IP (not `localhost`).

## Tasks & Acceptance

**Execution:**
- [x] `tools/gen_config.py` -- generate the canonical SHA-256 metadata; reuse/refine its atomic writer for private UTF-8 output and sanitized write errors, retaining existing parser/header behavior.
- [x] `src/core/provisioned_config.hpp`, `src/adapters/store/compiled_config_store.cpp` -- add/copy a fixed `std::array<std::uint8_t, 32>` generation value through the existing port; leave credential completeness unchanged.
- [x] `tools/auth_helper.py` -- implement the private PC input, bounded loopback PKCE flow, validated/redacted token exchange and all-or-nothing config publication above, using Python >=3.9 standard library only.
- [x] `config.local.example` -- add comments and four unmistakable placeholders, never real credentials.
- [x] `tests/tools/test_gen_config.py`, `tests/adapters/compiled_config_store_test.cpp` -- cover canonical generation equivalence, per-value changes, framing ambiguity, adapter fingerprint wiring and retained unprovisioned/byte-preservation behavior.
- [x] `tests/tools/test_auth_helper.py`, `tests/CMakeLists.txt` -- register focused unittest coverage for every matrix row. Exercise the helper entry point and actual loopback HTTP callbacks with a fake browser and mocked Spotify exchange; assert final file bytes/permissions and absence of credentials in stdout/stderr/browser responses. Keep test artifacts under ignored build directories.
- [x] `README.md` -- document Premium/app prerequisites, the exact dashboard redirect URI and scopes, helper invocation, private input/output and rebuild steps, clear failures/retry, placeholder-only example and the prohibition on publishing config/headers/binaries. No device setup instructions beyond the existing build/flash path.

**Acceptance Criteria:**
- Given an eligible account and application client ID, when the PC helper completes a verified authorization callback, then its authorization request uses the exact two scopes and PKCE without a client secret, and its resulting private four-key config is accepted by the build generator.
- Given provisioning succeeds or fails, when terminal output and loopback browser responses are inspected, then they contain no credential values or upstream bodies, no access token is persisted, and failures never replace prior configuration.
- Given valid provisioning, when host/Pico builds run, then the header stays under the ignored build directory, its generation metadata reaches `ConfigStore`, and parsed value changes alter the metadata without changing existing boot decisions.
- Given a fresh or existing checkout, when private config, generated headers and the example are checked with Git, then config/build output are ignored and the example contains only placeholders; no Pico login/setup or credential-serving route is introduced.

## Spec Change Log

## Review Triage Log

### 2026-11-30 — Review pass
- verdicts: 36 findings — high 0, medium 15, low 16, false 3, maybe-false 2
- findings:
  - `[medium]` `[patch]` blind: `--port`/`--timeout` unvalidated (OverflowError traceback, port 0 misleading URI, nan/<=0 timeout) — `main` now rejects port outside 1–65535 and non-finite or <=0 timeout via `parser.error`; test `test_invalid_port_or_timeout_is_rejected_before_browser`.
  - `[medium]` `[patch]` blind: non-ASCII `state` makes `compare_digest` raise TypeError, no response — compare UTF-8 bytes; `state="é"` added to the untrusted-callback test (fails without the fix).
  - `[medium]` `[patch]` blind: `http.client.HTTPException` escapes `exchange_code` — added to the "could not reach" handler; `BadStatusLine` case added (fails without the fix).
  - `[low]` `[patch]` blind: generation described as non-sensitive though it is an unsalted hash of credentials — header comment and README now say never log/display/publish it.
  - `[low]` `[reject]` blind: hidden prompts lack confirmation/client-ID format check — Spotify shows its own error page and the owner can Ctrl-C and retry (now documented); extra prompts/validation add surface for an occasional typo.
  - `[medium]` `[patch]` blind: README lacks dev-mode user allowlist, redirect-mismatch hang, `--output` not read by build, flash pointer — all four added to README.
  - `[low]` `[patch]` blind: 0600 owner-only is POSIX-only — README now states Windows file mode does not restrict other accounts.
  - `[low]` `[patch]` blind: `write_private`/`write_if_changed` gaps — `strerror` None fallback applied; missing dir fsync refuted (old file still survives, which is the guarantee); chmod-by-path is redundant but harmless; no-tighten of identical header rejected (see edge row on identical header).
  - `[medium]` `[patch]` blind: new error paths untested (Ctrl-C, port/timeout, non-ASCII state, HTTPException, gen_config write error) — tests added for each.
  - `[low]` `[patch]` blind: trailing-space dict key in token-response cases; process-wide `os.replace` mock — cases converted to a list of tuples; the mock is scoped to its `with` block, left as is.
  - `[low]` `[defer]` blind: sprint-status 1-1 still `backlog` and 1-2 `in-progress` — 1-2 set to `done` at finalization; 1-1 is pre-existing, deferred.
  - `[medium]` `[patch]` edge: non-ASCII state TypeError — grouped with blind non-ASCII row; same fix.
  - `[medium]` `[patch]` edge: port <0 or >65535 OverflowError — grouped with port/timeout row; same fix.
  - `[medium]` `[patch]` edge: port 0 advertises `:0` redirect URI — grouped with port/timeout row; same fix.
  - `[medium]` `[patch]` edge: timeout nan/inf/<=0 — grouped with port/timeout row; same fix.
  - `[low]` `[reject]` edge: slow connection can overrun deadline by ~10 s — overrun is bounded by the 10 s read timeout per final request; fix needs per-request timeout plumbing.
  - `[medium]` `[patch]` edge: `HTTPException` during token exchange — grouped with blind HTTPException row; same fix.
  - `[low]` `[patch]` edge: deeply nested JSON raises RecursionError — caught alongside ValueError; `b"[" * 60000` case added.
  - `[low]` `[patch]` edge: EOF / non-UTF-8 at prompt escapes as traceback — `_read_input` maps EOFError/UnicodeError to a sanitized failure; EOF case added.
  - `[low]` `[reject]` edge: symlinked `config.local` replaced by a regular file — unusual setup; resolving/rejecting symlinks adds branches; replacement is still correct content.
  - `[low]` `[reject]` edge: identical header keeps a wider mode — every pre-existing header changes content (new `kConfigGeneration`) and is rewritten 0600; only a manual chmod could widen it again.
  - `[low]` `[patch]` edge: `strerror` None prints "None" — falls back to the exception type name in both tools.
  - `[medium]` `[patch]` edge: Windows SO_REUSEADDR allows binding over an active listener — `allow_reuse_address = sys.platform != "win32"`.
  - `[low]` `[patch]` edge: FakeBrowser thread dies on URLError when the server closes first — `_send` records `(0, "")` on OSError.
  - `[low]` `[reject]` edge: `free_port` race with another process — standard pattern, rare; fixing needs a pre-bound socket API.
  - `[medium]` `[patch]` edge claim: BadStatusLine upstream text reaches stderr — grouped with HTTPException row; same fix.
  - `[medium]` `[patch]` edge claim: flow not bounded for nan/inf timeout — grouped with port/timeout row; slow-connection part rejected above.
  - `[medium]` `[patch]` verification-gap: `DEFAULT_OUTPUT` untested — `test_default_output_is_the_config_the_build_reads`.
  - `[medium]` `[patch]` verification-gap: raising browser and Ctrl-C handlers untested — raising-browser subtest and KeyboardInterrupt/EOF test added.
  - `[low]` `[patch]` verification-gap: `gen_config.main` write-error handler untested — `test_write_failure_is_reported_and_keeps_header` added.
  - `[maybe-false]` `[defer]` intent: real Spotify authorize/redirect/token acceptance unverified — settled by the owner-only live run; medium if it fails (unverified).
  - `[maybe-false]` `[defer]` intent: real getpass/webbrowser/TLS urlopen unexercised — grouped with the live-run row; same settlement.
  - `[false]` `[reject]` intent: Pico console criterion untouched — the firmware has no web console or credential route yet; nothing was added that serves credentials.
  - `[false]` `[reject]` intent: git-ignore and firmware build not automated — both ran in this workflow's verification (`git check-ignore`, `pico2_w` build with map check) and passed.
  - `[false]` `[reject]` intent: effects beyond the epic (0600 header, write-error path, zero-hash, `--port` docs) — all are spec tasks or direct consequences; no bad outcome identified.
  - `[low]` `[defer]` intent: sprint tracking mismatch — grouped with blind sprint-status row.

## Design Notes

Length framing makes pairs such as `("ab", "c")` and `("a", "bc")` distinct. This fingerprint identifies provisioning revisions for later persistence work; it is not an authorization credential or a new completeness condition.

The PC opens Spotify authorization in the browser, but only generic local completion/error pages are served. Actual Spotify consent and hardware flashing remain owner actions, not unattended test prerequisites.

## Verification

**Commands:**
- `~/.pico-sdk/cmake/v4.3.4/bin/cmake --preset host` and `cmake --build --preset host` using the same CMake executable -- expected: existing and new host targets compile.
- `~/.pico-sdk/cmake/v4.3.4/bin/ctest --preset host -R '^(auth_helper|gen_config|layering|empty[.]|sample[.])' --output-on-failure` -- expected: focused helper/generator/adapter/layering cases pass, covering every matrix row.
- `~/.pico-sdk/cmake/v4.3.4/bin/cmake --build --preset pico2_w` -- expected: secret-free firmware compiles with generation metadata and the existing no-lwIP/mbedTLS post-build check passes.
- `git check-ignore config.local build/host/generated/picoloco_config.h build/pico2_w/generated/picoloco_config.h` and `git status --porcelain` -- expected: private/generated output ignored; only intended source/spec changes visible.

**Owner-only validation:** Run the documented helper with an actual app/account, consent in Spotify and rebuild/flash privately. This workflow verifies the complete local helper surface with fake credentials and mocked Spotify; it does not claim a real account or hardware test.

## Auto Run Result

**Summary:** Added a standard-library PKCE provisioning helper (`tools/auth_helper.py`) that reads the client ID and Wi-Fi values from hidden prompts, completes Spotify consent through a `127.0.0.1` loopback callback and writes a four-key `config.local` atomically with 0600 permissions. `gen_config.py` now emits a length-framed SHA-256 `kConfigGeneration`, which `CompiledConfigStore` copies into `ProvisionedConfig::generation`. A placeholder `config.local.example` and README provisioning docs complete the story. Implementation was done directly in chat after the implementation subagent was cancelled (user choice).

**Files changed:**
- `tools/auth_helper.py` — new PKCE helper: loopback callback, state check, bounded wait, sanitized token exchange, private write.
- `tools/gen_config.py` — value validation/formatting, `config_generation`, `kConfigGeneration` in header, atomic 0600 `write_private`, sanitized write errors.
- `src/core/provisioned_config.hpp` — fixed 32-byte `generation` field (not part of `is_complete()`).
- `src/adapters/store/compiled_config_store.cpp` — copies the generated fingerprint into the config.
- `tests/tools/test_auth_helper.py` — new; matrix coverage over a real loopback server with fake browser and mocked Spotify.
- `tests/tools/test_gen_config.py` — generation equivalence/sensitivity, 0600 header, write-failure tests.
- `tests/adapters/compiled_config_store_test.cpp` — fingerprint wiring for empty and sample variants.
- `tests/CMakeLists.txt` — registers the `auth_helper` ctest.
- `config.local.example` — placeholder-only example.
- `README.md` — provisioning walkthrough, failure/retry guidance, fingerprint sensitivity.
- `.gitignore` — ignores `__pycache__/` created by the helper importing the generator.
- `docs/implementation-artifacts/sprint-status.yaml` — story 1-2 marked done.

**Review findings:** 36 findings (high 0, medium 15, low 16, false 3, maybe-false 2).
- Patched: argument validation (port/timeout), non-ASCII state crash, `HTTPException` and `RecursionError` in token exchange, EOF/Unicode prompt errors, `strerror` fallback, Windows `SO_REUSEADDR`, fingerprint-sensitivity docs, README gaps (allowlist, redirect mismatch, `--output`, flash link, Windows permissions), FakeBrowser thread robustness, test readability, and tests for every newly guarded path plus `DEFAULT_OUTPUT`.
- Deferred: live Spotify end-to-end run (medium, unverified); pre-existing story 1-1 sprint-status drift (low).
- Rejected: confirmation prompts (owner can Ctrl-C/retry; adds surface), slow-connection deadline overrun (bounded by 10 s read timeout), symlinked config replacement (unusual; adds branches), identical header keeping wider mode (all existing headers are rewritten because content changed), `free_port` race (rare, standard pattern), and three `false` intent divergences (no Pico console yet; ignore/build checks ran; extra effects are spec tasks).

**Follow-up review recommended:** true. Patched by entry verdict: high 0, medium 8 entries, low 7 entries. Specific unverified risk: the patched error handling and argument validation in `tools/auth_helper.py` (state comparison, exception mapping, Windows bind behavior) have been checked only by tests written in the same pass, and Windows behavior was not run.

**Verification:**
- `cmake --preset host && cmake --build --preset host` — passed.
- `ctest --preset host --output-on-failure` — 21/21 passed (includes `auth_helper`, `gen_config`, `layering`, `empty.*`, `sample.*`).
- `python3 -m unittest discover -s tests/tools` — 44/44 passed; mutation check confirmed the non-ASCII-state and `BadStatusLine` tests fail without their fixes.
- `cmake --build --preset pico2_w` — UF2 built; no-lwIP/mbedTLS map check passed.
- `git check-ignore` — `config.local` and both generated headers ignored; `config.local.example` tracked; generated header mode 0600.

**Residual risks:** No live Spotify consent or hardware flash was performed (owner-only). The owner-only file mode is not enforced on Windows. `generation` is an unsalted credential hash and must stay off any future status/serial/web surface.
