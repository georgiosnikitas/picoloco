// The console's browser rows (stories 1.6 and 1.7), run by ctest as
// `web_console` with `node --test`. The console runs against a small fake
// DOM, fake timers and a fake fetch, so no browser is needed.

import assert from "node:assert/strict";
import { readFileSync, readdirSync } from "node:fs";
import test from "node:test";

import { FETCH_TIMEOUT_MS, POLL_DELAY_MS, STATE_URL, TICK_MS, TOAST_MS, createConsole, fetchSnapshot } from "../../web/app.mjs";
import { DEFAULT_AMBIENT_RGB, DESIGNS, coverDataUri, coverKey, coverSvg, designFor, fnv1a32 } from "../../web/cover.mjs";
import { elapsedMs, formatClock, progressView, spokenClock } from "../../web/progress.mjs";
import { COPY, activeDevice, viewOf } from "../../web/snapshot.mjs";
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
  outcomeOf,
  playPauseFace,
  playPauseKind,
  sendCommand,
  shortcutFor,
  showsChange,
  trackKey,
} from "../../web/transport.mjs";

const WEB_DIR = new URL("../../web/", import.meta.url);

const ELEMENT_IDS = [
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
  "hwToast",
  "toastLed",
  "toastText",
];
const KEY_IDS = ["btnPrev", "btnPlayPause", "btnNext"];

class FakeElement {
  constructor(classes = [], tagName = "DIV") {
    this.tagName = tagName;
    this.textContent = "";
    this.className = "";
    this.disabled = false;
    this.hidden = false;
    this.isContentEditable = false;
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
    ELEMENT_IDS.map((id) => [id, new FakeElement([], KEY_IDS.includes(id) ? "BUTTON" : "DIV")]),
  );
  // As in index.html before the console runs.
  elements.get("vinylDisc").classes.add("paused");
  elements.get("visualizerStrip").classes.add("paused");
  for (const id of KEY_IDS) {
    elements.get(id).disabled = true;
  }
  elements.get("failureNote").hidden = true;
  const root = new FakeElement([], "HTML");
  const body = new FakeElement([], "BODY");
  const doc = {
    documentElement: root,
    body,
    activeElement: body,
    getElementById: (id) => elements.get(id) ?? null,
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
  };
  for (const element of [...elements.values(), root, body]) {
    element.ownerDocument = doc;
  }
  return doc;
}

// Timers that run only when a test fires them, and a fetch that answers each
// URL with its own queued behaviours in order. `replies` is the queue for
// reads of the state.
function fakeEnv() {
  const queues = new Map();
  const env = {
    nowMs: 0,
    timeouts: [],
    intervals: [],
    replies: [],
    requests: [],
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

// A started console whose first read answers with `first`.
async function started(first = snapshot(), { at = 0 } = {}) {
  const doc = fakeDocument();
  const env = fakeEnv();
  env.nowMs = at;
  const app = createConsole(doc, env);
  env.replies.push(answers(first));
  await app.start();
  return { doc, el: doc.el, env };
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

test("a failed read keeps the last render and the next poll still comes 2.5 s later", async () => {
  const { el, env } = await started();
  const before = shows(el);
  for (const reply of [rejects(), failsWith(503), failsWith(404), notJson(), answers({ v: 2, status: "idle" }), answers(null)]) {
    env.replies.push(reply);
    await nextPoll(env);
    assert.deepEqual(shows(el), before);
    assert.equal(pendingPolls(env).length, 1);
  }
  env.replies.push(answers(IDLE));
  await nextPoll(env);
  assert.equal(el.trackTitle.textContent, "Spotify Idle");
});

test("a read with no answer within 5 s is abandoned and the last render kept", async () => {
  const { el, env } = await started();
  const before = shows(el);
  env.replies.push(hangs());
  const [poll] = pendingPolls(env);
  poll.cleared = true;
  const settled = poll.callback();
  const timeout = env.timeouts.find((timer) => timer.ms === FETCH_TIMEOUT_MS && !timer.cleared);
  assert.ok(timeout, "the read has a 5 s timeout");
  assert.equal(pendingPolls(env).length, 0, "no poll while one is in flight");
  timeout.callback();
  await settled;
  assert.ok(env.requests.at(-1).options.signal.aborted);
  assert.deepEqual(shows(el), before);
  assert.equal(pendingPolls(env).length, 1);
});

test("fetchSnapshot accepts only a 200 with a v1 JSON object", async () => {
  const env = fakeEnv();
  env.replies.push(answers(snapshot()), failsWith(500), answers({ v: "1" }), answers([1]), rejects());
  assert.equal((await fetchSnapshot(env)).v, 1);
  for (let i = 0; i < 4; i += 1) {
    assert.equal(await fetchSnapshot(env), null);
  }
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

test("generated covers are local SVG in Macchiato without the mockup's demo text", () => {
  for (const design of DESIGNS) {
    const svg = coverSvg(design);
    assert.doesNotMatch(svg, /<text/);
    for (const tag of ["FI // 02", "7/8 POLY", "KLON", "DESERT", "KID A", "124 BPM", "CH-A", "ABSOLUTION"]) {
      assert.ok(!svg.includes(tag), `${design.name} names "${tag}"`);
    }
    assert.ok(svg.includes(design.accent));
    assert.match(coverDataUri(design), /^data:image\/svg\+xml;charset=utf-8,/);
  }
  assert.deepEqual(
    DESIGNS.map((design) => design.accentRgb),
    ["198, 160, 246", "245, 169, 127", "139, 213, 202", "138, 173, 244"],
  );
});

test("without a cover URL the sleeve and label show the track's generated cover", async () => {
  const { el, doc } = await started();
  const design = designFor(snapshot().track);
  assert.equal(el.albumCoverImage.src, coverDataUri(design));
  assert.equal(el.vinylLabelImage.src, coverDataUri(design));
  assert.equal(doc.documentElement.properties.get("--ambient-rgb"), design.accentRgb);
});

test("real artwork keeps the default ambient color until it fails to load", async () => {
  const url = "https://i.scdn.co/image/placeholder-cover-300";
  const playing = snapshot({ track: { ...snapshot().track, cover_url: url } });
  const { el, doc, env } = await started(playing);
  assert.equal(el.albumCoverImage.src, url);
  assert.equal(el.vinylLabelImage.src, url);
  assert.equal(doc.documentElement.properties.get("--ambient-rgb"), DEFAULT_AMBIENT_RGB);

  // The same artwork on the next poll is not reloaded.
  el.albumCoverImage.src = "untouched";
  env.replies.push(answers(playing));
  await nextPoll(env);
  assert.equal(el.albumCoverImage.src, "untouched");
  el.albumCoverImage.src = url;

  el.albumCoverImage.onerror();
  const design = designFor(playing.track);
  assert.equal(el.albumCoverImage.src, coverDataUri(design));
  assert.equal(el.vinylLabelImage.src, coverDataUri(design));
  assert.equal(doc.documentElement.properties.get("--ambient-rgb"), design.accentRgb);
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
  assert.equal(el.albumCoverImage.src, "https://i.scdn.co/image/second");
});

test("only https:// cover URLs are loaded", async () => {
  const { el } = await started(snapshot({ track: { ...snapshot().track, cover_url: "http://example.com/a.jpg" } }));
  assert.match(el.albumCoverImage.src, /^data:image\/svg\+xml/);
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
  assert.equal(el.albumCoverImage.src, coverDataUri(designFor(first)));
  assert.equal(doc.documentElement.properties.get("--ambient-rgb"), designFor(first).accentRgb);

  env.replies.push(answers(snapshot({ track: second })));
  await nextPoll(env);
  assert.equal(el.albumCoverImage.src, coverDataUri(designFor(second)));
  assert.equal(el.vinylLabelImage.src, coverDataUri(designFor(second)));
  assert.equal(doc.documentElement.properties.get("--ambient-rgb"), designFor(second).accentRgb);
});

test("tracks that share a failing cover URL each fall back to their own design", async () => {
  const url = "https://i.scdn.co/image/shared-album-cover";
  const first = { ...trackWithDesign("heptagram"), cover_url: url };
  const second = { ...trackWithDesign("peaks"), cover_url: url };
  const { el, doc, env } = await started(snapshot({ track: first }));
  assert.equal(el.albumCoverImage.src, url);
  el.albumCoverImage.onerror();
  assert.equal(el.albumCoverImage.src, coverDataUri(designFor(first)));

  env.replies.push(answers(snapshot({ track: second })));
  await nextPoll(env);
  assert.equal(el.albumCoverImage.src, url, "the next track tries the shared cover again");
  el.albumCoverImage.onerror();
  assert.equal(el.albumCoverImage.src, coverDataUri(designFor(second)));
  assert.equal(el.vinylLabelImage.src, coverDataUri(designFor(second)));
  assert.equal(doc.documentElement.properties.get("--ambient-rgb"), designFor(second).accentRgb);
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
  for (const modifier of ["ctrlKey", "metaKey", "altKey", "repeat"]) {
    assert.equal(shortcutFor({ key: "ArrowLeft", [modifier]: true }, body), null, modifier);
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

// --- Local only and page structure -------------------------------------------

test("the console loads nothing from outside the Pico", () => {
  const external = /(src|href)="https?:|@import|url\(\s*['"]?https?:/;
  const files = readdirSync(WEB_DIR).filter((name) => !name.startsWith("."));
  assert.deepEqual(files.sort(), [
    "app.mjs",
    "console.css",
    "cover.mjs",
    "index.html",
    "progress.mjs",
    "snapshot.mjs",
    "transport.mjs",
  ]);
  for (const name of files) {
    const text = readFileSync(new URL(name, WEB_DIR), "utf8");
    assert.doesNotMatch(text, external, name);
    assert.doesNotMatch(text, /serviceWorker/, name);
  }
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

test("the toast is a polite status region outside main", () => {
  const html = readFileSync(new URL("index.html", WEB_DIR), "utf8");
  assert.match(html, /<\/main>\s*<div class="hw-toast" id="hwToast" role="status" aria-live="polite">/);
  assert.match(html, /<span class="led led-mauve" id="toastLed" aria-hidden="true"><\/span>/);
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

test("the page's policy keeps it local and sends no referrer", () => {
  const html = readFileSync(new URL("index.html", WEB_DIR), "utf8");
  const policy = html.match(/<meta http-equiv="Content-Security-Policy" content="([^"]*)">/);
  assert.ok(policy, "the page has a Content-Security-Policy");
  assert.match(policy[1], /(^|;\s*)default-src 'self'(;|$)/);
  assert.doesNotMatch(policy[1], /unsafe-inline|unsafe-eval/);
  assert.match(html, /<meta name="referrer" content="no-referrer">/);
});
