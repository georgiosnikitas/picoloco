---
title: "PRD: picoloco"
status: final
created: 2026-11-29
updated: 2026-12-11
---

# PRD: picoloco

## Purpose and vision

v1 is a browser-based Spotify remote served by a bare Raspberry Pi Pico 2 W on the home LAN. George's hobby challenge is fitting the mockup's polished console into limited hardware, not replacing the Spotify app.

Sources: the [brief](../../briefs/brief-picoloco-2026-11-29/brief.md) and [mockup](../../../../mockups/picoloco_rp2350_spotify_connect_console.html). The mockup defines controls and visual intent, not proof of command success. Technical context is in [addendum.md](./addendum.md).

## Users and terminology

George, household members, and LAN guests share one provisioned Spotify account without a console login. Their job is to see and control playback and select an output device. George provisions credentials and redeploys when authorization expires.

- **console:** the web interface served by the Pico.
- **device:** a Spotify Connect playback output, not the Pico itself.
- **Live mode:** the console controls the provisioned Spotify account through the Pico.
- **Simulator:** demonstration state that does not control real playback.
- **refresh token:** the credential used to obtain replacement Spotify access tokens.

## Features and functional requirements

### Playback

- **FR-1 — Now playing:** Show track, artist, artwork or a local fallback, active device, playback status, elapsed time, and duration. Read-only progress advances between polls, stays within duration, and stops while paused. Missing playback clears stale track information and shows an idle state.
- **FR-2 — Transport:** Previous, play/pause, and next work through buttons and Left Arrow / Space / Right Arrow. The displayed play/pause action reflects playback state. Pending or accepted commands are not presented as confirmed playback changes; failures remain visible.
- **FR-3 — Volume:** Provide the mockup's 0–100 fader, percentage, pointer dragging, and keyboard adjustment in steps of five. A focused fader owns arrow keys rather than skipping tracks. Disable volume controls for unsupported/missing active devices; do not invent a volume for a null response.
- **FR-4 — Mute:** Mute sets supported volume to zero; unmute restores the last nonzero volume, or the mockup's 50% fallback when none is known. Setting positive volume clears mute. The button and M shortcut have equivalent behavior.

### Devices

- **FR-5 — Discovery:** Show available devices in a responsive card grid with names/types, count, and active selection. An empty list prompts the person to open Spotify on a phone, computer, or speaker. Restricted devices are identified and cannot receive unsupported commands.
- **FR-6 — Transfer:** Selecting an eligible non-active device requests playback transfer. Confirm the active selection from returned playback state, not a fixed animation delay; an unsuccessful transfer must not leave a false confirmed selection.

### Console experience

- **FR-7 — Presentation:** Preserve the mockup's frosted-glass record/vinyl presentation, ambient artwork, Catppuccin Macchiato/Latte themes, desktop two-bay layout, and stacked mobile layout. Theme button and T shortcut toggle the same setting; the choice survives reload.
- **FR-8 — Modes:** Start the deployed console in Live mode. Keep Simulator available in the debug drawer; Simulator never sends playback commands. A response from an earlier mode cannot overwrite the current mode's displayed state.
- **FR-9 — Synchronization:** Refresh Live mode state with non-overlapping polling, approximately 2.5 seconds after the previous poll settles. Manual Sync requests a fresh snapshot without overlapping polls. Reflect changes made in Spotify elsewhere; preserve an active volume drag until it settles.
- **FR-10 — Diagnostics:** The initially collapsed drawer shows mode, connection/error status, manual Sync, and the last console API payload. Short status toasts report actions/errors; retained diagnostics remain available afterward. Distinguish acceptance from completion. Redact credentials/tokens from all browser-visible responses.

### Authorization and recovery

- **FR-11 — Provisioning:** Use one Spotify account with Premium and playback permissions; George has Duo. Wi-Fi credentials, Spotify client ID, and refresh token come from a private config file and PC authorization helper. No setup or Spotify login screen is required on the Pico.
- **FR-12 — Token renewal:** Renew access tokens automatically while authorization is valid. Persist returned replacement refresh tokens across restart; retain the existing token if omitted. Expired/revoked authorization stops affected commands and reports an error. George reauthorizes on the PC and redeploys; the newly supplied token supersedes saved credentials.
- **FR-13 — Failures:** Handle unavailable Wi-Fi/Spotify, no playback, no active device, restricted devices, unsupported volume, and rate limits without false success. Honor Spotify's `Retry-After`; if absent, use bounded backoff. Reconnect and resynchronize after transient failures without requiring a new deployment.

### Delivery and maintenance (added 2026-12-11)

- **FR-14 — One-command deploy:** George builds the firmware and flashes it onto a USB-connected Pico 2 W with one command, without the VS Code extension's UI and without holding BOOTSEL when the Pico already runs PicoLoco. A failed build never flashes, and a missing Pico or `picotool` is reported with a reason.
- **FR-15 — Release on tag:** Pushing a release tag runs an automated gate on GitHub: the host tests, an unprovisioned Release and Debug firmware build with every budget check, and the licensing and credential checks of the release checklist. Only a passing gate publishes the GitHub release, and that release stays source-only: no firmware binary is attached while the licensing questions stay open.
- **FR-16 — Home-screen installability (deferred):** People may be able to add the console to a phone or desktop home screen and relaunch it from there. Installability metadata and a standalone launch do not require or imply offline support; a service worker and offline behavior are optional additions, and a full PWA needs a secure context (HTTPS), which a plain-HTTP LAN device cannot offer without a certificate every browser trusts. Manifest and icon requests also compete with the Pico's six inbound connections. Deferred until George chooses an option (see Story 2.5). After a decision, validate the chosen path in target browsers: for an installable option, perform a real install/add-to-home-screen and relaunch; for bookmarks-only, verify the bookmark route. In either case verify the connection cap; offline checks apply only if offline behavior is separately chosen.

## Cross-cutting requirements

- **NFR-1 — Hardware:** Firmware, console assets, and persistent data fit within 4 MB flash; total peak static, stack, and heap usage fits within 520 KB SRAM. No extra computer or relay is required during normal operation.
- **NFR-2 — Reliability:** Complete 48 hours of normal connected operation with periodic commands/token renewals without an unplanned reboot or memory exhaustion. Separately verify watchdog recovery from an injected hang.
- **NFR-3 — Performance:** Several seconds are acceptable; reliable commands matter more than subsecond response. Bound requests and expose pending/failure status; the mockup's illustrative timeout is not a required performance target.
- **NFR-4 — Accessibility:** Buttons/fader support keyboard operation, visible focus, and accessible labels/state. Announce status changes to assistive technology. Global shortcuts do not intercept form input or modified shortcuts. Preserve reduced-motion behavior and avoid mobile/desktop horizontal overflow.
- **NFR-5 — Assets and trust:** Serve essential HTML, styles, scripts, and fallback artwork locally, without CDN dependencies. Optional Spotify artwork downloads cannot be required for console operation. Never serve credentials to browsers or commit them to version control. The LAN is the access boundary; guests intentionally share account control.
- **NFR-6 — Code health:** GitHub CodeQL runs the supported `security-and-quality` suite for C/C++, JavaScript/TypeScript and Python on pull requests, the default branch and release tags. Any generated SARIF result fails the check; SARIF is uploaded for GitHub alert tracking when the workflow has write permission. Fork pull requests are still scanned and fail on findings, but GitHub does not grant their workflows permission to upload SARIF. Secret scanning reports zero open findings on the default branch and is verified in GitHub's repository security settings. A finding is fixed in code; it is dismissed only when it is a proven false positive, with the reason recorded on the alert.
- **NFR-7 — Documentation:** `README.md` stays short: what PicoLoco is, how to build, flash, test and release it, and where to find more. Requirements, design and decisions live in the planning artifacts and detailed operating notes in `docs/`; the README links to them rather than repeating them.

## Scope and success

**In:** FR-1–FR-15, local hosting, deployment through George's VS Code Pico extension or the one-command deploy script, and tag-triggered source-only releases.

**Out:** search, queue, playlists/library browsing, seeking, shuffle/repeat, multiple accounts, outside-LAN access, physical controls/display, and on-device setup/reauthorization. The one-command script is the supported local deploy route; OTA is neither promised nor assumed.

- **SM-1:** Playback/device tests on eligible devices reach the intended confirmed state; injected faults produce visible failure, not success. Validates FR-2–FR-6 and FR-13.
- **SM-2:** The console passes the endurance test and remains usable with external artwork unavailable; validates FR-12 and NFR-2/NFR-5.
- **Counter-metric:** Do not improve apparent command speed or freshness through false success, excessive Spotify polling, or resource exhaustion; counterbalances SM-1.

Learning and enjoyment, not adoption or monetization, are the qualitative success outcome.

## Deferred verification and assumptions

- **George, first prototype:** verify device restrictions, token persistence, mDNS, and TLS/JSON memory demand. Use the Pico's IP if `picoloco.local` is unavailable.
- **Assumptions index:** none open. Config format/flash layout remain suggestions in the addendum.
