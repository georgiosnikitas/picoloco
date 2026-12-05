// The Now Playing console: polls GET /api/state, renders the stage and the
// progress card, and advances progress locally every second. Everything it
// loads comes from the Pico, except track artwork.

import { DEFAULT_AMBIENT_RGB, coverDataUri, designFor } from "./cover.mjs";
import { progressView } from "./progress.mjs";
import { viewOf } from "./snapshot.mjs";

export const STATE_URL = "/api/state";
// The next poll goes this long after the previous one settles, so polls
// never overlap (EXPERIENCE.md, polling).
export const POLL_DELAY_MS = 2500;
export const FETCH_TIMEOUT_MS = 5000;
export const TICK_MS = 1000;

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
  };
  // The last snapshot that arrived, and when; until then, null.
  let snapshot = null;
  let receivedAt = 0;
  let artworkKey = null;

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
  }

  // A failed read keeps the last render; either way the next read goes
  // 2.5 s after this one settles.
  async function poll() {
    const next = await fetchSnapshot(env);
    if (next !== null) {
      snapshot = next;
      receivedAt = env.now();
      render();
    }
    env.setTimeout(poll, POLL_DELAY_MS);
  }

  return {
    start() {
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
