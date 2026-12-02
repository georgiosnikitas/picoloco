---
title: 'Story 1.5: Renew Spotify access and handle expired authorization'
type: 'feature'
created: '2026-12-02'
status: 'blocked'
baseline_revision: 'd3b61af8ad434c0867c6bc74cb10383640b7233d'
review_loop_iteration: 0
followup_review_recommended: false
context:
  - '{project-root}/docs/implementation-artifacts/epic-1-context.md'
warnings: [oversized]
deferred: []
---

<intent-contract>

## Intent

**Problem:** The firmware can read and preserve a provisioned refresh token, but cannot exchange it for access tokens, renew authorization, or report expired authorization truthfully.

**Approach:** Add a host-testable token lifecycle and an asynchronous Spotify refresh adapter, integrated into the existing reactor. Preserve rotated refresh tokens through `ConfigWriter` and expose only redacted authorization status.

## Boundaries & Constraints

**Always:**
- Keep access tokens RAM-only. Refresh 300 seconds before expiry using monotonic time.
- Gate TLS requests on networking and trusted time; preserve verified TLS, ten-second deadlines, and single-flight upstream work.
- Permit one refresh and one replay per API operation after a 401, never an unlimited retry loop.
- Persist only a nonempty, changed replacement refresh token. Retain the current token when Spotify omits a replacement.
- Latch `invalid_grant` until boot with a new provisioning generation, as the cached epic requires.
- Preserve fixed-capacity application data and core/ports layering. Core policies receive values; adapters orchestrate ports.
- Keep secrets, generations, and upstream bodies out of logs and public status.

**Never:**
- Add playback endpoints, a web console, or unrelated recovery features.
- Treat authorization success as confirmed playback.
- Weaken the generation-gated latch to a runtime-only latch without an explicit decision.
- Encode authorization failure by corrupting a record or substituting an empty/sentinel refresh token.

## I/O & Edge-Case Matrix

| Scenario | Input / State | Expected Output / Behavior | Error Handling |
|----------|--------------|---------------------------|----------------|
| Startup | Provisioned; networking and time ready | Exchange the stored refresh token for a RAM access token | No dispatch before readiness |
| Rotation | Successful refresh includes a changed token | Persist through `ConfigWriter` | Persistence failure must remain observable |
| No rotation | Replacement omitted or unchanged | Retain token without a flash write | Reject malformed response fields |
| API 401 | First unauthorized result for an operation | One refresh, then at most one replay | A second 401 terminates that operation |
| Invalid grant | Spotify rejects the refresh grant | Authorization-required, including after unchanged-generation restarts | Durable representation is unresolved |

</intent-contract>

## Code Map

- `src/core/secret.hpp:11` -- fixed-capacity secrets; failed assignment clears the old value.
- `src/core/provisioned_config.hpp:11` -- client ID, refresh token, and 32-byte generation.
- `src/core/config_record.hpp:15` -- version-1 record stores generation and refresh token, not an authorization latch.
- `src/core/config_boot.cpp:22` -- resolves stored versus compiled configuration by generation.
- `src/ports/config_writer.hpp:16` -- token-only persistence API; `ConfigStore` is read-only.
- `src/adapters/store/flash_config_store.cpp:100` -- updates effective configuration only after successful persistence; unchanged-token calls still write.
- `src/core/backoff.hpp:7` -- existing jittered one-to-sixty-second retry policy.
- `src/adapters/spotify/upstream_transport.cpp:80` -- existing asynchronous, verified transport; admission is currently per host, not global.
- `src/app/main.cpp:50` -- composition root and USB status; transport is not yet instantiated.
- `tools/check_layering.py:36` -- core cannot include ports.
- `tests/CMakeLists.txt:14` -- core test registration; adapter patterns begin at the existing transport target.

## Tasks & Acceptance

Implementation remains gated by the storage-contract decision below.

**Execution:**
- [ ] `src/core/token_manager.hpp` and `.cpp` -- add pure lifecycle policy and bounded completion types.
- [ ] `src/core/authorized_request.hpp` -- add the per-operation refresh/replay budget without playback endpoints.
- [ ] `src/ports/spotify_auth.hpp` -- define an asynchronous, typed refresh exchange.
- [ ] `src/adapters/spotify/refresh_client.hpp` and `.cpp` -- encode the refresh form and validate bounded responses.
- [ ] `src/adapters/spotify/token_service.hpp` and `.cpp` -- orchestrate readiness, completions, persistence, and safe status.
- [ ] `src/adapters/spotify/upstream_transport.hpp` and `.cpp` -- enforce global request exclusion while preserving connection lifetimes.
- [ ] `src/app/main.cpp`, `CMakeLists.txt`, `tests/CMakeLists.txt`, and `README.md` -- wire the service, register focused lifecycle/adapter tests, and document actual behavior.

**Acceptance Criteria:**
- Given the running firmware, when authorization changes, then USB output reports redacted authorization state without implying playback success.
- Given trusted-time or network unavailability, when the reactor runs, then no token exchange bypasses those gates and local status remains responsive.
- Given an `invalid_grant` followed by an unchanged-generation restart, when firmware starts, then no refresh is attempted; a new-generation boot enables authorization again.

## Spec Change Log

## Review Triage Log

## Design Notes

### Planning blocker: durable invalid-grant state

The cached epic requires a latch until a new-generation boot. The existing record, boot resolver, and token-only write port cannot distinguish a previously rejected grant from an ordinary restart. A RAM-only latch loses that distinction.

The unanswered question is whether this story is authorized to extend the persistent record/port contract, including compatibility with existing version-1 records, or whether the generation-gated recovery requirement must first be revised. These alternatives have different observable restart behavior. No decision was found in the prior story/follow-up, deferred-work ledger, or recent session summaries.

No record migration, hidden marker, or weaker recovery rule has been selected. This draft is not ready for development.

## Verification

- Planning used the valid cached epic and completed story-1.4 continuity; no raw planning documents were loaded.
- Git metadata refresh succeeded and the working tree was clean at baseline.
- A synchronous read-only context investigation identified the missing durable-state representation.
- No firmware, host tests, account requests, or hardware checks were run: runtime implementation has not started.

## Auto Run Result

Status: blocked
Blocking condition: intent gap

The ready-for-development self-review failed the sufficient/coherent criteria: the generation-gated invalid-grant latch requires durable authorization state, but the established record and write port only represent the refresh token. An explicit storage-contract/compatibility decision or a revised recovery requirement is needed before implementation.

Unanswered question: may story 1.5 extend the persistent authorization record and ports, with a defined compatibility policy for version-1 records, to preserve the latch across unchanged-generation boots?

Evidence: `docs/implementation-artifacts/epic-1-context.md:43-44`, `src/core/config_record.hpp:15`, `src/core/config_boot.cpp:22`, and `src/ports/config_writer.hpp:16`.

Only this planning/result document was added. Source code, persistent storage, sprint status, and existing specifications were left unchanged. Implementation and review were not dispatched; no runtime validation is claimed.
