// The Debug drawer's mode and Sync rules (AD-3, AD-5, EXPERIENCE.md mode
// switch and Sync): what each mode's pill and toasts say, what a Sync that
// didn't go through says, and the Sync request. Pure apart from postSync(),
// so the rules can be tested without a browser.

import { COMMAND_TIMEOUT_MS, TRANSPORT_COPY } from "./transport.mjs";

export const SYNC_URL = "/api/sync";

// Each mode's pill, the toast for its first snapshot, and the green toast for
// a Sync that got a snapshot.
export const MODE_COPY = Object.freeze({
  live: Object.freeze({
    pill: "Live",
    started: Object.freeze({ text: "Connected to Live Pico API", tone: "mauve" }),
    synced: "Synced with picoloco.local",
  }),
  simulator: Object.freeze({
    pill: "Simulator",
    started: Object.freeze({ text: "Simulator mode active", tone: "green" }),
    synced: "State refreshed",
  }),
});

function messageOf(error) {
  return typeof error?.message === "string" && error.message !== "" ? error.message : null;
}

// The red toast for a Sync that got no snapshot.
export function syncFailedText(message) {
  return `Sync didn't go through — ${message}`;
}

// Asks the Pico to poll Spotify now: { ok: true } for a 202 with v:1;
// otherwise { message }, the error envelope's message, or "PicoLoco didn't
// answer." for anything else, including a failed request, none within 5 s,
// or one that `cancel`, an optional AbortSignal, aborted. `env` supplies
// fetch and the timers.
export async function postSync(env, cancel) {
  const controller = new AbortController();
  const abort = () => controller.abort();
  const timer = env.setTimeout(abort, COMMAND_TIMEOUT_MS);
  cancel?.addEventListener("abort", abort);
  if (cancel?.aborted) {
    abort();
  }
  try {
    const response = await env.fetch(SYNC_URL, {
      method: "POST",
      cache: "no-store",
      headers: { "X-PicoLoco-Request": "1" },
      signal: controller.signal,
    });
    const body = await response.json().catch(() => null);
    if (body?.v !== 1) {
      return { message: TRANSPORT_COPY.noAnswer };
    }
    if (response.status === 202) {
      return { ok: true };
    }
    return { message: messageOf(body.error) ?? TRANSPORT_COPY.noAnswer };
  } catch {
    return { message: TRANSPORT_COPY.noAnswer };
  } finally {
    env.clearTimeout(timer);
    cancel?.removeEventListener("abort", abort);
  }
}
