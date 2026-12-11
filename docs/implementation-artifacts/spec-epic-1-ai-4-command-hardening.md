---
title: 'Epic 1 AI-4: block cross-origin commands and bound forced polling'
type: 'bugfix'
created: '2026-12-11'
status: 'done'
route: 'dispatch'
review_loop_iteration: 0
baseline_commit: '5da87239a60ee241623fe88c70ce11691b694e9a'
context:
  - '{project-root}/docs/implementation-artifacts/epic-1-context.md'
  - '{project-root}/docs/implementation-artifacts/spec-epic-1-ai-4-console-reload-reliability.md'
---

<frozen-after-approval reason="requested remediation for the two remaining AI-4 findings">

## Intent

**Problem:** A website opened in a LAN browser can cause cross-origin simple POSTs to control PicoLoco. Repeated Syncs or accepted commands can also pull Spotify polls forward at request round-trip speed and trigger a shared 429 wait.

**Approach:** Require a custom request header on every supported mutating console API POST so browsers must pass a CORS preflight that PicoLoco does not approve. Bound forced polling to the existing playback cadence, coalescing repeats without bypassing Spotify's `Retry-After`.

## Boundaries & Constraints

**Always:** Same-origin console POSTs keep working; rejected requests have no command, Sync, or debug-hang side effect. GET APIs and JSON v1 response shapes remain unchanged. Preserve one upstream request at a time, in-flight absorption, the 60 s reader window, blocked statuses, normal poll cadence, and Spotify's shared `Retry-After`.

**Never:** Treat the custom header as a secret or device authentication; add CORS approval, credentials, or a new API version; throttle regular scheduled polls independently of the forced-poll rule; let Sync shorten a pending Spotify `Retry-After`.

## I/O & Edge-Case Matrix

| Scenario | Input / State | Expected Output / Behavior | Error Handling |
|----------|--------------|---------------------------|----------------|
| Same-origin command | Console POST includes `X-PicoLoco-Request: 1` | Existing command response and behavior | Existing validation errors unchanged |
| Cross-origin simple POST | Mutating API POST without the required header | Empty 403; no command or poll is queued | No CORS permission is returned |
| Cross-origin fetch preflight | OPTIONS for a mutating API route | No successful CORS preflight; browser does not send its POST | No `Access-Control-Allow-Origin` |
| Repeated forced refresh | Sync/accepted-command triggers recur inside 2.5 s of a poll of that kind | Repeated triggers coalesce; next forced poll is no earlier than 2.5 s after its previous send | A shared Retry-After remains the lower bound |
| Poll in flight | Sync/accepted command arrives while that kind is in flight | In-flight poll absorbs it; no duplicate is queued | Existing settle/backoff behavior remains |
| Initial and regular cadence | First reader starts polling or normal poll becomes due | Existing startup and 2.5 s playback / 10 s device cadence is preserved | No artificial initial delay |

</frozen-after-approval>

## Code Map

- `src/adapters/http/console_server.cpp` -- `answer()` routes supported POSTs; guard recognized mutating routes before queueing or calling `sync()`. Return a bodyless 403 with no CORS headers for a missing/invalid marker. Add marker to same-origin POSTs in `web/transport.mjs` and `web/modes.mjs`; current browser helper calls `window.fetch` directly.
- `tests/adapters/console_server_test.cpp` -- `post()` builds raw requests; update it for authorized requests and add missing-header / OPTIONS cases that verify no side effect and no CORS grant.
- `tests/web/console_test.mjs` -- fake fetch records request options; tests around command and Sync options should assert the marker is sent.
- `src/core/poller.hpp/.cpp` -- `kPollDelayMs` is 2500 ms; `poll_now()` currently moves both due times to now (or the Retry-After). Track each poll kind's last send and clamp only forced scheduling. Leave normal due checks and settle-based cadence unchanged.
- `tests/core/poller_test.cpp` -- fake-clock tests already cover `poll_now`, in-flight absorption, cadence and Retry-After; extend these for playback and device minimum gaps and repeated triggers.
- `README.md` -- document the required marker for mutating API POSTs and explain that it is a browser cross-origin safeguard, not authentication.
- `docs/planning-artifacts/architecture/architecture-picoloco-2026-11-29/ARCHITECTURE-SPINE.md` -- AD-3 and the R5 trust boundary become stale; George owns this follow-up (AI-6), so do not edit it here.

## Tasks & Acceptance

**Execution:**
- [x] `src/adapters/http/console_server.cpp` and `web/{transport,modes}.mjs` -- reject mutating POSTs without the marker and send it from the console, preventing browser cross-origin writes without granting CORS.
- [x] `tests/adapters/console_server_test.cpp` and `tests/web/console_test.mjs` -- cover accepted same-origin writes, denied simple POSTs, denied preflight and no side effects.
- [x] `src/core/poller.hpp` and `src/core/poller.cpp` -- clamp Sync/accepted-command forced polls to at least 2500 ms between sends of the same poll kind, while preserving cadence, in-flight absorption and Retry-After.
- [x] `tests/core/poller_test.cpp` -- prove minimum gaps, repeat coalescing, in-flight behavior and Retry-After under fake time.
- [x] `README.md` -- document the marker and poll throttle so API users understand the behavior.

**Acceptance Criteria:**
- Given a mutating API route, when a POST lacks `X-PicoLoco-Request: 1`, then it answers 403 without queueing work; when the console sends the header, existing behavior is preserved.
- Given a cross-origin browser request, when its preflight is sent, then PicoLoco grants no CORS access and the browser cannot issue the mutating POST.
- Given repeated Sync or accepted-command triggers, when a poll of that kind was sent less than 2500 ms ago, then the poll is not made due before the 2500 ms boundary; normal startup and Retry-After behavior remain intact.

## Implementation Notes

- Mutating `/api/` routes require the exact marker on POST; their OPTIONS preflights are answered 403 without CORS headers. The console sends the marker on command and Sync fetches; `verify_pico` sends it for its API POST probes.
- Forced playback and device polls use separate last-send timestamps. A 401 replay refreshes its timestamp too, so another forced poll cannot use the original attempt to evade the gap.
- Host verification passed 591/591 tests; the `pico2_w` Release build passed firmware checks (523,272 B flash image; 47,256 B static RAM). Hardware behavior was not exercised.

## Spec Change Log

## Review Triage Log

| # | Source | Finding | Verdict | Route / evidence |
|---|--------|---------|---------|------------------|
| 1 | blind | Forced polling docs imply devices always go first | low | patch — README now states that device priority applies when both polls are due, and describes the ordered queue as due polls. |
| 2 | blind | Mutating-route list could become stale | false | The current routes are recognized by the shared guard and covered by tests; only a hypothetical future omission was described. |
| 3 | blind | Forced device Retry-After lacks direct coverage | false | `DevicePollRateLimitHoldsBothPolls` exercises `poll_now()` after a device 429 and proves both kinds wait for the shared `Retry-After`. |
| 4 | blind | A later device force after settle lacks send-gap coverage | false | `PollNowBoundsBothPollKindsAndInFlightPollsAbsorbIt` checks a later device force against the most recent send boundary. |
| 5 | blind | Verification fake rejects unsupported POSTs unlike production | false | The fake's marker check is limited to `/api/volume` and `/api/debug/hang`; other POST paths return 404, matching the production guard's exact route matching. |
| 6 | blind | Empty implementation/change-log sections need filling | false | These sections are optional; the requested verification and implementation are documented elsewhere, and this build's spec is not to be edited to address review suggestions. |
| 7 | blind | Verification section needs more run details | false | It specifies required gates; actual outcomes are reported in the handoff, so changing the spec is not necessary to establish the result. |
| 8 | blind | Architecture follow-up should be linked | false | The Code Map explicitly identifies the AD-3/trust-boundary follow-up as AI-6 and says not to edit that document here. |
| 9 | edge | Refusal slots return 503 for markerless mutating POSTs | false | The markerless/preflight guard runs before the refusal-slot response, and `MarkerlessMutatingPostIsForbiddenEvenInARefusalSlot` confirms a bodyless 403. |
| 10 | verification-gap | OPTIONS behavior is only tested on Sync | false | `MutatingPostsRequireMarkerAndOptionsAreNotCorsApproved` iterates every supported mutating route, including the debug route when enabled. |
| 11 | blind | README implies cross-origin simple POSTs are not sent | low | patch — README now distinguishes simple POSTs, which can reach the server but are rejected without side effects, from custom-header requests blocked at preflight. |
| 12 | blind | README omits the fallback from the shared rate-limit lower bound | low | patch — README now documents that the shared wait comes from `Retry-After` or fallback backoff. |
| 13 | blind | “Accepted commands” could mean console-accepted rather than Spotify-accepted | false | The forced poll follows Spotify's successful command response; README explicitly says “Once Spotify accepts a command,” so no behavioral ambiguity is exposed. |
| 14 | blind | Acceptance criteria do not separately name an invalid marker | false | “Lacks `X-PicoLoco-Request: 1`” covers invalid values; the server and regression test reject `true` as well as a missing marker. |
| 15 | blind | Markerless POST test omits an Origin header | low | patch — the shared markerless-request helper now includes an untrusted Origin, exercising the simple cross-origin POST path. |
| 16 | blind | No markerless unknown-route POST regression test | low | patch — added a test that an unrecognized markerless POST remains 404; the route guard matches only recognized mutating paths. |
| 17 | blind | Unsupported methods on `/api/sync` lack coverage | false | `OnlyPostAsksForASync` already asserts GET, PUT, and DELETE return 404. |
| 18 | blind | README has no copyable curl example for the marker | low | rejected — direct clients are told the exact required header; an example is a documentation convenience, not a demonstrated defect. |
| 19 | edge | Send-gap deadline can overflow near `UINT64_MAX` | low | rejected — the uptime-millisecond clock cannot approach this boundary in realistic device use, and an overflow guard would add unreachable-state complexity. |
| 20 | verification-gap | Device 401 replay lacks forced-gap regression coverage | medium | patch — added an integration assertion that a forced device poll is not due until 2.5 seconds after the replay send. |

## Design Notes

The marker header is intentionally public: browsers cannot attach it to a cross-origin request without preflight, while PicoLoco grants no preflight. It is not a credential and does not stop non-browser LAN clients. The 2500 ms forced-poll floor reuses the established playback cadence; per-kind timestamps preserve the startup pair of polls and avoid throttling the regular scheduler.

## Verification

**Commands:**
- `cmake --preset host && cmake --build --preset host && ctest --preset host` -- all registered tests pass.
- `cmake --build --preset pico2_w` -- firmware target and size checks pass.
