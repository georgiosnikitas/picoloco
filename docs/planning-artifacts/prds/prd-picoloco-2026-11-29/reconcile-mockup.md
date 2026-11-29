# Mockup reconciliation extract

## Inputs and precedence

- Mockup: [`picoloco_rp2350_spotify_connect_console.html`](../../../../mockups/picoloco_rp2350_spotify_connect_console.html), lines 1–2801, read in bounded sections.
- Requirements: [prd.md](./prd.md), lines 1–77; supporting context: [addendum.md](./addendum.md), lines 1–57.
- User overrides govern: production starts **Live**, **Simulator remains available**, and **optional external artwork is allowed**. These are already captured by PRD FR-8/NFR-5 (lines 45, 61) and addendum line 11. The mockup's Simulator-first boot is not a production requirement.

This extract preserves product-relevant visual and interaction intent, not the mockup's implementation accidents. PRD line 14 already incorporates the mockup as the visual/control source. The five gaps below are under-specified preservation details, not five missing features or a demand to copy CSS, demo data, API schema, or exact timers into the PRD. No PRD/addendum edits are made.

## Already reconciled: retain

| Mockup evidence (HTML lines) | Product intent and existing coverage |
|---|---|
| 1560–1583, 2105–2137 | Named Macchiato/Latte theme pill, icon and visible T hint; shared button/shortcut action and reload persistence. FR-7, PRD line 44. Storage failure should not prevent theme use. |
| 1589–1693, 2353–2400 | Track/artist, active-output pill, playback label, read-only progress with elapsed/total time, previous/play-pause/next and visible shortcut caps. FR-1/FR-2, lines 32–33; no seeking. |
| 1696–1735, 2403–2428, 2540–2568, 2617–2625 | 0–100 volume fader/readout, mute button/M hint, mute icon/pressed state, positive-volume unmute, five-point keyboard steps and remembered-volume/50% fallback. FR-3/FR-4, lines 34–35. Unsupported/null volume must not masquerade as a usable fader value. |
| 1737–1745, 2448–2483, 2570–2589 | Dynamic device count, names/types, active selection, empty-state recovery prompt and an intermediate “Connecting...” presentation. FR-5/FR-6, lines 39–40. Only observed state confirms transfer. |
| 1755–1821, 2634–2682 | Bottom Debug accordion, Simulator/Live selector, manual Sync, connection/error banner and Last Payload inspector. FR-8–FR-10, lines 45–47. Keep Simulator isolated from real commands and diagnostics free of secrets. |
| 154–161, 224–250, 435–447, 1101–1112, 1335–1341, 1513–1532 | Desktop two-bay and mobile stacked console; responsive device/diagnostics layouts and reduced motion. FR-7/NFR-4, lines 44, 60. Exact breakpoints/dimensions are reference choices, not mandatory architecture. |
| 2324–2351 | Optional cover image with matching sleeve/label and resilient local fallback, including backdrop fallback. FR-1/NFR-5, lines 32, 61. Essential assets stay local; an unavailable external cover must not disrupt controls. |
| 2699–2791 | State synchronization, chained polling and bounded local progress display. FR-9/FR-1, lines 46, 32; addendum line 44. Preserve freshness and drag protection without overlapping polls, stale-mode writes, or false state confirmation. |

## Top gaps / preservation clarifications

### 1. Qualitative aesthetic and voice are only broadly named

**Evidence:** HTML lines 8–14, 39–76, 107–145, 199–279, 517–746, 810–945 and 1560–1745. PRD FR-7 (line 44) names vinyl, palettes and layout but does not articulate the full visual hierarchy or voice.

**Carry forward:** a polished, consumer-friendly studio control deck rather than a generic dashboard: tiered frosted-glass chassis, translucent inner bays, inset wells, rounded tactile controls, restrained borders/specular rims/shadows, corner fasteners and a subtle dotted/album-art ambient backdrop. The solid mauve play/pause actuator is the dominant action; secondary transport keys remain frosted, active output gets a mauve tint, and green/peach/red provide state cues alongside text.

Keep the square sleeve with an emerging grooved record and matching center label, soft stage glow, and decorative five-bar animation. Playback drives record emergence/spin and visualizer motion; pause stops them (HTML 550–585, 699–740, 2364–2390), with reduced-motion support. The bars are decorative playback feedback, **not measured audio spectrum**. Actual artwork may provide the ambience; no demo-track-derived color algorithm is required.

Voice is concise, approachable and music-first: “Now Playing,” “Paused,” “Progress,” “Controls,” “Volume,” “Devices,” “Active,” and actionable recovery prompts. Technical HTTP/payload vocabulary belongs in Debug, not the main listening experience (HTML 1589–1821, 2453–2457). Preserve this character without requiring exact pixels, blur passes or frame-rate claims.

### 2. Fader gesture and keyboard ownership need explicit preservation

**Evidence:** HTML lines 985–1099, 1700–1732, 2540–2553, 2591–2625 and 2684–2703. FR-3/FR-9/NFR-4 (PRD lines 34, 46, 60) cover range, steps and drag protection, but leave important interaction details implicit.

**Carry forward:** keep the tactile cap, filled rail, tick marks, percentage readout and generous touch hit area. Pointer/touch press sets the position; captured dragging continues outside the rail, values clamp to 0–100, feedback tracks the gesture, and release promptly dispatches the final intended value. Coalesce intermediate volume requests; the illustrative 120 ms debounce is not mandatory. End/cancel cleanup must not leave the console stuck in dragging state.

When the fader owns focus, Right/Up increase by five and Left/Down decrease by five; these keys must not also skip tracks. Global shortcuts retain button parity and visible hints, without hijacking editable input, modified shortcuts or native focused-button activation. Keep accessible slider value/mute pressed state and visible focus. Local volume preview is an intention, not evidence of successful remote volume change.

### 3. Device-card presentation and narrow-width handling are underspecified

**Evidence:** HTML lines 1101–1205 and 2447–2483; text clipping/scaling at 154–161, 484–500 and 751–780. FR-5/FR-7/NFR-4 (PRD lines 39, 44, 60) state listing/layout/accessibility but not these specific affordances.

**Carry forward:** a responsive grid of selectable cards with type icons, names, secondary type/active/connecting text and state LEDs; mauve-tinted confirmed active card, peach pending transfer, and a count reflecting discovered devices. Six demo entries yield three rows of two; this is **not a six-device limit or a mandatory three-column grid**. Collapse cards to one column at very narrow widths, keep labels contained, and prevent record artwork or long metadata from clipping the console. Restricted/unsupported cards need truthful disabled/capability feedback rather than invented success.

### 4. Diagnostics should remain useful while collapsed, with unobtrusive feedback

**Evidence:** HTML lines 1211–1320, 1420–1508, 1755–1830 and 2141–2205. FR-10 (PRD line 47) covers drawer contents, not clearly the collapsed status surface or feedback treatment.

**Carry forward:** keep mode and a concise connection/error summary on the collapsed Debug dock, with the inline expandable drawer below it. Expanded diagnostics retain a readable, scrollable monospace/syntax-highlighted Last Payload view, route/method or equivalent request context, and status banner. A real measured latency may be shown; fabricated Simulator millisecond values must not be Live telemetry.

Keep nonblocking, polite status toasts for local theme/mode changes and command intent/outcomes. “Switching...”/“Connecting...” are pending; “Playing on...,” “Connected” and “Synced” require appropriate evidence. Errors must remain discoverable beyond a short toast, and a playback-render LED must not overwrite a real connectivity failure. No exact toast duration or HTTP badge schema is required.

### 5. Smooth progress between polls is only implicit

**Evidence:** HTML lines 2393–2400 and 2779–2791. FR-1/FR-9 (PRD lines 32, 46) cover bounds, pause and refreshing; addendum line 44 mentions interpolation as implementation context.

**Carry forward:** advance the displayed elapsed time smoothly between confirmed playing snapshots, reconcile on fresh state/track changes, stop while paused and clamp at duration. This is an estimated display, not a seek control or confirmation that the next track began. Idle must clear stale times/artwork as well as text; no specific one-second timer is mandated.

## Deliberately not promoted into requirements

- **Demo artifacts:** HTML lines 1850–2046 and 2637–2660 contain generated art variants, four tracks, six speakers, sample progress/volume and simulated latency. Simulator remains functional, but these exact fixtures and its initial playing state are not Live requirements.
- **False optimistic success:** HTML lines 2505–2512, 2555–2589 and 2662–2678 update playback/mute/transfer or announce connection/sync without checking a confirmed outcome. Preserve immediate intent/pending feedback, not those claims. FR-2/FR-6/FR-10/FR-13 already require truthful results.
- **Race-prone mechanics:** the broad optimistic lock (HTML 2036–2057), pending volume dispatch (2540–2553), mode handlers (2637–2671) and manual poll entry (2673–2678) are not prescribed concurrency design. Keep volume-drag protection narrowly useful; delayed commands and earlier responses must not leak into another mode, and manual Sync must not create a second poll chain.
- **Exact API/timing choices:** routes/schema/status assumptions (HTML 2176–2302), 1,500 ms timeout, 1,200 ms lock, 120 ms debounce and 260 ms transfer animation remain reference implementation details. PRD FR-9 already expresses an approximate chained polling cadence; addendum lines 28–44 explicitly defer final schema, serialization, cancellation, timeout and backoff design. Do not equate every upstream 404 with “no active device.”
- **Mockup defects:** incomplete idle clearing (HTML 2720–2727), demo-derived Live ambient colors (2353–2356), optimistic success after failed commands, missing drag-cancel handling, and shortcut/native-control conflicts are not behavior to reproduce. Local assets, accessible controls, real capability/error handling and confirmed state take precedence.
