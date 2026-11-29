# Input reconciliation: finalized picoloco brief

**Input:** [brief.md](../../briefs/brief-picoloco-2026-11-29/brief.md), with its sibling [addendum.md](../../briefs/brief-picoloco-2026-11-29/addendum.md) as supporting context.
**Compared against:** [prd.md](./prd.md) and [addendum.md](./addendum.md).
**Scope:** hobby-sized, approximately two-page PRD; implementation detail belongs in the addendum. This extract records differences only; it does not change either target document.

## Confirmed overrides — not gaps

- **Optional external artwork:** User approval supersedes the brief's absolute “without any external network request” criterion. NFR-5 and the target addendum preserve local essential assets and fallback artwork while allowing optional Spotify artwork.
- **Production startup in Live mode:** User approval establishes FR-8's Live default; Simulator remains available and cannot control playback. A different mockup startup default is not a contradiction.
- **Fast path:** User approval supports the compact requirements and downscaled user journeys. Missing enterprise-style personas, research, or long-form planning sections are not omissions.

## Coverage

| Source intent | Target coverage | Assessment |
|---|---|---|
| Bare Pico 2 W, constrained hardware challenge, not a Spotify-app replacement | Purpose; NFR-1; confirmed technical context | Covered, including RAM/flash budgets and no always-on relay. |
| Household/guest LAN access, one provisioned account, no console login | Users; FR-11; NFR-5; scope | Covered; shared-control trust boundary remains explicit. |
| Now playing, transport/shortcuts, volume/mute, device selection | FR-1–FR-6 | Covered, with clearer idle/capability handling and real-state confirmation. |
| Mockup look and behavior, themes, responsive console, debug drawer | FR-7–FR-10; NFR-4; mockup integration notes | Covered, except the approved startup override; accidental mockup races/false successes are correctly not requirements. |
| Approximately 2.5-second polling and credentials hidden from browsers | FR-9–FR-10; NFR-5 | Covered; non-overlapping polls and diagnostic redaction strengthen the intent. |
| PC PKCE/loopback provisioning, refresh and rotation, reauthorization | FR-11–FR-12; confirmed context; verified Spotify behavior | Covered; six-month lifetime and omitted replacement-token handling are in the addendum. |
| Configuration and extension-led deployment | FR-11; scope; suggested configuration storage | Functional intent mostly covered; deployment-reset semantics differ below. |
| No active/restricted device, rate limits, days unattended, watchdog | FR-5; FR-13; NFR-2–NFR-3; SM-1–SM-2 | Covered. The 48-hour interpretation of “days” is explicitly an unconfirmed test assumption. |
| Scope exclusions, selective JSON/TLS feasibility, discovery fallback | Scope; deferred verification; implementation/test notes | Covered. Additional seeking/shuffle/repeat exclusions do not remove a feature listed in the brief; the supporting endpoint list alone does not make seeking required. |

## Meaningful gaps and differences

1. **Configuration authority and fresh-deploy behavior are softened.** The brief's *Key decisions* makes compiled `config.local` defaults, one reserved 4 KB sector, and “each fresh deploy overwrites the saved values” explicit. The source addendum labels the layout suggested and ties reset to a changed build identifier. The target makes format/layout/build integration suggestions and only requires a deployment with *intentionally changed configuration* to supersede saved values. Moving implementation detail out of the PRD is appropriate, but these are not identical reset rules: an unchanged redeploy may retain a rotated token under the target wording. Preserve the distinction in downstream architecture rather than silently treating the original rule as satisfied. Similarly, lwIP/mbedTLS moves from a named brief decision to proposed components in the target addendum.

2. **Development Mode constraints are not carried forward explicitly.** Premium/Duo, rate-limit backoff, and authorization recovery are covered, but the brief's five-allowlisted-user cap and its supporting addendum's distinction between developer-account quota exhaustion and rolling rate limits are absent. This is supporting platform context, not a reason to add household accounts or expand the PRD: household users still share one provisioned account. Retaining the eligibility/quota caveat in the target addendum would avoid implying all 429 conditions are ordinary transient throttling.

3. **The playful learning outcome is less explicit.** The PRD preserves the polished mockup, constrained-hardware challenge, and hobby framing, so there is no major visual/feel gap. However, the brief's success criterion “fun to build” and learning TLS, HTTP, and JSON becomes implicit while success measures emphasize reliability and truthful commands. A short qualitative success statement could retain that personal motivation without introducing business metrics or additional requirements.

## Overall

The combined PRD and addendum cover the brief's core product intent. The three differences above are bounded clarification/context gaps, not grounds for expanding the hobby scope. The artwork and Live-mode differences are authorized overrides; Fast path justifies the concise treatment.
