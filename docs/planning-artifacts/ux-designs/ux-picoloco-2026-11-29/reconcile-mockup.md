# Reconcile — mockup vs. DESIGN.md / EXPERIENCE.md

Inputs: `.working/extract-mockup.md` (line refs `L###` point into `mockups/picoloco_rp2350_spotify_connect_console.html`), `DESIGN.md`, `EXPERIENCE.md`. Date: 2026-11-29.

Verdict: **gaps found** — 5 real gaps, plus minor omissions. Intentional departures are listed separately and are not counted.

---

## A. Real gaps (missing or misstated in the spines)

### G1. Glass / surface / shadow token set mostly missing; one token referenced but undefined
DESIGN frontmatter keeps only `chassis` bg and `transport-key` bg. Dropped from the mockup (L48–79, L120–150):
- `--bay-bg`, `--card-bg`, `--well-bg`, `--glass-border`, `--chassis-border`, `--glass-control-hover` (both themes). DESIGN's State table says hover uses `glass-control-hover`, but that token is never defined.
- Latte value for `--glass-control-bg` (`rgba(255,255,255,0.62)`) and `--device-active-bg` (`rgba(136,57,239,0.12)`).
- All 7 shadow tokens (`--chassis-shadow`, `--specular-rim`, `--well-shadow`, `--control-shadow`, `--play-shadow`, `--device-active-shadow`, `--sleeve-shadow`), Macchiato and Latte. Elevation & Depth describes them only in words.
- `--ambient-filter`, `--ambient-vignette` (only the 0.42/0.16 opacity is recorded).
- **Misstated:** `play-key.foreground: {colors.crust}`. In Latte the mockup uses `--play-fg: #eff1f5` (base-latte), not crust-latte (L141). `--play-border` is also missing.

### G2. Dot-grid background dropped
Body background is a dot grid: `radial-gradient(var(--dot-grid) 1px, transparent 1px)` at `18px 18px` (L181–182). `--dot-grid` is `rgba(183,189,248,0.055)` in Macchiato and `rgba(76,79,105,0.08)` in Latte (L77/L149). Neither spine mentions it.

### G3. No motion spec: easing, keyframes, durations and the visualizer look are unrecorded
DESIGN has no Motion section and EXPERIENCE only covers reduced motion. Missing:
- `--ease-tactile: cubic-bezier(0.22, 1, 0.36, 1)` (L87). DESIGN says "tactile easing" without a value.
- `pulseLed` 2.6s ease-in-out infinite, opacity 1→0.55 and scale 1→0.92 (L351, L373).
- `spinPlatter` 14s linear infinite (L565).
- Vinyl carriage slide: `translateX(sleeve×0.24)` paused → `sleeve×0.56` playing, 0.65s tactile (L529–543).
- Visualizer: a 26px pill strip with 5 bars 4×14px, gradient **pink→mauve→teal**; `eqBounce` scaleY 0.28→1, 0.72s alternate with per-bar durations and delays (L706–745). Frozen state: `scaleY(0.24)` in `surface2`. DESIGN only says "5-bar visualizer (frozen grey when paused)".
- Drawer 0.32s, chevron 0.28s, toast 0.25s, progress width 0.35s linear, ambient image 0.65s, stage glow 0.7s, theme crossfade 0.28s.

### G4. Ambient per-track color has no token or source rule
`--ambient-rgb` drives the vignette tint, stage glow (0.34), progress-fill glow (0.45) and vinyl center-label gradient (L44, L513, L602, L839). The default is mauve `198,160,246`. The mockup sets it per sim track and per theme (L2357–2358, SIM_TRACKS). Live mode never updates it, so it stays on the last sim/default value. DESIGN says the stage glow "takes the track's ambient color" and EXPERIENCE Flow 2 says "ambient color shifts". Neither spine:
- defines the token;
- says how a live track's color is derived (for example, sampled from the artwork or the fallback-cover palette);
- gives the Latte variant or the fallback when there is no artwork.

### G5. Latte text contrast is misstated or incomplete
Computed against Latte crust / mantle / base:
- green 2.53–2.96, peach 2.25–2.64, teal 2.83–3.31. DESIGN states "2.3–2.8:1", which is wrong for teal and green; the conclusion still holds.
- **`subtext0-latte` `#6c6f85` is 3.73–4.37:1**, below 4.5:1. It is the mockup's most-used tertiary text color (artist line, keycaps, card sub-meta, device meta, mute tag, empty state, mode buttons; L429–1450). DESIGN maps "tertiary text" to subtext0 with no Latte fix. `subtext1-latte` (4.73+) passes.
- Related: the added focus ring uses `lavender-latte` `#7287fd`, which is 2.4–2.8:1 on Latte surfaces. That is below 3:1 for a non-text indicator, so the ring needs a Latte variant.

---

## B. Minor omissions (low impact; fill when convenient)

| Item | Mockup | Spine status |
|---|---|---|
| Corner screws | 4 × 8px circles, `crust` fill, `glass-border` rim, `overlay0` slot at −35°, 9px inset, aria-hidden (L255–275) | Named only ("corner screws", "circles") |
| Keycap variants | `.keycap-hint` / `.shortcut-cap` mono 9.5/700, subtext0, radius 4; play-key cap is translucent (Mac `rgba(24,25,38,.22/.28)`, Latte `rgba(255,255,255,.24/.34)`) L934–945 | Size only; play-key variant missing |
| Theme toast copy | `Catppuccin Latte` / `Catppuccin Macchiato`, mauve tone (L2129) | EXPERIENCE: "A toast names the theme"; copy not in the verbatim list |
| Theme icon color | Mauve; **peach in Latte** (L413–415) | Not stated |
| Typography sizes | Theme pill 11.5/700; bay header 11.5/700; dock label 12.5/700; dock pills 10.5; mute `M` tag 8.5 mono; toast 12/600; mDNS badge **mono** 11/600; drawer banner 11.5 / lh 1.48; route tag mono 10 pink | Absent, or `meta` token is sans (mDNS is mono) |
| Vinyl detail | Center label (38%) repeats the artwork over an ambient gradient; spindle cap 15px; groove / sheen gradients; sleeve 12px spine highlight; stage glow ellipse `sleeve×1.15 × ×0.92`, blur 24px | Not described |
| Active device card | Meta `Active` in green 700, icon tinted mauve, LED green pulsing | Partly (mauve border + bg only) |
| Mode switch | Active `Simulator` button green; active `Live` button mauve | Not described (dock pill only) |
| Dock mode pill copy | `Live Pico API` (L1779, L2667) | DESIGN says `Live`, not declared as a change |
| Cover generator | 4 designs (heptagram / tuning fork / peaks / oscilloscope) with extra colors `sky` and `gold` outside the palette (L1857–1932) | "Generated SVG in theme palette"; extra hues unrecorded |
| Toasts not mapped | `Restarted track`, `Synced with picoloco.local`, `State refreshed`, `Simulator mode active`, `Playing` / `Paused` | Sync and mode-switch toast copy unspecified |
| Toast position | bottom 18px, padding 8×15, shadow `0 12px 30px rgba(0,0,0,.35)` | Position and offset unstated |

Checked and consistent: Catppuccin hex values (both themes); radii scale; breakpoints 840 / 350; sleeve clamps; chassis blur; transport 1 : 1.38 : 1 grid and 56px keys; fader 46px housing, 5px slot, 22×28 cap, 21 ticks; device card 50px / 30px icon box; dock 44px; progress gradient; JSON syntax colors; toast mantle + mauve border + tone LED, z 50, 80px slide; mute 46px with `M` tag; system font stacks; no external assets.

---

## C. Intentional departures (declared in the spines; not gaps)

1. **Unused tokens dropped:** `surface0`, `overlay2`, `blue` (DESIGN › Colors). The Hysteria sim track's ambient color uses blue, which is sim-only.
2. **Latte text-safe variants added** (`*-text-latte`) instead of the mockup's raw green, peach, teal, mauve and red text.
3. **Vinyl stays dark in both themes.** The mockup's hard-coded Macchiato vinyl is kept on purpose (Do's & Don'ts).
4. **States added that the mockup lacks:** focus ring, pending, disabled, restricted device (lock glyph), transferring, error in the title area, volume unavailable, rate limited, auth expired, first load, recovered, and a `Simulator` tag next to the status label.
5. **Behavior overrides of mockup shortcuts:** no optimistic play/pause swap or 1200ms lock (state changes on confirmation); no fixed 260ms device confirmation (~10s / ≈4 polls with rollback); `Connected to Live Pico API` toast only after the first success; `Sending…` pending toast.
6. **Header LED persistence:** stays red for as long as the error lasts. The mockup resets it on the next render.
7. **Live mode by default; Simulator hidden in the drawer.** The mockup boots into Simulator.
8. **Keyboard rules tightened:** shortcuts ignored on focused controls and on auto-repeat; Home/End added on the fader.
9. **Accessibility additions:** `aria-valuetext` on the fader, a `progressbar` role, `aria-pressed` on the theme and mode buttons, an inert collapsed drawer, a drawer banner that is not a live region, and full reduced-motion coverage.
10. **Microcopy rewrites in the spine's voice:** a single `…` replaces `...`; idle artist `Pick a speaker below to start.` (mockup `Select a device to start playback`); 404 copy `No speaker is active — pick one below.` (mockup toast `No active speaker — tap a device`); `Previous track` / `Next track` sentence case. Technical codes stay drawer-only.
11. **Polling** paused while the tab is hidden; Sync joins an in-flight poll instead of starting a new one.
12. **`backdrop-filter` fallback** to a solid chassis background.
13. **Touch-target exception** for the drawer's mode and Sync buttons (30–32px, George-only).
