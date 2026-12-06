// The Diagnostics drawer's rules (FR10, EXPERIENCE.md Debug dock and
// drawer): what the dock's status pill and the drawer's banner say for the
// last exchange and snapshot, why a read failed, the Last Payload's route tag,
// and the payload split into syntax-colored tokens. Pure, so the rules can be
// tested without a browser.

// The reason phrase of each status the console API answers with.
export const PHRASES = Object.freeze({
  200: "OK",
  202: "Accepted",
  400: "Bad Request",
  404: "Not Found",
  409: "Conflict",
  429: "Too Many Requests",
  503: "Service Unavailable",
});

// The snapshot statuses the pill and the banner show in red, and that set
// the last error when they begin.
export const ERROR_STATUSES = Object.freeze(["unprovisioned", "offline", "spotify_unavailable", "auth_expired"]);

const HOST = "picoloco.local";

// The banner's copy, the pill's before the first exchange, the route tag's
// before the first payload, and why a read failed.
export const DIAG_COPY = Object.freeze({
  connectingPill: "Connecting…",
  simulator: `Simulator: demo tracks and outputs run in this page. Nothing is sent to ${HOST}.`,
  connecting: `Connecting to ${HOST}…`,
  starting: "The Pico is starting: it waits for Wi-Fi, the time sync and its first Spotify poll.",
  unprovisioned:
    "The Pico has no Spotify settings (unprovisioned). On the PC, run tools/auth_helper.py, then rebuild the pico2_w preset and flash the new UF2.",
  auth_expired:
    "Spotify rejected the Pico's authorization (auth_expired). On the PC, run tools/auth_helper.py again, then rebuild the pico2_w preset and flash the new UF2.",
  offline: "The Pico has no internet path (offline): DNS or the connection to Spotify fails. It keeps retrying.",
  spotify_unavailable: "Spotify isn't answering the Pico (spotify_unavailable). It keeps retrying.",
  noReply: "No reply yet",
  noAnswer: "no answer",
  notSnapshot: "not a v1 snapshot",
});

// The pill's and the banner's tones: green has no class, peach adds `warn`
// and red `err`.
const GREEN = "";
const PEACH = "warn";
const RED = "err";

// "200 OK", or "HTTP <code>" for a status without a phrase here.
function codeText(status) {
  return Object.hasOwn(PHRASES, status) ? `${status} ${PHRASES[status]}` : `HTTP ${status}`;
}

function timed(text, ms) {
  return `${text} (${Math.round(ms)}ms)`;
}

// The seconds left of `snapshot`'s Retry-After, `elapsedMs` after it arrived:
// retry_after_s less the whole seconds since, never below 0.
export function retryLeft(snapshot, elapsedMs) {
  const total = Number.isFinite(snapshot?.retry_after_s) ? snapshot.retry_after_s : 0;
  const elapsedS = Math.floor(Math.max(0, elapsedMs) / 1000);
  return Math.max(0, total - elapsedS);
}

// The dock's status pill, { text, tone }, for this mode's last exchange
// ({ status, ms }, status null with no answer, or null before the first) and
// its current snapshot, the first rule that applies: Connecting… before any
// exchange; no answer and an error status in red with the exchange's time;
// rate_limited in peach, counting `retryLeftS` down; the four error statuses
// in red and starting in peach, by name; else the exchange's code and time.
export function pillOf(exchange, snapshot, retryLeftS) {
  if (exchange === null) {
    return { text: DIAG_COPY.connectingPill, tone: GREEN };
  }
  if (exchange.status === null) {
    return { text: timed("Unreachable", exchange.ms), tone: RED };
  }
  if (exchange.status >= 400) {
    return { text: timed(codeText(exchange.status), exchange.ms), tone: RED };
  }
  const status = snapshot?.status;
  if (status === "rate_limited") {
    return { text: `Rate limited · ${retryLeftS}s`, tone: PEACH };
  }
  if (ERROR_STATUSES.includes(status)) {
    return { text: status, tone: RED };
  }
  if (status === "starting") {
    return { text: status, tone: PEACH };
  }
  return { text: timed(codeText(exchange.status), exchange.ms), tone: GREEN };
}

// The drawer's banner, { text, tone }, the first condition that applies:
// Simulator; connecting, before any snapshot or failed read; the last read's
// failure, whose `readFailure` detail is current; then by the snapshot's
// status, with `retryLeftS` for rate_limited; else connected, with the
// snapshot's status, seq and age.
export function bannerOf({ mode, snapshot, readFailure, retryLeftS }) {
  if (mode === "simulator") {
    return { text: DIAG_COPY.simulator, tone: GREEN };
  }
  if (readFailure !== null) {
    return {
      text: `GET /api/state failed: ${readFailure}. The console keeps trying, waiting longer after each failure, up to 30 s.`,
      tone: RED,
    };
  }
  if (snapshot === null) {
    return { text: DIAG_COPY.connecting, tone: PEACH };
  }
  switch (snapshot.status) {
    case "starting":
      return { text: DIAG_COPY.starting, tone: PEACH };
    case "unprovisioned":
    case "auth_expired":
    case "offline":
    case "spotify_unavailable":
      return { text: DIAG_COPY[snapshot.status], tone: RED };
    case "rate_limited":
      return {
        text: `Spotify asked the Pico to slow down (rate_limited). Its next request goes in ${retryLeftS}s.`,
        tone: PEACH,
      };
    default:
      return {
        text: `Connected to ${HOST}: ${snapshot.status} (seq ${snapshot.seq}, age ${snapshot.age_ms} ms).`,
        tone: GREEN,
      };
  }
}

// Why the read of `readExchange`, the last GET /api/state exchange, gave no
// snapshot: no answer when the fetch rejected or timed out, the code of a
// status other than 200, else a body that is not a v1 snapshot.
export function readFailureOf(readExchange) {
  if (readExchange === null || readExchange.status === null) {
    return DIAG_COPY.noAnswer;
  }
  if (readExchange.status !== 200) {
    return `HTTP ${readExchange.status}`;
  }
  return DIAG_COPY.notSnapshot;
}

// The Last Payload's route tag: "<METHOD> <path> · <status>", or "No reply
// yet" before the first payload. The drawer never shows a query string, so
// the path is the URL before its "?".
export function routeText(payload) {
  if (payload === null) {
    return DIAG_COPY.noReply;
  }
  const [path] = String(payload.url).split("?", 1);
  return `${payload.method} ${path} · ${payload.status}`;
}

// A string, which is a key when a colon follows; a number; a boolean; null.
const JSON_TOKEN = /("(?:[^"\\]|\\.)*")|(-?\d[\d.eE+-]*)|(true|false)|(null)/y;

// `value` as JSON.stringify(value, null, 2) prints it, split into
// [{ text, kind }]: kind "key", "str", "num", "bool" or "null", or "" for
// punctuation and white space, whose adjacent runs are merged. The texts join
// to the printed JSON.
export function jsonTokens(value) {
  const json = JSON.stringify(value, null, 2) ?? "";
  const tokens = [];
  const push = (text, kind) => {
    const last = tokens.at(-1);
    if (kind === "" && last?.kind === "") {
      last.text += text;
    } else {
      tokens.push({ text, kind });
    }
  };
  let at = 0;
  while (at < json.length) {
    JSON_TOKEN.lastIndex = at;
    const match = JSON_TOKEN.exec(json);
    if (match === null) {
      push(json[at], "");
      at += 1;
      continue;
    }
    const [text, string, number, boolean] = match;
    if (string !== undefined) {
      push(text, json[at + text.length] === ":" ? "key" : "str");
    } else if (number !== undefined) {
      push(text, "num");
    } else if (boolean !== undefined) {
      push(text, "bool");
    } else {
      push(text, "null");
    }
    at += text.length;
  }
  return tokens;
}
