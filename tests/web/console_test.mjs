// The Now Playing console's browser rows (story 1.6), run by ctest as
// `web_console` with `node --test`. The console runs against a small fake
// DOM and fake timers, so no browser is needed.

import assert from "node:assert/strict";
import { readFileSync, readdirSync } from "node:fs";
import test from "node:test";

import { FETCH_TIMEOUT_MS, POLL_DELAY_MS, STATE_URL, TICK_MS, createConsole, fetchSnapshot } from "../../web/app.mjs";
import { DEFAULT_AMBIENT_RGB, DESIGNS, coverDataUri, coverKey, coverSvg, designFor, fnv1a32 } from "../../web/cover.mjs";
import { elapsedMs, formatClock, progressView, spokenClock } from "../../web/progress.mjs";
import { COPY, viewOf } from "../../web/snapshot.mjs";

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
];

class FakeElement {
  constructor(classes = []) {
    this.textContent = "";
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
  }

  setAttribute(name, value) {
    this.attributes.set(name, String(value));
  }

  getAttribute(name) {
    return this.attributes.get(name) ?? null;
  }
}

function fakeDocument() {
  const elements = new Map(ELEMENT_IDS.map((id) => [id, new FakeElement()]));
  // As in index.html before the console runs.
  elements.get("vinylDisc").classes.add("paused");
  elements.get("visualizerStrip").classes.add("paused");
  return {
    documentElement: new FakeElement(),
    getElementById: (id) => elements.get(id) ?? null,
    el: Object.fromEntries(elements),
  };
}

// Timers that run only when a test fires them, and a fetch that answers with
// the queued behaviours in order.
function fakeEnv() {
  const env = {
    nowMs: 0,
    timeouts: [],
    intervals: [],
    replies: [],
    requests: [],
    fetch(url, options) {
      env.requests.push({ url, options });
      const reply = env.replies.shift();
      assert.ok(reply, "an unexpected fetch");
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

// --- Local only and page structure -------------------------------------------

test("the console loads nothing from outside the Pico", () => {
  const external = /(src|href)="https?:|@import|url\(\s*['"]?https?:/;
  const files = readdirSync(WEB_DIR).filter((name) => !name.startsWith("."));
  assert.deepEqual(files.sort(), ["app.mjs", "console.css", "cover.mjs", "index.html", "progress.mjs", "snapshot.mjs"]);
  for (const name of files) {
    const text = readFileSync(new URL(name, WEB_DIR), "utf8");
    assert.doesNotMatch(text, external, name);
    assert.doesNotMatch(text, /serviceWorker/, name);
  }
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
