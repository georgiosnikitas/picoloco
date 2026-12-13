// The console's browser rows (stories 1.6 to 1.14), run by ctest as
// `web_console` with `node --test`. The console runs against a small fake
// DOM, fake timers and a fake fetch, so no browser is needed.

import assert from "node:assert/strict";
import { spawnSync } from "node:child_process";
import { mkdirSync, readFileSync, readdirSync, rmSync } from "node:fs";
import path from "node:path";
import { fileURLToPath, pathToFileURL } from "node:url";
import test from "node:test";
import vm from "node:vm";

import { SAMPLE_SIZE, ambientOf, backdropImage, sampleArtwork } from "../../web/ambient.mjs";
import {
  FETCH_TIMEOUT_MS,
  POLL_DELAY_MS,
  STATE_URL,
  TICK_MS,
  TOAST_MS,
  TOAST_SLIDE_OUT_MS,
  createConsole,
  fetchSnapshot,
} from "../../web/app.mjs";
import { DESIGNS, PALETTES, accentRgb, coverDataUri, coverKey, coverSvg, designFor, fnv1a32 } from "../../web/cover.mjs";
import {
  DIAG_COPY,
  ERROR_STATUSES,
  PHRASES,
  bannerOf,
  jsonTokens,
  pillOf,
  readFailureOf,
  retryLeft,
  routeText,
} from "../../web/diagnostics.mjs";
import {
  DEVICE_COPY,
  DEVICE_ICONS,
  LOCK_ICON,
  canSelect,
  cardView,
  countText,
  deviceIcon,
  deviceOutcomeOf,
  deviceUrl,
  gridState,
  playingOnText,
  restrictedText,
  switchFailedText,
  switchingText,
  unconfirmedText,
} from "../../web/devices.mjs";
import { elapsedMs, formatClock, progressView, spokenClock } from "../../web/progress.mjs";
import { SYNC_URL, postSync } from "../../web/modes.mjs";
import {
  RECOVERY_COPY,
  RETRY_MAX_MS,
  UNREACHABLE,
  readDelay,
  recoveryToast,
  slowDownText,
  unreachableSnapshot,
} from "../../web/recovery.mjs";
import { createSimulator } from "../../web/simulator.mjs";
import { COPY, activeDevice, blockingText, restrictedText as stageRestrictedText, viewOf } from "../../web/snapshot.mjs";
import { THEME_STORAGE_KEY, loadTheme, otherTheme, saveTheme, themeLabel, themeOf } from "../../web/theme.mjs";
import {
  COMMAND_TIMEOUT_MS,
  RESTART_MARGIN_MS,
  STILL_WAITING_MS,
  UNCONFIRMED_MS,
  baselineOf,
  commandUrl,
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
  showsChange,
  trackKey,
} from "../../web/transport.mjs";
import {
  SEND_DEBOUNCE_MS,
  UNMUTE_DEFAULT,
  VOLUME_COPY,
  VOLUME_STEP,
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
} from "../../web/volume.mjs";

const WEB_DIR = new URL("../../web/", import.meta.url);

const ELEMENT_IDS = [
  "ambientBackdrop",
  "statusLed",
  "btnThemeToggle",
  "playbackStatusLabel",
  "activeDeviceLabel",
  "vinylCarriage",
  "vinylDisc",
  "visualizerStrip",
  "albumCoverImage",
  "vinylLabelImage",
  "trackTitle",
  "trackArtist",
  "progressRail",
  "progressFill",
  "timeElapsed",
  "timeTotal",
  "btnPrev",
  "btnPlayPause",
  "btnNext",
  "failureNote",
  "volReadout",
  "btnMute",
  "volHousing",
  "volFader",
  "volHelper",
  "deviceCountBadge",
  "deviceGrid",
  "deviceState",
  "hwToast",
  "toastLed",
  "toastText",
  "simulatorTag",
  "sysDockToggleBtn",
  "dockModePill",
  "telemetryDrawer",
  "btnLiveMode",
  "btnSimMode",
  "btnSyncState",
  "dockStatusPill",
  "apiStatusBanner",
  "bannerText",
  "bannerLastError",
  "lastRouteTag",
  "jsonPayloadInspector",
];
const KEY_IDS = ["btnPrev", "btnPlayPause", "btnNext"];
const DRAWER_BUTTON_IDS = ["sysDockToggleBtn", "btnLiveMode", "btnSimMode", "btnSyncState"];
const BUTTON_IDS = ["btnThemeToggle", ...KEY_IDS, "btnMute", ...DRAWER_BUTTON_IDS];

class FakeElement {
  constructor(classes = [], tagName = "DIV") {
    this.tagName = tagName;
    this.id = "";
    this.type = "";
    this.textContent = "";
    this.innerHTML = "";
    this.className = "";
    this.disabled = false;
    this.hidden = false;
    this.inert = false;
    this.isContentEditable = false;
    this.children = [];
    this.parentElement = null;
    this.listeners = new Map();
    this.classes = new Set(classes);
    this.classList = {
      toggle: (name, force) => {
        const on = force === undefined ? !this.classes.has(name) : Boolean(force);
        if (on) {
          this.classes.add(name);
        } else {
          this.classes.delete(name);
        }
        return on;
      },
      contains: (name) => this.classes.has(name),
    };
    this.attributes = new Map();
    this.properties = new Map();
    this.style = { width: "", setProperty: (name, value) => this.properties.set(name, value) };
    this.src = undefined;
    this.onerror = null;
    this.ownerDocument = null;
    // The box getBoundingClientRect() answers, which a test may set.
    this.rect = { left: 0, top: 0, width: 0, height: 0, right: 0, bottom: 0 };
    // The pointers this element has captured, and every capture and release.
    this.captures = new Set();
    this.captureLog = [];
  }

  getBoundingClientRect() {
    return { ...this.rect };
  }

  setPointerCapture(pointerId) {
    this.captures.add(pointerId);
    this.captureLog.push(["set", pointerId]);
  }

  // As in a browser, a released capture fires lostpointercapture; this one
  // fires it before returning.
  releasePointerCapture(pointerId) {
    if (this.captures.delete(pointerId)) {
      this.captureLog.push(["release", pointerId]);
      this.dispatch("lostpointercapture", { type: "lostpointercapture", pointerId });
    }
  }

  hasPointerCapture(pointerId) {
    return this.captures.has(pointerId);
  }

  setAttribute(name, value) {
    this.attributes.set(name, String(value));
  }

  getAttribute(name) {
    return this.attributes.get(name) ?? null;
  }

  removeAttribute(name) {
    this.attributes.delete(name);
  }

  hasAttribute(name) {
    return this.attributes.has(name);
  }

  append(...nodes) {
    for (const node of nodes) {
      node.parentElement = this;
      this.children.push(node);
    }
  }

  // As in a browser, focus inside a removed child goes back to the body.
  replaceChildren(...nodes) {
    const doc = this.ownerDocument;
    for (const child of this.children) {
      if (doc && child.contains(doc.activeElement)) {
        doc.activeElement = doc.body;
      }
      child.parentElement = null;
    }
    this.children = [];
    this.append(...nodes);
  }

  contains(node) {
    for (let current = node; current; current = current.parentElement) {
      if (current === this) {
        return true;
      }
    }
    return false;
  }

  // The element itself and every descendant, depth first.
  *walk() {
    yield this;
    for (const child of this.children) {
      yield* child.walk();
    }
  }

  addEventListener(type, listener) {
    this.listeners.set(type, [...(this.listeners.get(type) ?? []), listener]);
  }

  dispatch(type, event) {
    for (const listener of this.listeners.get(type) ?? []) {
      listener(event);
    }
  }

  // Focus moves as in a browser; blur() hands it back to the body.
  focus() {
    if (this.ownerDocument) {
      this.ownerDocument.activeElement = this;
    }
  }

  blur() {
    if (this.ownerDocument?.activeElement === this) {
      this.ownerDocument.activeElement = this.ownerDocument.body;
    }
  }

  // As in a browser, a disabled button gets no click. `detail` is the click
  // count: 1 or more from a pointer, 0 when the keyboard activated the key.
  click(detail = 0) {
    if (!this.disabled) {
      this.dispatch("click", { type: "click", detail });
    }
  }
}

function fakeDocument() {
  const elements = new Map(
    ELEMENT_IDS.map((id) => [id, new FakeElement([], BUTTON_IDS.includes(id) ? "BUTTON" : "DIV")]),
  );
  // As in index.html before the console runs.
  elements.get("ambientBackdrop").setAttribute("aria-hidden", "true");
  elements.get("statusLed").className = "led led-peach";
  elements.get("statusLed").setAttribute("aria-hidden", "true");
  const pill = elements.get("btnThemeToggle");
  for (const [name, value] of [
    ["aria-pressed", "false"],
    ["aria-label", "Theme: Macchiato"],
    ["title", "Switch theme (T)"],
    ["aria-keyshortcuts", "T"],
  ]) {
    pill.setAttribute(name, value);
  }
  elements.get("vinylDisc").classes.add("paused");
  elements.get("visualizerStrip").classes.add("paused");
  for (const id of KEY_IDS) {
    elements.get(id).disabled = true;
  }
  elements.get("failureNote").hidden = true;
  elements.get("deviceState").textContent = "Looking for devices…";
  elements.get("volReadout").textContent = "—";
  elements.get("volReadout").setAttribute("aria-hidden", "true");
  const mute = elements.get("btnMute");
  mute.disabled = true;
  for (const [name, value] of [["aria-label", "Mute"], ["aria-pressed", "false"], ["title", "Mute (M)"], ["aria-keyshortcuts", "M"]]) {
    mute.setAttribute(name, value);
  }
  elements.get("volHousing").classes.add("is-disabled");
  const fader = elements.get("volFader");
  for (const [name, value] of [
    ["role", "slider"],
    ["tabindex", "-1"],
    ["aria-label", "Volume level"],
    ["aria-valuemin", "0"],
    ["aria-valuemax", "100"],
    ["aria-valuetext", "Not available"],
    ["aria-disabled", "true"],
    ["aria-describedby", "volHelper"],
  ]) {
    fader.setAttribute(name, value);
  }
  elements.get("volHelper").id = "volHelper";
  elements.get("volHelper").textContent = "Volume not available on this device.";
  elements.get("simulatorTag").hidden = true;
  elements.get("simulatorTag").textContent = "Simulator";
  const dock = elements.get("sysDockToggleBtn");
  dock.setAttribute("aria-expanded", "false");
  dock.setAttribute("aria-controls", "telemetryDrawer");
  elements.get("dockModePill").classes.add("live");
  elements.get("dockModePill").textContent = "Live";
  elements.get("telemetryDrawer").inert = true;
  elements.get("btnLiveMode").setAttribute("aria-pressed", "true");
  elements.get("btnSimMode").setAttribute("aria-pressed", "false");
  elements.get("dockStatusPill").textContent = "Connecting…";
  elements.get("dockStatusPill").setAttribute("aria-hidden", "true");
  elements.get("apiStatusBanner").classes.add("warn");
  elements.get("bannerText").textContent = "Connecting to picoloco.local…";
  elements.get("bannerLastError").hidden = true;
  elements.get("lastRouteTag").textContent = "No reply yet";
  elements.get("jsonPayloadInspector").setAttribute("tabindex", "0");
  const root = new FakeElement([], "HTML");
  const body = new FakeElement([], "BODY");
  const doc = {
    documentElement: root,
    body,
    activeElement: body,
    hidden: false,
    getElementById: (id) => elements.get(id) ?? null,
    createElement: (tag) => {
      const element = new FakeElement([], tag.toUpperCase());
      element.ownerDocument = doc;
      return element;
    },
    addEventListener: (type, listener) => root.addEventListener(type, listener),
    el: Object.fromEntries(elements),
    // Dispatches a keydown at the document and returns the event, to check
    // whether its default was prevented.
    keydown(init) {
      const event = { key: "", code: "", ctrlKey: false, metaKey: false, altKey: false, repeat: false, ...init };
      event.defaultPrevented = false;
      event.preventDefault = () => {
        event.defaultPrevented = true;
      };
      root.dispatch("keydown", event);
      return event;
    },
    // Hides or shows the page, as switching tabs does, and tells the console.
    setHidden(hidden) {
      doc.hidden = hidden;
      root.dispatch("visibilitychange", { type: "visibilitychange" });
    },
  };
  for (const element of [...elements.values(), root, body]) {
    element.ownerDocument = doc;
  }
  return doc;
}

// A Storage over `entries` that records every write.
function fakeStorage(entries = {}) {
  const items = new Map(Object.entries(entries));
  return {
    items,
    getItem: (key) => (items.has(key) ? items.get(key) : null),
    setItem: (key, value) => items.set(key, String(value)),
  };
}

// A Storage that throws on every read and write, as a blocked one does.
function throwingStorage() {
  return {
    getItem() {
      throw new Error("SecurityError: storage is blocked");
    },
    setItem() {
      throw new Error("QuotaExceededError: storage is full");
    },
  };
}

// Timers that run only when a test fires them, and a fetch that answers each
// URL with its own queued behaviours in order. `replies` is the queue for
// reads of the state. `storage` is an empty fake Storage, and each call of
// sampleArtwork(url) adds { url, resolve } to `samples`, for the test to
// settle.
function fakeEnv() {
  const queues = new Map();
  const env = {
    nowMs: 0,
    timeouts: [],
    intervals: [],
    replies: [],
    requests: [],
    storage: fakeStorage(),
    samples: [],
    sampleArtwork(url) {
      return new Promise((resolve) => env.samples.push({ url, resolve }));
    },
    repliesTo(url) {
      if (!queues.has(url)) {
        queues.set(url, []);
      }
      return queues.get(url);
    },
    fetch(url, options) {
      env.requests.push({ url, options });
      const reply = env.repliesTo(url).shift();
      assert.ok(reply, `an unexpected fetch of ${url}`);
      return reply(options);
    },
    setTimeout(callback, ms) {
      const timer = { callback, ms, cleared: false };
      env.timeouts.push(timer);
      return timer;
    },
    clearTimeout(timer) {
      if (timer) {
        timer.cleared = true;
      }
    },
    setInterval(callback, ms) {
      env.intervals.push({ callback, ms });
      return env.intervals.length;
    },
    now: () => env.nowMs,
  };
  queues.set(STATE_URL, env.replies);
  return env;
}

const answers = (body) => () => Promise.resolve({ status: 200, json: () => Promise.resolve(body) });
const failsWith = (status) => () => Promise.resolve({ status, json: () => Promise.resolve(snapshot()) });
const rejects = () => () => Promise.reject(new TypeError("Failed to fetch"));
const notJson = () => () =>
  Promise.resolve({ status: 200, json: () => Promise.reject(new SyntaxError("Unexpected token")) });
const hangs = () => (options) =>
  new Promise((_, reject) => {
    options.signal.addEventListener("abort", () => reject(new DOMException("aborted", "AbortError")));
  });

function snapshot(overrides = {}) {
  return {
    v: 1,
    status: "playing",
    seq: 1,
    age_ms: 0,
    retry_after_s: 0,
    track: {
      title: "Placeholder Track",
      artist: "Placeholder Artist One, Placeholder Artist Two",
      cover_url: "",
      duration_ms: 713000,
    },
    progress_ms: 168000,
    active_device_id: "device-1",
    volume: { supported: true, percent: 59 },
    devices: [
      { id: "device-1", name: "Placeholder Speaker", type: "Speaker", active: true, restricted: false, supports_volume: true },
    ],
    commands: { transport: null, volume: null, device: null },
    ...overrides,
  };
}

const IDLE = snapshot({
  status: "idle",
  track: null,
  progress_ms: 0,
  active_device_id: null,
  volume: { supported: false, percent: null },
  devices: [],
});

function pendingPolls(env) {
  return env.timeouts.filter((timer) => !timer.cleared && timer.ms === POLL_DELAY_MS);
}

// Fires the one scheduled poll and waits for it to settle.
async function nextPoll(env) {
  const polls = pendingPolls(env);
  assert.equal(polls.length, 1, "exactly one poll is scheduled");
  polls[0].cleared = true;
  await polls[0].callback();
}

// The reads scheduled and not yet started, whatever their delay: the
// console schedules each read as its own poll().
function pendingReads(env) {
  return env.timeouts.filter((timer) => !timer.cleared && timer.callback.name === "poll");
}

// Fires the one scheduled read, whatever its delay, waits for it to settle,
// and returns how long it was scheduled to wait.
async function nextRead(env) {
  const reads = pendingReads(env);
  assert.equal(reads.length, 1, "exactly one read is scheduled");
  reads[0].cleared = true;
  await reads[0].callback();
  return reads[0].ms;
}

// Fires the read that the first failed read of a run scheduled at once, and
// waits for it to settle.
async function retry(env) {
  assert.equal(await nextRead(env), 0, "the first failed read of a run is retried at once");
}

// A started console whose first read answers with `first`, and whose
// storage is `storage`. The toast that first snapshot brings is dismissed, so
// a test sees only the ones after it.
async function started(first = snapshot(), { at = 0, storage } = {}) {
  const doc = fakeDocument();
  const env = fakeEnv();
  env.nowMs = at;
  if (storage !== undefined) {
    env.storage = storage;
  }
  const app = createConsole(doc, env);
  env.replies.push(answers(first));
  await app.start();
  dismissToast(doc.el);
  return { doc, el: doc.el, env };
}

// Puts the toast back as it was before the console showed any.
function dismissToast(el) {
  el.toastText.textContent = "";
  el.toastLed.className = "";
  el.hwToast.classes.delete("visible");
}

// Each text written to the toast from now on, in order; emptying it adds
// none. Of several written in one turn, a screen reader hears only the last.
function toastsShown(el) {
  const shown = [];
  let text = el.toastText.textContent;
  Object.defineProperty(el.toastText, "textContent", {
    configurable: true,
    get: () => text,
    set: (value) => {
      text = value;
      if (value !== "") {
        shown.push(value);
      }
    },
  });
  return shown;
}

function shows(el) {
  return {
    label: el.playbackStatusLabel.textContent,
    playing: el.playbackStatusLabel.classes.has("is-playing"),
    vinylOut: el.vinylCarriage.classes.has("is-playing"),
    spinning: !el.vinylDisc.classes.has("paused"),
    moving: !el.visualizerStrip.classes.has("paused"),
    title: el.trackTitle.textContent,
    artist: el.trackArtist.textContent,
    device: el.activeDeviceLabel.textContent,
  };
}

// --- Render -----------------------------------------------------------------

test("before the first response the stage says Connecting… and stays paused", () => {
  const doc = fakeDocument();
  const env = fakeEnv();
  env.replies.push(hangs());
  createConsole(doc, env).start();
  assert.deepEqual(shows(doc.el), {
    label: "Paused",
    playing: false,
    vinylOut: false,
    spinning: false,
    moving: false,
    title: "Connecting…",
    artist: "picoloco.local",
    device: "No Active Device",
  });
  assert.equal(env.requests[0].url, STATE_URL);
  assert.equal(env.requests[0].options.cache, "no-store");
});

test("playing shows Now Playing with the vinyl out and spinning and the visualizer moving", async () => {
  const { el } = await started();
  assert.deepEqual(shows(el), {
    label: "Now Playing",
    playing: true,
    vinylOut: true,
    spinning: true,
    moving: true,
    title: "Placeholder Track",
    artist: "Placeholder Artist One, Placeholder Artist Two",
    device: "Placeholder Speaker",
  });
});

test("every other status shows Paused with the vinyl tucked in and the visualizer frozen", async () => {
  for (const status of ["paused", "idle", "starting", "auth_expired", "unprovisioned", "offline", "rate_limited"]) {
    const { el } = await started(snapshot({ status }));
    const view = shows(el);
    assert.equal(view.label, "Paused", status);
    assert.equal(view.playing || view.vinylOut || view.spinning || view.moving, false, status);
  }
});

test("a paused track keeps its title and artist", async () => {
  const { el } = await started(snapshot({ status: "paused" }));
  assert.equal(el.trackTitle.textContent, "Placeholder Track");
  assert.equal(el.trackArtist.textContent, "Placeholder Artist One, Placeholder Artist Two");
});

test("status copy follows the state patterns", () => {
  assert.deepEqual([viewOf(null).title, viewOf(null).artist], ["Connecting…", "picoloco.local"]);
  const lines = (overrides) => {
    const view = viewOf(snapshot(overrides));
    return [view.title, view.artist];
  };
  assert.deepEqual(lines({ status: "starting", track: null }), ["Connecting…", "picoloco.local"]);
  assert.deepEqual(lines({ status: "idle", track: null }), ["Spotify Idle", "Pick a speaker below to start."]);
  assert.deepEqual(lines({ status: "auth_expired", track: null }), [
    "Spotify needs re-authorizing",
    "George has to update the Pico.",
  ]);
  assert.deepEqual(lines({ status: "unprovisioned", track: null }), [
    "Spotify needs re-authorizing",
    "George has to update the Pico.",
  ]);
  // Playing something that is not a track, such as an episode.
  assert.deepEqual(lines({ status: "playing", track: null }), ["—", ""]);
  assert.deepEqual(lines({ status: "paused", track: null }), ["—", ""]);
  assert.deepEqual(COPY.noTrack, { title: "—", artist: "" });
  for (const status of ["offline", "spotify_unavailable"]) {
    assert.deepEqual(lines({ status }), ["Spotify isn't responding", "Retrying…"], status);
  }
  assert.deepEqual(lines({ status: "no_active_device", track: null }), [
    "Spotify Idle",
    "No speaker is active — pick one below.",
  ]);
  // The track's lines while rate limited, as for any other status.
  assert.deepEqual(lines({ status: "rate_limited" }), ["Placeholder Track", "Placeholder Artist One, Placeholder Artist Two"]);
  assert.deepEqual(lines({ status: "unknown" }), ["Placeholder Track", "Placeholder Artist One, Placeholder Artist Two"]);
});

test("the stage's lines name a failure in red, and a restricted active device", () => {
  const view = (overrides, unreachable) => {
    const { title, artist, error, playing, label } = viewOf(overrides === null ? null : snapshot(overrides), unreachable);
    return { title, artist, error, playing, label };
  };
  const paused = { playing: false, label: "Paused" };
  // Unreachable, whatever the snapshot said, and before any.
  for (const overrides of [null, {}, { status: "auth_expired" }]) {
    assert.deepEqual(view(overrides, true), {
      title: "Can't reach picoloco",
      artist: "Check the Wi-Fi. Retrying…",
      error: true,
      ...paused,
    });
  }
  for (const status of ["offline", "spotify_unavailable"]) {
    assert.deepEqual(view({ status }), { title: "Spotify isn't responding", artist: "Retrying…", error: true, ...paused }, status);
  }
  for (const status of ["unprovisioned", "auth_expired"]) {
    assert.deepEqual(
      view({ status, track: null }),
      { title: "Spotify needs re-authorizing", artist: "George has to update the Pico.", error: true, ...paused },
      status,
    );
  }
  for (const status of ["starting", "idle", "no_active_device", "paused", "rate_limited"]) {
    assert.equal(view({ status }).error, false, status);
  }
  assert.deepEqual(view({}), {
    title: "Placeholder Track",
    artist: "Placeholder Artist One, Placeholder Artist Two",
    error: false,
    playing: true,
    label: "Now Playing",
  });

  // A restricted active device takes the artist line, keeping the title, in
  // the four statuses that can show one.
  const kitchen = { id: "k", name: "Kitchen", type: "Speaker", active: true, restricted: true, supports_volume: false };
  const restricted = (status, track = snapshot().track) => {
    const { title, artist, error } = viewOf(snapshot({ status, track, devices: [kitchen] }));
    return [title, artist, error];
  };
  for (const status of ["playing", "paused", "rate_limited"]) {
    assert.deepEqual(restricted(status), ["Placeholder Track", "Kitchen can't be controlled from here.", false], status);
  }
  assert.deepEqual(restricted("idle", null), ["Spotify Idle", "Kitchen can't be controlled from here.", false]);
  assert.deepEqual(restricted("playing", null), ["—", "Kitchen can't be controlled from here.", false]);
  assert.deepEqual(restricted("offline"), ["Spotify isn't responding", "Retrying…", true]);
  assert.deepEqual(restricted("no_active_device", null), ["Spotify Idle", "No speaker is active — pick one below.", false]);
  // An inactive restricted device changes nothing.
  const speaker = snapshot().devices[0];
  assert.equal(
    viewOf(snapshot({ devices: [speaker, { ...kitchen, active: false }] })).artist,
    "Placeholder Artist One, Placeholder Artist Two",
  );
  assert.equal(stageRestrictedText, restrictedText, "the Devices card says the same");
});

test("idle clears the track, the pill and the progress", async () => {
  const { el, env } = await started();
  env.replies.push(answers(IDLE));
  await nextPoll(env);
  assert.equal(el.trackTitle.textContent, "Spotify Idle");
  assert.equal(el.trackArtist.textContent, "Pick a speaker below to start.");
  assert.equal(el.activeDeviceLabel.textContent, "No Active Device");
  assert.equal(el.timeElapsed.textContent, "00:00");
  assert.equal(el.timeTotal.textContent, "00:00");
  assert.equal(el.progressFill.style.width, "0%");
});

test("the pill names the device with active:true, else No Active Device", () => {
  const devices = (list) => viewOf(snapshot({ devices: list })).device;
  const speaker = { id: "a", name: "Speaker A", type: "Speaker", active: false, restricted: false, supports_volume: true };
  const phone = { id: "b", name: "Phone B", type: "Smartphone", active: true, restricted: false, supports_volume: false };
  assert.equal(devices([speaker, phone]), "Phone B");
  assert.equal(devices([speaker]), "No Active Device");
  assert.equal(devices([]), "No Active Device");
  assert.equal(devices(undefined), "No Active Device");
  assert.equal(viewOf(null).device, "No Active Device");
});

// --- Polling ----------------------------------------------------------------

test("each poll goes 2.5 s after the previous one settles, never two at once", async () => {
  const { env } = await started();
  assert.equal(env.requests.length, 1);
  assert.equal(pendingPolls(env).length, 1);
  env.replies.push(answers(snapshot()));
  await nextPoll(env);
  assert.equal(env.requests.length, 2);
  assert.equal(pendingPolls(env).length, 1);
  // The fetch timeout of each settled read was cleared.
  assert.ok(env.timeouts.filter((timer) => timer.ms === FETCH_TIMEOUT_MS).every((timer) => timer.cleared));
});

// The stage while the Pico can't be reached: the track's pill as last shown.
const UNREACHABLE_STAGE = Object.freeze({
  label: "Paused",
  playing: false,
  vinylOut: false,
  spinning: false,
  moving: false,
  title: "Can't reach picoloco",
  artist: "Check the Wi-Fi. Retrying…",
  device: "Placeholder Speaker",
});

test("any read that gives no snapshot, twice in a row, makes the Pico unreachable, and the next read still comes 2.5 s later", async () => {
  for (const reply of [rejects(), failsWith(503), failsWith(404), notJson(), answers({ v: 2, status: "idle" }), answers(null)]) {
    const { el, env } = await started();
    env.replies.push(reply, reply);
    assert.equal(await nextRead(env), POLL_DELAY_MS);
    await retry(env);
    assert.deepEqual(shows(el), UNREACHABLE_STAGE);
    assert.ok(el.trackArtist.classes.has("is-error"), "the artist line is red");
    assert.equal(pendingPolls(env).length, 1, "the first failure waits 2.5 s");
    env.replies.push(answers(IDLE));
    await nextPoll(env);
    assert.equal(el.trackTitle.textContent, "Spotify Idle");
    assert.equal(el.trackArtist.classes.has("is-error"), false);
  }
});

test("a read with no answer within 5 s is abandoned, and a second makes the Pico unreachable", async () => {
  const { el, env } = await started();
  for (let n = 0; n < 2; n += 1) {
    env.replies.push(hangs());
    const [read] = pendingReads(env);
    read.cleared = true;
    const settled = read.callback();
    const timeout = env.timeouts.find((timer) => timer.ms === FETCH_TIMEOUT_MS && !timer.cleared);
    assert.ok(timeout, "the read has a 5 s timeout");
    assert.equal(pendingReads(env).length, 0, "no read while one is in flight");
    timeout.callback();
    await settled;
    assert.ok(env.requests.at(-1).options.signal.aborted);
  }
  assert.deepEqual(shows(el), UNREACHABLE_STAGE);
  assert.equal(pendingPolls(env).length, 1);
});

test("one failed read changes nothing on show and is retried at once; a second in a row shows the Pico unreachable", async () => {
  for (const reply of [rejects(), failsWith(503), hangs()]) {
    const { el, env } = await started();
    const before = shows(el);
    const toasts = toastsShown(el);
    const banner = { text: el.bannerText.textContent, lastError: el.bannerLastError.hidden };
    env.replies.push(reply);
    const [read] = pendingReads(env);
    read.cleared = true;
    const settled = read.callback();
    env.timeouts.find((timer) => timer.ms === FETCH_TIMEOUT_MS && !timer.cleared).callback();
    await settled;
    assert.deepEqual(shows(el), before, "the stage is unchanged");
    assert.equal(el.btnPlayPause.disabled, false, "the controls stay enabled");
    assert.deepEqual(toasts, [], "no toast");
    assert.deepEqual({ text: el.bannerText.textContent, lastError: el.bannerLastError.hidden }, banner, "no banner change");
    assert.equal(pendingReads(env)[0]?.ms, 0, "the retry goes at once");

    // The retry succeeds: still nothing to see, and reads go every 2.5 s.
    env.replies.push(answers(snapshot()));
    await retry(env);
    assert.deepEqual(shows(el), before);
    assert.deepEqual(toasts, []);
    assert.equal(el.bannerLastError.hidden, true);
    assert.equal(pendingPolls(env).length, 1);

    // A later run gets its own silent retry; its second failure shows.
    env.replies.push(rejects(), rejects());
    await nextPoll(env);
    assert.deepEqual(shows(el), before);
    await retry(env);
    assert.deepEqual(shows(el), UNREACHABLE_STAGE);
    assert.deepEqual(toasts, [UNREACHABLE_TOAST.text]);
  }
});

test("fetchSnapshot accepts only a 200 with a v1 JSON object", async () => {
  const env = fakeEnv();
  env.replies.push(answers(snapshot()), failsWith(500), answers({ v: "1" }), answers([1]), rejects());
  assert.equal((await fetchSnapshot(env)).v, 1);
  for (let i = 0; i < 4; i += 1) {
    assert.equal(await fetchSnapshot(env), null);
  }
});

test("fetchSnapshot gives null for a read its cancel signal aborts", async () => {
  const env = fakeEnv();
  env.replies.push(hangs());
  const cancel = new AbortController();
  const read = fetchSnapshot(env, cancel.signal);
  cancel.abort();
  assert.equal(await read, null);
  assert.ok(env.requests[0].options.signal.aborted);
  assert.ok(env.timeouts.every((timer) => timer.cleared), "its 5 s timeout was cleared");
});

// --- Progress ---------------------------------------------------------------

test("progress advances each second only while playing and stops at the duration", async () => {
  const nearEnd = snapshot({ progress_ms: 168000, age_ms: 500, track: { ...snapshot().track, duration_ms: 170000 } });
  const { el, env } = await started(nearEnd, { at: 1000 });
  assert.deepEqual(env.intervals.map((interval) => interval.ms), [TICK_MS]);
  const tick = env.intervals[0].callback;
  assert.equal(el.timeElapsed.textContent, "02:48");
  assert.equal(el.timeTotal.textContent, "02:50");

  env.nowMs = 2000;
  tick();
  assert.equal(el.timeElapsed.textContent, "02:49");
  env.nowMs = 3000;
  tick();
  assert.equal(el.timeElapsed.textContent, "02:50");
  assert.equal(el.progressFill.style.width, "100%");
  env.nowMs = 60000;
  tick();
  assert.equal(el.timeElapsed.textContent, "02:50");
  assert.equal(el.progressRail.getAttribute("aria-valuetext"), "2:50 of 2:50");

  // Paused: no advance at all.
  env.replies.push(answers(snapshot({ status: "paused", progress_ms: 100000, age_ms: 5000 })));
  await nextPoll(env);
  for (const now of [61000, 62000, 120000]) {
    env.nowMs = now;
    tick();
    assert.equal(el.timeElapsed.textContent, "01:40");
  }
});

test("the rail is a progressbar read as M:SS of M:SS", async () => {
  const { el } = await started(snapshot({ status: "paused" }));
  assert.equal(el.timeElapsed.textContent, "02:48");
  assert.equal(el.timeTotal.textContent, "11:53");
  assert.equal(el.progressRail.getAttribute("aria-valuetext"), "2:48 of 11:53");
  assert.equal(el.progressRail.getAttribute("aria-valuenow"), "168");
  assert.equal(el.progressRail.getAttribute("aria-valuemax"), "713");
  const html = readFileSync(new URL("index.html", WEB_DIR), "utf8");
  assert.match(html, /<div class="progress-rail" id="progressRail" role="progressbar"/);
});

test("without a track progress reads 00:00 of 00:00 on an empty rail", () => {
  for (const state of [null, IDLE, snapshot({ status: "playing", track: null, progress_ms: 5000, age_ms: 900 })]) {
    const view = progressView(state, 4000);
    assert.equal(view.elapsedText, "00:00");
    assert.equal(view.totalText, "00:00");
    assert.equal(view.percent, 0);
    assert.equal(view.valueText, "0:00 of 0:00");
  }
});

test("elapsed is min(duration, progress + (playing ? age + time since the response : 0))", () => {
  const playing = snapshot({ progress_ms: 1000, age_ms: 250 });
  assert.equal(elapsedMs(playing, 0), 1250);
  assert.equal(elapsedMs(playing, 750), 2000);
  assert.equal(elapsedMs(playing, 10 ** 9), 713000);
  assert.equal(elapsedMs(snapshot({ status: "paused", progress_ms: 1000, age_ms: 250 }), 750), 1000);
  assert.equal(elapsedMs(snapshot({ status: "playing", progress_ms: 1000, age_ms: -5 }), -10), 1000);
});

test("clock text is MM:SS on screen and M:SS when read", () => {
  assert.equal(formatClock(0), "00:00");
  assert.equal(formatClock(168999), "02:48");
  assert.equal(formatClock(713000), "11:53");
  assert.equal(formatClock(3600000), "60:00");
  assert.equal(spokenClock(168000), "2:48");
  assert.equal(spokenClock(713000), "11:53");
  assert.equal(spokenClock(5000), "0:05");
});

// --- Artwork ----------------------------------------------------------------

test("FNV-1a matches the reference values", () => {
  assert.equal(fnv1a32(""), 0x811c9dc5);
  assert.equal(fnv1a32("a"), 0xe40c292c);
  assert.equal(fnv1a32("foobar"), 0xbf9cf968);
});

test("the generated cover is picked from the title and artist, mod 4", () => {
  const track = snapshot().track;
  assert.equal(coverKey(track), "Placeholder Track\u0000Placeholder Artist One, Placeholder Artist Two");
  assert.equal(coverKey(null), "");
  assert.equal(designFor(track), DESIGNS[fnv1a32(coverKey(track)) % 4]);
  assert.equal(designFor(null), DESIGNS[0x811c9dc5 % 4]);
  assert.equal(designFor({ ...track }), designFor(track), "the same track always gets the same cover");
  // Different tracks reach every design.
  const names = new Set();
  for (let i = 0; i < 64; i += 1) {
    names.add(designFor({ title: `Track ${i}`, artist: "Artist" }).name);
  }
  assert.deepEqual([...names].sort(), ["heptagram", "oscilloscope", "peaks", "tuningfork"]);
});

test("generated covers are local SVG in either theme's palette without the mockup's demo text", () => {
  for (const theme of ["macchiato", "latte"]) {
    const other = PALETTES[otherTheme(theme)];
    for (const design of DESIGNS) {
      const svg = coverSvg(design, theme);
      assert.doesNotMatch(svg, /<text/);
      for (const tag of ["FI // 02", "7/8 POLY", "KLON", "DESERT", "KID A", "124 BPM", "CH-A", "ABSOLUTION"]) {
        assert.ok(!svg.includes(tag), `${design.name} names "${tag}"`);
      }
      assert.ok(svg.includes(PALETTES[theme][design.accent]), `${theme} ${design.name}`);
      for (const color of Object.values(other)) {
        assert.ok(!svg.includes(color), `${theme} ${design.name} uses ${color} of the other theme`);
      }
      assert.match(coverDataUri(design, theme), /^data:image\/svg\+xml;charset=utf-8,/);
    }
  }
  assert.equal(coverSvg(DESIGNS[0], "dark"), coverSvg(DESIGNS[0], "macchiato"), "any other theme is Macchiato");
});

test("each design's accent is the mockup's tint for it in either theme", () => {
  assert.deepEqual(
    DESIGNS.map((design) => design.name),
    ["heptagram", "tuningfork", "peaks", "oscilloscope"],
  );
  // The mockup's SIM_TRACKS: macchiatoRgb and latteRgb of each design.
  assert.deepEqual(
    DESIGNS.map((design) => accentRgb(design, "macchiato")),
    ["198, 160, 246", "245, 169, 127", "139, 213, 202", "138, 173, 244"],
  );
  assert.deepEqual(
    DESIGNS.map((design) => accentRgb(design, "latte")),
    ["136, 57, 239", "254, 100, 11", "23, 146, 153", "30, 102, 245"],
  );
});

// What the sleeve, the label and the backdrop show.
function artworkOf(el) {
  return {
    sleeve: el.albumCoverImage.src,
    label: el.vinylLabelImage.src,
    backdrop: el.ambientBackdrop.properties.get("background-image"),
  };
}

// The sleeve, the label and the backdrop all showing `src`.
function showing(src) {
  return { sleeve: src, label: src, backdrop: backdropImage(src) };
}

function ambient(doc) {
  return doc.documentElement.properties.get("--ambient-rgb");
}

const MAUVE = Object.freeze({ macchiato: "198, 160, 246", latte: "136, 57, 239" });
const COVER_URL = "https://i.scdn.co/image/placeholder-cover-300";

test("without a cover URL the sleeve, the label and the backdrop show the track's generated cover", async () => {
  const { el, doc, env } = await started();
  const design = designFor(snapshot().track);
  assert.deepEqual(artworkOf(el), showing(coverDataUri(design, "macchiato")));
  assert.equal(ambient(doc), accentRgb(design, "macchiato"));
  assert.deepEqual(env.samples, [], "a generated cover is not sampled");
});

test("real artwork keeps the theme's mauve until it fails to load", async () => {
  const playing = snapshot({ track: { ...snapshot().track, cover_url: COVER_URL } });
  const { el, doc, env } = await started(playing);
  assert.deepEqual(artworkOf(el), showing(COVER_URL));
  assert.equal(ambient(doc), MAUVE.macchiato);

  // The same artwork on the next poll is neither reloaded nor sampled again.
  el.albumCoverImage.src = "untouched";
  env.replies.push(answers(playing));
  await nextPoll(env);
  assert.equal(el.albumCoverImage.src, "untouched");
  assert.deepEqual(env.samples.map((sample) => sample.url), [COVER_URL]);
  el.albumCoverImage.src = COVER_URL;

  el.albumCoverImage.onerror();
  const design = designFor(playing.track);
  assert.deepEqual(artworkOf(el), showing(coverDataUri(design, "macchiato")));
  assert.equal(ambient(doc), accentRgb(design, "macchiato"));
});

test("a late load error from an earlier track's artwork changes nothing", async () => {
  const first = snapshot({ track: { ...snapshot().track, cover_url: "https://i.scdn.co/image/first" } });
  const { el, env } = await started(first);
  const staleHandler = el.albumCoverImage.onerror;
  env.replies.push(
    answers(snapshot({ track: { title: "Other", artist: "Artist", cover_url: "https://i.scdn.co/image/second", duration_ms: 1000 } })),
  );
  await nextPoll(env);
  staleHandler();
  assert.deepEqual(artworkOf(el), showing("https://i.scdn.co/image/second"));
  assert.notEqual(el.albumCoverImage.onerror, null, "the shown artwork still falls back when it fails");
});

test("only https:// cover URLs are loaded", async () => {
  const { el, env } = await started(snapshot({ track: { ...snapshot().track, cover_url: "http://example.com/a.jpg" } }));
  assert.match(el.albumCoverImage.src, /^data:image\/svg\+xml/);
  assert.deepEqual(env.samples, []);
});

// A track without artwork whose generated cover is `name`.
function trackWithDesign(name) {
  for (let i = 0; i < 256; i += 1) {
    const track = { title: `Track ${i}`, artist: "Artist", cover_url: "", duration_ms: 1000 };
    if (designFor(track).name === name) {
      return track;
    }
  }
  throw new Error(`no track gets the ${name} design`);
}

test("the generated cover and its tint follow the track", async () => {
  const first = trackWithDesign("heptagram");
  const second = trackWithDesign("peaks");
  // Neither is the cover shown before the first answer.
  assert.notEqual(designFor(null).name, "heptagram");
  assert.notEqual(designFor(null).name, "peaks");

  const { el, doc, env } = await started(snapshot({ track: first }));
  assert.deepEqual(artworkOf(el), showing(coverDataUri(designFor(first), "macchiato")));
  assert.equal(ambient(doc), accentRgb(designFor(first), "macchiato"));

  env.replies.push(answers(snapshot({ track: second })));
  await nextPoll(env);
  assert.deepEqual(artworkOf(el), showing(coverDataUri(designFor(second), "macchiato")));
  assert.equal(ambient(doc), accentRgb(designFor(second), "macchiato"));
});

test("tracks that share a failing cover URL each fall back to their own design", async () => {
  const url = "https://i.scdn.co/image/shared-album-cover";
  const first = { ...trackWithDesign("heptagram"), cover_url: url };
  const second = { ...trackWithDesign("peaks"), cover_url: url };
  const { el, doc, env } = await started(snapshot({ track: first }));
  assert.deepEqual(artworkOf(el), showing(url));
  el.albumCoverImage.onerror();
  assert.deepEqual(artworkOf(el), showing(coverDataUri(designFor(first), "macchiato")));

  env.replies.push(answers(snapshot({ track: second })));
  await nextPoll(env);
  assert.deepEqual(artworkOf(el), showing(url), "the next track tries the shared cover again");
  el.albumCoverImage.onerror();
  assert.deepEqual(artworkOf(el), showing(coverDataUri(designFor(second), "macchiato")));
  assert.equal(ambient(doc), accentRgb(designFor(second), "macchiato"));
});

test("a theme switch redraws a generated cover in the new palette, with its accent", async () => {
  const track = trackWithDesign("heptagram");
  const heptagram = designFor(track);
  const { el, doc } = await started(snapshot({ track }));
  assert.deepEqual(artworkOf(el), showing(coverDataUri(heptagram, "macchiato")));
  assert.equal(ambient(doc), MAUVE.macchiato);

  el.btnThemeToggle.click(1);
  assert.deepEqual(artworkOf(el), showing(coverDataUri(heptagram, "latte")));
  assert.equal(ambient(doc), MAUVE.latte);

  // Another design's accent follows the theme too.
  const peaks = { ...trackWithDesign("peaks"), cover_url: "https://i.scdn.co/image/peaks" };
  const failed = await started(snapshot({ track: peaks }));
  failed.el.albumCoverImage.onerror();
  assert.equal(ambient(failed.doc), "139, 213, 202");
  failed.el.btnThemeToggle.click(1);
  assert.deepEqual(artworkOf(failed.el), showing(coverDataUri(designFor(peaks), "latte")));
  assert.equal(ambient(failed.doc), "23, 146, 153");
});

test("real artwork is sampled for its tint, which survives a theme switch that reloads nothing", async () => {
  const { el, doc, env } = await started(snapshot({ track: { ...snapshot().track, cover_url: COVER_URL } }));
  assert.deepEqual(artworkOf(el), showing(COVER_URL));
  assert.equal(ambient(doc), MAUVE.macchiato);
  assert.deepEqual(env.samples.map((sample) => sample.url), [COVER_URL]);

  env.samples[0].resolve("12, 34, 56");
  await flush();
  assert.equal(ambient(doc), "12, 34, 56");

  el.albumCoverImage.src = "untouched";
  el.vinylLabelImage.src = "untouched";
  el.btnThemeToggle.click(1);
  assert.deepEqual(artworkOf(el), { sleeve: "untouched", label: "untouched", backdrop: backdropImage(COVER_URL) });
  assert.equal(ambient(doc), "12, 34, 56");
  assert.equal(env.samples.length, 1, "nor sampled again");
});

test("a sample that gives no color leaves the theme's mauve, which follows the theme", async () => {
  const { el, doc, env } = await started(snapshot({ track: { ...snapshot().track, cover_url: COVER_URL } }));
  env.samples[0].resolve(null);
  await flush();
  assert.equal(ambient(doc), MAUVE.macchiato);
  el.btnThemeToggle.click(1);
  assert.equal(ambient(doc), MAUVE.latte);
  assert.deepEqual(artworkOf(el), showing(COVER_URL));
  el.btnThemeToggle.click(1);
  assert.equal(ambient(doc), MAUVE.macchiato);
});

test("artwork that fails shows the generated cover in the current theme everywhere, and a later sample changes nothing", async () => {
  const track = { ...trackWithDesign("tuningfork"), cover_url: COVER_URL };
  const latte = fakeStorage({ [THEME_STORAGE_KEY]: "latte" });
  const { el, doc, env } = await started(snapshot({ track }), { storage: latte });
  assert.equal(ambient(doc), MAUVE.latte);
  el.vinylLabelImage.onerror();
  const design = designFor(track);
  assert.deepEqual(artworkOf(el), showing(coverDataUri(design, "latte")));
  assert.equal(ambient(doc), "254, 100, 11");
  assert.equal(el.albumCoverImage.onerror, null, "the generated cover has no fallback");

  env.samples[0].resolve("12, 34, 56");
  await flush();
  assert.equal(ambient(doc), "254, 100, 11");
});

test("a sample for artwork no longer shown changes nothing", async () => {
  const first = snapshot({ track: { ...snapshot().track, cover_url: "https://i.scdn.co/image/first" } });
  const second = snapshot({ track: { title: "Other", artist: "Artist", cover_url: "https://i.scdn.co/image/second", duration_ms: 1000 } });
  const { doc, env } = await started(first);
  env.replies.push(answers(second));
  await nextPoll(env);
  env.samples[0].resolve("12, 34, 56");
  await flush();
  assert.equal(ambient(doc), MAUVE.macchiato);

  // Nor when that artwork shows again: its new sample decides.
  env.replies.push(answers(first));
  await nextPoll(env);
  env.samples[1].resolve("90, 80, 70");
  await flush();
  assert.equal(ambient(doc), MAUVE.macchiato);
  assert.deepEqual(env.samples.map((sample) => sample.url), [
    "https://i.scdn.co/image/first",
    "https://i.scdn.co/image/second",
    "https://i.scdn.co/image/first",
  ]);
  env.samples[2].resolve("90, 80, 70");
  await flush();
  assert.equal(ambient(doc), "90, 80, 70");
});

test("ambientOf weighs the opaque pixels by chroma, or takes their plain mean when all are grey", () => {
  const pixels = (...list) => Uint8ClampedArray.from(list.flat());
  assert.equal(ambientOf(pixels([200, 100, 0, 255], [128, 128, 128, 255])), "200, 100, 0", "grey weighs nothing");
  // (100, 50, 50) weighs 50 and (10, 10, 210) weighs 200.
  assert.equal(ambientOf(pixels([100, 50, 50, 255], [10, 10, 210, 255])), "28, 18, 178");
  assert.equal(ambientOf(pixels([255, 0, 0, 255], [0, 0, 255, 255])), "128, 0, 128", "rounded");
  assert.equal(ambientOf(pixels([255, 0, 0, 127], [0, 0, 255, 128])), "0, 0, 255", "at least half opaque");
  assert.equal(ambientOf(pixels([10, 10, 10, 255], [21, 21, 21, 255], [255, 0, 0, 0])), "16, 16, 16");
  assert.equal(ambientOf(pixels([255, 0, 0, 0], [0, 255, 0, 127])), null);
  assert.equal(ambientOf(new Uint8ClampedArray(0)), null);
  assert.equal(ambientOf(Uint8ClampedArray.from([255, 0, 0, 255, 9, 9, 9])), "255, 0, 0", "a partial pixel is ignored");
});

test("backdropImage quotes its source, percent-encoding what could end the string", () => {
  assert.equal(backdropImage(COVER_URL), `url("${COVER_URL}")`);
  assert.equal(backdropImage('https://x/a"b\\c\nd\re\ff'), 'url("https://x/a%22b%5Cc%0Ad%0De%0Cf")');
  const uri = coverDataUri(DESIGNS[1], "latte");
  assert.equal(backdropImage(uri), `url("${uri}")`, "a generated cover needs no escaping");
});

// A document whose images and canvases the test drives: `made` lists each
// element sampleArtwork() creates. A canvas reads `data`, or throws as a
// tainted one does when `blocked`.
function samplingDocument({ data = [12, 34, 56, 255], blocked = false } = {}) {
  const made = [];
  const doc = {
    createElement(tag) {
      const element = { tag };
      if (tag === "canvas") {
        element.getContext = () => ({
          drawImage: (...args) => {
            element.drawn = args;
          },
          getImageData: (...args) => {
            element.read = args;
            if (blocked) {
              throw new Error("SecurityError: the canvas has been tainted by cross-origin data");
            }
            return { data: Uint8ClampedArray.from(data) };
          },
        });
      }
      made.push(element);
      return element;
    },
  };
  return { doc, made };
}

test("sampleArtwork reads the artwork from its own anonymous-CORS image on a 16 px canvas, else gives null", async () => {
  const { doc, made } = samplingDocument();
  const sample = sampleArtwork(doc, COVER_URL);
  const [image] = made;
  assert.deepEqual([image.tag, image.crossOrigin, image.src], ["img", "anonymous", COVER_URL]);
  image.onload();
  assert.equal(await sample, "12, 34, 56");
  const canvas = made[1];
  assert.equal(SAMPLE_SIZE, 16);
  assert.deepEqual([canvas.tag, canvas.width, canvas.height], ["canvas", SAMPLE_SIZE, SAMPLE_SIZE]);
  assert.deepEqual(canvas.drawn, [image, 0, 0, SAMPLE_SIZE, SAMPLE_SIZE]);
  assert.deepEqual(canvas.read, [0, 0, SAMPLE_SIZE, SAMPLE_SIZE]);

  const failing = samplingDocument();
  const failed = sampleArtwork(failing.doc, COVER_URL);
  failing.made[0].onerror();
  assert.equal(await failed, null, "a load failure, as without CORS headers");

  const tainted = samplingDocument({ blocked: true });
  const blocked = sampleArtwork(tainted.doc, COVER_URL);
  tainted.made[0].onload();
  assert.equal(await blocked, null, "a blocked read");

  const clear = samplingDocument({ data: [0, 0, 0, 0] });
  const empty = sampleArtwork(clear.doc, COVER_URL);
  clear.made[0].onload();
  assert.equal(await empty, null, "no opaque pixel");
});

// --- Header and theme ---------------------------------------------------------

// The theme as <html> and the pill show it.
function themeView(doc) {
  const pill = doc.el.btnThemeToggle;
  return {
    theme: doc.documentElement.getAttribute("data-theme"),
    pressed: pill.getAttribute("aria-pressed"),
    label: pill.getAttribute("aria-label"),
  };
}

const MACCHIATO_VIEW = Object.freeze({ theme: "macchiato", pressed: "false", label: "Theme: Macchiato" });
const LATTE_VIEW = Object.freeze({ theme: "latte", pressed: "true", label: "Theme: Latte" });

// A console started with `storage`, whose first read never answers.
function startedWith(storage) {
  const doc = fakeDocument();
  const env = fakeEnv();
  env.storage = storage;
  env.replies.push(hangs());
  createConsole(doc, env).start();
  return { doc, el: doc.el, env };
}

test("a first visit starts in Macchiato with no toast and stores nothing", () => {
  const { doc, el, env } = startedWith(fakeStorage());
  assert.deepEqual(themeView(doc), MACCHIATO_VIEW);
  assert.equal(toast(el).visible, false);
  assert.deepEqual([...env.storage.items], []);
});

test("the pill and T flip the theme, store it and name it in a mauve toast", async () => {
  const { doc, el, env } = await started();
  assert.equal(doc.documentElement.hasAttribute("data-theme-switched"), false, "a load fades no page color");
  el.btnThemeToggle.focus();
  el.btnThemeToggle.click(1);
  assert.equal(doc.documentElement.hasAttribute("data-theme-switched"), true, "the switch fades them");
  assert.deepEqual(themeView(doc), LATTE_VIEW);
  assert.equal(env.storage.items.get(THEME_STORAGE_KEY), "latte");
  assert.deepEqual(toast(el), { text: "Catppuccin Latte", led: "led led-mauve", visible: true });
  assert.equal(doc.activeElement, doc.body, "a pointer click leaves the pill unfocused");

  const event = doc.keydown({ key: "T", code: "KeyT", shiftKey: true });
  assert.ok(event.defaultPrevented);
  assert.deepEqual(themeView(doc), MACCHIATO_VIEW);
  assert.equal(env.storage.items.get(THEME_STORAGE_KEY), "macchiato");
  assert.deepEqual(toast(el), { text: "Catppuccin Macchiato", led: "led led-mauve", visible: true });

  assert.ok(doc.keydown({ key: "t", code: "KeyT" }).defaultPrevented);
  assert.deepEqual(themeView(doc), LATTE_VIEW);
  // A keyboard click keeps focus, and the theme never reaches the Pico.
  el.btnThemeToggle.focus();
  el.btnThemeToggle.click(0);
  assert.equal(doc.activeElement, el.btnThemeToggle);
  assert.deepEqual(themeView(doc), MACCHIATO_VIEW);
  assert.deepEqual(commandRequests(env), []);
});

test("a console started with Latte stored starts in Latte, with no toast", () => {
  const { doc, el } = startedWith(fakeStorage({ [THEME_STORAGE_KEY]: "latte" }));
  assert.deepEqual(themeView(doc), LATTE_VIEW);
  assert.equal(toast(el).visible, false);
  const design = designFor(null);
  assert.deepEqual(artworkOf(el), showing(coverDataUri(design, "latte")));
  assert.equal(ambient(doc), accentRgb(design, "latte"));
});

test("any other stored value, or a storage that throws, gives Macchiato, and toggling still flips the page", () => {
  for (const storage of [fakeStorage({ [THEME_STORAGE_KEY]: "dark" }), throwingStorage(), null, undefined]) {
    const { doc, el } = startedWith(storage);
    assert.deepEqual(themeView(doc), MACCHIATO_VIEW);
    el.btnThemeToggle.click(1);
    assert.deepEqual(themeView(doc), LATTE_VIEW);
    assert.equal(toast(el).text, "Catppuccin Latte");
    doc.keydown({ key: "t" });
    assert.deepEqual(themeView(doc), MACCHIATO_VIEW);
  }
  // A storage that throws keeps no choice, so the next load is Macchiato.
  const blocked = throwingStorage();
  startedWith(blocked).el.btnThemeToggle.click(1);
  assert.deepEqual(themeView(startedWith(blocked).doc), MACCHIATO_VIEW);
});

test("T does nothing with Ctrl, Cmd or Alt, on repeat or in a form field, and leaves its default alone", async () => {
  const { doc, el, env } = await started();
  for (const init of [{ ctrlKey: true }, { metaKey: true }, { altKey: true }, { repeat: true }]) {
    assert.equal(doc.keydown({ key: "t", code: "KeyT", ...init }).defaultPrevented, false, Object.keys(init)[0]);
  }
  const editable = new FakeElement([], "DIV");
  editable.isContentEditable = true;
  for (const field of [new FakeElement([], "INPUT"), new FakeElement([], "TEXTAREA"), new FakeElement([], "SELECT"), editable]) {
    field.ownerDocument = doc;
    field.focus();
    assert.equal(doc.keydown({ key: "T", code: "KeyT" }).defaultPrevented, false, field.tagName);
  }
  assert.deepEqual(themeView(doc), MACCHIATO_VIEW);
  assert.equal(toast(el).visible, false);
  assert.deepEqual([...env.storage.items], []);
});

test("T switches the theme while a key, the mute key, the fader or a card has focus, and focus stays", async () => {
  const { doc, el } = await started();
  assert.equal(el.volFader.getAttribute("tabindex"), "0", "the fader can have focus");
  const focusable = [el.btnPlayPause, el.btnMute, el.volFader, el.btnThemeToggle, el.sysDockToggleBtn, cards(el)[0]];
  let expected = MACCHIATO_VIEW;
  for (const element of focusable) {
    element.focus();
    assert.ok(doc.keydown({ key: "t", code: "KeyT" }).defaultPrevented, element.tagName);
    expected = expected === MACCHIATO_VIEW ? LATTE_VIEW : MACCHIATO_VIEW;
    assert.deepEqual(themeView(doc), expected);
    assert.equal(doc.activeElement, element);
  }
  assert.deepEqual(level(el), ["59%", "mauve", "59%"], "the fader did not move");
});

test("the pill is never disabled: it works before a snapshot, while unreachable, while blocked and in Simulator", async () => {
  const toggles = (doc, el) => {
    assert.equal(el.btnThemeToggle.disabled, false);
    const before = themeView(doc).theme;
    el.btnThemeToggle.click(1);
    assert.notEqual(themeView(doc).theme, before);
  };
  const first = startedWith(fakeStorage());
  toggles(first.doc, first.el);
  for (const status of ["auth_expired", "unprovisioned", "rate_limited", "offline"]) {
    const { doc, el } = await started(snapshot({ status }));
    toggles(doc, el);
  }
  const { doc, el, env } = await started();
  env.replies.push(rejects(), rejects());
  await nextRead(env);
  await retry(env);
  assert.equal(el.trackTitle.textContent, "Can't reach picoloco");
  toggles(doc, el);
  const simulator = await inSimulator();
  toggles(simulator.doc, simulator.el);
  assert.equal(simulator.env.requests.filter((request) => request.url !== STATE_URL).length, 0);
});

test("the status LED follows the stage: red with a failure, green playing, off idle, peach otherwise", async () => {
  const led = (el) => el.statusLed.className;
  assert.equal(led(startedWith(fakeStorage()).el), "led led-peach", "before the first snapshot");
  const expected = {
    playing: "led led-green",
    paused: "led led-peach",
    starting: "led led-peach",
    rate_limited: "led led-peach",
    idle: "led led-off",
    no_active_device: "led led-off",
    offline: "led led-red",
    spotify_unavailable: "led led-red",
    auth_expired: "led led-red",
    unprovisioned: "led led-red",
  };
  for (const [status, className] of Object.entries(expected)) {
    const { el } = await started(snapshot({ status }));
    assert.equal(led(el), className, status);
  }

  // Red while unreachable, then the state's color with the next snapshot.
  const { el, env } = await started();
  env.replies.push(rejects(), rejects());
  await nextRead(env);
  await retry(env);
  assert.equal(led(el), "led led-red");
  env.replies.push(rejects());
  await nextRead(env);
  assert.equal(led(el), "led led-red", "it stays red");
  env.replies.push(answers(snapshot({ status: "paused" })));
  await nextRead(env);
  assert.equal(led(el), "led led-peach");

  // A pending command or transfer leaves it alone.
  env.repliesTo("/api/play").push(hangs());
  el.btnPlayPause.click(1);
  assert.deepEqual(busy(el), ["btnPlayPause"]);
  assert.equal(led(el), "led led-peach");
  const transferring = await started(LISTED);
  transferring.env.repliesTo(deviceUrl(PHONE.id)).push(hangs());
  cards(transferring.el)[1].click(1);
  assert.equal(metaOf(cards(transferring.el)[1]), "Connecting…");
  assert.equal(led(transferring.el), "led led-green");
});

test("viewOf's LED is red exactly when the artist line is, green while playing, and off idle or with no active device", () => {
  const view = (overrides, unreachable = false) => viewOf(overrides === null ? null : snapshot(overrides), unreachable);
  assert.equal(view(null).led, "peach");
  for (const overrides of [null, {}, { status: "idle" }]) {
    assert.equal(view(overrides, true).led, "red");
  }
  const statuses = ["playing", "paused", "idle", "no_active_device", "starting", "rate_limited", "unknown",
    "offline", "spotify_unavailable", "auth_expired", "unprovisioned"];
  for (const status of statuses) {
    const { led, error, playing } = view({ status });
    assert.equal(led === "red", error, status);
    assert.equal(led === "green", playing, status);
  }
  assert.deepEqual(statuses.map((status) => view({ status }).led), [
    "green", "peach", "off", "off", "peach", "peach", "peach", "red", "red", "red", "red",
  ]);
  // A restricted active device names itself on the artist line, not in red.
  const kitchen = { id: "k", name: "Kitchen", type: "Speaker", active: true, restricted: true, supports_volume: false };
  assert.equal(view({ status: "playing", devices: [kitchen] }).led, "green");
  assert.equal(view({ status: "idle", track: null, devices: [kitchen] }).led, "off");
});

test("the theme rules: Latte only for latte, and storage that never throws", () => {
  assert.equal(themeOf("latte"), "latte");
  for (const value of [null, undefined, "", "dark", "Latte", "macchiato", 1]) {
    assert.equal(themeOf(value), "macchiato", String(value));
  }
  assert.deepEqual([otherTheme("macchiato"), otherTheme("latte"), otherTheme("dark")], ["latte", "macchiato", "latte"]);
  assert.deepEqual([themeLabel("macchiato"), themeLabel("latte"), themeLabel("dark")], ["Theme: Macchiato", "Theme: Latte", "Theme: Macchiato"]);

  assert.equal(loadTheme(fakeStorage({ [THEME_STORAGE_KEY]: "latte" })), "latte");
  for (const storage of [fakeStorage(), fakeStorage({ [THEME_STORAGE_KEY]: "dark" }), fakeStorage({ other: "latte" }), throwingStorage(), null, undefined]) {
    assert.equal(loadTheme(storage), "macchiato");
  }
  const storage = fakeStorage();
  saveTheme(storage, "latte");
  assert.equal(storage.items.get(THEME_STORAGE_KEY), "latte");
  saveTheme(storage, "dark");
  assert.equal(storage.items.get(THEME_STORAGE_KEY), "macchiato");
  assert.doesNotThrow(() => saveTheme(throwingStorage(), "latte"));
  assert.doesNotThrow(() => saveTheme(null, "latte"));
});

test("theme-boot.js, a classic script, sets data-theme=latte only when theme.mjs's key holds latte", () => {
  const source = readFileSync(new URL("theme-boot.js", WEB_DIR), "utf8");
  assert.doesNotMatch(source, /^\s*(import|export)\b/m);
  // Runs the script as a page would before the stylesheet, and returns the
  // attributes it put on <html>. `storage` "missing" leaves localStorage
  // undefined, and "denied" makes reading it throw.
  const boot = (storage) => {
    const attributes = {};
    const context = { document: { documentElement: { setAttribute: (name, value) => (attributes[name] = String(value)) } } };
    if (storage === "denied") {
      Object.defineProperty(context, "localStorage", {
        get() {
          throw new Error("SecurityError: storage is blocked");
        },
      });
    } else if (storage !== "missing") {
      context.localStorage = storage;
    }
    vm.runInNewContext(source, context);
    return attributes;
  };
  assert.deepEqual(boot(fakeStorage({ [THEME_STORAGE_KEY]: themeOf("latte") })), { "data-theme": "latte" });
  for (const storage of [fakeStorage(), fakeStorage({ [THEME_STORAGE_KEY]: "dark" }), throwingStorage(), "denied", "missing"]) {
    assert.deepEqual(boot(storage), {});
  }
});

// Runs app.mjs's own bootstrap, as the page does, against a fake window and
// document, then `check(console)`. `localStorage` is the window's storage,
// or "denied" for one whose getter throws. The globals stay until `check`
// ends, since the console reads the window's timers and clock as it goes.
async function withBootedConsole(name, localStorage, first, check) {
  const doc = fakeDocument();
  const made = [];
  const createElement = doc.createElement;
  doc.createElement = (tag) => {
    const element = createElement(tag);
    made.push(element);
    return element;
  };
  const env = fakeEnv();
  env.replies.push(answers(first));
  const win = {
    fetch: (url, options) => env.fetch(url, options),
    setTimeout: (callback, ms) => env.setTimeout(callback, ms),
    clearTimeout: (id) => env.clearTimeout(id),
    setInterval: (callback, ms) => env.setInterval(callback, ms),
    performance: { now: () => env.now() },
  };
  if (localStorage === "denied") {
    Object.defineProperty(win, "localStorage", {
      get() {
        throw new Error("SecurityError: storage is blocked");
      },
    });
  } else {
    win.localStorage = localStorage;
  }
  globalThis.window = win;
  globalThis.document = doc;
  try {
    await import(`../../web/app.mjs?boot=${name}`);
    await flush();
    await check({ doc, el: doc.el, made });
  } finally {
    delete globalThis.window;
    delete globalThis.document;
  }
}

test("app.mjs's own bootstrap keeps the theme in the window's storage, survives a blocked one, and samples real artwork", async () => {
  const latte = fakeStorage({ [THEME_STORAGE_KEY]: "latte" });
  await withBootedConsole("latte", latte, snapshot(), ({ doc, el }) => {
    assert.equal(el.trackTitle.textContent, "Placeholder Track", "the console started");
    assert.equal(doc.documentElement.getAttribute("data-theme"), "latte");
    el.btnThemeToggle.click(1);
    assert.equal(latte.items.get(THEME_STORAGE_KEY), "macchiato");
  });

  await withBootedConsole("denied", "denied", snapshot(), ({ doc, el }) => {
    assert.equal(el.trackTitle.textContent, "Placeholder Track", "the console started");
    assert.equal(doc.documentElement.getAttribute("data-theme"), "macchiato");
    el.btnThemeToggle.click(1);
    assert.equal(doc.documentElement.getAttribute("data-theme"), "latte");
  });

  const cover = snapshot({ track: { ...snapshot().track, cover_url: COVER_URL } });
  await withBootedConsole("cover", fakeStorage(), cover, ({ made }) => {
    const images = made.filter((element) => element.tagName === "IMG");
    assert.deepEqual(images.map((image) => [image.crossOrigin, image.src]), [["anonymous", COVER_URL]]);
  });
});

// console.css without its comments.
function stylesheet() {
  return readFileSync(new URL("console.css", WEB_DIR), "utf8").replace(/\/\*[\s\S]*?\*\//g, "");
}

// The custom properties each theme's block of console.css declares, by name.
function themeBlocks(css = stylesheet()) {
  const block = (selector) => {
    const start = css.indexOf(`\n${selector} {`);
    assert.ok(start >= 0, selector);
    return css.slice(start, css.indexOf("\n}", start));
  };
  const declared = (source) => new Map([...source.matchAll(/(--[\w-]+)\s*:\s*([^;]*);/g)].map(([, name, value]) => [name, value.trim()]));
  return { macchiato: declared(block(":root")), latte: declared(block(':root[data-theme="latte"]')) };
}

// DESIGN.md's colors, by name.
function designColors() {
  const design = readFileSync(new URL("../../docs/planning-artifacts/ux-designs/ux-picoloco-2026-11-29/DESIGN.md", import.meta.url), "utf8");
  return new Map([...design.matchAll(/^  ([\w-]+): '(#[0-9a-f]{6})'$/gm)].map(([, name, value]) => [name, value]));
}

test("Latte redefines every theme token, and every var() without a fallback names a defined or registered property", () => {
  const css = stylesheet();
  const { macchiato, latte } = themeBlocks(css);
  const themeIndependent = /^--(radius|space|motion)-|^--(chassis-max|chassis-max-wide|sleeve-size|font-sans|font-mono|ease-tactile)$/;
  const themeTokens = [...macchiato.keys()].filter((name) => !themeIndependent.test(name));
  assert.deepEqual([...latte.keys()].sort(), themeTokens.sort());
  assert.ok(themeTokens.includes("--ambient-rgb") && themeTokens.includes("--theme-icon"));
  for (const name of ["--surface0", "--overlay2", "--blue"]) {
    assert.ok(!macchiato.has(name), `${name} is dropped`);
  }

  // DESIGN.md's palette, crust to pink and play-hover, and each -latte sibling.
  const colors = designColors();
  const palette = ["crust", "mantle", "base", "surface1", "surface2", "overlay0", "subtext0", "subtext1", "text",
    "lavender", "teal", "green", "peach", "red", "mauve", "pink", "play-hover"];
  for (const name of palette) {
    assert.equal(macchiato.get(`--${name}`), colors.get(name), name);
    assert.equal(latte.get(`--${name}`), colors.get(`${name}-latte`), `${name}-latte`);
  }
  assert.equal(latte.get("--play-fg"), colors.get("play-fg-latte"));
  assert.equal(macchiato.get("--play-fg"), colors.get("crust"));
  assert.equal(macchiato.get("--ambient-rgb"), "198, 160, 246");
  assert.equal(latte.get("--ambient-rgb"), "136, 57, 239");

  const defined = new Set([...css.matchAll(/(--[\w-]+)\s*:/g)].map(([, name]) => name));
  const registered = new Set([...css.matchAll(/@property\s+(--[\w-]+)/g)].map(([, name]) => name));
  const used = [...css.matchAll(/var\(\s*(--[\w-]+)\s*\)/g)].map(([, name]) => name);
  assert.ok(used.length > 100);
  for (const name of used) {
    assert.ok(defined.has(name) || registered.has(name), name);
  }
});

// WCAG's contrast ratio of two #rrggbb colors.
function contrast(first, second) {
  const luminance = (hex) => {
    const [r, g, b] = [1, 3, 5]
      .map((at) => Number.parseInt(hex.slice(at, at + 2), 16) / 255)
      .map((c) => (c <= 0.04045 ? c / 12.92 : ((c + 0.055) / 1.055) ** 2.4));
    return 0.2126 * r + 0.7152 * g + 0.0722 * b;
  };
  const [lighter, darker] = [luminance(first), luminance(second)].sort((a, b) => b - a);
  return (lighter + 0.05) / (darker + 0.05);
}

test("each theme's text and focus-ring tokens are DESIGN.md's, and read on its crust, mantle and base", () => {
  const { macchiato, latte } = themeBlocks();
  const colors = designColors();
  // Each token's Macchiato and Latte color in DESIGN.md.
  const tokens = {
    "--green-text": ["green", "green-text-latte"],
    "--peach-text": ["peach", "peach-text-latte"],
    "--teal-text": ["teal", "teal-text-latte"],
    "--mauve-text": ["mauve", "mauve-text-latte"],
    "--red-text": ["red", "red-text-latte"],
    "--secondary-text": ["subtext0", "subtext1-latte"],
    "--focus-ring": ["lavender", "focus-ring-latte"],
  };
  for (const [token, [dark, light]] of Object.entries(tokens)) {
    assert.ok(colors.has(dark) && colors.has(light), token);
    assert.equal(macchiato.get(token), colors.get(dark), token);
    assert.equal(latte.get(token), colors.get(light), token);
  }
  // Text needs 4.5:1, the ring 3:1.
  for (const [theme, tokensOf] of [["macchiato", macchiato], ["latte", latte]]) {
    for (const token of Object.keys(tokens)) {
      const minimum = token === "--focus-ring" ? 3 : 4.5;
      for (const surface of ["--crust", "--mantle", "--base"]) {
        const ratio = contrast(tokensOf.get(token), tokensOf.get(surface));
        assert.ok(ratio >= minimum, `${theme} ${token} on ${surface}: ${ratio.toFixed(2)}:1`);
      }
    }
  }
});

test("text is colored only by the text tokens, which nothing else takes", () => {
  const declarations = [...stylesheet().matchAll(/([-\w]+)\s*:\s*([^;{}]*);/g)].map(([, property, value]) => [property, value.trim()]);
  const colors = declarations.filter(([property]) => property === "color").map(([, value]) => value);
  assert.ok(colors.length > 40);
  for (const value of colors) {
    assert.doesNotMatch(value, /var\(--(green|peach|teal|mauve|red|subtext0)\)/, `color: ${value}`);
  }
  // Backgrounds, borders, shadows, fills, LEDs and gradients keep the palette.
  const textToken = /var\(--((green|peach|teal|mauve|red)-text|secondary-text)\)/;
  for (const [property, value] of declarations) {
    if (textToken.test(value)) {
      assert.equal(property, "color", `${property}: ${value}`);
    }
  }
});

test("one themed ring shows keyboard focus, nothing removes or clips it, and reduced motion stops everything", () => {
  const css = stylesheet();
  const rule = (selector) => {
    const start = css.indexOf(`\n${selector} {`);
    assert.ok(start >= 0, selector);
    return css.slice(start, css.indexOf("\n}", start));
  };
  assert.match(css, /\n:focus-visible \{\s*outline: 2px solid var\(--focus-ring\);\s*outline-offset: 2px;\s*\}/);
  assert.equal(css.match(/outline:/g).length, 1, "the one ring");
  // Opacity would dim the ring too, so a dimmed control shows at full strength while it has focus.
  assert.match(
    css,
    /\n\.device-card\[aria-disabled="true"\]:focus-visible,\s*\.fader-housing\.is-disabled:focus-within \{\s*opacity: 1;\s*\}/,
  );
  assert.doesNotMatch(css, /outline(-style|-width)?\s*:\s*(none|0)\b/);
  // The dock's well no longer clips the bar's ring; the bar keeps the look.
  assert.doesNotMatch(rule(".sys-dock-wrapper"), /overflow/);
  assert.match(rule(".sys-dock-bar"), /\n  border-radius: calc\(var\(--radius-dock\) - 1px\);/);
  assert.match(rule('.sys-dock-bar[aria-expanded="true"]'), /border-bottom-left-radius: 0;\s*border-bottom-right-radius: 0;/);
  // A pending readout is dotted as well as peach.
  assert.match(rule(".vol-readout.is-pending"), /text-decoration-line: underline;\s*text-decoration-style: dotted;\s*text-underline-offset: 3px;/);
  assert.match(
    css,
    /@media \(prefers-reduced-motion: reduce\) \{\s*\*,\s*\*::before,\s*\*::after \{\s*animation: none !important;\s*transition: none !important;\s*\}\s*\}/,
  );
  assert.equal(css.match(/prefers-reduced-motion/g).length, 1);
  // The toast empties once its slide-out is over.
  assert.equal(themeBlocks(css).macchiato.get("--motion-toast"), `${TOAST_SLIDE_OUT_MS / 1000}s`);
});

// --- Transport keys -----------------------------------------------------------

// Lets every promise that can settle now run its continuations.
const flush = () => new Promise((resolve) => setImmediate(resolve));

const accepts = (id) => () => Promise.resolve({ status: 202, json: () => Promise.resolve({ v: 1, command_id: id }) });
const refuses = (status, code, message) => () =>
  Promise.resolve({ status, json: () => Promise.resolve({ v: 1, error: { code, message } }) });
// A reply that waits for gate.open().
function gated(reply) {
  let open;
  const opened = new Promise((resolve) => {
    open = resolve;
  });
  return { open: () => open(), reply: (options) => opened.then(() => reply(options)) };
}

const RESTRICTED = "Spotify won't let PicoLoco control this device.";
const OTHER_TRACK = { title: "Another Track", artist: "Another Artist", cover_url: "", duration_ms: 200000 };

// A snapshot whose transport command is `id`, of `kind`, in `state`.
function withCommand(overrides, id, kind, state, error = null) {
  return snapshot({ ...overrides, commands: { transport: { id, kind, state, error }, volume: null, device: null } });
}

function liveTimers(env, ms) {
  return env.timeouts.filter((timer) => !timer.cleared && timer.ms === ms);
}

// Fires the one live timer of `ms` and lets whatever it started settle.
async function fire(env, ms) {
  const timers = liveTimers(env, ms);
  assert.equal(timers.length, 1, `exactly one ${ms} ms timer`);
  timers[0].cleared = true;
  await timers[0].callback();
  await flush();
}

function commandRequests(env) {
  return env.requests.filter((request) => request.url !== STATE_URL);
}

function busy(el) {
  return KEY_IDS.filter((id) => el[id].getAttribute("aria-busy") === "true");
}

function toast(el) {
  return { text: el.toastText.textContent, led: el.toastLed.className, visible: el.hwToast.classes.has("visible") };
}

function note(el) {
  return el.failureNote.hidden ? null : el.failureNote.textContent;
}

// A started console showing `first`, whose `key` was pressed and accepted as
// command `id`.
async function accepted(key, id, first = snapshot()) {
  const console = await started(first);
  const url = { btnPrev: "/api/prev", btnNext: "/api/next" }[key] ?? commandUrl(playPauseKind(first));
  console.env.repliesTo(url).push(accepts(id));
  console.el[key].click();
  await flush();
  return console;
}

test("keys are disabled before the first snapshot", () => {
  const doc = fakeDocument();
  const env = fakeEnv();
  env.replies.push(hangs());
  createConsole(doc, env).start();
  for (const id of KEY_IDS) {
    assert.equal(doc.el[id].disabled, true, id);
  }
});

test("all three keys work while playing or paused, only Play/Pause while idle", async () => {
  for (const status of ["playing", "paused"]) {
    const { el } = await started(snapshot({ status }));
    assert.deepEqual(KEY_IDS.map((id) => el[id].disabled), [false, false, false], status);
  }
  const { el } = await started(snapshot({ status: "idle", track: null, progress_ms: 0 }));
  assert.deepEqual(KEY_IDS.map((id) => el[id].disabled), [true, false, true]);
});

test("each new snapshot sets the keys again, so keys that were enabled are disabled when eligibility goes", async () => {
  const { el, env } = await started();
  assert.deepEqual(KEY_IDS.map((id) => el[id].disabled), [false, false, false]);
  env.replies.push(answers(snapshot({ status: "idle", track: null, progress_ms: 0 })));
  await nextPoll(env);
  assert.deepEqual(KEY_IDS.map((id) => el[id].disabled), [true, false, true], "idle on an active device");
  env.replies.push(answers(snapshot({ status: "auth_expired", track: null, progress_ms: 0, active_device_id: null, devices: [] })));
  await nextPoll(env);
  assert.deepEqual(KEY_IDS.map((id) => el[id].disabled), [true, true, true], "auth_expired");
});

test("keys need an active device that is not restricted, and a ready status", () => {
  const none = { prev: false, playPause: false, next: false };
  const device = snapshot().devices[0];
  assert.deepEqual(eligibility(null), none);
  assert.deepEqual(eligibility(snapshot({ devices: [] })), none);
  assert.deepEqual(eligibility(snapshot({ devices: [{ ...device, active: false }] })), none);
  assert.deepEqual(eligibility(snapshot({ devices: [{ ...device, restricted: true }] })), none);
  assert.deepEqual(eligibility(snapshot({ status: "idle", devices: [] })), none);
  // The first active device decides.
  const other = { ...device, id: "device-2", name: "Other", active: false };
  assert.deepEqual(eligibility(snapshot({ devices: [other, device] })), { prev: true, playPause: true, next: true });
  assert.equal(activeDevice(snapshot({ devices: [other, device] })), device);
  for (const status of ["starting", "unprovisioned", "auth_expired", "offline", "spotify_unavailable", "rate_limited", "no_active_device"]) {
    assert.deepEqual(eligibility(snapshot({ status })), none, status);
  }
});

test("Play/Pause shows the confirmed status: the pause face only while playing", async () => {
  const playing = await started();
  assert.ok(playing.el.btnPlayPause.classes.has("is-playing"));
  assert.equal(playing.el.btnPlayPause.getAttribute("aria-label"), "Pause");
  assert.equal(playing.el.btnPlayPause.getAttribute("title"), "Pause (Space)");
  for (const status of ["paused", "idle", "starting"]) {
    const { el } = await started(snapshot({ status }));
    assert.equal(el.btnPlayPause.classes.has("is-playing"), false, status);
    assert.equal(el.btnPlayPause.getAttribute("aria-label"), "Play", status);
    assert.equal(el.btnPlayPause.getAttribute("title"), "Play (Space)", status);
  }
  assert.deepEqual(playPauseFace(null), { playing: false, label: "Play", title: "Play (Space)" });
  assert.equal(playPauseKind(snapshot()), "pause");
  assert.equal(playPauseKind(snapshot({ status: "paused" })), "play");
  assert.equal(playPauseKind(null), "play");
});

test("a press sends its command, marks only its key pending and says Sending…", async () => {
  const { el, env } = await started(snapshot({ status: "paused" }));
  env.repliesTo("/api/play").push(hangs());
  el.btnPlayPause.click();
  const request = env.requests.at(-1);
  assert.equal(request.url, "/api/play");
  assert.equal(request.options.method, "POST");
  assert.equal(request.options.cache, "no-store");
  assert.deepEqual(busy(el), ["btnPlayPause"]);
  assert.deepEqual(toast(el), { text: "Sending…", led: "led led-peach", visible: true });
  // Pending changes nothing else on the key.
  assert.equal(el.btnPlayPause.getAttribute("aria-label"), "Play");
  assert.equal(el.btnPlayPause.classes.has("is-playing"), false);

  for (const [id, url] of [["btnPrev", "/api/prev"], ["btnNext", "/api/next"]]) {
    env.repliesTo(url).push(hangs());
    el[id].click();
    assert.equal(env.requests.at(-1).url, url);
    assert.deepEqual(busy(el), [id]);
  }
  assert.equal(commandUrl("pause"), "/api/pause");
});

test("an accepted command says it was sent and asks for a read at once", async () => {
  const { el, env } = await accepted("btnNext", 1);
  assert.deepEqual(toast(el), { text: "Sent — waiting for Spotify…", led: "led led-peach", visible: true });
  assert.deepEqual(busy(el), ["btnNext"], "accepted is not confirmed");
  assert.equal(pendingPolls(env).length, 0, "the 2.5 s read was replaced");
  assert.equal(liveTimers(env, 0).length, 1);
  assert.ok(liveTimers(env, COMMAND_TIMEOUT_MS).length === 0, "the POST's timeout was cleared");
});

test("a read requested while one is in flight follows it at once without overlapping", async () => {
  const { el, env } = await started();
  const read = gated(answers(snapshot()));
  env.replies.push(read.reply);
  const [scheduled] = pendingPolls(env);
  scheduled.cleared = true;
  const settled = scheduled.callback();
  env.repliesTo("/api/next").push(accepts(1));
  el.btnNext.click();
  await flush();
  assert.equal(liveTimers(env, 0).length, 0, "no second read while one is in flight");
  read.open();
  await settled;
  assert.equal(liveTimers(env, 0).length, 1, "the next read goes at once");
  assert.equal(pendingPolls(env).length, 0);
  env.replies.push(answers(snapshot()));
  await fire(env, 0);
  assert.equal(pendingPolls(env).length, 1, "then back to every 2.5 s");
});

test("a later snapshot that shows the change confirms Next with the new title", async () => {
  const { el, env } = await accepted("btnNext", 1);
  // Accepted but not done yet: still pending.
  env.replies.push(answers(withCommand({}, 1, "next", "queued")));
  await fire(env, 0);
  assert.deepEqual(busy(el), ["btnNext"]);
  env.replies.push(answers(withCommand({ track: OTHER_TRACK, progress_ms: 0 }, 1, "next", "done")));
  await nextPoll(env);
  assert.deepEqual(busy(el), []);
  assert.deepEqual(toast(el), { text: "Next: Another Track", led: "led led-green", visible: true });
  assert.equal(note(el), null);
  assert.equal(liveTimers(env, STILL_WAITING_MS).length + liveTimers(env, UNCONFIRMED_MS).length, 0);
});

test("done without the change shown keeps waiting", async () => {
  const { el, env } = await accepted("btnNext", 1);
  env.replies.push(answers(withCommand({ progress_ms: 170000 }, 1, "next", "done")));
  await fire(env, 0);
  assert.deepEqual(busy(el), ["btnNext"]);
  assert.equal(toast(el).text, "Sent — waiting for Spotify…");
});

test("Play, Pause and Previous each confirm by their own change", async () => {
  const play = await accepted("btnPlayPause", 1, snapshot({ status: "paused" }));
  play.env.replies.push(answers(withCommand({ status: "playing" }, 1, "play", "done")));
  await fire(play.env, 0);
  assert.deepEqual(toast(play.el), { text: "Playing", led: "led led-green", visible: true });
  assert.ok(play.el.btnPlayPause.classes.has("is-playing"), "the face follows the confirmed status");

  const pause = await accepted("btnPlayPause", 1);
  pause.env.replies.push(answers(withCommand({ status: "paused" }, 1, "pause", "done")));
  await fire(pause.env, 0);
  assert.deepEqual(toast(pause.el), { text: "Paused", led: "led led-green", visible: true });
  assert.equal(pause.el.btnPlayPause.getAttribute("aria-label"), "Play");

  // Spotify may restart the track on Previous.
  const prev = await accepted("btnPrev", 1);
  prev.env.replies.push(answers(withCommand({ progress_ms: 1000 }, 1, "prev", "done")));
  await fire(prev.env, 0);
  assert.deepEqual(toast(prev.el), { text: "Previous: Placeholder Track", led: "led led-green", visible: true });
});

test("on the same track, Next and Previous confirm only a restart beyond the margin", async () => {
  for (const [key, kind, action] of [["btnNext", "next", "Next"], ["btnPrev", "prev", "Previous"]]) {
    // The snapshot arrived at 0 s and the press comes 1.5 s later, 169.5 s
    // into the track by the console's estimate.
    const { el, env } = await started();
    env.nowMs = 1500;
    env.repliesTo(`/api/${kind}`).push(accepts(1));
    el[key].click();
    await flush();

    // Done, but no newer poll has landed: the same progress, 2 s older.
    env.replies.push(answers(withCommand({ age_ms: 2000 }, 1, kind, "done")));
    await fire(env, 0);
    assert.deepEqual(busy(el), [key], `${kind}: a stale snapshot is no jump back`);

    // A newer poll 1.9 s behind the estimate is drift, not a restart.
    env.replies.push(answers(withCommand({ progress_ms: 167600 }, 1, kind, "done")));
    await nextPoll(env);
    assert.deepEqual(busy(el), [key], `${kind}: drift within the margin`);
    assert.equal(toast(el).text, "Sent — waiting for Spotify…", kind);

    env.replies.push(answers(withCommand({ progress_ms: 1200, age_ms: 300 }, 1, kind, "done")));
    await nextPoll(env);
    assert.deepEqual(busy(el), [], kind);
    assert.deepEqual(toast(el), { text: `${action}: Placeholder Track`, led: "led led-green", visible: true });
  }
});

test("the press baseline adds the time since the snapshot arrived, not since the page loaded", async () => {
  // The snapshot arrives 600 s after the page loaded and Next comes 1.5 s
  // later, 169.5 s into the track by the console's estimate. A same-track
  // snapshot 2 s further on is no restart.
  const next = await started(snapshot(), { at: 600000 });
  next.env.nowMs = 601500;
  next.env.repliesTo("/api/next").push(accepts(1));
  next.el.btnNext.click();
  await flush();
  next.env.replies.push(answers(withCommand({ progress_ms: 170000 }, 1, "next", "done")));
  await fire(next.env, 0);
  assert.deepEqual(busy(next.el), ["btnNext"]);
  assert.equal(toast(next.el).text, "Sent — waiting for Spotify…");

  // Previous comes 5 s after a snapshot 1 s into the track: a restart to
  // 0.5 s is more than the margin before the 6 s estimate.
  const prev = await started(snapshot({ progress_ms: 1000 }), { at: 600000 });
  prev.env.nowMs = 605000;
  prev.env.repliesTo("/api/prev").push(accepts(1));
  prev.el.btnPrev.click();
  await flush();
  prev.env.replies.push(answers(withCommand({ progress_ms: 500 }, 1, "prev", "done")));
  await fire(prev.env, 0);
  assert.deepEqual(busy(prev.el), []);
  assert.equal(toast(prev.el).text, "Previous: Placeholder Track");
});

test("still pending after 3 s says so, and after 10 s it fails as unconfirmed", async () => {
  const { el, env } = await accepted("btnNext", 1);
  await fire(env, STILL_WAITING_MS);
  assert.deepEqual(toast(el), { text: "Still waiting for Spotify…", led: "led led-peach", visible: true });
  assert.deepEqual(busy(el), ["btnNext"]);
  await fire(env, UNCONFIRMED_MS);
  const text = "Next didn't go through — Spotify didn't confirm it.";
  assert.deepEqual(busy(el), []);
  assert.equal(note(el), text);
  assert.deepEqual(toast(el), { text, led: "led led-red", visible: true });

  // The note outlasts its toast.
  await fire(env, TOAST_MS);
  assert.equal(toast(el).visible, false);
  assert.equal(note(el), text);
});

test("a refused command clears pending at once and shows the Pico's message", async () => {
  const { el, env } = await started();
  env.repliesTo("/api/prev").push(refuses(409, "RESTRICTED_DEVICE", RESTRICTED));
  el.btnPrev.click();
  await flush();
  const text = `Previous didn't go through — ${RESTRICTED}`;
  assert.deepEqual(busy(el), []);
  assert.equal(note(el), text);
  assert.deepEqual(toast(el), { text, led: "led led-red", visible: true });
  assert.equal(liveTimers(env, STILL_WAITING_MS).length + liveTimers(env, UNCONFIRMED_MS).length, 0);
  assert.equal(liveTimers(env, 0).length, 0, "no read is requested");
});

test("a command with no usable answer says PicoLoco didn't answer", async () => {
  const replying = (status, body) => () => Promise.resolve({ status, json: () => Promise.resolve(body) });
  const replies = [
    rejects(),
    notJson(),
    () => Promise.resolve({ status: 503, json: () => Promise.reject(new SyntaxError("Unexpected token")) }),
    failsWith(500),
    replying(200, { v: 1, command_id: 3 }),
    replying(202, { v: 1, command_id: "3" }),
    replying(202, { v: 2, command_id: 3 }),
    replying(202, null),
    refuses(503, "STARTING", ""),
  ];
  for (const reply of replies) {
    const { el, env } = await started();
    env.repliesTo("/api/next").push(reply);
    el.btnNext.click();
    await flush();
    assert.equal(note(el), "Next didn't go through — PicoLoco didn't answer.");
    assert.deepEqual(busy(el), []);
  }
});

test("a command with no answer within 5 s is abandoned", async () => {
  const { el, env } = await started();
  env.repliesTo("/api/pause").push(hangs());
  el.btnPlayPause.click();
  await flush();
  await fire(env, COMMAND_TIMEOUT_MS);
  assert.ok(env.requests.at(-1).options.signal.aborted);
  assert.equal(note(el), "Pause didn't go through — PicoLoco didn't answer.");
  assert.deepEqual(busy(el), []);
});

test("a snapshot that shows the command failed reports its message", async () => {
  const { el, env } = await accepted("btnNext", 4);
  const error = { code: "NO_ACTIVE_DEVICE", message: "Spotify has no active device." };
  env.replies.push(answers(withCommand({}, 4, "next", "failed", error)));
  await fire(env, 0);
  const text = "Next didn't go through — Spotify has no active device.";
  assert.deepEqual(busy(el), []);
  assert.equal(note(el), text);
  assert.deepEqual(toast(el), { text, led: "led led-red", visible: true });
});

const REJECTED = { code: "UPSTREAM_REJECTED", message: "Spotify didn't accept it." };

test("a second Play/Pause press while its first is unconfirmed sends the opposite command", async () => {
  // Spotify shows a pause seconds after it acts on it; another pause in that
  // window would be refused, so each press undoes the pending one.
  const { el, env } = await accepted("btnPlayPause", 1);
  env.repliesTo("/api/play").push(accepts(2));
  el.btnPlayPause.click();
  await flush();
  env.repliesTo("/api/pause").push(accepts(3));
  el.btnPlayPause.click();
  await flush();
  assert.deepEqual(
    commandRequests(env).map((request) => request.url),
    ["/api/pause", "/api/play", "/api/pause"],
  );
  assert.equal(el.btnPlayPause.getAttribute("aria-label"), "Pause", "the face still follows the confirmed status");
});

test("a pause Spotify rejects is confirmed once the state shows paused, without a note", async () => {
  const { el, env } = await accepted("btnPlayPause", 1);
  // Refused, as a pause of a paused player is, while the snapshot still
  // shows playing: it keeps waiting.
  env.replies.push(answers(withCommand({}, 1, "pause", "failed", REJECTED)));
  await fire(env, 0);
  assert.deepEqual(busy(el), ["btnPlayPause"]);
  assert.equal(note(el), null);
  env.replies.push(answers(withCommand({ status: "paused" }, 1, "pause", "failed", REJECTED)));
  await nextPoll(env);
  assert.deepEqual(busy(el), []);
  assert.deepEqual(toast(el), { text: "Paused", led: "led led-green", visible: true });
  assert.equal(note(el), null);
});

test("a rejected play whose state never shows fails at the deadline with the refusal", async () => {
  const { el, env } = await accepted("btnPlayPause", 1, snapshot({ status: "paused" }));
  env.replies.push(answers(withCommand({ status: "paused" }, 1, "play", "failed", REJECTED)));
  await fire(env, 0);
  assert.deepEqual(busy(el), ["btnPlayPause"]);
  await fire(env, UNCONFIRMED_MS);
  const text = "Play didn't go through — Spotify didn't accept it.";
  assert.deepEqual(busy(el), []);
  assert.equal(note(el), text);
  assert.deepEqual(toast(el), { text, led: "led led-red", visible: true });
});

test("other failures still fail at once: a rejected Next, or a pause on a restricted device", async () => {
  const next = await accepted("btnNext", 4);
  next.env.replies.push(answers(withCommand({}, 4, "next", "failed", REJECTED)));
  await fire(next.env, 0);
  assert.deepEqual(busy(next.el), []);
  assert.equal(note(next.el), "Next didn't go through — Spotify didn't accept it.");

  const pause = await accepted("btnPlayPause", 4);
  const restricted = { code: "RESTRICTED_DEVICE", message: RESTRICTED };
  pause.env.replies.push(answers(withCommand({}, 4, "pause", "failed", restricted)));
  await fire(pause.env, 0);
  assert.deepEqual(busy(pause.el), []);
  assert.equal(note(pause.el), `Pause didn't go through — ${RESTRICTED}`);
});

test("a higher command ID supersedes the pending one with no toast and no note", async () => {
  const { el, env } = await accepted("btnNext", 4);
  env.replies.push(answers(withCommand({}, 5, "pause", "queued")));
  await fire(env, 0);
  assert.deepEqual(busy(el), []);
  assert.equal(toast(el).text, "Sent — waiting for Spotify…");
  assert.equal(note(el), null);
  assert.equal(liveTimers(env, UNCONFIRMED_MS).length, 0);
});

test("the failure note stays until this console's next confirmed command", async () => {
  const { el, env } = await started();
  env.repliesTo("/api/next").push(refuses(404, "NO_ACTIVE_DEVICE", "Spotify has no active device."));
  el.btnNext.click();
  await flush();
  const text = note(el);
  assert.ok(text);

  // Neither a new press nor a superseded command clears it.
  env.repliesTo("/api/next").push(accepts(1));
  el.btnNext.click();
  await flush();
  env.replies.push(answers(withCommand({}, 2, "next", "queued")));
  await fire(env, 0);
  assert.equal(note(el), text);

  env.repliesTo("/api/next").push(accepts(3));
  el.btnNext.click();
  await flush();
  env.replies.push(answers(withCommand({ track: OTHER_TRACK }, 3, "next", "done")));
  await fire(env, 0);
  assert.equal(note(el), null);
});

test("the latest press replaces the pending one and a late reply to the older is ignored", async () => {
  const { el, env } = await started();
  const older = gated(accepts(1));
  env.repliesTo("/api/next").push(older.reply);
  el.btnNext.click();
  env.repliesTo("/api/prev").push(accepts(2));
  el.btnPrev.click();
  await flush();
  assert.deepEqual(busy(el), ["btnPrev"]);
  assert.equal(liveTimers(env, STILL_WAITING_MS).length, 1, "the older press's timers stopped");
  assert.equal(liveTimers(env, UNCONFIRMED_MS).length, 1);

  older.open();
  await flush();
  assert.deepEqual(busy(el), ["btnPrev"]);
  // Had the late reply taken over, command 2 would supersede it silently.
  env.replies.push(answers(withCommand({ track: OTHER_TRACK }, 2, "prev", "done")));
  await fire(env, 0);
  assert.equal(toast(el).text, "Previous: Another Track");
});

test("a late refusal of a replaced press shows nothing", async () => {
  const { el, env } = await started();
  const older = gated(refuses(409, "RESTRICTED_DEVICE", RESTRICTED));
  env.repliesTo("/api/next").push(older.reply);
  el.btnNext.click();
  env.repliesTo("/api/prev").push(accepts(2));
  el.btnPrev.click();
  await flush();
  older.open();
  await flush();
  assert.equal(note(el), null);
  assert.deepEqual(busy(el), ["btnPrev"]);
});

test("Space, ArrowLeft and ArrowRight press the keys and prevent the default", async () => {
  const { doc, el, env } = await started();
  for (const [init, url] of [
    [{ key: " ", code: "Space" }, "/api/pause"],
    [{ key: "ArrowLeft", code: "ArrowLeft" }, "/api/prev"],
    [{ key: "ArrowRight", code: "ArrowRight" }, "/api/next"],
  ]) {
    env.repliesTo(url).push(hangs());
    const event = doc.keydown(init);
    assert.ok(event.defaultPrevented, init.key);
    assert.equal(env.requests.at(-1).url, url);
  }
  assert.deepEqual(busy(el), ["btnNext"]);
});

test("shortcuts are ignored with a modifier, on repeat and while typing", async () => {
  const { doc, env } = await started();
  const space = { key: " ", code: "Space" };
  for (const init of [{ ctrlKey: true }, { metaKey: true }, { altKey: true }, { repeat: true }]) {
    const event = doc.keydown({ ...space, ...init });
    assert.equal(event.defaultPrevented, false, JSON.stringify(init));
  }
  for (const tag of ["INPUT", "TEXTAREA", "SELECT"]) {
    doc.activeElement = new FakeElement([], tag);
    assert.equal(doc.keydown({ key: "ArrowRight", code: "ArrowRight" }).defaultPrevented, false, tag);
  }
  doc.activeElement = new FakeElement();
  doc.activeElement.isContentEditable = true;
  assert.equal(doc.keydown(space).defaultPrevented, false);
  doc.activeElement = doc.body;
  assert.equal(doc.keydown({ key: "a", code: "KeyA" }).defaultPrevented, false);
  assert.deepEqual(commandRequests(env), []);
});

test("a focused button keeps Space for its own click; the arrows still work", async () => {
  const { doc, el, env } = await started();
  doc.activeElement = el.btnNext;
  assert.equal(doc.keydown({ key: " ", code: "Space" }).defaultPrevented, false);
  assert.deepEqual(commandRequests(env), []);
  env.repliesTo("/api/prev").push(hangs());
  assert.ok(doc.keydown({ key: "ArrowLeft", code: "ArrowLeft" }).defaultPrevented);
  assert.equal(env.requests.at(-1).url, "/api/prev");
});

test("a disabled key sends nothing, by click or shortcut, and leaves the shortcut's default alone", async () => {
  const { doc, el, env } = await started(snapshot({ status: "idle", track: null, progress_ms: 0 }));
  el.btnNext.click(1);
  for (const init of [{ key: "ArrowRight", code: "ArrowRight" }, { key: "ArrowLeft", code: "ArrowLeft" }]) {
    assert.equal(doc.keydown(init).defaultPrevented, false, init.key);
  }
  assert.deepEqual(commandRequests(env), []);
  assert.deepEqual(busy(el), []);

  // Before the first snapshot every key is disabled, so Space scrolls too.
  const fresh = fakeDocument();
  const freshEnv = fakeEnv();
  freshEnv.replies.push(hangs());
  createConsole(fresh, freshEnv).start();
  assert.equal(fresh.keydown({ key: " ", code: "Space" }).defaultPrevented, false);
  assert.deepEqual(commandRequests(freshEnv), []);
});

test("a pointer click blurs its key, so Space then presses Play/Pause; a keyboard click keeps focus", async () => {
  const { doc, el, env } = await started();
  // As in Chromium, the pointer focuses the key before its click.
  env.repliesTo("/api/next").push(hangs());
  el.btnNext.focus();
  el.btnNext.click(1);
  assert.equal(env.requests.at(-1).url, "/api/next");
  assert.equal(doc.activeElement, doc.body);
  env.repliesTo("/api/pause").push(hangs());
  assert.ok(doc.keydown({ key: " ", code: "Space" }).defaultPrevented);
  assert.equal(env.requests.at(-1).url, "/api/pause");
  assert.deepEqual(busy(el), ["btnPlayPause"]);

  // Enter or Space on a focused key clicks it with detail 0, and focus stays.
  env.repliesTo("/api/prev").push(hangs());
  el.btnPrev.focus();
  el.btnPrev.click(0);
  assert.equal(env.requests.at(-1).url, "/api/prev");
  assert.equal(doc.activeElement, el.btnPrev);
  assert.equal(doc.keydown({ key: " ", code: "Space" }).defaultPrevented, false, "the focused key keeps Space");
  assert.equal(env.requests.at(-1).url, "/api/prev");
});

test("shortcutFor maps keys only outside forms and without modifiers", () => {
  const body = { tagName: "BODY" };
  assert.equal(shortcutFor({ key: " ", code: "Space" }, body), "playPause");
  assert.equal(shortcutFor({ key: " ", code: "" }, body), "playPause");
  assert.equal(shortcutFor({ key: "ArrowLeft" }, body), "prev");
  assert.equal(shortcutFor({ key: "ArrowRight" }, null), "next");
  assert.equal(shortcutFor({ key: "ArrowRight", shiftKey: true }, body), "next");
  assert.equal(shortcutFor({ key: "Enter" }, body), null);
  assert.equal(shortcutFor({ key: " ", code: "Space" }, { tagName: "button" }), null);
  assert.equal(shortcutFor({ key: "ArrowRight" }, { tagName: "BUTTON" }), "next");
  assert.equal(shortcutFor({ key: "ArrowRight" }, { tagName: "input" }), null);
  assert.equal(shortcutFor({ key: "ArrowRight" }, { tagName: "DIV", isContentEditable: true }), null);
  assert.equal(shortcutFor({ key: "t" }, body), "theme");
  assert.equal(shortcutFor({ key: "t" }, { tagName: "textarea" }), null);
  for (const modifier of ["ctrlKey", "metaKey", "altKey", "repeat"]) {
    assert.equal(shortcutFor({ key: "ArrowLeft", [modifier]: true }, body), null, modifier);
    assert.equal(shortcutFor({ key: "T", [modifier]: true }, body), null, modifier);
  }
});

test("one toast at a time: a newer one replaces the text and tone and restarts the timer", async () => {
  const { el, env } = await started();
  env.repliesTo("/api/next").push(accepts(1));
  el.btnNext.click();
  assert.equal(toast(el).text, "Sending…");
  const first = liveTimers(env, TOAST_MS);
  assert.equal(first.length, 1);
  await flush();
  assert.equal(toast(el).text, "Sent — waiting for Spotify…");
  assert.ok(first[0].cleared, "the first toast's timer was restarted");
  await fire(env, TOAST_MS);
  assert.equal(toast(el).visible, false);
});

test("confirmation follows the spec's order and rules", () => {
  const baseline = baselineOf(snapshot(), 2000);
  assert.deepEqual(baseline, { trackKey: trackKey(snapshot().track), progressMs: 170000 });
  assert.equal(trackKey(null), "");
  assert.equal(trackKey(OTHER_TRACK), "Another Track\u0000Another Artist\u0000200000\u0000");
  const pending = (kind, id = 3) => ({ kind, id, baseline });

  // Play and pause.
  assert.equal(showsChange(snapshot({ status: "playing" }), pending("play")), true);
  assert.equal(showsChange(snapshot({ status: "paused" }), pending("play")), false);
  assert.equal(showsChange(snapshot({ status: "paused" }), pending("pause")), true);
  assert.equal(showsChange(snapshot({ status: "idle", track: null }), pending("pause")), true);
  assert.equal(showsChange(snapshot({ status: "playing" }), pending("pause")), false);
  // Next and prev: another track, or the same one restarted, its estimated
  // position more than RESTART_MARGIN_MS before the baseline's.
  const restartBelow = baseline.progressMs - RESTART_MARGIN_MS;
  assert.equal(showsChange(snapshot({ track: OTHER_TRACK }), pending("next")), true);
  assert.equal(showsChange(snapshot({ track: null, status: "idle" }), pending("next")), true);
  assert.equal(showsChange(snapshot({ progress_ms: restartBelow - 1 }), pending("prev")), true);
  assert.equal(showsChange(snapshot({ progress_ms: restartBelow }), pending("prev")), false, "drift up to the margin");
  assert.equal(showsChange(snapshot({ progress_ms: 169999 }), pending("prev")), false);
  // The snapshot's side is an estimate too: its age counts while playing.
  assert.equal(showsChange(snapshot({ progress_ms: restartBelow - 1000, age_ms: 999 }), pending("prev")), true);
  assert.equal(showsChange(snapshot({ progress_ms: restartBelow - 1000, age_ms: 1000 }), pending("prev")), false);
  const pausedEarlier = snapshot({ status: "paused", progress_ms: restartBelow - 1, age_ms: 5000 });
  assert.equal(showsChange(pausedEarlier, pending("prev")), true, "a paused position does not advance");
  assert.equal(showsChange(snapshot({ track: OTHER_TRACK, status: "starting" }), pending("next")), false);
  // An episode never confirms next or prev.
  const episode = { trackKey: "", progressMs: 0 };
  assert.equal(showsChange(snapshot({ track: null, progress_ms: 0 }), { kind: "next", baseline: episode }), false);

  const command = (id, state, error = null) => withCommand({ track: OTHER_TRACK }, id, "next", state, error);
  assert.deepEqual(outcomeOf(command(3, "done"), pending("next")), { kind: "confirmed" });
  assert.deepEqual(outcomeOf(command(3, "sent"), pending("next")), { kind: "waiting" });
  assert.deepEqual(outcomeOf(command(3, "failed", { code: "OFFLINE", message: "PicoLoco can't reach the internet." }), pending("next")), {
    kind: "failed",
    message: "PicoLoco can't reach the internet.",
  });
  assert.deepEqual(outcomeOf(command(3, "failed"), pending("next")), { kind: "failed", message: "Spotify didn't confirm it." });
  assert.deepEqual(outcomeOf(command(4, "done"), pending("next")), { kind: "superseded" });
  assert.deepEqual(outcomeOf(command(2, "done"), pending("next")), { kind: "waiting" });
  assert.deepEqual(outcomeOf(snapshot(), pending("next")), { kind: "waiting" });
  assert.deepEqual(outcomeOf(command(3, "done"), pending("next", null)), { kind: "waiting" }, "not accepted yet");
});

test("outcome copy names the action and the track", () => {
  assert.equal(failureText("play", "Spotify didn't accept it."), "Play didn't go through — Spotify didn't accept it.");
  assert.equal(failureText("prev", "x"), "Previous didn't go through — x");
  assert.equal(confirmedText("play", snapshot()), "Playing");
  assert.equal(confirmedText("pause", snapshot()), "Paused");
  assert.equal(confirmedText("next", snapshot()), "Next: Placeholder Track");
  assert.equal(confirmedText("prev", snapshot()), "Previous: Placeholder Track");
  assert.equal(confirmedText("next", snapshot({ track: null })), "Next");
  assert.equal(confirmedText("prev", snapshot({ track: null })), "Previous");
});

test("sendCommand answers an id only for a v1 202 with an integer command_id", async () => {
  const env = fakeEnv();
  env.repliesTo("/api/next").push(accepts(7), refuses(429, "RATE_LIMITED", "Spotify asked PicoLoco to slow down."), rejects());
  assert.deepEqual(await sendCommand(env, "next"), { id: 7 });
  assert.deepEqual(await sendCommand(env, "next"), { message: "Spotify asked PicoLoco to slow down." });
  assert.deepEqual(await sendCommand(env, "next"), { message: "PicoLoco didn't answer." });
  assert.ok(env.timeouts.filter((timer) => timer.ms === COMMAND_TIMEOUT_MS).every((timer) => timer.cleared));
});

// --- Devices ------------------------------------------------------------------

const SPEAKER = snapshot().devices[0];
const PHONE = { id: "device-2", name: "Placeholder Phone", type: "Smartphone", active: false, restricted: false, supports_volume: false };
const KITCHEN = { id: "device-3", name: "Kitchen Speaker", type: "Speaker", active: false, restricted: true, supports_volume: false };
// The playing speaker, then the phone, then the restricted kitchen speaker.
const LISTED = snapshot({ devices: [SPEAKER, PHONE, KITCHEN] });
const NO_ACTIVE_DEVICE = "Spotify has no active device.";

function cards(el) {
  return el.deviceGrid.children;
}

// What a card shows and says about itself.
function face(card) {
  const [icon, info, led, lock] = card.children;
  const [name, meta] = info.children;
  return {
    icon: icon.innerHTML,
    name: name.textContent,
    meta: meta.textContent,
    led: led.hidden ? null : led.className,
    lock: !lock.hidden,
    pressed: card.getAttribute("aria-pressed"),
    busy: card.getAttribute("aria-busy"),
    disabled: card.disabled,
  };
}

function metaOf(card) {
  return face(card).meta;
}

// A snapshot of `overrides` whose device command is `id` in `state`.
function withTransfer(overrides, id, state, error = null) {
  return snapshot({
    devices: [SPEAKER, PHONE, KITCHEN],
    ...overrides,
    commands: { transport: null, volume: null, device: { id, kind: "device", state, error } },
  });
}

// PHONE active instead of SPEAKER.
const ON_PHONE = { devices: [{ ...SPEAKER, active: false }, { ...PHONE, active: true }, KITCHEN], active_device_id: PHONE.id };

function deviceRequests(env) {
  return env.requests.filter((request) => request.url.startsWith("/api/device"));
}

// A started console showing LISTED whose tap on the phone was accepted as
// command `id`.
async function transferring(id = 1) {
  const console = await started(LISTED);
  console.env.repliesTo(deviceUrl(PHONE.id)).push(accepts(id));
  cards(console.el)[1].click();
  await flush();
  return console;
}

test("the Devices card says Looking for devices… before the first snapshot and while starting", async () => {
  const doc = fakeDocument();
  const env = fakeEnv();
  env.replies.push(hangs());
  createConsole(doc, env).start();
  for (const el of [doc.el, (await started(snapshot({ status: "starting", devices: [SPEAKER] }))).el]) {
    assert.equal(el.deviceState.textContent, "Looking for devices…");
    assert.equal(el.deviceState.hidden, false);
    assert.equal(el.deviceCountBadge.textContent, "");
    assert.equal(cards(el).length, 0);
  }
});

test("with no devices the card says how to find one and the badge says 0 available", async () => {
  const { el, env } = await started(IDLE);
  assert.equal(el.deviceState.textContent, "No devices found — open Spotify on your phone, computer, or speaker.");
  assert.equal(el.deviceState.hidden, false);
  assert.equal(el.deviceCountBadge.textContent, "0 available");
  assert.equal(cards(el).length, 0);

  // Cards that were shown go when the devices do.
  env.replies.push(answers(LISTED));
  await nextPoll(env);
  assert.equal(cards(el).length, 3);
  env.replies.push(answers(IDLE));
  await nextPoll(env);
  assert.equal(cards(el).length, 0);
  assert.equal(el.deviceState.hidden, false);
});

test("each device gets a card in snapshot order with its icon, name, meta and LED or lock", async () => {
  const { el } = await started(LISTED);
  assert.equal(el.deviceState.hidden, true);
  assert.equal(el.deviceCountBadge.textContent, "3 available");
  assert.equal(cards(el).length, 3);
  for (const card of cards(el)) {
    assert.equal(card.tagName, "BUTTON");
    assert.equal(card.type, "button");
    assert.equal(card.className, "device-card");
  }
  assert.deepEqual(cards(el).map(face), [
    { icon: DEVICE_ICONS.speaker, name: "Placeholder Speaker", meta: "Active", led: "led led-green", lock: false, pressed: "true", busy: null, disabled: false },
    { icon: DEVICE_ICONS.phone, name: "Placeholder Phone", meta: "Smartphone", led: "led led-off", lock: false, pressed: "false", busy: null, disabled: false },
    { icon: DEVICE_ICONS.speaker, name: "Kitchen Speaker", meta: "Restricted", led: null, lock: true, pressed: "false", busy: null, disabled: false },
  ]);
  const [, info, led, lock] = cards(el)[2].children;
  assert.equal(lock.innerHTML, LOCK_ICON);
  assert.equal(lock.getAttribute("aria-hidden"), "true");
  assert.equal(led.getAttribute("aria-hidden"), "true");
  assert.equal(cards(el)[2].children[0].getAttribute("aria-hidden"), "true");
  assert.equal(info.children[0].className, "device-name");
  assert.equal(info.children[1].className, "device-meta");
});

test("a restricted card is aria-disabled and described by a hidden line saying it can't be controlled from here", async () => {
  const kitchenOnly = { ...KITCHEN, name: "Kitchen" };
  const { el, env } = await started(snapshot({ devices: [SPEAKER, PHONE, kitchenOnly] }));
  const kitchen = cards(el)[2];
  const described = (card) => {
    const id = card.getAttribute("aria-describedby");
    const parts = [...card.walk()].filter((part) => id !== null && part.id === id);
    assert.ok(parts.length <= 1);
    return parts.length === 0 ? null : { text: parts[0].textContent, hidden: parts[0].hidden };
  };
  assert.equal(kitchen.getAttribute("aria-disabled"), "true");
  assert.deepEqual(described(kitchen), { text: "Kitchen can't be controlled from here.", hidden: true });
  // The card shows and is named as before: its name and Restricted.
  assert.deepEqual(face(kitchen), {
    icon: DEVICE_ICONS.speaker,
    name: "Kitchen",
    meta: "Restricted",
    led: null,
    lock: true,
    pressed: "false",
    busy: null,
    disabled: false,
  });
  assert.equal(kitchen.children[1].children.length, 2, "the line is no part of the name");
  // Ids are unique, and only a restricted card has the two attributes.
  const ids = cards(el).map((card) => card.children[4].id);
  assert.equal(new Set(ids).size, ids.length);
  for (const card of cards(el).slice(0, 2)) {
    assert.equal(card.hasAttribute("aria-disabled"), false);
    assert.equal(described(card), null);
  }

  // The line follows the name, and goes with the restriction.
  env.replies.push(answers(snapshot({ devices: [SPEAKER, PHONE, { ...kitchenOnly, name: "Kitchen Radio" }] })));
  await nextPoll(env);
  assert.deepEqual(described(kitchen), { text: "Kitchen Radio can't be controlled from here.", hidden: true });
  env.replies.push(answers(snapshot({ devices: [SPEAKER, PHONE, { ...kitchenOnly, restricted: false }] })));
  await nextPoll(env);
  assert.equal(kitchen.hasAttribute("aria-disabled"), false);
  assert.equal(described(kitchen), null);
});

test("each type gets its icon, in any case, and anything else is a speaker", () => {
  const expected = {
    Computer: "computer",
    computer: "computer",
    Smartphone: "phone",
    TV: "tv",
    AVR: "avr",
    CastAudio: "cast",
    CastVideo: "cast",
    castaudio: "cast",
    Speaker: "speaker",
    Tablet: "speaker",
    GameConsole: "speaker",
    "": "speaker",
  };
  for (const [type, icon] of Object.entries(expected)) {
    assert.equal(deviceIcon(type), icon, type);
  }
  assert.equal(deviceIcon(undefined), "speaker");
  assert.equal(deviceIcon(7), "speaker");
  assert.deepEqual(Object.keys(DEVICE_ICONS).sort(), ["avr", "cast", "computer", "phone", "speaker", "tv"]);
  for (const svg of [...Object.values(DEVICE_ICONS), LOCK_ICON]) {
    assert.match(svg, /^<svg [^>]*viewBox="0 0 24 24"[^>]*>.*<\/svg>$/);
  }
});

test("cards are disabled unless the status lets a device be picked, and without an ID unless active", async () => {
  const selectable = ["idle", "no_active_device", "paused", "playing", "spotify_unavailable"];
  for (const status of [...selectable, "offline", "rate_limited", UNREACHABLE]) {
    const { el } = await started(snapshot({ status, devices: [SPEAKER, PHONE, KITCHEN] }));
    const enabled = selectable.includes(status);
    assert.deepEqual(cards(el).map((card) => card.disabled), [!enabled, !enabled, !enabled], status);
    assert.equal(canSelect(snapshot({ status })), enabled, status);
  }
  // Unprovisioned or not authorized, the Pico lists none.
  for (const status of ["auth_expired", "unprovisioned"]) {
    const { el } = await started(snapshot({ status, devices: [SPEAKER, PHONE, KITCHEN] }));
    assert.equal(cards(el).length, 0, status);
    assert.equal(canSelect(snapshot({ status })), false, status);
  }
  assert.equal(canSelect(null), false);

  const noId = { ...PHONE, id: "" };
  const { el } = await started(snapshot({ devices: [{ ...SPEAKER, id: "" }, noId] }));
  assert.deepEqual(cards(el).map((card) => card.disabled), [false, true], "only the active one is enabled");
});

test("a tap on a restricted card only says it can't be controlled", async () => {
  const { el, env } = await started(LISTED);
  cards(el)[2].click(1);
  assert.deepEqual(toast(el), { text: "Kitchen Speaker can't be controlled from here.", led: "led led-mauve", visible: true });
  assert.deepEqual(deviceRequests(env), []);
  assert.deepEqual(cards(el).map(face).map((card) => card.pressed), ["true", "false", "false"]);
  assert.equal(face(cards(el)[2]).busy, null);
});

test("a tap on the active card, the pending target or a disabled card does nothing", async () => {
  const { el, env } = await started(LISTED);
  const before = toast(el);
  cards(el)[0].click();
  assert.deepEqual(toast(el), before);
  assert.deepEqual(deviceRequests(env), []);

  env.repliesTo(deviceUrl(PHONE.id)).push(hangs());
  cards(el)[1].click();
  const switching = toast(el);
  assert.equal(deviceRequests(env).length, 1);
  cards(el)[1].click();
  assert.equal(deviceRequests(env).length, 1, "the pending target again");
  assert.deepEqual(toast(el), switching);

  const offline = await started(snapshot({ status: "offline", devices: [SPEAKER, PHONE, KITCHEN] }));
  for (const card of cards(offline.el)) {
    card.click();
  }
  assert.deepEqual(deviceRequests(offline.env), []);
  assert.equal(offline.el.toastText.textContent, "");
});

test("a tap marks the card Connecting…, says Switching to <name>… and posts the transfer", async () => {
  const { el, env } = await started(LISTED);
  env.repliesTo(deviceUrl(PHONE.id)).push(hangs());
  cards(el)[1].click();
  const request = deviceRequests(env)[0];
  assert.equal(request.url, "/api/device?id=device-2");
  assert.equal(request.options.method, "POST");
  assert.equal(request.options.cache, "no-store");
  assert.deepEqual(face(cards(el)[1]), {
    icon: DEVICE_ICONS.phone,
    name: "Placeholder Phone",
    meta: "Connecting…",
    led: "led led-peach",
    lock: false,
    pressed: "false",
    busy: "true",
    disabled: false,
  });
  assert.equal(face(cards(el)[0]).meta, "Active", "the active card stays Active");
  assert.deepEqual(toast(el), { text: "Switching to Placeholder Phone…", led: "led led-peach", visible: true });

  // Without an answer within 5 s the POST is abandoned and the tap fails.
  await fire(env, COMMAND_TIMEOUT_MS);
  assert.ok(request.options.signal.aborted);
  assert.deepEqual(toast(el), { text: "Couldn't switch to Placeholder Phone — PicoLoco didn't answer.", led: "led led-red", visible: true });
  assert.equal(metaOf(cards(el)[1]), "Smartphone");
});

test("the transfer's ID is URL-encoded", async () => {
  const odd = { ...PHONE, id: "a b/c?d&e=f#g\"h" };
  assert.equal(deviceUrl(odd.id), "/api/device?id=a%20b%2Fc%3Fd%26e%3Df%23g%22h");
  const { el, env } = await started(snapshot({ devices: [SPEAKER, odd] }));
  env.repliesTo(deviceUrl(odd.id)).push(hangs());
  cards(el)[1].click();
  assert.equal(deviceRequests(env)[0].url, "/api/device?id=a%20b%2Fc%3Fd%26e%3Df%23g%22h");
});

test("an accepted transfer asks for a read at once and keeps waiting", async () => {
  const { el, env } = await transferring(1);
  assert.equal(pendingPolls(env).length, 0, "the 2.5 s read was replaced");
  assert.equal(liveTimers(env, 0).length, 1);
  assert.equal(liveTimers(env, COMMAND_TIMEOUT_MS).length, 0, "the POST's timeout was cleared");
  assert.equal(toast(el).text, "Switching to Placeholder Phone…");
  env.replies.push(answers(withTransfer({}, 1, "sent")));
  await fire(env, 0);
  assert.equal(metaOf(cards(el)[1]), "Connecting…");
  assert.equal(face(cards(el)[0]).pressed, "true");
});

test("a snapshot with its command done and the target active confirms Playing on <name>", async () => {
  const { el, env } = await transferring(1);
  const renamed = { ...ON_PHONE, devices: [ON_PHONE.devices[0], { ...ON_PHONE.devices[1], name: "Phone, Renamed" }, KITCHEN] };
  env.replies.push(answers(withTransfer(renamed, 1, "done")));
  await fire(env, 0);
  assert.deepEqual(toast(el), { text: "Playing on Phone, Renamed", led: "led led-green", visible: true });
  assert.deepEqual(face(cards(el)[1]), {
    icon: DEVICE_ICONS.phone,
    name: "Phone, Renamed",
    meta: "Active",
    led: "led led-green",
    lock: false,
    pressed: "true",
    busy: null,
    disabled: false,
  });
  assert.equal(face(cards(el)[0]).pressed, "false");
  assert.equal(el.activeDeviceLabel.textContent, "Phone, Renamed");
  assert.equal(liveTimers(env, UNCONFIRMED_MS).length, 0);
});

test("done while another device is still active keeps waiting, and the prior device stays Active", async () => {
  const { el, env } = await transferring(1);
  env.replies.push(answers(withTransfer({}, 1, "done")));
  await fire(env, 0);
  assert.equal(metaOf(cards(el)[1]), "Connecting…");
  assert.equal(face(cards(el)[1]).busy, "true");
  assert.equal(face(cards(el)[0]).meta, "Active");
  assert.equal(face(cards(el)[0]).pressed, "true");
  assert.equal(el.activeDeviceLabel.textContent, "Placeholder Speaker");
  assert.equal(toast(el).text, "Switching to Placeholder Phone…");
});

test("a snapshot showing the transfer failed says why and the card reverts", async () => {
  const { el, env } = await transferring(4);
  env.replies.push(answers(withTransfer({}, 4, "failed", { code: "NO_ACTIVE_DEVICE", message: NO_ACTIVE_DEVICE })));
  await fire(env, 0);
  assert.deepEqual(toast(el), { text: `Couldn't switch to Placeholder Phone — ${NO_ACTIVE_DEVICE}`, led: "led led-red", visible: true });
  assert.equal(metaOf(cards(el)[1]), "Smartphone");
  assert.equal(face(cards(el)[1]).busy, null);
  assert.equal(face(cards(el)[1]).led, "led led-off");
  assert.equal(liveTimers(env, UNCONFIRMED_MS).length, 0);
  assert.equal(note(el), null, "the transport failure note is not touched");
});

test("a refused transfer fails at once with the Pico's message, or PicoLoco didn't answer", async () => {
  const restricted = refuses(409, "RESTRICTED_DEVICE", RESTRICTED);
  const replies = [
    [restricted, `Couldn't switch to Placeholder Phone — ${RESTRICTED}`],
    [refuses(404, "NO_ACTIVE_DEVICE", NO_ACTIVE_DEVICE), `Couldn't switch to Placeholder Phone — ${NO_ACTIVE_DEVICE}`],
    [rejects(), "Couldn't switch to Placeholder Phone — PicoLoco didn't answer."],
    [failsWith(500), "Couldn't switch to Placeholder Phone — PicoLoco didn't answer."],
    [() => Promise.resolve({ status: 200, json: () => Promise.resolve({ v: 1, command_id: 3 }) }), "Couldn't switch to Placeholder Phone — PicoLoco didn't answer."],
  ];
  for (const [reply, text] of replies) {
    const { el, env } = await started(LISTED);
    env.repliesTo(deviceUrl(PHONE.id)).push(reply);
    cards(el)[1].click();
    await flush();
    assert.deepEqual(toast(el), { text, led: "led led-red", visible: true });
    assert.equal(metaOf(cards(el)[1]), "Smartphone");
    assert.equal(face(cards(el)[1]).busy, null);
    assert.equal(liveTimers(env, UNCONFIRMED_MS).length, 0);
    assert.equal(liveTimers(env, 0).length, 0, "no read is requested");
  }
});

test("a transfer not confirmed within 10 s fails and the card reverts", async () => {
  const { el, env } = await transferring(1);
  env.replies.push(answers(withTransfer({}, 1, "done")));
  await fire(env, 0);
  await fire(env, UNCONFIRMED_MS);
  assert.deepEqual(toast(el), { text: "Couldn't switch to Placeholder Phone.", led: "led led-red", visible: true });
  assert.equal(metaOf(cards(el)[1]), "Smartphone");
  assert.equal(face(cards(el)[1]).busy, null);
  assert.equal(face(cards(el)[0]).pressed, "true", "the old device is still Active");
});

test("a higher device command ID clears the pending transfer silently", async () => {
  const { el, env } = await transferring(4);
  env.replies.push(answers(withTransfer({}, 5, "queued")));
  await fire(env, 0);
  assert.equal(metaOf(cards(el)[1]), "Smartphone");
  assert.equal(face(cards(el)[1]).busy, null);
  assert.equal(toast(el).text, "Switching to Placeholder Phone…");
  assert.equal(liveTimers(env, UNCONFIRMED_MS).length, 0);
});

test("a tap on another card replaces the pending transfer, and a late reply to the older is ignored", async () => {
  const cast = { id: "device-4", name: "Placeholder Cast", type: "CastAudio", active: false, restricted: false, supports_volume: true };
  const { el, env } = await started(snapshot({ devices: [SPEAKER, PHONE, cast] }));
  const older = gated(accepts(1));
  env.repliesTo(deviceUrl(PHONE.id)).push(older.reply);
  cards(el)[1].click();
  env.repliesTo(deviceUrl(cast.id)).push(accepts(2));
  cards(el)[2].click();
  await flush();
  assert.deepEqual(cards(el).map(metaOf), ["Active", "Smartphone", "Connecting…"]);
  assert.deepEqual(toast(el), { text: "Switching to Placeholder Cast…", led: "led led-peach", visible: true });
  assert.equal(liveTimers(env, UNCONFIRMED_MS).length, 1, "the older tap's timer stopped");

  older.open();
  await flush();
  assert.deepEqual(cards(el).map(metaOf), ["Active", "Smartphone", "Connecting…"]);
  // Had the late reply taken over, command 2 would supersede it silently.
  const onCast = { devices: [{ ...SPEAKER, active: false }, PHONE, { ...cast, active: true }] };
  env.replies.push(answers(withTransfer(onCast, 2, "done")));
  await fire(env, 0);
  assert.equal(toast(el).text, "Playing on Placeholder Cast");
});

test("a snapshot with the same IDs updates the cards in place and focus stays", async () => {
  const { doc, el, env } = await started(LISTED);
  const before = [...cards(el)];
  cards(el)[1].focus();
  env.replies.push(answers(snapshot({ devices: [{ ...SPEAKER, name: "Renamed Speaker" }, PHONE, KITCHEN] })));
  await nextPoll(env);
  assert.deepEqual([...cards(el)], before);
  assert.equal(face(cards(el)[0]).name, "Renamed Speaker");
  assert.equal(doc.activeElement, before[1]);
});

test("a snapshot with other IDs rebuilds the grid and focus follows the same ID", async () => {
  const { doc, el, env } = await started(LISTED);
  const phone = cards(el)[1];
  phone.focus();
  const cast = { id: "device-4", name: "Placeholder Cast", type: "CastAudio", active: false, restricted: false, supports_volume: true };
  env.replies.push(answers(snapshot({ devices: [cast, PHONE, SPEAKER] })));
  await nextPoll(env);
  assert.deepEqual(cards(el).map((card) => face(card).name), ["Placeholder Cast", "Placeholder Phone", "Placeholder Speaker"]);
  assert.notEqual(cards(el)[1], phone, "the grid was rebuilt");
  assert.equal(doc.activeElement, cards(el)[1], "focus is back on the phone");

  // A focused card whose ID is gone leaves focus on the body.
  cards(el)[0].focus();
  env.replies.push(answers(snapshot({ devices: [PHONE, SPEAKER] })));
  await nextPoll(env);
  assert.equal(doc.activeElement, doc.body);
});

test("a pointer click blurs the card; Space or Enter on a focused card taps it and keeps focus", async () => {
  const { doc, el, env } = await started(LISTED);
  env.repliesTo(deviceUrl(PHONE.id)).push(hangs());
  cards(el)[1].focus();
  cards(el)[1].click(1);
  assert.equal(deviceRequests(env).length, 1);
  assert.equal(doc.activeElement, doc.body);

  // A focused card keeps Space for its own click, which the keyboard fires
  // with detail 0.
  const fresh = await started(LISTED);
  fresh.env.repliesTo(deviceUrl(PHONE.id)).push(hangs());
  cards(fresh.el)[1].focus();
  assert.equal(fresh.doc.keydown({ key: " ", code: "Space" }).defaultPrevented, false);
  assert.deepEqual(commandRequests(fresh.env), []);
  cards(fresh.el)[1].click(0);
  assert.equal(deviceRequests(fresh.env).length, 1);
  assert.equal(fresh.doc.activeElement, cards(fresh.el)[1]);
});

test("a pending transfer leaves the transport keys and their shortcuts alone", async () => {
  const { doc, el, env } = await transferring(1);
  assert.deepEqual(KEY_IDS.map((id) => el[id].disabled), [false, false, false]);
  assert.deepEqual(busy(el), []);
  env.repliesTo("/api/next").push(accepts(2));
  assert.ok(doc.keydown({ key: "ArrowRight", code: "ArrowRight" }).defaultPrevented);
  await flush();
  assert.deepEqual(busy(el), ["btnNext"]);
  assert.equal(metaOf(cards(el)[1]), "Connecting…", "the transfer is still pending");
});

test("names and other snapshot text never become markup", async () => {
  const markup = { ...PHONE, name: "<img src=x onerror=alert(1)>", type: "<b>Speaker</b>" };
  const { el } = await started(snapshot({ devices: [SPEAKER, markup] }));
  assert.equal(face(cards(el)[1]).name, "<img src=x onerror=alert(1)>");
  assert.equal(face(cards(el)[1]).meta, "<b>Speaker</b>");
  for (const card of cards(el)) {
    for (const part of card.walk()) {
      assert.ok(["", LOCK_ICON, ...Object.values(DEVICE_ICONS)].includes(part.innerHTML), part.className);
    }
  }
  for (const name of readdirSync(WEB_DIR).filter((file) => file.endsWith(".mjs"))) {
    const text = readFileSync(new URL(name, WEB_DIR), "utf8");
    for (const line of text.split("\n").filter((source) => source.includes("innerHTML"))) {
      assert.match(line, /\.innerHTML = (DEVICE_ICONS\[[^\]]+\]|LOCK_ICON);$/, `${name}: ${line.trim()}`);
    }
  }
});

test("the card's state rules", () => {
  assert.deepEqual(gridState(null), { kind: "loading", text: DEVICE_COPY.looking, badge: "" });
  assert.deepEqual(gridState(snapshot({ status: "starting" })), { kind: "loading", text: DEVICE_COPY.looking, badge: "" });
  assert.deepEqual(gridState(IDLE), { kind: "empty", text: DEVICE_COPY.none, badge: "0 available" });
  assert.deepEqual(gridState(snapshot({ devices: undefined })), { kind: "empty", text: DEVICE_COPY.none, badge: "0 available" });
  assert.deepEqual(gridState(LISTED), { kind: "cards", text: "", badge: "3 available" });
  for (const status of ["auth_expired", "unprovisioned"]) {
    assert.deepEqual(gridState(snapshot({ status, devices: [] })), { kind: "blocked", text: "", badge: "" }, status);
    assert.deepEqual(gridState(snapshot({ status, devices: [SPEAKER] })), { kind: "blocked", text: "", badge: "" }, status);
  }
  assert.equal(countText(1), "1 available");

  // The meta line is the first that applies: Restricted, Connecting…, Active, the type.
  const view = (device, pendingId = null, state = LISTED) => cardView(device, state, pendingId);
  assert.equal(view({ ...KITCHEN, active: true }, KITCHEN.id).meta, "Restricted");
  assert.equal(view({ ...PHONE, active: true }, PHONE.id).meta, "Connecting…");
  assert.equal(view({ ...PHONE, active: true }, PHONE.id).led, "peach");
  assert.equal(view(SPEAKER).meta, "Active");
  assert.equal(view(SPEAKER).led, "green");
  assert.equal(view(PHONE).meta, "Smartphone");
  assert.equal(view(PHONE).led, "off");
  assert.equal(view(PHONE, SPEAKER.id).busy, false);
  assert.equal(view({ ...PHONE, id: "" }, "").busy, false, "an empty ID is never the pending target");
  assert.equal(view(PHONE, null, snapshot({ status: "offline" })).disabled, true);
});

test("a transfer settles by its command and the active device, in the spec's order", () => {
  const pending = (id = 3) => ({ id, deviceId: PHONE.id, name: "Placeholder Phone" });
  assert.deepEqual(deviceOutcomeOf(withTransfer(ON_PHONE, 3, "done"), pending()), { kind: "confirmed", name: "Placeholder Phone" });
  assert.deepEqual(deviceOutcomeOf(withTransfer({}, 3, "done"), pending()), { kind: "waiting" });
  assert.deepEqual(deviceOutcomeOf(withTransfer(ON_PHONE, 3, "sent"), pending()), { kind: "waiting" }, "active, but not done");
  assert.deepEqual(deviceOutcomeOf(withTransfer({}, 3, "failed", { code: "OFFLINE", message: "PicoLoco can't reach the internet." }), pending()), {
    kind: "failed",
    message: "PicoLoco can't reach the internet.",
  });
  assert.deepEqual(deviceOutcomeOf(withTransfer({}, 3, "failed"), pending()), { kind: "failed", message: "Spotify didn't confirm it." });
  assert.deepEqual(deviceOutcomeOf(withTransfer({}, 4, "queued"), pending()), { kind: "superseded" });
  assert.deepEqual(deviceOutcomeOf(withTransfer(ON_PHONE, 2, "done"), pending()), { kind: "waiting" });
  assert.deepEqual(deviceOutcomeOf(LISTED, pending()), { kind: "waiting" });
  assert.deepEqual(deviceOutcomeOf(withTransfer(ON_PHONE, 3, "done"), pending(null)), { kind: "waiting" }, "not accepted yet");
});

test("device copy", () => {
  assert.equal(switchingText("Kitchen"), "Switching to Kitchen…");
  assert.equal(playingOnText("Kitchen"), "Playing on Kitchen");
  assert.equal(restrictedText("Kitchen"), "Kitchen can't be controlled from here.");
  assert.equal(switchFailedText("Kitchen", "x"), "Couldn't switch to Kitchen — x");
  assert.equal(unconfirmedText("Kitchen"), "Couldn't switch to Kitchen.");
  assert.equal(DEVICE_COPY.none, "No devices found — open Spotify on your phone, computer, or speaker.");
});

test("postCommand answers as sendCommand does, for any URL", async () => {
  const env = fakeEnv();
  env.repliesTo("/api/device?id=a").push(accepts(9), refuses(409, "RESTRICTED_DEVICE", RESTRICTED), hangs());
  assert.deepEqual(await postCommand(env, "/api/device?id=a"), { id: 9 });
  assert.deepEqual(await postCommand(env, "/api/device?id=a"), { message: RESTRICTED });
  const abandoned = postCommand(env, "/api/device?id=a");
  const timeout = env.timeouts.find((timer) => timer.ms === COMMAND_TIMEOUT_MS && !timer.cleared);
  timeout.callback();
  assert.deepEqual(await abandoned, { message: "PicoLoco didn't answer." });
  assert.ok(env.requests.every((request) =>
    request.options.method === "POST" &&
    request.options.cache === "no-store" &&
    request.options.headers?.["X-PicoLoco-Request"] === "1"
  ));
});

// --- Volume -------------------------------------------------------------------

// The fader's box: x from 100 to 300, so each percent is 2 px.
const FADER = { left: 100, top: 0, width: 200, height: 44, right: 300, bottom: 44 };
const UNCONFIRMED = "Spotify didn't confirm it.";
const NO_ANSWER = "PicoLoco didn't answer.";
const CANT_SET = "Spotify can't set this device's volume.";

function atVolume(percent, overrides = {}) {
  return snapshot({ volume: { supported: true, percent }, ...overrides });
}

// A snapshot at `percent` whose volume command is `id` in `state`.
function withVolume(percent, id, state, error = null, overrides = {}) {
  return snapshot({
    volume: { supported: true, percent },
    ...overrides,
    commands: { transport: null, volume: { id, kind: "volume", state, error }, device: null },
  });
}

// What the Volume card shows and says about itself. The readout's tone
// follows the CSS: pending is peach over Muted's red, else mauve.
function volumeCard(el) {
  let tone = "mauve";
  if (el.volReadout.classes.has("is-pending")) {
    tone = "peach";
  } else if (el.volReadout.classes.has("is-muted")) {
    tone = "red";
  }
  return {
    readout: el.volReadout.textContent,
    tone,
    fill: el.volHousing.properties.get("--volume"),
    disabled: el.volHousing.classes.has("is-disabled"),
    slider: {
      tabindex: el.volFader.getAttribute("tabindex"),
      disabled: el.volFader.getAttribute("aria-disabled"),
      describedBy: el.volFader.getAttribute("aria-describedby"),
      now: el.volFader.getAttribute("aria-valuenow"),
      text: el.volFader.getAttribute("aria-valuetext"),
    },
    helper: !el.volHelper.hidden,
    mute: { disabled: el.btnMute.disabled, pressed: el.btnMute.getAttribute("aria-pressed"), busy: el.btnMute.getAttribute("aria-busy") },
  };
}

// The readout, its tone and the fill.
function level(el) {
  const view = volumeCard(el);
  return [view.readout, view.tone, view.fill];
}

const UNAVAILABLE = Object.freeze({
  readout: "—",
  tone: "mauve",
  fill: "0%",
  disabled: true,
  slider: { tabindex: "-1", disabled: "true", describedBy: "volHelper", now: null, text: "Not available" },
  helper: true,
  mute: { disabled: true, pressed: "false", busy: null },
});

function volumeRequests(env) {
  return env.requests.filter((request) => request.url.startsWith("/api/volume")).map((request) => request.url);
}

// Dispatches a pointer event of `type` at `percent` across the fader, and
// returns it to check whether its default was prevented.
function pointer(el, type, percent, init = {}) {
  const event = { type, pointerId: 1, button: 0, clientX: FADER.left + (FADER.width * percent) / 100, ...init };
  event.defaultPrevented = false;
  event.preventDefault = () => {
    event.defaultPrevented = true;
  };
  el.volFader.dispatch(type, event);
  return event;
}

// A started console showing `first`, with the fader laid out.
async function startedVolume(first) {
  const console = await started(first);
  console.el.volFader.rect = { ...FADER };
  return console;
}

// A started console at `from` whose mute key was clicked and accepted as
// command `id`.
async function muted(from, id = 1) {
  const console = await startedVolume(atVolume(from));
  console.env.repliesTo(volumeUrl(0)).push(accepts(id));
  console.el.btnMute.click(1);
  await flush();
  return console;
}

test("before the first snapshot the Volume card is unavailable", () => {
  const doc = fakeDocument();
  const env = fakeEnv();
  env.replies.push(hangs());
  createConsole(doc, env).start();
  assert.deepEqual(volumeCard(doc.el), UNAVAILABLE);
});

test("volume is available only while playing, paused or idle on an unrestricted active device with a known level", async () => {
  const device = snapshot().devices[0];
  const unavailable = {
    starting: snapshot({ status: "starting" }),
    offline: snapshot({ status: "offline" }),
    rate_limited: snapshot({ status: "rate_limited" }),
    spotify_unavailable: snapshot({ status: "spotify_unavailable" }),
    no_active_device: snapshot({ status: "no_active_device" }),
    auth_expired: snapshot({ status: "auth_expired" }),
    "no active device": snapshot({ devices: [{ ...device, active: false }] }),
    "no devices": snapshot({ devices: [] }),
    restricted: snapshot({ devices: [{ ...device, restricted: true }] }),
    "supported false": atVolume(59, { volume: { supported: false, percent: 59 } }),
    "percent null": atVolume(null),
    "no volume": snapshot({ volume: undefined }),
    "percent 101": atVolume(101),
    "percent -1": atVolume(-1),
    "percent 59.5": atVolume(59.5),
    'percent "59"': atVolume("59"),
  };
  for (const [label, state] of Object.entries(unavailable)) {
    const { el } = await startedVolume(state);
    assert.deepEqual(volumeCard(el), UNAVAILABLE, label);
    assert.equal(availableLevel(state), null, label);
  }
  assert.equal(availableLevel(null), null);
  for (const status of ["playing", "paused", "idle"]) {
    assert.equal(availableLevel(atVolume(59, { status })), 59, status);
  }
  assert.equal(availableLevel(atVolume(0)), 0);
  assert.equal(availableLevel(atVolume(100)), 100);
});

test("an available level reads N% in mauve with the fader at N and the mute key enabled", async () => {
  const { el } = await startedVolume(atVolume(74));
  assert.deepEqual(volumeCard(el), {
    readout: "74%",
    tone: "mauve",
    fill: "74%",
    disabled: false,
    slider: { tabindex: "0", disabled: null, describedBy: null, now: "74", text: "74 percent" },
    helper: false,
    mute: { disabled: false, pressed: "false", busy: null },
  });
  const idle = await startedVolume(atVolume(74, { status: "idle", track: null, progress_ms: 0 }));
  assert.deepEqual(level(idle.el), ["74%", "mauve", "74%"]);
});

test("level 0 reads Muted in red with the mute key pressed", async () => {
  const { el } = await startedVolume(atVolume(0));
  assert.deepEqual(volumeCard(el), {
    readout: "Muted",
    tone: "red",
    fill: "0%",
    disabled: false,
    slider: { tabindex: "0", disabled: null, describedBy: null, now: "0", text: "Muted" },
    helper: false,
    mute: { disabled: false, pressed: "true", busy: null },
  });
});

test("while volume is unavailable no input sends anything", async () => {
  const { doc, el, env } = await startedVolume(atVolume(59, { volume: { supported: false, percent: 59 } }));
  assert.ok(pointer(el, "pointerdown", 70).defaultPrevented, "a press on the disabled fader takes no focus");
  pointer(el, "pointermove", 30);
  pointer(el, "pointerup", 30);
  el.volFader.focus();
  for (const key of ["ArrowUp", "ArrowDown", "Home", "End"]) {
    assert.equal(doc.keydown({ key, code: key }).defaultPrevented, false, key);
  }
  assert.equal(doc.keydown({ key: "m", code: "KeyM" }).defaultPrevented, false);
  el.btnMute.click(1);
  assert.deepEqual(el.volFader.captureLog, []);
  assert.deepEqual(commandRequests(env), [], "no volume, and no other command");
  assert.equal(liveTimers(env, SEND_DEBOUNCE_MS).length, 0);
  assert.deepEqual(volumeCard(el), UNAVAILABLE);
});

test("a focused fader whose volume goes away reads Not available and leaves ← and → to Previous and Next", async () => {
  const { doc, el, env } = await startedVolume(atVolume(59));
  el.volFader.focus();
  env.replies.push(answers(atVolume(null)));
  await nextPoll(env);
  assert.equal(doc.activeElement, el.volFader, "focus stays on the fader");
  assert.deepEqual(volumeCard(el), UNAVAILABLE);
  assert.equal(el.volFader.hasAttribute("aria-valuenow"), false);
  assert.deepEqual(KEY_IDS.map((id) => el[id].disabled), [false, false, false]);
  for (const [key, url] of [["ArrowLeft", "/api/prev"], ["ArrowRight", "/api/next"]]) {
    env.repliesTo(url).push(hangs());
    assert.ok(doc.keydown({ key, code: key }).defaultPrevented, key);
    assert.equal(env.requests.at(-1).url, url, key);
  }
  assert.deepEqual(volumeRequests(env), []);

  // With the keys disabled as well, the arrows are left to the browser.
  const idle = await startedVolume(atVolume(59));
  idle.el.volFader.focus();
  idle.env.replies.push(answers(snapshot({ status: "no_active_device", track: null, devices: [], volume: { supported: false, percent: null } })));
  await nextPoll(idle.env);
  assert.equal(idle.doc.activeElement, idle.el.volFader);
  assert.equal(idle.doc.keydown({ key: "ArrowLeft", code: "ArrowLeft" }).defaultPrevented, false);
  assert.deepEqual(commandRequests(idle.env), []);
});

test("a drag follows the pointer at once in peach, sends 120 ms after a pause and at release, and ends unfocused", async () => {
  const { doc, el, env } = await startedVolume(atVolume(59));
  el.volFader.focus(); // From the keyboard: a press itself takes no focus.
  assert.ok(pointer(el, "pointerdown", 70).defaultPrevented, "the press takes no focus");
  assert.deepEqual(el.volFader.captureLog, [["set", 1]]);
  assert.deepEqual(level(el), ["70%", "peach", "70%"]);
  assert.equal(el.volFader.getAttribute("aria-valuenow"), "70");
  assert.equal(volumeCard(el).mute.busy, null, "a fader change leaves the mute key alone");
  pointer(el, "pointermove", 64.6);
  assert.deepEqual(level(el), ["65%", "peach", "65%"]);
  pointer(el, "pointermove", 50);
  assert.deepEqual(volumeRequests(env), [], "nothing goes while the pointer moves");
  assert.equal(liveTimers(env, SEND_DEBOUNCE_MS).length, 1, "each movement restarts the wait");

  env.repliesTo(volumeUrl(50)).push(accepts(1));
  await fire(env, SEND_DEBOUNCE_MS);
  assert.deepEqual(volumeRequests(env), ["/api/volume?percent=50"]);
  const request = env.requests.find((candidate) => candidate.url === volumeUrl(50));
  assert.equal(request.options.method, "POST");
  assert.equal(request.options.cache, "no-store");
  pointer(el, "pointermove", 10, { pointerId: 2 });
  assert.deepEqual(level(el), ["50%", "peach", "50%"], "another pointer moves nothing");
  pointer(el, "pointermove", -20);
  assert.deepEqual(level(el), ["Muted", "peach", "0%"], "clamped at 0");
  pointer(el, "pointermove", 130);
  assert.deepEqual(level(el), ["100%", "peach", "100%"], "clamped at 100");

  pointer(el, "pointermove", 30);
  env.repliesTo(volumeUrl(30)).push(accepts(2));
  pointer(el, "pointerup", 30);
  assert.deepEqual(volumeRequests(env), ["/api/volume?percent=50", "/api/volume?percent=30"], "the release sends at once");
  assert.deepEqual(el.volFader.captureLog, [["set", 1], ["release", 1]]);
  assert.equal(doc.activeElement, doc.body, "the fader is left unfocused");
  assert.equal(liveTimers(env, SEND_DEBOUNCE_MS).length, 0);
  await flush();
  assert.deepEqual(level(el), ["30%", "peach", "30%"], "accepted is not confirmed");

  // A later snapshot confirms it, with no toast for a plain volume change.
  env.replies.push(answers(withVolume(30, 2, "done")));
  await fire(env, 0);
  assert.deepEqual(level(el), ["30%", "mauve", "30%"]);
  assert.equal(toast(el).text, "");
  assert.equal(liveTimers(env, UNCONFIRMED_MS).length, 0);
});

test("only a primary-button press starts a drag, and pointercancel or a lost capture ends one", async () => {
  const { el, env } = await startedVolume(atVolume(59));
  pointer(el, "pointerdown", 70, { button: 2 });
  pointer(el, "pointermove", 20);
  assert.deepEqual(el.volFader.captureLog, []);
  assert.deepEqual(level(el), ["59%", "mauve", "59%"]);
  assert.equal(liveTimers(env, SEND_DEBOUNCE_MS).length, 0);

  for (const end of ["pointercancel", "lostpointercapture"]) {
    pointer(el, "pointerdown", 40);
    env.repliesTo(volumeUrl(40)).push(hangs());
    pointer(el, end, 90);
    assert.equal(volumeRequests(env).at(-1), "/api/volume?percent=40", end);
    assert.equal(el.volFader.hasPointerCapture(1), false, end);
    pointer(el, "pointermove", 90);
    assert.equal(level(el)[0], "40%", `${end}: the drag is over`);
  }
});

test("a snapshot during a drag never moves the fader", async () => {
  const { el, env } = await startedVolume(atVolume(59));
  pointer(el, "pointerdown", 70);
  env.replies.push(answers(atVolume(20)));
  await nextPoll(env);
  assert.deepEqual(level(el), ["70%", "peach", "70%"]);
  assert.equal(el.volFader.getAttribute("aria-valuenow"), "70");
});

test("the focused fader's keys step from the shown level at once and send 120 ms after the last", async () => {
  const { doc, el, env } = await startedVolume(atVolume(50));
  el.volFader.focus();
  const shown = [];
  for (const key of ["ArrowRight", "ArrowUp", "ArrowLeft", "ArrowDown", "Home", "End"]) {
    const event = doc.keydown({ key, code: key });
    assert.ok(event.defaultPrevented, key);
    shown.push(el.volFader.getAttribute("aria-valuenow"));
  }
  assert.deepEqual(shown, ["55", "60", "55", "50", "0", "100"]);
  assert.deepEqual(level(el), ["100%", "peach", "100%"]);
  assert.equal(volumeCard(el).mute.busy, null, "a fader change leaves the mute key alone");
  assert.deepEqual(commandRequests(env), [], "no Next, no Previous, and nothing sent yet");
  assert.equal(liveTimers(env, SEND_DEBOUNCE_MS).length, 1);
  env.repliesTo(volumeUrl(100)).push(accepts(1));
  await fire(env, SEND_DEBOUNCE_MS);
  assert.deepEqual(commandRequests(env).map((request) => request.url), ["/api/volume?percent=100"]);
});

test("fader keys count repeats, leave modifiers to the browser, and send nothing when the level stays", async () => {
  const { doc, el, env } = await startedVolume(atVolume(100));
  el.volFader.focus();
  assert.ok(doc.keydown({ key: "ArrowRight", code: "ArrowRight" }).defaultPrevented, "Right at 100 is still the fader's");
  assert.equal(liveTimers(env, SEND_DEBOUNCE_MS).length, 0);
  assert.deepEqual(level(el), ["100%", "mauve", "100%"], "no change began");
  for (const modifier of ["ctrlKey", "metaKey", "altKey"]) {
    assert.equal(doc.keydown({ key: "ArrowLeft", code: "ArrowLeft", [modifier]: true }).defaultPrevented, false, modifier);
  }
  assert.equal(el.volFader.getAttribute("aria-valuenow"), "100");
  doc.keydown({ key: "ArrowDown", code: "ArrowDown", repeat: true });
  doc.keydown({ key: "ArrowDown", code: "ArrowDown", repeat: true });
  assert.equal(el.volFader.getAttribute("aria-valuenow"), "90");
  assert.deepEqual(commandRequests(env), []);
});

test("Space on the focused fader still presses Play/Pause, and M still mutes", async () => {
  const { doc, el, env } = await startedVolume(atVolume(50));
  el.volFader.focus();
  env.repliesTo("/api/pause").push(hangs());
  assert.ok(doc.keydown({ key: " ", code: "Space" }).defaultPrevented);
  assert.equal(env.requests.at(-1).url, "/api/pause");
  env.repliesTo(volumeUrl(0)).push(hangs());
  assert.ok(doc.keydown({ key: "m", code: "KeyM" }).defaultPrevented);
  assert.equal(env.requests.at(-1).url, "/api/volume?percent=0");
});

test("Mute, by click or M, sends 0 at once and shows a peach Muted on a busy, pressed key", async () => {
  for (const how of ["click", "m", "M"]) {
    const { doc, el, env } = await startedVolume(atVolume(40));
    env.repliesTo(volumeUrl(0)).push(hangs());
    if (how === "click") {
      el.btnMute.click(1);
    } else {
      assert.ok(doc.keydown({ key: how, code: "KeyM", shiftKey: how === "M" }).defaultPrevented, how);
    }
    assert.deepEqual(volumeRequests(env), ["/api/volume?percent=0"], how);
    assert.deepEqual(
      volumeCard(el),
      {
        readout: "Muted",
        tone: "peach",
        fill: "0%",
        disabled: false,
        slider: { tabindex: "0", disabled: null, describedBy: null, now: "0", text: "Muted" },
        helper: false,
        mute: { disabled: false, pressed: "true", busy: "true" },
      },
      how,
    );
    assert.equal(toast(el).text, "", "no toast until Spotify confirms it");
  }
});

test("a pointer click blurs the mute key, so Space then presses Play/Pause", async () => {
  const { doc, el, env } = await startedVolume(atVolume(40));
  // As in Chromium, the pointer focuses the key before its click.
  env.repliesTo(volumeUrl(0)).push(hangs());
  el.btnMute.focus();
  el.btnMute.click(1);
  assert.deepEqual(volumeRequests(env), ["/api/volume?percent=0"]);
  assert.equal(doc.activeElement, doc.body);
  env.repliesTo("/api/pause").push(hangs());
  assert.ok(doc.keydown({ key: " ", code: "Space" }).defaultPrevented);
  assert.equal(env.requests.at(-1).url, "/api/pause");
});

test("M does nothing with a modifier, on repeat, in a form field or during a drag, but works while a button has focus", async () => {
  const { doc, el, env } = await startedVolume(atVolume(40));
  for (const init of [{ ctrlKey: true }, { metaKey: true }, { altKey: true }, { repeat: true }]) {
    assert.equal(doc.keydown({ key: "m", code: "KeyM", ...init }).defaultPrevented, false, JSON.stringify(init));
  }
  for (const tag of ["INPUT", "TEXTAREA", "SELECT"]) {
    doc.activeElement = new FakeElement([], tag);
    assert.equal(doc.keydown({ key: "M", code: "KeyM" }).defaultPrevented, false, tag);
  }
  doc.activeElement = doc.body;
  pointer(el, "pointerdown", 70);
  assert.equal(doc.keydown({ key: "m", code: "KeyM" }).defaultPrevented, false, "during a drag");
  el.btnMute.click(1);
  assert.deepEqual(volumeRequests(env), []);
  assert.deepEqual(level(el), ["70%", "peach", "70%"]);
  env.repliesTo(volumeUrl(70)).push(hangs());
  pointer(el, "pointerup", 70);

  el.btnNext.focus();
  env.repliesTo(volumeUrl(0)).push(hangs());
  assert.ok(doc.keydown({ key: "m", code: "KeyM" }).defaultPrevented, "a focused button keeps only Space");
  assert.deepEqual(volumeRequests(env), ["/api/volume?percent=70", "/api/volume?percent=0"]);
  assert.deepEqual(busy(el), [], "the transport keys are left alone");
});

test("unmute goes back to the level muted from, or to 50 with none known", async () => {
  const { doc, el, env } = await muted(40);
  env.replies.push(answers(withVolume(0, 1, "done")));
  await fire(env, 0);
  assert.deepEqual(level(el), ["Muted", "red", "0%"]);
  env.repliesTo(volumeUrl(40)).push(hangs());
  assert.ok(doc.keydown({ key: "M", code: "KeyM" }).defaultPrevented);
  assert.deepEqual(volumeRequests(env), ["/api/volume?percent=0", "/api/volume?percent=40"]);
  assert.deepEqual(level(el), ["40%", "peach", "40%"]);
  assert.deepEqual(volumeCard(el).mute, { disabled: false, pressed: "false", busy: "true" });

  // A console opened on a muted device knows no earlier level.
  const fresh = await startedVolume(atVolume(0));
  fresh.env.repliesTo(volumeUrl(UNMUTE_DEFAULT)).push(hangs());
  fresh.el.btnMute.click(1);
  assert.deepEqual(volumeRequests(fresh.env), ["/api/volume?percent=50"]);
});

test("a drag from 40 down to 0 unmutes back to 40", async () => {
  const { el, env } = await startedVolume(atVolume(40));
  pointer(el, "pointerdown", 40);
  for (const percent of [30, 20, 10, 1, 0]) {
    pointer(el, "pointermove", percent);
  }
  env.repliesTo(volumeUrl(0)).push(accepts(1));
  pointer(el, "pointerup", 0);
  await flush();
  env.replies.push(answers(withVolume(0, 1, "done")));
  await fire(env, 0);
  assert.deepEqual(level(el), ["Muted", "red", "0%"]);
  assert.equal(toast(el).text, "", "a drag to 0 is a volume change, not a mute");
  env.repliesTo(volumeUrl(40)).push(hangs());
  el.btnMute.click(1);
  assert.deepEqual(volumeRequests(env), ["/api/volume?percent=0", "/api/volume?percent=40"]);
});

test("a confirmed mute or unmute says Muted or Volume N% in green", async () => {
  const { doc, el, env } = await muted(40);
  assert.equal(liveTimers(env, 0).length, 1, "the 202 asks for a read at once");
  env.replies.push(answers(withVolume(0, 1, "sent")));
  await fire(env, 0);
  assert.deepEqual(level(el), ["Muted", "peach", "0%"], "sent is not done");
  env.replies.push(answers(withVolume(0, 1, "done")));
  await nextPoll(env);
  assert.deepEqual(toast(el), { text: "Muted", led: "led led-green", visible: true });
  assert.deepEqual(volumeCard(el).mute, { disabled: false, pressed: "true", busy: null });
  assert.equal(liveTimers(env, UNCONFIRMED_MS).length, 0);

  env.repliesTo(volumeUrl(40)).push(accepts(2));
  doc.keydown({ key: "m", code: "KeyM" });
  await flush();
  env.replies.push(answers(withVolume(40, 2, "done")));
  await fire(env, 0);
  assert.deepEqual(toast(el), { text: "Volume 40%", led: "led led-green", visible: true });
  assert.deepEqual(level(el), ["40%", "mauve", "40%"]);
});

test("a done command whose level left the baseline confirms the level Spotify reports", async () => {
  // A device that rounds 70 to 69.
  const { el, env } = await startedVolume(atVolume(59));
  pointer(el, "pointerdown", 70);
  env.repliesTo(volumeUrl(70)).push(accepts(1));
  pointer(el, "pointerup", 70);
  await flush();
  env.replies.push(answers(withVolume(69, 1, "done")));
  await fire(env, 0);
  assert.deepEqual(level(el), ["69%", "mauve", "69%"]);
  assert.equal(liveTimers(env, UNCONFIRMED_MS).length, 0);
});

test("done while the level is still the baseline keeps waiting, then fails after 10 s", async () => {
  const { el, env } = await startedVolume(atVolume(59));
  pointer(el, "pointerdown", 70);
  env.repliesTo(volumeUrl(70)).push(accepts(1));
  pointer(el, "pointerup", 70);
  await flush();
  env.replies.push(answers(withVolume(59, 1, "done")));
  await fire(env, 0);
  assert.deepEqual(level(el), ["70%", "peach", "70%"]);
  await fire(env, UNCONFIRMED_MS);
  assert.deepEqual(toast(el), { text: `Volume change didn't go through — ${UNCONFIRMED}`, led: "led led-red", visible: true });
  assert.deepEqual(level(el), ["59%", "mauve", "59%"]);
  assert.equal(note(el), null, "the transport failure note is left alone");
});

test("a failed command ends the change with a red toast, and the card goes back to the snapshot's level", async () => {
  const mute = await muted(40, 4);
  mute.env.replies.push(answers(withVolume(40, 4, "failed", { code: "RESTRICTED_DEVICE", message: RESTRICTED })));
  await fire(mute.env, 0);
  assert.deepEqual(toast(mute.el), { text: `Mute didn't go through — ${RESTRICTED}`, led: "led led-red", visible: true });
  assert.deepEqual(level(mute.el), ["40%", "mauve", "40%"]);
  assert.deepEqual(volumeCard(mute.el).mute, { disabled: false, pressed: "false", busy: null });
  assert.equal(note(mute.el), null);
  assert.equal(liveTimers(mute.env, UNCONFIRMED_MS).length, 0);

  // An unmute whose failure has no message.
  const { el, env } = await startedVolume(atVolume(0));
  env.repliesTo(volumeUrl(50)).push(accepts(2));
  el.btnMute.click(1);
  await flush();
  env.replies.push(answers(withVolume(0, 2, "failed")));
  await fire(env, 0);
  assert.deepEqual(toast(el), { text: `Unmute didn't go through — ${NO_ANSWER}`, led: "led led-red", visible: true });
  assert.deepEqual(level(el), ["Muted", "red", "0%"]);
});

test("a refused POST fails at once with the envelope's message, else PicoLoco didn't answer", async () => {
  for (const [reply, message] of [
    [refuses(409, "VOLUME_UNSUPPORTED", CANT_SET), CANT_SET],
    [rejects(), NO_ANSWER],
    [failsWith(500), NO_ANSWER],
    [() => Promise.resolve({ status: 200, json: () => Promise.resolve({ v: 1, command_id: 3 }) }), NO_ANSWER],
  ]) {
    const { doc, el, env } = await startedVolume(atVolume(50));
    el.volFader.focus();
    doc.keydown({ key: "ArrowUp", code: "ArrowUp" });
    env.repliesTo(volumeUrl(55)).push(reply);
    await fire(env, SEND_DEBOUNCE_MS);
    assert.deepEqual(toast(el), { text: `Volume change didn't go through — ${message}`, led: "led led-red", visible: true });
    assert.deepEqual(level(el), ["50%", "mauve", "50%"]);
    assert.equal(liveTimers(env, 0).length, 0, "no read is requested");
    assert.equal(liveTimers(env, UNCONFIRMED_MS).length, 0);
  }

  // A POST with no answer within 5 s is abandoned.
  const { el, env } = await startedVolume(atVolume(50));
  env.repliesTo(volumeUrl(0)).push(hangs());
  el.btnMute.click(1);
  await fire(env, COMMAND_TIMEOUT_MS);
  assert.ok(env.requests.at(-1).options.signal.aborted);
  assert.equal(toast(el).text, `Mute didn't go through — ${NO_ANSWER}`);
});

test("a higher volume command ID ends the change silently and the card follows the snapshot", async () => {
  const { el, env } = await muted(40, 4);
  env.replies.push(answers(withVolume(25, 5, "queued")));
  await fire(env, 0);
  assert.deepEqual(level(el), ["25%", "mauve", "25%"]);
  assert.deepEqual(volumeCard(el).mute, { disabled: false, pressed: "false", busy: null });
  assert.equal(toast(el).text, "");
  assert.equal(liveTimers(env, UNCONFIRMED_MS).length, 0);
});

test("a refusal, deadline or snapshot while a send waits changes nothing; the waiting send decides", async () => {
  const { doc, el, env } = await startedVolume(atVolume(50));
  const failed = { code: "NO_ACTIVE_DEVICE", message: NO_ACTIVE_DEVICE };
  el.volFader.focus();
  doc.keydown({ key: "ArrowUp", code: "ArrowUp" });
  env.repliesTo(volumeUrl(55)).push(accepts(1));
  await fire(env, SEND_DEBOUNCE_MS);

  doc.keydown({ key: "ArrowUp", code: "ArrowUp" });
  env.replies.push(answers(withVolume(50, 1, "failed", failed)));
  await fire(env, 0);
  await fire(env, UNCONFIRMED_MS);
  const refusal = gated(refuses(409, "VOLUME_UNSUPPORTED", CANT_SET));
  env.repliesTo(volumeUrl(60)).push(refusal.reply);
  await fire(env, SEND_DEBOUNCE_MS);
  doc.keydown({ key: "ArrowUp", code: "ArrowUp" });
  refusal.open();
  await flush();
  assert.deepEqual(level(el), ["65%", "peach", "65%"]);
  assert.equal(toast(el).text, "");

  env.repliesTo(volumeUrl(65)).push(accepts(3));
  await fire(env, SEND_DEBOUNCE_MS);
  env.replies.push(answers(withVolume(65, 3, "done")));
  await fire(env, 0);
  assert.deepEqual(level(el), ["65%", "mauve", "65%"]);
  assert.equal(toast(el).text, "");
});

test("a refusal, deadline or snapshot during a drag changes nothing; the release sends and decides", async () => {
  const { doc, el, env } = await startedVolume(atVolume(50));
  const failed = { code: "NO_ACTIVE_DEVICE", message: NO_ACTIVE_DEVICE };
  el.volFader.focus();
  doc.keydown({ key: "ArrowUp", code: "ArrowUp" });
  env.repliesTo(volumeUrl(55)).push(accepts(1));
  await fire(env, SEND_DEBOUNCE_MS);

  pointer(el, "pointerdown", 80);
  env.replies.push(answers(withVolume(50, 1, "failed", failed)));
  await fire(env, 0);
  await fire(env, UNCONFIRMED_MS);
  const refusal = gated(refuses(409, "VOLUME_UNSUPPORTED", CANT_SET));
  env.repliesTo(volumeUrl(80)).push(refusal.reply);
  await fire(env, SEND_DEBOUNCE_MS);
  refusal.open();
  await flush();
  assert.deepEqual(level(el), ["80%", "peach", "80%"]);
  assert.equal(toast(el).text, "");

  env.repliesTo(volumeUrl(80)).push(accepts(3));
  pointer(el, "pointerup", 80);
  await flush();
  env.replies.push(answers(withVolume(80, 3, "done")));
  await fire(env, 0);
  assert.deepEqual(level(el), ["80%", "mauve", "80%"]);
  assert.equal(toast(el).text, "");
});

test("a reply or deadline of a replaced send is ignored", async () => {
  const { el, env } = await startedVolume(atVolume(40));
  const older = gated(refuses(409, "VOLUME_UNSUPPORTED", CANT_SET));
  pointer(el, "pointerdown", 70);
  env.repliesTo(volumeUrl(70)).push(older.reply);
  pointer(el, "pointerup", 70);
  env.repliesTo(volumeUrl(0)).push(accepts(2));
  el.btnMute.click(1);
  await flush();
  assert.equal(liveTimers(env, UNCONFIRMED_MS).length, 1, "the replaced send's deadline stopped");
  older.open();
  await flush();
  assert.equal(toast(el).text, "");
  assert.deepEqual(level(el), ["Muted", "peach", "0%"]);
  env.replies.push(answers(withVolume(0, 2, "done")));
  await fire(env, 0);
  assert.deepEqual(toast(el), { text: "Muted", led: "led led-green", visible: true });
  // Unmute goes back to the level shown when Mute was pressed.
  env.repliesTo(volumeUrl(70)).push(hangs());
  el.btnMute.click(1);
  assert.equal(volumeRequests(env).at(-1), "/api/volume?percent=70");
});

test("a snapshot of the replaced send's command leaves the newer send waiting", async () => {
  const { el, env } = await muted(40, 1);
  const unmute = gated(accepts(2));
  env.repliesTo(volumeUrl(40)).push(unmute.reply);
  el.btnMute.click(1);
  // The mute is done at 0, but the unmute that replaced it has no ID yet.
  env.replies.push(answers(withVolume(0, 1, "done")));
  await fire(env, 0);
  assert.equal(toast(el).text, "");
  assert.deepEqual(level(el), ["40%", "peach", "40%"]);
  unmute.open();
  await flush();
  env.replies.push(answers(withVolume(40, 2, "done")));
  await fire(env, 0);
  assert.deepEqual(toast(el), { text: "Volume 40%", led: "led led-green", visible: true });
  assert.deepEqual(level(el), ["40%", "mauve", "40%"]);
});

test("with no change unsettled the card follows each snapshot and remembers a level above 0", async () => {
  const { doc, el, env } = await startedVolume(atVolume(59));
  env.replies.push(answers(atVolume(35)));
  await nextPoll(env);
  assert.deepEqual(level(el), ["35%", "mauve", "35%"]);
  assert.equal(el.volFader.getAttribute("aria-valuetext"), "35 percent");
  env.replies.push(answers(atVolume(0)));
  await nextPoll(env);
  assert.deepEqual(level(el), ["Muted", "red", "0%"]);
  // A stretch without volume forgets nothing.
  env.replies.push(answers(atVolume(0, { status: "starting" })));
  await nextPoll(env);
  assert.deepEqual(volumeCard(el), UNAVAILABLE);
  env.replies.push(answers(atVolume(0)));
  await nextPoll(env);
  env.repliesTo(volumeUrl(35)).push(hangs());
  doc.keydown({ key: "m", code: "KeyM" });
  assert.deepEqual(volumeRequests(env), ["/api/volume?percent=35"]);
});

test("when volume becomes unavailable a waiting send is dropped and a drag ends without a send", async () => {
  const waiting = await startedVolume(atVolume(50));
  waiting.el.volFader.focus();
  waiting.doc.keydown({ key: "ArrowUp", code: "ArrowUp" });
  waiting.env.replies.push(answers(atVolume(50, { volume: { supported: false, percent: 50 } })));
  await nextPoll(waiting.env);
  assert.equal(liveTimers(waiting.env, SEND_DEBOUNCE_MS).length, 0, "the waiting send was dropped");
  assert.deepEqual(volumeCard(waiting.el), UNAVAILABLE);
  // Back again, the card shows the snapshot: the change ended silently.
  waiting.env.replies.push(answers(atVolume(50)));
  await nextPoll(waiting.env);
  assert.deepEqual(level(waiting.el), ["50%", "mauve", "50%"]);
  assert.deepEqual(volumeRequests(waiting.env), []);
  assert.equal(toast(waiting.el).text, "");

  const { doc, el, env } = await startedVolume(atVolume(50));
  el.volFader.focus();
  pointer(el, "pointerdown", 80);
  env.replies.push(answers(snapshot({ devices: [] })));
  await nextPoll(env);
  assert.deepEqual(el.volFader.captureLog, [["set", 1], ["release", 1]]);
  assert.equal(doc.activeElement, doc.body);
  pointer(el, "pointermove", 20);
  pointer(el, "pointerup", 20);
  assert.deepEqual(volumeRequests(env), []);
  assert.equal(liveTimers(env, SEND_DEBOUNCE_MS).length, 0);
  assert.deepEqual(volumeCard(el), UNAVAILABLE);
  assert.equal(toast(el).text, "");
});

test("a change that already sent settles as usual while volume is unavailable", async () => {
  const mute = await muted(50, 3);
  const failed = { code: "NO_ACTIVE_DEVICE", message: NO_ACTIVE_DEVICE };
  mute.env.replies.push(answers(withVolume(50, 3, "failed", failed, { devices: [] })));
  await fire(mute.env, 0);
  assert.deepEqual(toast(mute.el), { text: `Mute didn't go through — ${NO_ACTIVE_DEVICE}`, led: "led led-red", visible: true });
  assert.deepEqual(volumeCard(mute.el), UNAVAILABLE);

  // A drag outlives its earlier send's deadline, then volume goes away: that
  // send fails as unconfirmed.
  const { el, env } = await startedVolume(atVolume(50));
  pointer(el, "pointerdown", 60);
  env.repliesTo(volumeUrl(60)).push(accepts(1));
  await fire(env, SEND_DEBOUNCE_MS);
  await fire(env, UNCONFIRMED_MS);
  assert.equal(toast(el).text, "", "ignored during the drag");
  // The accepted reply asked for a read, which brings the snapshot.
  env.replies.push(answers(atVolume(60, { volume: { supported: false, percent: 60 } })));
  await fire(env, 0);
  assert.deepEqual(toast(el), { text: `Volume change didn't go through — ${UNCONFIRMED}`, led: "led led-red", visible: true });
  assert.deepEqual(volumeCard(el), UNAVAILABLE);

  // The release sends again after that deadline: the new send waits, and a
  // snapshot without volume no longer fails it at once.
  const resent = await startedVolume(atVolume(50));
  pointer(resent.el, "pointerdown", 60);
  resent.env.repliesTo(volumeUrl(60)).push(accepts(1));
  await fire(resent.env, SEND_DEBOUNCE_MS);
  await fire(resent.env, UNCONFIRMED_MS);
  resent.env.repliesTo(volumeUrl(70)).push(accepts(2));
  pointer(resent.el, "pointermove", 70);
  pointer(resent.el, "pointerup", 70);
  await flush();
  resent.env.replies.push(answers(atVolume(70, { volume: { supported: false, percent: 70 } })));
  await fire(resent.env, 0);
  assert.equal(toast(resent.el).text, "");
  assert.deepEqual(volumeCard(resent.el), UNAVAILABLE);
  resent.env.replies.push(answers(withVolume(70, 2, "done")));
  await nextPoll(resent.env);
  assert.deepEqual(level(resent.el), ["70%", "mauve", "70%"]);
  assert.equal(toast(resent.el).text, "");
});

test("a send accepted during a drag keeps its command ID, so a drag that volume ends can still be confirmed", async () => {
  const { el, env } = await startedVolume(atVolume(50));
  pointer(el, "pointerdown", 70);
  env.repliesTo(volumeUrl(70)).push(accepts(1));
  await fire(env, SEND_DEBOUNCE_MS);
  assert.equal(liveTimers(env, 0).length, 1, "the accepted reply asks for a read at once, even during the drag");
  // Volume goes away: the drag ends without a send, and the change waits.
  env.replies.push(answers(atVolume(50, { volume: { supported: false, percent: 50 } })));
  await fire(env, 0);
  assert.deepEqual(el.volFader.captureLog, [["set", 1], ["release", 1]]);
  assert.deepEqual(volumeRequests(env), ["/api/volume?percent=70"]);
  // Back again with the drag's level: its send is confirmed, with no failure.
  env.replies.push(answers(withVolume(70, 1, "done")));
  await nextPoll(env);
  assert.deepEqual(level(el), ["70%", "mauve", "70%"]);
  assert.equal(toast(el).text, "");
  assert.equal(liveTimers(env, UNCONFIRMED_MS).length, 0);
});

test("shortcutFor names mute for m or M and theme for t or T, and leaves the arrows to a focused slider unless it is aria-disabled", () => {
  const body = { tagName: "BODY" };
  const slider = new FakeElement([], "DIV");
  slider.setAttribute("role", "slider");
  for (const [lower, upper, name] of [["m", "M", "mute"], ["t", "T", "theme"]]) {
    assert.equal(shortcutFor({ key: lower }, body), name);
    assert.equal(shortcutFor({ key: upper, shiftKey: true }, body), name);
    assert.equal(shortcutFor({ key: lower }, { tagName: "BUTTON" }), name);
    assert.equal(shortcutFor({ key: lower }, slider), name);
    for (const modifier of ["ctrlKey", "metaKey", "altKey", "repeat"]) {
      assert.equal(shortcutFor({ key: lower, [modifier]: true }, body), null, modifier);
    }
    assert.equal(shortcutFor({ key: lower }, { tagName: "INPUT" }), null);
    assert.equal(shortcutFor({ key: upper }, { tagName: "DIV", isContentEditable: true }), null);
  }
  // On a layout of another script the physical M and T keys still work,
  // under the same rules; a Latin letter is always taken as typed.
  for (const [key, code, name] of [["μ", "KeyM", "mute"], ["τ", "KeyT", "theme"], ["ь", "KeyM", "mute"], ["е", "KeyT", "theme"]]) {
    assert.equal(shortcutFor({ key, code }, body), name, key);
    assert.equal(shortcutFor({ key, code, ctrlKey: true }, body), null, `${key} with Ctrl`);
    assert.equal(shortcutFor({ key, code }, { tagName: "INPUT" }), null, `${key} in a field`);
  }
  assert.equal(shortcutFor({ key: "y", code: "KeyT" }, body), null, "Dvorak's y on the T key");
  assert.equal(shortcutFor({ key: "t", code: "KeyK" }, body), "theme", "Dvorak's t");
  assert.equal(shortcutFor({ key: "Dead", code: "KeyT" }, body), null);
  assert.equal(shortcutFor({ key: "ArrowLeft" }, slider), null);
  assert.equal(shortcutFor({ key: "ArrowRight" }, slider), null);
  assert.equal(shortcutFor({ key: " ", code: "Space" }, slider), "playPause");
  // A slider that can't be used leaves the arrows to Previous and Next.
  slider.setAttribute("aria-disabled", "true");
  assert.equal(shortcutFor({ key: "ArrowLeft" }, slider), "prev");
  assert.equal(shortcutFor({ key: "ArrowRight" }, slider), "next");
  assert.equal(shortcutFor({ key: "ArrowLeft", altKey: true }, slider), null);
  slider.setAttribute("aria-disabled", "false");
  assert.equal(shortcutFor({ key: "ArrowLeft" }, slider), null);
  const bar = new FakeElement([], "DIV");
  bar.setAttribute("role", "progressbar");
  assert.equal(shortcutFor({ key: "ArrowLeft" }, bar), "prev");
});

test("the volume rules", () => {
  assert.equal(volumeUrl(30), "/api/volume?percent=30");
  assert.equal(VOLUME_STEP, 5);
  assert.equal(SEND_DEBOUNCE_MS, 120);
  assert.equal(levelAt(100, FADER), 0);
  assert.equal(levelAt(300, FADER), 100);
  assert.equal(levelAt(201, FADER), 51, "rounded");
  assert.equal(levelAt(50, FADER), 0, "clamped");
  assert.equal(levelAt(400, FADER), 100, "clamped");
  assert.equal(levelAt(150, { ...FADER, width: 0 }), 0);
  assert.equal(keyLevel({ key: "ArrowLeft" }, 3), 0);
  assert.equal(keyLevel({ key: "ArrowDown" }, 40), 35);
  assert.equal(keyLevel({ key: "ArrowRight", shiftKey: true, repeat: true }, 40), 45);
  assert.equal(keyLevel({ key: "ArrowUp" }, 98), 100);
  assert.equal(keyLevel({ key: "Home" }, 40), 0);
  assert.equal(keyLevel({ key: "End" }, 40), 100);
  for (const modifier of ["ctrlKey", "metaKey", "altKey"]) {
    assert.equal(keyLevel({ key: "ArrowRight", [modifier]: true }, 40), null, modifier);
  }
  for (const key of ["m", "PageUp", " ", "Enter"]) {
    assert.equal(keyLevel({ key }, 40), null, key);
  }
  assert.deepEqual([readoutText(null), readoutText(0), readoutText(74)], ["—", "Muted", "74%"]);
  assert.deepEqual([valueText(0), valueText(74), valueText(null)], ["Muted", "74 percent", "Not available"]);
  assert.deepEqual([muteTarget(40, null), muteTarget(40, 70), muteTarget(0, 40), muteTarget(0, null), muteTarget(0, 0)], [0, 0, 40, 50, 50]);
  assert.equal(volumeFailedText("volume", "x"), "Volume change didn't go through — x");
  assert.equal(volumeFailedText("mute", "x"), "Mute didn't go through — x");
  assert.equal(volumeFailedText("unmute", "x"), "Unmute didn't go through — x");
  assert.deepEqual([volumeConfirmedText(0), volumeConfirmedText(40)], ["Muted", "Volume 40%"]);
  assert.equal(VOLUME_COPY.helper, "Volume not available on this device.");
});

test("a volume change settles by its command and the snapshot's level, in the spec's order", () => {
  const change = (id = 3) => ({ id, level: 70, baseline: 59 });
  assert.deepEqual(volumeOutcomeOf(withVolume(70, 3, "done"), change()), { kind: "confirmed", level: 70 });
  assert.deepEqual(volumeOutcomeOf(withVolume(69, 3, "done"), change()), { kind: "confirmed", level: 69 }, "left the baseline");
  assert.deepEqual(volumeOutcomeOf(withVolume(59, 3, "done"), change()), { kind: "waiting" }, "still the baseline");
  assert.deepEqual(volumeOutcomeOf(withVolume(59, 3, "done"), { id: 3, level: 59, baseline: 59 }), { kind: "confirmed", level: 59 });
  assert.deepEqual(volumeOutcomeOf(withVolume(70, 3, "done", null, { devices: [] }), change()), { kind: "waiting" }, "no level");
  assert.deepEqual(volumeOutcomeOf(withVolume(70, 3, "sent"), change()), { kind: "waiting" });
  assert.deepEqual(volumeOutcomeOf(withVolume(59, 3, "failed", { code: "OFFLINE", message: "PicoLoco can't reach the internet." }), change()), {
    kind: "failed",
    message: "PicoLoco can't reach the internet.",
  });
  assert.deepEqual(volumeOutcomeOf(withVolume(59, 3, "failed"), change()), { kind: "failed", message: NO_ANSWER });
  assert.deepEqual(volumeOutcomeOf(withVolume(70, 4, "done"), change()), { kind: "superseded" });
  assert.deepEqual(volumeOutcomeOf(withVolume(70, 2, "done"), change()), { kind: "waiting" });
  assert.deepEqual(volumeOutcomeOf(atVolume(70), change()), { kind: "waiting" });
  assert.deepEqual(volumeOutcomeOf(withVolume(70, 3, "done"), change(null)), { kind: "waiting" }, "not accepted yet");
});

// --- Hidden tab -----------------------------------------------------------------

// Starts the one scheduled 2.5 s read without waiting for it; returns the
// promise of its settling.
function startNextPoll(env) {
  const polls = pendingPolls(env);
  assert.equal(polls.length, 1, "exactly one poll is scheduled");
  polls[0].cleared = true;
  return polls[0].callback();
}

const syncs = () => () => Promise.resolve({ status: 202, json: () => Promise.resolve({ v: 1 }) });

function urlsSince(env, count) {
  return env.requests.slice(count).map((request) => request.url);
}

test("a hidden tab starts no read, due or requested, and showing it again reads at once", async () => {
  const { doc, el, env } = await started();
  const count = env.requests.length;
  doc.setHidden(true);
  await nextPoll(env);
  env.repliesTo("/api/next").push(accepts(1));
  el.btnNext.click();
  await flush();
  await fire(env, 0);
  el.btnSyncState.click();
  await fire(env, 0);
  assert.deepEqual(urlsSince(env, count), ["/api/next"], "no read and no Sync post while hidden");
  assert.equal(pendingPolls(env).length + liveTimers(env, 0).length, 0, "nothing scheduled");

  // Shown again: one read at once, which posts the waiting Sync first.
  env.repliesTo(SYNC_URL).push(syncs());
  env.replies.push(answers(withCommand({ track: OTHER_TRACK, progress_ms: 0 }, 1, "next", "done")));
  doc.setHidden(false);
  await fire(env, 0);
  assert.deepEqual(urlsSince(env, count), ["/api/next", SYNC_URL, STATE_URL]);
  assert.deepEqual(busy(el), [], "Next was confirmed");
  assert.equal(pendingPolls(env).length, 1);
});

test("a page that loads hidden reads nothing until it is shown", async () => {
  const doc = fakeDocument();
  const env = fakeEnv();
  doc.hidden = true;
  await createConsole(doc, env).start();
  assert.equal(env.requests.length, 0);
  assert.equal(pendingPolls(env).length + liveTimers(env, 0).length, 0);
  env.replies.push(answers(snapshot()));
  doc.setHidden(false);
  await fire(env, 0);
  assert.deepEqual(urlsSince(env, 0), [STATE_URL]);
  assert.equal(doc.el.trackTitle.textContent, "Placeholder Track");
  assert.equal(pendingPolls(env).length, 1);
});

test("a read in flight when the tab hides still renders, then schedules none", async () => {
  const { doc, el, env } = await started();
  const read = gated(answers(snapshot({ track: OTHER_TRACK })));
  env.replies.push(read.reply);
  const settled = startNextPoll(env);
  doc.setHidden(true);
  read.open();
  await settled;
  assert.equal(el.trackTitle.textContent, "Another Track");
  assert.equal(pendingPolls(env).length + liveTimers(env, 0).length, 0);
  doc.setHidden(false);
  assert.equal(liveTimers(env, 0).length, 1, "shown again, a read goes at once");
});

test("showing the tab while a read is in flight reads again right after it, never two at once", async () => {
  const { doc, env } = await started();
  const read = gated(answers(snapshot()));
  env.replies.push(read.reply);
  const settled = startNextPoll(env);
  doc.setHidden(true);
  doc.setHidden(false);
  assert.equal(liveTimers(env, 0).length, 0, "no second read while one is in flight");
  read.open();
  await settled;
  assert.equal(liveTimers(env, 0).length, 1, "the next read goes at once");
  assert.equal(pendingPolls(env).length, 0);
});

// --- Sync -------------------------------------------------------------------------

const SYNCED = Object.freeze({ text: "Synced with picoloco.local", led: "led led-green", visible: true });

function syncFailed(message) {
  return { text: `Sync didn't go through — ${message}`, led: "led led-red", visible: true };
}

test("Sync with no read in flight posts /api/sync, then reads at once in the same read, and says Synced", async () => {
  const { el, env } = await started();
  const count = env.requests.length;
  env.repliesTo(SYNC_URL).push(syncs());
  env.replies.push(answers(snapshot({ track: OTHER_TRACK })));
  el.btnSyncState.click(1);
  assert.equal(pendingPolls(env).length, 0, "the read timer was cancelled");
  await fire(env, 0);
  assert.deepEqual(urlsSince(env, count), [SYNC_URL, STATE_URL]);
  const post = env.requests[count];
  assert.equal(post.options.method, "POST");
  assert.equal(post.options.cache, "no-store");
  assert.equal(el.trackTitle.textContent, "Another Track");
  assert.deepEqual(toast(el), SYNCED);
  assert.equal(pendingPolls(env).length, 1, "the next read goes 2.5 s later");
  assert.equal(liveTimers(env, COMMAND_TIMEOUT_MS).length, 0, "the POST's and the read's timeouts were cleared");
});

test("a refused or unanswered Sync reads nothing, says why in red, and the next read goes 2.5 s later", async () => {
  const cases = [
    [refuses(503, "AUTH_EXPIRED", "Spotify needs re-authorizing."), "Spotify needs re-authorizing."],
    [refuses(503, "STARTING", ""), NO_ANSWER],
    [failsWith(404), NO_ANSWER],
    [notJson(), NO_ANSWER],
    [rejects(), NO_ANSWER],
  ];
  for (const [reply, message] of cases) {
    const { el, env } = await started();
    const count = env.requests.length;
    env.repliesTo(SYNC_URL).push(reply);
    el.btnSyncState.click();
    await fire(env, 0);
    assert.deepEqual(urlsSince(env, count), [SYNC_URL], message);
    assert.deepEqual(toast(el), syncFailed(message));
    assert.equal(el.trackTitle.textContent, "Placeholder Track");
    assert.equal(pendingPolls(env).length, 1);
  }
});

test("a Sync with no answer within 5 s is abandoned, and a press while it waits posts nothing more", async () => {
  const { el, env } = await started();
  env.repliesTo(SYNC_URL).push(hangs());
  el.btnSyncState.click();
  const [read] = liveTimers(env, 0);
  read.cleared = true;
  const settled = read.callback();
  el.btnSyncState.click();
  assert.equal(liveTimers(env, 0).length, 0);
  const timeout = liveTimers(env, COMMAND_TIMEOUT_MS);
  assert.equal(timeout.length, 1, "the POST has a 5 s timeout");
  timeout[0].callback();
  await settled;
  assert.ok(env.requests.at(-1).options.signal.aborted);
  assert.equal(env.requests.filter((request) => request.url === SYNC_URL).length, 1);
  assert.deepEqual(toast(el), syncFailed(NO_ANSWER));
  assert.equal(pendingPolls(env).length, 1);
});

test("a Sync while a read is in flight waits for it and posts nothing, and another press does nothing more", async () => {
  const { el, env } = await started();
  const read = gated(answers(snapshot({ track: OTHER_TRACK })));
  env.replies.push(read.reply);
  const settled = startNextPoll(env);
  el.btnSyncState.click();
  el.btnSyncState.click();
  assert.equal(liveTimers(env, 0).length, 0, "no second read");
  read.open();
  await settled;
  assert.equal(env.requests.filter((request) => request.url === SYNC_URL).length, 0);
  assert.equal(el.trackTitle.textContent, "Another Track");
  assert.deepEqual(toast(el), SYNCED);
  assert.equal(pendingPolls(env).length, 1);

  // A Sync that waits for a read that fails waits for its retry too, and
  // says so when that fails as well.
  const failing = gated(rejects());
  env.replies.push(failing.reply, rejects());
  const failed = startNextPoll(env);
  el.btnSyncState.click();
  failing.open();
  const shown = toastsShown(el);
  await failed;
  assert.deepEqual(shown, [], "the first failure shows nothing");
  await retry(env);
  assert.deepEqual(toast(el), syncFailed(NO_ANSWER));
  assert.equal(env.requests.filter((request) => request.url === SYNC_URL).length, 0);
});

test("a Sync's toast comes after its read settles a pending command", async () => {
  const { el, env } = await accepted("btnNext", 1);
  env.repliesTo(SYNC_URL).push(syncs());
  env.replies.push(answers(withCommand({ track: OTHER_TRACK, progress_ms: 0 }, 1, "next", "done")));
  el.btnSyncState.click();
  await fire(env, 0);
  assert.deepEqual(busy(el), [], "Next was confirmed");
  assert.equal(note(el), null);
  assert.deepEqual(toast(el), SYNCED);
});

test("postSync answers ok only for a v1 202, else the envelope's message or PicoLoco didn't answer", async () => {
  const replying = (status, body) => () => Promise.resolve({ status, json: () => Promise.resolve(body) });
  const cases = [
    [syncs(), { ok: true }],
    [replying(202, { v: 2 }), { message: NO_ANSWER }],
    [replying(202, null), { message: NO_ANSWER }],
    [replying(200, { v: 1 }), { message: NO_ANSWER }],
    [refuses(503, "AUTH_EXPIRED", "Spotify needs re-authorizing."), { message: "Spotify needs re-authorizing." }],
    [refuses(503, "STARTING", ""), { message: NO_ANSWER }],
    [notJson(), { message: NO_ANSWER }],
    [rejects(), { message: NO_ANSWER }],
  ];
  for (const [reply, answer] of cases) {
    const env = fakeEnv();
    env.repliesTo(SYNC_URL).push(reply);
    assert.deepEqual(await postSync(env), answer);
    assert.equal(env.requests[0].url, "/api/sync");
    assert.equal(env.requests[0].options.method, "POST");
    assert.equal(env.requests[0].options.cache, "no-store");
    assert.equal(env.requests[0].options.headers?.["X-PicoLoco-Request"], "1");
    assert.ok(env.timeouts.every((timer) => timer.cleared), "its timeout was cleared");
  }

  // Abandoned after 5 s, or once its cancel signal aborts.
  const slow = fakeEnv();
  slow.repliesTo(SYNC_URL).push(hangs());
  const waiting = postSync(slow);
  liveTimers(slow, COMMAND_TIMEOUT_MS)[0].callback();
  assert.deepEqual(await waiting, { message: NO_ANSWER });
  const cancelled = fakeEnv();
  cancelled.repliesTo(SYNC_URL).push(hangs());
  const cancel = new AbortController();
  const posting = postSync(cancelled, cancel.signal);
  cancel.abort();
  assert.deepEqual(await posting, { message: NO_ANSWER });
  assert.ok(cancelled.requests[0].options.signal.aborted);
});

// --- Modes ------------------------------------------------------------------------

// The dock's pill, the pressed mode button and the stage's tag.
function modeView(el) {
  return {
    pill: el.dockModePill.textContent,
    mauvePill: el.dockModePill.classes.has("live"),
    live: el.btnLiveMode.getAttribute("aria-pressed"),
    simulator: el.btnSimMode.getAttribute("aria-pressed"),
    tag: !el.simulatorTag.hidden,
  };
}

const LIVE_VIEW = Object.freeze({ pill: "Live", mauvePill: true, live: "true", simulator: "false", tag: false });
const SIMULATOR_VIEW = Object.freeze({ pill: "Simulator", mauvePill: false, live: "false", simulator: "true", tag: true });
const CONNECTED = Object.freeze({ text: "Connected to Live Pico API", led: "led led-mauve", visible: true });
const BACK_ONLINE = Object.freeze({ text: "Back online", led: "led led-green", visible: true });
// The announcements of a failure: the stage's lines, in a red toast.
const UNREACHABLE_TOAST = Object.freeze({ text: "Can't reach picoloco. Check the Wi-Fi. Retrying…", led: "led led-red", visible: true });
const NOT_RESPONDING_TOAST = Object.freeze({ text: "Spotify isn't responding. Retrying…", led: "led led-red", visible: true });
const REAUTHORIZE_TOAST = Object.freeze({
  text: "Spotify needs re-authorizing. George has to update the Pico.",
  led: "led led-red",
  visible: true,
});
const SIMULATOR_ACTIVE = Object.freeze({ text: "Simulator mode active", led: "led led-green", visible: true });
const SIM_NAMES = ["MacBook Pro M4", "Living Room Sonos", "iPhone 15", "Desk Audio", "Lounge TV", "Kitchen Speaker"];

// A started Live console switched to Simulator, whose first snapshot has
// arrived and whose toast is dismissed.
async function inSimulator(first = snapshot()) {
  const console = await started(first);
  console.el.btnSimMode.click(1);
  await fire(console.env, 0);
  dismissToast(console.el);
  return console;
}

test("every load starts in Live and says Connected to Live Pico API once, after the first snapshot", async () => {
  const doc = fakeDocument();
  const env = fakeEnv();
  const first = gated(answers(snapshot()));
  env.replies.push(first.reply);
  const starting = createConsole(doc, env).start();
  const { el } = doc;
  assert.deepEqual(modeView(el), LIVE_VIEW);
  assert.deepEqual([el.trackTitle.textContent, el.trackArtist.textContent], ["Connecting…", "picoloco.local"]);
  assert.equal(toast(el).text, "", "nothing before a Live response");
  assert.equal(el.btnSyncState.disabled, false);
  first.open();
  await starting;
  assert.deepEqual(toast(el), CONNECTED);
  dismissToast(el);
  env.replies.push(answers(snapshot()));
  await nextPoll(env);
  assert.equal(toast(el).text, "", "only once");
  assert.equal(el.btnSyncState.disabled, false);
});

test("failed first reads announce the Pico unreachable and show the first load unreachable, and the snapshot after them says Back online instead of Connected", async () => {
  const doc = fakeDocument();
  const env = fakeEnv();
  const shown = toastsShown(doc.el);
  env.replies.push(rejects(), rejects());
  await createConsole(doc, env).start();
  const { el } = doc;
  assert.deepEqual(shown, [], "the first failure shows nothing");
  assert.equal(el.trackTitle.textContent, "Connecting…");
  await retry(env);
  assert.deepEqual(toast(el), UNREACHABLE_TOAST);
  assert.equal(el.bannerLastError.textContent, "Last error: GET /api/state failed: no answer.", "not the announcement");
  assert.deepEqual(shows(el), {
    label: "Paused",
    playing: false,
    vinylOut: false,
    spinning: false,
    moving: false,
    title: "Can't reach picoloco",
    artist: "Check the Wi-Fi. Retrying…",
    device: "No Active Device",
  });
  assert.ok(el.trackArtist.classes.has("is-error"));
  // Otherwise as on first load.
  assert.equal(el.deviceState.textContent, "Looking for devices…");
  assert.equal(el.deviceState.hidden, false);
  assert.equal(cards(el).length, 0);
  assert.deepEqual(KEY_IDS.map((id) => el[id].disabled), [true, true, true]);
  assert.deepEqual(volumeCard(el), UNAVAILABLE);
  assert.deepEqual([el.timeElapsed.textContent, el.timeTotal.textContent], ["00:00", "00:00"]);

  env.replies.push(answers(snapshot()));
  await nextPoll(env);
  assert.deepEqual(toast(el), BACK_ONLINE);
  assert.equal(el.trackTitle.textContent, "Placeholder Track");
  dismissToast(el);
  env.replies.push(answers(snapshot()));
  await nextPoll(env);
  assert.equal(toast(el).text, "", "it was connected all the same");
  assert.deepEqual(shown, [UNREACHABLE_TOAST.text, BACK_ONLINE.text]);
});

test("switching to Simulator aborts the Live read, ignores the late Live replies and shows the Simulator at once", async () => {
  const { el, env } = await started();
  const command = gated(accepts(1));
  env.repliesTo("/api/next").push(command.reply);
  el.btnNext.click(1);
  const read = gated(answers(snapshot({ track: OTHER_TRACK })));
  env.replies.push(read.reply);
  const settled = startNextPoll(env);
  const count = env.requests.length;

  el.btnSimMode.click(1);
  assert.ok(env.requests.at(-1).options.signal.aborted, "the Live read was aborted");
  assert.deepEqual(modeView(el), SIMULATOR_VIEW);
  assert.equal(el.trackTitle.textContent, "Connecting…");
  await fire(env, 0);
  assert.deepEqual([el.trackTitle.textContent, el.trackArtist.textContent], ["Pneuma", "Tool"]);
  assert.equal(el.activeDeviceLabel.textContent, "MacBook Pro M4");
  assert.deepEqual([...cards(el)].map((card) => face(card).name), SIM_NAMES);
  assert.deepEqual(level(el), ["74%", "mauve", "74%"]);
  assert.deepEqual(toast(el), SIMULATOR_ACTIVE);

  // The Live 202 and the Live snapshot arrive late and change nothing.
  command.open();
  read.open();
  await settled;
  await flush();
  assert.equal(el.trackTitle.textContent, "Pneuma");
  assert.deepEqual(busy(el), []);
  assert.deepEqual(toast(el), SIMULATOR_ACTIVE);
  assert.equal(liveTimers(env, 0).length, 0, "the late 202 asked for no read");
  assert.equal(pendingPolls(env).length, 1, "only the Simulator's next read");
  assert.equal(env.requests.length, count, "env.fetch is never called in Simulator");
});

test("a late Sync 202 from before a switch reads nothing and says nothing", async () => {
  const { el, env } = await started();
  const post = gated(syncs());
  env.repliesTo(SYNC_URL).push(post.reply);
  el.btnSyncState.click(1);
  const [read] = liveTimers(env, 0);
  read.cleared = true;
  const settled = read.callback();
  el.btnSimMode.click(1);
  assert.ok(env.requests.at(-1).options.signal.aborted, "the Sync post was aborted");
  await fire(env, 0);
  assert.deepEqual(toast(el), SIMULATOR_ACTIVE, "the waiting Sync was dropped silently");

  // Back in Live before the old 202 arrives: it still reads nothing.
  el.btnLiveMode.click(1);
  const count = env.requests.length;
  post.open();
  await settled;
  await flush();
  assert.equal(env.requests.length, count, "no read after the late 202");
  assert.deepEqual(toast(el), { ...SIMULATOR_ACTIVE, visible: false }, "the switch hid the old toast, and the 202 brought none");
  assert.equal(el.trackTitle.textContent, "Connecting…");
  env.replies.push(answers(snapshot()));
  await fire(env, 0);
  assert.deepEqual(urlsSince(env, count), [STATE_URL], "only the new Live read");
  assert.deepEqual(toast(el), CONNECTED);
});

test("a switch ends a pending command, transfer and volume change silently, with their timers", async () => {
  const { el, env } = await startedVolume(atVolume(40, { devices: [SPEAKER, PHONE, KITCHEN] }));
  env.repliesTo("/api/next").push(accepts(1));
  el.btnNext.click(1);
  await flush();
  env.repliesTo(deviceUrl(PHONE.id)).push(accepts(2));
  cards(el)[1].click(1);
  await flush();
  // A drag whose level already went and was accepted, still in progress.
  pointer(el, "pointerdown", 70);
  env.repliesTo(volumeUrl(70)).push(accepts(3));
  await fire(env, SEND_DEBOUNCE_MS);
  pointer(el, "pointermove", 60);
  assert.deepEqual(busy(el), ["btnNext"]);
  assert.equal(metaOf(cards(el)[1]), "Connecting…");
  assert.deepEqual(level(el), ["60%", "peach", "60%"]);
  assert.equal(liveTimers(env, UNCONFIRMED_MS).length, 3, "the command's, the transfer's and the volume's");
  const before = toast(el);

  el.btnSimMode.click(1);
  assert.deepEqual(busy(el), []);
  for (const ms of [STILL_WAITING_MS, UNCONFIRMED_MS, SEND_DEBOUNCE_MS]) {
    assert.equal(liveTimers(env, ms).length, 0, `the ${ms} ms timers`);
  }
  assert.deepEqual(el.volFader.captureLog, [["set", 1], ["release", 1]], "the drag ended");
  pointer(el, "pointerup", 60);
  assert.deepEqual(volumeRequests(env), ["/api/volume?percent=70"], "without a send");
  assert.deepEqual(toast(el), { ...before, visible: false }, "silently: the old toast goes, and no new one comes");
  assert.equal(liveTimers(env, TOAST_MS).length, 0, "the old toast's timer was cleared");
  assert.deepEqual([el.trackTitle.textContent, el.trackArtist.textContent], ["Connecting…", "picoloco.local"]);
  assert.equal(el.deviceState.textContent, "Looking for devices…");
  assert.equal(cards(el).length, 0);
  assert.deepEqual(volumeCard(el), UNAVAILABLE);

  await fire(env, 0);
  assert.deepEqual(level(el), ["74%", "mauve", "74%"], "the Simulator's own level");
  assert.deepEqual(busy(el), []);
  assert.ok([...cards(el)].every((card) => metaOf(card) !== "Connecting…"));
});

test("a switch clears the failure note and the level unmute goes back to", async () => {
  const { el, env } = await startedVolume(atVolume(40));
  env.repliesTo("/api/prev").push(refuses(409, "RESTRICTED_DEVICE", RESTRICTED));
  el.btnPrev.click(1);
  await flush();
  assert.equal(note(el), `Previous didn't go through — ${RESTRICTED}`);
  el.btnSimMode.click(1);
  assert.equal(note(el), null);
  assert.equal(el.failureNote.textContent, "");

  // Straight back to Live, whose first snapshot is muted: unmute goes to 50,
  // not to the 40 known before the switch.
  el.btnLiveMode.click(1);
  env.replies.push(answers(atVolume(0)));
  await fire(env, 0);
  env.repliesTo(volumeUrl(50)).push(hangs());
  el.btnMute.click(1);
  assert.deepEqual(volumeRequests(env), ["/api/volume?percent=50"]);
});

test("in Simulator every control settles as in Live, and env.fetch is never called", async () => {
  const { doc, el, env } = await inSimulator();
  el.volFader.rect = { ...FADER };
  const count = env.requests.length;
  const act = async (action) => {
    action();
    await flush();
    await fire(env, 0);
    return toast(el);
  };

  assert.deepEqual(await act(() => el.btnNext.click(1)), { text: "Next: No One Knows", led: "led led-green", visible: true });
  assert.deepEqual(await act(() => el.btnPlayPause.click(1)), { text: "Paused", led: "led led-green", visible: true });
  assert.equal(el.playbackStatusLabel.textContent, "Paused");
  assert.deepEqual(await act(() => el.btnPrev.click(1)), {
    text: "Previous: Pneuma",
    led: "led led-green",
    visible: true,
  });
  assert.deepEqual(await act(() => cards(el)[1].click(1)), {
    text: "Playing on Living Room Sonos",
    led: "led led-green",
    visible: true,
  });
  assert.equal(el.activeDeviceLabel.textContent, "Living Room Sonos");
  await act(() => {
    pointer(el, "pointerdown", 30);
    pointer(el, "pointerup", 30);
  });
  assert.deepEqual(level(el), ["30%", "mauve", "30%"]);
  assert.deepEqual(await act(() => doc.keydown({ key: "m", code: "KeyM" })), { text: "Muted", led: "led led-green", visible: true });
  assert.deepEqual(await act(() => doc.keydown({ key: "m", code: "KeyM" })), {
    text: "Volume 30%",
    led: "led led-green",
    visible: true,
  });
  assert.deepEqual(await act(() => el.btnSyncState.click(1)), {
    text: "State refreshed",
    led: "led led-green",
    visible: true,
  });
  assert.equal(note(el), null);
  assert.equal(env.requests.length, count, "nothing reached env.fetch");
});

test("back to Live shows the first-load state, reads Live at once and says Connected again", async () => {
  const { el, env } = await inSimulator();
  el.btnLiveMode.click(1);
  assert.deepEqual(modeView(el), LIVE_VIEW);
  assert.deepEqual(shows(el), {
    label: "Paused",
    playing: false,
    vinylOut: false,
    spinning: false,
    moving: false,
    title: "Connecting…",
    artist: "picoloco.local",
    device: "No Active Device",
  });
  assert.equal(toast(el).text, "", "nothing before a Live response");
  const count = env.requests.length;
  env.replies.push(answers(snapshot()));
  await fire(env, 0);
  assert.deepEqual(urlsSince(env, count), [STATE_URL]);
  assert.equal(el.trackTitle.textContent, "Placeholder Track");
  assert.deepEqual(toast(el), CONNECTED);
});

test("a click on the mode already shown does nothing", async () => {
  const { el, env } = await started();
  el.btnLiveMode.click(1);
  assert.equal(liveTimers(env, 0).length, 0);
  assert.equal(pendingPolls(env).length, 1);
  assert.equal(el.trackTitle.textContent, "Placeholder Track");
  assert.deepEqual(modeView(el), LIVE_VIEW);

  const simulator = await inSimulator();
  simulator.el.btnSimMode.click(1);
  assert.equal(liveTimers(simulator.env, 0).length, 0);
  assert.equal(pendingPolls(simulator.env).length, 1);
  assert.equal(simulator.el.trackTitle.textContent, "Pneuma");
  assert.equal(toast(simulator.el).text, "");
});

test("a transfer pending at a switch is dropped: its late 202 asks for no read, and back in Live its card is not Connecting…", async () => {
  const listed = snapshot({ devices: [SPEAKER, PHONE] });
  const { el, env } = await started(listed);
  const transfer = gated(accepts(2));
  env.repliesTo(deviceUrl(PHONE.id)).push(transfer.reply);
  cards(el)[1].click(1);
  await flush();
  assert.equal(metaOf(cards(el)[1]), "Connecting…");

  el.btnSimMode.click(1);
  await fire(env, 0);
  transfer.open();
  await flush();
  assert.equal(liveTimers(env, 0).length, 0, "the late 202 asked for no read");
  assert.equal(pendingPolls(env).length, 1, "only the Simulator's next read");

  el.btnLiveMode.click(1);
  env.replies.push(answers(listed));
  await fire(env, 0);
  assert.equal(face(cards(el)[1]).name, PHONE.name);
  assert.equal(metaOf(cards(el)[1]), "Smartphone", "not Connecting…");
  assert.equal(cards(el)[1].getAttribute("aria-busy"), null);
});

test("a read asked for while one was in flight does not carry over a switch", async () => {
  const { el, env } = await started();
  const read = gated(answers(snapshot({ track: OTHER_TRACK })));
  env.replies.push(read.reply);
  const settled = startNextPoll(env);
  env.repliesTo("/api/next").push(accepts(1));
  el.btnNext.click(1);
  await flush();
  assert.equal(liveTimers(env, 0).length, 0, "the 202 waits for the read in flight");

  el.btnSimMode.click(1);
  await fire(env, 0);
  assert.equal(el.trackTitle.textContent, "Pneuma");
  assert.equal(liveTimers(env, 0).length, 0, "no read at once carried over from Live");
  assert.equal(pendingPolls(env).length, 1, "the Simulator's next read goes 2.5 s later");

  read.open();
  await settled;
  assert.equal(el.trackTitle.textContent, "Pneuma", "the late Live read changed nothing");
});

test("choosing Simulator again starts the demo over", async () => {
  const { el, env } = await inSimulator();
  el.btnNext.click(1);
  await flush();
  await fire(env, 0);
  assert.equal(el.trackTitle.textContent, "No One Knows");

  el.btnLiveMode.click(1);
  env.replies.push(answers(snapshot()));
  await fire(env, 0);
  assert.equal(el.trackTitle.textContent, "Placeholder Track");

  el.btnSimMode.click(1);
  await fire(env, 0);
  assert.deepEqual([el.trackTitle.textContent, el.trackArtist.textContent], ["Pneuma", "Tool"]);
  assert.equal(el.activeDeviceLabel.textContent, "MacBook Pro M4");
  assert.deepEqual(level(el), ["74%", "mauve", "74%"]);
});

// --- Simulator --------------------------------------------------------------------

// A simulator on a clock the test sets, and its answers as { status, body }.
function simulator(at = 0) {
  const clock = { now: at };
  const sim = createSimulator(() => clock.now);
  const call = async (url, method = "GET") => {
    const response = await sim.fetch(url, { method });
    return { status: response.status, body: await response.json() };
  };
  return { clock, call, state: async () => (await call("/api/state")).body };
}

test("the simulator starts on the mockup's first track, 2:48 in, playing on the MacBook at 74", async () => {
  const sim = simulator(1000);
  assert.deepEqual(await sim.state(), {
    v: 1,
    status: "playing",
    seq: 1,
    age_ms: 0,
    retry_after_s: 0,
    track: { title: "Pneuma", artist: "Tool", cover_url: "", duration_ms: 713000 },
    progress_ms: 168000,
    active_device_id: "dev_macbook_m4",
    volume: { supported: true, percent: 74 },
    devices: [
      ["dev_macbook_m4", "MacBook Pro M4", "Computer"],
      ["dev_sonos_lr", "Living Room Sonos", "Speaker"],
      ["dev_iphone_15", "iPhone 15", "Smartphone"],
      ["dev_desk_audio", "Desk Audio", "Speaker"],
      ["dev_lounge_tv", "Lounge TV", "TV"],
      ["dev_kitchen_spk", "Kitchen Speaker", "CastAudio"],
    ].map(([id, name, type], i) => ({ id, name, type, active: i === 0, restricted: false, supports_volume: true })),
    commands: { transport: null, volume: null, device: null },
  });
});

test("the simulator's progress runs with its clock only while playing, and each track's end starts the next", async () => {
  const sim = simulator(0);
  sim.clock.now = 2000;
  assert.equal((await sim.state()).progress_ms, 170000);
  await sim.call("/api/pause", "POST");
  sim.clock.now = 60000;
  let state = await sim.state();
  assert.deepEqual([state.status, state.progress_ms], ["paused", 170000]);
  await sim.call("/api/play", "POST");
  const seq = state.seq;
  sim.clock.now += 713000 - 170000 + 1500;
  state = await sim.state();
  assert.deepEqual([state.track.title, state.progress_ms, state.status], ["No One Knows", 1500, "playing"]);
  assert.ok(state.seq > seq + 1, "a track's end moves seq");

  // Through every track, the last wrapping round to the first.
  const titles = [];
  for (let i = 0; i < 4; i += 1) {
    sim.clock.now += state.track.duration_ms - state.progress_ms;
    state = await sim.state();
    titles.push(state.track.title);
  }
  assert.deepEqual(titles, ["Everything In Its Right Place", "Hysteria", "Pneuma", "No One Knows"]);
  assert.equal(state.progress_ms, 0);
});

test("each simulator command applies at once and is recorded done, with IDs counting from 1", async () => {
  const sim = simulator(0);
  let seq = (await sim.state()).seq;
  let id = 0;
  const post = async (url, commandClass, kind) => {
    id += 1;
    assert.deepEqual(await sim.call(url, "POST"), { status: 202, body: { v: 1, command_id: id } }, url);
    const state = await sim.state();
    assert.deepEqual(state.commands[commandClass], { id, kind, state: "done", error: null }, url);
    assert.ok(state.seq > seq, `${url} moves seq`);
    seq = state.seq;
    return state;
  };
  let state = await post("/api/pause", "transport", "pause");
  assert.deepEqual([state.status, state.progress_ms], ["paused", 168000]);
  state = await post("/api/play", "transport", "play");
  assert.deepEqual([state.status, state.progress_ms], ["playing", 168000]);
  await post("/api/pause", "transport", "pause");
  state = await post("/api/next", "transport", "next");
  assert.deepEqual([state.status, state.track.title, state.progress_ms], ["playing", "No One Knows", 0]);
  state = await post("/api/volume?percent=30", "volume", "volume");
  assert.deepEqual(state.volume, { supported: true, percent: 30 });
  await post("/api/pause", "transport", "pause");
  state = await post(`/api/device?id=${encodeURIComponent("dev_lounge_tv")}`, "device", "device");
  assert.equal(state.status, "playing");
  assert.equal(state.active_device_id, "dev_lounge_tv");
  assert.deepEqual(state.devices.filter((device) => device.active).map((device) => device.name), ["Lounge TV"]);
  assert.deepEqual(state.commands.transport, { id: 6, kind: "pause", state: "done", error: null }, "each class keeps its own latest");
  assert.deepEqual(state.commands.volume, { id: 5, kind: "volume", state: "done", error: null });
});

test("the simulator's Previous restarts a track more than 5 s in, else goes to the previous one, wrapping", async () => {
  const sim = simulator(0);
  const prev = async () => {
    await sim.call("/api/prev", "POST");
    const state = await sim.state();
    return [state.track.title, state.progress_ms, state.status];
  };
  await sim.call("/api/pause", "POST");
  assert.deepEqual(await prev(), ["Pneuma", 0, "playing"], "168 s in: a restart, playing");
  assert.deepEqual(await prev(), ["Hysteria", 0, "playing"], "at the start: the previous track, wrapping");
  sim.clock.now += 5000;
  assert.deepEqual(await prev(), ["Everything In Its Right Place", 0, "playing"], "5 s in is not past 5 s");
  sim.clock.now += 5001;
  assert.deepEqual(await prev(), ["Everything In Its Right Place", 0, "playing"], "past 5 s: a restart");
});

test("the simulator refuses a bad level or device as the Pico does, with its envelopes", async () => {
  const sim = simulator(0);
  const badRequest = { status: 400, body: { v: 1, error: { code: "BAD_REQUEST", message: "PicoLoco didn't understand the request." } } };
  for (const value of ["", "-1", "+5", "%2B5", "5.0", "abc", "101", "999", "0100", "1000", "%zz", "%4", "%00", "3%00", "30%25"]) {
    assert.deepEqual(await sim.call(`/api/volume?percent=${value}`, "POST"), badRequest, value);
  }
  for (const url of ["/api/volume", "/api/volume?level=30", "/api/device", "/api/device?id=", "/api/device?ids=dev_sonos_lr"]) {
    assert.deepEqual(await sim.call(url, "POST"), badRequest, url);
  }
  assert.deepEqual(await sim.call("/api/device?id=dev_unknown", "POST"), {
    status: 404,
    body: { v: 1, error: { code: "NO_ACTIVE_DEVICE", message: "Spotify has no active device." } },
  });
  let state = await sim.state();
  assert.deepEqual(state.commands, { transport: null, volume: null, device: null }, "nothing was recorded");
  assert.deepEqual([state.volume.percent, state.active_device_id, state.seq], [74, "dev_macbook_m4", 1]);

  // 1 to 3 digits up to 100, decoded as the Pico decodes them.
  for (const [value, percent] of [["0", 0], ["100", 100], ["007", 7], ["%33%30", 30]]) {
    assert.equal((await sim.call(`/api/volume?percent=${value}`, "POST")).status, 202, value);
    state = await sim.state();
    assert.equal(state.volume.percent, percent, value);
  }
});

test("the simulator answers POST /api/sync with 202 and anything else with a 404 that isn't JSON", async () => {
  const sim = createSimulator(() => 0);
  const before = await (await sim.fetch("/api/state")).json();
  const synced = await sim.fetch("/api/sync", { method: "POST" });
  assert.equal(synced.status, 202);
  assert.deepEqual(await synced.json(), { v: 1 });
  assert.deepEqual(await (await sim.fetch("/api/state")).json(), before, "a Sync changes nothing");
  for (const [method, url] of [
    ["GET", "/api/sync"],
    ["PUT", "/api/sync"],
    ["POST", "/api/state"],
    ["GET", "/api/next"],
    ["PUT", "/api/play"],
    ["POST", "/api/other"],
    ["GET", "/index.html"],
  ]) {
    const response = await sim.fetch(url, { method });
    assert.equal(response.status, 404, `${method} ${url}`);
    await assert.rejects(response.json(), SyntaxError, `${method} ${url}`);
  }
});

// --- Debug dock -------------------------------------------------------------------

test("the dock opens and closes the drawer, which is inert while closed", async () => {
  const { el } = await started();
  const drawer = () => ({
    expanded: el.sysDockToggleBtn.getAttribute("aria-expanded"),
    open: el.telemetryDrawer.classes.has("open"),
    inert: el.telemetryDrawer.inert,
  });
  assert.deepEqual(drawer(), { expanded: "false", open: false, inert: true });
  el.sysDockToggleBtn.click(1);
  assert.deepEqual(drawer(), { expanded: "true", open: true, inert: false });
  el.sysDockToggleBtn.click(0);
  assert.deepEqual(drawer(), { expanded: "false", open: false, inert: true });
});

test("a pointer click blurs the dock, mode and Sync buttons; a keyboard click keeps focus", async () => {
  for (const id of DRAWER_BUTTON_IDS) {
    const { doc, el } = await started();
    el[id].focus();
    el[id].click(1);
    assert.equal(doc.activeElement, doc.body, id);
    el[id].focus();
    el[id].click(0);
    assert.equal(doc.activeElement, el[id], id);
  }
});

// --- Diagnostics drawer ---------------------------------------------------------

const SIMULATOR_BANNER = "Simulator: demo tracks and outputs run in this page. Nothing is sent to picoloco.local.";
const READ_FAILED_TAIL = "The console keeps trying, waiting longer after each failure, up to 30 s.";
// The banner's copy for each red or peach status, as the Design Notes give it.
const STATUS_BANNERS = Object.freeze({
  starting: "The Pico is starting: it waits for Wi-Fi, the time sync and its first Spotify poll.",
  unprovisioned:
    "The Pico has no Spotify settings (unprovisioned). On the PC, run tools/auth_helper.py, then rebuild the pico2_w preset and flash the new UF2.",
  auth_expired:
    "Spotify rejected the Pico's authorization (auth_expired). On the PC, run tools/auth_helper.py again, then rebuild the pico2_w preset and flash the new UF2.",
  offline: "The Pico has no internet path (offline): DNS or the connection to Spotify fails. It keeps retrying.",
  spotify_unavailable: "Spotify isn't answering the Pico (spotify_unavailable). It keeps retrying.",
});

// "warn", "err" or "" for no tone class; never both.
function toneOf(element) {
  const warn = element.classes.has("warn");
  const err = element.classes.has("err");
  assert.ok(!(warn && err), "both tones at once");
  return warn ? "warn" : err ? "err" : "";
}

// The dock's status pill and the drawer, as shown.
function drawer(el) {
  return {
    pill: el.dockStatusPill.textContent,
    pillTone: toneOf(el.dockStatusPill),
    banner: el.bannerText.textContent,
    bannerTone: toneOf(el.apiStatusBanner),
    lastError: el.bannerLastError.hidden ? null : el.bannerLastError.textContent,
    route: el.lastRouteTag.textContent,
    payload: el.jsonPayloadInspector.children.map((part) => part.textContent).join(""),
  };
}

// A reply that comes `ms` after the request, by the fake clock.
function after(env, ms, reply) {
  return (options) => {
    env.nowMs += ms;
    return reply(options);
  };
}

function connectedBanner(status = "playing", seq = 1, ageMs = 0) {
  return `Connected to picoloco.local: ${status} (seq ${seq}, age ${ageMs} ms).`;
}

const FIRST_LOAD = Object.freeze({
  pill: "Connecting…",
  pillTone: "",
  banner: "Connecting to picoloco.local…",
  bannerTone: "warn",
  lastError: null,
  route: "No reply yet",
  payload: "",
});

test("on first load the pill says Connecting…, the banner is peach, and Last Payload has no reply yet", () => {
  const doc = fakeDocument();
  const env = fakeEnv();
  env.replies.push(hangs());
  createConsole(doc, env).start();
  assert.deepEqual(drawer(doc.el), FIRST_LOAD);
  assert.equal(doc.el.dockStatusPill.getAttribute("aria-hidden"), "true");
});

test("a snapshot shows its code and time in the pill, the connection in a green banner, and its body as colored spans", async () => {
  const doc = fakeDocument();
  const env = fakeEnv();
  const app = createConsole(doc, env);
  const body = snapshot({ seq: 7, age_ms: 120 });
  env.replies.push(after(env, 12, answers(body)));
  await app.start();
  assert.deepEqual(drawer(doc.el), {
    pill: "200 OK (12ms)",
    pillTone: "",
    banner: connectedBanner("playing", 7, 120),
    bannerTone: "",
    lastError: null,
    route: "GET /api/state · 200",
    payload: JSON.stringify(body, null, 2),
  });
  const parts = doc.el.jsonPayloadInspector.children;
  assert.deepEqual(
    parts.slice(0, 8).map((part) => [part.className, part.textContent]),
    [
      ["", "{\n  "],
      ["json-key", '"v"'],
      ["", ": "],
      ["json-num", "1"],
      ["", ",\n  "],
      ["json-key", '"status"'],
      ["", ": "],
      ["json-str", '"playing"'],
    ],
  );
  const kinds = new Set(parts.map((part) => part.className));
  assert.deepEqual([...kinds].sort(), ["", "json-bool", "json-key", "json-null", "json-num", "json-str"]);
  assert.ok(parts.every((part) => part.tagName === "SPAN" && part.children.length === 0 && part.innerHTML === ""));
});

test("a command's answer shows in the pill and Last Payload, and stands until the next read", async () => {
  const { el, env } = await started();
  env.repliesTo("/api/next").push(after(env, 30, accepts(3)));
  el.btnNext.click(1);
  await flush();
  const shown = drawer(el);
  assert.deepEqual([shown.pill, shown.pillTone, shown.route, shown.payload], [
    "202 Accepted (30ms)",
    "",
    "POST /api/next · 202",
    JSON.stringify({ v: 1, command_id: 3 }, null, 2),
  ]);
  env.replies.push(after(env, 5, answers(withCommand({}, 3, "next", "sent"))));
  await fire(env, 0);
  assert.deepEqual([drawer(el).pill, drawer(el).route], ["200 OK (5ms)", "GET /api/state · 200"]);
});

test("a refused command turns the pill red, shows its envelope, and its red toast stays as the last error", async () => {
  const { el, env } = await started();
  env.repliesTo("/api/prev").push(after(env, 8, refuses(409, "RESTRICTED_DEVICE", RESTRICTED)));
  el.btnPrev.click(1);
  await flush();
  const text = `Previous didn't go through — ${RESTRICTED}`;
  assert.deepEqual(toast(el), { text, led: "led led-red", visible: true });
  await fire(env, TOAST_MS);
  assert.equal(toast(el).visible, false, "the toast has gone");
  assert.deepEqual(drawer(el), {
    pill: "409 Conflict (8ms)",
    pillTone: "err",
    banner: connectedBanner(),
    bannerTone: "",
    lastError: `Last error: ${text}`,
    route: "POST /api/prev · 409",
    payload: JSON.stringify({ v: 1, error: { code: "RESTRICTED_DEVICE", message: RESTRICTED } }, null, 2),
  });

  // A success never clears it.
  env.replies.push(answers(snapshot()));
  await nextPoll(env);
  assert.deepEqual([drawer(el).pill, drawer(el).pillTone], ["200 OK (0ms)", ""]);
  assert.equal(drawer(el).lastError, `Last error: ${text}`);
});

test("every red toast is the last error, one from a timer too", async () => {
  const { el, env } = await accepted("btnNext", 1);
  await fire(env, STILL_WAITING_MS);
  assert.equal(drawer(el).lastError, null, "a peach toast is no error");
  await fire(env, UNCONFIRMED_MS);
  assert.equal(drawer(el).lastError, "Last error: Next didn't go through — Spotify didn't confirm it.");

  env.repliesTo(deviceUrl(PHONE.id)).push(refuses(409, "RESTRICTED_DEVICE", RESTRICTED));
  env.replies.push(answers(snapshot({ devices: [SPEAKER, PHONE] })));
  await fire(env, 0);
  cards(el)[1].click(1);
  await flush();
  assert.equal(drawer(el).lastError, `Last error: Couldn't switch to Placeholder Phone — ${RESTRICTED}`);
});

test("a failed read turns the pill and banner red; once a read succeeds the banner is green and the failure stays as the last error", async () => {
  // The body of each reply, when the console reads one: an error status or no
  // answer leaves Last Payload as it was, while a body that is read but is no
  // v1 snapshot replaces it.
  const v2 = { v: 2, status: "idle" };
  const cases = [
    [rejects(), "no answer", "Unreachable (40ms)", "err", null],
    [failsWith(503), "HTTP 503", "503 Service Unavailable (40ms)", "err", null],
    [failsWith(500), "HTTP 500", "HTTP 500 (40ms)", "err", null],
    [notJson(), "not a v1 snapshot", "200 OK (40ms)", "", null],
    [answers(v2), "not a v1 snapshot", "200 OK (40ms)", "", v2],
  ];
  for (const [reply, detail, pill, pillTone, read] of cases) {
    const { el, env } = await started();
    const before = drawer(el);
    env.replies.push(after(env, 40, reply), after(env, 40, reply));
    await nextPoll(env);
    await retry(env);
    const shown = drawer(el);
    assert.deepEqual([shown.pill, shown.pillTone], [pill, pillTone], detail);
    assert.deepEqual([shown.banner, shown.bannerTone], [`GET /api/state failed: ${detail}. ${READ_FAILED_TAIL}`, "err"], detail);
    assert.equal(shown.lastError, `Last error: GET /api/state failed: ${detail}.`, detail);
    assert.equal(el.trackTitle.textContent, "Can't reach picoloco", "the main surface says so");
    assert.equal(shown.route, "GET /api/state · 200", detail);
    assert.equal(shown.payload, read === null ? before.payload : JSON.stringify(read, null, 2), detail);

    env.replies.push(answers(snapshot()));
    await nextPoll(env);
    assert.deepEqual([drawer(el).banner, drawer(el).bannerTone], [connectedBanner(), ""], detail);
    assert.equal(drawer(el).lastError, `Last error: GET /api/state failed: ${detail}.`, detail);
  }
});

test("only the first failed read of a run is the last error, while the banner follows the latest", async () => {
  const { el, env } = await started();
  env.replies.push(rejects(), rejects());
  await nextRead(env);
  await retry(env);
  env.replies.push(failsWith(503));
  await nextRead(env);
  assert.equal(drawer(el).banner, `GET /api/state failed: HTTP 503. ${READ_FAILED_TAIL}`);
  assert.equal(drawer(el).lastError, "Last error: GET /api/state failed: no answer.");

  // After a success, the next failure is the first of a new run.
  env.replies.push(answers(snapshot()));
  await nextRead(env);
  env.replies.push(notJson(), notJson());
  await nextRead(env);
  await retry(env);
  assert.equal(drawer(el).lastError, "Last error: GET /api/state failed: not a v1 snapshot.");
});

test("a refused Sync reads nothing, so it changes no read failure, and its red toast is the last error", async () => {
  const { el, env } = await started();
  env.repliesTo(SYNC_URL).push(refuses(503, "AUTH_EXPIRED", "Spotify needs re-authorizing."));
  el.btnSyncState.click(1);
  await fire(env, 0);
  assert.deepEqual([drawer(el).banner, drawer(el).bannerTone], [connectedBanner(), ""]);
  assert.deepEqual([drawer(el).pill, drawer(el).pillTone], ["503 Service Unavailable (0ms)", "err"]);
  assert.equal(drawer(el).lastError, "Last error: Sync didn't go through — Spotify needs re-authorizing.");

  env.replies.push(failsWith(503), failsWith(503));
  await nextPoll(env);
  await retry(env);
  env.repliesTo(SYNC_URL).push(rejects());
  el.btnSyncState.click(1);
  await fire(env, 0);
  assert.deepEqual([drawer(el).pill, drawer(el).pillTone], ["Unreachable (0ms)", "err"]);
  assert.equal(drawer(el).banner, `GET /api/state failed: HTTP 503. ${READ_FAILED_TAIL}`, "still the read's failure");
});

test("each error status turns the pill and banner red with its own steps, and starting is peach", async () => {
  for (const status of ERROR_STATUSES) {
    const { el } = await started(snapshot({ status, track: null, devices: [] }));
    assert.deepEqual(drawer(el), {
      pill: status,
      pillTone: "err",
      banner: STATUS_BANNERS[status],
      bannerTone: "err",
      lastError: `Last error: The Pico reported ${status}.`,
      route: "GET /api/state · 200",
      payload: JSON.stringify(snapshot({ status, track: null, devices: [] }), null, 2),
    });
  }
  const { el } = await started(snapshot({ status: "starting", track: null, devices: [] }));
  assert.deepEqual([drawer(el).pill, drawer(el).pillTone], ["starting", "warn"]);
  assert.deepEqual([drawer(el).banner, drawer(el).bannerTone], [STATUS_BANNERS.starting, "warn"]);
  assert.equal(drawer(el).lastError, null);
});

test("an error status is the last error when it begins, not on each snapshot that repeats it", async () => {
  const { el, env } = await started(snapshot({ status: "auth_expired" }));
  assert.equal(drawer(el).lastError, "Last error: The Pico reported auth_expired.");
  env.repliesTo(SYNC_URL).push(rejects());
  el.btnSyncState.click(1);
  await fire(env, 0);
  const toastError = "Last error: Sync didn't go through — PicoLoco didn't answer.";
  assert.equal(drawer(el).lastError, toastError);
  env.replies.push(answers(snapshot({ status: "auth_expired" })));
  await nextPoll(env);
  assert.equal(drawer(el).lastError, toastError, "the same status again changes nothing");
  env.replies.push(answers(snapshot({ status: "offline" })));
  await nextPoll(env);
  assert.equal(drawer(el).lastError, "Last error: The Pico reported offline.");
  env.replies.push(answers(snapshot()));
  await nextPoll(env);
  assert.equal(drawer(el).lastError, "Last error: The Pico reported offline.", "a success never clears it");
});

test("rate limited is peach in the pill and banner, and counts down each tick, never below 0", async () => {
  const { el, env } = await started(snapshot({ status: "rate_limited", retry_after_s: 8 }), { at: 1000 });
  const countdown = () => [drawer(el).pill, drawer(el).pillTone, drawer(el).banner, drawer(el).bannerTone];
  const at = (n) => [
    `Rate limited · ${n}s`,
    "warn",
    `Spotify asked the Pico to slow down (rate_limited). Its next request goes in ${n}s.`,
    "warn",
  ];
  assert.deepEqual(countdown(), at(8));
  assert.equal(drawer(el).lastError, null, "a rate limit is no error");
  const tick = env.intervals[0].callback;
  for (const [now, left] of [[2000, 7], [2999, 7], [3000, 6], [8999, 1], [9000, 0], [60000, 0]]) {
    env.nowMs = now;
    tick();
    assert.deepEqual(countdown(), at(left), `at ${now}`);
  }
});

test("a switch shows the drawer's first-load state, the new mode's first exchange and payload, and a late reply from before it changes nothing", async () => {
  const { el, env } = await started();
  env.replies.push(rejects(), rejects());
  await nextPoll(env);
  await retry(env);
  assert.equal(drawer(el).lastError, "Last error: GET /api/state failed: no answer.");
  const late = gated(after(env, 25, answers(snapshot({ status: "auth_expired" }))));
  env.replies.push(late.reply);
  const settled = startNextPoll(env);

  el.btnSimMode.click(1);
  assert.deepEqual(drawer(el), { ...FIRST_LOAD, banner: SIMULATOR_BANNER, bannerTone: "" });
  await fire(env, 0);
  const simulator = drawer(el);
  assert.deepEqual([simulator.pill, simulator.pillTone, simulator.banner, simulator.bannerTone, simulator.lastError, simulator.route], [
    "200 OK (0ms)",
    "",
    SIMULATOR_BANNER,
    "",
    null,
    "GET /api/state · 200",
  ]);
  assert.match(simulator.payload, /"title": "Pneuma"/);

  late.open();
  await settled;
  await flush();
  assert.deepEqual(drawer(el), simulator, "the late Live reply changed nothing");

  // Back to Live: the first-load state again, until its first read.
  el.btnLiveMode.click(1);
  assert.deepEqual(drawer(el), FIRST_LOAD);
  env.replies.push(answers(snapshot()));
  await fire(env, 0);
  assert.deepEqual([drawer(el).pill, drawer(el).banner, drawer(el).lastError], ["200 OK (0ms)", connectedBanner(), null]);
});

test("the inspecting fetch passes exactly its arguments on, and the drawer never shows a query string", async () => {
  const { el, env } = await started();
  const count = env.requests.length;
  env.repliesTo("/api/volume?percent=30").push(accepts(4));
  el.volFader.rect = { ...FADER };
  pointer(el, "pointerdown", 30);
  pointer(el, "pointerup", 30);
  await flush();
  const [request] = env.requests.slice(count);
  assert.equal(request.url, "/api/volume?percent=30");
  assert.deepEqual(Object.keys(request.options).sort(), ["cache", "headers", "method", "signal"]);
  assert.deepEqual(request.options.headers, { "X-PicoLoco-Request": "1" });
  assert.equal(drawer(el).route, "POST /api/volume · 202", "the drawer never shows a query string");
});

// --- Diagnostics rules -------------------------------------------------------------

test("the pill's first rule that applies", () => {
  const ok = { status: 200, ms: 12.4 };
  assert.deepEqual(pillOf(null, snapshot({ status: "auth_expired" }), 0), { text: "Connecting…", tone: "" });
  assert.deepEqual(pillOf({ status: null, ms: 5000 }, snapshot({ status: "rate_limited" }), 3), {
    text: "Unreachable (5000ms)",
    tone: "err",
  });
  assert.deepEqual(pillOf({ status: 429, ms: 7.5 }, snapshot({ status: "rate_limited" }), 3), {
    text: "429 Too Many Requests (8ms)",
    tone: "err",
  });
  assert.deepEqual(pillOf(ok, snapshot({ status: "rate_limited" }), 3), { text: "Rate limited · 3s", tone: "warn" });
  for (const status of ERROR_STATUSES) {
    assert.deepEqual(pillOf(ok, snapshot({ status }), 0), { text: status, tone: "err" });
  }
  assert.deepEqual(pillOf(ok, snapshot({ status: "starting" }), 0), { text: "starting", tone: "warn" });
  for (const status of ["playing", "paused", "idle", "no_active_device"]) {
    assert.deepEqual(pillOf(ok, snapshot({ status }), 0), { text: "200 OK (12ms)", tone: "" });
  }
  assert.deepEqual(pillOf(ok, null, 0), { text: "200 OK (12ms)", tone: "" });
});

test("the pill names each code the console API answers, and any other as HTTP <code>", () => {
  const phrase = (status) => pillOf({ status, ms: 3 }, null, 0);
  assert.deepEqual(
    [200, 202, 400, 404, 409, 429, 503].map((status) => phrase(status).text),
    [
      "200 OK (3ms)",
      "202 Accepted (3ms)",
      "400 Bad Request (3ms)",
      "404 Not Found (3ms)",
      "409 Conflict (3ms)",
      "429 Too Many Requests (3ms)",
      "503 Service Unavailable (3ms)",
    ],
  );
  assert.deepEqual(Object.keys(PHRASES).map(Number), [200, 202, 400, 404, 409, 429, 503]);
  assert.deepEqual(phrase(204), { text: "HTTP 204 (3ms)", tone: "" });
  assert.deepEqual(phrase(500), { text: "HTTP 500 (3ms)", tone: "err" });
  assert.deepEqual(phrase(304), { text: "HTTP 304 (3ms)", tone: "" });
});

test("retry_after_s counts down by whole seconds since the snapshot arrived, never below 0", () => {
  const limited = snapshot({ status: "rate_limited", retry_after_s: 8 });
  assert.deepEqual(
    [0, 999, 1000, 7999, 8000, 120000].map((ms) => retryLeft(limited, ms)),
    [8, 8, 7, 1, 0, 0],
  );
  assert.equal(retryLeft(limited, -50), 8);
  assert.equal(retryLeft(null, 0), 0);
  assert.equal(retryLeft(snapshot({ retry_after_s: undefined }), 0), 0);
});

test("the banner's first condition that applies", () => {
  const banner = (overrides) => bannerOf({ mode: "live", snapshot: null, readFailure: null, retryLeftS: 0, ...overrides });
  assert.deepEqual(banner({ mode: "simulator", snapshot: snapshot({ status: "offline" }), readFailure: "no answer" }), {
    text: SIMULATOR_BANNER,
    tone: "",
  });
  assert.deepEqual(banner({}), { text: "Connecting to picoloco.local…", tone: "warn" });
  assert.deepEqual(banner({ readFailure: "HTTP 503" }), { text: `GET /api/state failed: HTTP 503. ${READ_FAILED_TAIL}`, tone: "err" });
  assert.deepEqual(banner({ snapshot: snapshot({ status: "offline" }), readFailure: "no answer" }), {
    text: `GET /api/state failed: no answer. ${READ_FAILED_TAIL}`,
    tone: "err",
  });
  for (const [status, text] of Object.entries(STATUS_BANNERS)) {
    assert.deepEqual(banner({ snapshot: snapshot({ status }) }), { text, tone: status === "starting" ? "warn" : "err" });
  }
  assert.deepEqual(banner({ snapshot: snapshot({ status: "rate_limited" }), retryLeftS: 8 }), {
    text: "Spotify asked the Pico to slow down (rate_limited). Its next request goes in 8s.",
    tone: "warn",
  });
  assert.deepEqual(banner({ snapshot: snapshot({ status: "paused", seq: 42, age_ms: 2300 }) }), {
    text: connectedBanner("paused", 42, 2300),
    tone: "",
  });
  assert.equal(DIAG_COPY.connecting, "Connecting to picoloco.local…");
});

test("a failed read's detail, and the route tag", () => {
  assert.equal(readFailureOf(null), "no answer");
  assert.equal(readFailureOf({ method: "GET", url: STATE_URL, status: null, ms: 5000 }), "no answer");
  assert.equal(readFailureOf({ method: "GET", url: STATE_URL, status: 503, ms: 9 }), "HTTP 503");
  assert.equal(readFailureOf({ method: "GET", url: STATE_URL, status: 200, ms: 9 }), "not a v1 snapshot");
  assert.equal(routeText(null), "No reply yet");
  assert.equal(routeText({ method: "GET", url: STATE_URL, status: 200, body: {} }), "GET /api/state · 200");
  assert.equal(routeText({ method: "POST", url: "/api/device?id=a%3Fb", status: 404, body: {} }), "POST /api/device · 404");
});

test("JSON tokens join to the printed JSON, each with its kind, punctuation merged", () => {
  const values = [
    snapshot(),
    { text: 'a "quoted": \\ value\n', nested: [[], {}, [1, -2.5, 1e21, 3e-7]], flag: false, none: null },
    "just a string",
    42,
    true,
    null,
    [],
  ];
  for (const value of values) {
    const tokens = jsonTokens(value);
    assert.equal(tokens.map((token) => token.text).join(""), JSON.stringify(value, null, 2));
    for (let i = 1; i < tokens.length; i += 1) {
      assert.ok(tokens[i].kind !== "" || tokens[i - 1].kind !== "", "adjacent punctuation is merged");
    }
  }
  const kinds = (value) => jsonTokens(value).filter((token) => token.kind !== "").map((token) => [token.kind, token.text]);
  assert.deepEqual(kinds({ "key: no": "value: yes", n: -1.5, b: true, z: null }), [
    ["key", '"key: no"'],
    ["str", '"value: yes"'],
    ["key", '"n"'],
    ["num", "-1.5"],
    ["key", '"b"'],
    ["bool", "true"],
    ["key", '"z"'],
    ["null", "null"],
  ]);
  assert.deepEqual(kinds(["a", 1]), [
    ["str", '"a"'],
    ["num", "1"],
  ]);
  assert.deepEqual(jsonTokens({}), [{ text: "{}", kind: "" }]);
});

// --- Recovery -----------------------------------------------------------------

// The delays of the reads scheduled now.
function readDelays(env) {
  return pendingReads(env).map((timer) => timer.ms);
}

const SLOW_DOWN_8 = Object.freeze({
  text: "Spotify asked us to slow down — retrying in 8s.",
  led: "led led-peach",
  visible: true,
});

test("a read that fails while playing makes the Pico unreachable: red lines, every control disabled, progress frozen, the vinyl tucked", async () => {
  const { doc, el, env } = await startedVolume(snapshot({ progress_ms: 57500, devices: [SPEAKER, PHONE, KITCHEN] }));
  const tick = env.intervals[0].callback;
  env.nowMs = 2500;
  tick();
  assert.equal(el.timeElapsed.textContent, "01:00");
  const cover = el.albumCoverImage.src;
  env.replies.push(rejects(), rejects());
  assert.equal(await nextRead(env), POLL_DELAY_MS);
  await retry(env);

  assert.deepEqual(shows(el), UNREACHABLE_STAGE);
  assert.ok(el.trackArtist.classes.has("is-error"));
  assert.deepEqual(KEY_IDS.map((id) => el[id].disabled), [true, true, true]);
  assert.deepEqual(volumeCard(el), UNAVAILABLE);
  assert.deepEqual(cards(el).map((card) => card.disabled), [true, true, true]);
  assert.deepEqual(cards(el).map((card) => face(card).name), [SPEAKER.name, PHONE.name, KITCHEN.name], "the list as last shown");
  assert.equal(el.deviceCountBadge.textContent, "3 available");
  assert.equal(el.albumCoverImage.src, cover, "the cover as last shown");
  for (const now of [3500, 10000, 60000]) {
    env.nowMs = now;
    tick();
    assert.equal(el.timeElapsed.textContent, "01:00", `at ${now}`);
  }
  assert.equal(el.progressRail.getAttribute("aria-valuetext"), "1:00 of 11:53");

  // No key, shortcut, mute or card sends anything.
  const count = env.requests.length;
  el.btnNext.click(1);
  doc.keydown({ key: " ", code: "Space" });
  doc.keydown({ key: "m", code: "KeyM" });
  cards(el)[1].click(1);
  pointer(el, "pointerdown", 30);
  pointer(el, "pointerup", 30);
  await flush();
  assert.equal(env.requests.length, count);
  assert.deepEqual(readDelays(env), [POLL_DELAY_MS], "the next read comes 2.5 s later");
});

test("failed reads back off from 2.5 s to 30 s, a Sync or showing the tab reads at once, and a snapshot brings 2.5 s back", async () => {
  const { doc, el, env } = await started();
  env.replies.push(rejects());
  await nextRead(env);
  assert.deepEqual(readDelays(env), [0], "the first failure retries at once");
  const waits = [];
  for (let i = 0; i < 6; i += 1) {
    env.replies.push(rejects());
    await nextRead(env);
    waits.push(...readDelays(env));
  }
  assert.deepEqual(waits, [2500, 5000, 10000, 20000, 30000, 30000]);
  assert.deepEqual(urlsSince(env, 0).filter((url) => url === STATE_URL).length, 8);

  // A Sync goes at once, and its failed read keeps the longest wait.
  env.repliesTo(SYNC_URL).push(syncs());
  env.replies.push(rejects());
  el.btnSyncState.click(1);
  assert.deepEqual(readDelays(env), [0]);
  await nextRead(env);
  assert.deepEqual(readDelays(env), [RETRY_MAX_MS]);

  // So does showing the tab again.
  doc.setHidden(true);
  doc.setHidden(false);
  assert.deepEqual(readDelays(env), [0]);
  env.replies.push(answers(snapshot()));
  await nextRead(env);
  assert.deepEqual(readDelays(env), [POLL_DELAY_MS]);
});

test("the first snapshot after failed reads says Back online, keeps the last error, and reads go every 2.5 s again", async () => {
  const { el, env } = await started();
  env.replies.push(rejects(), rejects());
  await nextRead(env);
  await retry(env);
  env.replies.push(failsWith(503));
  await nextRead(env);
  dismissToast(el);
  env.replies.push(answers(snapshot()));
  assert.equal(await nextRead(env), 5000);
  assert.deepEqual(shows(el), {
    label: "Now Playing",
    playing: true,
    vinylOut: true,
    spinning: true,
    moving: true,
    title: "Placeholder Track",
    artist: "Placeholder Artist One, Placeholder Artist Two",
    device: "Placeholder Speaker",
  });
  assert.equal(el.trackArtist.classes.has("is-error"), false);
  assert.deepEqual(KEY_IDS.map((id) => el[id].disabled), [false, false, false]);
  assert.deepEqual(toast(el), BACK_ONLINE);
  assert.equal(drawer(el).lastError, "Last error: GET /api/state failed: no answer.");
  assert.deepEqual(readDelays(env), [POLL_DELAY_MS]);

  dismissToast(el);
  env.replies.push(answers(snapshot()));
  await nextPoll(env);
  assert.equal(toast(el).text, "", "only once");
});

test("Back online comes after the settle toasts of its snapshot", async () => {
  const { el, env } = await accepted("btnNext", 1);
  env.replies.push(rejects(), rejects());
  await nextRead(env);
  await retry(env);
  assert.deepEqual(busy(el), ["btnNext"], "still pending");
  env.replies.push(answers(withCommand({ track: OTHER_TRACK, progress_ms: 0 }, 1, "next", "done")));
  await nextRead(env);
  assert.deepEqual(busy(el), [], "Next was confirmed");
  assert.deepEqual(toast(el), BACK_ONLINE);
});

test("a failure's announcement comes after the settle toasts of the snapshot that begins it", async () => {
  const { el, env } = await accepted("btnNext", 1);
  const shown = toastsShown(el);
  const failed = "Next didn't go through — Spotify couldn't be reached in time.";
  env.replies.push(
    answers(
      withCommand({ status: "spotify_unavailable" }, 1, "next", "failed", {
        code: "UPSTREAM_TIMEOUT",
        message: "Spotify couldn't be reached in time.",
      }),
    ),
  );
  await fire(env, 0);
  assert.deepEqual(busy(el), [], "Next failed");
  assert.deepEqual(shown, [failed, NOT_RESPONDING_TOAST.text]);
  assert.deepEqual(toast(el), NOT_RESPONDING_TOAST);
  assert.equal(note(el), failed);
  assert.equal(drawer(el).lastError, `Last error: ${failed}`, "not the announcement");
});

test("Spotify failing shows Spotify isn't responding in red, with keys, mute and fader disabled, announces it, then Back online", async () => {
  for (const status of ["spotify_unavailable", "offline"]) {
    const { el, env } = await startedVolume(snapshot());
    env.replies.push(answers(snapshot({ status })));
    await nextPoll(env);
    assert.deepEqual([el.trackTitle.textContent, el.trackArtist.textContent], ["Spotify isn't responding", "Retrying…"], status);
    assert.ok(el.trackArtist.classes.has("is-error"), status);
    assert.equal(el.playbackStatusLabel.textContent, "Paused", status);
    assert.deepEqual(KEY_IDS.map((id) => el[id].disabled), [true, true, true], status);
    assert.deepEqual(volumeCard(el), UNAVAILABLE, status);
    assert.deepEqual(toast(el), NOT_RESPONDING_TOAST, `${status}: announced as it begins`);
    assert.equal(drawer(el).lastError, `Last error: The Pico reported ${status}.`, status);
    assert.deepEqual(readDelays(env), [POLL_DELAY_MS], `${status}: the Pico answered, so no backoff`);

    env.replies.push(answers(snapshot()));
    await nextPoll(env);
    assert.deepEqual(toast(el), BACK_ONLINE, status);
    assert.equal(el.trackArtist.classes.has("is-error"), false, status);
  }
});

test("auth_expired asks for re-authorizing in red, disables every control, shows no Devices line, announces it once, and reads on every 2.5 s", async () => {
  const { el, env } = await startedVolume(snapshot());
  const shown = toastsShown(el);
  const expired = snapshot({
    status: "auth_expired",
    track: null,
    progress_ms: 0,
    active_device_id: null,
    volume: { supported: false, percent: null },
    devices: [],
  });
  env.replies.push(answers(expired));
  await nextPoll(env);
  assert.deepEqual([el.trackTitle.textContent, el.trackArtist.textContent], ["Spotify needs re-authorizing", "George has to update the Pico."]);
  assert.ok(el.trackArtist.classes.has("is-error"));
  assert.deepEqual(KEY_IDS.map((id) => el[id].disabled), [true, true, true]);
  assert.deepEqual(volumeCard(el), UNAVAILABLE);
  assert.equal(cards(el).length, 0);
  assert.deepEqual([el.deviceState.hidden, el.deviceState.textContent, el.deviceCountBadge.textContent], [true, "", ""]);
  assert.deepEqual(toast(el), REAUTHORIZE_TOAST);
  for (let i = 0; i < 3; i += 1) {
    assert.deepEqual(readDelays(env), [POLL_DELAY_MS]);
    env.replies.push(answers(expired));
    await nextPoll(env);
  }
  assert.deepEqual(shown, [REAUTHORIZE_TOAST.text], "the same lines are announced once");
  assert.equal(drawer(el).lastError, "Last error: The Pico reported auth_expired.");
});

test("a rate limit that begins brings the peach slow-down toast once, and disables keys, mute, fader and cards", async () => {
  const { el, env } = await startedVolume(LISTED);
  env.replies.push(answers({ ...LISTED, status: "rate_limited", retry_after_s: 8 }));
  await nextPoll(env);
  assert.deepEqual(toast(el), SLOW_DOWN_8);
  assert.deepEqual([el.trackTitle.textContent, el.trackArtist.textContent], [
    "Placeholder Track",
    "Placeholder Artist One, Placeholder Artist Two",
  ]);
  assert.equal(el.trackArtist.classes.has("is-error"), false);
  assert.deepEqual(KEY_IDS.map((id) => el[id].disabled), [true, true, true]);
  assert.deepEqual(volumeCard(el), UNAVAILABLE);
  assert.deepEqual(cards(el).map((card) => card.disabled), [true, true, true]);
  assert.equal(drawer(el).lastError, null, "a rate limit is no error");

  dismissToast(el);
  env.replies.push(answers({ ...LISTED, status: "rate_limited", retry_after_s: 5 }));
  await nextPoll(env);
  assert.equal(toast(el).text, "", "a second rate_limited snapshot brings none");
  env.replies.push(answers(LISTED));
  await nextPoll(env);
  assert.equal(toast(el).text, "", "nor does its end: it was no error");
  assert.deepEqual(KEY_IDS.map((id) => el[id].disabled), [false, false, false]);
});

test("a first snapshot that is rate limited brings the slow-down toast instead of Connected", async () => {
  const doc = fakeDocument();
  const env = fakeEnv();
  env.replies.push(answers(snapshot({ status: "rate_limited", retry_after_s: 8 })));
  await createConsole(doc, env).start();
  assert.deepEqual(toast(doc.el), SLOW_DOWN_8);
  dismissToast(doc.el);
  env.replies.push(answers(snapshot()));
  await nextPoll(env);
  assert.equal(toast(doc.el).text, "", "it was connected all the same");
});

test("no active device says pick one below, with transport and volume disabled and the cards usable", async () => {
  const { el } = await startedVolume(
    snapshot({
      status: "no_active_device",
      track: null,
      progress_ms: 0,
      active_device_id: null,
      volume: { supported: false, percent: null },
      devices: [{ ...SPEAKER, active: false }, PHONE, KITCHEN],
    }),
  );
  assert.deepEqual([el.trackTitle.textContent, el.trackArtist.textContent], ["Spotify Idle", "No speaker is active — pick one below."]);
  assert.equal(el.trackArtist.classes.has("is-error"), false);
  assert.equal(el.activeDeviceLabel.textContent, "No Active Device");
  assert.deepEqual(KEY_IDS.map((id) => el[id].disabled), [true, true, true]);
  assert.deepEqual(volumeCard(el), UNAVAILABLE);
  assert.deepEqual(cards(el).map((card) => card.disabled), [false, false, false]);
});

test("playing on an active, restricted device says so on the artist line, with keys, mute and fader disabled and the other cards usable", async () => {
  const kitchen = { ...KITCHEN, name: "Kitchen", active: true };
  const { el } = await startedVolume(
    snapshot({ devices: [{ ...SPEAKER, active: false }, PHONE, kitchen], active_device_id: kitchen.id }),
  );
  assert.deepEqual([el.trackTitle.textContent, el.trackArtist.textContent], ["Placeholder Track", "Kitchen can't be controlled from here."]);
  assert.equal(el.trackArtist.classes.has("is-error"), false);
  assert.equal(el.activeDeviceLabel.textContent, "Kitchen");
  assert.deepEqual(KEY_IDS.map((id) => el[id].disabled), [true, true, true]);
  assert.deepEqual(volumeCard(el), UNAVAILABLE);
  assert.deepEqual(
    cards(el).map((card) => [card.disabled, card.getAttribute("aria-disabled")]),
    [
      [false, null],
      [false, null],
      [false, "true"],
    ],
  );
});

test("while unreachable the Devices card keeps its line and badge as last shown", async () => {
  const cases = [
    [snapshot({ status: "starting", devices: [SPEAKER] }), "Looking for devices…", ""],
    [snapshot({ status: "auth_expired", track: null, devices: [] }), "", ""],
    [IDLE, DEVICE_COPY.none, "0 available"],
  ];
  for (const [first, text, badge] of cases) {
    const { el, env } = await started(first);
    env.replies.push(rejects(), rejects());
    await nextRead(env);
    await retry(env);
    assert.equal(el.trackTitle.textContent, "Can't reach picoloco", first.status);
    assert.deepEqual(
      [el.deviceState.textContent, el.deviceState.hidden, el.deviceCountBadge.textContent, cards(el).length],
      [text, text === "", badge, 0],
      first.status,
    );
  }
});

test("a Sync's own toast gives way to Back online and to the slow-down toast on the same read", async () => {
  const { el, env } = await started();
  env.replies.push(rejects(), rejects());
  await nextRead(env);
  await retry(env);
  env.repliesTo(SYNC_URL).push(syncs());
  env.replies.push(answers(snapshot()));
  el.btnSyncState.click(1);
  await fire(env, 0);
  assert.deepEqual(toast(el), BACK_ONLINE);

  env.repliesTo(SYNC_URL).push(syncs());
  env.replies.push(answers(snapshot({ status: "rate_limited", retry_after_s: 8 })));
  el.btnSyncState.click(1);
  await fire(env, 0);
  assert.deepEqual(toast(el), SLOW_DOWN_8);

  env.repliesTo(SYNC_URL).push(syncs());
  env.replies.push(answers(snapshot({ status: "rate_limited", retry_after_s: 5 })));
  el.btnSyncState.click(1);
  await fire(env, 0);
  assert.deepEqual(toast(el), SYNCED, "otherwise the Sync's own");
});

test("a switch from an unreachable Live shows the first-load state, then Simulator mode active, with the failed reads forgotten", async () => {
  const { el, env } = await started();
  for (let i = 0; i < 4; i += 1) {
    env.replies.push(rejects());
    await nextRead(env);
  }
  assert.deepEqual(readDelays(env), [10000]);
  el.btnSimMode.click(1);
  assert.deepEqual(shows(el), {
    label: "Paused",
    playing: false,
    vinylOut: false,
    spinning: false,
    moving: false,
    title: "Connecting…",
    artist: "picoloco.local",
    device: "No Active Device",
  });
  assert.equal(el.trackArtist.classes.has("is-error"), false);
  assert.deepEqual(readDelays(env), [0]);
  await fire(env, 0);
  assert.deepEqual(toast(el), SIMULATOR_ACTIVE);
  assert.deepEqual(readDelays(env), [POLL_DELAY_MS], "the count was reset");

  // Back in Live, a first failure retries at once again, and the next
  // waits 2.5 s.
  el.btnLiveMode.click(1);
  env.replies.push(rejects(), rejects());
  await fire(env, 0);
  await retry(env);
  assert.equal(el.trackTitle.textContent, "Can't reach picoloco");
  assert.deepEqual(readDelays(env), [POLL_DELAY_MS]);
});

test("readDelay doubles from the first delay with each failure after the first, up to 30 s", () => {
  assert.deepEqual(
    [0, 1, 2, 3, 4, 5, 6, 7, 100].map((failures) => readDelay(failures, POLL_DELAY_MS)),
    [2500, 2500, 5000, 10000, 20000, 30000, 30000, 30000, 30000],
  );
  assert.equal(RETRY_MAX_MS, 30000);
  assert.equal(readDelay(3, 1000), 4000);
  assert.equal(readDelay(Number.MAX_SAFE_INTEGER, POLL_DELAY_MS), RETRY_MAX_MS);
});

test("unreachableSnapshot keeps the snapshot with its progress frozen where it showed, under a status no rule accepts", () => {
  const playing = snapshot({ progress_ms: 57500, age_ms: 500 });
  const frozen = unreachableSnapshot(playing, 2000);
  assert.deepEqual(frozen, { ...playing, status: UNREACHABLE, progress_ms: 60000, age_ms: 0 });
  assert.equal(playing.status, "playing", "the snapshot itself is left alone");
  assert.equal(elapsedMs(frozen, 60000), 60000, "it never moves");
  assert.equal(unreachableSnapshot(snapshot({ status: "paused", progress_ms: 1000, age_ms: 500 }), 9000).progress_ms, 1000);
  assert.equal(unreachableSnapshot(snapshot({ progress_ms: 712000 }), 9000).progress_ms, 713000, "capped at the duration");
  assert.equal(unreachableSnapshot(IDLE, 9000).progress_ms, 0);
  assert.equal(unreachableSnapshot(null, 0), null);
  assert.deepEqual(eligibility(frozen), { prev: false, playPause: false, next: false });
  assert.equal(availableLevel(frozen), null);
  assert.equal(canSelect(frozen), false);
});

test("recoveryToast: Back online, then the slow-down toast, else none", () => {
  const playing = snapshot();
  const limited = snapshot({ status: "rate_limited", retry_after_s: 8 });
  const back = { text: "Back online", tone: "green" };
  const slow = { text: "Spotify asked us to slow down — retrying in 8s.", tone: "peach" };
  assert.deepEqual(recoveryToast(true, null, playing), back);
  assert.deepEqual(recoveryToast(true, unreachableSnapshot(playing, 0), playing), back);
  for (const status of ERROR_STATUSES) {
    assert.deepEqual(recoveryToast(false, snapshot({ status }), playing), back, status);
    assert.equal(recoveryToast(true, playing, snapshot({ status })), null, `${status} is no recovery`);
    assert.equal(recoveryToast(false, snapshot({ status: "offline" }), snapshot({ status })), null, status);
  }
  assert.deepEqual(recoveryToast(true, null, limited), back, "Back online goes first");
  assert.deepEqual(recoveryToast(false, playing, limited), slow);
  assert.deepEqual(recoveryToast(false, null, limited), slow);
  assert.equal(recoveryToast(false, limited, limited), null);
  assert.equal(recoveryToast(false, playing, playing), null);
  assert.equal(recoveryToast(false, null, playing), null);
  assert.deepEqual(recoveryToast(false, playing, snapshot({ status: "rate_limited", retry_after_s: undefined })), {
    text: slowDownText(0),
    tone: "peach",
  });
  assert.equal(RECOVERY_COPY.backOnline, "Back online");
});

// --- Announcements ----------------------------------------------------------

const NOW_PLAYING_OTHER = Object.freeze({ text: "Now playing Another Track by Another Artist", led: "led led-mauve", visible: true });

test("a Pico that drops is announced once, in red, and the last error stays the failed read", async () => {
  const { el, env } = await started();
  const shown = toastsShown(el);
  env.replies.push(rejects(), rejects());
  await nextRead(env);
  await retry(env);
  assert.deepEqual(toast(el), UNREACHABLE_TOAST);
  env.replies.push(rejects());
  await nextRead(env);
  assert.deepEqual(shown, [UNREACHABLE_TOAST.text], "the next read shows no toast");
  assert.equal(drawer(el).lastError, "Last error: GET /api/state failed: no answer.");
});

test("a first Live snapshot in a failure announces it instead of Connected to Live Pico API", async () => {
  for (const [status, announced] of [
    ["auth_expired", REAUTHORIZE_TOAST],
    ["unprovisioned", REAUTHORIZE_TOAST],
    ["offline", NOT_RESPONDING_TOAST],
    ["spotify_unavailable", NOT_RESPONDING_TOAST],
  ]) {
    const doc = fakeDocument();
    const env = fakeEnv();
    const shown = toastsShown(doc.el);
    env.replies.push(answers(snapshot({ status, track: null, devices: [] })));
    await createConsole(doc, env).start();
    assert.deepEqual(shown, [announced.text], status);
    assert.deepEqual(toast(doc.el), announced, status);
    assert.equal(drawer(doc.el).lastError, `Last error: The Pico reported ${status}.`, status);
  }
});

test("a failure that turns into another is announced again", async () => {
  const expired = await started(snapshot({ status: "auth_expired", track: null, devices: [] }));
  const shown = toastsShown(expired.el);
  expired.env.replies.push(answers(snapshot({ status: "offline" })));
  await nextPoll(expired.env);
  assert.deepEqual(shown, [NOT_RESPONDING_TOAST.text]);
  assert.deepEqual(toast(expired.el), NOT_RESPONDING_TOAST);
  assert.equal(drawer(expired.el).lastError, "Last error: The Pico reported offline.");

  // Unreachable, then Spotify isn't responding: no Back online in between.
  const { el, env } = await started();
  env.replies.push(rejects(), rejects());
  await nextRead(env);
  await retry(env);
  const after = toastsShown(el);
  env.replies.push(answers(snapshot({ status: "spotify_unavailable" })));
  await nextRead(env);
  assert.deepEqual(after, [NOT_RESPONDING_TOAST.text]);

  // And the other way round.
  const offline = await started(snapshot({ status: "offline" }));
  const dropped = toastsShown(offline.el);
  offline.env.replies.push(rejects(), rejects());
  await nextRead(offline.env);
  await retry(offline.env);
  assert.deepEqual(dropped, [UNREACHABLE_TOAST.text]);
});

test("a failure that keeps its lines announces nothing new", async () => {
  for (const [first, second] of [["offline", "spotify_unavailable"], ["unprovisioned", "auth_expired"]]) {
    const { el, env } = await started(snapshot({ status: first }));
    const shown = toastsShown(el);
    env.replies.push(answers(snapshot({ status: second })));
    await nextPoll(env);
    assert.deepEqual(shown, [], `${first}, then ${second}`);
  }
});

test("a Sync whose read begins a failure announces it instead of Synced, and a failed read's announcement comes before the Sync's red toast", async () => {
  const { el, env } = await started();
  const shown = toastsShown(el);
  env.repliesTo(SYNC_URL).push(syncs());
  env.replies.push(answers(snapshot({ status: "offline" })));
  el.btnSyncState.click(1);
  await fire(env, 0);
  assert.deepEqual(shown, [NOT_RESPONDING_TOAST.text]);
  assert.deepEqual(toast(el), NOT_RESPONDING_TOAST);

  const failing = await started();
  const order = toastsShown(failing.el);
  failing.env.repliesTo(SYNC_URL).push(syncs());
  failing.env.replies.push(rejects(), rejects());
  failing.el.btnSyncState.click(1);
  await fire(failing.env, 0);
  await retry(failing.env);
  assert.deepEqual(order, [UNREACHABLE_TOAST.text, "Sync didn't go through — PicoLoco didn't answer."]);
  assert.equal(drawer(failing.el).lastError, "Last error: Sync didn't go through — PicoLoco didn't answer.");
});

test("a track changed elsewhere is announced once, in mauve, with its artist when it has one", async () => {
  const { el, env } = await started();
  const shown = toastsShown(el);
  env.replies.push(answers(snapshot({ track: OTHER_TRACK })));
  await nextPoll(env);
  assert.deepEqual(toast(el), NOW_PLAYING_OTHER);
  env.replies.push(answers(snapshot({ track: OTHER_TRACK, progress_ms: 3000 })));
  await nextPoll(env);
  assert.deepEqual(shown, [NOW_PLAYING_OTHER.text], "the same track again announces nothing");

  env.replies.push(answers(snapshot({ status: "paused", track: { ...OTHER_TRACK, title: "Untitled Demo", artist: "" } })));
  await nextPoll(env);
  assert.deepEqual(toast(el), { ...NOW_PLAYING_OTHER, text: "Now playing Untitled Demo" });
});

test("this console's own Next says Next: <title> only", async () => {
  const { el, env } = await accepted("btnNext", 1);
  const shown = toastsShown(el);
  env.replies.push(answers(withCommand({ track: OTHER_TRACK, progress_ms: 0 }, 1, "next", "done")));
  await fire(env, 0);
  assert.deepEqual(shown, ["Next: Another Track"]);
});

test("a track started elsewhere after none is announced", async () => {
  const { el, env } = await started(IDLE);
  const shown = toastsShown(el);
  env.replies.push(answers(snapshot({ track: OTHER_TRACK })));
  await nextPoll(env);
  assert.deepEqual(shown, [NOW_PLAYING_OTHER.text]);
  assert.deepEqual(toast(el), NOW_PLAYING_OTHER);
});

test("a recovery onto a new track says Back online only", async () => {
  const { el, env } = await started();
  env.replies.push(rejects(), rejects());
  await nextRead(env);
  await retry(env);
  const shown = toastsShown(el);
  env.replies.push(answers(snapshot({ track: OTHER_TRACK })));
  await nextRead(env);
  assert.deepEqual(shown, [BACK_ONLINE.text]);

  const offline = await started(snapshot({ status: "offline" }));
  const after = toastsShown(offline.el);
  offline.env.replies.push(answers(snapshot({ track: OTHER_TRACK })));
  await nextPoll(offline.env);
  assert.deepEqual(after, [BACK_ONLINE.text]);
});

test("no track is announced on a mode's first snapshot, while this console's command or switch is pending, or without a title", async () => {
  // Each mode's first snapshot says only that the mode started.
  const doc = fakeDocument();
  const env = fakeEnv();
  const shown = toastsShown(doc.el);
  env.replies.push(answers(snapshot({ track: OTHER_TRACK })));
  await createConsole(doc, env).start();
  doc.el.btnSimMode.click(1);
  await fire(env, 0);
  assert.deepEqual(shown, [CONNECTED.text, SIMULATOR_ACTIVE.text]);

  const pausing = await accepted("btnPlayPause", 1);
  const whilePausing = toastsShown(pausing.el);
  pausing.env.replies.push(answers(withCommand({ track: OTHER_TRACK }, 1, "pause", "sent")));
  await fire(pausing.env, 0);
  assert.deepEqual(busy(pausing.el), ["btnPlayPause"], "the command is still pending");
  assert.deepEqual(whilePausing, []);

  const switching = await transferring(1);
  const whileSwitching = toastsShown(switching.el);
  switching.env.replies.push(answers(withTransfer({ track: OTHER_TRACK }, 1, "sent")));
  await fire(switching.env, 0);
  assert.equal(metaOf(cards(switching.el)[1]), "Connecting…", "the switch is still pending");
  assert.deepEqual(whileSwitching, []);

  const untitled = await started();
  const withoutTitle = toastsShown(untitled.el);
  untitled.env.replies.push(answers(snapshot({ track: { ...OTHER_TRACK, title: "" } })));
  await nextPoll(untitled.env);
  assert.deepEqual(withoutTitle, []);
});

test("a toast shows for 2.1 s and empties once it has slid away, unless a newer one shows meanwhile", async () => {
  assert.equal(TOAST_MS + TOAST_SLIDE_OUT_MS, 2350);
  const { el, env } = await started();
  el.btnThemeToggle.click(1);
  assert.deepEqual(toast(el), { text: "Catppuccin Latte", led: "led led-mauve", visible: true });
  await fire(env, TOAST_MS);
  assert.deepEqual(toast(el), { text: "Catppuccin Latte", led: "led led-mauve", visible: false }, "it slides away as it was");
  await fire(env, TOAST_SLIDE_OUT_MS);
  assert.equal(el.toastText.textContent, "", "nothing is left for a screen reader");

  // A toast shown while the last one slides away keeps its own text.
  el.btnThemeToggle.click(1);
  await fire(env, TOAST_MS);
  el.btnThemeToggle.click(1);
  assert.equal(liveTimers(env, TOAST_SLIDE_OUT_MS).length, 0);
  assert.deepEqual(toast(el), { text: "Catppuccin Latte", led: "led led-mauve", visible: true });

  // A switch hides the toast, which empties the same way.
  el.btnSimMode.click(1);
  assert.deepEqual(toast(el), { text: "Catppuccin Latte", led: "led led-mauve", visible: false });
  assert.equal(liveTimers(env, TOAST_MS).length, 0);
  await fire(env, TOAST_SLIDE_OUT_MS);
  assert.equal(el.toastText.textContent, "");
});

test("blockingText announces failure lines the stage did not show, as <title>. <artist>", () => {
  const playing = viewOf(snapshot());
  const unreachable = viewOf(snapshot(), true);
  const notResponding = viewOf(snapshot({ status: "offline" }));
  const reauthorize = viewOf(snapshot({ status: "auth_expired", track: null }));
  assert.equal(blockingText(playing, unreachable), UNREACHABLE_TOAST.text);
  assert.equal(blockingText(viewOf(null), unreachable), UNREACHABLE_TOAST.text, "on first load");
  assert.equal(blockingText(viewOf(null), reauthorize), REAUTHORIZE_TOAST.text);
  assert.equal(blockingText(playing, notResponding), NOT_RESPONDING_TOAST.text);
  assert.equal(blockingText(reauthorize, notResponding), NOT_RESPONDING_TOAST.text, "one failure turning into another");
  assert.equal(blockingText(notResponding, unreachable), UNREACHABLE_TOAST.text);
  // The same lines again, whatever the status behind them.
  assert.equal(blockingText(unreachable, viewOf(snapshot({ status: "auth_expired" }), true)), null);
  assert.equal(blockingText(notResponding, viewOf(snapshot({ status: "spotify_unavailable" }))), null);
  assert.equal(blockingText(viewOf(snapshot({ status: "unprovisioned" })), reauthorize), null);
  // Nothing for what is not a failure, a recovery included.
  const kitchen = { id: "k", name: "Kitchen", type: "Speaker", active: true, restricted: true, supports_volume: false };
  const others = [
    snapshot(),
    snapshot({ status: "idle", track: null }),
    snapshot({ status: "no_active_device", track: null }),
    snapshot({ status: "rate_limited" }),
    snapshot({ status: "starting" }),
    snapshot({ devices: [kitchen] }),
  ];
  for (const other of others) {
    assert.equal(blockingText(notResponding, viewOf(other)), null, other.status);
    assert.equal(blockingText(playing, viewOf(other)), null, other.status);
  }
});

test("nowPlayingText names a new titled track while playing or paused, after any earlier snapshot of the mode", () => {
  const playing = snapshot();
  const other = snapshot({ track: OTHER_TRACK });
  const announced = "Now playing Another Track by Another Artist";
  assert.equal(nowPlayingText(playing, other), announced);
  assert.equal(nowPlayingText(playing, snapshot({ status: "paused", track: OTHER_TRACK })), announced);
  assert.equal(nowPlayingText(IDLE, other), announced, "after no track");
  assert.equal(nowPlayingText(playing, snapshot({ track: { ...OTHER_TRACK, artist: "" } })), "Now playing Another Track");
  assert.equal(nowPlayingText(playing, snapshot({ track: { ...OTHER_TRACK, artist: undefined } })), "Now playing Another Track");
  // As for Next, another duration or cover makes another track.
  assert.equal(
    nowPlayingText(playing, snapshot({ track: { ...playing.track, cover_url: COVER_URL } })),
    "Now playing Placeholder Track by Placeholder Artist One, Placeholder Artist Two",
  );
  assert.equal(nowPlayingText(null, other), null, "a mode's first snapshot");
  assert.equal(nowPlayingText(playing, snapshot({ progress_ms: 0 })), null, "the same track");
  assert.equal(nowPlayingText(playing, snapshot({ status: "paused" })), null);
  for (const status of ["idle", "starting", "rate_limited", "no_active_device", "offline", "auth_expired"]) {
    assert.equal(nowPlayingText(playing, snapshot({ status, track: OTHER_TRACK })), null, status);
  }
  assert.equal(nowPlayingText(playing, snapshot({ track: null })), null, "an episode");
  assert.equal(nowPlayingText(playing, snapshot({ track: { ...OTHER_TRACK, title: "" } })), null, "no title");
  assert.equal(nowPlayingText(playing, snapshot({ track: { ...OTHER_TRACK, title: 7 } })), null);
});

// --- Local only and page structure -------------------------------------------

test("the console loads nothing from outside the Pico", () => {
  const external = /(src|href)="https?:|@import|@font-face|url\(\s*['"]?https?:/;
  const files = readdirSync(WEB_DIR).filter((name) => !name.startsWith("."));
  assert.deepEqual(files.sort(), [
    "ambient.mjs",
    "app.mjs",
    "console.css",
    "cover.mjs",
    "devices.mjs",
    "diagnostics.mjs",
    "index.html",
    "manifest.webmanifest",
    "modes.mjs",
    "picoloco-icon.png",
    "progress.mjs",
    "recovery.mjs",
    "simulator.mjs",
    "snapshot.mjs",
    "theme-boot.js",
    "theme.mjs",
    "transport.mjs",
    "volume.mjs",
  ]);
  for (const name of files) {
    if (name === "picoloco-icon.png") continue;
    // A link the user follows loads nothing; only anchors may point outside.
    const text = readFileSync(new URL(name, WEB_DIR), "utf8").replace(/<a\b[^>]*>/g, "");
    assert.doesNotMatch(text, external, name);
    assert.doesNotMatch(text, /serviceWorker|prefers-color-scheme/, name);
  }
});

test("the page loads theme-boot.js before the stylesheet, asks for no favicon, puts the backdrop first in body, and has no inline script or style", () => {
  const html = readFileSync(new URL("index.html", WEB_DIR), "utf8");
  assert.match(
    html,
    /<script src="theme-boot.js"><\/script>\s*<link rel="stylesheet" href="console.css">\s*<script type="module" src="app.mjs"><\/script>\s*<\/head>/,
  );
  assert.match(html, /<link rel="icon" href="data:,">/);
  assert.match(html, /<body>\s*<div class="ambient-backdrop" id="ambientBackdrop" aria-hidden="true"><\/div>\s*<main /);
  for (const script of html.match(/<script\b[^>]*>/gi)) {
    assert.match(script, /\ssrc="[\w-]+\.m?js"/, script);
  }
  assert.doesNotMatch(html, /\sstyle=/);
});

test("the home-screen shortcut uses the console root and shares one local icon with iOS", () => {
  const html = readFileSync(new URL("index.html", WEB_DIR), "utf8");
  const manifestPath = html.match(/<link rel="manifest" href="(\/[^"]+)">/)?.[1];
  assert.ok(manifestPath);
  const manifest = JSON.parse(readFileSync(new URL(`.${manifestPath}`, WEB_DIR), "utf8"));
  assert.equal(manifest.start_url, "/");
  assert.equal(manifest.scope, "/");
  assert.equal(manifest.display, "standalone");
  assert.match(html, /<meta name="apple-mobile-web-app-capable" content="yes">/);
  const touchIcon = html.match(/<link rel="apple-touch-icon" href="(\/[^"]+)">/)?.[1];
  assert.ok(touchIcon);
  assert.deepEqual(manifest.icons, [{ src: touchIcon, sizes: "180x180", type: "image/png" }]);
  const icon = readFileSync(new URL(`.${touchIcon}`, WEB_DIR));
  assert.equal(icon.toString("ascii", 12, 16), "IHDR");
  assert.equal(icon.readUInt32BE(16), 180);
  assert.equal(icon.readUInt32BE(20), 180);
});

test("the header comes first in main after the screws: the brand and the theme pill", () => {
  const html = readFileSync(new URL("index.html", WEB_DIR), "utf8");
  const start = html.indexOf('<header class="hw-header">');
  const end = html.indexOf("</header>");
  assert.ok(html.indexOf("<main ") < start && start < end && end < html.indexOf('<section class="rack-bay"'));
  assert.match(html, /<span class="screw br" aria-hidden="true"><\/span>\s*<header class="hw-header">/);
  assert.match(html, /<\/header>\s*<div class="rack-main-grid">/);
  const header = html.slice(start, end);
  assert.match(header, /<span class="brand-mark" aria-hidden="true">\s*<svg [^>]*>\s*<circle [^>]*><\/circle>\s*<circle class="brand-dot" [^>]*><\/circle>\s*<\/svg>\s*<\/span>\s*<span>PicoLoco<\/span>/);
  // The address the browser already shows, and the status LED, are not in it.
  assert.doesNotMatch(header, /picoloco\.local|class="led /);
  const pill = header.match(/<button [^>]*id="btnThemeToggle"[^>]*>/)?.[0] ?? "";
  for (const attribute of [
    'type="button"',
    'class="theme-pill-btn"',
    'aria-pressed="false"',
    'aria-label="Theme: Macchiato"',
    'title="Switch theme (T)"',
    'aria-keyshortcuts="T"',
  ]) {
    assert.ok(pill.includes(attribute), attribute);
  }
  assert.match(
    header,
    new RegExp(
      [
        '<svg class="theme-icon theme-icon-moon" [^>]*aria-hidden="true">',
        '<path [^>]*></path>',
        "</svg>",
        '<svg class="theme-icon theme-icon-sun" [^>]*aria-hidden="true">',
        '<circle [^>]*></circle>',
        '<path [^>]*></path>',
        "</svg>",
        // No theme name between the icon and the keycap: the icon shows it.
        '<span class="keycap-hint">T</span>',
        "</button>",
      ].join("\\s*"),
    ),
  );
  assert.doesNotMatch(header, /disabled|var\(/, "never disabled, and colored by the stylesheet");
});

test("the controls bay holds the three keys, disabled until a snapshot, with their labels", () => {
  const html = readFileSync(new URL("index.html", WEB_DIR), "utf8");
  assert.match(html, /<section class="rack-bay" aria-label="Playback Controls">/);
  assert.match(html, /<div class="control-stack">/);
  const button = (id) => html.match(new RegExp(`<button [^>]*id="${id}"[^>]*>`))?.[0] ?? "";
  assert.match(button("btnPrev"), /aria-label="Previous track" title="Previous \(Left Arrow\)" disabled/);
  assert.match(button("btnPlayPause"), /class="hw-key play-actuator"[^>]*aria-label="Play" title="Play \(Space\)" disabled/);
  assert.match(button("btnNext"), /aria-label="Next track" title="Next \(Right Arrow\)" disabled/);
  for (const id of KEY_IDS) {
    assert.match(button(id), /type="button"/, id);
  }
  assert.match(button("btnPrev"), /aria-keyshortcuts="ArrowLeft"/);
  assert.match(button("btnPlayPause"), /aria-keyshortcuts="Space"/);
  assert.match(button("btnNext"), /aria-keyshortcuts="ArrowRight"/);
  for (const cap of ["←", "Space", "→"]) {
    assert.match(html, new RegExp(`<span class="shortcut-cap">${cap}</span>`), cap);
  }
  assert.match(html, /<svg class="icon-play"/);
  assert.match(html, /<svg class="icon-pause"/);
  assert.match(html, /<p class="failure-note" id="failureNote" hidden><\/p>/);
});

test("the Volume card follows the failure note, unavailable until a snapshot says otherwise", () => {
  const html = readFileSync(new URL("index.html", WEB_DIR), "utf8");
  const note = html.indexOf('<p class="failure-note" id="failureNote" hidden></p>');
  const devices = html.indexOf('<span id="devicesLabel">Devices</span>');
  assert.ok(note > 0 && devices > note);
  const card = html.slice(note, devices);
  assert.match(
    card,
    new RegExp(
      [
        '<p class="failure-note" id="failureNote" hidden></p>',
        '<div class="control-card">',
        '<div class="card-label-row">',
        "<span>Volume</span>",
        '<span class="vol-readout" id="volReadout" aria-hidden="true">—</span>',
        "</div>",
        '<div class="volume-deck">',
        '<button type="button" class="vol-mute-btn" id="btnMute" aria-label="Mute" aria-pressed="false" title="Mute \\(M\\)" aria-keyshortcuts="M" disabled>',
        '<svg class="icon-volume" [^>]*aria-hidden="true">',
      ].join("\\s*"),
    ),
  );
  assert.match(card, /<svg class="icon-muted" [^>]*aria-hidden="true">\s*<polygon [^>]*><\/polygon>\s*<line /);
  assert.match(card, /<span class="mute-key-tag">M<\/span>\s*<\/button>/);
  assert.match(card, /<div class="fader-housing is-disabled" id="volHousing">/);
  const fader = card.match(/<div [^>]*id="volFader"[^>]*>/)?.[0] ?? "";
  for (const attribute of [
    'class="fader-hit-area"',
    'role="slider"',
    'tabindex="-1"',
    'aria-label="Volume level"',
    'aria-valuemin="0"',
    'aria-valuemax="100"',
    'aria-valuetext="Not available"',
    'aria-disabled="true"',
    'aria-describedby="volHelper"',
  ]) {
    assert.ok(fader.includes(attribute), attribute);
  }
  assert.doesNotMatch(fader, /aria-valuenow/);
  assert.match(card, /<div class="fader-slot">\s*<div class="fader-active-bar"><\/div>\s*<div class="fader-cap"><\/div>\s*<\/div>/);
  const ticks = card.match(/<div class="fader-ticks" aria-hidden="true">([^<]*(?:<span><\/span>[^<]*)*)<\/div>/);
  assert.ok(ticks, "the ticks are decorative");
  assert.equal(ticks[1].match(/<span><\/span>/g).length, 21);
  assert.match(card, /<p class="vol-helper" id="volHelper">Volume not available on this device.<\/p>\s*<\/div>\s*<div class="control-card">\s*<div class="card-label-row">\s*$/);
  assert.doesNotMatch(card, /innerHTML|style=/);
});

test("the Devices card follows the Volume card at the end of the controls bay", () => {
  const html = readFileSync(new URL("index.html", WEB_DIR), "utf8");
  assert.match(
    html,
    new RegExp(
      [
        '<p class="vol-helper" id="volHelper">Volume not available on this device.</p>',
        "</div>",
        '<div class="control-card">',
        '<div class="card-label-row">',
        '<span id="devicesLabel">Devices</span>',
        '<span class="card-sub-meta" id="deviceCountBadge"></span>',
        "</div>",
        '<div class="devices-grid" id="deviceGrid" role="group" aria-labelledby="devicesLabel"></div>',
        '<p class="devices-empty-state" id="deviceState">Looking for devices…</p>',
        "</div>",
        "</div>",
        "</section>",
      ].join("\\s*"),
    ),
  );
});

test("the toast is the page's one live region: a polite status outside main", () => {
  const html = readFileSync(new URL("index.html", WEB_DIR), "utf8");
  assert.match(html, /<\/main>\s*<div class="hw-toast" id="hwToast" role="status" aria-live="polite">/);
  assert.match(html, /<span class="led led-mauve" id="toastLed" aria-hidden="true"><\/span>/);
  assert.equal(html.match(/aria-live=/g).length, 1);
  assert.equal(html.match(/role="status"/g).length, 1);
  assert.doesNotMatch(html, /role="(alert|log|marquee|timer)"/);
  for (const name of readdirSync(WEB_DIR).filter((file) => /\.m?js$/.test(file))) {
    assert.doesNotMatch(readFileSync(new URL(name, WEB_DIR), "utf8"), /aria-live|setAttribute\(\s*"role"/, name);
  }
});

test("the controls come in index.html in reading order, with no positive tabindex", () => {
  const html = readFileSync(new URL("index.html", WEB_DIR), "utf8");
  const focusable = [...html.matchAll(/<([a-z]+)\b([^>]*)>/g)]
    .filter(([, name, attributes]) => ["a", "button", "input", "select", "textarea"].includes(name) || /\stabindex="/.test(attributes))
    .map(([, , attributes]) => attributes.match(/\sid="([^"]+)"/)?.[1]);
  assert.deepEqual(focusable, [
    "lnkBuyCoffee",
    "btnThemeToggle",
    "btnPrev",
    "btnPlayPause",
    "btnNext",
    "btnMute",
    "volFader",
    "sysDockToggleBtn",
    "btnLiveMode",
    "btnSimMode",
    "btnSyncState",
    "jsonPayloadInspector",
  ]);
  // The device cards, built in the grid, come between the fader and the dock,
  // and the drawer's controls are inert until it opens.
  const at = (text) => html.indexOf(text);
  assert.ok(at('id="volFader"') < at('id="deviceGrid"') && at('id="deviceGrid"') < at('id="sysDockToggleBtn"'));
  assert.ok(at('<div class="telemetry-drawer" id="telemetryDrawer" inert>') < at('id="btnLiveMode"'));
  for (const [, value] of html.matchAll(/\stabindex="([^"]*)"/g)) {
    assert.ok(Number(value) <= 0, `tabindex="${value}"`);
  }
});

test("every section is labelled, and the device grid and Last Payload are named by their labels", () => {
  const html = readFileSync(new URL("index.html", WEB_DIR), "utf8");
  const sections = [...html.matchAll(/<section\b([^>]*)>/g)].map(([, attributes]) => attributes.match(/\saria-label="([^"]+)"/)?.[1]);
  assert.deepEqual(sections, ["Now Playing Stage", "Playback Controls", "Debug Diagnostics"]);
  const tag = (id) => html.match(new RegExp(`<[a-z]+ [^>]*id="${id}"[^>]*>`))?.[0] ?? "";
  assert.match(tag("deviceGrid"), /\srole="group" aria-labelledby="devicesLabel"/);
  assert.match(html, /<span id="devicesLabel">Devices<\/span>/);
  assert.match(tag("jsonPayloadInspector"), /\srole="region"[^>]*\saria-labelledby="lastPayloadLabel"/);
  assert.match(html, /<span id="lastPayloadLabel">Last Payload<\/span>/);
});

test("the status LED and label sit with the Simulator tag, which is hidden until Simulator", () => {
  const html = readFileSync(new URL("index.html", WEB_DIR), "utf8");
  assert.match(
    html,
    new RegExp(
      [
        '<div class="bay-header">',
        '<span class="bay-status">',
        '<span class="led led-peach" id="statusLed" aria-hidden="true"></span>',
        '<span class="playback-status" id="playbackStatusLabel">Paused</span>',
        '<span class="sim-tag" id="simulatorTag" hidden>Simulator</span>',
        "</span>",
        '<span class="active-output-pill">',
      ].join("\\s*"),
    ),
  );
});

test("the Debug dock ends main: a toggle with the Live pill, and a drawer that is inert until opened", () => {
  const html = readFileSync(new URL("index.html", WEB_DIR), "utf8");
  const start = html.indexOf('<section class="sys-dock-wrapper" aria-label="Debug Diagnostics">');
  const end = html.indexOf("</main>");
  assert.ok(start > 0 && end > start);
  assert.match(html.slice(0, start), /<\/section>\s*<\/div>\s*$/, "right after the bays");
  const dock = html.slice(start, end);
  assert.match(dock, /<\/section>\s*$/, "the last thing in main");
  assert.match(
    dock,
    /^<section [^>]*>\s*<button type="button" class="sys-dock-bar" id="sysDockToggleBtn" aria-expanded="false" aria-controls="telemetryDrawer">\s*<span class="sys-dock-left">\s*<svg class="sys-prompt-icon" [^>]*aria-hidden="true">/,
  );
  assert.match(dock, /<\/svg>\s*<span>Debug<\/span>\s*<\/span>/);
  assert.match(
    dock,
    /<span class="sys-dock-right">\s*<span class="dock-mode-pill live" id="dockModePill">Live<\/span>\s*<span class="dock-status-pill" id="dockStatusPill" aria-hidden="true">Connecting…<\/span>\s*<svg class="dock-chevron" [^>]*aria-hidden="true">/,
  );
  assert.match(dock, /<\/button>\s*<div class="telemetry-drawer" id="telemetryDrawer" inert>/);
  assert.match(
    dock,
    new RegExp(
      [
        '<div class="mode-switch-group" role="group" aria-label="Connection mode">',
        '<button type="button" class="mode-btn mode-btn-live" id="btnLiveMode" aria-pressed="true">Live Pico API</button>',
        '<button type="button" class="mode-btn" id="btnSimMode" aria-pressed="false">Simulator</button>',
        "</div>",
        '<button type="button" class="sync-btn" id="btnSyncState" title="Refresh state"><span aria-hidden="true">↻</span> Sync</button>',
      ].join("\\s*"),
    ),
  );
  assert.doesNotMatch(dock, /disabled|style=/, "always usable");
});

test("the drawer's first pane ends with the status banner, its second is Last Payload, and none of the dock is a live region", () => {
  const html = readFileSync(new URL("index.html", WEB_DIR), "utf8");
  const start = html.indexOf('<section class="sys-dock-wrapper" aria-label="Debug Diagnostics">');
  const end = html.indexOf("</main>");
  assert.ok(start > 0 && end > start);
  const dock = html.slice(start, end);
  const escaped = (text) => text.replace(/[.*+?^${}()|[\]\\]/g, "\\$&");
  assert.match(
    dock,
    new RegExp(
      [
        '<span aria-hidden="true">↻</span> Sync</button>',
        "</div>",
        '<div class="api-status-banner warn" id="apiStatusBanner">',
        '<p class="banner-text" id="bannerText">Connecting to picoloco.local…</p>',
        '<p class="banner-last-error" id="bannerLastError" hidden></p>',
        "</div>",
        "</div>",
        '<div class="telem-pane">',
        '<div class="json-inspector-header">',
        '<span id="lastPayloadLabel">Last Payload</span>',
        '<span class="json-route-tag" id="lastRouteTag">No reply yet</span>',
        "</div>",
        '<pre class="json-code-box" id="jsonPayloadInspector" role="region" tabindex="0" aria-labelledby="lastPayloadLabel"></pre>',
        "</div>",
        "</div>",
        "</div>",
        "</div>",
        "</section>",
      ]
        .map(escaped)
        .join("\\s*"),
    ),
  );
  assert.equal(dock.match(/class="telem-pane"/g).length, 2);
  assert.doesNotMatch(dock, /role="(status|alert|log|marquee|timer)"|aria-live|aria-atomic/, "no live region");
});

test("the page has lang=en, one main and a single h1", () => {
  const html = readFileSync(new URL("index.html", WEB_DIR), "utf8");
  assert.match(html, /<html lang="en">/);
  assert.equal(html.match(/<main\b/g).length, 1);
  assert.equal(html.match(/<h1\b/g).length, 1);
  for (const id of ELEMENT_IDS) {
    assert.match(html, new RegExp(`id="${id}"`), id);
  }
});

test("the header's coffee link opens Buy Me a Coffee in a new tab, sending no opener or referrer", () => {
  const html = readFileSync(new URL("index.html", WEB_DIR), "utf8");
  const link = html.match(/<a [^>]*id="lnkBuyCoffee"[^>]*>/)?.[0] ?? "";
  assert.match(link, /\shref="https:\/\/buymeacoffee\.com\/georgiosnikitas"/);
  assert.match(link, /\starget="_blank"/);
  assert.match(link, /\srel="noopener noreferrer"/);
  assert.match(link, /\saria-label="Buy me a coffee \(opens in a new tab\)"/);
  const header = html.slice(html.indexOf('<header class="hw-header">'), html.indexOf("</header>"));
  assert.ok(header.includes('id="lnkBuyCoffee"'), "in the header");
});

test("the page's policy keeps it local and sends no referrer", () => {
  const html = readFileSync(new URL("index.html", WEB_DIR), "utf8");
  const policy = html.match(/<meta http-equiv="Content-Security-Policy" content="([^"]*)">/);
  assert.ok(policy, "the page has a Content-Security-Policy");
  assert.match(policy[1], /(^|;\s*)default-src 'self'(;|$)/);
  assert.doesNotMatch(policy[1], /unsafe-inline|unsafe-eval/);
  assert.match(html, /<meta name="referrer" content="no-referrer">/);
});

// --- The packed bundle --------------------------------------------------------

// The Pico serves app.mjs as one bundle of it and its imports (pack_web
// --bundle). This builds that bundle into a work dir and checks that it is
// the same console.
const REPO = fileURLToPath(new URL("../..", import.meta.url));

test("the bundle pack_web serves exports what web/app.mjs does, and a console created from it renders a snapshot", async () => {
  const workDir = process.env.PICOLOCO_TEST_WORK_DIR ?? path.join(REPO, "build", "web_console_work");
  rmSync(workDir, { recursive: true, force: true });
  mkdirSync(workDir, { recursive: true });
  const bundlePath = path.join(workDir, "app.mjs");
  const run = spawnSync(
    process.env.PICOLOCO_PYTHON ?? "python3",
    ["-B", path.join(REPO, "tools", "pack_web.py"), "--web", path.join(REPO, "web"), "--bundle", bundlePath],
    { encoding: "utf8" },
  );
  assert.equal(run.status, 0, run.stderr);

  const source = await import("../../web/app.mjs");
  const bundled = await import(pathToFileURL(bundlePath).href);
  assert.deepEqual(Object.keys(bundled).sort(), Object.keys(source).sort());
  assert.ok(readdirSync(workDir).every((name) => name === "app.mjs"), "only the bundle is written");

  const doc = fakeDocument();
  const env = fakeEnv();
  env.replies.push(answers(snapshot()));
  await bundled.createConsole(doc, env).start();
  assert.equal(doc.el.trackTitle.textContent, "Placeholder Track");
  assert.equal(doc.el.trackArtist.textContent, "Placeholder Artist One, Placeholder Artist Two");
  assert.deepEqual(toast(doc.el), CONNECTED);
  rmSync(workDir, { recursive: true, force: true });
});
