// The console's recovery rules (FR13, EXPERIENCE.md Pico unreachable, Rate
// limited and Recovered): how long the next read waits after failed ones,
// what the console keeps of the last snapshot while the Pico can't be
// reached, and the toast a new snapshot brings when it ends a failure or
// begins a rate limit. Pure, so the rules can be tested without a browser.

import { ERROR_STATUSES } from "./diagnostics.mjs";
import { elapsedMs } from "./progress.mjs";

// The longest wait between reads while they keep failing.
export const RETRY_MAX_MS = 30000;

// The status the console gives the last snapshot while the Pico can't be
// reached. It is the console's own: no rule accepts it, so every control is
// disabled, and it never goes to the Pico.
export const UNREACHABLE = "unreachable";

export const RECOVERY_COPY = Object.freeze({ backOnline: "Back online" });

// The wait before the next read after `failures` failed reads in a row:
// `firstMs` after none or one, doubling with each further failure, up to
// RETRY_MAX_MS.
export function readDelay(failures, firstMs) {
  let delay = firstMs;
  for (let n = 1; n < failures && delay < RETRY_MAX_MS; n += 1) {
    delay *= 2;
  }
  return Math.min(delay, RETRY_MAX_MS);
}

// What the console shows of `snapshot`, which arrived `sinceResponseMs` ago,
// once a read fails: the same snapshot, its status UNREACHABLE and its
// progress frozen where it showed; null without one.
export function unreachableSnapshot(snapshot, sinceResponseMs) {
  if (snapshot === null) {
    return null;
  }
  return { ...snapshot, status: UNREACHABLE, progress_ms: elapsedMs(snapshot, sinceResponseMs), age_ms: 0 };
}

// The peach toast for a rate limit `n` seconds long.
export function slowDownText(n) {
  return `Spotify asked us to slow down — retrying in ${n}s.`;
}

// The toast, { text, tone }, that `next`, a new v1 snapshot, brings after its
// settle toasts, or null; `readFailed` is true when the last read gave no
// snapshot, and `previous` is the snapshot `next` replaces in this mode, or
// null. The first that applies: Back online, in green, when the last read
// failed or `previous` had an error status, and `next` has none; the
// slow-down toast, in peach, when `next` is rate limited and `previous` was
// not.
export function recoveryToast(readFailed, previous, next) {
  const failing = readFailed || ERROR_STATUSES.includes(previous?.status);
  if (failing && !ERROR_STATUSES.includes(next.status)) {
    return { text: RECOVERY_COPY.backOnline, tone: "green" };
  }
  if (next.status === "rate_limited" && previous?.status !== "rate_limited") {
    const seconds = Number.isFinite(next.retry_after_s) ? next.retry_after_s : 0;
    return { text: slowDownText(seconds), tone: "peach" };
  }
  return null;
}
