# Mockup extraction — `mockups/picoloco_rp2350_spotify_connect_console.html`

Source: 2,801 lines. `L###` = line number in source. Exact values only; no recommendations.
Structure: `<style>` L7–L1532 · `<body>` L1534 · `<script>` L1832–L2800.
Document: `<html lang="en" data-theme="macchiato">` L2 · viewport `width=device-width, initial-scale=1.0` L5.

---

## 1. VISUAL TOKENS

### 1.1 Colors — Catppuccin palette (`:root, [data-theme="macchiato"]` L17–18; `[data-theme="latte"]` L90)

| Token | Macchiato (dark, default) | Latte (light) |
|---|---|---|
| `--crust` | `#181926` L20 | `#dce0e8` L92 |
| `--mantle` | `#1e2030` L21 | `#e6e9ef` L93 |
| `--base` | `#24273a` L22 | `#eff1f5` L94 |
| `--surface0` | `#363a4f` L23 | `#ccd0da` L95 |
| `--surface1` | `#494d64` L24 | `#bcc0cc` L96 |
| `--surface2` | `#5b6078` L25 | `#acb0be` L97 |
| `--overlay0` | `#6e738d` L26 | `#9ca0b0` L98 |
| `--overlay2` | `#939ab7` L27 | `#7c7f93` L99 |
| `--subtext0` | `#a5adcb` L28 | `#6c6f85` L100 |
| `--subtext1` | `#b8c0e0` L29 | `#5c5f77` L101 |
| `--text` | `#cad3f5` L30 | `#4c4f69` L102 |
| `--lavender` | `#b7bdf8` L31 | `#7287fd` L103 |
| `--blue` | `#8aadf4` L32 | `#1e66f5` L104 |
| `--teal` | `#8bd5ca` L33 | `#179299` L105 |
| `--green` | `#a6da95` L34 | `#40a02b` L106 |
| `--peach` | `#f5a97f` L35 | `#fe640b` L107 |
| `--red` | `#ed8796` L36 | `#d20f39` L108 |
| `--mauve` | `#c6a0f6` L37 | `#8839ef` L109 |
| `--pink` | `#f5bde6` L38 | `#ea76cb` L110 |

Usage counts of `var(--x)` in file: crust 6, mantle 2, base 1, surface0 **0**, surface1 1, surface2 3, overlay0 1, overlay2 **0**, subtext0 12, subtext1 7, text 12, lavender 8, blue **0**, teal 2, green 10, peach 7, red 8, mauve 20, pink 3.

### 1.2 Colors — semantic / glass tokens

| Token | Macchiato | Latte |
|---|---|---|
| `--ambient-filter` | `blur(64px) saturate(165%) brightness(0.75)` L41 | `blur(64px) saturate(145%) brightness(1.04)` L113 |
| `--ambient-opacity` | `0.42` L42 | `0.16` L114 |
| `--ambient-vignette` | `radial-gradient(circle at 28% 36%, rgba(var(--ambient-rgb), 0.20) 0%, rgba(24, 25, 38, 0.72) 68%), linear-gradient(180deg, rgba(24, 25, 38, 0.24) 0%, rgba(24, 25, 38, 0.86) 100%)` L43–45 | `radial-gradient(circle at 28% 36%, rgba(var(--ambient-rgb), 0.10) 0%, rgba(220, 224, 232, 0.42) 70%), linear-gradient(180deg, rgba(239, 241, 245, 0.25) 0%, rgba(220, 224, 232, 0.62) 100%)` L115–117 |
| `--chassis-bg` | `rgba(36, 39, 58, 0.74)` L48 | `rgba(239, 241, 245, 0.88)` L120 |
| `--chassis-border` | `rgba(202, 211, 245, 0.14)` L49 | `#bcc0cc` L121 |
| `--bay-bg` | `rgba(30, 32, 48, 0.48)` L56 | `rgba(230, 233, 239, 0.56)` L128 |
| `--card-bg` | `rgba(36, 39, 58, 0.46)` L57 | `rgba(239, 241, 245, 0.64)` L129 |
| `--well-bg` | `rgba(24, 25, 38, 0.56)` L58 | `rgba(220, 224, 232, 0.68)` L130 |
| `--glass-control-bg` | `rgba(54, 58, 79, 0.56)` L59 | `rgba(255, 255, 255, 0.62)` L131 |
| `--glass-control-hover` | `rgba(73, 77, 100, 0.68)` L60 | `rgba(255, 255, 255, 0.86)` L132 |
| `--glass-border` | `rgba(202, 211, 245, 0.13)` L61 | `#bcc0cc` L133 |
| `--play-bg` | `#c6a0f6` L67 | `#8839ef` L139 |
| `--play-hover` | `#d1b2f8` L68 | `#782be0` L140 |
| `--play-fg` | `#181926` L69 | `#eff1f5` L141 |
| `--play-border` | `rgba(255, 255, 255, 0.34)` L70 | `rgba(255, 255, 255, 0.42)` L142 |
| `--device-active-bg` | `rgba(198, 160, 246, 0.16)` L74 | `rgba(136, 57, 239, 0.12)` L146 |
| `--dot-grid` | `rgba(183, 189, 248, 0.055)` L77 | `rgba(76, 79, 105, 0.08)` L149 |
| `--ambient-rgb` | `198, 160, 246` L79 (no latte value in CSS; set at runtime per track, L2358) | — |

Runtime `--ambient-rgb` per track (set on `<html>` style L2358): Pneuma `198, 160, 246` / latte `136, 57, 239`; No One Knows `245, 169, 127` / `254, 100, 11`; Everything In Its Right Place `139, 213, 202` / `23, 146, 153`; Hysteria `138, 173, 244` / `30, 102, 245` (SIM_TRACKS L1963–2004).

### 1.3 Typography

- `--font-sans`: `-apple-system, BlinkMacSystemFont, "Segoe UI", Roboto, Inter, Helvetica, Arial, sans-serif` L85
- `--font-mono`: `ui-monospace, SFMono-Regular, "SF Mono", Menlo, Consolas, "Liberation Mono", monospace` L86
- Base `html, body`: `font-size: 15px` L174, `line-height: 1.45` L175, `-webkit-font-smoothing: antialiased`.
- No font-size/weight/line-height custom properties; all hard-coded per selector:

| Selector | Family | Size | Weight | Other | Line |
|---|---|---|---|---|---|
| `.brand-title` | sans | 14.5px | 800 | letter-spacing 0.04em | L302–311 |
| `.mdns-badge` | mono | 11px | 600 | — | L324–337 |
| `.theme-pill-btn` | sans | 11.5px | 700 | — | L379–397 |
| `.keycap-hint` | mono | 9.5px | 700 | line-height 1.5 | L417–430 |
| `.bay-header` | sans | 11.5px | 700 | — | L467–476 |
| `.active-output-pill` | sans | 11px | 600 | — | L478–493 |
| `.track-title` | sans | 20px (23px ≥840px L764–767) | 800 | letter-spacing −0.02em | L753–762 |
| `.track-artist` | sans | 14px | 600 | — | L770–777 |
| `.card-label-row` | sans | 12px | 700 | letter-spacing 0.01em | L797–806 |
| `.card-sub-meta` | sans | 11px | 600 | — | L808–812 |
| `.time-row` | mono | 11px | 700 | tabular-nums | L843–851 |
| `.shortcut-cap` | mono | 9.5px | 700 | letter-spacing 0.03em | L902–913 |
| `.mute-key-tag` | mono | 8.5px | 700 | line-height 1 | L986–992 |
| `.vol-readout` | mono | 11.5px | 700 | tabular-nums | L1087–1100 |
| `.device-name` | sans | 12px | 700 | — | L1174–1181 |
| `.device-meta` | sans | 10px | 600 (700 when active L1190–1193) | — | L1183–1188 |
| `.devices-empty-state` | sans | 12px | — | — | L1195–1205 |
| `.sys-dock-left` | sans | 12.5px | 700 | — | L1250–1257 |
| `.dock-mode-pill` | sans | 10.5px | 700 | — | L1272–1283 |
| `.dock-status-pill` | mono | 10.5px | 600 | tabular-nums | L1290–1296 |
| `.mode-btn` | sans | 11px | 700 | — | L1373–1384 |
| `.sync-btn` | sans | 11px | 700 | — | L1396–1411 |
| `.api-status-banner` | sans | 11.5px | — | line-height 1.48 | L1423–1432 |
| `.json-inspector-header` | sans | 11px | 700 | — | L1444–1451 |
| `.json-route-tag` | mono | 10px | 700 | — | L1453–1458 |
| `.json-code-box` | mono | 10.5px | — | line-height 1.48 | L1460–1475 |
| `.hw-toast` | sans | 12px | 600 | — | L1483–1503 |
| Generated cover SVG `<text>` | `monospace` | 8.5 / 8 | bold | letter-spacing 1.8 / 1.4 | L1953–1954 |

### 1.4 Radii (all hard-coded; no radius tokens)

chassis 22px (24px ≥840px) L236/L248 · header 14px L288 · rack-bay 16px L453 · control-card 13px L792 · sys-dock-wrapper 15px L1213 · telem-pane 12px · transport-well 12px L859 · hw-key 11px L874 · device-card 11px L1122 · hw-toast 11px L1488 · progress-well 10px L818 · vol-mute-btn 10px L957 · fader-housing 10px L999 · album-sleeve 10px L650 · devices-empty-state 10px · mode-switch-group 9px · json-code-box 9px · api-status-banner 8px · sync-btn 8px · device-icon-box 8px · mode-btn 7px · brand-mark 6px L316 · fader-cap 6px L1069 · vol-readout 6px · keycap-hint/shortcut-cap 4px · fader-slot/active-bar 3px · viz-bar 2px · pills (mdns, theme, active-output, dock-mode, visualizer-strip, progress-rail/fill) 999px · led/screw/vinyl/spindle 50%.

### 1.5 Spacing / gaps / paddings (hard-coded)

- body padding `14px 12px 36px` L184; ≥840px `28px 24px 44px` L194. Body background dot grid size `18px 18px` L183.
- chassis padding 14px L239; ≥840px `20px 22px 18px` L247. Screws at 9px inset L272–275.
- header gap 10px, padding `10px 14px`, margin-bottom 14px L280–292.
- rack-main-grid gap 14px L438; ≥840px 18px L444. rack-bay padding 15px L453; ≥840px 20px L463.
- bay-header gap 8px, margin-bottom 14px. control-stack gap 12px L785. control-card padding `11px 13px` L793. card-label-row margin-bottom 8px.
- progress-well padding `10px 12px 8px`; progress-rail margin-bottom 7px.
- transport-well gap 9px, padding 8px L856–861; hw-key inner gap 5px.
- volume-deck gap 9px L950; fader-housing padding `0 15px` L1001; fader-hit-area padding `14px 0` L1011.
- devices-grid gap 8px L1105; device-card gap 9px, padding `8px 10px` L1117–1123.
- visualizer-strip gap 5px, margin `16px 0 10px`, padding `4px 12px` L706–718.
- sys-dock-wrapper margin-top 14px L1210; ≥840px 16px L1220. sys-dock-bar padding `10px 14px`, gap 10px.
- telemetry-split padding 14px gap 12px L1328–1333; ≥840px padding 16px gap 16px L1336–1340. telem-pane padding 12px gap 10px.
- toast padding `8px 15px`, gap 8px, bottom 18px.

### 1.6 Shadows

| Token | Macchiato | Latte |
|---|---|---|
| `--chassis-shadow` | `0 28px 72px rgba(10,11,20,0.78), 0 0 0 1px rgba(24,25,38,0.85), inset 0 1px 0 rgba(255,255,255,0.12)` L50–53 | `0 24px 60px rgba(76,79,105,0.16), 0 0 0 1px rgba(188,192,204,0.65), inset 0 1px 0 rgba(255,255,255,0.88)` L122–125 |
| `--specular-rim` | `inset 0 1px 0 rgba(255,255,255,0.12)` L62 | `inset 0 1px 0 rgba(255,255,255,0.88)` L134 |
| `--well-shadow` | `inset 0 2px 6px rgba(12,13,22,0.62)` L63 | `inset 0 2px 5px rgba(76,79,105,0.12)` L135 |
| `--control-shadow` | `0 4px 12px rgba(12,13,22,0.42), inset 0 1px 0 rgba(255,255,255,0.12)` L64 | `0 3px 8px rgba(76,79,105,0.10), inset 0 1px 0 rgba(255,255,255,0.88)` L136 |
| `--play-shadow` | `0 6px 22px rgba(198,160,246,0.38), inset 0 1px 0 rgba(255,255,255,0.45)` L71 | `0 6px 18px rgba(136,57,239,0.28), inset 0 1px 0 rgba(255,255,255,0.48)` L143 |
| `--device-active-shadow` | `0 4px 16px rgba(198,160,246,0.22), inset 0 1px 0 rgba(255,255,255,0.18)` L75 | `0 4px 14px rgba(136,57,239,0.15), inset 0 1px 0 rgba(255,255,255,0.88)` L147 |
| `--sleeve-shadow` | `12px 18px 34px rgba(10,11,20,0.82), 0 2px 6px rgba(10,11,20,0.62)` L78 | `10px 16px 28px rgba(76,79,105,0.24), 0 2px 6px rgba(76,79,105,0.12)` L150 |

Hard-coded shadows: LED glow `0 0 8px var(--color)` L348–367; vinyl `0 14px 30px rgba(10,11,20,0.68), inset 0 0 16px rgba(10,11,20,0.94)` L556–558; vinyl label ring `0 0 0 1.5px rgba(255,255,255,0.28)`; sleeve `::after` insets L677–683; progress-fill `0 0 10px rgba(var(--ambient-rgb),0.45)` L839; toast `0 12px 30px rgba(0,0,0,0.35)` L1495.

### 1.7 Blur / backdrop-filter

- Chassis: `backdrop-filter: blur(18px) saturate(145%)` (+ `-webkit-`) L233–234 — only backdrop-filter in file.
- Ambient backdrop: `filter: var(--ambient-filter)` L209 (blur 64px), `transform: scale(1.08)`, `inset: -54px`.
- Stage glow: `filter: blur(24px)` L514.

### 1.8 Z-index

ambient-backdrop 0 L204 · console-chassis 1 L240 · vinyl-carriage 1 L535 · vinyl-center-label 2 L606 · album-cover-media 2 L695 · album-sleeve 3 L652 · spindle-cap 4 L635 · sleeve ::before/::after 4 L674/L687 · hw-toast 50 L1499.

### 1.9 Transitions / durations / easings

- `--ease-tactile: cubic-bezier(0.22, 1, 0.36, 1)` L87 (only easing token).
- html/body bg+color 0.28s ease L178 · ambient-backdrop background-image 0.65s, filter/opacity 0.3s L212 · chassis max-width 0.3s tactile, bg/border 0.28s L241 · led bg/shadow 0.2s L345 · theme-pill transform 0.1s tactile, border 0.15s, bg 0.2s L394 · stage-glow bg 0.7s L516 · vinyl-carriage transform 0.65s tactile L537 · progress-fill width 0.35s linear L840 · hw-key transform 0.1s tactile, bg/border/color 0.15s L879 · vol-mute-btn transform 0.1s **ease** (not tactile), others 0.15s L969 · device-card transform 0.12s tactile, others 0.15s L1128 · sys-dock-bar bg 0.16s L1239 · dock-chevron transform 0.28s tactile L1304 · telemetry-drawer grid-template-rows 0.32s tactile L1317 · mode-btn `all 0.15s ease` L1383 · sync-btn `all 0.15s ease` L1410 · hw-toast transform 0.25s tactile, opacity 0.25s L1502.
- JS timings: toast visible 2100ms L2154; optimistic lock 1200ms L2039; volume debounce 120ms L2552; device switch confirm 260ms L2588; fetch timeout 1500ms L2241; live poll 2500ms L2711; progress tick 1000ms L2780.

### 1.10 Hard-coded colors (not variables)

- Vinyl disc grooves: `#181926`, `#24273a` repeating-radial-gradient; ring `rgba(198,160,246,0.20)`; border `rgba(183,189,248,0.32)` L549–556 — Macchiato values, not swapped for Latte.
- Vinyl sheen conic-gradient `rgba(183,189,248,0.24)`, `rgba(198,160,246,0.16)`, `rgba(198,160,246,0.20)`, `rgba(183,189,248,0.14)` L578–588.
- Vinyl center label: fallback to `#181926`, border `2px solid #181926` L601–603; dashed ring `rgba(255,255,255,0.35)`.
- Spindle cap: `radial-gradient(circle at 35% 35%, #5b6078, #181926)`, border `rgba(202,211,245,0.42)`, inner `#181926` L625–644.
- Sleeve spine gradient: `rgba(255,255,255,0.32)`, `rgba(24,25,38,0.44)`, `rgba(255,255,255,0.16)` L663–669.
- Play-actuator shortcut-cap: Macchiato `rgba(24,25,38,0.22)` bg / `rgba(24,25,38,0.28)` border L934–938; Latte `rgba(255,255,255,0.24)` / `rgba(255,255,255,0.34)` L940–945.
- Toast shadow `rgba(0,0,0,0.35)` L1495.
- Brand mark SVG uses `stroke="var(--mauve)"`, fill `var(--green)` L1553–1556.
- JS `THEME_PALETTES` (cover-art generator) L1857–1884 adds non-CSS colors: macchiato `sky #91d7e3`, `gold #eed49f`; latte `sky #04a5e5`, `gold #4c4f69`.

### 1.11 Light theme / prefers-color-scheme

- Light theme = `[data-theme="latte"]` L90–151, toggled manually (button / `T` key), persisted in `localStorage["picoloco_catppuccin_theme"]` L1846–1854, L2109.
- Latte-specific overrides: theme-pill svg color `var(--peach)` L413–415; play-actuator shortcut-cap L940–945.
- **No `prefers-color-scheme` media query** anywhere. Default is always Macchiato unless storage says `latte`.

### 1.12 Breakpoints / media queries

- `@media (min-width: 840px)` — L154 (sleeve size), L192 (body padding), L244 (chassis), L441 (grid), L461 (rack-bay), L764 (track-title), L1218 (dock margin), L1335 (telemetry split).
- `@media (max-width: 350px)` — L1108 (devices grid single column).
- `@media (prefers-reduced-motion: reduce)` — L1513–1531.
- `--sleeve-size`: `clamp(166px, 46vw, 196px)` L82; ≥840px `clamp(190px, 22vw, 250px)` L158.

---

## 2. LAYOUT

### 2.1 DOM order (body L1534)
1. `.ambient-backdrop#ambientBackdrop` (fixed, aria-hidden) L1537
2. `main.console-chassis` L1540 — 4 `.screw` corner decorations L1541–1544
   1. `header.hw-header` L1549: `.brand-cluster` (brand-title "PicoLoco" + `.mdns-badge` with LED + "picoloco.local") ; `#btnThemeToggle` L1569
   2. `.rack-main-grid` L1588
      - Left `section.rack-bay[aria-label="Now Playing Stage"]` L1591: bay-header (status label + active-output pill) → `.visual-stage` (stage-glow, record-assembly [vinyl carriage + album sleeve], visualizer strip) → `.track-meta` (h1 title, artist)
      - Right `section.rack-bay[aria-label="Playback Controls"]` L1640 → `.control-stack`: Progress card L1644 → Controls card L1660 → Volume card L1695 → Devices card L1738
   3. `section.sys-dock-wrapper[aria-label="Debug Diagnostics"]` L1753: `#sysDockToggleBtn` bar → `#telemetryDrawer` (left pane: mode switch + Sync + status banner; right pane: Last Payload JSON)
3. `.hw-toast#hwToast` (fixed, outside main) L1827

### 2.2 Grid / flex / widths
- body: flex column, centered both axes L186–190.
- chassis: width 100%, `max-width: 440px` L231; ≥840px `max-width: 1040px` L246.
- header: flex, wrap, space-between L281–284; theme button `margin-left: auto`.
- rack-main-grid: `grid-template-columns: minmax(0, 1fr)` L437; ≥840px `repeat(2, minmax(0, 1fr))`, `align-items: stretch` L443–445.
- rack-bay: flex column, space-between L456–458.
- record-assembly width `calc(var(--sleeve-size) * 1.48)`, max 100%, height = sleeve-size L519–527.
- transport-well: `grid-template-columns: 1fr 1.38fr 1fr` L856.
- volume-deck: flex (mute 46px fixed + fader flex:1).
- devices-grid: `repeat(2, minmax(0, 1fr))` L1104; ≤350px `minmax(0, 1fr)` L1110.
- telemetry-split: 1 col L1331; ≥840px `minmax(0, 0.95fr) minmax(0, 1.05fr)` L1337.

### 2.3 Per-breakpoint changes
- **<840px (default, mobile-first):** single 440px-max stacked card; Now Playing bay above Controls bay; sleeve 166–196px; title 20px; telemetry panes stacked.
- **≥840px:** 1040px-max two-column "studio console" (left stage | right control deck); larger paddings/radius; sleeve 190–250px; title 23px; telemetry two columns.
- **≤350px:** devices grid becomes single column.

---

## 3. COMPONENTS (14)

### C1. Header bar `.hw-header` L280 / L1549
- Visual: bay-bg, glass-border 1px, radius 14px, specular rim.
- Brand mark 22×22, radius 6px, well-bg, SVG 13×13 (mauve ring + green dot) L313–322 / L1552–1557; aria-hidden.
- Brand text "PicoLoco" 14.5/800.

### C2. mDNS status pill `.mdns-badge` L324 / L1561
- Pill radius 999px, padding `4px 11px`, mono 11px/600 `--subtext1`, well-bg + well-shadow. `title="Local Console Address"`.
- Contains `#headerStatusLed` (8×8 `.led`, L339–371). LED states: `led-green` (playing, pulses) L2367; `led-peach` (paused) L2379; `led-red` (404 L2256, network error/timeout L2303). No aria label/text for LED state.

### C3. Theme toggle `#btnThemeToggle.theme-pill-btn` L379 / L1569
- Pill 999px, padding `6px 12px`, min-height 36px, glass-control-bg, control-shadow. Icon 13×13 mauve (peach in Latte). Text "Macchiato"/"Latte" + keycap "T".
- Hover: bg glass-control-hover, border lavender L399. Active: `translateY(1px) scale(0.97)` L404.
- Behavior: click → `toggleTheme` L2627; key `T` (KeyT) L2700. Swaps moon/sun icon L2114–2123, persists localStorage, re-renders artwork with theme palette, toast "Catppuccin Latte"/"Catppuccin Macchiato" (mauve) L2128.
- aria-label "Toggle Catppuccin Macchiato and Latte Theme"; title "Switch Theme (T)". No aria-pressed.

### C4. Bay header / status label + active output pill L467–493 / L1592–1600
- `#playbackStatusLabel`: "Now Playing" (inline color `var(--green)`) or "Paused" (`var(--peach)`) L2368–2381.
- `.active-output-pill`: pill, teal 11px/600, max-width 210px, ellipsis; speaker SVG 11×11; `#activeDeviceHeaderLabel` = active device name or "No Active Device" L2364.

### C5. Now-playing artwork (record assembly) L498–704 / L1603–1628
- Stage glow: ellipse `sleeve*1.15 × sleeve*0.92`, radial ambient-rgb 0.34, blur 24px.
- Album sleeve: `--sleeve-size` square, radius 10px, mantle bg, sleeve-shadow, spine highlight 12px wide, z 3. `<img>` object-fit cover; `alt="${trackTitle} Album Cover"` L2335.
- Vinyl: `sleeve*0.92` disc, offset `translateX(sleeve*0.24)` paused → `sleeve*0.56` when `.is-playing` (slides out), 0.65s tactile L529–543. Spins 14s linear infinite; `.paused` pauses L565–571. Center label 38% with same image, `alt=""` L2347; spindle cap 15px.
- Artwork source: `state.coverUrl` (live `cover_url`) else generated SVG data URI (4 designs: heptagram/tuningfork/peaks/oscilloscope, 250×250 viewBox) L1886–1957. `onerror` falls back to generated SVG for sleeve, label and backdrop L2336–2340, L2346–2349.
- Ambient backdrop gets the same image as `background-image` L2329.

### C6. Visualizer strip `#visualizerStrip` L706–745 / L1622
- Pill 26px tall, 5 bars 4×14px radius 2px, gradient pink→mauve→teal; `eqBounce` per-bar durations. `.paused`: bars frozen at `scaleY(0.24)`, color `--surface2`. aria-hidden.

### C7. Track metadata L747–778 / L1631–1634
- `h1#trackTitle` 20px/800 (23px ≥840), ellipsis single line; `#trackArtist` 14px/600 subtext0, ellipsis. Centered.

### C8. Progress bar (read-only) L815–851 / L1644–1657
- Card label "Progress". Well radius 10px. Rail 6px tall, crust bg, radius 999px; fill gradient mauve→pink→lavender with ambient glow, `width` transition 0.35s linear.
- Time row mono 11px tabular: `#timeElapsed` / `#timeTotal` formatted `MM:SS` L2317–2322.
- Behavior: not interactive (no seek). Local 1s interpolation while playing L2780–2791. `.progress-well` has `aria-label="Track Progress"` but no role / aria-value*.

### C9. Transport buttons `.transport-well` L854–945 / L1660–1692
- Grid 1fr / 1.38fr / 1fr, gap 9px. `.hw-key`: min-height 56px, radius 11px, glass-control-bg, control-shadow; SVG 20×20 stroke 2.1; `.shortcut-cap` mono 9.5px.
- Hover: glass-control-hover + lavender border L883. Active: `translateY(2px) scale(0.97)` L888.
- Play/Pause `.play-actuator`: bg `--play-bg`, fg `--play-fg`, `--play-shadow`, hover `--play-hover`; icon 23×23 filled. Icon swaps pause (two rects) ↔ play (triangle) L2374–2389.
- Prev: aria-label "Previous Track", title "Previous (Left Arrow)", cap "←". Play: "Play or Pause" / "Play / Pause (Space)" / cap "Space". Next: "Next Track" / "Next (Right Arrow)" / cap "→".
- Behavior: click handlers L2628–2630; keys Space/ArrowLeft/ArrowRight L2691–2697. Play/pause is optimistic (toggle state then POST `/api/play` or `/api/pause`) L2505–2512. Prev in sim: restarts if progress >5000ms else previous track L2527. No aria-pressed on play; no disabled state.

### C10. Volume fader + mute L947–1100 / L1695–1735
- Readout `#volReadout` in card label row: mono 11.5px, mauve, min-width 48px; shows `NN%` or "Muted" (red) L2408–2409.
- Mute `#btnMute.vol-mute-btn`: 46×46, radius 10px; icon 16×16 + "M" tag 8.5px. Hover lavender border; active `translateY(1px) scale(0.96)`; `.muted` → red text + red border L981. aria-label "Toggle Mute", `aria-pressed` false/true L2411; title "Mute / Unmute (M)". Icon swaps speaker-waves ↔ speaker-X L2413–2425.
- Fader housing 46px tall, well-bg, radius 10px; hit area `role="slider"`, `tabindex="0"`, aria-label "Volume level", valuemin 0, max 100, valuenow 74 (updated L2407); min-height 36px; `touch-action: none`.
- Slot 5px tall crust; fill bar gradient lavender→mauve; cap 22×28px radius 6px base bg, 1.5px mauve border, two grip lines 1.5×11px. 21 tick marks (every 5th taller 6px) L1019–1040 / L1726–1732.
- Behavior: pointerdown (setPointerCapture) / pointermove / pointerup L2598–2615; position → percent; 120ms debounce, release sends immediately L2541–2553 → `POST /api/volume?percent=N`. Keyboard on slider: Arrow Left/Down −5, Right/Up +5, immediate, `stopPropagation` L2617–2624. No Home/End/PageUp/PageDown. Mute: stores preMute (or 50), POST percent=0, toast "Muted"; unmute restores immediate, toast "Volume N%" L2555–2568. Any drag above 0 clears mute.

### C11. Device list / cards `#device-grid` L1102–1205 / L1738–1744, render L2448–2483
- Card label "Devices" + `#deviceCountBadge` "`N` available".
- 2-col grid gap 8px (1 col ≤350px). `button.device-card`: min-height 50px, radius 11px, padding `8px 10px`, glass bg. Icon box 30×30 radius 8px with 15×15 type icon (Computer, Smartphone, TV, AVR, CastAudio, Speaker/default) L2429–2445. Name 12px/700 ellipsis; meta 10px. Trailing LED.
- States: hover (glass-hover, lavender border) L1132; active-press `scale(0.98)` L1137; `.active` (device-active-bg, mauve border, active shadow, mauve icon, meta "Active" green 700, LED green pulsing) L1142, L1164, L1190; `.transferring` (peach border, meta "Connecting...", LED peach) L1148; idle (meta = type, LED off/surface2).
- `aria-pressed` = active L2465. No aria-label (content-labelled). Device name injected via `innerHTML` template L2466–2478.
- Behavior: click → `selectDevice` L2570–2589: ignore if already active; render transferring; toast "Switching to X..." (peach); POST `/api/device?id=…`; after 260ms mark active, set playing, toast "Playing on X" (green). Same flow in live mode (no rollback on failure).
- Empty state `.devices-empty-state` (dashed border, spans all columns): "No devices found — open Spotify on your phone, computer, or speaker." L2452–2457.

### C12. Debug dock bar `#sysDockToggleBtn.sys-dock-bar` L1209–1312 / L1753–1785
- Wrapper well-bg radius 15px. Bar: full-width button, min-height 44px, glass bg, hover glass-hover. Left: bug SVG (mauve) + "Debug" 12.5/700. Right: `#dockModePill` (pill 10.5px; green "Simulator" / mauve+mauve border `.live` "Live Pico API"), `#dockStatusPill` mono 10.5px (red when `.err`), chevron 14px rotates 180° + mauve when expanded.
- aria-expanded false/true, aria-controls "telemetryDrawer" L1758–1759, toggled L2634–2637. Expanded adds bottom border.

### C13. Diagnostics drawer `#telemetryDrawer` L1314–1480 / L1788–1822
- Collapse via `grid-template-rows: 0fr → 1fr` 0.32s. (Collapsed contents stay in DOM/tab order — no `hidden`/`inert`.)
- Left pane: **Live/Simulator toggle** `.mode-switch-group[role="group"][aria-label="Connection Mode"]` (well, radius 9px, padding 3px) with `.mode-btn` (min-height 30px, radius 7px, subtext0; `.active` glass bg + green; `.active.live-mode` mauve) "Simulator" / "Live Pico API" — no aria-pressed. `#btnSyncState.sync-btn` "↻ Sync" (min-height 32px, title "Refresh State"; hover lavender; active scale 0.97).
- Status banner `#apiStatusBanner[role="status"]`: well-bg, 3px left border green (ok) / peach `.warn` / red `.err` (text also red) L1423–1442.
- Right pane: header "Last Payload" + `#lastRouteTag` (mono 10px pink, e.g. "GET /api/state"); `pre#jsonPayloadInspector` crust bg, max-height 168px, scroll, syntax colors key lavender / string green / number peach / bool mauve L1477–1480.
- Behavior: Simulator click L2639–2660 (stop poll, reset 6 sim devices, banner, toast "Simulator mode active"); Live click L2662–2671 (toast "Connected to Live Pico API" shown before any request, start chained poll); Sync L2673–2682.

### C14. Toast `#hwToast.hw-toast` L1483–1508 / L1827–1830
- Fixed bottom 18px centered; mantle bg, 1px mauve border (always mauve), radius 11px, 12px/600; LED 8px tone (green/peach/red/mauve). Hidden: `translate(-50%, 80px)`, opacity 0; `.visible` slides up. z-index 50. `role="status"` + `aria-live="polite"`. Auto-hide 2100ms; single instance (new toast replaces text, resets timer) L2143–2155. Initial text "Ready".

Banners: no separate offline/error banner component on the main surface; all API status is shown in dock status pill + drawer banner (C12/C13) + header LED + occasional toast.

---

## 4. STATES

| State | Trigger | What the user sees |
|---|---|---|
| Boot / default (simulator) | page load L2795–2798 | Macchiato (or stored theme); Pneuma – Tool, 02:48/11:53, playing, vol 74%, 6 devices with MacBook Pro M4 active; dock "Simulator" / "Connected (3ms)"; banner "200 OK: Simulator mode active…". No loading/skeleton state exists. |
| Playing | `state.isPlaying` true L2366 | "Now Playing" green; header LED green pulsing; vinyl slid out + spinning; visualizer bouncing; pause icon; progress ticks 1s. |
| Paused | toggle / poll `playing:false` L2378 | "Paused" peach; LED peach (static); vinyl tucked in & stopped; visualizer flat grey; play icon; progress frozen. |
| Muted | mute click / `M` / live `vol===0` L2748 | Readout "Muted" red; mute button red; X icon; fader at 0. |
| Device switching | device card click L2575 | Target card peach border, "Connecting...", peach LED; toast "Switching to X..."; after 260ms → active + playing, toast "Playing on X". |
| No devices | `devices.length === 0` L2451 | Dashed empty box "No devices found — open Spotify on your phone, computer, or speaker."; badge "0 available". Header pill "No Active Device" if none active. |
| Live: nothing playing / idle (204) | GET returns 204 L2244–2253, L2721–2728 | Dock pill "Idle (Nms)"; banner warn (peach) "204 No Content… Spotify session is idle — select a speaker in Devices to start playback."; title "Spotify Idle", artist "Select a device to start playback"; paused visuals. |
| Live: no active device (404) | HTTP 404 L2255–2267 | Header LED red; dock pill "No Active Device (Nms)" red; banner err "404 NO_ACTIVE_DEVICE…"; toast red "No active speaker — tap a device". |
| Live: API error | non-OK other status L2269–2277 | Dock "HTTP <status> (Nms)" red; banner err "HTTP <status> (Nms): Proxy returned <statusText or Error>." No toast. |
| Live: offline / Pico unreachable | fetch throws L2299–2311 | Header LED red; dock "Unreachable (Nms)" red; banner "…Could not reach picoloco.local. Check Wi-Fi or switch back to Simulator."; inspector `{ error: "UNREACHABLE" }`. |
| Live: timeout | AbortSignal 1500ms L2301 | Same as unreachable with label "Timeout >1.5s"; inspector `"TIMEOUT_1500MS"`. |
| Live: OK | 200 / 202 L2279–2283 | Dock "200 OK (Nms)" / "202 Accepted (Nms)"; banner "Synchronized with picoloco.local." / "Command queued on picoloco.local." |
| Live: missing fields | data without track/artist L2731–2733 | Title "Idle", artist "Spotify Connect"; duration fallback 1ms. |
| Cover image fails | `<img>` onerror L2336 | Generated themed SVG art replaces image (sleeve, label, backdrop). |
| Simulator mode | default / Simulator button | Dock pill green "Simulator"; fake 1–4ms latencies; next/prev cycle 4 demo tracks; auto-advance at track end L2783. |
| Optimistic lock | any command L2039–2045 | Poll results ignored for 1200ms or while dragging volume (prevents snap-back). |
| Diagnostics open/closed | dock bar click | Chevron rotates; drawer expands. |
| Theme Latte/Macchiato | button / `T` | Full palette swap, artwork regenerated in theme palette. |
| **Not present** | — | No restricted-device state (`is_restricted` not read), no volume-unsupported state (`supports_volume` not read), no disabled controls, no loading spinner/skeleton, no auth/login state, no rate-limit (429) handling distinct from generic HTTP error. |

---

## 5. MICROCOPY (verbatim)

- `<title>`: "PicoLoco — Spotify Connect Console" L6
- main aria-label: "PicoLoco Spotify Connect Console" L1540
- Brand: "PicoLoco" L1558 · "picoloco.local" L1563 · title "Local Console Address" L1561
- Theme: "Macchiato" / "Latte" L1578, L2115, L2118 · keycap "T" · aria-label "Toggle Catppuccin Macchiato and Latte Theme" L1572 · title "Switch Theme (T)" L1573 · toasts "Catppuccin Latte" / "Catppuccin Macchiato" L2129
- Section aria-labels: "Now Playing Stage" L1591 · "Playback Controls" L1640 · "Debug Diagnostics" L1753 · "Track Progress" L1648 · "Connection Mode" L1795
- Status label: "Now Playing" L1593/L2368 · "Paused" L2380
- Active output: "MacBook Pro M4" (initial) L1599 · "No Active Device" L2364
- Initial track: "Pneuma" / "Tool" L1632–1633 · "02:48" / "11:53" L1653–1654
- Card labels: "Progress" L1646 · "Controls" L1662 · "Volume" L1697 · "Devices" L1740
- Transport: aria "Previous Track" / title "Previous (Left Arrow)" / "←" L1666; aria "Play or Pause" / title "Play / Pause (Space)" / "Space" L1675; aria "Next Track" / title "Next (Right Arrow)" / "→" L1684
- Volume: "74%" L1698 · "Muted" L2408 · aria "Toggle Mute" / title "Mute / Unmute (M)" / "M" L1701 · slider aria "Volume level" L1716
- Devices: "6 available" L1741 / "`${n} available`" L2450 · "Active" L2474 · "Connecting..." L2472 · type strings as meta ("Computer", "Speaker", "Smartphone", "TV", "CastAudio") · empty "No devices found — open Spotify on your phone, computer, or speaker." L2455
- Sim device names: "MacBook Pro M4", "Living Room Sonos", "iPhone 15", "Desk Audio", "Lounge TV", "Kitchen Speaker" L2007–2012
- Sim tracks: "Pneuma"/"Tool", "No One Knows"/"Queens of the Stone Age", "Everything In Its Right Place"/"Radiohead", "Hysteria"/"Muse" L1966–1997
- Cover-art tags: "FI // 02", "7/8 POLY", "KLON 107.7", "DESERT", "KID A // 01", "124 BPM", "CH-A // 110HZ", "ABSOLUTION" L1892–1932
- Album img alt: "`${title} Album Cover`" L2335
- Dock: "Debug" L1775 · "Simulator" L1779/L2645 · "Live Pico API" L1797/L2667 · "Connected (3ms)" L1780/L2654
- Drawer: "Simulator" / "Live Pico API" L1796–1797 · "↻ Sync" L1801 · title "Refresh State" L1800 · "Last Payload" L1814 · "200 OK" L1815
- Banners:
  - "**200 OK:** Simulator mode active. Switch to *Live Pico API* to connect to `picoloco.local`." L1807
  - "**200 OK:** Simulator mode active with 6 preloaded devices." L2655
  - "**200 OK (Nms):** Simulator state refreshed." L2226
  - "**202 Accepted (Nms):** Command `<path>` queued." L2227
  - "**204 No Content (Nms):** Spotify session is idle — select a speaker in *Devices* to start playback." L2248
  - "**404 NO_ACTIVE_DEVICE (Nms):** No active speaker found. Select a speaker in *Devices* to wake it." L2259
  - "**HTTP <status> (Nms):** Proxy returned <statusText | Error>." L2272
  - "**202 Accepted (Nms):** Command queued on `picoloco.local`." L2281
  - "**200 OK (Nms):** Synchronized with `picoloco.local`." L2282
  - "**<label>:** Could not reach `picoloco.local`. Check Wi-Fi or switch back to *Simulator*." L2306
- Dock status pill labels: "Connected (Nms)", "202 Accepted (Nms)" L2224; "Idle (Nms)" L2247; "No Active Device (Nms)" L2258; "HTTP <status> (Nms)" L2271; "200 OK (Nms)" L2279; "Timeout >1.5s" / "Unreachable (Nms)" L2302
- Toasts: "Ready" (initial) L1829 · "Playing" / "Paused" L2511 · "Next: <title>" L2519 · "Previous: <title>" L2534 · "Restarted track" L2531 · "Muted" L2562 · "Volume N%" L2566 · "Switching to <name>..." L2576 · "Playing on <name>" L2587 · "No active speaker — tap a device" L2265 · "Simulator mode active" L2659 · "Connected to Live Pico API" L2669 · "Synced with picoloco.local" L2677 · "State refreshed" L2680 · "Catppuccin Latte"/"Catppuccin Macchiato" L2129
- Idle copy: "Spotify Idle" / "Select a device to start playback" L2723–2724 · fallbacks "Idle" / "Spotify Connect" L2731–2732
- Inspector payloads: `{ status: 204, message: "No Content (Idle)" }` L2250; `{ error: { status: 404, reason: "NO_ACTIVE_DEVICE" } }`; `"TIMEOUT_1500MS"` / `"UNREACHABLE"` L2309; sim POST `{ status: "accepted", endpoint, queued: true }` L2232.

---

## 6. ACCESSIBILITY

- **Focus styles:** none. No `:focus`, `:focus-visible` or `outline` rule anywhere in CSS; relies on UA default.
- **Live regions:** `#hwToast` `role="status" aria-live="polite"` L1827; `#apiStatusBanner` `role="status"` L1806 (implicitly polite; updated on every request incl. 2.5s live polls).
- **ARIA:** decorative `aria-hidden` on backdrop, screws, brand mark, stage glow, spindle, visualizer, ticks; `role="slider"` + valuemin/max/now on fader (no `aria-valuetext`); `aria-pressed` on mute and device cards; `aria-expanded`/`aria-controls` on dock bar; `role="group"` on mode switch; landmarks `main`, `header`, three labelled `section`s; `h1` = track title (only heading). Header LED and mode buttons expose no state text/aria-pressed. Vinyl label img `alt=""`.
- **Keyboard shortcuts (global, L2685–2703):** `Space` play/pause (preventDefault), `ArrowRight` next, `ArrowLeft` previous, `M` mute, `T` theme. Ignored with Meta/Ctrl/Alt or when focus is INPUT/TEXTAREA/SELECT. Not ignored when focus is a button → Space on a focused button triggers play/pause instead of that button. No `e.repeat` guard. Slider arrows ±5 with stopPropagation L2617. Shortcuts shown via keycaps (T, ←, Space, →, M) and `title` tooltips.
- **Reduced motion (L1513–1531):** removes animations on `.vinyl-disc`, `.viz-bar`, `.led-green`; removes transitions on vinyl-carriage, ambient-backdrop, console-chassis, telemetry-drawer, dock-chevron, progress-fill, hw-toast, hw-key, device-card. Not covered: theme-pill, vol-mute-btn, mode-btn, sync-btn, sys-dock-bar, stage-glow (0.7s), led, html/body color transitions.
- **Contrast (computed vs solid `--base`; actual surfaces are alpha composites):** Macchiato — text 9.92, subtext0 6.62, subtext1 8.17, green 9.17, peach 7.62, red 5.96, mauve 6.84, teal 8.74; play-fg on play-bg 8.09. Latte — text 7.06, subtext0 4.37, subtext1 5.53, green **2.96**, peach **2.64**, red 4.80, mauve 4.79, teal **3.31**; play-fg on play-bg 4.79. (Latte green/peach/teal used for small text: status label, active device meta, active-output pill, mode pills, JSON.)
- **Touch target sizes:** hw-key min-height 56px; device-card min-height 50px; mute 46×46; fader housing 46px tall / hit area min 36px; sys-dock-bar min 44px; theme pill min 36px; sync-btn min 32px; mode-btn min 30px.
- `-webkit-tap-highlight-color: transparent` globally L166.

---

## 7. MOTION

Keyframes:
- `pulseLed` L373–376: 0/100% opacity 1 scale 1 → 50% opacity 0.55 scale 0.92; `2.6s infinite ease-in-out` on `.led-green` L351.
- `spinPlatter` L592–595: rotate 0→360deg; `14s linear infinite` on `.vinyl-disc` L565; paused via `animation-play-state`.
- `eqBounce` L736–739: scaleY 0.28→1; base `0.72s ease-in-out infinite alternate` L726; per-bar 0.64s/−0.10s, 0.52s/−0.32s, 0.76s/−0.18s, 0.58s/−0.44s, 0.68s/−0.24s L730–734.

Transitions of note: vinyl slide 0.65s tactile; drawer 0.32s; chevron 0.28s; toast 0.25s slide 80px; progress width 0.35s linear; ambient image 0.65s; stage glow 0.7s; press feedback 0.1–0.12s (translateY 1–2px + scale 0.96–0.98). Full list §1.9.

---

## 8. EXTERNAL ASSETS

- None. No `<link>`, `@import`, `@font-face`, web fonts, or network images. Fonts are system stacks (L85–86). Icons are inline SVG. Cover art is generated `data:image/svg+xml` (L1957); only `http://www.w3.org/2000/svg` xmlns string appears (L1943). Runtime: live `cover_url` from `/api/state` may load a remote image (L2735–2738).
- Network calls (live mode only, same-origin relative paths): `GET /api/state`, `POST /api/play`, `/api/pause`, `/api/next`, `/api/prev`, `/api/volume?percent=N`, `/api/device?id=…`. Storage: `localStorage["picoloco_catppuccin_theme"]`.

---

## Notable inconsistencies (factual)

1. Vinyl disc, label, spindle colors hard-coded to Macchiato hex (L549–644) — unchanged in Latte.
2. Header comment says "Single GPU Blur Pass" (L225) but ambient backdrop (64px) and stage glow (24px) also apply `filter: blur`.
3. Comments say "36px-Tall Volume Slider" (L947) — housing is 46px; only hit area min-height is 36px.
4. Comments say "3x2 Speaker Grid"; CSS is 2 columns (6 devices → 3 rows × 2 cols), 1 col ≤350px.
5. Unused tokens: `--surface0`, `--overlay2`, `--blue` (0 uses). JS palette adds `sky`/`gold`; Latte "gold" = `#4c4f69` (text color).
6. `--ambient-rgb` defined only in Macchiato block; Latte relies on runtime JS value.
7. Header LED set red on 404/error, but next `renderPlaybackState` resets it to green/peach.
8. Theme toggle in reduced-motion list missing; vol-mute-btn uses `ease` not `--ease-tactile`.
9. Mute sends `percent=0` immediately (no debounce) and unmute bypasses 120ms debounce.
10. Live mode: Next/Prev show no toast; Live button toasts "Connected to Live Pico API" before any request succeeds.
11. Device selection marks device active after 260ms regardless of API outcome.
12. Toast border is always mauve regardless of tone; LED carries tone.
13. Initial static HTML ("6 available", "MacBook Pro M4", "Connected (3ms)") duplicated in JS.
14. Telemetry drawer collapsed contents remain focusable (no `hidden`/`inert`).
15. Global Space handler hijacks Space on focused buttons (including device cards, mode buttons).
16. Progress element has `aria-label` without a role; slider lacks `aria-valuetext` for "Muted".
