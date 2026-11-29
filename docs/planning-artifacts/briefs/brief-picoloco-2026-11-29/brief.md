---
title: "Product Brief: picoloco"
status: final
created: 2026-11-29
updated: 2026-11-29
---

# Product Brief: picoloco

## Summary

picoloco is a hobby project: a Spotify remote that runs on a bare Raspberry Pi Pico 2 W (RP2350, 520 KB SRAM, 4 MB flash) and serves a web console on the home network. The goal is to fit a useful, polished remote into a microcontroller with half a megabyte of RAM while it talks TLS to Spotify and serves its own UI.

The point is the challenge, not replacing the Spotify phone app.

## What it does

The UX is defined by the mockup [`mockups/picoloco_rp2350_spotify_connect_console.html`](../../../../mockups/picoloco_rp2350_spotify_connect_console.html), which is the source of truth for look and behavior:

- **Now playing:** track, artist, album art, active output device, progress.
- **Transport:** previous / play-pause / next, with keyboard shortcuts.
- **Volume:** fader and mute.
- **Spotify Connect device picker:** list available devices and transfer playback.
- **Themes:** Catppuccin Macchiato (dark) and Latte (light).
- **Debug drawer:** simulator vs live-Pico mode, manual sync, last API payload.

The browser polls the Pico every ~2.5 s; the Pico talks to Spotify on its behalf and holds the credentials, so browsers never see a token.

## Who it serves

Anyone on the home Wi-Fi — George, household members and guests. Trust is the LAN itself: there is no picoloco login. Everyone controls the single Spotify account that was provisioned onto the device.

## Key decisions

| Area | Decision |
|---|---|
| Firmware | C/C++ on the Pico SDK (lwIP + mbedTLS) — chosen for memory control. |
| Hardware | Bare Pico 2 W; no buttons, display or case. |
| Spotify auth | Uses George's Spotify Duo (Premium) account. A one-time helper runs on a PC using a `127.0.0.1` redirect with PKCE, obtains a refresh token, and provisions it to the Pico. The Pico refreshes access tokens itself. Required because Spotify no longer accepts LAN-IP or `.local` redirect URIs. |
| UI delivery | Single-file, zero-dependency HTML asset stored in flash and served over plain HTTP. |
| Configuration | A git-ignored `config.local` file (simple `KEY=value` lines) holds the Wi-Fi SSID/password, Spotify client ID and refresh token, and is compiled into the firmware. On boot, the Pico copies these values into one reserved 4 KB flash sector. It can also save rotated refresh tokens there. Each fresh deploy overwrites the saved values. There is no on-device setup UI. |
| Deployment | George's Raspberry Pi Pico extension for VS Code handles deployment. Firmware and token updates use that workflow; the transport and exact configuration update process follow the extension's supported deployment method. |

## Scope

**In:** everything in the mockup; token refresh; graceful handling of "no active device", restricted devices, and Spotify `429` rate limits. Errors surface in the existing debug drawer.

**Out:** search, queue, playlists and library browsing; multiple Spotify accounts; access from outside the home network; physical controls or display.

## Success criteria

- Commands from the web UI reliably take effect on the speaker. Latency of a few seconds is acceptable.
- Runs unattended for days without a reboot or memory exhaustion; a watchdog recovers if it hangs.
- The UI loads from the Pico on phone and desktop browsers without any external network request.
- It's fun to build and teaches the ins and outs of TLS, HTTP and JSON on constrained hardware.

## Constraints & risks

- **Spotify platform:** Development Mode requires the app owner to have Premium (covered by Duo) and caps the app at 5 allowlisted users. Spotify changed these rules several times in 2025–2026. If Premium lapses, the remote silently stops working.
- **Token lifetime:** refresh tokens expire after 6 months. The plan is to rerun the PC helper and redeploy with a fresh token; until then the debug drawer shows the auth error.
- **Token rotation:** when the Pico refreshes its access token, Spotify may also hand back a *new* refresh token and retire the old one. If the Pico kept using the token it was flashed with, it would lose access after its next reboot. The Pico therefore saves any new token to flash; confirm this behavior in the first prototype.
- **Memory:** running a TLS client, an HTTP server and JSON parsing together in 520 KB of RAM. Spotify's playback-state responses are large, so the firmware must parse them selectively or as a stream.
- **Discovery:** mDNS (`picoloco.local`) needs verification on the Pico SDK; a DHCP reservation is the fallback.
- **Shared control:** any guest on the Wi-Fi can drive playback on the owner's account. This is accepted for a home LAN.

