# Validation Report — picoloco

- **DESIGN.md:** `docs/planning-artifacts/ux-designs/ux-picoloco-2026-11-29/DESIGN.md`
- **EXPERIENCE.md:** `docs/planning-artifacts/ux-designs/ux-picoloco-2026-11-29/EXPERIENCE.md`
- **Run at:** 2026-11-29T20:28:03+02:00

## Overall verdict
The pair can serve as a contract. Sources resolve, the state model is thorough and honest (pending, accepted and confirmed are kept apart, and every PRD failure mode has a state), DESIGN.md follows canonical order, and every {path} reference resolves. The main weakness was theme mapping in the component tokens: three different light/dark conventions were mixed, and at least one Latte value (active device tint) was missing, so a coder building Latte would have to guess. The rest is naming drift and small gaps in behavior rows. For a hobby project, one high finding and a handful of mediums is a good result; nothing blocks story work.

**Resolution.** After the review the spines were updated: Latte siblings now exist for all component tokens (including the device-card-active Latte tint and the play-key hover in Latte), which closes the high finding; slash-joined pairs are split into -latte keys; font stacks are inlined; active-device color semantics are settled; "controls disabled" is defined; Diagnostics drawer naming is unified; and 44px touch targets are set. Remaining low findings are accepted at hobby scale. Still open: the mediums on flow coverage of FR-4/7/8/9, flow failure lines, sky/gold fallback-artwork tokens, behavior rows for Progress card / Now Playing stage / Status LED, the transport confirmation toast, and the naming drift beyond the Diagnostics drawer.

## Category verdicts
- Flow coverage — adequate
- Token completeness — adequate
- Component coverage — adequate
- State coverage — adequate
- Visual reference coverage — strong
- Bloat & overspecification — strong
- Inheritance discipline — adequate
- Shape fit — strong

## Findings by severity

### Critical (0)
None.

### High (1)
**[Token completeness]** — No rule for resolving component tokens in Latte; one Latte value missing (DESIGN.md L183–204)
*Status: resolved.* device-card-active.background had only the Macchiato tint; the mockup's Latte rgba(136,57,239,0.12) was gone. play-key, toast, fader-cap and focus-ring referenced only Macchiato colors; only some carried -latte siblings. colors.play-hover-latte was defined but unreferenced. Downgraded from critical: blast radius is one card tint plus guesswork in Latte on a hobby build.
Fix: State a Latte resolution rule above components; add device-card-active.background-latte and play-key.hover-latte.

### Medium (11)
**[Flow coverage]** — FR-4, FR-7, FR-8 and FR-9 appear in no Key Flow (EXPERIENCE.md L38)
*Status: open.* Mute, theme toggle, Live ↔ Simulator and manual Sync are never exercised, yet IA claims "every region appears in a flow below".
Fix: Soften the IA claim, or add a short Flow 5 (George demos the console: theme T, opens Debug, switches to Simulator, sees the Simulator tag, switches back to Live).

**[Flow coverage]** — Failure paths are thin where they matter most (EXPERIENCE.md L158–182)
*Status: open.* Flow 2 skips its own climax-critical failure (Next not confirmed → failure note). Flows 3 and 4 have no Failure: line (token still rejected; Pico never comes back).
Fix: Add one Failure: line to each, pointing to the existing Command failed / Authorization expired / Pico unreachable states.

**[Token completeness]** — Light/dark values use three different conventions (DESIGN.md L139–176, L180)
*Status: resolved.* glass, ambient and dot-grid used slash-joined strings no resolver can parse; chassis / play-key used *-latte keys; transport-key.background repeated the raw glass value.
Fix: Split every slash pair into x / x-latte keys; have transport-key.background reference {components.glass.control}.

**[Token completeness]** — fontFamily: sans / mono resolve to nothing (DESIGN.md L56–58)
*Status: resolved.* The stacks lived only in YAML comments, which consumers don't read.
Fix: Put the full stack string in each fontFamily, or add referenced typography entries.

**[Token completeness]** — Fallback artwork colors sky / gold are not tokenized (DESIGN.md L235)
*Status: open.* The mockup's cover generator also uses sky/gold (Macchiato #91d7e3/#eed49f, Latte #04a5e5/#4c4f69); the "dropped" note doesn't mention them.
Fix: Add the two pairs as tokens, or state that covers use only the listed tokens.

**[Component coverage]** — Active device card appearance undescribed; color semantics conflict (DESIGN.md L221, L223)
*Status: resolved.* Existed only as components.device-card-active; Colors listed "the active device" under both Mauve and Green. Flow 1's climax depends on it.
Fix: Add to the Device card bullet: active = mauve tint + border + icon; meta Active in green; LED green pulsing.

**[Component coverage]** — Several regions have no behavior row (EXPERIENCE.md; DESIGN.md L233, L279)
*Status: open.* Progress card, Now Playing stage and Status LED lack rows; ambient-color sampling and fallback-cover selection sit in DESIGN.
Fix: Add EXPERIENCE rows for those regions; move sampling/selection logic there.

**[Component coverage]** — Transport confirmation toast unspecified (EXPERIENCE.md L50, L54, L62, L163)
*Status: open.* The row covers pending and failure but never success; Voice, Flow 2 and the verbatim list imply different strings.
Fix: Add: on confirmation, green toast Playing / Paused / Next: <title> / Previous: <title>.

**[State coverage]** — "Controls disabled" is undefined (EXPERIENCE.md L81, L92–94)
*Status: resolved.* Unclear whether theme toggle, Debug dock, mode switch and Sync stay usable — they must, for diagnosis and Simulator fallback.
Fix: Define once: controls = transport, mute, fader, device cards; theme toggle and Debug stay live.

**[Inheritance discipline]** — Component names drift across and within the files (both spines)
*Status: partly resolved.* Debug dock/drawer/Diagnostics drawer; Theme toggle/theme pill; Status/connection/header LED; Now Playing stage/bay; Volume/Volume fader.
Fix: Pick one name per component and use it everywhere. Diagnostics drawer naming has been unified; the other pairs were not reported as fixed.

**[Inheritance discipline]** — Touch-target floor conflicts with the visual source (EXPERIENCE.md L130)
*Status: resolved.* Theme pill and fader hit area are 36px in the mockup; DESIGN doesn't override.
Fix: Add min-height: 44px in DESIGN, or list as exceptions.

### Low (20)
**[Flow coverage]** — Flow 2 relies on an unspecified confirmation toast (EXPERIENCE.md L163)
*Status: accepted (hobby scale).* Step 4 uses Next: <title>, which Component Patterns never specifies (see Component coverage).
Fix: Covered by the Component coverage toast fix.

**[Flow coverage]** — Flow 3 restates the PRD's off-surface procedure (EXPERIENCE.md L173–174)
*Status: accepted (hobby scale).* Steps 3–4 repeat the PC helper / VS Code redeploy procedure.
Fix: Collapse to one step: "George re-authorizes and redeploys (PRD FR-12)."

**[Token completeness]** — Scales don't cover values the prose names (DESIGN.md L251, L272)
*Status: accepted (hobby scale).* rounded lacks 8px and 12px; spacing lacks 9px and 15px; body padding given as raw px.
Fix: Add rounded.icon: 8px and rounded.well: 12px, or note deliberate one-offs.

**[Token completeness]** — Typography roles missing for several small components (DESIGN.md › Typography)
*Status: accepted (hobby scale).* Toast, theme pill, bay header, dock label, dock pills and mute tag have no role; no component references a typography token.
Fix: Map them to label / meta / keycap, or add roles.

**[Token completeness]** — Some mockup values not recorded (extract §1.2)
*Status: accepted (hobby scale).* chassis.border, the play-key border and the ambient vignette gradients are missing.
Fix: Add as tokens, or mark as derived.

**[Component coverage]** — Mode switch, Sync and Theme toggle not named components in DESIGN (DESIGN.md L276, L286)
*Status: accepted (hobby scale).* Only clauses inside Header / Diagnostics drawer, under different names.
Fix: Break them out as named bullets matching EXPERIENCE.

**[Component coverage]** — EXPERIENCE introduces visuals DESIGN never specifies (EXPERIENCE.md L81, L88, L91, L96)
*Status: accepted (hobby scale).* Simulator tag, volume helper line, Looking for devices… placeholder, rate-limit countdown.
Fix: Add one DESIGN line each.

**[Component coverage]** — Auth-expired banner copy only paraphrased (EXPERIENCE.md L94)
*Status: accepted (hobby scale).* No verbatim banner text.
Fix: Write the auth-expired banner verbatim.

**[Component coverage]** — Theme toggle aria-pressed with a flipping label (EXPERIENCE.md L126)
*Status: accepted (hobby scale).* Changing label plus pressed state reads ambiguously.
Fix: Fixed label with aria-pressed, or drop aria-pressed.

**[State coverage]** — Idle state doesn't give the LED color (EXPERIENCE.md L84; DESIGN.md L277)
*Status: accepted (hobby scale).*
Fix: Name it (e.g., LED off/surface2).

**[State coverage]** — No Muted row; partial-data fallback dropped (EXPERIENCE.md › State Patterns)
*Status: accepted (hobby scale).* Track without title/artist has no rule.
Fix: Add a Muted row and a one-line missing-fields rule.

**[State coverage]** — Simulator → Live re-entry unstated (EXPERIENCE.md › State Patterns)
*Status: accepted (hobby scale).* Unclear whether it re-enters First load.
Fix: Say it re-enters First load.

**[State coverage]** — Auth expired: polling behavior unstated (EXPERIENCE.md L94)
*Status: accepted (hobby scale).* Decides whether the page self-recovers after redeploy.
Fix: State whether polling stops.

**[Bloat & overspecification]** — Transport keys row is a ~120-word single cell (EXPERIENCE.md L62)
*Status: accepted (hobby scale).* Hard to diff and cite in stories.
Fix: Turn into a short sequence; keep "latest press wins" as its own line.

**[Bloat & overspecification]** — Foundation ¶3 restates the PRD vision (EXPERIENCE.md L19)
*Status: accepted (hobby scale).*
Fix: Keep only the decision it drives.

**[Bloat & overspecification]** — Responsive table repeats breakpoints as raw px (EXPERIENCE.md L137–139)
*Status: accepted (hobby scale).* Invites drift.
Fix: Reference {spacing.breakpoint-wide} / {spacing.breakpoint-narrow}.

**[Inheritance discipline]** — Live mode label inconsistent (DESIGN.md L285; EXPERIENCE.md L71)
*Status: accepted (hobby scale).* Live vs Connected to Live Pico API vs Live Pico API.
Fix: Pick one label.

**[Inheritance discipline]** — Brand casing mixed (DESIGN.md L276)
*Status: accepted (hobby scale).* PicoLoco wordmark vs picoloco in copy.
Fix: State the convention, or unify.

**[Inheritance discipline]** — Copy says "speaker" where the glossary says "device" (EXPERIENCE.md L34, L47, L84–85)
*Status: accepted (hobby scale).* Defensible but unstated.
Fix: Add one Voice and Tone line.

**[Inheritance discipline]** — EXPERIENCE.md frontmatter uses title: (EXPERIENCE.md frontmatter)
*Status: accepted (hobby scale).* DESIGN and examples use name:.
Fix: Rename to name: picoloco.

## Mechanical notes
- No Mermaid in either file.
- Frontmatter: DESIGN complete; EXPERIENCE has title instead of name.
- All {path.to.token} references resolve. At review time slash-joined values and sans/mono were not resolver-consumable (since fixed).
- colors.overlay0 / overlay0-latte defined but unreferenced (play-hover-latte is now referenced).
- typography.readout.note / time.note use note for a CSS feature; consider fontVariantNumeric.
- Latte play-fg-latte on mauve-latte (≈4.8:1) passes; recording it is optional.
- Ellipsis rule (single …) followed in both spines.
- Cross-refs DESIGN.md › Components and › Colors resolve.

## Reviewer files
- `review-rubric.md`
