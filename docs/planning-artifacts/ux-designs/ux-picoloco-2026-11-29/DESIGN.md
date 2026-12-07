---
name: picoloco
description: Spotify Connect console served by a Raspberry Pi Pico 2 W. A small frosted-glass hi-fi chassis with a vinyl stage, in Catppuccin Macchiato (default) and Latte.
status: final
created: 2026-11-29
updated: 2026-11-29
sources:
  - ../../prds/prd-picoloco-2026-11-29/prd.md
  - ../../../../mockups/picoloco_rp2350_spotify_connect_console.html
colors:
  # Catppuccin Macchiato — default (dark)
  crust: '#181926'
  mantle: '#1e2030'
  base: '#24273a'
  surface1: '#494d64'
  surface2: '#5b6078'
  overlay0: '#6e738d'
  subtext0: '#a5adcb'
  subtext1: '#b8c0e0'
  text: '#cad3f5'
  lavender: '#b7bdf8'
  teal: '#8bd5ca'
  green: '#a6da95'
  peach: '#f5a97f'
  red: '#ed8796'
  mauve: '#c6a0f6'
  pink: '#f5bde6'
  play-hover: '#d1b2f8'
  # Catppuccin Latte — light
  crust-latte: '#dce0e8'
  mantle-latte: '#e6e9ef'
  base-latte: '#eff1f5'
  surface1-latte: '#bcc0cc'
  surface2-latte: '#acb0be'
  overlay0-latte: '#9ca0b0'
  subtext0-latte: '#6c6f85'
  subtext1-latte: '#5c5f77'
  text-latte: '#4c4f69'
  lavender-latte: '#7287fd'
  teal-latte: '#179299'
  green-latte: '#40a02b'
  peach-latte: '#fe640b'
  red-latte: '#d20f39'
  mauve-latte: '#8839ef'
  pink-latte: '#ea76cb'
  play-hover-latte: '#782be0'
  play-fg-latte: '#eff1f5'
  focus-ring-latte: '#6476de'
  # Latte text-safe variants (>= 4.5:1 on crust/mantle/base).
  green-text-latte: '#2d711e'
  peach-text-latte: '#aa4207'
  teal-text-latte: '#116e74'
  mauve-text-latte: '#7f35e0'
  red-text-latte: '#c50e35'
typography:
  # System font stacks only; nothing loads from the network (NFR-5).
  base:
    fontFamily: '-apple-system, BlinkMacSystemFont, "Segoe UI", Roboto, Inter, Helvetica, Arial, sans-serif'
    fontSize: 15px
    lineHeight: '1.45'
  track-title:
    fontFamily: '-apple-system, BlinkMacSystemFont, "Segoe UI", Roboto, Inter, Helvetica, Arial, sans-serif'
    fontSize: 20px
    fontWeight: '800'
    letterSpacing: -0.02em
  track-title-wide:
    fontFamily: '-apple-system, BlinkMacSystemFont, "Segoe UI", Roboto, Inter, Helvetica, Arial, sans-serif'
    fontSize: 23px
    fontWeight: '800'
    letterSpacing: -0.02em
  track-artist:
    fontFamily: '-apple-system, BlinkMacSystemFont, "Segoe UI", Roboto, Inter, Helvetica, Arial, sans-serif'
    fontSize: 14px
    fontWeight: '600'
  brand:
    fontFamily: '-apple-system, BlinkMacSystemFont, "Segoe UI", Roboto, Inter, Helvetica, Arial, sans-serif'
    fontSize: 14.5px
    fontWeight: '800'
    letterSpacing: 0.04em
  label:
    fontFamily: '-apple-system, BlinkMacSystemFont, "Segoe UI", Roboto, Inter, Helvetica, Arial, sans-serif'
    fontSize: 12px
    fontWeight: '700'
    letterSpacing: 0.01em
  meta:
    fontFamily: '-apple-system, BlinkMacSystemFont, "Segoe UI", Roboto, Inter, Helvetica, Arial, sans-serif'
    fontSize: 11px
    fontWeight: '600'
  device-meta:
    fontFamily: '-apple-system, BlinkMacSystemFont, "Segoe UI", Roboto, Inter, Helvetica, Arial, sans-serif'
    fontSize: 10px
    fontWeight: '600'
  readout:
    fontFamily: 'ui-monospace, SFMono-Regular, "SF Mono", Menlo, Consolas, "Liberation Mono", monospace'
    fontSize: 11.5px
    fontWeight: '700'
    note: tabular-nums
  time:
    fontFamily: 'ui-monospace, SFMono-Regular, "SF Mono", Menlo, Consolas, "Liberation Mono", monospace'
    fontSize: 11px
    fontWeight: '700'
    note: tabular-nums
  keycap:
    fontFamily: 'ui-monospace, SFMono-Regular, "SF Mono", Menlo, Consolas, "Liberation Mono", monospace'
    fontSize: 9.5px
    fontWeight: '700'
    letterSpacing: 0.03em
  code:
    fontFamily: 'ui-monospace, SFMono-Regular, "SF Mono", Menlo, Consolas, "Liberation Mono", monospace'
    fontSize: 10.5px
    lineHeight: '1.48'
rounded:
  xs: 4px
  sm: 6px
  md: 10px
  key: 11px
  card: 13px
  header: 14px
  dock: 15px
  bay: 16px
  chassis: 22px
  chassis-wide: 24px
  full: 9999px
spacing:
  '1': 4px
  '2': 8px
  '3': 10px
  '4': 12px
  '5': 14px
  '6': 18px
  '7': 22px
  chassis-max: 440px
  chassis-max-wide: 1040px
  breakpoint-wide: 840px
  breakpoint-narrow: 350px
components:
  # Every Macchiato value has a '-latte' sibling; the Latte theme swaps each token for its sibling.
  glass:
    bay: 'rgba(30, 32, 48, 0.48)'
    bay-latte: 'rgba(230, 233, 239, 0.56)'
    card: 'rgba(36, 39, 58, 0.46)'
    card-latte: 'rgba(239, 241, 245, 0.64)'
    well: 'rgba(24, 25, 38, 0.56)'
    well-latte: 'rgba(220, 224, 232, 0.68)'
    control: 'rgba(54, 58, 79, 0.56)'
    control-latte: 'rgba(255, 255, 255, 0.62)'
    control-hover: 'rgba(73, 77, 100, 0.68)'
    control-hover-latte: 'rgba(255, 255, 255, 0.86)'
    border: 'rgba(202, 211, 245, 0.13)'
    border-latte: '#bcc0cc'
    specular-rim: 'inset 0 1px 0 rgba(255,255,255,0.12)'
    specular-rim-latte: 'inset 0 1px 0 rgba(255,255,255,0.88)'
    well-shadow: 'inset 0 2px 6px rgba(12,13,22,0.62)'
    well-shadow-latte: 'inset 0 2px 5px rgba(76,79,105,0.12)'
    control-shadow: '0 4px 12px rgba(12,13,22,0.42)'
    control-shadow-latte: '0 3px 8px rgba(76,79,105,0.10)'
    chassis-shadow: '0 28px 72px rgba(10,11,20,0.78)'
    chassis-shadow-latte: '0 24px 60px rgba(76,79,105,0.16)'
    sleeve-shadow: '12px 18px 34px rgba(10,11,20,0.82)'
    sleeve-shadow-latte: '10px 16px 28px rgba(76,79,105,0.24)'
    play-shadow: '0 6px 22px rgba(198,160,246,0.38)'
    play-shadow-latte: '0 6px 18px rgba(136,57,239,0.28)'
    device-active-shadow: '0 4px 16px rgba(198,160,246,0.22)'
    device-active-shadow-latte: '0 4px 14px rgba(136,57,239,0.15)'
  ambient:
    filter: 'blur(64px) saturate(165%) brightness(0.75)'
    filter-latte: 'blur(64px) saturate(145%) brightness(1.04)'
    opacity: '0.42'
    opacity-latte: '0.16'
    default-rgb: '198, 160, 246'
    default-rgb-latte: '136, 57, 239'
  dot-grid:
    color: 'rgba(183, 189, 248, 0.055)'
    color-latte: 'rgba(76, 79, 105, 0.08)'
    size: 18px
  motion:
    ease-tactile: 'cubic-bezier(0.22, 1, 0.36, 1)'
    press: '0.1s tactile'
    hover: '0.15s'
    theme-fade: '0.28s ease'
    led-pulse: '2.6s ease-in-out infinite'
    vinyl-spin: '14s linear infinite'
    vinyl-slide: '0.65s tactile; offset 0.24 × sleeve paused, 0.56 × sleeve playing'
    visualizer: '0.52–0.76s ease-in-out alternate, per-bar delays'
    drawer: '0.32s tactile'
    toast: '0.25s tactile, 80px slide'
    progress: '0.35s linear'
    ambient-swap: '0.65s'
  chassis:
    background: 'rgba(36, 39, 58, 0.74)'
    background-latte: 'rgba(239, 241, 245, 0.88)'
    backdrop: 'blur(18px) saturate(145%)'
    radius: '{rounded.chassis}'
  transport-key:
    background: 'rgba(54, 58, 79, 0.56)'
    radius: '{rounded.key}'
    min-height: 56px
  play-key:
    background: '{colors.mauve}'
    background-latte: '{colors.mauve-latte}'
    foreground: '{colors.crust}'
    foreground-latte: '{colors.play-fg-latte}'
    hover: '{colors.play-hover}'
    hover-latte: '{colors.play-hover-latte}'
    radius: '{rounded.key}'
  device-card-active:
    background: 'rgba(198, 160, 246, 0.16)'
    background-latte: 'rgba(136, 57, 239, 0.12)'
    border: '{colors.mauve}'
    border-latte: '{colors.mauve-latte}'
    meta: '{colors.green}'
    meta-latte: '{colors.green-text-latte}'
    radius: '{rounded.key}'
  fader-cap:
    background: '{colors.base}'
    background-latte: '{colors.base-latte}'
    border: '{colors.mauve}'
    border-latte: '{colors.mauve-latte}'
    radius: '{rounded.sm}'
  toast:
    background: '{colors.mantle}'
    background-latte: '{colors.mantle-latte}'
    border: '{colors.mauve}'
    border-latte: '{colors.mauve-latte}'
    radius: '{rounded.key}'
  focus-ring:
    outline: '2px solid {colors.lavender}'
    outline-latte: '2px solid {colors.focus-ring-latte}'
    offset: 2px
---

## Brand & Style

picoloco looks like a small piece of hi-fi gear: a frosted-glass chassis with corner screws, a header strip, and two "rack bays", with an LED beside the stage's status label. A record sleeve and a half-drawn vinyl disc sit on the stage. The artwork bleeds into a blurred ambient backdrop, so each track tints the room. Controls feel physical: keycaps show shortcuts, keys press down 1–2px, and the fader has a gripped cap and tick marks.

It is a hobby console in a polished shell. The joke is the contrast: a hardware-store microcontroller wearing a boutique audio front panel. Everything visible is served from the Pico itself — system fonts, inline SVG icons, a generated fallback cover — so the look needs no internet access beyond Spotify.

The visual source is [the mockup](../../../../mockups/picoloco_rp2350_spotify_connect_console.html). This document records its tokens and the additions the PRD requires (focus, disabled, pending and error appearance). Where the two conflict, this document wins over the mockup.

## Colors

The palette is Catppuccin: **Macchiato** is the default dark theme; **Latte** is the light theme, toggled manually and remembered. There is no `prefers-color-scheme` switch. Theme rule: every color and component token has a `-latte` sibling, and the Latte theme swaps each token for it; a token without a sibling is the same in both themes.

- **Crust / Mantle / Base** — the three depths of the chassis: wells and rails sit on crust, toasts on mantle, the chassis on base (all translucent over the ambient backdrop).
- **Text / Subtext1 / Subtext0** — primary, secondary and tertiary text.
- **Mauve** — the brand and primary action: the play key, the fader cap and fill, the active device, the open drawer chevron, toast borders.
- **Lavender** — hover borders and the focus ring.
- **Green** — "it's working": playing, the active device's LED and `Active` label, connected LED. (The active device *card* itself is mauve.)
- **Peach** — "in between": paused, connecting, pending.
- **Red** — "something's wrong": unreachable, error, muted, authorization expired.
- **Teal** — the active-output pill (where sound is going).
- **Pink** — accent in gradients and the route tag in diagnostics.

Status colors never carry meaning alone; every colored state also has a text label (`Now Playing`, `Paused`, `Connecting…`, `Muted`).

**Latte contrast substitutions.** Macchiato needs none: its palette passes on its own surfaces. Latte needs three:

- **Status text** — green, peach and teal measure only 2.3–3.3:1 against the chassis surfaces, too light for small text. Status *text* uses the `*-text-latte` variants (≥ 4.5:1); LEDs, borders, glows and gradients keep the palette hues.
- **Secondary text** — `subtext0` (3.7–4.4:1) is not used for small text; secondary text uses `subtext1-latte` (≥ 4.7:1).
- **Focus ring** — lavender is too faint, so Latte uses `focus-ring-latte` (≥ 3:1).

**Ambient color** (`--ambient-rgb`) tints the stage glow, progress glow and backdrop vignette. The browser samples it from the current artwork when the image allows pixel reads; otherwise it uses the fallback cover's main color; if neither is available, it uses `{components.ambient.default-rgb}` (mauve).

Dropped because the mockup never uses them: `surface0`, `overlay2`, `blue`.

## Typography

System stacks only: a sans stack for everything and a mono stack for numbers, keycaps and diagnostics. Mono numbers use tabular figures so time and volume don't jitter.

The track title is the only heading (`h1`): `track-title`, 20px (23px at ≥840px), weight 800, slightly tight tracking, single line with ellipsis. The artist sits below in `track-artist`. Labels are short, bold and small (`label`, 12px). Nothing is all-caps except keycap glyphs.

## Layout & Spacing

Mobile-first. "Wide" below means 840px and up.

- **Below 840px:** one stacked column, 440px max — header, then the Now Playing bay, then the Controls bay (Progress → Controls → Volume → Devices), then the Debug dock.
- **At 840px and wider:** a 1040px "studio console" with two equal bays side by side — stage on the left, control deck on the right — with larger padding and corners, a bigger sleeve, and a two-column diagnostics drawer.
- **At 350px and narrower:** the devices grid drops from two columns to one.

Spacing is tight and hardware-like (4–22px). Gaps grow from card internals (8px) to between cards (12px) to between bays (14px; 18px wide). Body padding is 14/12px, or 28/24px wide. No horizontal overflow at any width (NFR-4).

The sleeve size is fluid: `clamp(166px, 46vw, 196px)`, or `clamp(190px, 22vw, 250px)` wide.

The page background is crust with a faint dot grid (`{components.dot-grid}`, 18px pitch) behind the ambient backdrop — the "workbench" under the device.

## Elevation & Depth

Depth comes from glass and light, not stacked cards:

- the **ambient backdrop** (current artwork, blurred 64px and saturated, with a vignette) sits behind everything;
- the **chassis** floats over it with an 18px backdrop blur and a large soft shadow;
- **wells** (progress rail, transport well, fader housing, drawer) are recessed with an inset shadow;
- **controls** sit proud with a small drop shadow and a 1px top specular rim;
- the **play key** and the **active device** glow faintly in mauve;
- the **sleeve** casts the strongest shadow; the stage glow under it takes the track's ambient color.

Latte uses the same structure with lighter, cooler shadows and a weaker backdrop (opacity 0.16 instead of 0.42).

## Shapes

Rounded, never sharp, tightening as elements get smaller: chassis 22–24px → bays 16px → header 14px → cards 13px → keys and device cards 11px → wells and sleeve 10px → icon boxes 8px → fader cap 6px → keycaps 4px. Pills (`full`) are reserved for status: the theme button, active-output pill, dock pills and progress rail. LEDs, the vinyl and screws are circles.

## Components

- **Header** — brand mark (mauve ring, green dot), `PicoLoco` wordmark, theme pill (moon/sun icon, `T` keycap). The pill shows no theme name: the icon says which theme is on, and the toast names it on a switch. No address badge: the browser already shows the address, and the Diagnostics drawer names it.
- **Status LED** — 8px dot before the Now Playing stage's status label. Green pulsing = playing/connected; peach steady = paused/pending; red steady = error, unreachable or authorization expired (persists while the condition lasts); off (`surface2`) = idle device.
- **Now Playing stage** — status LED and status label (`Now Playing` green / `Paused` peach), active-output pill (teal, speaker icon, device name or `No Active Device`), sleeve with artwork, vinyl that slides out and spins while playing and tucks in when paused, a 5-bar visualizer, and title + artist.
- **Fallback artwork** — generated SVG cover in the current theme's palette (four designs from the mockup: heptagram, tuning fork, peaks, oscilloscope), picked deterministically from the track so the same song always gets the same cover. Used when there is no artwork URL or the image fails; it also feeds the ambient backdrop.
- **Visualizer** — five 4×14px bars in a 26px pill, pink → mauve → teal gradient, bouncing out of phase while playing; frozen at 24% height in `surface2` when paused. Decorative; not driven by audio.
- **Progress card** — 6px rail on crust; fill gradient mauve → pink → lavender with an ambient glow; mono `MM:SS` elapsed and total. Read-only: no thumb.
- **Transport keys** — three keys in a 1 : 1.38 : 1 grid, 56px tall. Prev and Next are glass; Play/Pause is solid mauve with a crust icon. Each shows its shortcut keycap (`←`, `Space`, `→`).
- **Volume** — mono readout (`74%`, `Muted` in red, `—` when unavailable); a 46px mute key with an `M` tag, red border when muted; a 46px fader housing with a 5px slot, lavender → mauve fill, a 22×28 mauve-bordered cap with grip lines, and 21 ticks (every fifth taller).
- **Device card** — 50px min height, glass; 30px icon box with a type icon (computer, phone, TV, AVR, cast, speaker); name 12px/700 with ellipsis; meta line; trailing LED. **Active:** mauve border and tint with the active shadow (`{components.device-card-active}`), mauve icon, green `Active` meta and pulsing LED.
- **Debug dock** — full-width 44px bar: bug icon, `Debug`, mode pill (`Live` mauve / `Simulator` green), status pill (mono; red on error), chevron that rotates and turns mauve when open.
- **Diagnostics drawer** — mode segmented switch, `↻ Sync` button, status banner with a 3px left border (green / peach / red), and a `Last Payload` JSON box on crust with syntax colors (keys lavender, strings green, numbers peach, booleans mauve).
- **Toast** — bottom-centered, on mantle with a mauve border, an LED in the message's tone, slides up 80px, z-index 50.

**State appearance** (added; not in the mockup; rendered in [mockups/key-states.html](./mockups/key-states.html)):

| State | Appearance |
|---|---|
| Hover | Glass control brightens (`{components.glass.control-hover}`), border turns lavender. |
| Pressed | `translateY(1–2px) scale(0.96–0.98)`, 0.1s, tactile easing. |
| Focus (keyboard) | `{components.focus-ring}` — 2px lavender outline (Latte: `focus-ring-latte`), 2px offset, `:focus-visible` only; on the mauve play key the ring sits outside the glow. |
| Pending | Peach 1.5px border on the pressed control, keycap dims to 60%; no icon swap until the new state is confirmed. A pending volume readout turns peach. |
| Failure note | One line of `meta` text in red (`red-text-latte` in Latte) under the Controls card, with a small red LED. |
| Disabled | 40% opacity, no hover or press, `not-allowed` cursor; fader cap loses its mauve border. |
| Restricted device | Disabled card styling, lock glyph in place of the LED, meta `Restricted`. |
| Transferring device | Peach border, meta `Connecting…`, peach LED. |
| Error message in title area | Title in `text`, artist line in `red` (`red-text-latte` in Latte); vinyl tucked in, visualizer frozen. |

**Motion** (`{components.motion}`): everything mechanical uses the tactile ease-out curve — key presses dip in 0.1s, the vinyl slides out over 0.65s when playback starts and spins at 14s per turn, the green LED breathes every 2.6s, the drawer unfolds in 0.32s, toasts slide up 80px in 0.25s. Theme switches fade colors over 0.28s. All of it is removed under reduced motion.

## Do's and Don'ts

| Do | Don't |
|---|---|
| Keep every asset local: system fonts, inline SVG, generated cover | Load web fonts, icon fonts or CDN scripts |
| Pair every status color with a word | Rely on LED color or border color alone |
| Use mauve for the one primary thing in view: play, the active device, the fader | Use mauve decoratively or for errors |
| Use `*-text-latte` variants for colored text in Latte | Set small text in Latte green, peach or teal |
| Keep pills for status and the theme toggle | Turn ordinary buttons into pills |
| Keep the vinyl dark in both themes (it's a record) | Recolor the vinyl per theme |
| Respect reduced motion: no spin, bounce, pulse or slides | Add new motion without a reduced-motion fallback |
