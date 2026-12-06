---
title: 'Story 1.13: Apply the responsive PicoLoco visual design and themes'
type: 'feature'
created: '2026-12-06'
status: 'done'
baseline_revision: '256deb606a19ccebd88baf2668bc07e0490b3832'
review_loop_iteration: 0
followup_review_recommended: false
context:
  - '{project-root}/docs/implementation-artifacts/epic-1-context.md'
  - '{project-root}/docs/planning-artifacts/ux-designs/ux-picoloco-2026-11-29/DESIGN.md'
  - '{project-root}/docs/planning-artifacts/ux-designs/ux-picoloco-2026-11-29/EXPERIENCE.md'
warnings: [multiple-goals, oversized]
deferred:
  - summary: >-
      Neither theme declares `color-scheme`, so parts the browser draws itself, such as the page's scrollbar on Windows and Linux, stay light over the dark Macchiato page.
    evidence: |-
      `web/console.css` sets no `color-scheme` on `:root` or on `:root[data-theme="latte"]`. The dark page has shipped without it since story 1.6, so the issue is older than story 1.13. Latte's light default happens to be right.
      To settle it, add `color-scheme: dark` to `:root` and `color-scheme: light` to the Latte block. Then check the page's scrollbar and the drawer's Last Payload box in Chrome on Windows, in both themes.
    location: >-
      web/console.css :root and :root[data-theme="latte"]
    severity: low
---

<intent-contract>

## Intent

**Problem:** Stories 1.6 to 1.12 ported the mockup's Macchiato bays, stage, controls, dock and toast, but not the rest of the designed console (FR7; UX-DR1, UX-DR3–11, UX-DR25, UX-DR29):
- there is no header: no wordmark, no `picoloco.local` badge with its status LED, and no theme pill;
- there is no Latte theme, no theme toggle and no `T` key;
- there is no two-bay layout at 840 px, no ambient artwork backdrop, no artwork color sampling and no `backdrop-filter` fallback;
- the paused visualizer freezes mid-bounce instead of at 24 %;
- DESIGN.md's radius, spacing and motion scales are not custom properties.

**Approach:** Finish porting the mockup in `web/`:
- a token layer for both themes, switched by `data-theme` on `<html>`;
- the header, with an LED derived from the stage's state;
- a theme pill and `T` that flip and store the theme;
- the wide layout;
- the ambient backdrop, tinted by a sampled color or a generated cover's;
- the remaining CSS fixes.

The Pico and its API are unchanged.

## Boundaries & Constraints

**Always:**
- **Local only** (AD-9, NFR5):
  - system fonts and inline SVG only;
  - no web fonts or icon fonts, and nothing else loaded from outside the Pico, except track artwork and its sample (below);
  - no inline `<script>` or `style=""`, both of which the CSP forbids;
  - no `innerHTML` in new code;
  - no service worker and no offline cache.
- **Tokens.** `:root` holds Macchiato and `:root[data-theme="latte"]` holds Latte.
  - **Theme tokens**, all in both blocks:
    - every palette color in DESIGN.md's frontmatter, `crust` to `pink` and `play-hover`, with each one's `-latte` sibling in Latte (`play-fg-latte` is Latte's `--play-fg`). The text-safe variants and `focus-ring-latte` belong to story 1.14;
    - every component token the mockup defines (mockup :17–150): the glass surfaces, the shadows, the ambient filter, opacity and vignette, the dot grid, the play key, the active device and the sleeve shadow;
    - `--ambient-rgb`, at DESIGN.md's `default-rgb`;
    - new component tokens for the play key's keycap background and border (mockup :934–944), and for the theme icon's color (mauve, peach in Latte; mockup :408–415).

    Latte redefines every theme token. Apart from those tokens, only the pill's icon and name rules change per theme. Remove `--surface0`, `--overlay2` and `--blue`: DESIGN.md drops them and nothing uses them.
  - **Theme-independent tokens:**
    - DESIGN.md's radius scale, `--radius-xs` to `--radius-full`;
    - its spacing scale, `--space-1` to `--space-7`, with `--chassis-max` and `--chassis-max-wide`;
    - its named motions, `--motion-press`, `--motion-hover`, `--motion-theme-fade`, `--motion-led-pulse`, `--motion-vinyl-spin`, `--motion-vinyl-slide`, `--motion-drawer`, `--motion-toast`, `--motion-progress` and `--motion-ambient-swap`;
    - the existing fonts and `--ease-tactile`.
  - **Where the tokens are used:**
    - every `border-radius` equal to a scale value uses that scale's token; pills use `--radius-full`;
    - the body's and the chassis's padding and width, and the gaps between bays (14/18 px), between cards (12 px) and inside cards (8 px), use spacing tokens;
    - every transition or animation that runs one of DESIGN.md's named motions uses its token.

    Other literal values stay as they are.
  - **The record keeps its dark colors.** The vinyl, the spindle and the sleeve's bevel are the same in both themes (DESIGN.md Do's).
- **Theme.**
  - The theme is Macchiato unless the browser's storage holds `latte` under `picoloco_catppuccin_theme`. Any other value, no storage, or a storage that throws gives Macchiato. Nothing uses `prefers-color-scheme`.
  - `web/theme-boot.js` is a classic script loaded before the stylesheet. When `latte` is stored, it puts `data-theme="latte"` on `<html>` before the first paint. From `start()` on, `app.mjs` keeps `data-theme` set to the current theme.
  - The pill and `T`/`t` flip between Macchiato and Latte:
    - the choice is stored, and a failing write is ignored;
    - the pill shows the moon and `Macchiato`, or the sun and `Latte`; both are in the markup, and CSS shows one;
    - `aria-pressed` is `true` for Latte, and `aria-label` is `Theme: Macchiato` or `Theme: Latte`;
    - a mauve toast says `Catppuccin Macchiato` or `Catppuccin Latte`.

    Loading the page never shows the toast.
  - **`T` follows `M`'s rules:**
    - it is ignored with Ctrl, Cmd or Alt held, on auto-repeat, and in a form field or editable element;
    - it works while a button or the fader has focus;
    - its default is prevented.
  - The pill is never disabled, in any mode or state. A pointer click leaves it unfocused, as for the other buttons.
  - Colors fade over 0.28 s on `html`, `body` and the chassis, as in the mockup.
- **Header.** It sits inside `main`, before the bays (mockup markup :1549–1581, CSS :280–430), and holds:
  - the brand mark, a mauve ring with a green dot;
  - `PicoLoco`;
  - the mono `picoloco.local` badge, with the LED `#headerStatusLed`, which is `aria-hidden` and `led-peach` in the markup;
  - the theme pill `#btnThemeToggle`, with `title="Switch theme (T)"`, `aria-keyshortcuts="T"`, a `T` keycap, and a 44 px hit area from invisible padding.
- **Header LED.** It follows the stage's own state (`viewOf`), so the stage's text always says what the LED shows. Pending commands and transfers do not change it.

  | Stage | LED |
  |---|---|
  | An error line in red: the Pico is unreachable, or the status is `offline`, `spotify_unavailable`, `auth_expired` or `unprovisioned` | `red`, steady |
  | `playing` | `green`, pulsing |
  | `idle` or `no_active_device` | `off` |
  | Anything else: before the first snapshot, `starting`, `paused` or `rate_limited` | `peach`, steady |
- **Layout** (the mockup's 840 px rules):
  - Below 840 px, the console stays one 440 px column, as today.
  - From 840 px:
    - the body's padding is 28/24/44 px;
    - the chassis is up to 1040 px wide, with 20/22/18 px padding and a 24 px radius;
    - the two bays sit side by side, with an 18 px gap and equal heights;
    - each bay has 20 px padding.
  - At 350 px and narrower, the Devices card shows one column, as today.
  - No width from 320 px up has horizontal overflow.
- **`backdrop-filter` fallback.** Where neither `backdrop-filter` nor `-webkit-backdrop-filter` is supported, the chassis has a solid `--base` background.
- **Ambient** (DESIGN.md Colors and Fallback artwork; EXPERIENCE.md "Artwork unavailable"):
  - **Backdrop.** A fixed `#ambientBackdrop` (`aria-hidden`, first in `body`; mockup CSS :201–221) shows the same cover as the sleeve, as a CSS `background-image`. Its `url("…")` percent-encodes `"`, `\` and line breaks.
  - **`--ambient-rgb`** is the first of these that applies:
    1. the generated cover's accent in the current theme, while a generated cover shows (no URL, or the image failed);
    2. the color sampled from the real artwork, once sampling succeeds;
    3. the theme's default mauve: `198, 160, 246`, or `136, 57, 239` in Latte.
  - **Sampling.**
    - It loads the same `https://` URL in a separate anonymous-CORS image, draws it on a 16×16 canvas and reads the pixels. A load failure or a blocked read gives no color.
    - The sleeve, the label and the backdrop never depend on it.
    - A sample for artwork no longer shown, or for artwork that failed to load, changes nothing.
  - **Theme switch.** It regenerates a shown generated cover (sleeve, label and backdrop) in the new palette, with the new accent, and moves a default ambient to the new theme's mauve. Real artwork is not reloaded, and a sampled color stays.
  - **Fades.** Where `@property` is supported, `--ambient-rgb` changes fade over 0.65 s. The backdrop image crossfades over 0.65 s, as in the mockup.
- **Generated covers** use the mockup's palette for the current theme (mockup :1857–1884), still without its demo text.
- **Visualizer.** Paused bars are still at `scaleY(0.24)` in `--surface2`, with no animation, instead of frozen mid-bounce. The playing bounce is unchanged.
- **Reduced motion.** Under `prefers-reduced-motion: reduce`, every motion this story adds is removed, along with the existing ones: the theme fades, the chassis width change, the ambient swap, the backdrop transitions and the theme pill's press.

**Never:**
- Never change the Pico firmware, `/api/*` or the snapshot. The only C++ change is the asset MIME test, which learns `.js`.
- Never recolor the vinyl per theme, never store the mode, and never let the theme toggle send anything to the Pico.
- Never let a failed artwork load or a blocked sample block the console (NFR5): the generated cover and its tint need nothing from the network.
- Out of scope:
  - Latte's text-safe status colors, `subtext1` for small text, and the themed `:focus-visible` ring (UX-DR2, UX-DR20; story 1.14);
  - the reading-order audit, announcements, and the rest of the keyboard and reduced-motion audit (story 1.14);
  - resource budgets (story 1.15).

## I/O & Edge-Case Matrix

| Scenario | Input / State | Expected Output / Behavior | Error Handling |
|---|---|---|---|
| First visit | Nothing stored | `data-theme="macchiato"`; the pill has `aria-pressed="false"` and `aria-label="Theme: Macchiato"`; no toast | No error expected |
| Toggle | A click on the pill, then `T` | Latte: `data-theme="latte"`, `aria-pressed="true"`, `Theme: Latte`, `latte` stored, and the mauve toast `Catppuccin Latte`. Then Macchiato again, with `Catppuccin Macchiato` | No error expected |
| Reload in Latte | `latte` stored | `theme-boot.js` sets `data-theme="latte"` before the stylesheet; the console starts in Latte with no toast | No error expected |
| Bad storage | `dark` stored, or a storage that throws on read and write | Macchiato; toggling still flips this page | Nothing is thrown; the choice is not kept |
| Suppressed `T` | `T` with Ctrl, Cmd or Alt, on repeat, or in a form field | Nothing happens, and the default is not prevented | No error expected |
| Focused control | `T` while a key or the fader has focus | The theme toggles | No error expected |
| Generated cover | A track without artwork whose cover is heptagram, then a switch to Latte | The sleeve, label and backdrop show `coverDataUri(heptagram, "latte")`; `--ambient-rgb` goes from `198, 160, 246` to `136, 57, 239` | No error expected |
| Real artwork | An `https://` cover_url | The sleeve, label and backdrop show the URL; `--ambient-rgb` is the theme's mauve; a sample is requested for that URL. A sample of `12, 34, 56` sets `--ambient-rgb` and survives a theme switch | No error expected |
| Sampling blocked | The sample gives no color | `--ambient-rgb` stays the theme's mauve and follows the theme | No error expected |
| Artwork fails | The image errors | The generated cover in the current theme shows everywhere, with its accent; a later sample changes nothing | No error expected |
| Stale sample | A sample for an earlier track arrives | Nothing changes | No error expected |
| LED | Each stage state | As in the LED table. Red while unreachable, and back to the state's color when a snapshot arrives | No error expected |
| Layout | 320, 350, 351, 839, 840 and 1440 px wide | Stacked up to 839 px and two bays from 840 px; one device column up to 350 px; no horizontal overflow | No error expected |

</intent-contract>

## Code Map

**Browser (`web/`):**
- `web/index.html`
  - `<head>`: the CSP (:6), the stylesheet (:9) and the module (:10). `theme-boot.js` goes before the stylesheet.
  - `<body>` (:12): `#ambientBackdrop` goes first.
  - `main` (:13): the screws (:14–17), then `.rack-main-grid` (:19). The header goes between them.
  - The toast (:226) is unchanged.
- `web/console.css`
  - The tokens: `:root` (:7–77), and the 840 px sleeve size (:80–84).
  - The page and the chassis: `html, body` (:93), `body` (:104), `.console-chassis` (:118), the screws (:132–156), `.rack-main-grid` (:158) and `.rack-bay` (:164).
  - The stage: `.stage-glow` (:261), `.vinyl-carriage` (:282), `.viz-bar` (:478) and `.visualizer-strip.paused .viz-bar` (:499, the mid-bounce freeze).
  - The LEDs: `.led*` and `pulseLed` (:546–583).
  - The rest: the play key's keycap (:742), the 350 px device rule (:1056), the 840 px dock and drawer rules (:1209, :1332), the toast (:1521) and reduced motion (:1553–1575).
  - The hard-coded colors are the vinyl, spindle and sleeve bevel (:304–440), which stay; the play keycap (:743–744), which becomes tokens; and the toast's shadow (:1535), which is the same in both themes.
- `web/app.mjs`
  - The header comment (:1–22) and the env contract (:124–126).
  - The cover import (:24), the snapshot import (:53) and the transport import (:54–68).
  - `el` (:128–167), `artworkKey` (:198), `setAmbient` (:313), `showCover` (:317–331), `renderArtwork` (:333–354), `render` (:379–396) and `showToast` (:486).
  - `onKeydown` (:1123–1140) and `start()` (:1142–1190), whose button loop at :1165–1178 blurs on a pointer click.
  - The window wiring (:1193–1201).
- `web/cover.mjs` -- the whole file: `PALETTE` (:6–18), `DEFAULT_AMBIENT_RGB` (:21), `DESIGNS` (:25–69, with `accent` and `accentRgb` as Macchiato literals), `coverSvg` (:91) and `coverDataUri` (:106).
- `web/snapshot.mjs` -- `viewOf` (:27–40) and `linesFor` (:46–75). `error` is already true exactly for the red rows of the LED table.
- `web/transport.mjs` -- `shortcutFor` (:151–182), with the `m`/`M` branch at :178.
- `web/diagnostics.mjs:21` (read only) -- `ERROR_STATUSES` names the same four statuses.

**Visual source (read only):**
- `mockups/picoloco_rp2350_spotify_connect_console.html`
  - The tokens: Macchiato (:17–88) and Latte (:90–150).
  - The 840 px rules: :153–160, :192–196, :244–250, :441–447 and :461–465.
  - The transitions: `html, body` (:178) and the chassis (:241).
  - The ambient backdrop (:201–221).
  - The header CSS: `.hw-header` (:280), `.brand-cluster` (:294), `.brand-title` (:302), `.brand-mark` (:313), `.mdns-badge` (:324), the theme pill with its Latte icon color (:378–415) and `.keycap-hint` (:417–430).
  - The Latte play keycap (:940–944) and reduced motion (:1513–1532).
  - The markup: the backdrop (:1537) and the header (:1549–1581).
  - The script: `THEME_PALETTES` (:1857–1884), `applyTheme` and its toast copy (:2105–2133), and the per-theme accent RGBs (`SIM_TRACKS`, :1963–2003).
- `docs/planning-artifacts/ux-designs/ux-picoloco-2026-11-29/mockups/key-states.html` (read only) -- the pill's `aria-pressed` and `aria-label="Theme: …"` (:1642, :2167), and the header LED in each state (:1637).

**Tests:**
- `tests/web/console_test.mjs`
  - The header comment (:1–3) and the imports (:9–86).
  - The harness:
    - `ELEMENT_IDS` (:90–132) and `BUTTON_IDS` (:135);
    - `FakeElement` (:137–283), whose `style.setProperty` records into `properties` and which has no `dataset`;
    - `fakeDocument` (:285–375), whose initial states mirror `index.html`;
    - `fakeEnv` (:377–415) and `started` (:490–500).
  - The cover tests, updated for the per-theme API:
    - `generated covers are local SVG…` (:857);
    - `without a cover URL…` (:873);
    - `real artwork keeps the default ambient color…` (:881);
    - `the generated cover and its tint follow the track` (:931);
    - `tracks that share a failing cover URL…` (:949).
  - The shortcut tables at :1474 and :2801, the `innerHTML` guard (:2000–2016), the asset list (:4467–4491), and the page-structure tests (:4493–4686).
- `tests/adapters/console_server_test.cpp:304-323` -- `ServesEveryPackedFileWithItsMimeType`, which expects `text/plain` for any extension other than `.html`, `.css` and `.mjs`. Mongoose serves `.js` as `text/javascript; charset=utf-8` (`third_party/mongoose/mongoose.c:4669`).
- `tests/tools/test_pack_web.py:143-155` -- packs the real `web/` directory dynamically, so it needs no change.

**Docs:**
- `README.md` `### Console`:
  - the intro (:333–345) and the stage list (:347–381);
  - the `M` paragraph (:422–447);
  - the Devices card (:455–480);
  - the drawer's 840 px sentence (:547).
- `docs/implementation-artifacts/sprint-status.yaml:53`.

## Tasks & Acceptance

**Execution:**
- `web/theme-boot.js` (new) -- A classic script, with no imports, that sets `data-theme="latte"` on `<html>` when `localStorage` holds `latte` under `picoloco_catppuccin_theme`, and that ignores any storage error. -- No Macchiato flash on a reload in Latte.
- `web/theme.mjs` (new, pure) -- Exports:
  - `THEME_STORAGE_KEY` and `DEFAULT_THEME`;
  - `THEME_COPY`, with `{ name, toast }` for each theme;
  - `themeOf(value)`, `otherTheme(theme)` and `themeLabel(theme)`;
  - `loadTheme(storage)` and `saveTheme(storage, theme)`, which take a Storage or null and never throw.

  -- The theme rules, testable without a DOM.
- `web/ambient.mjs` (new) -- Exports:
  - `SAMPLE_SIZE`, 16;
  - `ambientOf(data)`, pure, as in Design Notes;
  - `backdropImage(src)`, pure;
  - `sampleArtwork(doc, url)`, which uses the DOM and resolves to `"r, g, b"` or null.

  -- The sampling rules.
- `web/cover.mjs`
  - Per-theme palettes.
  - Each entry in `DESIGNS` holds an accent key and a `layers(palette)` function.
  - `accentRgb(design, theme)`, `coverSvg(design, theme)` and `coverDataUri(design, theme)`.
  - `DEFAULT_AMBIENT_RGB` with one value per theme.
  - Update the header comment.

  -- Covers and tints in either palette.
- `web/snapshot.mjs` -- `viewOf` also returns `led`, as in the LED table. -- One source for the stage's text and its LED.
- `web/transport.mjs` -- `shortcutFor` returns `"theme"` for `t` or `T` under `M`'s rules. Update the comment. -- The `T` key.
- `web/index.html` -- Add the boot script before the stylesheet, the backdrop first in `body`, and the header between the screws and the bays. The pill's icons and names are spans and SVGs that CSS shows per theme. -- The designed header.
- `web/console.css`
  - The token blocks and the new tokens. Remove the unused ones.
  - `@property --ambient-rgb`, the fades, the wide layout and the `@supports not` fallback.
  - The backdrop and the header, including the per-theme icon and name, the 44 px hit area and `.keycap-hint`.
  - The play keycap tokens, the paused visualizer, the token usage and the reduced-motion entries.
  - Update the header comment.

  -- Both themes and the full design.
- `web/app.mjs`
  - **Theme.** `start()` applies `loadTheme(env.storage)` before the first render, without a toast. A toggle stores the theme, renders it and shows its toast.
  - **Header.** `render()` sets the header LED's class to `led led-<view.led>`.
  - **Artwork and ambient.** The artwork state, the backdrop and the ambient follow Always, with a sample from `env.sampleArtwork(url)` when it is provided.
  - **Input.** `onKeydown` handles `"theme"`, and `start()` wires the pill's clicks.
  - **Env.** The contract gains the optional `storage` and `sampleArtwork`. The window wiring passes `localStorage`, guarded so a storage that throws gives null, and `sampleArtwork(document, url)`.
  - Update the header comment.

  -- The browser behaviour.
- `tests/web/console_test.mjs`
  - **Harness.** The new IDs and their initial states. `fakeEnv` gains a fake `storage` and a `sampleArtwork` whose promises the test settles.
  - **Matrix.** Every row except Layout, through the console.
  - **Pure functions.** `theme.mjs`, `ambientOf`, `backdropImage`, `accentRgb` for both themes (the mockup's `SIM_TRACKS` values), and `viewOf(...).led`.
  - **Boot script.** It runs under `node:vm` with a fake `localStorage` and `document`: `latte` sets the attribute; nothing stored, `dark` or a throwing storage leave it unset.
  - **Stylesheet.** Latte redefines every theme token of `:root`, and every `var(--x)` without a fallback names a defined or registered property.
  - **Page structure.** The header comes before the bays inside `main`, the backdrop is first in `body`, and the boot script comes before the stylesheet.
  - **Updates.** The five cover tests, the asset list (`ambient.mjs`, `theme.mjs`, `theme-boot.js`), the shortcut tables, and the header comment, which becomes stories 1.6 to 1.13.

  -- The rules under test.
- `tests/adapters/console_server_test.cpp` -- Expect `text/javascript; charset=utf-8` for `.js`. -- The boot script is served as JavaScript.
- `README.md` `### Console` -- Document:
  - the header and what its LED's colors mean;
  - the theme pill and `T`, Macchiato by default, and Latte remembered by this browser for the address it was opened at;
  - the two-bay layout from 840 px;
  - the ambient backdrop and its tint, including the mauve fallback.

  -- User documentation.
- `docs/implementation-artifacts/sprint-status.yaml` -- At finalization, set `1-13-apply-the-responsive-picoloco-visual-design-and-themes` to the run's final status. -- Sprint tracking.

**Acceptance Criteria:**
- Given the host preset, when `cmake --preset host`, `cmake --build --preset host` and `ctest --preset host` run, then every test passes, including `web_console`, `console_http_test` and `pack_web`.
- Given the `pico2_w` and `pico2_w_debug` presets, when both firmwares are built, then both link and pass the flash-reserve and lwIP checks, with the new assets packed.
- Given `web/` served with a throwaway stub API in headless Chrome, when the console is checked, then:
  - at 320, 350, 351, 839, 840 and 1440 px, `scrollWidth` never exceeds the viewport; the bays stack below 840 px and sit side by side from 840 px; the devices grid has one column up to 350 px;
  - the pill and `T` switch the computed `html` background between `#181926` and `#dce0e8`, and a reload keeps Latte;
  - the header LED's computed color matches the LED table for `playing`, `paused`, `idle` and `auth_expired`, and while unreachable;
  - paused visualizer bars compute to `matrix(1, 0, 0, 0.24, 0, 0)`;
  - with a real `https://i.scdn.co/…` cover, `--ambient-rgb` becomes a sampled color other than the default mauve, and the backdrop shows the cover.
- Given `src/` and `web/`, when searched, then:
  - no `@font-face`, `@import`, `prefers-color-scheme`, `serviceWorker` or remote URL appears;
  - `innerHTML` is assigned only `DEVICE_ICONS` entries and `LOCK_ICON`;
  - `.expose()` and `\bprintf\(` still match only their story 1.12 files.
- Given the README, when a user reads `### Console`, then it explains the header and its LED, the theme pill and `T` with its persistence, the wide layout and the ambient backdrop.

## Spec Change Log

## Review Triage Log

### 2026-12-06 — Review pass
- verdicts: 23 findings — high 0, medium 2, low 16, false 5, maybe-false 0
- Layers, in reporting order: blind hunter (rows 1–13), edge-case hunter (14–15), verification gap (16), intent alignment (17–23).
- Patched entries: A = rows 3 and 14; row 8; row 12; row 16. The step-03 implementation subagent ran in sync mode and could not be re-engaged, so the patches were applied directly.
- findings:
  - `low` `reject` `T` is a second global single-letter shortcut that can't be turned off (WCAG 2.1.4) — The intent prescribes it. Story 1.13's AC names `T`, and EXPERIENCE.md says the shortcuts "work wherever focus is", as the existing `M` does. A stray press only switches the theme back and forth. An off switch would be new UI, and the keyboard rules are story 1.14's (UX-DR22).
  - `low` `reject` The pill changes its `aria-label` and also uses `aria-pressed` — The key-states mockup prescribes exactly this: `aria-pressed` with `aria-label="Theme: Macchiato"` or `"Theme: Latte"`. EXPERIENCE.md asks for `aria-pressed` true in Latte. The fix would edit this build's spec and go against the design, and story 1.14 owns the accessible names.
  - `low` `patch` (A) `T` never fires on a non-Latin layout, and the tests' `code: "KeyT"` was never read — Real: `shortcutFor` read only `event.key`, so Greek `τ` or Cyrillic `е` did nothing, although the mockup matched `e.code`.
    - Fixed in `web/transport.mjs`. `letterOf()` takes the typed letter when it is a–z. Only when the key types a letter of another script does it fall back to the physical `KeyT` or `KeyM`, so AZERTY and Dvorak keep their letters.
    - `M` gets the same fallback, since the spec says `T` follows `M`'s rules.
    - The shortcut table gained Greek and Cyrillic cases, the same with modifiers or in fields, and Dvorak and dead-key cases. Mutation-checked: dropping the fallback fails it.
  - `low` `defer` Neither theme sets `color-scheme`, and there is no `theme-color` meta — Real, but older than this story: the dark Macchiato page has had no `color-scheme: dark` since story 1.6. On Windows and Linux the browser draws light scrollbars over it; Latte's light default is right. Recorded in `deferred`.
  - `low` `reject` The ambient tint swings on load and between tracks (mauve, then the first-load cover's peach, mauve while sampling, then the sample), and tracks of one album are sampled again — The spec prescribes these:
    - the backdrop mirrors the sleeve, which shows `designFor(null)` before the first snapshot, as it has since story 1.6;
    - the tint is the theme's mauve until a sample succeeds.

    Holding the previous tint, or caching samples by URL, would edit this build's spec. The shift is a partial 0.65 s fade under a blurred backdrop at 0.42 opacity.
  - `low` `reject` The 16×16 sample reads only a sparse grid of the cover, and max − min is chroma, not saturation — Real. Probed in headless Chrome:

    | Sample | Color |
    |---|---|
    | 16 px, low or high smoothing | `107, 103, 92` |
    | 64 px | `134, 126, 108` |
    | the full 640 px cover | `144, 134, 113` |

    WebKit and Firefox gave about `137, 127, 107`.
    - The suggested `imageSmoothingQuality = "high"` was applied, changed nothing in Chrome, and was reverted.
    - The fixes that work, a larger sample or stepwise downscaling, change the spec's 16×16 rule.
    - The tint is still a per-cover color, which is all the design asks for, so it is not worth that spec change. Recorded as a residual risk.
    - The comment and the test title now say "chroma".
  - `low` `reject` The sampled tint is not adjusted per theme, so near-white or near-black covers give faint glows — DESIGN.md asks only for the color sampled from the artwork. Clamping lightness and chroma per theme would be a new color rule and more than a direct correction, and the glows are decorative.
  - `low` `patch` The README says the tint is at "the edges of that backdrop", but the vignette puts it in its bright part and darkens the edges — Fixed: it now says the color tints "the vignette over that backdrop". The vinyl label's gradient sits under the cover image, so it needs no mention.
  - `low` `reject` Several new behaviors have no automated test: the reduced-motion list, the paused bars, the `@supports` fallback, the 840 px rules, the branch without `env.sampleArtwork` and the window wiring; and the palette names are listed by hand —
    - The window wiring has row 16's root cause and was patched there.
    - The CSS rules are covered by the spec's real-browser checks, which passed on the final tree: headless Chrome 53/53, and WebKit and Firefox 42/42. Text-matching tests would only restate the stylesheet.
    - The hand-written list is deliberate: DESIGN.md's text-safe and focus colors belong to story 1.14.
  - `low` `reject` Open tabs don't pick up a theme switch, since nothing listens for `storage` events — Real but rare: it needs two console tabs in one browser, and each picks up the choice on reload. A listener would be new behavior, beyond the spec and the design.
  - `low` `reject` (B) `backdropImage` percent-encodes `\`, so for such a URL the backdrop could load a different resource than the sleeve — Unreachable in practice:
    - Spotify's cover URLs never contain `\` or line breaks, and the Pico's JSON decoder passes no control characters.
    - A `"` is encoded the same way in both.
    - The spec prescribes the percent-encoding, and the worst case is a plain crust backdrop behind a correct sleeve.
  - `low` `patch` The new header rules use 10/14/8 px literals where spacing tokens exist — Fixed in `web/console.css`: `.hw-header`'s `gap`, `padding` and `margin-bottom`, and the `gap` of `.brand-cluster` and `.brand-title`, now use `--space-3`, `--space-5` and `--space-2`. Headless Chrome shows the same layout at every width.
  - `low` `reject` Nothing honors `prefers-reduced-transparency` — Neither the design nor the intent asks for it, browser support is partial, and few users set it. Adding it would be new behavior beyond the spec.
  - `low` `patch` (A) Edge case: on a non-Latin layout, the `T` shortcut does nothing — Same root cause as row 3; fixed there.
  - `low` `reject` (B) Edge case: a cover URL with `\`, LF or CR gives the backdrop a different URL than the sleeve's — Same root cause and reasons as row 11.
  - `medium` `patch` (pre-verified) Nothing runs `app.mjs`'s own window bootstrap, so removing the storage or sampler wiring, or no longer guarding `window.localStorage`, leaves every test green — Fixed: `tests/web/console_test.mjs` gained `withBootedConsole()`, which imports `app.mjs?boot=<case>` against a fake `window` and `document`. It checks that:
    - stored Latte starts in Latte, and a pill click writes `macchiato` back;
    - a `localStorage` getter that throws still lets the console start, in Macchiato;
    - an https cover creates an anonymous-CORS `IMG` for that URL.

    Mutation-checked: each of the three mutations fails it.
  - `false` `reject` The tests never compute styles or open a browser, so the rendered surface is unverified — This run exercised the real page on the final tree, in headless Chrome (53/53) and in Playwright's WebKit and Firefox (42/42). The checks covered:
    - the layout at six widths;
    - the LED's colors and pulse, and the paused bars;
    - switching the theme and reloading in it;
    - sampling a real `i.scdn.co` cover;
    - the `@supports` rule, reduced motion, and CSP errors.
  - `false` `reject` The LED is off for `no_active_device`, though the mockup turns it red on a 404, and pending commands never make it peach —
    - The red is the mockup's own API client reacting to an HTTP 404. Under AD-5, `no_active_device` is a status in a 200 reply.
    - EXPERIENCE.md, which overrides the mockup, gives the LED's colors per stage state: first load peach, playing green, paused peach, blocking red. The AC's Given lists only playback states.
    - A pending command shows on its own key, since the display changes only on confirmation.
  - `false` `reject` Real artwork that can't be sampled gets mauve rather than the generated cover's color, an order DESIGN.md's wording leaves open — DESIGN.md's Fallback artwork is "used when there is no artwork URL or the image fails; it also feeds the ambient backdrop", and EXPERIENCE.md's "Artwork unavailable" row agrees. Both tie the generated cover's color to that cover showing, and the AC's "or the documented default mauve" covers the rest.
  - `medium` `reject` Latte has no text-safe status colors, no `subtext1` for small text and no focus-ring token, so its small status text uses the plain, low-contrast palette — Real, but the intent excludes it. The epics give UX-DR2 to story 1.14, whose first AC says "Latte uses the specified text-safe status colors and subtext1-latte". Story 1.13's requirements list only UX-DR1, UX-DR3–11, UX-DR25 and UX-DR29.
  - `false` `reject` There is no `:focus-visible` rule, and `T` arrives in this story rather than in story 1.14 — The epics give the themed `:focus-visible` ring to story 1.14 (AC1, UX-DR20), and browsers still draw their default ring. Story 1.13's AC names `T` ("presses `T`").
  - `low` `reject` The theme fade covers only the page background and the chassis, and its test checks an attribute — True, and it is the spec's "as in the mockup": the composition reference fades exactly these, and every other element changes with its own 0.15 s hover transition. Fading every component would edit this build's spec and fight those transitions. The browser runs showed the fades in all three engines.
  - `false` `reject` The run stops at review: the sprint status is `review`, nothing is committed, and the spec is outside the diff — Review comes before finalization, which sets both to `done` and commits. The spec is kept out of the diff on purpose, as the claims file.

## Design Notes

**Why real artwork falls back to mauve, not to the generated accent.** DESIGN.md's Fallback artwork is "used when there is no artwork URL or the image fails; it also feeds the ambient backdrop", and EXPERIENCE.md's "Artwork unavailable" row says the same. The generated cover's color is the tint only while that cover shows. Over real artwork whose pixels can't be read, an unrelated design's accent would clash, so the neutral default ("if neither is available") applies, as story 1.6 already did.

**Why the LED follows `viewOf`.** The LED is decorative, and its meaning must always be in text (UX-DR7). Deriving it from the same view as the title, artist and label keeps the two consistent:
- `starting` shows `Connecting…`, so the LED is peach;
- `no_active_device` shows `Spotify Idle`, so the LED is off;
- `rate_limited` shows `Paused`, and its dock pill is already peach, so the LED is peach.

The display changes only on confirmation, so a pending command leaves the LED alone; the key's peach border shows it.

**Why a boot script.** Module scripts run after the first paint, so a reload in Latte would flash Macchiato and then fade. The CSP forbids an inline script, so a same-origin classic script runs instead. Its key and value repeat `theme.mjs`'s, and a `node:vm` test guards both.

**Why a separate sampler.** The displayed artwork must never depend on CORS, and a crossorigin `<img>` fails outright without the header. Spotify's CDN answers `access-control-allow-origin: *` (checked 2026-12-06), so sampling works in Live, and the second request is usually served from the HTTP cache.

```js
// ambientOf(data): the RGBA pixels at least half opaque, each weighted by
// its saturation (max − min), or their plain mean when every pixel is grey.
for (let i = 0; i + 3 < data.length; i += 4) {
  if (data[i + 3] < 128) continue;
  const w = Math.max(r, g, b) - Math.min(r, g, b);  // r, g, b = data[i..i+2]
  // add r·w, g·w, b·w and w; add r, g, b and 1 for the plain mean
}
// no opaque pixel → null; else the weighted (or plain) mean, rounded, as "r, g, b"
```

**The ambient fade.** It degrades to an instant change where `@property` is unsupported:

```css
@property --ambient-rgb { syntax: "<number>#"; inherits: true; initial-value: 198, 160, 246; }
html { transition: background-color var(--motion-theme-fade) ease, color var(--motion-theme-fade) ease,
  --ambient-rgb var(--motion-ambient-swap) ease; }
```

**The pill's icons and names** are both in the markup, and `:root[data-theme="latte"]` rules show one of each. They are right from the first paint and need no `innerHTML`; `app.mjs` sets only `aria-pressed` and `aria-label`.

## Verification

**Commands:**
- `C=~/.pico-sdk/cmake/v4.3.4/bin; $C/cmake --preset host && $C/cmake --build --preset host && $C/ctest --preset host` -- expected: the build succeeds and every test passes, including `web_console`, `console_http_test` and `pack_web`.
- `node --test tests/web/console_test.mjs` -- expected: every test passes.
- `C=~/.pico-sdk/cmake/v4.3.4/bin; $C/cmake --preset pico2_w && $C/cmake --build --preset pico2_w` -- expected: the firmware links, and the flash-reserve and lwIP checks pass.
- `C=~/.pico-sdk/cmake/v4.3.4/bin; $C/cmake --preset pico2_w_debug && $C/cmake --build --preset pico2_w_debug` -- expected: the Debug firmware links, and both checks pass.
- `grep -rnE "@font-face|@import|prefers-color-scheme|serviceWorker|(src|href)=\"https?:|url\(\s*['\"]?https?:" web` -- expected: no matches.
- `grep -n "innerHTML" web/*.mjs` -- expected: only assignments of `DEVICE_ICONS[…]` and `LOCK_ICON`.
- `grep -rn "\.expose()" src; grep -rnE "\bprintf\(" src` -- expected: the same files as after story 1.12.

**Manual checks (if no CLI):**
- Serve `web/` with a throwaway stub that answers `/api/state` with a chosen snapshot (or fails on demand) and the command POSTs. Drive `/Applications/Google Chrome.app` headless over the DevTools protocol, checking every item of the headless-Chrome acceptance criterion and taking screenshots at 390 and 1280 px in both themes.
- If Playwright's WebKit and Firefox can be installed into a temporary `PLAYWRIGHT_BROWSERS_PATH`, repeat the layout and theme checks in both, then delete them. Otherwise, record the Safari and Firefox runs as not performed.
- Compare every DESIGN.md frontmatter palette color (`crust` to `pink`, `play-hover`), and each `-latte` sibling, with the computed custom properties in both themes.

## Auto Run Result

Status: done

Finalization: every commit in this repository is SSH-signed through 1Password (`op-ssh-sign`). During the unattended run, two `git commit` attempts failed with `1Password: failed to fill whole buffer`, because nobody was there to approve the signing, and no unsigned commit was made. The run stopped as `blocked` with everything staged. The spec was then set to `done`, and the commit (`feat: apply the responsive PicoLoco visual design and themes (story 1.13)`) was made with the signing approved.

### Summary

The console now looks like the designed console in both Catppuccin themes, on phones and desktops.

- **Header.** It shows the brand mark, `PicoLoco`, the mono `picoloco.local` badge and the theme pill.
  - The badge's LED follows the stage: red with a failure line, green and pulsing while playing, off while idle or with no active device, and peach otherwise.
  - Pending commands and transfers leave it alone.
- **Themes.** Macchiato is the default. Latte is a `:root[data-theme="latte"]` block that redefines every theme token, checked against DESIGN.md.
  - The pill, `T` or `t` switch the theme, store the choice in the browser, and show a mauve `Catppuccin …` toast.
  - On a Greek or Cyrillic layout, the physical T key still switches the theme and the physical M key still mutes.
  - The classic `theme-boot.js` applies a stored Latte before the first paint, and the page's policy still allows no inline script.
  - Generated covers are drawn in the current palette.
- **Tokens.** DESIGN.md's radius, spacing and motion scales are custom properties, used where the spec says.
- **Layout.**
  - From 840 px, the console is up to 1040 px wide with the two bays side by side, at equal heights and with the larger padding and corners.
  - Devices drop to one column at 350 px and narrower, and nothing overflows sideways from 320 px.
  - Without `backdrop-filter`, the chassis is solid `--base`.
- **Ambient.**
  - A full-window backdrop shows the sleeve's cover, blurred and saturated.
  - `--ambient-rgb` is the generated cover's accent while one shows. Otherwise it is the color sampled from the real artwork, through a separate anonymous-CORS image on a 16×16 canvas, or the theme's mauve.
  - The tint fades over 0.65 s through `@property`.
- **Visualizer.** Paused bars rest at 24 % in `--surface2`.
- **Reduced motion.** Every new motion is removed under reduced motion.

### Files changed

- `README.md`: `### Console` explains the header and its LED, the theme pill and `T`, the wide layout, the backdrop and its tint, and the Devices columns.
- `docs/implementation-artifacts/spec-1-13-apply-the-responsive-picoloco-visual-design-and-themes.md`: this spec.
- `docs/implementation-artifacts/sprint-status.yaml`: story 1.13 marked `done`.
- `tests/adapters/console_server_test.cpp`: `.js` assets are served as `text/javascript`, and `theme-boot.js` is packed.
- `tests/web/console_test.mjs` (194 → 218 tests):
  - the theme, `T` and its layout fallback, the LED, covers in both palettes, sampling and the backdrop;
  - `theme-boot.js` run under `node:vm`, and `app.mjs`'s own bootstrap;
  - the Latte token parity and the `var()` references, checked against DESIGN.md;
  - the page structure and the asset list.
- `web/ambient.mjs` (new): `ambientOf`, `backdropImage` and `sampleArtwork`.
- `web/app.mjs`: the theme state, the header LED, the artwork, backdrop and tint, the `T` key, and the `storage` and `sampleArtwork` env wiring.
- `web/console.css`: both themes' tokens, the scales, the header, the backdrop, the 840 px layout, the `@supports` fallback, the play keycap tokens, the paused bars, the fades and reduced motion.
- `web/cover.mjs`: per-theme palettes, `accentRgb(design, theme)`, the theme-aware `coverSvg` and `coverDataUri`, and `DEFAULT_AMBIENT_RGB` per theme.
- `web/index.html`: the boot script, the backdrop and the header.
- `web/snapshot.mjs`: `viewOf(...).led`.
- `web/theme-boot.js` (new): applies a stored Latte before the first paint.
- `web/theme.mjs` (new): the theme rules, and storage access that never throws.
- `web/transport.mjs`: `t`/`T` mean `"theme"`; `letterOf()` falls back to the physical key for letters of another script.

### Review findings

**Pass 1:** 23 findings — high 0, medium 2, low 16, false 5, maybe-false 0. There was no `intent_gap` and no `bad_spec`.

The step-03 subagent ran in sync mode and could not be re-engaged, so the patches were applied directly. Four entries (5 rows) were patched:
- **(A) Shortcuts on non-Latin layouts** (low, 2 rows). `shortcutFor` falls back to the physical `KeyT` or `KeyM` when the key types a letter of another script; `M` follows `T`, as the spec's "T follows M's rules" requires. The tests were extended, and mutation-checked.
- **README** (low). The tint is on "the vignette over that backdrop", not on its edges.
- **Header spacing tokens** (low). `.hw-header`, `.brand-cluster` and `.brand-title` use `--space-3`, `--space-5` and `--space-2`.
- **Bootstrap test** (medium, pre-verified). `withBootedConsole()` runs `app.mjs`'s own window bootstrap and covers stored Latte, a blocked `localStorage` and the sampler. Mutation-checked against all three mutations.

One finding was deferred, in frontmatter `deferred`: no `color-scheme` per theme. It is low and older than this story.

Seventeen findings were rejected; the triage log has each reason:
- **Prescribed by the intent or the spec:**
  - `T` as a global letter shortcut;
  - the pill's changing `aria-label` with `aria-pressed`, from the key-states mockup;
  - the mauve dip while a sample is pending, and the first-load cover in the backdrop;
  - the percent-encoding in `backdropImage`, which is also unreachable with Spotify URLs (2 rows);
  - the theme fade limited to the page and the chassis, as in the mockup.
- **Sparse 16×16 sampling in Chrome.** Real, but the one-line smoothing hint has no effect there, and the fixes that work change the spec's 16×16 rule. Recorded as a residual risk.
- **New behavior beyond the intent:**
  - a per-theme clamp on the sampled color;
  - syncing the theme across tabs;
  - `prefers-reduced-transparency`.
- **CSS-only behaviors without automated tests.** The real-browser runs cover them; the window wiring was patched under row 16.
- **Out of scope by the intent:** Latte's text-safe colors, `subtext1` and the focus-ring tokens, which are story 1.14's UX-DR2 (medium).
- **False (5):**
  - the rendered surface being unverified (three engines checked);
  - the LED readings (EXPERIENCE.md's state table and AD-5's 200 `no_active_device` decide them);
  - the mauve fallback order (DESIGN.md's Fallback artwork and EXPERIENCE.md decide it);
  - the focus ring and `T` placement (the epics decide it);
  - the run stopping at review (finalization follows).

### Follow-up review recommendation

`followup_review_recommended: false`. This was a first pass, so `followup_pass` is empty. It patched 0 `high`, 1 `medium` and 3 `low` entries. That is below the bar of any `high` or two `medium`.

### Verification performed

- **Host build.** `C=~/.pico-sdk/cmake/v4.3.4/bin; $C/cmake --preset host && $C/cmake --build --preset host && $C/ctest --preset host` passed all 575 tests after the patches, including `web_console`, `console_http_test`, `pack_web`, `layering` and `check_layering`.
- **Node.** `node --test tests/web/console_test.mjs` passed 218 of 218.
- **Firmware.**
  - Both `pico2_w` and `pico2_w_debug` were relinked after deleting `picoloco.elf` and `.uf2`, before and after the patches.
  - Both link and pass the flash-reserve and lwIP/mbedTLS checks.
  - The Release image ends at `0x100803d8` (story 1.12: `0x1007e6b0`; the web assets add about 7 KB gzipped) and the Debug image at `0x10085114`. Both are clear of `0x103FD000`.
- **Greps.**
  - No `@font-face`, `@import`, `prefers-color-scheme`, `serviceWorker` or remote URL appears in `web/`.
  - `innerHTML` is assigned only `LOCK_ICON` and `DEVICE_ICONS[…]`.
  - `.expose()` and `\bprintf\(` match only the story 1.12 files.
- **Matrix audit.** Every browser row has a covering console test that ran and passed. The Layout row is covered by the browser runs, as the spec prescribes.
- **Mutation checks.** Each of these fails exactly its covering test:
  - dropping the storage wiring;
  - dropping the sampler wiring;
  - no longer guarding `window.localStorage`;
  - dropping the non-Latin key fallback.
- **Headless Chrome.** It ran over the DevTools protocol against a stub API, twice: before review and on the final patched tree. Both runs passed 53 of 53 checks:
  - the layout at 320, 350, 351, 839, 840 and 1440 px: no overflow, columns, padding and radii;
  - both palettes computed against DESIGN.md;
  - the LED's colors and pulse, including unreachable and recovered;
  - paused bars at `matrix(1, 0, 0, 0.24, 0, 0)`;
  - the 36 px pill with a 44 px hit area;
  - switching, storing and reloading in Latte, and the toasts;
  - `T` and Ctrl+T;
  - sampling a real `i.scdn.co` cover;
  - the `@supports` rule, `@property` and the fades;
  - reduced motion;
  - no console or CSP errors.
- **WebKit and Firefox.** Playwright 42/42, installed into a throwaway `build/` folder and deleted afterwards. They covered the layout at six widths, no html color fade at load, switching, reloading in Latte, `T`, the paused bars, the LED and real sampling.
- **Sampling probe.** In Chrome, the 16 px sample gives `107, 103, 92` at either smoothing quality, against `144, 134, 113` for the full cover.
- **Not performed:** a real Safari or iOS device (WebKit stood in), and the console served by a Pico 2 W.

### Residual risks

- **Darker tint in Chrome.** The 16×16 sample in Chrome is darker than the cover's mean (`107, 103, 92` against `144, 134, 113` in the probe), while WebKit and Firefox come close. Raising the sample size or downscaling in steps would fix it, but needs a spec change.
- **Latte contrast.** Latte's small green, peach and teal status text and its `subtext0` secondary text stay below 4.5:1 until story 1.14 applies the text-safe colors, and the browser's default focus ring is used until then.
- **Tint dip.** Between two tracks with real artwork, the tint dips toward mauve for the sample's latency, as the spec's precedence prescribes.
- **Page color fade.** Because of a WebKit load-fade workaround, `html` fades its own colors only after the first switch (`data-theme-switched`). Switching fades in all three engines.
- **Motion timings.** Some timings now follow DESIGN.md's named motions instead of the mockup:
  - device-card press: 0.12 s → 0.1 s;
  - dock hover: 0.16 s → 0.15 s;
  - stage glow: 0.7 s → 0.65 s;
  - theme pill background: 0.2 s → 0.15 s.
- **`color-scheme`.** Missing per theme; deferred.
- **Hardware.** No Pico 2 W or real-Safari run. The packed-asset MIME test and the WebKit run stand in.
