// The PicoLoco console: reads GET /api/state, renders the stage with its
// status LED, the progress card, the transport keys, the Volume card and the
// Devices card, and advances progress locally every second. Reads never
// overlap, and none starts while the tab is hidden. A press sends one command
// and stays pending until a later snapshot confirms the change, reports a
// failure, or 10 s pass; a tap on a device card sends a transfer that stays
// pending until a later snapshot shows that device active, reports a failure,
// or 10 s pass. The fader and the mute key show a new level at once, send it,
// and keep it pending until a later snapshot confirms it, reports a failure,
// or 10 s pass. A read that gives no snapshot is retried at once, changing
// nothing on show, since one lost to the Pico's connection cap says little;
// a second in a row makes the Pico unreachable
// until one does: the stage says so in red, every control is disabled,
// progress freezes, and the reads back off from 2.5 s to 30 s; the first
// snapshot after it, or after an error status, says Back online, and one
// that begins a rate limit says how long Spotify asked to wait. The toast,
// the page's one live region, also announces each failure as the stage
// begins to show it, and a track changed elsewhere, and empties once it has
// slid away, so a screen reader finds nothing stale in it. The header's
// LED follows the stage's lines, so its color is always in words too. The
// theme pill and T switch between Catppuccin Macchiato, the default, and
// Latte, which this browser remembers; nothing about it reaches the Pico. The
// ambient backdrop shows the sleeve's cover, and the stage is tinted by the
// generated cover while one shows, else by a color sampled from the real
// artwork, else by the theme's mauve. The Debug dock opens a drawer with
// ↻ Sync, which asks the Pico to poll Spotify now, and the Live / Simulator
// switch: Simulator swaps the Pico for a fake in the page, so nothing reaches
// the network. Every load starts in Live. Each mode's requests go through one
// inspecting fetch, so the dock's status pill shows the last exchange, the
// drawer's banner the connection and the last error, which outlasts its
// toast, and Last Payload the last body, syntax-colored; none of them is a
// live region. Everything it loads comes from the Pico, except track artwork,
// which it loads once to show and once more to sample.

import { backdropImage, sampleArtwork } from "./ambient.mjs";
import { DEFAULT_AMBIENT_RGB, accentRgb, coverDataUri, designFor } from "./cover.mjs";
import {
  ERROR_STATUSES,
  bannerOf,
  jsonTokens,
  pillOf,
  readFailureOf,
  retryLeft,
  routeText,
} from "./diagnostics.mjs";
import {
  DEVICE_ICONS,
  LOCK_ICON,
  cardView,
  deviceIdOf,
  deviceOutcomeOf,
  deviceUrl,
  devicesOf,
  gridState,
  playingOnText,
  restrictedText,
  switchFailedText,
  switchingText,
  unconfirmedText,
} from "./devices.mjs";
import { MODE_COPY, postSync, syncFailedText } from "./modes.mjs";
import { progressView } from "./progress.mjs";
import { readDelay, recoveryToast, unreachableSnapshot } from "./recovery.mjs";
import { createSimulator } from "./simulator.mjs";
import { blockingText, viewOf } from "./snapshot.mjs";
import { DEFAULT_THEME, THEME_COPY, loadTheme, otherTheme, saveTheme, themeLabel } from "./theme.mjs";
import {
  STILL_WAITING_MS,
  TRANSPORT_COPY,
  UNCONFIRMED_MS,
  baselineOf,
  confirmedText,
  eligibility,
  failureText,
  nowPlayingText,
  outcomeOf,
  playPauseFace,
  playPauseKind,
  postCommand,
  sendCommand,
  shortcutFor,
} from "./transport.mjs";
import {
  SEND_DEBOUNCE_MS,
  availableLevel,
  keyLevel,
  levelAt,
  muteTarget,
  readoutText,
  valueText,
  volumeConfirmedText,
  volumeFailedText,
  volumeOutcomeOf,
  volumeUrl,
} from "./volume.mjs";

export const STATE_URL = "/api/state";
// The next poll goes this long after the previous one settles, so polls
// never overlap (EXPERIENCE.md, polling); after failed reads it waits
// longer, up to 30 s (recovery.mjs).
export const POLL_DELAY_MS = 2500;
export const FETCH_TIMEOUT_MS = 5000;
export const TICK_MS = 1000;
// A toast stays up this long unless a newer one replaces it.
export const TOAST_MS = 2100;
// A hidden toast keeps its text this long, while it slides away
// (--motion-toast in console.css), then empties.
export const TOAST_SLIDE_OUT_MS = 250;

const HTTPS = "https://";
// The line that describes the fader while volume is unavailable.
const VOLUME_HELPER_ID = "volHelper";

// One read of the state: the v1 snapshot, or null for a failed fetch, no
// answer within 5 s, a status other than 200, a body that is not JSON, a `v`
// other than 1, or a read that `cancel`, an optional AbortSignal, aborted.
// `env` supplies fetch and the timers.
export async function fetchSnapshot(env, cancel) {
  const controller = new AbortController();
  const abort = () => controller.abort();
  const timer = env.setTimeout(abort, FETCH_TIMEOUT_MS);
  cancel?.addEventListener("abort", abort);
  if (cancel?.aborted) {
    abort();
  }
  try {
    const response = await env.fetch(STATE_URL, { cache: "no-store", signal: controller.signal });
    if (response.status !== 200) {
      return null;
    }
    const snapshot = await response.json();
    return snapshot !== null && typeof snapshot === "object" && snapshot.v === 1 ? snapshot : null;
  } catch {
    return null;
  } finally {
    env.clearTimeout(timer);
    cancel?.removeEventListener("abort", abort);
  }
}

// Wires the console to `doc`. `env` supplies fetch, setTimeout, clearTimeout,
// setInterval and now() in milliseconds, so tests can drive it, and may
// supply `storage`, the Storage or null the theme is kept in, and
// `sampleArtwork(url)`, which resolves to the color sampled from the image at
// `url`, as "r, g, b", or to null; without them the theme is not kept and
// real artwork is not sampled.
export function createConsole(doc, env) {
  const byId = (id) => doc.getElementById(id);
  const el = {
    backdrop: byId("ambientBackdrop"),
    statusLed: byId("statusLed"),
    btnTheme: byId("btnThemeToggle"),
    status: byId("playbackStatusLabel"),
    device: byId("activeDeviceLabel"),
    carriage: byId("vinylCarriage"),
    disc: byId("vinylDisc"),
    visualizer: byId("visualizerStrip"),
    cover: byId("albumCoverImage"),
    label: byId("vinylLabelImage"),
    title: byId("trackTitle"),
    artist: byId("trackArtist"),
    rail: byId("progressRail"),
    fill: byId("progressFill"),
    elapsed: byId("timeElapsed"),
    total: byId("timeTotal"),
    failureNote: byId("failureNote"),
    volReadout: byId("volReadout"),
    btnMute: byId("btnMute"),
    volHousing: byId("volHousing"),
    volFader: byId("volFader"),
    volHelper: byId("volHelper"),
    deviceBadge: byId("deviceCountBadge"),
    deviceGrid: byId("deviceGrid"),
    deviceState: byId("deviceState"),
    toast: byId("hwToast"),
    toastLed: byId("toastLed"),
    toastText: byId("toastText"),
    simulatorTag: byId("simulatorTag"),
    dockToggle: byId("sysDockToggleBtn"),
    dockModePill: byId("dockModePill"),
    drawer: byId("telemetryDrawer"),
    btnLiveMode: byId("btnLiveMode"),
    btnSimMode: byId("btnSimMode"),
    btnSync: byId("btnSyncState"),
    dockStatusPill: byId("dockStatusPill"),
    statusBanner: byId("apiStatusBanner"),
    bannerText: byId("bannerText"),
    bannerLastError: byId("bannerLastError"),
    routeTag: byId("lastRouteTag"),
    payloadBox: byId("jsonPayloadInspector"),
  };
  const keys = { prev: byId("btnPrev"), playPause: byId("btnPlayPause"), next: byId("btnNext") };
  // Every load starts in Live; the mode is never stored. Each switch bumps the
  // epoch, so a read that began in an earlier mode changes nothing, and gives
  // the new mode the env its requests go through: env with an inspecting
  // fetch around env.fetch in Live, or around the fetch of a simulator made
  // when it was chosen in Simulator.
  let mode = "live";
  let epoch = 0;
  let modeEnv = envFor(mode);
  // What the drawer shows of this mode: the last exchange of any request and
  // the last of GET /api/state, each { method, url, status, ms } with status
  // null when no answer came; the last body a caller read, { method, url,
  // status, body }; why the last read failed while it is the latest, or
  // null; and the last error, kept until a switch.
  let exchange = null;
  let readExchange = null;
  let payload = null;
  let readFailure = null;
  let lastError = null;
  // Whether this mode has had a snapshot yet, how many reads in a row have
  // failed since its last one, not counting the first, and whether that
  // first one has failed, silently.
  let connected = false;
  let readFailures = 0;
  let retried = false;
  // The last snapshot that arrived, and when; until then, null. While the
  // last read failed, it is that snapshot as unreachableSnapshot() keeps it,
  // with its own time.
  let snapshot = null;
  let receivedAt = 0;
  // The Devices card's state as last shown; it stays while unreachable.
  let grid = gridState(null);
  // The theme on show; start() reads the stored one.
  let theme = DEFAULT_THEME;
  // The artwork on show, or null before the first render: its key, its
  // https:// URL or "", the track's design, whether the generated cover shows,
  // which it does without a URL or once the URL's image failed, and the color
  // sampled from the URL's image, or null.
  let artwork = null;
  // Reads never overlap: each one schedules the next once it settles. The
  // read in flight's AbortController, or null.
  let reading = null;
  let readTimer = null;
  let readSoon = false;
  // The Sync waiting for a read, or null; `post` while that read still has
  // to post /api/sync.
  let sync = null;
  // The timer that hides the toast, or once it is hidden, empties it; and
  // how many toasts have shown, so a read can tell whether it showed one.
  let toastTimer = null;
  let toastCount = 0;
  // This console's one pending transport command, or null.
  let pending = null;
  let presses = 0;
  // The device cards in grid order, each with its device's ID and its parts.
  let cards = [];
  // This console's one pending transfer, or null.
  let transfer = null;
  let taps = 0;
  // This console's one unsettled volume change, from its first input until
  // its latest send settles, or null; while dragging, the drag, which always
  // has a change; and the level unmute goes back to, or null.
  let change = null;
  let drag = null;
  let remembered = null;
  let sends = 0;

  // The env for a mode beginning now, at the current epoch: its requests go
  // through an inspecting fetch around env's in Live, or a new simulator's.
  function envFor(next) {
    const source = next === "simulator" ? createSimulator(env.now) : env;
    return { ...env, fetch: inspected(source, epoch) };
  }

  // Calls source.fetch with exactly its arguments and answers { status,
  // json() }. When the answer arrives it notes the exchange, and when the
  // caller's json() resolves, the payload; a request that began at an epoch
  // a switch has left notes nothing.
  function inspected(source, mine) {
    return async (...args) => {
      const [url, options] = args;
      const method = options?.method ?? "GET";
      const sentAt = env.now();
      let response;
      try {
        response = await source.fetch(...args);
      } catch (error) {
        noteExchange({ method, url, status: null, ms: env.now() - sentAt }, mine);
        throw error;
      }
      const { status } = response;
      noteExchange({ method, url, status, ms: env.now() - sentAt }, mine);
      return {
        status,
        json: async () => {
          const body = await response.json();
          if (mine === epoch) {
            payload = { method, url, status, body };
            renderPayload();
          }
          return body;
        },
      };
    };
  }

  function noteExchange(answer, mine) {
    if (mine !== epoch) {
      return;
    }
    exchange = answer;
    if (answer.method === "GET" && answer.url === STATE_URL) {
      readExchange = answer;
    }
    renderStatus();
  }

  // The dock's status pill, the banner and the last error, from this mode's
  // last exchange, snapshot and read failure.
  function renderStatus() {
    const left = retryLeft(snapshot, env.now() - receivedAt);
    const pill = pillOf(exchange, snapshot, left);
    el.dockStatusPill.textContent = pill.text;
    el.dockStatusPill.classList.toggle("warn", pill.tone === "warn");
    el.dockStatusPill.classList.toggle("err", pill.tone === "err");
    const banner = bannerOf({ mode, snapshot, readFailure, retryLeftS: left });
    el.bannerText.textContent = banner.text;
    el.statusBanner.classList.toggle("warn", banner.tone === "warn");
    el.statusBanner.classList.toggle("err", banner.tone === "err");
    el.bannerLastError.textContent = lastError === null ? "" : `Last error: ${lastError}`;
    el.bannerLastError.hidden = lastError === null;
  }

  // Last Payload: the route tag, and the body as one span per token, colored
  // by its kind's class; snapshot text only ever goes in as text.
  function renderPayload() {
    el.routeTag.textContent = routeText(payload);
    const parts = payload === null ? [] : jsonTokens(payload.body);
    el.payloadBox.replaceChildren(
      ...parts.map(({ text, kind }) => {
        const part = doc.createElement("span");
        if (kind !== "") {
          part.className = `json-${kind}`;
        }
        part.textContent = text;
        return part;
      }),
    );
  }

  // Every second: the progress, and the status, whose rate limit counts down.
  function tick() {
    renderProgress();
    renderStatus();
  }

  function setAmbient(rgb) {
    doc.documentElement.style.setProperty("--ambient-rgb", rgb);
  }

  // The sleeve, the label and the backdrop show `src`. A load error of the
  // sleeve or the label calls `onError`, which a later call replaces.
  function showCover(src, onError = null) {
    for (const image of [el.cover, el.label]) {
      image.onerror = onError;
      image.src = src;
    }
    el.backdrop.style.setProperty("background-image", backdropImage(src));
  }

  // The stage's tint: the generated cover's accent in the current theme
  // while that cover shows, else the color sampled from the real artwork,
  // else the theme's mauve.
  function ambientOfArtwork() {
    if (artwork.generated) {
      return accentRgb(artwork.design, theme);
    }
    return artwork.sampled ?? DEFAULT_AMBIENT_RGB[theme];
  }

  // Shows the artwork in the current theme: its generated cover redrawn when
  // that shows, the real one left as it is, and the tint.
  function paintArtwork() {
    if (artwork.generated) {
      showCover(coverDataUri(artwork.design, theme));
    }
    setAmbient(ambientOfArtwork());
  }

  // Real artwork when the snapshot has an https:// cover that loads;
  // otherwise the track's generated cover. Real artwork is keyed by its URL
  // and the track's design, so a track that shares a cover URL that failed
  // still falls back to its own design. While it shows, the same URL is
  // sampled for the tint; a sample for artwork no longer shown, or for
  // artwork that failed, changes nothing, nor does a failure once other
  // artwork shows.
  function renderArtwork(track) {
    const design = designFor(track);
    const cover = track?.cover_url;
    const url = typeof cover === "string" && cover.startsWith(HTTPS) ? cover : "";
    const key = url !== "" ? `${url}\u0000${design.name}` : `generated:${design.name}`;
    if (key === artwork?.key) {
      return;
    }
    const shown = { key, url, design, generated: url === "", sampled: null };
    artwork = shown;
    if (shown.generated) {
      paintArtwork();
      return;
    }
    showCover(url, () => {
      if (artwork === shown && !shown.generated) {
        shown.generated = true;
        paintArtwork();
      }
    });
    setAmbient(ambientOfArtwork());
    if (typeof env.sampleArtwork === "function") {
      env.sampleArtwork(url).then(
        (rgb) => {
          if (artwork === shown && !shown.generated && typeof rgb === "string") {
            shown.sampled = rgb;
            setAmbient(ambientOfArtwork());
          }
        },
        () => {},
      );
    }
  }

  // data-theme on <html>, which the stylesheet's tokens follow, and the
  // pill's state; CSS picks the pill's icon and name.
  function renderTheme() {
    doc.documentElement.setAttribute("data-theme", theme);
    el.btnTheme.setAttribute("aria-pressed", String(theme === "latte"));
    el.btnTheme.setAttribute("aria-label", themeLabel(theme));
  }

  // The pill or T: the other theme, stored (a failed write only means it is
  // not kept), with the artwork repainted in it and a mauve toast naming it.
  // From the first switch on, html fades its colors too (console.css).
  function toggleTheme() {
    theme = otherTheme(theme);
    saveTheme(env.storage ?? null, theme);
    doc.documentElement.setAttribute("data-theme-switched", "");
    renderTheme();
    if (artwork !== null) {
      paintArtwork();
    }
    showToast(THEME_COPY[theme].toast, "mauve");
  }

  function renderProgress() {
    const progress = progressView(snapshot, snapshot === null ? 0 : env.now() - receivedAt);
    el.fill.style.width = `${progress.percent}%`;
    el.elapsed.textContent = progress.elapsedText;
    el.total.textContent = progress.totalText;
    el.rail.setAttribute("aria-valuemax", String(Math.floor(progress.durationMs / 1000)));
    el.rail.setAttribute("aria-valuenow", String(Math.floor(progress.elapsedMs / 1000)));
    el.rail.setAttribute("aria-valuetext", progress.valueText);
  }

  // Which keys are enabled, and Play/Pause's face, come from the confirmed
  // snapshot alone; a pending command never changes them.
  function renderControls() {
    const allowed = eligibility(snapshot);
    for (const [name, key] of Object.entries(keys)) {
      key.disabled = !allowed[name];
    }
    const face = playPauseFace(snapshot);
    keys.playPause.classList.toggle("is-playing", face.playing);
    keys.playPause.setAttribute("aria-label", face.label);
    keys.playPause.setAttribute("title", face.title);
  }

  function render() {
    const view = viewOf(snapshot, readFailure !== null);
    el.statusLed.className = `led led-${view.led}`;
    el.status.textContent = view.label;
    el.status.classList.toggle("is-playing", view.playing);
    el.carriage.classList.toggle("is-playing", view.playing);
    el.disc.classList.toggle("paused", !view.playing);
    el.visualizer.classList.toggle("paused", !view.playing);
    el.device.textContent = view.device;
    el.title.textContent = view.title;
    el.artist.textContent = view.artist;
    el.artist.classList.toggle("is-error", view.error);
    renderArtwork(view.track);
    renderProgress();
    renderControls();
    renderDevices();
    holdVolume();
    renderVolume();
  }

  function span(className) {
    const part = doc.createElement("span");
    part.className = className;
    return part;
  }

  function setOptionalAttribute(element, name, value) {
    if (value === null) {
      element.removeAttribute(name);
    } else {
      element.setAttribute(name, value);
    }
  }

  // A card for the device with `id`: an icon box, the name and meta lines,
  // an LED or a lock, and the hidden line that describes a restricted card
  // to a screen reader. Snapshot text only ever goes in as text.
  function buildCard(id, index) {
    const button = doc.createElement("button");
    button.type = "button";
    button.className = "device-card";
    const icon = span("device-icon-box");
    icon.setAttribute("aria-hidden", "true");
    const info = span("device-info");
    const name = span("device-name");
    const meta = span("device-meta");
    info.append(name, meta);
    const led = span("led led-off");
    led.setAttribute("aria-hidden", "true");
    const lock = span("device-lock");
    lock.setAttribute("aria-hidden", "true");
    lock.hidden = true;
    lock.innerHTML = LOCK_ICON;
    const description = span("device-description");
    description.id = `deviceDescription${index}`;
    description.hidden = true;
    button.append(icon, info, led, lock, description);
    button.addEventListener("click", (event) => {
      // As for the transport keys: a pointer click leaves no card focused.
      if (event.detail > 0) {
        button.blur();
      }
      tap(id);
    });
    return { id, button, icon, iconKey: null, name, meta, led, lock, description };
  }

  function updateCard(card, device) {
    const view = cardView(device, snapshot, transfer?.deviceId ?? null);
    if (card.iconKey !== view.icon) {
      card.icon.innerHTML = DEVICE_ICONS[view.icon];
      card.iconKey = view.icon;
    }
    card.name.textContent = view.name;
    card.meta.textContent = view.meta;
    card.description.textContent = view.restricted ? restrictedText(view.name) : "";
    card.led.className = `led led-${view.led}`;
    card.led.hidden = view.restricted;
    card.lock.hidden = !view.restricted;
    card.button.setAttribute("aria-pressed", String(view.pressed));
    setOptionalAttribute(card.button, "aria-disabled", view.restricted ? "true" : null);
    setOptionalAttribute(card.button, "aria-describedby", view.restricted ? card.description.id : null);
    setOptionalAttribute(card.button, "aria-busy", view.busy ? "true" : null);
    card.button.disabled = view.disabled;
  }

  // The same IDs in the same order keep their cards; any other list rebuilds
  // the grid, and the card that had focus gets it back if its ID is still
  // listed. While unreachable, the line, the badge and the list stay as last
  // shown, every card disabled.
  function renderDevices() {
    if (readFailure === null) {
      grid = gridState(snapshot);
    }
    el.deviceBadge.textContent = grid.badge;
    el.deviceState.textContent = grid.text;
    el.deviceState.hidden = grid.text === "";
    const devices = grid.kind === "cards" ? devicesOf(snapshot) : [];
    const ids = devices.map(deviceIdOf);
    let refocus;
    if (ids.length !== cards.length || ids.some((id, i) => id !== cards[i].id)) {
      const focused = cards.find((card) => card.button === doc.activeElement);
      cards = ids.map(buildCard);
      el.deviceGrid.replaceChildren(...cards.map((card) => card.button));
      refocus = focused === undefined ? undefined : cards.find((card) => card.id === focused.id);
    }
    devices.forEach((device, i) => updateCard(cards[i], device));
    refocus?.button.focus({ preventScroll: true });
  }

  // One toast at a time: a newer one replaces the text and tone and restarts
  // the timer. A red one's text stays in the drawer as the last error,
  // except a failure's `announcement`: the drawer already keeps its detail.
  function showToast(text, tone, { announcement = false } = {}) {
    if (tone === "red" && !announcement) {
      lastError = text;
      renderStatus();
    }
    toastCount += 1;
    el.toastText.textContent = text;
    el.toastLed.className = `led led-${tone}`;
    el.toast.classList.toggle("visible", true);
    env.clearTimeout(toastTimer);
    toastTimer = env.setTimeout(hideToast, TOAST_MS);
  }

  // Hides the toast, and once it has slid away empties it, so a screen
  // reader finds nothing stale in it and a later identical message is
  // announced again; a toast shown meanwhile cancels that.
  function hideToast() {
    env.clearTimeout(toastTimer);
    el.toast.classList.toggle("visible", false);
    toastTimer = env.setTimeout(() => {
      el.toastText.textContent = "";
    }, TOAST_SLIDE_OUT_MS);
  }

  // Stops the pending command's timers and clears its key's pending mark.
  function clearPending() {
    if (pending === null) {
      return;
    }
    for (const timer of pending.timers) {
      env.clearTimeout(timer);
    }
    keys[pending.key].removeAttribute("aria-busy");
    pending = null;
  }

  // The pending command didn't go through. The red toast announces it; the
  // note keeps it on screen until this console's next confirmed command.
  function fail(message) {
    const text = failureText(pending.kind, message);
    clearPending();
    el.failureNote.textContent = text;
    el.failureNote.hidden = false;
    showToast(text, "red");
  }

  // Settles the pending command against the snapshot that just arrived.
  function settle() {
    if (pending === null) {
      return;
    }
    const outcome = outcomeOf(snapshot, pending);
    switch (outcome.kind) {
      case "confirmed": {
        const text = confirmedText(pending.kind, snapshot);
        clearPending();
        el.failureNote.hidden = true;
        el.failureNote.textContent = "";
        showToast(text, "green");
        break;
      }
      case "failed":
        fail(outcome.message);
        break;
      case "rejected":
        // Spotify refused a play or pause; the state it asked for may still
        // show, so the deadline reports the refusal only if it never does.
        pending.rejection = outcome.message;
        break;
      case "superseded":
        clearPending();
        break;
      default:
        break;
    }
  }

  // Sends the command for the key `name`, which replaces any pending one; a
  // late reply to an older press is ignored.
  async function press(name) {
    const key = keys[name];
    if (key.disabled) {
      return;
    }
    const kind = name === "playPause" ? playPauseKind(snapshot, pending?.kind ?? null) : name;
    const now = env.now();
    clearPending();
    presses += 1;
    const token = presses;
    const isCurrent = () => pending?.token === token;
    pending = {
      kind,
      key: name,
      id: null,
      token,
      pressedAt: now,
      baseline: baselineOf(snapshot, now - receivedAt),
      rejection: null,
      timers: [],
    };
    key.setAttribute("aria-busy", "true");
    showToast(TRANSPORT_COPY.sending, "peach");
    pending.timers.push(
      env.setTimeout(() => {
        if (isCurrent()) {
          showToast(TRANSPORT_COPY.stillWaiting, "peach");
        }
      }, STILL_WAITING_MS),
      env.setTimeout(() => {
        if (isCurrent()) {
          fail(pending.rejection ?? TRANSPORT_COPY.unconfirmed);
        }
      }, UNCONFIRMED_MS),
    );
    const reply = await sendCommand(modeEnv, kind);
    if (!isCurrent()) {
      return;
    }
    if (reply.id === undefined) {
      fail(reply.message);
      return;
    }
    pending.id = reply.id;
    showToast(TRANSPORT_COPY.accepted, "peach");
    requestPoll();
  }

  // Stops the pending transfer's timer and renders the cards without it.
  function clearTransfer() {
    if (transfer === null) {
      return;
    }
    env.clearTimeout(transfer.timer);
    transfer = null;
    renderDevices();
  }

  function failTransfer(text) {
    clearTransfer();
    showToast(text, "red");
  }

  // Settles the pending transfer against the snapshot that just arrived.
  function settleTransfer() {
    if (transfer === null) {
      return;
    }
    const outcome = deviceOutcomeOf(snapshot, transfer);
    switch (outcome.kind) {
      case "confirmed":
        clearTransfer();
        showToast(playingOnText(outcome.name), "green");
        break;
      case "failed":
        failTransfer(switchFailedText(transfer.name, outcome.message));
        break;
      case "superseded":
        clearTransfer();
        break;
      default:
        break;
    }
  }

  // A tap on the card for the device with `id`, as the last snapshot shows
  // it. The active card and this console's pending target do nothing, and a
  // restricted card only says so. Any other sends a transfer that replaces
  // the pending one; a late reply to an older tap is ignored.
  async function tap(id) {
    const card = cards.find((candidate) => candidate.id === id);
    const device = devicesOf(snapshot).find((candidate) => deviceIdOf(candidate) === id);
    if (card === undefined || device === undefined || card.button.disabled) {
      return;
    }
    if (device.active === true || transfer?.deviceId === id) {
      return;
    }
    const name = typeof device.name === "string" ? device.name : "";
    if (device.restricted === true) {
      showToast(restrictedText(name), "mauve");
      return;
    }
    if (transfer !== null) {
      env.clearTimeout(transfer.timer);
    }
    taps += 1;
    const token = taps;
    const isCurrent = () => transfer?.token === token;
    transfer = {
      token,
      id: null,
      deviceId: id,
      name,
      timer: env.setTimeout(() => {
        if (isCurrent()) {
          failTransfer(unconfirmedText(name));
        }
      }, UNCONFIRMED_MS),
    };
    renderDevices();
    showToast(switchingText(name), "peach");
    const reply = await postCommand(modeEnv, deviceUrl(id));
    if (!isCurrent()) {
      return;
    }
    if (reply.id === undefined) {
      failTransfer(switchFailedText(name, reply.message));
      return;
    }
    transfer.id = reply.id;
    requestPoll();
  }

  // The level the Volume card shows: this console's unsettled change while
  // it has one, else the snapshot's; null while volume is unavailable.
  function shownLevel() {
    const level = availableLevel(snapshot);
    return level === null ? null : (change?.level ?? level);
  }

  // One shown level drives the card. A level above 0 that a snapshot shows
  // while no change is unsettled is the one unmute goes back to.
  function renderVolume() {
    const available = availableLevel(snapshot) !== null;
    const level = shownLevel();
    if (available && change === null && level !== 0) {
      remembered = level;
    }
    const pending = available && change !== null;
    el.volReadout.textContent = readoutText(level);
    el.volReadout.classList.toggle("is-pending", pending);
    el.volReadout.classList.toggle("is-muted", level === 0);
    el.volHousing.classList.toggle("is-disabled", !available);
    el.volHousing.style.setProperty("--volume", `${level ?? 0}%`);
    el.volFader.setAttribute("tabindex", available ? "0" : "-1");
    setOptionalAttribute(el.volFader, "aria-disabled", available ? null : "true");
    setOptionalAttribute(el.volFader, "aria-describedby", available ? null : VOLUME_HELPER_ID);
    setOptionalAttribute(el.volFader, "aria-valuenow", available ? String(level) : null);
    el.volFader.setAttribute("aria-valuetext", valueText(level));
    el.volHelper.hidden = available;
    el.btnMute.disabled = !available;
    el.btnMute.setAttribute("aria-pressed", String(level === 0));
    setOptionalAttribute(el.btnMute, "aria-busy", pending && change.action !== "volume" ? "true" : null);
  }

  // A change's latest send settles only while no drag is in progress and no
  // send is waiting; until then a later send decides.
  function settleable() {
    return change !== null && drag === null && change.sendTimer === null;
  }

  function endChange() {
    env.clearTimeout(change.sendTimer);
    env.clearTimeout(change.deadline);
    change = null;
  }

  // The change didn't go through: the card goes back to the snapshot's level
  // and a red toast says why. The transport failure note is left alone.
  function failVolume(message) {
    const text = volumeFailedText(change.action, message);
    endChange();
    renderVolume();
    showToast(text, "red");
  }

  // While volume is unavailable nothing is sent: a drag ends without a send,
  // a waiting send is dropped, and a change that sent nothing ends silently.
  // One that sent something settles as usual, and fails at once if its
  // deadline passed while it could not settle.
  function holdVolume() {
    if (change === null || availableLevel(snapshot) !== null) {
      return;
    }
    if (drag !== null) {
      endDrag();
    }
    env.clearTimeout(change.sendTimer);
    change.sendTimer = null;
    if (change.token === null) {
      endChange();
    } else if (change.overdue) {
      failVolume(TRANSPORT_COPY.unconfirmed);
    }
  }

  // Settles the change's latest send against the snapshot that just arrived.
  function settleVolume() {
    if (!settleable()) {
      return;
    }
    const outcome = volumeOutcomeOf(snapshot, change);
    switch (outcome.kind) {
      case "confirmed": {
        const { action } = change;
        endChange();
        renderVolume();
        if (action !== "volume") {
          showToast(volumeConfirmedText(outcome.level), "green");
        }
        break;
      }
      case "failed":
        failVolume(outcome.message);
        break;
      case "superseded":
        endChange();
        renderVolume();
        break;
      default:
        break;
    }
  }

  // Shows `level` at once as the change's, which starts from the snapshot's
  // level when none is unsettled.
  function setChange(action, level) {
    if (change === null) {
      change = {
        action,
        level,
        baseline: availableLevel(snapshot),
        token: null,
        id: null,
        sendTimer: null,
        deadline: null,
        overdue: false,
      };
    }
    change.action = action;
    change.level = level;
  }

  // A drag or a fader key: the level shows at once and goes 120 ms after the
  // last movement or key.
  function adjust(level) {
    setChange("volume", level);
    const current = change;
    env.clearTimeout(current.sendTimer);
    current.sendTimer = env.setTimeout(() => {
      current.sendTimer = null;
      if (change === current) {
        send();
      }
    }, SEND_DEBOUNCE_MS);
    renderVolume();
  }

  // A release or a mute: the change's level goes at once.
  function sendNow() {
    env.clearTimeout(change.sendTimer);
    change.sendTimer = null;
    renderVolume();
    send();
  }

  // Posts the change's level, which replaces this console's previous send.
  // An accepted reply always records its command ID and asks for a read; a
  // refusal or the 10 s deadline counts only while it is the latest send and
  // can settle. A reply or timer of a replaced send is ignored.
  async function send() {
    const current = change;
    sends += 1;
    const token = sends;
    current.token = token;
    current.id = null;
    current.overdue = false;
    env.clearTimeout(current.deadline);
    current.deadline = env.setTimeout(() => {
      if (change?.token !== token) {
        return;
      }
      if (settleable()) {
        failVolume(TRANSPORT_COPY.unconfirmed);
      } else {
        change.overdue = true;
      }
    }, UNCONFIRMED_MS);
    const reply = await postCommand(modeEnv, volumeUrl(current.level));
    if (change?.token !== token) {
      return;
    }
    if (reply.id !== undefined) {
      change.id = reply.id;
      requestPoll();
    } else if (settleable()) {
      failVolume(reply.message);
    }
  }

  // A primary-button press on the fader starts a drag that captures the
  // pointer; the press and each move of that pointer set the level at once.
  // Snapshots never move the fader while it lasts.
  function onPointerDown(event) {
    // No press focuses the fader, not even a touch tap's compatibility
    // mousedown, so the arrows stay with Previous and Next.
    event.preventDefault();
    if (event.button !== 0 || drag !== null || shownLevel() === null) {
      return;
    }
    el.volFader.setPointerCapture(event.pointerId);
    drag = { pointerId: event.pointerId };
    adjust(levelAt(event.clientX, el.volFader.getBoundingClientRect()));
  }

  function onPointerMove(event) {
    if (drag !== null && event.pointerId === drag.pointerId) {
      adjust(levelAt(event.clientX, el.volFader.getBoundingClientRect()));
    }
  }

  // A release, a cancel or a lost capture ends the drag and sends its last
  // level at once.
  function onPointerEnd(event) {
    if (drag !== null && event.pointerId === drag.pointerId) {
      endDrag();
      sendNow();
    }
  }

  // Releases the pointer and leaves the fader unfocused, as a pointer click
  // leaves a key, so the arrows go back to Previous and Next.
  function endDrag() {
    const { pointerId } = drag;
    drag = null;
    if (el.volFader.hasPointerCapture(pointerId)) {
      el.volFader.releasePointerCapture(pointerId);
    }
    el.volFader.blur();
  }

  // A key on the focused fader while volume is available. True for one of
  // the fader's keys: its default is prevented, so the arrows never reach
  // Previous or Next, and one that leaves the level as it is sends nothing.
  function onFaderKey(event) {
    const level = shownLevel();
    const next = level === null ? null : keyLevel(event, level);
    if (next === null) {
      return false;
    }
    event.preventDefault();
    if (next !== level) {
      adjust(next);
    }
    return true;
  }

  // Mute takes the shown level to 0, remembering it, and 0 back to the
  // remembered level, else 50, and sends it at once. False when it did
  // nothing: volume is unavailable or a drag is in progress.
  function toggleMute() {
    const level = shownLevel();
    if (level === null || drag !== null) {
      return false;
    }
    if (level !== 0) {
      remembered = level;
    }
    const target = muteTarget(level, remembered);
    setChange(target === 0 ? "mute" : "unmute", target);
    sendNow();
    return true;
  }

  // One read in this mode, which first posts /api/sync when a Sync still has
  // to; a refused or unanswered Sync reads nothing. The first failed read
  // after a snapshot, or of this mode, only retries at once: nothing shows,
  // and a waiting Sync waits for the retry. Any other failed read makes the
  // Pico unreachable, with the last snapshot kept as unreachableSnapshot()
  // freezes it, and is the read failure until a read succeeds; the first of
  // a run is also the last error, as is a snapshot that turns to an error
  // status. A snapshot's toasts come in this order: its settle toasts; its
  // own toast, the first that applies of Back online, the announcement of a
  // failure the stage begins to show, the slow-down toast and the mode's
  // started toast; a Sync's own toast, unless one of the first three
  // showed; and, only when none of these showed and this console has no
  // command or transfer pending, the announcement of a track changed
  // elsewhere. A failed read announces a failure the stage begins to show,
  // and a Sync's red toast follows. An announcement is never the last error.
  // The next read goes 2.5 s after this one settles, or longer after failed
  // reads (readDelay()), or at once when one was requested, except that no
  // read starts while the tab is hidden, and one that settles then schedules
  // none. After every await, a switch since the read began leaves everything
  // alone.
  async function poll() {
    readTimer = null;
    if (doc.hidden) {
      return;
    }
    const mine = epoch;
    reading = new AbortController();
    const { signal } = reading;
    let refusal = null;
    if (sync?.post) {
      sync.post = false;
      const answer = await postSync(modeEnv, signal);
      if (mine !== epoch) {
        return;
      }
      refusal = answer.ok ? null : answer.message;
    }
    const next = refusal === null ? await fetchSnapshot(modeEnv, signal) : null;
    if (mine !== epoch) {
      return;
    }
    reading = null;
    // What the stage showed, and from which snapshot, before this read, and
    // how many toasts had shown, so the read can tell what it changed.
    const before = viewOf(snapshot, readFailure !== null);
    const previous = snapshot;
    const shown = toastCount;
    let recovery = null;
    let failure = null;
    if (next !== null) {
      recovery = recoveryToast(readFailure !== null, snapshot, next);
      readFailures = 0;
      retried = false;
      readFailure = null;
      if (ERROR_STATUSES.includes(next.status) && snapshot?.status !== next.status) {
        lastError = `The Pico reported ${next.status}.`;
      }
      snapshot = next;
      receivedAt = env.now();
      render();
      renderStatus();
      settle();
      settleTransfer();
      settleVolume();
      const first = !connected;
      connected = true;
      failure = blockingText(before, viewOf(snapshot, false));
      // Back online and the slow-down toast never come with a failure to
      // announce, so this keeps the order above.
      if (recovery !== null) {
        showToast(recovery.text, recovery.tone);
      } else if (failure !== null) {
        showToast(failure, "red", { announcement: true });
      } else if (first) {
        showToast(MODE_COPY[mode].started.text, MODE_COPY[mode].started.tone);
      }
    } else if (refusal === null && !retried) {
      retried = true;
      if (!doc.hidden) {
        readTimer = env.setTimeout(poll, 0);
      }
      readSoon = false;
      return;
    } else if (refusal === null) {
      // The read failed; a refused Sync read nothing. The first failure of a
      // run freezes the snapshot as it showed.
      if (readFailure === null && snapshot !== null) {
        snapshot = unreachableSnapshot(snapshot, env.now() - receivedAt);
        receivedAt = env.now();
      }
      readFailures += 1;
      const detail = readFailureOf(readExchange);
      if (readFailure === null) {
        lastError = `GET /api/state failed: ${detail}.`;
      }
      readFailure = detail;
      render();
      renderStatus();
      failure = blockingText(before, viewOf(snapshot, true));
      if (failure !== null) {
        showToast(failure, "red", { announcement: true });
      }
    }
    if (sync !== null) {
      sync = null;
      if (next === null) {
        showToast(syncFailedText(refusal ?? TRANSPORT_COPY.noAnswer), "red");
      } else if (recovery === null && failure === null) {
        showToast(MODE_COPY[mode].synced, "green");
      }
    }
    if (next !== null && toastCount === shown && pending === null && transfer === null) {
      const text = nowPlayingText(previous, snapshot);
      if (text !== null) {
        showToast(text, "mauve");
      }
    }
    if (!doc.hidden) {
      readTimer = env.setTimeout(poll, readSoon ? 0 : readDelay(readFailures, POLL_DELAY_MS));
    }
    readSoon = false;
  }

  // Reads the state as soon as possible, still never two at once: a read in
  // flight is followed at once instead of 2.5 s later.
  function requestPoll() {
    if (reading !== null) {
      readSoon = true;
      return;
    }
    env.clearTimeout(readTimer);
    readTimer = env.setTimeout(poll, 0);
  }

  // ↻ Sync: a read in flight answers it, so it posts nothing; otherwise a
  // read starts at once that first posts /api/sync. A press while a Sync
  // waits does nothing more.
  function requestSync() {
    if (sync !== null) {
      return;
    }
    sync = { post: reading === null };
    if (sync.post) {
      requestPoll();
    }
  }

  // The dock's pill, the pressed mode button and the stage's Simulator tag.
  function renderMode() {
    const simulator = mode === "simulator";
    el.dockModePill.textContent = MODE_COPY[mode].pill;
    el.dockModePill.classList.toggle("live", !simulator);
    el.btnLiveMode.setAttribute("aria-pressed", String(!simulator));
    el.btnSimMode.setAttribute("aria-pressed", String(simulator));
    el.simulatorTag.hidden = !simulator;
  }

  // Switches to `next` unless it is the mode already shown. Everything of the
  // old mode ends silently: its read or Sync post, the read timer, the count
  // of failed reads and a waiting Sync; the pending command, transfer and
  // volume change with their timers, a drag without a send; the failure
  // note, the level unmute goes back to, and the toast on screen, which no
  // new one replaces and which empties as it would at the end of its time;
  // and the drawer's exchange, payload, read failure and last error. The
  // first-load state shows until the new mode, read at once, answers.
  function setMode(next) {
    if (next === mode) {
      return;
    }
    mode = next;
    epoch += 1;
    modeEnv = envFor(next);
    connected = false;
    readFailures = 0;
    retried = false;
    reading?.abort();
    reading = null;
    env.clearTimeout(readTimer);
    readTimer = null;
    readSoon = false;
    sync = null;
    clearPending();
    if (transfer !== null) {
      env.clearTimeout(transfer.timer);
      transfer = null;
    }
    if (drag !== null) {
      endDrag();
    }
    if (change !== null) {
      endChange();
    }
    remembered = null;
    el.failureNote.hidden = true;
    el.failureNote.textContent = "";
    hideToast();
    snapshot = null;
    receivedAt = 0;
    exchange = null;
    readExchange = null;
    payload = null;
    readFailure = null;
    lastError = null;
    renderMode();
    render();
    renderStatus();
    renderPayload();
    requestPoll();
  }

  // The dock opens and closes the drawer, which is inert while closed.
  function toggleDock() {
    const open = el.dockToggle.getAttribute("aria-expanded") !== "true";
    el.dockToggle.setAttribute("aria-expanded", String(open));
    el.drawer.classList.toggle("open", open);
    el.drawer.inert = !open;
  }

  // Showing the tab again reads at once, or right after the read in flight.
  function onVisibilityChange() {
    if (!doc.hidden) {
      requestPoll();
    }
  }

  // The focused fader takes its own keys first. A shortcut for a disabled
  // key, or Mute while volume is unavailable, is left to the browser, so
  // Space and the arrows still scroll the page. T always switches the theme.
  function onKeydown(event) {
    if (doc.activeElement === el.volFader && onFaderKey(event)) {
      return;
    }
    const name = shortcutFor(event, doc.activeElement);
    if (name === "theme") {
      event.preventDefault();
      toggleTheme();
      return;
    }
    if (name === "mute") {
      if (toggleMute()) {
        event.preventDefault();
      }
      return;
    }
    if (name === null || keys[name].disabled) {
      return;
    }
    event.preventDefault();
    press(name);
  }

  return {
    start() {
      // The stored theme, before anything renders and without a toast.
      theme = loadTheme(env.storage ?? null);
      renderTheme();
      for (const [name, key] of Object.entries(keys)) {
        key.addEventListener("click", (event) => {
          // A pointer click (detail > 0) may focus the key, which would then
          // keep Space for itself; a keyboard click (detail 0) keeps focus.
          if (event.detail > 0) {
            key.blur();
          }
          press(name);
        });
      }
      el.btnMute.addEventListener("click", (event) => {
        // As for the transport keys.
        if (event.detail > 0) {
          el.btnMute.blur();
        }
        toggleMute();
      });
      el.volFader.addEventListener("pointerdown", onPointerDown);
      el.volFader.addEventListener("pointermove", onPointerMove);
      for (const type of ["pointerup", "pointercancel", "lostpointercapture"]) {
        el.volFader.addEventListener(type, onPointerEnd);
      }
      for (const [button, action] of [
        [el.btnTheme, toggleTheme],
        [el.dockToggle, toggleDock],
        [el.btnLiveMode, () => setMode("live")],
        [el.btnSimMode, () => setMode("simulator")],
        [el.btnSync, requestSync],
      ]) {
        button.addEventListener("click", (event) => {
          // As for the transport keys.
          if (event.detail > 0) {
            button.blur();
          }
          action();
        });
      }
      doc.addEventListener("keydown", onKeydown);
      doc.addEventListener("visibilitychange", onVisibilityChange);
      renderMode();
      render();
      renderStatus();
      renderPayload();
      env.setInterval(tick, TICK_MS);
      return poll();
    },
    poll,
    tick,
  };
}

// This browser's localStorage, or null where reading it throws, as it can
// when the browser blocks storage.
function browserStorage() {
  try {
    return window.localStorage;
  } catch {
    return null;
  }
}

if (typeof window !== "undefined" && typeof document !== "undefined") {
  createConsole(document, {
    fetch: (url, options) => window.fetch(url, options),
    setTimeout: (callback, ms) => window.setTimeout(callback, ms),
    clearTimeout: (id) => window.clearTimeout(id),
    setInterval: (callback, ms) => window.setInterval(callback, ms),
    now: () => window.performance.now(),
    storage: browserStorage(),
    sampleArtwork: (url) => sampleArtwork(document, url),
  }).start();
}
