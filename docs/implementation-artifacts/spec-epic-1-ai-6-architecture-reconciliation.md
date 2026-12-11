---
title: 'Epic 1 AI-6 architecture reconciliation'
type: 'chore'
created: '2026-12-11'
status: 'done'
route: 'oneshot'
review_loop_iteration: 0
context: []
---

<frozen-after-approval reason="requested AI-6 reconciliation and related sprint progress note">

## Intent

**Problem:** The architecture spine and Epic 1 acceptance criteria no longer match implemented error handling, JSON string decoding, cross-origin request handling, and forced polling behavior. The sprint record also does not distinguish the completed AI-4 fixes from the pending Pico-only R4 re-test.

**Approach:** Reconcile the architecture spine and Epic 1 documentation with the verified implementation, including the trust boundary and minimum forced-poll gap. Record R5 and R12 as implemented, keep AI-4 open for R4 hardware verification, and mark AI-6 complete after reconciliation.

</frozen-after-approval>

## Implementation Notes

- Reconciled `ARCHITECTURE-SPINE.md` and `epics.md` with the implemented optional-error convention, JSON string-decoding exception, cross-origin request guard, 2.5 s per-kind forced-poll gap, and Spotify acceptance wording.
- Updated sprint status: AI-6 is done; AI-4 remains open with R5/R12 recorded as implemented and the Pico R4 stress re-test pending.
- Content review found and corrected a duplicated AD-5 paragraph, clarified that markerless cross-origin POSTs reach the server but cannot execute commands, and aligned FR9 with AD-3's poll limits.

## Review Triage Log

- medium — Duplicate AD-5 snapshot paragraph could drift from the API contract; removed the duplicate.
- low — Spec remained `ready-for-dev` after its implementation and AI-6 status update; marked the spec `done`.
- medium — Trust-boundary wording could imply cross-origin requests never reach the server; clarified that markerless POSTs are rejected before side effects and marked requests require an unapproved preflight.
- low — FR9 did not name the Sync minimum-gap and active `Retry-After` behavior; aligned it with AD-3.
