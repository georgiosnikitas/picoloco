---
title: 'Story 1.5: Renew Spotify access and handle expired authorization'
type: 'feature'
created: '2026-12-02'
status: 'done'
baseline_revision: 'd3b61af8ad434c0867c6bc74cb10383640b7233d'
review_loop_iteration: 0
followup_review_recommended: false
context:
  - '{project-root}/docs/implementation-artifacts/epic-1-context.md'
  - '{project-root}/docs/planning-artifacts/epics.md'
warnings: [oversized]
deferred:
  - summary: >-
      The planning docs still describe a durable invalid_grant latch, while story 1.5's intent makes it last only one boot.
    evidence: |-
      AD-6 (ARCHITECTURE-SPINE.md:98) says the latch "stops all upstream calls until the device boots with a new config generation (AD-8)". Story 1.5 AC4 and story 1.12 AC4 in epics.md say the same.
      Story 1.5's intent forbids a durable latch ("Do not ... make the latch durable") and specifies one more attempt after a same-generation reboot. The spec's Design Notes give the reasons: AD-8 fixes the record layout, and story 1.4's handoff forbids persisting an empty token.
      The spec and README record this choice. AD-6 and the epics, which feed epic-1-context.md, were not amended, so story 1.12 may be built against the durable wording. The architect, or a correct-course pass, needs to decide which record to change.
    location: >-
      docs/planning-artifacts/architecture/architecture-picoloco-2026-11-29/ARCHITECTURE-SPINE.md:98
    severity: medium
  - summary: >-
      An API request held after a first-attempt 401 waits out any pending Backoff or Retry-After wait, up to a day, before its replay.
    evidence: |-
      UpstreamScheduler::request_answered(401) holds the request and drops the access token. next() then returns kWait until TokenManager::refresh_due() is true, and that waits for retry_at_ms_. So a 401 that arrives during a pending renewal wait is replayed only after the wait ends. Story 1.5 sends no API requests, so this cannot happen yet.
      To settle it: when story 1.6 adds request sources, check whether they send while a renewal wait is pending with a still-valid token, and whether a late replay of those requests (a command such as pause, for example) is harmful. If it is, drop the request instead of holding it when no refresh is due.
    location: >-
      src/core/upstream_scheduler.cpp:56
    severity: medium (unverified)
  - summary: >-
      Token renewal has not run end to end on a provisioned Pico 2 W against live Spotify.
    evidence: |-
      The host tests drive the dispatcher with a fake sender and synthesized fixtures. The network-labelled live test only POSTs an empty body to /api/token.
      To settle it, run the spec's manual checks on a provisioned Pico 2 W:
      - After `time synced`, expect `spotify token renewed`, plus `refresh token saved` when Spotify rotates the token.
      - Revoke the app's access and restart. Expect `spotify authorization expired; reprovision the Pico`, then `status=auth_expired`, and no further renewal lines.
    location: >-
      src/app/main.cpp:85
    severity: high (unverified)
---

<intent-contract>

## Intent

**Problem:** A provisioned Pico holds a refresh token but cannot yet get or renew the short-lived Spotify access token that every later API call needs. It also cannot save a rotated refresh token, or stop cleanly when Spotify revokes authorization instead of retrying forever.

**Approach:** Two pure-core classes decide. `core::TokenManager` owns the token state, renewal timing, rotation and the `invalid_grant` latch. `core::UpstreamScheduler` keeps one request in flight with the refresh first, and allows one refresh and one replay per API 401. An adapter-side `UpstreamDispatcher` acts: it builds and parses the PKCE refresh-token request, sends it over the existing TLS transport, saves rotated tokens through `ports::ConfigWriter` from the main loop, and prints fixed lines only.

## Boundaries & Constraints

**Always:**
- Core decides and adapters act. `TokenManager` and `UpstreamScheduler` include only standard and `core/` headers. Mongoose, printing, flash and sending stay in adapters and `main.cpp`.
- Every token lives in a `core::Secret` inside `TokenManager`, and the access token exists only in RAM. Apart from the existing call sites in `wifi_link.cpp` and `flash_config_store.cpp`, `Secret::expose()` is called only in `src/adapters/spotify/token_endpoint.cpp`.
- At most one upstream request is in flight, and a due refresh goes first (AD-4). An API 401 causes at most one refresh and one replay of that request.
- The token request is `POST /api/token` to `Host::kAccounts`, with the header `Content-Type: application/x-www-form-urlencoded` and the body `grant_type=refresh_token&refresh_token=<url-encoded>&client_id=<url-encoded>`.
- `ports::ConfigWriter` is called only from `UpstreamDispatcher::poll()` in the main loop. It is called once per successful renewal, and only while a changed, non-empty refresh token is unsaved.
- Retries use `core::Backoff`. A usable `Retry-After` replaces it for that one wait (AD-11).
- USB output gains only the fixed lines in Design Notes. Their only variable parts are integers and a reason word from a fixed set.
- AD-10 holds in `src/`: no heap, `std::string`, `std::vector`, `std::function`, exceptions or RTTI. Buffers and tokens live in objects with static storage, not on the main stack.

**Never:**
- Never send a `client_secret` or store the access token in flash.
- Never print, format or log tokens, the client ID, request bodies or response bodies.
- Never read, print or commit `config.local` or generated headers.
- Do not change the AD-8 record layout, persist an empty token, or make the latch durable.
- Do not call `mg_log_set_fn`, and do not enable `MG_ENABLE_POSIX_FS` or `MG_ENABLE_LFS` in the firmware.
- Do not call `persist_refresh_token` from a listener callback or a Mongoose timer.
- Out of scope:
  - the `rate_limited` status, countdowns and diagnostics (story 1.12);
  - API request sources, commands and polling (story 1.6 onwards);
  - the log ring (story 1.11).

## I/O & Edge-Case Matrix

| Scenario | Input / State | Expected Output / Behavior | Error Handling |
|----------|--------------|---------------------------|----------------|
| First renewal | Complete config; Wi-Fi up and time trusted; no access token | One token request as specified, with no `client_secret`. A 200 `Bearer` reply puts the access token in RAM and prints `spotify token renewed`. | No error expected |
| Renewal timing | Granted `expires_in` E (seconds) for a request sent at time t | The next renewal is due at t + max(E − 300 s, E/2), so 3600 gives 3300 s. The access token authorizes requests until t + E. | An E that is not an integer, or is outside 60–86400, makes the reply unusable |
| Rotated token | The reply has a non-empty `refresh_token` that differs from the held one | The held token is replaced. The next `poll()` saves it once and prints `refresh token saved`. | A failed save prints `refresh token save failed`. The new token stays in use, and the next successful renewal saves it again. |
| Same or omitted token | `refresh_token` is absent or equal to the held one | Nothing is saved | No error expected |
| `invalid_grant` | A 4xx reply (not 429) with `"error":"invalid_grant"` | Latched for this boot: both tokens are wiped, nothing more is sent or saved, and `auth_expired()` is true. Prints `spotify authorization expired; reprovision the Pico` once. | A same-generation reboot makes one more attempt with the stored token |
| Other failed reply | A 5xx; another 4xx such as `invalid_client`; a 429 without a usable `Retry-After`; an unusable 200 (missing field, not `Bearer`, bad token characters or length) | A Backoff delay comes before the next attempt. Tokens stay unchanged, and a still-valid access token stays usable. Prints the failed line with `reason=http_<code>`, or `reason=unusable_reply` for a 200. | A later success resets the Backoff |
| Rate limited | A 429 with a `Retry-After` of 1–9 digits | The next attempt waits for that value clamped to 1–86400 s, and Backoff stays unchanged. Prints `spotify token renewal rate limited retry_after_s=<wait>`. | Backoff applies again to later failures |
| Transport failure | An accepted request ends in `Failure::kTimeout` or `Failure::kConnectionLost`, or `send` returns `kNoConnection` | Counts as a failed attempt with Backoff. Prints the failed line with `reason=timeout` for `kTimeout`, otherwise `reason=connection`. | A later success resets the Backoff |
| Send refused | `send` returns `kBusy` or `kNotTrusted` | Nothing is printed and Backoff is unchanged. A later poll retries. | No error expected |
| Not ready | The config is incomplete, the latch is set, or Wi-Fi or time is not ready | No token request | No error expected |
| API 401 | A request's first attempt gets a 401 | The access token is dropped and one refresh runs, then the same request is replayed once. A 401 on the replay is final. | If the refresh does not renew, the held request is dropped without a replay |
| One in flight | A refresh or a request is in flight | `next()` returns `kWait` | No error expected |

</intent-contract>

## Code Map

- `src/core/secret.hpp` -- `Secret<N>` (:11-43). `assign` (:19) clears first and rejects overflow; `expose()` (:31) is the only reader. Add `matches()` so core can compare tokens without `expose()`.
- `src/core/provisioned_config.hpp` -- capacities (:14-15): client ID 64, refresh token 512. `is_complete()` is at :29.
- `src/core/backoff.hpp` -- the only retry policy (:10-27). The first failure waits exactly 1000 ms.
- `src/core/time_sync.hpp` -- the pattern for a core state machine driven by `(now_ms, random)` (:18-25). `trusted()` (:25) latches for the boot.
- `src/core/status.hpp` -- `Status::kAuthExpired` (:14) prints `auth_expired`.
- `src/ports/config_writer.hpp` -- `persist_refresh_token(std::string_view)` (:16) and its doc (:13-15). It changes to take a `Secret`.
- `src/adapters/store/flash_config_store.{hpp,cpp}` -- the only `ConfigWriter` (hpp:17, :29; cpp:100-108). `write_record` (cpp:112) reads only `config_.generation` and its argument, so an argument that aliases `config_.refresh_token` is safe without a copy.
- `tests/adapters/flash_config_store_test.cpp` -- persist call sites at :143, 162, 164, 193, 210, 227, 236, 248 (the aliasing case) and 267. The oversize test is at :253-261.
- `src/adapters/spotify/upstream_transport.{hpp,cpp}` -- the TLS transport.
  - Types that move into the new base: hpp:21-46 and :57-62.
  - The `send` contract: hpp:72-77.
  - `write_request` (cpp:40) copies the body into Mongoose's buffer.
  - Listener callbacks arrive only from `mg_mgr_poll` (cpp:112-155), never from inside `send`.
- `src/adapters/platform/sntp_clock.{hpp,cpp}` -- `time_sync()` (hpp:33). `random_u32()` through `mg_random` (cpp:9-13) is the pattern for Backoff jitter.
- `src/adapters/platform/wifi_link.hpp` -- `ready()` (:31).
- `src/app/main.cpp` -- the composition root: namespace objects (:24-29), the store (:52), the log comment and `mg_log_set` (:54-55), and the loop (:67-69).
- `third_party/mongoose/mongoose.{h,c}` -- read-only.
  - `mg_url_encode` (c:5059) returns 0 unless 4 bytes of headroom remain.
  - `mg_json_get_tok` (c:5782) returns the raw token, quotes included. `mg_json_get_num` is at c:5788.
  - `mg_http_status` is at c:5172. `mg_http_get_header` (c:4353) takes a non-const pointer but does not modify the message.
  - The log sink `mg_pfn_stdout` prints only when `MG_ENABLE_POSIX_FS` is set, which is 0 on the firmware.
  - Avoid the allocating `mg_json_get_str`.
- `CMakeLists.txt` -- core sources (:54-63) and firmware sources (:99-108).
- `tests/CMakeLists.txt` -- `host_tests` (:14-24), and the pattern for a Mongoose-linked adapter test (:107-125).
- `tests/fakes/fake_clock.hpp`, `tests/fakes/fake_config_store.hpp` -- fake patterns to reuse.
- `tools/check_layering.py` -- core may include only standard and `core/` headers; ports may also include `ports/` (:36-39).
- `README.md` -- the USB-line table (:78-86); the Mongoose paragraph (:88-93), which is wrong for the firmware; Provisioning (:173-207); `## License` (:209).
- `docs/implementation-artifacts/spec-1-4-preserve-provisioned-credentials-safely-across-restarts.md` -- the handoff at :360 says to persist only a new, non-empty token.

## Tasks & Acceptance

**Execution:**
- `src/core/secret.hpp`, `tests/core/secret_test.cpp` -- Add `[[nodiscard]] constexpr bool matches(std::string_view) const` (exact byte equality), with tests for equal, different, prefix and empty values. -- Core can then compare a rotated token without `expose()`.
- `src/ports/config_writer.hpp` -- Change the method to `persist_refresh_token(const core::Secret<core::ProvisionedConfig::kRefreshTokenCapacity>&)` and include `core/provisioned_config.hpp`. Document that it returns false, changing nothing, when the token is empty or could not be stored. -- Callers never need `expose()`, and an oversize token becomes impossible.
- `src/adapters/store/flash_config_store.{hpp,cpp}`, `tests/adapters/flash_config_store_test.cpp` -- Implement the new signature:
  - Refuse an empty token without touching flash.
  - Otherwise call `write_record(refresh_token.expose())`, and on success copy the `Secret` into `config_`. Drop the local copy (see the Code Map).
  - In the tests, update the call sites through a small helper that builds a `Secret`. Keep :248 as the aliasing case by passing `store.config().refresh_token`.
  - Replace the oversize test (:253-261) with an empty-token refusal test.
  
  -- This enforces story 1.4's "only a non-empty token" handoff at the port, and trims about 0.5 KB from the save path's stack.
- `src/core/token_manager.{hpp,cpp}` -- Add `core::TokenManager` as described in Design Notes. It is built from `ProvisionedConfig` and copies the refresh token only when `is_complete()`. -- This is the decision half of AD-6, and it is host-testable.
- `src/core/upstream_scheduler.{hpp,cpp}` -- Add `core::UpstreamScheduler` as described in Design Notes. -- It provides AD-4's single in-flight slot, the refresh priority, and the rule that a 401 gets one refresh and then one replay.
- `src/adapters/spotify/upstream_sender.hpp`, `src/adapters/spotify/upstream_transport.{hpp,cpp}` -- Extract an abstract `UpstreamSender`:
  - It holds `Host`, `kHostCount`, `Failure`, `Listener` and `SendResult`, plus a pure virtual `send` with the same contract.
  - It has a protected non-virtual destructor, like `Listener`.
  - `UpstreamTransport` derives from it and marks `send` `override`. Behavior does not change, and names such as `UpstreamTransport::Host` still resolve.
  
  -- The dispatcher can then be tested with a fake sender.
- `src/adapters/spotify/token_endpoint.{hpp,cpp}` -- Add two functions:
  - `build_refresh_body(client_id, refresh_token, buffer)` URL-encodes both values into a caller buffer of `kRefreshBodyCapacity` bytes. The capacity is at least 1780: the 1778-byte worst case plus `mg_url_encode` headroom. It returns an empty view on failure.
  - `parse_token_reply(const mg_http_message&)` returns a `TokenManager::Reply`, following the rules in Design Notes.
  
  -- This is the only place where tokens are exposed or read off the wire.
- `src/adapters/spotify/upstream_dispatcher.{hpp,cpp}` -- Add the final `UpstreamDispatcher`, an `UpstreamSender::Listener`, as described in Design Notes:
  - It is built from `UpstreamSender&`, `core::UpstreamScheduler&`, `core::TokenManager&`, `const ports::ConfigStore&` (for the client ID), `ports::ConfigWriter&` and `const ports::Clock&`. Backoff jitter comes from `mg_random`.
  - `poll(bool upstream_ready)` saves first, then sends a due refresh.
  - `on_response` and `on_failure` finish the refresh and print one fixed line.
  - The body buffer is a member and is zeroed right after each `send`.
  - An empty body is not sent and is handled like `kNoConnection`. It cannot happen with a complete config.
  
  -- This is the only code that sends, saves and prints for renewal.
- `src/app/main.cpp` -- Wire renewal into the single loop:
  - Give the store static storage and make it non-const.
  - Add the transport (after `sntp`), the `TokenManager`, the scheduler and the dispatcher, all with static storage.
  - After each `mg_mgr_poll`, call `dispatcher.poll(wifi.ready() && sntp.time_sync().trusted())`, and set `status` to `kAuthExpired` once `tokens.auth_expired()` is true.
  - Add `static_assert(MG_ENABLE_POSIX_FS == 0, ...)`.
  - Reword the comment at :54: Mongoose's log sink is silent in this build, and INFO level keeps debug output and the SSID out anyway.
- `CMakeLists.txt` -- Add `src/core/token_manager.cpp` and `src/core/upstream_scheduler.cpp` to `picoloco_core`, and `src/adapters/spotify/token_endpoint.cpp` and `src/adapters/spotify/upstream_dispatcher.cpp` to `picoloco`. -- Both presets then build the new code.
- `tests/core/token_manager_test.cpp`, `tests/core/upstream_scheduler_test.cpp`, `tests/adapters/token_endpoint_test.cpp`, `tests/adapters/upstream_dispatcher_test.cpp`, `tests/fakes/fake_upstream_sender.hpp`, `tests/fakes/fake_config_writer.hpp`, `tests/fixtures/spotify/token_*.json`, `tests/CMakeLists.txt` -- Unit-test every row of the I/O matrix:
  - Core tests go in `host_tests`.
  - One new Mongoose-linked target runs the endpoint and dispatcher tests, with a `PICOLOCO_FIXTURES_DIR` definition.
  - Fixtures hold fake values: granted with and without `refresh_token`, `invalid_grant`, and `invalid_client`.
  - The endpoint tests prove the full body fits with a 512-byte and a 64-byte all-escaped input.
  - The dispatcher tests use marker values for the tokens and the client ID. They assert that captured stdout never contains those values, that no save happens inside a callback, and that the body never contains `client_secret`.
  
  -- This proves the matrix and AC 5 on the host.
- `README.md` -- Update the user documentation:
  - Add the six lines to the USB table (:78-86).
  - Rewrite :88-93: Mongoose's messages and hex dumps never reach USB on the firmware, a compile-time check keeps it that way, and PicoLoco prints no credentials, tokens or upstream bodies.
  - Add a `### Spotify access` section before `## License`. Cover renewal after Wi-Fi and time sync, 300 s early; the RAM-only access token; saving a rotated token; Backoff and `Retry-After`; and `auth_expired`. For `auth_expired`, explain the recovery (rerun `tools/auth_helper.py`, rebuild, reflash) and the one extra attempt after a plain restart.

**Acceptance Criteria:**
- Given the host preset, when `cmake --preset host`, `cmake --build --preset host` and `ctest --preset host` run, then every test passes, including `layering` and the new core, endpoint and dispatcher tests.
- Given the `pico2_w` preset, when the firmware is built, then it compiles and links, and `main.cpp` refuses to compile if `MG_ENABLE_POSIX_FS` is not 0.
- Given `src/` after the change, when it is searched for `.expose()` calls, then the only call sites are in `wifi_link.cpp`, `flash_config_store.cpp` and `token_endpoint.cpp`.
- Given the dispatcher tests drive every renewal outcome (granted, rotated, saved, save failed, `invalid_grant`, failed reply, rate limited, transport failure, refused send) with marker tokens and a marker client ID, when their stdout is captured, then it holds only the fixed lines from Design Notes, and none of the marker values or reply bodies.
- Given a boot that latched `auth_expired`, when the 5 s status report runs, then USB serial shows `picoloco: status=auth_expired` (followed by ` ip=<address>` while Wi-Fi is up), and no further token request is sent during that boot.
- Given the README, when a user reads it, then it lists every new USB line, explains renewal, token saving, `auth_expired` and its recovery, and no longer claims that Mongoose prints messages or hex dumps on USB serial.

## Spec Change Log

## Review Triage Log

### 2026-12-03 — Review pass
- verdicts: 40 findings — high 0, medium 2, low 20, false 15, maybe-false 3
- findings:
  - `low` `reject` A malformed 200 grant (broken JSON at or before `refresh_token`) is accepted and the new refresh token is lost — The parser does accept it. Only a 200 framed by connection close and cut mid-body can reach it: the transport drops cut-off bodies that carry a `Content-Length`, and Mongoose never delivers an unfinished chunked body. The rotated token cannot be recovered from such a body whichever way it is classified, and validating the whole body would even discard a complete token when only a later field is cut. The fix would add a guard.
  - `low` `reject` The secret-handling rules (`.expose()` call sites, no `client_secret`, no `mg_log_set_fn`) are enforced only by manual greps — The rules hold today: the spec's greps were rerun and an AD-10 scan of the new `src/` files is clean. Breaking them takes a future edit, and the fix is new ctest tooling with an allow-list.
  - `medium` `defer` The per-boot `invalid_grant` latch contradicts AD-6 and the epics, and the planning docs were not reconciled — Real: AD-6 (`ARCHITECTURE-SPINE.md:98`), story 1.5 AC4 and story 1.12 AC4 still say "until a new config generation". The intent itself forbids a durable latch, and the spec's Design Notes and the README record why, so only the planning record can change. That means editing planning artifacts that are compiled into the agent context (`epic-1-context.md`), so it is deferred for an architect decision.
  - `low` `reject` The `status=auth_expired` mapping in `main.cpp` has no test — `src/app/main.cpp:89-91` maps the host-tested `TokenManager::auth_expired()` latch onto `status`, and it is correct by inspection. `main.cpp` is built only for the firmware, like the story 1.3 and 1.4 wiring. A host test needs a new core seam, which is more than a direct correction, and only a future edit could break the mapping.
  - `maybe-false` `defer` A request held after a 401 has no time limit, so it can be replayed up to a day late — Story 1.5 sends no API requests, so this cannot happen yet. Settling it needs story 1.6's request sources: whether they send while a renewal wait is pending, and whether a late replay is harmful. Deferred as medium (unverified).
  - `false` `reject` Rotated tokens could wear out the flash in about 10 weeks — Spotify grants 1-hour access tokens (its "Refreshing tokens" page), so renewals run every 3300 s. That is about 26 saves a day across two sectors, or about 13 erases per sector per day, which gives decades of endurance. The 10-week figure assumes 60 s lifetimes, which is only the validation floor.
  - `low` `patch` Permanent `4xx` failures other than `invalid_grant` (such as `invalid_client`) are retried forever, and the README gives no recovery — The retries are what the intent's "Other failed reply" row requires; the gap was in the README. Fixed: `### Spotify access` now says that renewals that keep failing with `reason=http_400` usually mean Spotify no longer accepts the client ID, and that the fix is to reprovision.
  - `medium` `patch` The README omits Spotify's 6-month refresh-token lifetime — Confirmed on Spotify's "Refreshing tokens" page: refresh tokens last 6 months from authorization and renewals do not extend that, which makes it the usual route to `auth_expired`. Fixed: the `auth_expired` paragraph explains the lifetime, links that page and says to expect `auth_expired` about every 6 months.
  - `low` `patch` The README's Configuration section predates token rotation and does not warn against two Picos sharing one refresh token — Fixed: it now says the compiled token is outdated once `refresh token saved` appears, so `tools/auth_helper.py` must be rerun before rebuilding from a changed `config.local`, and that each Pico needs its own authorization.
  - `low` `reject` The parser is not tested against captured Spotify replies (AD-13) — The synthesized fixtures follow the 200 reply and the `invalid_grant` handling documented on Spotify's "Refreshing tokens" page. Capturing a real grant needs the real refresh token in `config.local`, which the intent forbids reading, and a live capture is more than a direct correction.
  - `low` `reject` Renewal failures never set `spotify_unavailable`, and a successful renewal leaves `status=starting` — Every outcome prints its fixed line. Failure statuses are story 1.12's work (its AC2 and AC4), and the intent excludes "the rate_limited status, countdowns and diagnostics (story 1.12)". Mapping them needs a status-precedence model, which is more than a direct correction.
  - `low` `reject` The no-leak test captures only stdout, not stderr — Every line in the renewal path is printed with `std::printf` to stdout, and Mongoose's log output is switched off in the tests and compiled out on the firmware. A stderr leak would need a future edit, and widening the capture guards a case nobody has shown.
  - `low` `patch` The `ConfigWriter` comment says a failed save changes nothing, but a failed write has already erased the target slot — Confirmed by `TornWriteLeavesThePreviousRecordAfterReboot`. Fixed: in `src/ports/config_writer.hpp`, "without touching storage" now applies only to refusing an empty token, and a token that could not be stored keeps the effective token and the previous valid record.
  - `low` `patch` Two README statements: "forgets both tokens", and the `refresh token saved` row on a retried save — Fixed the first: the Pico now "stops using both tokens (the saved refresh token stays in flash)". The second is accurate as written: a retried save still saves Spotify's replacement token, and the `save failed` row explains the retry.
  - `low` `reject` `token_endpoint.cpp:88-97`: a malformed or cut-off 200 is accepted with the refresh token treated as omitted — Same root cause and reasoning as the first row.
  - `false` `reject` `token_endpoint.cpp:28,126-133`: a `Retry-After` of 10 or more digits is treated as a plain failure — The intent's matrix defines the rate-limited input as "a Retry-After of 1–9 digits" and sends "a 429 without a usable Retry-After" to the Backoff, so this is the specified behaviour. Spotify sends small whole seconds.
  - `maybe-false` `defer` `upstream_scheduler.cpp`: a first-attempt 401 during a pending wait holds the request for a stale replay — Same root cause as the 401 time-limit row above, and deferred with it.
  - `low` `reject` `token_manager.cpp:54-58`: an unusable grant that carries a valid new refresh token discards that token — The intent's "Other failed reply" row requires "Tokens stay unchanged" for an unusable 200. Spotify's documented grant always has a 1-hour `expires_in` and a `Bearer` token, so the trigger is not shown to be reachable, and adopting the token would add a branch.
  - `low` `reject` `main.cpp:87-91`: only `auth_expired` reaches `status`, so a renewal that is rate limited or failing still shows `starting` — Same root cause as the `spotify_unavailable` row: the intent excludes `rate_limited` (story 1.12), and `spotify_unavailable` belongs to story 1.12's failure statuses.
  - `low` `patch` No test answers a failed or rate-limited renewal later than it was sent, so timing the wait from the send would pass every test — Fixed: added `TokenManagerTest.RetryWaitsCountFromTheReplyNotTheSend`. A failure answered at 10 s makes the renewal due at 11 s, and a 2 s `Retry-After` answered at 25 s makes it due at 27 s. The test fails on the reviewer's mutant and passes on the real code.
  - `low` `patch` Retry jitter never reaches an assertion, because every test passes `random = 0` — Fixed: added `UpstreamSchedulerTest.RenewalRetriesAreJittered`. A second failure with `random = 1000` gives `kWait` at +1999 ms and `kRefresh` at +2000 ms. The test fails on both mutants that drop the jitter (in `token_manager.cpp` and in `upstream_scheduler.cpp`) and passes on the real code.
  - `low` `reject` Nothing automated checks that `main.cpp` reports `status=auth_expired`, or its readiness check — Same as the `main.cpp` status row above. The filed `patch` disposition was weighed, but the proposed fix adds a public core function, so it cannot be a patch. The readiness check is `wifi.ready() && sntp.time_sync().trusted()` at `main.cpp:88`, correct by inspection.
  - `maybe-false` `defer` Renewal is never exercised on the device (firmware loop, real transport, live Spotify); the tests use a fake sender — There is no hardware in an unattended run. Settle it with the spec's manual checks on a provisioned Pico 2 W. Deferred as high (unverified).
  - `false` `reject` The token request's wire bytes (request line, `Host`, `Content-Length`) are never tested with this request — `spotify_tls_live_test.cpp:94-96` sends the same `POST /api/token` with the same `Content-Type` header to accounts.spotify.com through the unchanged `write_request`, and gets Spotify's HTTP reply. Only the body differs, and the dispatcher test pins it byte for byte.
  - `low` `reject` The replies are made up, not Spotify's real ones — Same root cause as the AD-13 fixtures row.
  - `false` `reject` No code actually replays a request after a 401 — The intent's Approach only has the scheduler allow one refresh and one replay per 401, and its out-of-scope list excludes API request sources (story 1.6). The scheduler tests cover these decisions.
  - `low` `reject` The `wifi.ready() && trusted()` readiness check in `main.cpp` is untested — Same root cause as the two `main.cpp` status rows above.
  - `false` `reject` Using one store as both `ConfigStore` and `ConfigWriter`, and the real flash write, happen only in untested `main.cpp` — `main.cpp` passes the one static `FlashConfigStore` for both roles. Its save path, including the aliasing case, is tested on fake flash, and the dispatcher's save timing is tested against the port. Nothing in the wiring is shown to be wrong.
  - `low` `reject` The `invalid_grant` restart is simulated with a fake store, and `status=auth_expired` is untested — The status part is the same as the `main.cpp` status row. The restart part is covered: `RestartAfterTheLatchTriesTheStoredTokenOnceMore` shows nothing is saved on the latch, and `FlashConfigStore`'s boot path has its own tests.
  - `false` `reject` Keeping Mongoose's output off USB rests only on the compile-time check — That check is enough. `mongoose.c:15050-15055` prints only when `MG_ENABLE_POSIX_FS` is set, the firmware compiles with `static_assert(MG_ENABLE_POSIX_FS == 0)`, and `src/` never calls `mg_log_set_fn`.
  - `low` `reject` The `.expose()` rule and AD-10 are checked only by search — Same root cause as the manual-greps row; the AD-10 scan of the new `src/` files is clean.
  - `false` `reject` "One request in flight" holds only because nothing else sends — In this build the dispatcher is the only sender. It sends only on `kRefresh`, which the scheduler withholds while anything is in flight, so AD-4 holds across the whole system.
  - `false` `reject` `ConfigWriter` now takes a `Secret` and refuses empty tokens instead of oversize ones, and the old test was replaced — The spec's task prescribes this. A `Secret` cannot hold more than 512 bytes, so the empty-token test replaces the oversize one.
  - `false` `reject` The transport's types moved into a new `UpstreamSender` base — The spec prescribes it. Behaviour is unchanged: the transport unit tests and the live TLS test pass.
  - `false` `reject` `Secret::matches()` reads token bytes without `expose()`, keeping the letter of the rule but not its spirit — It returns only a `bool`, so no bytes leave the `Secret`. The spec prescribes it so that core can compare tokens without `expose()`.
  - `false` `reject` The README now says Mongoose's output never reaches USB, reversing its earlier text — Confirmed at `mongoose.c:15050-15055` and by the firmware's `static_assert`; the earlier text was wrong.
  - `false` `reject` An empty request body is treated as `kNoConnection` — Design Notes prescribe it, and with a complete config `build_refresh_body` cannot produce an empty body.
  - `false` `reject` When the refresh after a 401 fails, the held request is dropped and renewals carry on with backoff — This is the intent's API 401 row: "If the refresh does not renew, the held request is dropped without a replay".
  - `false` `reject` After `kBusy` or `kNotTrusted`, the next loop pass retries about 10 ms later — This is the intent's "Send refused" row ("A later poll retries"). `kNotTrusted` cannot occur while `upstream_ready` includes time trust, `kBusy` lasts only while a connection closes, and rebuilding a body of at most 1.8 KB each pass costs almost nothing.
  - `false` `reject` Any failed status other than 200 prints `http_<code>` — This is the intent's "Other failed reply" row.

## Design Notes

**Split (AD-6, AD-4).** Core cannot include Mongoose or ports. So `TokenManager` decides what happens and when: the due time, validation, rotation, the latch and when a save is due. The adapters act: `token_endpoint` builds and parses, and `UpstreamDispatcher` sends, saves and prints. Only the dispatcher sends a token request, and only when the scheduler returns `kRefresh`. Story 1.5 has no API requests yet, so the 401 path is exercised through the scheduler API. Story 1.6 adds request sources.

**`TokenManager` API** (tests use these names):
- `kAccessTokenCapacity = 1024`.
- `Reply` holds:
  - `kind`: `kGranted`, `kInvalidGrant`, `kRateLimited` or `kFailed`;
  - `access_token` and `expires_in_s`;
  - `refresh_token`, where empty means omitted;
  - `retry_after_s`.
  
  Its views are valid only during the call.
- Methods:
  - `refresh_due(now)`, `refresh_started(now)`, `access_token_rejected()`, `authorized(now)` and `auth_expired()`;
  - `refresh_finished(reply, now, random)`, which returns a `Renewal`: `kRenewed`, `kFailed`, `kRateLimited` or `kAuthExpired`;
  - `retry_after_s()`, the wait that the last `kRateLimited` applied;
  - `access_token()` and `refresh_token()`, which return a `const Secret&`;
  - `persist_due()` and `persist_finished(bool saved)`.
- A granted reply is usable only when all of these hold. Otherwise it counts as `kFailed` and nothing changes.
  - Both tokens are visible ASCII without `"` or `\`. This also keeps CR and LF out of future headers.
  - The access token is 1–1024 bytes.
  - The refresh token is empty or 1–512 bytes.
  - `expires_in` is 60–86400.
- `refresh_due` is true when all of these hold:
  - the latch is not set;
  - a refresh token is held;
  - any Backoff or `Retry-After` wait has passed;
  - there is no access token, or the renewal time has passed.
- A failure keeps a still-valid access token. A success resets the Backoff.
- Saving:
  - A differing, non-empty reply token is adopted and marked unsaved.
  - After every renewal, `persist_due()` equals "unsaved".
  - `persist_finished(ok)` clears "due", and clears "unsaved" only when `ok` is true.
  - `invalid_grant` wipes both tokens and clears both flags.

**`UpstreamScheduler(TokenManager&)` API:**
- `next(now, request_waiting)` returns, in this order:
  - `kWait` when something is in flight or the latch is set;
  - `kRefresh` when a refresh is due;
  - `kReplay` when a request that got a 401 is held and access is authorized;
  - `kRequest` when a request is waiting, none is held, and access is authorized;
  - otherwise `kWait`.
- Other methods:
  - `refresh_sent(now)`;
  - `refresh_finished(reply, now, random)`, which drops the held request unless the result is `kRenewed`;
  - `request_sent()` and `request_failed()`;
  - `request_answered(http_status)`, which returns `kAwaitRefresh` for a first-attempt 401 (and calls `access_token_rejected()`), and otherwise `kDone`;
  - `holding()`.
- Story 1.5 always passes `request_waiting = false`.

**`parse_token_reply` rules:**
- `kGranted`: a 200 with string `access_token`, `token_type` equal to `Bearer` ignoring case, digits-only `expires_in`, and an optional string `refresh_token`. The tokens are the raw text between the quotes.
- `kInvalidGrant`: a 4xx other than 429 whose `error` is `invalid_grant`.
- `kRateLimited`: a 429 with a `Retry-After` of 1–9 digits.
- `kFailed`: anything else.

**USB lines** (each starts with `picoloco: `):
- `spotify token renewed`
- `spotify token renewal failed reason=<timeout|connection|http_<code>|unusable_reply>` (`unusable_reply` for any failed 200)
- `spotify token renewal rate limited retry_after_s=<wait>`
- `spotify authorization expired; reprovision the Pico`
- `refresh token saved`
- `refresh token save failed`

**Golden flow** (`UpstreamDispatcher::poll`):

```cpp
if (tokens_.persist_due()) {
  const bool saved = writer_.persist_refresh_token(tokens_.refresh_token());
  tokens_.persist_finished(saved);  // then print "saved" or "save failed"
}
const std::uint64_t now = clock_.now_ms();
if (!upstream_ready || scheduler_.next(now, false) != Next::kRefresh) return;
const auto body = build_refresh_body(store_.config().client_id, tokens_.refresh_token(), body_);
const auto sent = sender_.send(Host::kAccounts, "POST", "/api/token", kFormHeader, body, *this);
std::fill(body_.begin(), body_.end(), '\0');  // kAccepted: refresh_sent; kNoConnection: failed
```

**The latch lasts for one boot (RAM only).** A durable latch would need one of two things:
- a new record field, but AD-8 fixes the record as `{magic, layout_version, token_length, seq, config_generation, refresh_token, crc32}`, and the epic context says "Records hold only the refresh token";
- or persisting an empty token, which story 1.4's handoff forbids (spec-1-4 :360, "Story 1.5 must persist only a new, non-empty refresh token"; also :320). It would also boot as `unprovisioned` instead of `auth_expired`.

So after a same-generation restart, the Pico sends one more request and Spotify rejects it again. A new-generation boot replaces the record (AD-8) and recovers. This meets the PRD's "reauthorization rather than endless retries". It supersedes run 1's blocked spec (`spec-1-5-renew-spotify-access-and-handle-expired-authorization.md`), which stays untouched.

**The Mongoose log sink is silent.** The firmware uses `MG_ARCH_PICOSDK` without LFS, so `MG_ENABLE_POSIX_FS` is 0 and `mg_pfn_stdout` prints nothing. Mongoose therefore never echoes upstream bytes, including its hex dumps. README :88-93 says otherwise; this story corrects the README and adds the compile-time check.

**Storage.** Large state lives in objects with static storage: `Secret<1024>`, the ~1.8 KB body buffer and the store's config. `poll()` runs the flash write from the main loop, on top of story 1.4's ~4.7 KB flash-write stack peak against a 2 KB reservation. That is safe only while core 1 and stack guards stay unused (AD-2), so keep the dispatcher's frames small.

**Accepted limits:**
- No live Spotify or hardware run, and the fixtures are synthesized.
- Each request that gets a 401 gets its own refresh, even when 401s keep coming with fresh tokens.
- A token with JSON escapes, or longer than its capacity, makes the reply unusable.
- After the latch, every same-generation restart sends one rejected request.
- A rotated token is lost if power fails in the roughly 10 ms before the next `poll()` saves it.

## Verification

**Commands:**
- `C=~/.pico-sdk/cmake/v4.3.4/bin; $C/cmake --preset host && $C/cmake --build --preset host && $C/ctest --preset host` -- expected: the build succeeds and all tests pass, including `layering`.
- `C=~/.pico-sdk/cmake/v4.3.4/bin; $C/cmake --preset pico2_w && $C/cmake --build --preset pico2_w` -- expected: the firmware compiles and links, and the flash-reserve check passes.
- `grep -rn "\.expose()" src` -- expected: matches only in `wifi_link.cpp`, `flash_config_store.cpp` and `token_endpoint.cpp`.
- `grep -rn "client_secret\|mg_log_set_fn" src` -- expected: no matches.

**Manual checks (if no CLI):**
- These need a provisioned Pico 2 W; there is no hardware in an unattended run.
  - After `time synced`, expect `spotify token renewed`. When Spotify rotates the token, also expect `refresh token saved`.
  - Revoke the app's access in the Spotify account and restart. Expect `spotify authorization expired; reprovision the Pico` and `status=auth_expired`, with no further renewal lines.

## Auto Run Result

Status: done

**Summary.** A provisioned Pico now exchanges its refresh token for a RAM-only Spotify access token once Wi-Fi is up and time is trusted, and renews it 300 s early (or halfway through a short lifetime). It saves a replacement refresh token from the main loop, retries with `core::Backoff` or a usable `Retry-After`, and latches `auth_expired` for the rest of the boot on `invalid_grant`. The work splits between core and adapters:
- **Core decides.** `core::TokenManager` handles token state, timing, validation, rotation and the latch. `core::UpstreamScheduler` keeps one request in flight with the refresh first, and allows one refresh and one replay per 401.
- **Adapters act.** `token_endpoint` builds the PKCE refresh body and parses replies; it is the only new `expose()` site. `UpstreamDispatcher` sends, saves and prints only the six fixed USB lines.
- **Firmware.** `main.cpp` wires these in with static storage, reports `status=auth_expired`, and refuses to compile unless `MG_ENABLE_POSIX_FS` is 0.

**Files changed**
- `CMakeLists.txt` — adds the two core sources to `picoloco_core` and the endpoint and dispatcher to the firmware.
- `README.md` — the six new USB lines; a corrected Mongoose paragraph (its log never reaches USB on the firmware); a Configuration note on replaced tokens and per-Pico authorization; a new `### Spotify access` section covering renewal, saving, backoff, `Retry-After`, the 6-month token lifetime, `http_400`, `auth_expired` and recovery.
- `src/core/secret.hpp` — `Secret::matches()`, for exact comparison without `expose()`.
- `src/core/token_manager.{hpp,cpp}` (new) — token state, renewal timing, reply validation, rotation and save bookkeeping, and the per-boot `invalid_grant` latch.
- `src/core/upstream_scheduler.{hpp,cpp}` (new) — one in flight, refresh first, one refresh then one replay per first-attempt 401.
- `src/ports/config_writer.hpp` — `persist_refresh_token` takes a `Secret`; documents the refusal of an empty token and the contract for a failed store.
- `src/adapters/store/flash_config_store.{hpp,cpp}` — implements the new signature, refuses an empty token without touching flash, and no longer makes a local copy.
- `src/adapters/spotify/upstream_sender.hpp` (new) — abstract sender holding the transport's shared types and `send` contract.
- `src/adapters/spotify/upstream_transport.hpp` — derives from `UpstreamSender`; behaviour unchanged.
- `src/adapters/spotify/token_endpoint.{hpp,cpp}` (new) — URL-encoded refresh body in a 1780-byte buffer, and classification of replies.
- `src/adapters/spotify/upstream_dispatcher.{hpp,cpp}` (new) — sends due renewals, saves from `poll()` only, zeroes the body after `send`, prints fixed lines.
- `src/app/main.cpp` — static store, transport, `TokenManager`, scheduler and dispatcher; `dispatcher.poll()` after each `mg_mgr_poll`; the `auth_expired` status; the `MG_ENABLE_POSIX_FS` `static_assert`; a reworded log comment.
- `tests/CMakeLists.txt` — the new core tests in `host_tests`, and a Mongoose-linked `spotify_renewal_test` target with `PICOLOCO_FIXTURES_DIR`.
- `tests/core/secret_test.cpp`, `tests/core/token_manager_test.cpp` (new), `tests/core/upstream_scheduler_test.cpp` (new) — core tests, including the two added in review.
- `tests/adapters/token_endpoint_test.cpp` (new), `tests/adapters/upstream_dispatcher_test.cpp` (new) — body and parser tests, and dispatcher tests that check stdout holds only the fixed lines and no marker values. Includes the restart-after-latch test added for the matrix audit.
- `tests/adapters/flash_config_store_test.cpp` — `Secret` call sites; the empty-token refusal replaces the oversize test.
- `tests/fakes/fake_upstream_sender.hpp`, `tests/fakes/fake_config_writer.hpp` (new) — the fakes.
- `tests/fixtures/spotify/token_*.json` (new) — four synthesized fixtures holding only fake values.
- `docs/implementation-artifacts/spec-1-5-renew-spotify-access-and-handle-expired-authorization.md` — run 1's blocked spec, committed unchanged.

**Review findings** (first pass; 40 findings: high 0, medium 2, low 20, false 15, maybe-false 3)
- Patches applied (7):
  - README: the 6-month refresh-token lifetime (medium).
  - README: recovery from `reason=http_400`.
  - README: the compiled token is outdated once `refresh token saved` appears, and two Picos must not share one token.
  - README: "forgets both tokens" reworded.
  - `config_writer.hpp`: comment on a failed store corrected.
  - Test `TokenManagerTest.RetryWaitsCountFromTheReplyNotTheSend`.
  - Test `UpstreamSchedulerTest.RenewalRetriesAreJittered`.
- Deferred (3 entries, in frontmatter `deferred`):
  - The planning docs (AD-6, story 1.5 AC4, story 1.12 AC4) still describe a durable latch. Medium.
  - A request held after a 401 waits out any pending retry wait before its replay. Medium (unverified); a story 1.6 concern.
  - No end-to-end run on a provisioned Pico 2 W. High (unverified); settled by the spec's manual checks.
- Rejected (29), with their recorded reasons:
  - Malformed or cut-off 200 accepted (blind and edge-case reports) — low: reachable only through a 200 framed by connection close and cut mid-body, and the rotated token cannot be recovered whichever way the reply is classified. The fix would add a guard.
  - Secret rules and AD-10 checked only by grep (blind and intent-alignment reports) — low: they hold today; enforcing them needs new tooling.
  - `main.cpp` status mapping and readiness check untested (blind, verification-gap and two intent-alignment reports) — low: correct by inspection over host-tested predicates; a host test needs a new public core seam.
  - Fixtures not captured from Spotify (blind and intent-alignment reports) — low: they match Spotify's documented replies, and capturing a real grant needs `config.local`, which the intent forbids reading.
  - No `spotify_unavailable` or `rate_limited` status (blind and edge-case reports) — low: story 1.12's failure-status work, and `rate_limited` is excluded by the intent.
  - Only stdout captured — low: nothing writes to stderr.
  - Unusable grant discards a valid rotated token — low: the intent requires "Tokens stay unchanged", and the trigger is not shown to be reachable.
  - Flash wear — false: 1-hour tokens mean about 13 erases per sector per day.
  - `Retry-After` of 10 or more digits — false: the intent defines 1–9 digits.
  - Wire bytes untested — false: the live TLS test sends the same request line, host and header.
  - No replay sent — false: API request sources are out of scope by the intent.
  - Store used in both roles — false: wiring correct, and both halves are tested.
  - Mongoose's USB silence rests on the compile-time check — false: that check is sufficient (confirmed in `mongoose.c`).
  - One-in-flight only because nothing else sends — false: AD-4 holds in this build.
  - Changes prescribed by the spec, wrongly flagged (`ConfigWriter` signature and test, `UpstreamSender`, `Secret::matches`, the README's Mongoose text, an empty body treated as `kNoConnection`) — false.
  - Behaviours the intent's matrix prescribes, wrongly flagged (held request dropped when its refresh fails, retry on the next poll after a refused send, `http_<code>` for any failed status other than 200) — false.
- Follow-up review recommended: `false`. Patched entries by verdict: high 0, medium 1, low 6. No patched entry was high, and fewer than two were medium.

**Verification performed**
- `cmake --preset host`, `cmake --build --preset host`, `ctest --preset host`: 173/173 pass, including `layering`, `check_layering`, `check_flash_reserve`, the new core, endpoint and dispatcher tests, and the three added during this run.
- `cmake --preset pico2_w`, `cmake --build --preset pico2_w`: a clean rebuild (131/131 steps) and the rebuild after the patches both link. `check_flash_reserve` reports the image ending at `0x1006b3ac`, clear of the config sectors at `0x103FD000`, and the `MG_ENABLE_POSIX_FS == 0` `static_assert` compiles.
- `grep -rn "\.expose()" src`: only `wifi_link.cpp`, `flash_config_store.cpp` and `token_endpoint.cpp`. `grep -rn "client_secret\|mg_log_set_fn" src`: no matches. An AD-10 scan of the new `src/` files (heap, `std::string`, `std::vector`, `std::function`, exceptions, RTTI): clean.
- Matrix audit: all 12 matrix rows have passing tests. `UpstreamDispatcherTest.RestartAfterTheLatchTriesTheStoredTokenOnceMore` was added for the `invalid_grant` row's restart clause.
- Mutation check: three reviewer mutants (waits timed from the send, and jitter dropped in either core class) each fail a new test. Sources were restored byte for byte.
- AC 5, checked by inspection: `main.cpp` sets `status=auth_expired` once latched, `report_status` prints it every 5 s, and the scheduler sends nothing more (tested).
- Hardware manual checks were not run; there is no Pico 2 W in an unattended run.

**Residual risks**
- No live Spotify or hardware run (deferred).
- The latch lasts one boot: each same-generation restart sends one rejected request, and the planning docs are not reconciled (deferred).
- A replacement refresh token is lost if power fails in the roughly 10 ms before `poll()` saves it. After a failed save, a restart returns to the previously saved token.
- The flash-write stack peak from story 1.4 (about 4.7 KB against a 2 KB reservation) stays safe only while core 1 and stack guards are unused (AD-2).
- The timing of a held 401 request (deferred) needs review when story 1.6 adds request sources.
- `docs/implementation-artifacts/sprint-status.yaml` still lists story 1.5 as `backlog`; this workflow does not update it.
