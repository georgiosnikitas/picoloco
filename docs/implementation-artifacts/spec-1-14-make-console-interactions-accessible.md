---
title: 'Story 1.14: Make console interactions accessible'
type: 'feature'
created: '2026-12-06'
status: 'done'
baseline_revision: 'c2c13f00a56fe409163ee0f4ddfcb0148e3ed7c0'
review_loop_iteration: 0
followup_review_recommended: false
context:
  - '{project-root}/docs/implementation-artifacts/epic-1-context.md'
  - '{project-root}/docs/planning-artifacts/ux-designs/ux-picoloco-2026-11-29/DESIGN.md'
  - '{project-root}/docs/planning-artifacts/ux-designs/ux-picoloco-2026-11-29/EXPERIENCE.md'
warnings: [multiple-goals, oversized]
deferred:
  - summary: >-
      In Latte, the drawer's JSON keys (lavender) and route tag (pink) are small text below 4.5:1 against crust, mantle and base.
    evidence: |-
      `.json-key` uses `--lavender` (`#7287fd` in Latte, 2.40–2.81:1) and `.json-route-tag` uses `--pink` (`#ea76cb`, about 2.0–2.3:1), at 10–10.5 px. Both are older than story 1.14 (stories 1.11 and 1.13) and appear only in the Diagnostics drawer. DESIGN.md defines no text-safe variant for lavender or pink, so story 1.14's "specified text-safe status colors" don't cover them.
      To settle it, add text-safe Latte values for lavender and pink to DESIGN.md, then give both rules `--*-text` tokens, as story 1.14 did for the status colors.
    location: >-
      web/console.css .json-key and .json-route-tag
    severity: low
---

<intent-contract>

## Intent

**Problem:** Stories 1.6 to 1.13 already built most of the accessibility floor (NFR4; UX-DR2, UX-DR20, UX-DR22, UX-DR26–28):
- `lang="en"`, `main`, labelled sections and a single `h1`;
- the reading order, the shortcut rules and the ARIA states;
- the polite toast region and plain copy;
- 44 px targets and a list of reduced-motion rules.

These gaps remain:
- **No themed focus ring.** There is no `:focus-visible` rule, only the browser's default ring. A ring on the dock bar would be clipped by its well.
- **Low contrast in Latte.** Small status text uses the palette's green, peach and teal (2.3–3.3:1), and secondary text uses `subtext0` (3.7–4.4:1). Both are below DESIGN.md's minimums.
- **Silent changes.** Nothing is announced when the stage turns to a failure (unreachable, Spotify not responding, re-authorizing), or when a track is changed elsewhere.
- **Stale toast text.** The hidden toast keeps its last text for screen readers (deferred by story 1.7).
- **The unavailable fader.** Screen readers get an implicit value of 50 (story 1.9), and while it has focus it swallows ← and →.
- **Device names.** A restricted card says `Restricted` as both its name and its description (story 1.8), and the device grid has no name.
- **The payload box.** Its accessible name may be dropped (story 1.11).
- **Pending volume.** A pending volume readout differs from a confirmed one only by color.

**Approach:** All the work is in `web/`; the Pico and its API are unchanged.
- In the CSS:
  - per-theme tokens for text, secondary text and the focus ring;
  - one themed `:focus-visible` rule, with the dock no longer clipping it;
  - a non-color cue for the pending readout;
  - a reduced-motion rule that covers every element.
- In the browser code:
  - announce a failure as it begins, and a track changed elsewhere, through the existing toast, which empties once hidden;
  - the small ARIA fixes listed above.

## Boundaries & Constraints

**Always:**
- **Text tokens** (UX-DR2; DESIGN.md Colors). Both theme blocks define seven new theme tokens, as literal values:

  | Token | `:root` (Macchiato) | `:root[data-theme="latte"]` |
  |---|---|---|
  | `--green-text` | `#a6da95` (`green`) | `#2d711e` (`green-text-latte`) |
  | `--peach-text` | `#f5a97f` (`peach`) | `#aa4207` (`peach-text-latte`) |
  | `--teal-text` | `#8bd5ca` (`teal`) | `#116e74` (`teal-text-latte`) |
  | `--mauve-text` | `#c6a0f6` (`mauve`) | `#7f35e0` (`mauve-text-latte`) |
  | `--red-text` | `#ed8796` (`red`) | `#c50e35` (`red-text-latte`) |
  | `--secondary-text` | `#a5adcb` (`subtext0`) | `#5c5f77` (`subtext1-latte`) |
  | `--focus-ring` | `#b7bdf8` (`lavender`) | `#6476de` (`focus-ring-latte`) |

  - **Retokenize.** In `web/console.css`, every `color:` declaration that names `--green`, `--peach`, `--teal`, `--mauve` or `--red` names the matching `--*-text` token instead. There are 27 today, icons drawn with `currentColor` included. Every `color: var(--subtext0)` (14 today) names `--secondary-text`.
  - **What keeps the palette.** Backgrounds, borders, shadows, `fill`, `stroke`, LEDs, glows and gradients keep the palette tokens, as DESIGN.md says. `.json-key` (lavender) and `.json-route-tag` (pink) also keep their colors: DESIGN.md gives them no text-safe variant.
  - **Macchiato** renders exactly as before.
- **Focus ring** (UX-DR20; DESIGN.md State appearance):
  - **One rule.** `:focus-visible { outline: 2px solid var(--focus-ring); outline-offset: 2px; }` rings every focusable element: the theme pill, the transport keys, mute, the fader, the device cards, the dock bar, the mode and Sync buttons, and the Last Payload box. Nothing removes outlines.
  - **The play key** takes the same ring. At a 2 px offset it sits outside the key and its glow (key-states.html :1231–1239).
  - **No ancestor clips a ring.**
    - `.sys-dock-wrapper` drops its `overflow: hidden`.
    - To keep the dock looking the same, `.sys-dock-bar` takes the well's inner radius, `calc(var(--radius-dock) - 1px)`. Its bottom corners are square while it has `aria-expanded="true"`.
    - `.telemetry-drawer-inner` keeps its `overflow: hidden`: the drawer's 14 px padding leaves room for the rings.
- **States without color** (AC 4):
  - A pending volume readout (`.vol-readout.is-pending`) is also underlined, dotted, 3 px below the text.
  - The existing cues stay: the keycap and `M` tag dimmed to 60 %, `Connecting…`, 40 % opacity with `not-allowed`, the press transforms, the icon swaps and the ring.
- **Reduced motion** (UX-DR27). The `prefers-reduced-motion: reduce` block holds one rule, `*, *::before, *::after { animation: none !important; transition: none !important; }`, in place of today's selector lists. Nothing in `web/` waits for `transitionend` or `animationend`.
- **Announcements** (UX-DR26; EXPERIENCE.md Accessibility Floor). All of them go through the existing toast, `#hwToast` (`role="status"`, `aria-live="polite"`), one at a time.
  - **A failure begins.** The stage starts showing a failure when its `viewOf(...)` has `error` true, and the view shown before it had `error` false or other lines. A red toast then says `<title>. <artist>`, once:
    - `Can't reach picoloco. Check the Wi-Fi. Retrying…`
    - `Spotify isn't responding. Retrying…`
    - `Spotify needs re-authorizing. George has to update the Pico.`

    It applies:
    - **On first load:** a failed first read, or a first snapshot in a failure status, is announced.
    - **On a new failure:** a switch from one failure to another is announced again.
    - **Not on repeats:** a later read that shows the same lines announces nothing.
    - **Not to other states:** idle, no active device and a restricted device are not failures and are not announced.
    - **Not in the drawer:** the announcement never becomes the drawer's last error, which keeps `The Pico reported <status>.` or `GET /api/state failed: <detail>.`
  - **Recovery.** `Back online` is unchanged.
  - **A track changed elsewhere.** A mauve toast says `Now playing <title> by <artist>`, or `Now playing <title>` when the artist is empty, when a snapshot:
    - is `playing` or `paused`;
    - has a track with a title;
    - has a `trackKey` that differs from that of the previous snapshot in this mode, including a previous snapshot with no track.

    There is no such toast:
    - on the mode's first snapshot;
    - while this console has a transport command or a device switch pending;
    - when applying the snapshot showed any other toast.
  - **Order.** A snapshot that arrives shows:
    1. The settle toasts, as today.
    2. The snapshot's own toast, the first of these that applies: `Back online`, the failure announcement, the slow-down toast, then the mode's started toast. A first snapshot in a failure therefore announces the failure, not `Connected to Live Pico API`.
    3. Sync's own toast, unless step 2 showed one of its first three.
    4. The track announcement, only when nothing else was shown.

    On a failed read, the failure announcement shows, and a failed Sync's own red toast still follows it, as today.
  - **The toast empties once hidden** (story 1.7). The toast hides at the end of its 2.1 s, or on a mode switch. After its 0.25 s slide-out (`--motion-toast`), `#toastText` is emptied, unless a newer toast showed meanwhile. A hidden toast then leaves nothing for a screen reader, and a later identical message is announced again.
  - **No other live regions.** The failure note and the drawer's banner stay outside any live region. The red toast that comes with the failure note already announces it.
- **ARIA fixes:**
  - **Fader value** (story 1.9). While volume is unavailable, `#volFader` has `aria-valuetext="Not available"` and still no `aria-valuenow`. While it is available, nothing changes: `<n> percent` or `Muted`.
  - **Arrows on the fader.** `shortcutFor` lets a focused `role="slider"` keep ← and → only when it is not `aria-disabled="true"`. A focused but unavailable fader lets them press Previous and Next when those keys are enabled.
  - **Restricted cards** (story 1.8). A restricted card's `aria-describedby` names a hidden span inside the card, whose text is `restrictedText(name)` (`<name> can't be controlled from here.`), set as text. The meta line no longer describes it. The card's name, `aria-pressed`, `aria-disabled`, `aria-busy` and `disabled` are unchanged.
  - **Device grid.** `#deviceGrid` has `role="group"`, and its `aria-labelledby` names the Devices card label, which gets an id.
  - **Last Payload** (story 1.11). `#jsonPayloadInspector` gets `role="region"`, so its `aria-labelledby` name is exposed.
- **Kept as they are:**
  - **Reading order:** header, transport, mute, fader, device cards, then the dock. The drawer is inert while closed.
  - **Shortcuts:** the existing rules, apart from the arrows fix above.
  - **Targets:** 44 px, with the drawer's mode and Sync buttons as the only exceptions.
  - **Page structure:** `lang="en"`, one `main`, the labelled sections, and the track title as the only `h1`.
  - **Copy:** plain wording on the main surface, with technical details only in the drawer.

**Never:**
- Never change the Pico firmware, `/api/*` or the snapshot.
- Never add a live region besides `#hwToast`, make the banner or the failure note live, or announce a failure again on each read that repeats it.
- Never let an announcement overwrite the drawer's last error, or put HTTP codes, status names or error codes in a toast or on the stage.
- In new code, never use `innerHTML`, `style=""` or an inline script, which the CSP forbids.
- Never add, remove or remap a shortcut, and never intercept modified keys or typing.
- Never move LEDs, borders, glows, gradients or the vinyl onto the text tokens; the vinyl stays dark in both themes.
- Out of scope:
  - `color-scheme` per theme (deferred by story 1.13);
  - moving focus when a focused control becomes disabled;
  - PageUp and PageDown on the fader;
  - resource budgets (story 1.15).

## I/O & Edge-Case Matrix

| Scenario | Input / State | Expected Output / Behavior | Error Handling |
|---|---|---|---|
| Pico drops | `playing`, then two failed reads | One red `Can't reach picoloco. Check the Wi-Fi. Retrying…`; the second read shows no toast; the last error stays `GET /api/state failed: no answer.` | No error expected |
| First read fails | The page loads, its first read fails, then a `playing` snapshot arrives | The same red announcement, then `Back online` | No error expected |
| Authorization lost | `playing`, then `auth_expired` twice | One red `Spotify needs re-authorizing. George has to update the Pico.`; the last error is `The Pico reported auth_expired.` | No error expected |
| Page loads blocked | The first Live snapshot is `auth_expired` | The re-authorizing announcement, not `Connected to Live Pico API` | No error expected |
| Failure changes | `auth_expired`, then `offline`; or unreachable, then `spotify_unavailable` | One red `Spotify isn't responding. Retrying…` | No error expected |
| Same lines | `offline`, then `spotify_unavailable`; or `unprovisioned`, then `auth_expired` | Nothing new | No error expected |
| Sync into a failure | A Sync whose read is the first `offline` | The failure announcement, not `Synced with picoloco.local` | No error expected |
| Track changed elsewhere | `playing` A, then `playing` B, with nothing pending | Mauve `Now playing <B title> by <B artist>`; B again on the next read announces nothing | No error expected |
| Own Next | Next is confirmed by a snapshot with B | `Next: <B title>` only | No error expected |
| Started elsewhere | `idle` with no track, then `playing` B | `Now playing <B title> by <B artist>` | No error expected |
| Recovered on a new track | A failure, then `playing` B | `Back online` only | No error expected |
| No track announcement | The mode's first snapshot; a transport command or device switch pending; a track with no title | No track announcement | No error expected |
| Toast hides | Any toast, then time passes | Visible until 2.1 s; `#toastText` is `""` from 2.35 s; a toast shown at 2.2 s keeps its own text | No error expected |
| Unavailable fader | Volume unavailable, the fader focused, Previous enabled | `aria-valuetext="Not available"`, `aria-disabled="true"` and no `aria-valuenow`; ← sends `/api/prev` | No error expected |
| Restricted card | A restricted device named `Kitchen` | `aria-disabled="true"`; described by the hidden text `Kitchen can't be controlled from here.` | No error expected |

</intent-contract>

## Code Map

**Browser (`web/`):**
- `web/console.css`
  - **Tokens:** `:root` (:20) and `:root[data-theme="latte"]` (:131); `--motion-toast` (:121). Story 1.13's parity test requires every new theme token in both blocks.
  - **The 27 `color:` declarations to retokenize:**
    - the brand mark (:392), the playback status (:535, :539), `.sim-tag` (:559) and the active-output pill (:576);
    - the error artist line (:888), `.failure-note` (:1144) and the muted mute key (:1205);
    - `.vol-readout` (:1337, :1347, :1352), and the active card's icon (:1464) and meta (:1495);
    - `.sys-prompt-icon` (:1600), `.dock-mode-pill` (:1622, :1626), `.dock-status-pill` (:1641, :1645) and the open chevron (:1656);
    - the pressed `.mode-btn` (:1734, :1739), the banner's error lines (:1789, :1798) and the JSON values (:1850–1863).

    `grep -nE '(^|[^-])color:\s*var\(--(green|peach|teal|mauve|red|subtext0)\)' web/console.css` lists them, along with the 14 `subtext0` ones.
  - **What stays:** the pink (:1824) and lavender (:1845) declarations. `.failure-note::before` (:1151) is an LED and keeps its red.
  - **Focus:** no `outline`, `:focus` or `:focus-visible` rule exists. `html, body` (:212) set `overflow-x: hidden`; the chassis padding leaves room for rings.
  - **Dock:**
    - `.sys-dock-wrapper` (:1548, with `overflow: hidden` at :1554);
    - `.sys-dock-bar` (:1563) and `.sys-dock-bar[aria-expanded="true"]` (:1586);
    - `.telemetry-drawer-inner` (:1669).
  - **Readout and motion:** `.vol-readout.is-pending` (:1351); the reduced-motion block (:1901–1928).
  - **Targets** already meet 44 px:
    - the theme pill: 36 px, with a `::before` reaching 5 px further each way (:442);
    - the keys: 56 px; mute: 46 px; the fader's hit area: 44 px;
    - the cards: 50 px; the dock: 44 px.

    The mode buttons (30 px) and Sync (32 px) are exempt.
- `web/index.html` -- In DOM order, which is already the reading order:
  - **Page:** `lang` (:2), `main` (:16), the header (:22) with the pill (:40), and the sections (:55, :101, :206).
  - **Stage and controls:** the `h1` (:96), the keys (:124, :132, :143) and the failure note (:152).
  - **Volume:** mute (:160), the fader (:175, `tabindex="-1"`) and the helper (:191).
  - **Devices:** the label (:196) and the grid (:199).
  - **Drawer:** the dock (:207), the drawer (:232, `inert`), the mode buttons (:238), Sync (:241), the banner (:243), and the payload label (:250) and box (:253).
  - **Toast:** :261.
- `web/app.mjs`
  - **Constants and stage:** `TOAST_MS` (:99), and `render()` (:453), which computes `viewOf(snapshot, readFailure !== null)`.
  - **Cards:** `buildCard` (:489), `updateCard` (:517, with `aria-describedby` → meta at :531) and `renderDevices` (:539).
  - **Toasts and commands:** `showToast` (:561; a red toast sets `lastError`), `fail` (:587) and `settle` (:596).
  - **Volume:** `renderVolume` (:765, the fader's ARIA at :777–780), and `onFaderKey` (:977), which returns false while volume is unavailable.
  - **`poll()`** (:1019):
    - its success path (:1040–1062), with the recovery and started toasts at :1057–1062;
    - its failure path (:1063–1078) and the Sync toasts (:1079–1086);
    - its comment (:1007–1018), which describes the toast order.
  - **Mode and keys:** `setMode` (:1135; it hides the toast at :1164–1165) and `onKeydown` (:1198).
- `web/snapshot.mjs` -- `COPY` (:5); `viewOf` (:34), whose `error` is true exactly for the three failure line pairs; `restrictedText` (:110).
- `web/transport.mjs` -- `trackKey` (:73), `confirmedText` (:139) and `shortcutFor` (:174, with the slider check at :185).
- `web/volume.mjs` -- `VOLUME_COPY` (:10), `readoutText` (:95) and `valueText` (:102).
- **Read only:**
  - `web/recovery.mjs` `recoveryToast` (:53);
  - `web/modes.mjs` `MODE_COPY` (:10–22);
  - `web/devices.mjs` `cardView` (:118);
  - `web/diagnostics.mjs` `ERROR_STATUSES` (:20).

  Nothing in `web/` listens for `transitionend` or `animationend`.

**Visual source (read only):**
- DESIGN.md's frontmatter (`*-text-latte`, `subtext1-latte`, `focus-ring-latte`, `components.focus-ring`) and its State appearance table.
- `docs/planning-artifacts/ux-designs/ux-picoloco-2026-11-29/mockups/key-states.html` :1183–1239: reduced motion, the text tokens and the focus ring.

**Tests:**
- `tests/web/console_test.mjs`
  - **Harness:**
    - the header (:1–3, "stories 1.6 to 1.13") and the IDs (:93–141);
    - `FakeElement` (:143–289): it has no `querySelector`, so read fields directly, or use `walk()`;
    - `fakeDocument` (:291–377), with `activeElement` and `keydown(init)`;
    - `fakeEnv` (:401–447), with controlled timers;
    - `started` (:538), `dismissToast` (:553), and `toast`, `busy` and `note` (:1627–1638).
  - **Existing tests:**
    - the token parity test (:1546), which parses `console.css` inline;
    - the shortcut tests (:2009–2094) and the restricted card (:2306);
    - `volumeCard()` and its `UNAVAILABLE` fixture (around :2741), and the fader's values (:3317);
    - the mode toasts (:3747–3790) and the page structure (:5144, :5186, :5278, :5372).
  - **Tests this story changes on purpose:**
    - "a failed first read toasts nothing…" (:3783) and "Spotify failing … no toast as it begins" (:4855), which now expect the announcement;
    - the restricted card's description (:2306);
    - `UNAVAILABLE`'s `slider.text`, which becomes `"Not available"`;
    - any assertion that a hidden toast keeps its text after its slide-out.
- `tests/CMakeLists.txt:289-296` -- `web_console` runs `node --test`.

**Docs:**
- `README.md` `### Console` (:333):
  - the header LED (:345) and the theme (:357);
  - the stage and failure bullets (:395–425);
  - the shortcuts (:427) and the fader's arrows (:462–470);
  - the devices (:498);
  - the drawer, with its `Last error` sentence (:584–591) and "Screen readers skip…" (:598).
- `docs/implementation-artifacts/sprint-status.yaml:54`.

## Tasks & Acceptance

**Execution:**
- `web/console.css`
  - Add the seven tokens to both theme blocks, and retokenize the `color:` declarations.
  - Add the `:focus-visible` rule, and unclip the dock: the wrapper's overflow, and the bar's radius.
  - Add the pending readout's dotted underline.
  - Replace the reduced-motion lists with the universal rule.
  - Update the header comment.

  -- UX-DR2, UX-DR20, UX-DR27 and AC 4.
- `web/index.html` -- Give the Devices label an id. Give `#deviceGrid` `role="group"` and an `aria-labelledby` naming that label. Give `#jsonPayloadInspector` `role="region"`. -- A named group and a named region.
- `web/snapshot.mjs` -- Export `blockingText(before, after)`, a pure function of two `viewOf` results. It returns `"<title>. <artist>"` when `after.error` is true and `before` was not showing the same failure lines, and null otherwise. -- The failure announcement, testable on its own.
- `web/transport.mjs`
  - Export `nowPlayingText(previous, next)`, a pure function that gives the track announcement as Always defines it. It returns null when:
    - `previous` is null;
    - the status is neither `playing` nor `paused`;
    - the track has no title;
    - the `trackKey` is unchanged.
  - In `shortcutFor`, a focused slider owns the arrows only when it is not `aria-disabled="true"`. Update its comment.

  -- The track rule, testable on its own; the arrows fix.
- `web/volume.mjs` -- Add `VOLUME_COPY.notAvailable = "Not available"`, and make `valueText(null)` return it. -- A value text that is not a number.
- `web/app.mjs`
  - **Toasts.** `showToast` takes an option that keeps a red toast out of the drawer's last error. One `hideToast()`, called by the toast's timer and by `setMode`, removes `visible` and empties `#toastText` 250 ms later, unless a newer toast showed meanwhile.
  - **Announcements.** Before it applies a read, `poll()` keeps the stage's view and the previous snapshot. It adds the failure and track announcements in the order Always gives. Update its comment.
  - **Fader.** `renderVolume` sets `aria-valuetext` to `valueText(null)` while volume is unavailable.
  - **Cards.** `buildCard` and `updateCard` add the hidden description span, and point a restricted card's `aria-describedby` at it.
  - Update the header comment.

  -- The announcements and the ARIA fixes.
- `tests/web/console_test.mjs`
  - **Matrix.** Cover every row of the I/O matrix through the console.
  - **Pure functions.** Test `blockingText`, `nowPlayingText` and `valueText(null)`, and `shortcutFor` with a slider that is `aria-disabled`.
  - **Stylesheet:**
    - the seven tokens equal DESIGN.md's values, as in the table;
    - each `--*-text` token and `--secondary-text` reaches 4.5:1, and `--focus-ring` reaches 3:1, against its theme's `--crust`, `--mantle` and `--base`;
    - no `color:` declaration names `--green`, `--peach`, `--teal`, `--mauve`, `--red` or `--subtext0`.
  - **Page structure:**
    - the focusable controls appear in `index.html` in reading order, with no positive `tabindex`;
    - every `section` has an `aria-label`;
    - the grid's group and the payload's region are named;
    - `#hwToast` holds the page's only `aria-live` and `role="status"`.
  - **Updates.** Change the header comment to stories 1.6 to 1.14, and update the tests this story changes on purpose (see the Code Map).

  -- The rules under test.
- `README.md` `### Console`
  - Add a paragraph on accessibility:
    - the Tab order and the themed focus ring;
    - what screen readers hear: the failure announcements, `Back online`, `Now playing …`, and a quiet drawer;
    - reduced motion, Latte's darker text colors, and the 44 px targets.
  - Update:
    - the failure bullets, since the message at the bottom now names the failure as it begins;
    - the `Last error` sentence, since announcements of a failure line are not kept there;
    - the fader's arrows while volume is unavailable;
    - what screen readers hear for a restricted card.

  -- User documentation.
- `docs/implementation-artifacts/sprint-status.yaml` -- At finalization, set `1-14-make-console-interactions-accessible` to the run's final status. -- Sprint tracking.

**Acceptance Criteria:**
- Given the host preset, when `cmake --preset host`, `cmake --build --preset host` and `ctest --preset host` run, then every test passes, including `web_console`, `console_http_test` and `pack_web`.
- Given the `pico2_w` and `pico2_w_debug` presets, when both firmwares are built, then both link and pass the flash-reserve and lwIP checks, with the assets packed.
- Given `web/` served with a throwaway stub API in headless Chrome, when the console is checked in both themes, then:
  - **Tab order.** Tab from the top of the page focuses, in order:
    - the theme pill;
    - the enabled transport keys and mute, the fader while volume is available, and each enabled device card;
    - the dock bar;
    - with the drawer open, Live, Simulator, Sync and Last Payload. With it closed, nothing in the drawer.
  - **Focus ring.**
    - Each focused control computes a 2 px solid outline in `rgb(183, 189, 248)` (Macchiato) or `rgb(100, 118, 222)` (Latte), offset by 2 px.
    - Its border box, grown by 4 px, lies inside every ancestor whose computed `overflow` is not `visible`.
    - A mouse click on a key leaves no ring.
  - **Latte text.**
    - These compute to their `*-text-latte` color: the playing and paused label, the active-output pill, an active card's `Active`, the error artist line, the failure note, the pending and muted readouts, and the dock's pills.
    - The artist line, the device meta, the keycaps and the volume helper compute to `rgb(92, 95, 119)`.
    - In Macchiato, the same elements compute to the palette hues and to `subtext0`, as before.
  - **Reduced motion.** With `prefers-reduced-motion: reduce` emulated, every element and pseudo-element computes `animation-name: none`, and every transition duration is `0s`.
  - **Targets.** At 320, 350, 839, 840 and 1440 px, each of these measures at least 44 × 44 px: the theme pill's hit area, each transport key, mute, the fader's hit area, each device card and the dock bar.
  - **Accessibility tree.** CDP's `Accessibility.getFullAXTree` shows:
    - the unavailable fader's value as `Not available`;
    - a restricted card described as `<name> can't be controlled from here.`;
    - the grid as a group named `Devices`;
    - Last Payload as a region named `Last Payload`.
  - **Announcements.** The stub drives this sequence: `playing`, a failed read, `auth_expired`, `playing`, then another track. The toast says, in turn:
    1. `Can't reach picoloco. Check the Wi-Fi. Retrying…`
    2. `Spotify needs re-authorizing. George has to update the Pico.`
    3. `Back online`
    4. `Now playing <title> by <artist>`

    `#toastText` is empty 2.35 s after each toast appears.
- Given Playwright's WebKit and Firefox can be installed into a throwaway folder, when the Tab-order, focus-ring and reduced-motion checks run in them, then they pass. If they can't be installed, the run records those checks as not performed.
- Given `web/`, when it is searched, then:
  - no `color:` declaration names `--green`, `--peach`, `--teal`, `--mauve`, `--red` or `--subtext0`;
  - no `outline: none` or `outline: 0` appears;
  - `aria-live` appears only on `#hwToast`;
  - `innerHTML` is assigned only `DEVICE_ICONS` entries and `LOCK_ICON`;
  - no `@font-face`, `@import`, `prefers-color-scheme`, `serviceWorker` or remote URL appears.
- Given the README, when a user reads `### Console`, then it explains, as the console behaves:
  - the keyboard order and the focus ring;
  - what screen readers announce;
  - reduced motion and Latte's text colors.

## Spec Change Log

## Review Triage Log

### 2026-12-07 — Review pass
- verdicts: 39 findings — high 0, medium 1, low 26, false 12, maybe-false 0
- Layers, in reporting order: blind hunter (rows 1–13), edge-case hunter (14–23), verification gap (24–25), intent alignment (26–39).
- Groups by root cause:
  - A: toasts written in one turn;
  - B: the drawer's JSON colors in Latte;
  - C: the track announcement compares with the previous snapshot;
  - D: global single-letter shortcuts;
  - E: browser evidence;
  - F: a trackless previous snapshot.
- Patches: the step-03 implementation subagent ran in sync mode and could not be re-engaged, so the patches were applied directly.
- findings:
  - `medium` `patch` Restricted cards and the unavailable fader are dimmed with `opacity: 0.4` on the element, which also dims the new focus ring, to about 1.6:1 in Latte and 2.6:1 in Macchiato.
    - Verified: `.device-card[aria-disabled="true"]` and `.fader-housing.is-disabled` in `web/console.css` set the opacity. Tab reaches restricted cards, and the fader keeps focus when its volume goes away.
    - Patched: one rule restores `opacity: 1` for `.device-card[aria-disabled="true"]:focus-visible` and `.fader-housing.is-disabled:focus-within`, and the stylesheet test now checks it.
    - Headless Chrome, WebKit and Firefox: 10/10 checks in each. The controls are at opacity 1 while focused and 0.4 after.
  - `low` `reject` (A) Some announcements are overwritten in the same turn, and `toastsShown` counts both writes:
    - a waiting Sync's red toast replaces a failed read's announcement;
    - the announcement replaces a command's red failure toast, so the failure note's appearance goes unannounced.

    Real: `poll()` writes both toasts synchronously, and only the last is shown. But:
    - the order is the spec's: settle toasts first, then the snapshot's own toast; and a failed Sync's toast after the announcement (Design Notes);
    - the toast that survives names the failure either way;
    - both coincidences are rare: a Sync whose own read is the first failure, or a command that fails in the snapshot that begins a failure.

    A fix needs a toast queue or a new order, which edits this build's spec. The helper's wording is patched under row 39.
  - `low` `defer` (B) In Latte, the JSON keys (lavender, 2.40:1) and the route tag (pink, about 2.0–2.3:1) fail 4.5:1, and the README says Latte's small text reads well.
    - The colors are older than this story (stories 1.11 and 1.13) and appear only in the drawer.
    - DESIGN.md defines no text-safe lavender or pink, so AC 1's "specified text-safe status colors" don't cover them.

    Recorded in `deferred`. The README overclaim is patched under row 22.
  - `low` `reject` The contrast test checks only flat crust, mantle and base:
    - busy keycaps at 60 % opacity read about 2.3:1 in Latte;
    - the play key's glow sits under its ring;
    - the Latte text tokens have no headroom.

    Each follows the design:
    - DESIGN.md states its minimums against crust, mantle and base, and the tokens meet them, at 4.53:1 and above;
    - the 60 % keycap is DESIGN.md's prescribed pending cue (UX-DR20);
    - the 2 px ring on the play key is key-states.html's own (:1231–1239).

    Changing any of them edits the design.
  - `low` `reject` Screen readers can't tell a pending volume level from a confirmed one: there is no `aria-busy`, no pending value text and no confirmation toast.
    - Real, and older than this story (story 1.9).
    - EXPERIENCE.md specifies the fader's semantics as `aria-valuenow`, `aria-valuetext` and `aria-disabled`, and a failure is announced by its red toast.
    - `aria-busy` on a slider can hold back its value announcements in some screen readers, and pending wording would be new copy beyond the spec.
  - `low` `patch` The README still describes toasts this story changed:
    - the unreachable bullet's `Back online`;
    - the Live paragraph's `Connected to Live Pico API`;
    - the Sync paragraph's `Synced with picoloco.local`.

    Verified: each now gives way to the failure announcement when that state is one of the failures. Patched `README.md`: each sentence now says such a state names the failure instead.
  - `low` `reject` (C) A suppressed track announcement is lost, not delayed. A change made while this console's command is pending, or in a read that shows another toast, is never announced.
    - Real: `nowPlayingText` compares with the previous snapshot.
    - The spec prescribes that comparison, and its matrix row "Recovered on a new track: `Back online` only".
    - The coincidences are rare, and carrying an announced-track key across reads adds state.
  - `low` `reject` Restricted, idle and no-active-device states disable controls but are not announced.
    - True, by design: UX-DR26 names the announcements (unreachable, auth expired, recovered), which are failures and their recovery.
    - Idle and no active device are not failures and bring no `Back online`. Announcing them edits this build's spec.
  - `low` `reject` (D) The page-wide single-letter shortcuts `M` and `T` fail WCAG 2.1.4.
    - Real, but the intent prescribes them: UX-DR22 and EXPERIENCE.md make `M` and `T` work "wherever focus is", except with modifiers, in form fields and on repeat.
    - The page has no form fields for speech input to type into, and an off switch would be new UI.
  - `false` `reject` (E) There is no evidence from a real browser. The browser checks ran outside the repository, as the spec's manual checks prescribe. On the final tree:
    - headless Chrome passed 103/103;
    - WebKit 27.2 and Firefox 159.0 passed 88/88;
    - the patch's 10/10 passed in each engine.

    Recorded under Auto Run Result.
  - `low` `reject` The CSS guard tests miss variants: `outline: 0px`, `outline-color: transparent`, other clipping ancestors, `.hw-toast`'s token and `el.role = …`.
    - True, but they are text-matching guards. The real-browser runs check the rendered ring, clipping and motion.
    - Broadening the regular expressions adds complexity for regressions nobody has written.
  - `low` `reject` The `Devices` group is empty while there are no cards.
    - Real but negligible: the group holds nothing focusable, and screen readers pass an empty group with at most its name.
    - `#deviceState`, which follows it, says `Looking for devices…` or `No devices found…`.
    - Hiding the empty group adds a branch.
  - `low` `reject` There is no `forced-colors` handling, so the pressed mode button and the gradient bars lose their cues.
    - Older than this story (story 1.6), and outside the intent, which names no high-contrast mode.
    - Forced-colors users are rare on this LAN console, and the dock's pill also names the mode.
    - The fix is a new set of media rules.
  - `low` `reject` (A) With a Sync waiting, a failed read's announcement is replaced in the same task by the Sync's red toast, and later reads don't announce it again. Same root cause and reasons as row 2: the spec keeps the failed Sync's toast, which says `PicoLoco didn't answer.`
  - `low` `reject` (A) A transfer or volume failure that settles in the snapshot that begins a failure is replaced by the announcement. Same root cause as row 2. `Back online` has done the same since story 1.12.
  - `low` `reject` (C) A track change made while a command or device switch is pending, or alongside another toast, is never announced later. Same as row 7.
  - `false` `reject` A superseded Next from this console is announced as `Now playing …`.
    - A command is superseded only by another console's newer transport command; a newer press on this console replaces `pending` instead. So the change is at least partly made elsewhere.
    - This console's unconfirmed Next has no toast of its own, and the announcement names only the track now playing, which is accurate.
  - `low` `reject` (F) A trackless snapshot between two of the same track, such as `starting` after a Pico restart, makes the next read announce the unchanged track.
    - Real: the spec counts a previous snapshot with no track as a change (the matrix's "Started elsewhere" row).
    - It needs a restart or an output dropping out, and the announcement is accurate.
    - Comparing with the last snapshot that had a track adds state and edits the spec's rule.
  - `low` `defer` (B) Latte text in `--pink` and `--lavender` (`.json-route-tag`, `.json-key`) is at 2.0–2.8:1. Same as row 3.
  - `low` `reject` A restricted device with an empty name is described as ` can't be controlled from here.`
    - The toast and the artist line have used the same text (`restrictedText`) since story 1.8.
    - Spotify names its devices, and a fallback name would be new copy.
  - `low` `reject` (A) Claim: the README says failures are announced as they begin, but a waiting Sync overwrites the unreachable announcement. Same as row 14.
  - `low` `patch` Claim: README:642–645 says Latte's darker text lets small text read well, but the JSON keys and the route tag keep lavender and pink.
    - Verified.
    - Patched `README.md`: the sentence now covers text in a status color and secondary text, and says the drawer's JSON keys and route tag keep their lavender and pink.
  - `low` `reject` (F) Claim: `Now playing` is said after a trackless snapshot, and for a superseded Next from this console. Same as rows 18 and 17.
  - `low` `patch` (pre-verified) No test pins the failure announcement after its snapshot's settle toasts, so moving it before `settle()` passes every test.
    - Patched: added "a failure's announcement comes after the settle toasts of the snapshot that begins it" to `tests/web/console_test.mjs`. In it, Next fails in a `spotify_unavailable` snapshot. The command's text is written first, then `Spotify isn't responding. Retrying…`, and the note and the last error stay the command's.
    - Mutation-checked: the layer's reorder fails it.
  - `low` `reject` (A) In that case the command's red toast is never rendered, so the failure note goes unannounced, and `toastsShown` records overwritten toasts as heard. Same root cause as row 2; the helper's wording is patched under row 39.
  - `false` `reject` Reading (a): announcing `Spotify isn't responding` goes beyond the listed unreachable, auth expired and recovered, while idle and restricted are not announced.
    - UX-DR26's examples are failures and their recovery.
    - `Back online` also follows `offline` and `spotify_unavailable` (story 1.12), so announcing their onset completes the pair, and NFR4 asks for status changes to be announced.
    - Idle and no active device are not failures.
  - `false` `reject` Reading (b): failures are matched on the visible lines, once per episode, and a first snapshot in a failure replaces `Connected to Live Pico API`.
    - UX-DR23 says that toast appears "only after" the first successful Live response, which still holds.
    - Story 1.12 already lets condition toasts take its place.
    - Matching on the lines follows what the person sees.
  - `false` `reject` Reading (c): every track change this console didn't make is announced, including a track ending. The snapshot carries no cause, so "made elsewhere" can only mean "not by this console". The README says so.
  - `false` `reject` Reading (d): only the listed kinds are announced, not play/pause, device or volume changes made elsewhere.
    - EXPERIENCE.md's Accessibility Floor lists the announcements: blocking-state changes, recovery, a track changed elsewhere and the failure note. These come on top of the action toasts.
    - It also asks that polls not chatter. The diff announces exactly those.
  - `false` `reject` Reading (e): a focused fader owns the arrows only while it can be used, which reverses a story 1.9 test. Deliberate:
    - story 1.9 recorded the swallowed arrows as a residual risk;
    - the spec's Always makes them press Previous and Next when the fader can't be used.
  - `false` `reject` Reading (f): `Not available` departs from key-states.html, which gives the unavailable fader no value text.
    - EXPERIENCE.md wins over the mockups ("Spine wins on conflict") and asks only for `aria-disabled`.
    - Story 1.9 verified Chrome's implicit value of 50 and asked story 1.14 for a value text that isn't a number.
  - `low` `defer` (B) Reading (g): the JSON keys and the route tag keep their palette colors in Latte, while the README says small text reads well. Same as row 3; the README part is patched under row 22.
  - `false` `reject` Reading (h): contrast is checked against opaque crust, mantle and base, though Latte's surfaces are translucent. AC 1 asks for "the design's stated minimums", and DESIGN.md states them against crust, mantle and base.
  - `false` `reject` Reading (i): hover is shown only by brightness and border color. Every enabled control also sets `cursor: pointer` (8 rules in `web/console.css`), and disabled ones `not-allowed`, which are cues other than color.
  - `low` `reject` Not addressed: the theme pill changes its `aria-label` (`Theme: Macchiato` or `Theme: Latte`) as well as `aria-pressed`.
    - Prescribed: key-states.html gives exactly this pair, and EXPERIENCE.md asks for `aria-pressed` true in Latte, so these are AC 3's "specified labels".
    - A screen reader says "Theme: Latte, pressed", which is redundant but clear.
    - Changing it edits this build's spec.
  - `low` `reject` (D) Not addressed: `T` against WCAG 2.1.4. Same as row 9.
  - `false` `reject` The spec and the sprint-status update are not in the diff. The spec is the claims file, kept out of the diff on purpose; finalization sets the sprint status and commits both.
  - `false` `reject` (E) The spec's real-browser checks appear nowhere in the diff. Same as row 10.
  - `low` `patch` `toastsShown` treats every write as heard, so two toasts written in one turn are asserted as two announcements.
    - Real: its comment said it recorded the texts "as a screen reader hears them".
    - Patched its comment in `tests/web/console_test.mjs`: it records each text written, and of several written in one turn a screen reader hears only the last.

## Design Notes

**Why one ring for everything.** A universal `:focus-visible` rule can't miss a control, including a future one. `:focus-visible` also keeps mouse clicks free of a ring; the console already blurs buttons after a pointer click. The only ancestor that clips a control is the dock's well. Its `overflow: hidden` only rounds the bar's corners, so giving the bar the same radius keeps the look and lets the ring show.

**Why the text tokens apply to `color:` only.** DESIGN.md swaps hues only for text and secondary text, so the swap is made on the `color` property alone.
- Icons drawn with `currentColor` follow it, which in Latte only darkens them slightly.
- LEDs, borders and glows stay on the palette.
- Literal hex values in both blocks let the parity and contrast tests read them directly. DESIGN.md's values pass against opaque crust, mantle and base, at 4.53:1 or more for the Latte text, 4.73:1 for `subtext1-latte` and 3.06:1 for the ring.

**Why the announcements are edge-triggered.** Comparing the stage's view before and after a read ties each announcement to what the person sees:
- the same lines are never announced twice;
- one failure turning into another is announced again;
- the announcement uses the stage's own plain copy.

EXPERIENCE.md defines blocking conditions as those whose title and artist lines carry the message with a red LED. Its parenthetical (unreachable, auth expired, recovered) gives examples. Leaving `Spotify isn't responding` out would announce `Back online` without ever announcing the failure that preceded it.

Track changes compare `trackKey`, the identity Next and Previous already use. The console cannot tell a skip made elsewhere from a track that simply ended, so both are announced. The track announcement stays quiet whenever another toast speaks for the snapshot, so this console's own commands, and recoveries, are never announced twice.

```js
// poll(), success path (sketch)
const before = viewOf(snapshot, readFailure !== null), previous = snapshot;
const shown = toastCount;                     // showToast increments it
// …apply next, render(), settle(), settleTransfer(), settleVolume()…
const failure = blockingText(before, viewOf(snapshot, false));
// own toast: recovery ?? failure (red, kept out of lastError) ?? (first ? started : null)
// Sync's toast unless own is Back online, the slow-down toast or the failure; then:
if (toastCount === shown && pending === null && transfer === null) {
  const text = nowPlayingText(previous, snapshot);
  if (text !== null) showToast(text, "mauve");
}
```

**Why a failed Sync's toast still wins on a failed read.** `Synced with picoloco.local` gives way to a failure because it would contradict it. `Sync didn't go through — PicoLoco didn't answer.` says the same thing as the failure, as the outcome of George's own action. Keeping it leaves the existing behavior unchanged.

**Why the toast empties after its slide-out.** Emptying `#toastText` at once would show an empty pill while it slides away. After 0.25 s the pill is out of sight. Under reduced motion it disappears at once, and its text goes 0.25 s later, unseen.

## Verification

**Commands:**
- `C=~/.pico-sdk/cmake/v4.3.4/bin; $C/cmake --preset host && $C/cmake --build --preset host && $C/ctest --preset host` -- expected: every test passes, including `web_console`, `console_http_test` and `pack_web`.
- `node --test tests/web/console_test.mjs` -- expected: every test passes.
- `C=~/.pico-sdk/cmake/v4.3.4/bin; $C/cmake --preset pico2_w && $C/cmake --build --preset pico2_w` -- expected: the firmware links, and the flash-reserve and lwIP checks pass.
- `C=~/.pico-sdk/cmake/v4.3.4/bin; $C/cmake --preset pico2_w_debug && $C/cmake --build --preset pico2_w_debug` -- expected: the Debug firmware links, and both checks pass.
- `grep -nE '(^|[^-])color:\s*var\(--(green|peach|teal|mauve|red|subtext0)\)|outline:\s*(none|0)' web/console.css` -- expected: no matches.
- `grep -rn "aria-live" web` -- expected: only `#hwToast` in `web/index.html`.
- `grep -n "innerHTML" web/*.mjs` -- expected: only assignments of `DEVICE_ICONS[…]` and `LOCK_ICON`.
- `grep -rnE "@font-face|@import|prefers-color-scheme|serviceWorker|(src|href)=\"https?:|url\(\s*['\"]?https?:" web` -- expected: no matches.

**Manual checks (if no CLI):**
- Serve `web/` with a throwaway stub that answers `/api/state` with chosen snapshots, or fails on demand, and answers the command POSTs.
- Drive `/Applications/Google Chrome.app` headless over the DevTools protocol for every headless-Chrome criterion:
  - `Emulation.setEmulatedMedia` for reduced motion;
  - `Input.dispatchKeyEvent` for Tab;
  - `Accessibility.getFullAXTree` for the tree.

  Take screenshots of the ring on the play key, a device card and the dock bar, in both themes.
- If Playwright's WebKit and Firefox can be installed into a temporary `PLAYWRIGHT_BROWSERS_PATH`, repeat the Tab-order, ring and reduced-motion checks in them, then delete them.

## Auto Run Result

Status: done

### Summary

The console now meets the accessibility floor in both themes, for keyboard, screen-reader and reduced-motion users.

- **Contrast.**
  - Both themes define seven tokens: `--green-text`, `--peach-text`, `--teal-text`, `--mauve-text`, `--red-text`, `--secondary-text` and `--focus-ring`. Macchiato's equal its palette, so it looks the same. Latte's are DESIGN.md's text-safe variants, `subtext1-latte` and `focus-ring-latte`.
  - Every `color:` that named a status hue or `subtext0` now uses them: 27 and 14 declarations. LEDs, borders, glows and gradients keep the palette.
- **Focus.** One `:focus-visible` rule draws a 2 px ring, offset 2 px, in the theme's focus color around every control.
  - The dock's well no longer clips it: the bar takes the well's inner radius instead.
  - A restricted card or a fader that keeps focus while dimmed shows at full strength, so its ring isn't dimmed. This was a review patch.
- **States without color.** A pending volume number is underlined with dots as well as peach.
- **Reduced motion.** One rule removes every animation and transition, on every element and pseudo-element.
- **Announcements.** All of them use the existing polite toast.
  - A failure the stage begins to show is announced once, in red, as its own two lines: `Can't reach picoloco. Check the Wi-Fi. Retrying…`, `Spotify isn't responding. Retrying…` or `Spotify needs re-authorizing. George has to update the Pico.`
    - This includes the first load, and a change from one failure to another.
    - The drawer's last error keeps its technical detail.
    - It takes the place of `Connected to Live Pico API` and `Synced with picoloco.local`.
  - A track changed elsewhere is announced once, in mauve, as `Now playing <title> by <artist>`. This happens only when nothing else speaks for that read, and while this console has no command or device switch pending.
  - The toast empties 250 ms after it hides, so nothing stale is left for a screen reader, and a repeated message is announced again.
- **ARIA.**
  - The unavailable fader reads `Not available`, not an implicit 50.
  - A focused fader that can't be used leaves `←` and `→` to Previous and Next.
  - A restricted card is described by a hidden `<name> can't be controlled from here.`
  - The device grid is a group named `Devices`, and Last Payload a region named `Last Payload`.
- **Unchanged:** the reading order, the shortcut rules, the 44 px targets and the page structure. The Pico, `/api/*` and the snapshot are untouched.

### Files changed

- `README.md`: an accessibility paragraph covering the Tab order, the ring, what screen readers hear, reduced motion, Latte's text colors and the targets. Updated:
  - the failure, Live, Sync and `Last error` passages;
  - the fader's arrows and value text;
  - the restricted card and Last Payload.
- `docs/implementation-artifacts/spec-1-14-make-console-interactions-accessible.md`: this spec.
- `docs/implementation-artifacts/sprint-status.yaml`: story 1.14 marked `done`.
- `tests/web/console_test.mjs` (218 → 238 tests):
  - every matrix row, and `blockingText`, `nowPlayingText` and `valueText(null)`;
  - `shortcutFor` with an `aria-disabled` slider;
  - the token values and contrast, the `color:` invariant, the ring, the dock and reduced-motion rules, and the toast's lifetime;
  - the reading order, the named group and region, and the single live region;
  - the settle-then-failure order.

  Tests that changed on purpose: the failed first read, Spotify failing, `auth_expired`, the restricted card, `UNAVAILABLE`, and "no input while volume is unavailable".
- `web/app.mjs`:
  - `showToast`'s `announcement` option, `hideToast()` and `TOAST_SLIDE_OUT_MS`;
  - `poll()`'s failure and track announcements, in the spec's order;
  - the restricted card's hidden description, and the fader's value text while unavailable.
- `web/console.css`: the seven tokens, the retokenized colors, the `:focus-visible` ring and its full-strength rule for dimmed controls, the unclipped dock, the dotted pending readout, and the universal reduced-motion rule.
- `web/index.html`: the `Devices` group, the Last Payload region, and the fader's initial `aria-valuetext="Not available"`.
- `web/snapshot.mjs`: `blockingText(before, after)`.
- `web/transport.mjs`: `nowPlayingText(previous, next)`, and `shortcutFor`'s check for an `aria-disabled` slider.
- `web/volume.mjs`: `VOLUME_COPY.notAvailable`, and `valueText(null)`.

### Review findings

**Pass 1:** 39 findings — high 0, medium 1, low 26, false 12, maybe-false 0. There was no `intent_gap` and no `bad_spec`. The step-03 subagent ran in sync mode and could not be re-engaged, so the patches were applied directly.

**Patched: 5 entries.**
- **Ring dimmed by opacity** (medium, row 1). A focused restricted card, or an unavailable fader that keeps focus, now shows at opacity 1, so its ring keeps its contrast. Verified 10/10 in each of Chrome, WebKit and Firefox.
- **Stale README toasts** (low, row 6). The unreachable, Live and Sync passages now say that a state which is a failure names the failure instead.
- **README overclaim** (low, row 22). Latte's darker colors apply to status and secondary text; the drawer's JSON keys and route tag keep lavender and pink.
- **Order test** (low, row 24, pre-verified). A new test pins the failure announcement after its snapshot's settle toasts. It is mutation-checked against the reorder the verification-gap layer demonstrated.
- **`toastsShown` wording** (low, row 39). It records each text written; of several written in one turn, a screen reader hears only the last.

**Deferred: 1 entry** (rows 3, 19 and 32), recorded in frontmatter `deferred`. In Latte, the drawer's JSON keys (lavender) and route tag (pink) are below 4.5:1. Both predate this story, and DESIGN.md has no text-safe variant for them.

**Rejected,** with the reasons in the triage log:
- **(A) Toasts written in one turn** (rows 2, 14, 15, 21 and 25). Only the last is shown and heard. The order is the spec's, the toast that survives names the failure, the coincidences are rare, and a fix needs a queue or a new order.
- **(C) Lost track announcements** (rows 7 and 16), and **(F) a trackless previous snapshot** (rows 18 and 23). The comparison with the previous snapshot is the spec's rule, the coincidences are rare, and a fix adds state.
- **(D) `M` and `T` against WCAG 2.1.4** (rows 9 and 36). UX-DR22 prescribes global shortcuts.
- **Prescribed by the design:**
  - the contrast basis, the dimmed keycap and the ring over the play key's glow (row 4);
  - the theme pill's changing label (row 35).
- **Not required by the intent:**
  - pending volume for screen readers (row 5);
  - announcing idle and no-active-device states (row 8);
  - the CSS guard tests' variants (row 11);
  - the empty `Devices` group (row 12);
  - `forced-colors` (row 13);
  - a restricted device with no name (row 20).
- **False (12):**
  - **(E) no browser evidence** (rows 10 and 38): the checks ran on the final tree, below;
  - the superseded Next (row 17);
  - intent readings (a), (b), (c), (d), (e), (f), (h) and (i) (rows 26–31, 33 and 34), which the intent selects;
  - the spec and sprint status missing from the diff (row 37): finalization adds them.

### Follow-up review recommendation

`followup_review_recommended: false`. This was a first pass. It patched entries at high 0, medium 1 and low 4, which is below the bar of any `high` or two `medium`.

### Verification performed

- **Host build.** `C=~/.pico-sdk/cmake/v4.3.4/bin; $C/cmake --preset host && $C/cmake --build --preset host && $C/ctest --preset host` passed 575/575 on the final tree. That includes `web_console`, `pack_web` and the 42 `ConsoleServerTest` cases of `console_http_test`.
- **Node.** `node --test tests/web/console_test.mjs` passed 238/238.
- **Firmware.** `pico2_w` and `pico2_w_debug` were relinked after deleting `picoloco.elf` and `.uf2`, and rebuilt again after the patches.
  - Both link and pass the flash-reserve and lwIP/mbedTLS checks.
  - The Release image ends at `0x10080c40` and the Debug image at `0x10085984`, against story 1.13's `0x100803d8` and `0x10085114`. Both are clear of `0x103FD000`.
- **Greps.**
  - No `color:` names `--green`, `--peach`, `--teal`, `--mauve`, `--red` or `--subtext0`.
  - No `outline: none` or `outline: 0` appears.
  - `aria-live` appears only on `#hwToast`, and `innerHTML` is assigned only `LOCK_ICON` and `DEVICE_ICONS[…]`.
  - No remote URL, font, `@import`, `prefers-color-scheme` or `serviceWorker` appears, and `src/` is unchanged.
- **Matrix audit.** Each of the 15 rows has a covering test that ran and passed.
- **Mutation checks.**
  - The implementation run broke the new code 11 ways, and each broke a test.
  - The review's order test fails under the verification-gap reorder; `web/app.mjs` was restored byte for byte.
- **Headless Chrome.** Playwright 1.65.2 drove the installed Google Chrome against a stub API, on the final tree. It passed 103/103 checks:
  - the Tab order with the drawer closed and open, in both themes;
  - the ring's color and 2 px offset, unclipped by any ancestor, with no ring after a mouse click;
  - the computed Latte and Macchiato text colors;
  - reduced motion on every element and pseudo-element;
  - the 44 px targets at 320, 350, 839, 840 and 1440 px;
  - the accessibility tree: the `Devices` group, the Last Payload region and the restricted card's description;
  - the announcement sequence, with each toast emptied 2.35 s after it shows.

  The review patch's own check passed 10/10. Screenshots of the ring are in the session's `files/a11y-screenshots/`.
- **WebKit and Firefox.** WebKit 27.2 and Firefox 159.0 were installed into a throwaway `build/pw-browsers` and deleted afterwards. They passed the Tab-order, ring and reduced-motion checks (88/88), and the patch check 10/10 each.
- **Not performed:**
  - a real screen reader (VoiceOver, NVDA);
  - a real Safari or iOS device (WebKit stood in);
  - the console served by a Pico 2 W.

### Residual risks

- **Toasts written in one turn.** When a read writes two toasts, only the last is shown and announced. This happens with a command failure followed by a failure announcement, or an announcement followed by a failed Sync's toast. In the first case, the failure note appears without an announcement of its own.
- **Track announcements.** A change that coincides with another toast, or with this console's pending command or switch, is never announced. A Pico restart, or an output that drops out and comes back, can announce an unchanged track.
- **Contrast in place.** The minimums are met against opaque crust, mantle and base.
  - Translucent glass over a bright cover can read lower.
  - The pending keycap, dimmed to 60 % as DESIGN.md prescribes, reads about 2.3:1 in Latte.
  - The Latte ring over the play key's glow reads about 2.4:1 at its lower edge. The spec's "outside … its glow" describes key-states.html's same 2 px ring.
- **Shortcuts.** `M` and `T` stay global single-letter shortcuts with no off switch (WCAG 2.1.4), as UX-DR22 prescribes.
- **Screen-reader gaps.**
  - Pending volume levels are visual only.
  - The theme pill changes its label as well as `aria-pressed`.
  - Idle and no-active-device states are not announced.
- **Dimmed controls on focus.** A focused restricted card, or a focused unavailable fader, shows at full opacity while it has focus. It still shows its lock, `Restricted` or `—`.
- **The accessibility-tree check.** In the implementation run, Chrome's DevTools reported `valuetext: ""` for every ARIA slider. `Not available` was confirmed through an element named by it.
- **Deferred.** `color-scheme` per theme (story 1.13), and the Latte contrast of the drawer's JSON keys and route tag.
