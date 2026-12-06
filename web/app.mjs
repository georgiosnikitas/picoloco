// The PicoLoco console: polls GET /api/state, renders the stage, the
// progress card, the transport keys and the Devices card, and advances
// progress locally every second. A press sends one command and stays pending
// until a later snapshot confirms the change, reports a failure, or 10 s
// pass; a tap on a device card sends a transfer that stays pending until a
// later snapshot shows that device active, reports a failure, or 10 s pass.
// Everything it loads comes from the Pico, except track artwork.

import { DEFAULT_AMBIENT_RGB, coverDataUri, designFor } from "./cover.mjs";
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
import { progressView } from "./progress.mjs";
import { viewOf } from "./snapshot.mjs";
import {
  STILL_WAITING_MS,
  TRANSPORT_COPY,
  UNCONFIRMED_MS,
  baselineOf,
  confirmedText,
  eligibility,
  failureText,
  outcomeOf,
  playPauseFace,
  playPauseKind,
  postCommand,
  sendCommand,
  shortcutFor,
} from "./transport.mjs";

export const STATE_URL = "/api/state";
// The next poll goes this long after the previous one settles, so polls
// never overlap (EXPERIENCE.md, polling).
export const POLL_DELAY_MS = 2500;
export const FETCH_TIMEOUT_MS = 5000;
export const TICK_MS = 1000;
// A toast stays up this long unless a newer one replaces it.
export const TOAST_MS = 2100;

const HTTPS = "https://";

// One read of the state: the v1 snapshot, or null for a failed fetch, no
// answer within 5 s, a status other than 200, a body that is not JSON or a
// `v` other than 1. `env` supplies fetch and the timers.
export async function fetchSnapshot(env) {
  const controller = new AbortController();
  const timer = env.setTimeout(() => controller.abort(), FETCH_TIMEOUT_MS);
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
  }
}

// Wires the console to `doc`. `env` supplies fetch, setTimeout, clearTimeout,
// setInterval and now() in milliseconds, so tests can drive it.
export function createConsole(doc, env) {
  const byId = (id) => doc.getElementById(id);
  const el = {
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
    deviceBadge: byId("deviceCountBadge"),
    deviceGrid: byId("deviceGrid"),
    deviceState: byId("deviceState"),
    toast: byId("hwToast"),
    toastLed: byId("toastLed"),
    toastText: byId("toastText"),
  };
  const keys = { prev: byId("btnPrev"), playPause: byId("btnPlayPause"), next: byId("btnNext") };
  // The last snapshot that arrived, and when; until then, null.
  let snapshot = null;
  let receivedAt = 0;
  let artworkKey = null;
  // Reads never overlap: each one schedules the next once it settles.
  let reading = false;
  let readTimer = null;
  let readSoon = false;
  let toastTimer = null;
  // This console's one pending transport command, or null.
  let pending = null;
  let presses = 0;
  // The device cards in grid order, each with its device's ID and its parts.
  let cards = [];
  // This console's one pending transfer, or null.
  let transfer = null;
  let taps = 0;

  function setAmbient(rgb) {
    doc.documentElement.style.setProperty("--ambient-rgb", rgb);
  }

  function showCover(src, onError) {
    for (const image of [el.cover, el.label]) {
      image.onerror = onError
        ? () => {
            image.onerror = null;
            onError();
          }
        : null;
      image.src = src;
    }
  }

  // Real artwork when the snapshot has an https:// cover that loads;
  // otherwise the track's generated cover, which also tints the stage. Real
  // artwork is keyed by its URL and the track's design, so a track that shares
  // a cover URL that failed still falls back to its own design.
  function renderArtwork(track) {
    const design = designFor(track);
    const cover = track?.cover_url;
    const url = typeof cover === "string" && cover.startsWith(HTTPS) ? cover : "";
    const key = url !== "" ? `${url}\u0000${design.name}` : `generated:${design.name}`;
    if (key === artworkKey) {
      return;
    }
    artworkKey = key;
    const useGenerated = () => {
      if (artworkKey === key) {
        showCover(coverDataUri(design));
        setAmbient(design.accentRgb);
      }
    };
    if (url === "") {
      useGenerated();
      return;
    }
    setAmbient(DEFAULT_AMBIENT_RGB);
    showCover(url, useGenerated);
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
    const view = viewOf(snapshot);
    el.status.textContent = view.label;
    el.status.classList.toggle("is-playing", view.playing);
    el.carriage.classList.toggle("is-playing", view.playing);
    el.disc.classList.toggle("paused", !view.playing);
    el.visualizer.classList.toggle("paused", !view.playing);
    el.device.textContent = view.device;
    el.title.textContent = view.title;
    el.artist.textContent = view.artist;
    renderArtwork(view.track);
    renderProgress();
    renderControls();
    renderDevices();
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
  // and an LED or a lock. Snapshot text only ever goes in as text.
  function buildCard(id, index) {
    const button = doc.createElement("button");
    button.type = "button";
    button.className = "device-card";
    const icon = span("device-icon-box");
    icon.setAttribute("aria-hidden", "true");
    const info = span("device-info");
    const name = span("device-name");
    const meta = span("device-meta");
    meta.id = `deviceMeta${index}`;
    info.append(name, meta);
    const led = span("led led-off");
    led.setAttribute("aria-hidden", "true");
    const lock = span("device-lock");
    lock.setAttribute("aria-hidden", "true");
    lock.hidden = true;
    lock.innerHTML = LOCK_ICON;
    button.append(icon, info, led, lock);
    button.addEventListener("click", (event) => {
      // As for the transport keys: a pointer click leaves no card focused.
      if (event.detail > 0) {
        button.blur();
      }
      tap(id);
    });
    return { id, button, icon, iconKey: null, name, meta, led, lock };
  }

  function updateCard(card, device) {
    const view = cardView(device, snapshot, transfer?.deviceId ?? null);
    if (card.iconKey !== view.icon) {
      card.icon.innerHTML = DEVICE_ICONS[view.icon];
      card.iconKey = view.icon;
    }
    card.name.textContent = view.name;
    card.meta.textContent = view.meta;
    card.led.className = `led led-${view.led}`;
    card.led.hidden = view.restricted;
    card.lock.hidden = !view.restricted;
    card.button.setAttribute("aria-pressed", String(view.pressed));
    setOptionalAttribute(card.button, "aria-disabled", view.restricted ? "true" : null);
    setOptionalAttribute(card.button, "aria-describedby", view.restricted ? card.meta.id : null);
    setOptionalAttribute(card.button, "aria-busy", view.busy ? "true" : null);
    card.button.disabled = view.disabled;
  }

  // The same IDs in the same order keep their cards; any other list rebuilds
  // the grid, and the card that had focus gets it back if its ID is still
  // listed.
  function renderDevices() {
    const state = gridState(snapshot);
    el.deviceBadge.textContent = state.badge;
    el.deviceState.textContent = state.text;
    el.deviceState.hidden = state.kind === "cards";
    const devices = state.kind === "cards" ? devicesOf(snapshot) : [];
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
  // the timer.
  function showToast(text, tone) {
    el.toastText.textContent = text;
    el.toastLed.className = `led led-${tone}`;
    el.toast.classList.toggle("visible", true);
    env.clearTimeout(toastTimer);
    toastTimer = env.setTimeout(() => el.toast.classList.toggle("visible", false), TOAST_MS);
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
    const kind = name === "playPause" ? playPauseKind(snapshot) : name;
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
          fail(TRANSPORT_COPY.unconfirmed);
        }
      }, UNCONFIRMED_MS),
    );
    const reply = await sendCommand(env, kind);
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
    const reply = await postCommand(env, deviceUrl(id));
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

  // A failed read keeps the last render; either way the next read goes
  // 2.5 s after this one settles, or at once when one was requested.
  async function poll() {
    readTimer = null;
    reading = true;
    const next = await fetchSnapshot(env);
    reading = false;
    if (next !== null) {
      snapshot = next;
      receivedAt = env.now();
      render();
      settle();
      settleTransfer();
    }
    readTimer = env.setTimeout(poll, readSoon ? 0 : POLL_DELAY_MS);
    readSoon = false;
  }

  // Reads the state as soon as possible, still never two at once: a read in
  // flight is followed at once instead of 2.5 s later.
  function requestPoll() {
    if (reading) {
      readSoon = true;
      return;
    }
    env.clearTimeout(readTimer);
    readTimer = env.setTimeout(poll, 0);
  }

  // A shortcut for a disabled key is left to the browser, so Space and the
  // arrows still scroll the page.
  function onKeydown(event) {
    const name = shortcutFor(event, doc.activeElement);
    if (name === null || keys[name].disabled) {
      return;
    }
    event.preventDefault();
    press(name);
  }

  return {
    start() {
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
      doc.addEventListener("keydown", onKeydown);
      render();
      env.setInterval(renderProgress, TICK_MS);
      return poll();
    },
    poll,
    tick: renderProgress,
  };
}

if (typeof window !== "undefined" && typeof document !== "undefined") {
  createConsole(document, {
    fetch: (url, options) => window.fetch(url, options),
    setTimeout: (callback, ms) => window.setTimeout(callback, ms),
    clearTimeout: (id) => window.clearTimeout(id),
    setInterval: (callback, ms) => window.setInterval(callback, ms),
    now: () => window.performance.now(),
  }).start();
}
