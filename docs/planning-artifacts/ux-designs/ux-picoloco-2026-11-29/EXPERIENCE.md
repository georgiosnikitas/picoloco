---
title: picoloco EXPERIENCE
status: final
created: 2026-11-29
updated: 2026-11-29
sources:
  - ../../prds/prd-picoloco-2026-11-29/prd.md
  - ../../../../mockups/picoloco_rp2350_spotify_connect_console.html
---

# picoloco — Experience Spine

## Foundation

A single-page, responsive web console served by the Pico 2 W at `picoloco.local` (or its IP address) on the home LAN. People open it on phones and on laptops or desktops. No UI framework: plain HTML, CSS and JS, all served from the Pico. [DESIGN.md](./DESIGN.md) owns how it looks; this document owns how it behaves.

Everyone on the LAN controls the same Spotify account; there is no sign-in (PRD FR-11, NFR-5). The console starts in **Live** mode. **Simulator** is a demo mode hidden in the Diagnostics drawer.

The experience goal is the PRD's: a console that is fun to use and honest. It should feel like touching a lovely piece of hardware, and it must never claim something happened before Spotify says so. Slow is fine (several seconds, NFR-3) as long as the person can see the console is still working.

Composition reference: [the mockup](../../../../mockups/picoloco_rp2350_spotify_connect_console.html). It shows the layout and visual intent. Its simulator shortcuts (a fixed 260ms "transfer confirmed" delay, a "Connected" toast sent before any request, the optimistic play/pause icon swap) are **not** behavior. This spine wins on conflict.

## Information Architecture

One surface, no navigation. Regions in reading order:

| Region | Contains | Purpose |
|---|---|---|
| Header | Wordmark, theme toggle | Identity, theme |
| Now Playing bay | Status LED and label, active-output pill, artwork stage, title, artist | Connection health at a glance; what's playing and where (FR-1) |
| Controls bay → Progress | Read-only elapsed/total and rail | How far through the track (FR-1) |
| Controls bay → Controls | Previous, Play/Pause, Next, failure note | Transport and its last failure (FR-2) |
| Controls bay → Volume | Readout, Mute, fader | Volume and mute (FR-3, FR-4) |
| Controls bay → Devices | Count, device card grid | Pick the speaker (FR-5, FR-6) |
| Debug dock + Diagnostics drawer | Mode, status, Sync, last payload | Diagnostics for George (FR-8–FR-10) |
| Toast | One short message at a time | Action feedback |

Every stated need has a region, and every region appears in a flow below. Out of scope, so with no surface: search, queue, library, seek, shuffle/repeat, login, setup, re-authorization.

## Voice and Tone

Short, plain and friendly; the person reading may be a guest who knows nothing about Picos or tokens. Say what happened and what to do next. Technical detail (HTTP codes, timings) belongs in the Diagnostics drawer only.

| Do | Don't |
|---|---|
| `Playing on Living Room Sonos` | `Transfer OK (202)` on the main surface |
| `No speaker is active — pick one below.` | `404 NO_ACTIVE_DEVICE` |
| `Can't reach picoloco. Check the Wi-Fi.` | `Network error` |
| `Spotify needs re-authorizing. George has to update the Pico.` | `invalid_grant` |
| `Sending…` then `Playing` once confirmed | `Playing` the instant the button is pressed |
| `Kitchen Speaker can't be controlled from here.` | Silently ignoring the tap |
| `Spotify asked us to slow down — retrying in 8s.` | `429 Too Many Requests` |

Microcopy kept verbatim from the mockup: `Now Playing`, `Paused`, `No Active Device`, `N available`, `Active`, `Muted`, `Volume N%`, `Next: <title>`, `Previous: <title>`, `Switching to <name>…`, `Playing on <name>`, `No devices found — open Spotify on your phone, computer, or speaker.` The ellipsis is a single `…` character everywhere.

## Component Patterns

Behavioral; the visual specs are in DESIGN.md › Components.

| Component | Behavior |
|---|---|
| Transport keys | A click or shortcut sends one command and marks the key **pending** (`aria-busy="true"`), with toast `Sending…`. Once the Pico accepts it, the toast becomes `Sent — waiting for Spotify…`; that is acceptance, not success. The displayed state (icon, label, title) changes only when a polled state confirms it, and the next poll is requested right after acceptance. After 3s without confirmation the toast reads `Still waiting for Spotify…`; if nothing is confirmed within about 10s, the pending mark clears and the failure note appears. On rejection the pending mark clears at once with a red toast and the failure note, except for a play or pause that Spotify rejects: Spotify refuses to pause a paused player or resume a playing one, so that press stays pending until a polled state shows what it asked for, which confirms it, or the ~10s deadline, which shows the rejection. Keys stay usable while pending; repeated presses are not queued — the latest press wins. Play/Pause pressed while its play or pause is pending sends the opposite command, never the same one twice. |
| Play/Pause | The icon reflects the **confirmed** state: pause icon while playing, play icon while paused or idle. |
| Previous | Sends `previous`; Spotify decides whether that restarts the track or goes back. |
| Volume fader | Pointer drag with pointer capture; position maps to 0–100. While dragging, sends are debounced at about 120ms and the final value goes on release. A drag in progress is never overwritten by a poll (FR-9). When focused, Left/Down = −5, Right/Up = +5, Home = 0 and End = 100. The readout follows the person's hand immediately but stays **pending** (peach) until a poll confirms the value; if the command fails, the fader and readout snap back to the confirmed value with a red toast. Disabled when the active device doesn't support volume or reports none (FR-3). |
| Mute | Sets volume to 0 and remembers the last nonzero level; unmute restores it, or 50% if none is known. Any positive volume clears mute. The `M` key does the same. Like the fader, `Muted` shows as pending until confirmed and reverts on failure. Disabled whenever the fader is. |
| Failure note | One line under the Controls card naming the last failed action in plain words (`Next didn't go through — Spotify didn't confirm it.`). It stays until the next successful command, so a failure outlives its toast (FR-2). |
| Device card | Tap an eligible, non-active card → **Connecting…** state, toast `Switching to <name>…`. The card becomes **Active** only when a polled state shows it active; then toast `Playing on <name>`. If it isn't confirmed within about 10s (≈4 polls), the selection reverts to the previous device with toast `Couldn't switch to <name>.` Tapping the active card does nothing. Restricted cards are announced as unavailable; a tap shows toast `<name> can't be controlled from here.` |
| Theme toggle | The button or `T` flips Macchiato ↔ Latte and stores the choice in the browser. A toast names the theme. The fallback artwork regenerates in the new palette. |
| Debug dock | Toggles the Diagnostics drawer; `aria-expanded` reflects whether it is open. Collapsed by default. When collapsed, its contents are inert and out of tab order. |
| Mode switch | Live ↔ Simulator. Switching cancels in-flight polls and ignores late responses from the old mode (FR-8). Simulator never sends commands to the Pico. The `Connected to Live Pico API` toast appears only after the first successful Live response. |
| Sync | Requests a fresh snapshot now. If a poll is already in flight, Sync waits for it instead of starting a second one (FR-9). |
| Toast | One at a time; a new toast replaces the current one and restarts its ~2.1s timer. Tone: green success, peach pending, red failure, mauve neutral. Persistent conditions are not left to the toast — see State Patterns. |

## State Patterns

"Controls disabled" always means transport, mute and fader. The theme toggle, Debug dock and Diagnostics drawer stay usable in every state; device cards stay usable unless restricted or the Pico is unreachable or unauthorized.

Blocking conditions use the mockup's idle pattern: the title and artist lines carry the message, the vinyl tucks in, the visualizer freezes, and the status LED shows the condition's color. No new banner component. Persistent conditions stay visible on the main surface while they last; toasts only announce changes.

| State | Trigger | Treatment |
|---|---|---|
| First load | Page open, before the first Live response | Title `Connecting…`, artist `picoloco.local`; Devices shows `Looking for devices…`; controls disabled; LED peach. |
| Playing | Confirmed playing | `Now Playing` (green), LED green pulsing, vinyl out and spinning, visualizer moving, progress advancing every second between polls and clamped to the duration. |
| Paused | Confirmed paused | `Paused` (peach), LED peach, vinyl tucked in, visualizer frozen, progress frozen. |
| Idle (nothing playing) | Spotify reports no playback (204) | Title `Spotify Idle`, artist `Pick a speaker below to start.`; previous track info cleared (FR-1); transport disabled except Play when a device is active. |
| No active device | 404 / no device active | Active-output pill `No Active Device`; artist `No speaker is active — pick one below.`; transport and volume disabled; device grid fully usable. |
| No devices | Empty device list | Dashed empty box: `No devices found — open Spotify on your phone, computer, or speaker.`; badge `0 available`. |
| Restricted device | `is_restricted` | Card visible but disabled (`aria-disabled`), meta `Restricted`, lock glyph. If it's the active device, transport and volume are disabled with artist line `<name> can't be controlled from here.` |
| Volume unavailable | `supports_volume` false or volume null | Fader and mute disabled; readout `—`; helper line under the fader `Volume not available on this device.` |
| Pending command | Command sent, not yet confirmed | Key pending (see Component Patterns); toast `Sending…` → `Sent — waiting for Spotify…` → after 3s `Still waiting for Spotify…`. |
| Command failed | Command rejected or unconfirmed after ~10s | Pending clears, red toast with the plain reason, failure note under Controls until the next success; the drawer keeps the detail (FR-10). |
| Rate limited | 429 | Peach toast `Spotify asked us to slow down — retrying in Ns.`; the dock status pill counts down; commands stay disabled until the retry. |
| Pico unreachable | Request fails or times out | LED red (and stays red until the next success); title `Can't reach picoloco`, artist `Check the Wi-Fi. Retrying…`; controls disabled; polling backs off and recovers automatically (FR-13). |
| Spotify unavailable | Pico reachable, Spotify failing | LED red; title `Spotify isn't responding`, artist `Retrying…`; controls disabled. |
| Authorization expired | Refresh token rejected | LED red; title `Spotify needs re-authorizing`, artist `George has to update the Pico.`; all controls disabled; drawer banner explains the PC helper and redeploy. No retry loop on the page (FR-12). |
| Artwork unavailable | No URL or the image fails | Generated themed cover; the ambient backdrop uses it too (NFR-5). |
| Simulator | Mode switched in drawer | Dock pill `Simulator` (green); fake devices and tracks; a `Simulator` tag next to the status label so a guest never mistakes it for real playback. |
| Recovered | First success after an error | LED returns to the state color; green toast `Back online`; last error kept in the drawer. |

→ Visual reference for the added states (pending, transferring, restricted, volume unavailable, auth expired, unreachable, idle, first load, focus, Latte status text): [mockups/key-states.html](./mockups/key-states.html). Spine wins on conflict.

## Interaction Primitives

- **Tap/click** to act. No long-press, swipe or double-tap.
- **Drag** only on the volume fader (`touch-action: none` there; the page scrolls normally elsewhere).
- **Global shortcuts:** `Space` play/pause · `←` previous · `→` next · `M` mute · `T` theme. They work wherever focus is, except:
  - with a modifier (Ctrl, Cmd, Alt) held;
  - in a form field;
  - a focused button keeps `Space` and `Enter` for itself (Space on a focused device card selects it), while `←`, `→`, `M` and `T` still work;
  - a focused fader keeps the arrow keys (FR-3);
  - auto-repeating keys are ignored.
- **Polling:** Live state is refreshed about 2.5s after the previous poll settles, never overlapping (FR-9). The poll is paused while the tab is hidden and runs immediately when the tab becomes visible again.
- **Not used:** seek, swipe between tracks, pull-to-refresh, modals, confirmation dialogs.

## Accessibility Floor

Behavioral; the visual contrast rules are in DESIGN.md › Colors (NFR-4).

- Every control is reachable by keyboard in reading order: header → transport → mute → fader → device cards → dock.
- A visible focus ring appears on `:focus-visible` for every control.
- Labels and state:
  - Prev / Play-Pause / Next: `aria-label` (`Previous track`, `Play` or `Pause` matching the confirmed state, `Next track`); `aria-busy` while pending.
  - Mute: `aria-pressed`.
  - Fader: `role="slider"` with `aria-valuenow` and `aria-valuetext` (`74 percent`, `Muted`); `aria-disabled` when volume is unavailable.
  - Device cards: `aria-pressed` for active, `aria-disabled` plus a description for restricted ones.
  - Progress: `role="progressbar"` with `aria-valuetext` `2:48 of 11:53`.
  - Theme toggle: `aria-pressed` (true when Latte is on). Mode buttons: `aria-pressed`.
  - LEDs are decorative; their meaning is always also in text.
- Announcements: the toast region is `role="status"`, `aria-live="polite"`. Blocking-state changes (unreachable, auth expired, recovered) are announced once, and so is a track change made elsewhere (`Now playing <title> by <artist>`). The failure note is announced when it appears. The drawer banner is **not** a live region, so 2.5s polls don't chatter.
- Reduced motion: no vinyl spin or slide, no visualizer bounce, no LED pulse, no toast slide, no drawer or chevron animation, no color fades. State changes appear instantly.
- No horizontal overflow from 320px up to wide desktop.
- Touch targets are 44px or more. The theme pill (36px visual) and the fader hit area (36px in the mockup) are extended to 44px with invisible padding, keeping the mockup's look. The only exceptions are the Diagnostics drawer's mode and Sync buttons (30–32px, George-only).
- The page has `lang="en"`, `main` and labelled sections; the track title is the only `h1`.

## Responsive & Platform

| Width | Behavior |
|---|---|
| ≤ 350px | Single column; devices grid one column. |
| < 840px | Stacked: header, Now Playing bay, Controls bay, dock. Phone-first: transport and devices within thumb reach after one scroll. |
| ≥ 840px | Two bays side by side (stage left, controls right); Diagnostics drawer in two columns. |

Browsers: current Safari (iOS/macOS), Chrome and Firefox. If `backdrop-filter` is missing, fall back to a solid chassis background. Plain HTTP on the LAN — no service worker or offline cache; a stale tab recovers through the unreachable → recovered states.

Home-screen Lite: iOS Safari users can choose Share → Add to Home Screen and relaunch the console in standalone mode. On other browsers, use the shortcut option if available; it may open a tab. The same console opens at the saved LAN address and the Pico must be reachable.

## Key Flows

The protagonists are illustrative.

### Flow 1 — Move the music to the living room (George, Saturday evening, on his phone)

1. George opens `picoloco.local` on his phone. The first-load state shows `Connecting…`.
2. Live state arrives: a track is playing on `MacBook Pro M4`, and the LED pulses green.
3. He scrolls to Devices and taps `Living Room Sonos`.
4. The card turns peach, `Connecting…`; toast `Switching to Living Room Sonos…`.
5. The next poll shows the Sonos active.
6. **Climax:** the card turns mauve and reads `Active`, the active-output pill says `Living Room Sonos`, toast `Playing on Living Room Sonos` — and the music is coming out of the living room.

Failure: Spotify doesn't confirm within about 10s → the card reverts and a toast says `Couldn't switch to Living Room Sonos.` Details are in the Diagnostics drawer.

### Flow 2 — Skip a song and turn it down (Eleni, a dinner guest, on her phone)

1. Eleni joins the home Wi-Fi and opens the link George gave her. No login.
2. She sees the artwork, `Now Playing`, title and artist.
3. She taps Next. The key shows pending; toast `Sending…`.
4. The poll confirms: new title and artwork, ambient color shifts; toast `Next: <title>`.
5. She drags the fader down to 30%; the readout follows her finger, and polls don't snap it back.
6. **Climax:** the room gets quieter and the console agrees — `30%` — without her ever touching George's phone.

Failure: the speaker doesn't support volume → the fader is disabled with `Volume not available on this device.`, and Eleni uses the speaker itself.

### Flow 3 — The token has expired (George, six months later)

1. Someone mentions picoloco "stopped working".
2. George opens it: the LED is red; title `Spotify needs re-authorizing`, artist `George has to update the Pico.`; controls are disabled.
3. He opens Debug: the banner tells him to run the PC helper and redeploy.
4. He runs the helper, updates the config and redeploys with the VS Code Pico extension.
5. **Climax:** he reloads; `Connecting…` gives way to `Now Playing`, the LED turns green, and the new token has replaced the old one.

### Flow 4 — The Pico drops off Wi-Fi (anyone, any time)

1. Mid-song, polls start failing.
2. The LED turns red; title `Can't reach picoloco`, artist `Check the Wi-Fi. Retrying…`; controls disabled.
3. The Pico reconnects by itself.
4. **Climax:** the next poll succeeds — green toast `Back online`, the live state returns, and no one had to redeploy (FR-13).
