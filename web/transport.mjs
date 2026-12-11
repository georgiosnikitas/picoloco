// The transport keys' rules (AD-4, AD-5, EXPERIENCE.md transport keys): what
// each key sends and when it may, what a press compares later snapshots
// with, how a snapshot settles a pending command, the copy for each outcome,
// and the announcement of a track changed elsewhere. Pure apart from
// postCommand() and sendCommand(), so the rules can be tested without a
// browser.

import { elapsedMs } from "./progress.mjs";
import { activeDevice } from "./snapshot.mjs";

// A command POST is abandoned after this long.
export const COMMAND_TIMEOUT_MS = 5000;
// A pending command says it is still waiting after this long, and gives up
// after the second.
export const STILL_WAITING_MS = 3000;
export const UNCONFIRMED_MS = 10000;
// How far before the baseline a snapshot's estimated position must be for
// Next or Previous to read as a restart of the same track. It absorbs drift
// between Spotify's progress and the console's extrapolation.
export const RESTART_MARGIN_MS = 2000;

// The name of each kind's action, as the failure note and toasts say it.
export const ACTIONS = Object.freeze({ play: "Play", pause: "Pause", next: "Next", prev: "Previous" });

export const TRANSPORT_COPY = Object.freeze({
  sending: "Sending…",
  accepted: "Sent — waiting for Spotify…",
  stillWaiting: "Still waiting for Spotify…",
  unconfirmed: "Spotify didn't confirm it.",
  noAnswer: "PicoLoco didn't answer.",
  playing: "Playing",
  paused: "Paused",
});

// The keys a status lets through, before the device is checked.
const ALL_KEYS = Object.freeze({ prev: true, playPause: true, next: true });
const PLAY_ONLY = Object.freeze({ prev: false, playPause: true, next: false });
const NO_KEYS = Object.freeze({ prev: false, playPause: false, next: false });
// The statuses in which next and prev can show their change.
const SETTLED = new Set(["playing", "paused", "idle"]);
const FORM_TAGS = new Set(["INPUT", "TEXTAREA", "SELECT"]);

export function commandUrl(kind) {
  return `/api/${kind}`;
}

// Which keys are enabled for `snapshot`, the last v1 snapshot or null: all
// three while playing or paused and only Play/Pause while idle, each only
// with an active device that is not restricted; none otherwise.
export function eligibility(snapshot) {
  const device = activeDevice(snapshot);
  if (device === null || device.restricted === true) {
    return NO_KEYS;
  }
  switch (snapshot.status) {
    case "playing":
    case "paused":
      return ALL_KEYS;
    case "idle":
      return PLAY_ONLY;
    default:
      return NO_KEYS;
  }
}

// What Play/Pause sends: the opposite of a play or pause that is still
// waiting to be confirmed, else pause while playing and play otherwise.
// Spotify shows a pause seconds after it acts on it, so in that window a
// second press must not send the same command again: Spotify refuses to
// pause a paused player.
export function playPauseKind(snapshot, pendingKind = null) {
  if (pendingKind === "pause") {
    return "play";
  }
  if (pendingKind === "play") {
    return "pause";
  }
  return snapshot?.status === "playing" ? "pause" : "play";
}

// Play/Pause's icon, label and title, from the confirmed status alone.
export function playPauseFace(snapshot) {
  return snapshot?.status === "playing"
    ? { playing: true, label: "Pause", title: "Pause (Space)" }
    : { playing: false, label: "Play", title: "Play (Space)" };
}

// Tells tracks apart, since the snapshot has no track ID; "" without one.
export function trackKey(track) {
  return track ? [track.title, track.artist, track.duration_ms, track.cover_url].join("\u0000") : "";
}

// What a press compares later snapshots with: the track, and where it had
// got to `sinceResponseMs` after `snapshot` arrived.
export function baselineOf(snapshot, sinceResponseMs) {
  return { trackKey: trackKey(snapshot?.track ?? null), progressMs: elapsedMs(snapshot, sinceResponseMs) };
}

// True when `snapshot` shows the change `pending` asked for. Next and prev
// show a different track, or the same one restarted, since Spotify may
// restart the track on Previous: its estimated position more than
// RESTART_MARGIN_MS before the baseline. Both sides are estimates, so a
// snapshot whose model predates the press never reads as a jump back.
export function showsChange(snapshot, pending) {
  const status = snapshot?.status;
  switch (pending.kind) {
    case "play":
      return status === "playing";
    case "pause":
      return status === "paused" || status === "idle";
    default:
      return (
        SETTLED.has(status) &&
        (trackKey(snapshot.track ?? null) !== pending.baseline.trackKey ||
          (Number.isFinite(snapshot.progress_ms) &&
            elapsedMs(snapshot, 0) < pending.baseline.progressMs - RESTART_MARGIN_MS))
      );
  }
}

function messageOf(error) {
  return typeof error?.message === "string" && error.message !== "" ? error.message : null;
}

// The kinds whose refusal can still leave the state they asked for: Spotify
// refuses to pause a paused player and to resume a playing one.
const SETTLED_BY_STATE = new Set(["play", "pause"]);

// What `snapshot` means for `pending`, a command the Pico accepted with
// `pending.id`, checked in this order: "confirmed" when it is done and the
// change shows; for a play or pause that Spotify refused, "confirmed" when the
// state it asked for shows anyway, else "rejected", with the command's message,
// which waits for that state until the deadline; "failed", with the command's
// message; "superseded" when a newer command took its class; else "waiting".
export function outcomeOf(snapshot, pending) {
  const command = snapshot?.commands?.transport;
  if (pending.id === null || !Number.isInteger(command?.id)) {
    return { kind: "waiting" };
  }
  if (command.id === pending.id && command.state === "done" && showsChange(snapshot, pending)) {
    return { kind: "confirmed" };
  }
  if (command.id === pending.id && command.state === "failed") {
    const message = messageOf(command.error) ?? TRANSPORT_COPY.unconfirmed;
    if (SETTLED_BY_STATE.has(pending.kind) && command.error?.code === "UPSTREAM_REJECTED") {
      return showsChange(snapshot, pending) ? { kind: "confirmed" } : { kind: "rejected", message };
    }
    return { kind: "failed", message };
  }
  if (command.id > pending.id) {
    return { kind: "superseded" };
  }
  return { kind: "waiting" };
}

export function failureText(kind, message) {
  return `${ACTIONS[kind]} didn't go through — ${message}`;
}

// The toast for a confirmed command; next and prev name the track they
// reached, when there is one.
export function confirmedText(kind, snapshot) {
  switch (kind) {
    case "play":
      return TRANSPORT_COPY.playing;
    case "pause":
      return TRANSPORT_COPY.paused;
    default: {
      const title = snapshot?.track?.title;
      return typeof title === "string" && title !== "" ? `${ACTIONS[kind]}: ${title}` : ACTIONS[kind];
    }
  }
}

// What the toast announces for a track changed elsewhere: "Now playing
// <title> by <artist>", or "Now playing <title>" without an artist, when
// `next`, playing or paused, has a track with a title whose trackKey()
// differs from that of `previous`, the snapshot before it in this mode,
// which may have had no track. Null otherwise, and when `previous` is null,
// as for a mode's first snapshot.
export function nowPlayingText(previous, next) {
  const status = next?.status;
  const track = next?.track ?? null;
  const title = track?.title;
  if (previous === null || (status !== "playing" && status !== "paused") || typeof title !== "string" || title === "") {
    return null;
  }
  if (trackKey(track) === trackKey(previous.track ?? null)) {
    return null;
  }
  const artist = typeof track.artist === "string" ? track.artist : "";
  return artist === "" ? `Now playing ${title}` : `Now playing ${title} by ${artist}`;
}

// The Latin letter a keydown types, lower-cased: its key when that is a–z,
// else, when it types a letter of another script, as on a Greek or Cyrillic
// layout, the letter of the physical key its code names; otherwise "".
function letterOf(event) {
  const key = typeof event.key === "string" ? event.key : "";
  if (/^[a-z]$/i.test(key)) {
    return key.toLowerCase();
  }
  const code = typeof event.code === "string" ? event.code : "";
  return /^\p{L}$/u.test(key) && /^Key[A-Z]$/.test(code) ? code.slice(3).toLowerCase() : "";
}

// The shortcut a keydown means, or null: Space is Play/Pause, ArrowLeft
// Previous, ArrowRight Next, m or M "mute", and t or T "theme", or the M and
// T keys on a layout of another script. Ignored with Ctrl, Meta or Alt, on
// auto-repeat, and while typing in a form field or editable element; Space
// also while a button has focus, since that button's own click handles it,
// and the arrows while an element with role="slider" has focus, since the
// focused fader owns them, unless it is aria-disabled="true": a fader that
// can't be used leaves them to Previous and Next. M and T still work while a
// button or the fader has focus.
export function shortcutFor(event, focused) {
  if (event.ctrlKey || event.metaKey || event.altKey || event.repeat) {
    return null;
  }
  const tag = typeof focused?.tagName === "string" ? focused.tagName.toUpperCase() : "";
  if (FORM_TAGS.has(tag) || focused?.isContentEditable === true) {
    return null;
  }
  if (event.code === "Space" || event.key === " ") {
    return tag === "BUTTON" ? null : "playPause";
  }
  const slider = focused?.getAttribute?.("role") === "slider" && focused.getAttribute("aria-disabled") !== "true";
  if (event.key === "ArrowLeft") {
    return slider ? null : "prev";
  }
  if (event.key === "ArrowRight") {
    return slider ? null : "next";
  }
  const letter = letterOf(event);
  if (letter === "m") {
    return "mute";
  }
  if (letter === "t") {
    return "theme";
  }
  return null;
}

// Posts one command to `url`: { id } for a 202 with v:1 and an integer
// command_id; otherwise { message }, the error envelope's message, or
// "PicoLoco didn't answer." for anything else, including a failed request
// or none within 5 s. `env` supplies fetch and the timers.
export async function postCommand(env, url) {
  const controller = new AbortController();
  const timer = env.setTimeout(() => controller.abort(), COMMAND_TIMEOUT_MS);
  try {
    const response = await env.fetch(url, {
      method: "POST",
      cache: "no-store",
      headers: { "X-PicoLoco-Request": "1" },
      signal: controller.signal,
    });
    const body = await response.json().catch(() => null);
    if (body?.v !== 1) {
      return { message: TRANSPORT_COPY.noAnswer };
    }
    if (response.status === 202 && Number.isInteger(body.command_id)) {
      return { id: body.command_id };
    }
    return { message: messageOf(body.error) ?? TRANSPORT_COPY.noAnswer };
  } catch {
    return { message: TRANSPORT_COPY.noAnswer };
  } finally {
    env.clearTimeout(timer);
  }
}

// Sends one transport command of `kind`, as postCommand() answers.
export function sendCommand(env, kind) {
  return postCommand(env, commandUrl(kind));
}
