// The Volume card's rules (AD-4, AD-5, EXPERIENCE.md volume fader and mute):
// when the level can be set, what the fader, its keys and the mute key make
// of it, how a snapshot settles a change, and the copy for each outcome. The
// Pico keeps no mute state, so muted is level 0. Pure, so the rules can be
// tested without a browser.

import { activeDevice } from "./snapshot.mjs";
import { TRANSPORT_COPY } from "./transport.mjs";

export const VOLUME_COPY = Object.freeze({
  unavailable: "—",
  // The slider's value text while volume is unavailable.
  notAvailable: "Not available",
  muted: "Muted",
  helper: "Volume not available on this device.",
  level: (percent) => `Volume ${percent}%`,
  // The name of each change's action, as its failure toast says it.
  actions: Object.freeze({ volume: "Volume change", mute: "Mute", unmute: "Unmute" }),
});

// What one fader key moves the level by.
export const VOLUME_STEP = 5;
// A drag or a fader key sends this long after the last movement or key.
export const SEND_DEBOUNCE_MS = 120;
// Unmuting goes here when no earlier level is known.
export const UNMUTE_DEFAULT = 50;

const MAX_LEVEL = 100;
// The statuses in which a level can be set.
const SETTABLE = new Set(["playing", "paused", "idle"]);

function messageOf(error) {
  return typeof error?.message === "string" && error.message !== "" ? error.message : null;
}

function clamp(level) {
  return Math.min(MAX_LEVEL, Math.max(0, level));
}

export function volumeUrl(percent) {
  return `/api/volume?percent=${percent}`;
}

// The level of `snapshot`, the last v1 snapshot or null, while volume is
// available: the status is playing, paused or idle, the active device
// exists and is not restricted, volume.supported is true and volume.percent
// is an integer from 0 to 100. Otherwise null.
export function availableLevel(snapshot) {
  const device = activeDevice(snapshot);
  const volume = snapshot?.volume;
  const percent = volume?.percent;
  if (
    !SETTABLE.has(snapshot?.status) ||
    device === null ||
    device.restricted === true ||
    volume?.supported !== true ||
    !Number.isInteger(percent) ||
    percent < 0 ||
    percent > MAX_LEVEL
  ) {
    return null;
  }
  return percent;
}

// The level at `clientX` across the fader whose box is `rect`, rounded and
// clamped to 0–100.
export function levelAt(clientX, rect) {
  const ratio = (clientX - rect.left) / rect.width;
  return Number.isFinite(ratio) ? clamp(Math.round(ratio * MAX_LEVEL)) : 0;
}

// The level a key on the focused fader gives from `level`, or null for any
// other key and while Ctrl, Cmd or Alt is held: ArrowLeft and ArrowDown step
// down, ArrowRight and ArrowUp step up, Home is 0 and End 100.
export function keyLevel(event, level) {
  if (event.ctrlKey || event.metaKey || event.altKey) {
    return null;
  }
  switch (event.key) {
    case "ArrowLeft":
    case "ArrowDown":
      return clamp(level - VOLUME_STEP);
    case "ArrowRight":
    case "ArrowUp":
      return clamp(level + VOLUME_STEP);
    case "Home":
      return 0;
    case "End":
      return MAX_LEVEL;
    default:
      return null;
  }
}

// The readout for `level`, or for null while volume is unavailable.
export function readoutText(level) {
  if (level === null) {
    return VOLUME_COPY.unavailable;
  }
  return level === 0 ? VOLUME_COPY.muted : `${level}%`;
}

// The slider's aria-valuetext for `level`, or for null while volume is
// unavailable, so a screen reader never hears a number then.
export function valueText(level) {
  if (level === null) {
    return VOLUME_COPY.notAvailable;
  }
  return level === 0 ? VOLUME_COPY.muted : `${level} percent`;
}

// Where the mute key takes `level`: a level above 0 to 0, and 0 back to
// `remembered`, the last level above 0, else UNMUTE_DEFAULT.
export function muteTarget(level, remembered) {
  if (level !== 0) {
    return 0;
  }
  return Number.isInteger(remembered) && remembered > 0 && remembered <= MAX_LEVEL ? remembered : UNMUTE_DEFAULT;
}

// What `snapshot` means for `change`, whose latest send of `change.level`
// the Pico accepted as command `change.id`, checked in this order:
// "confirmed", with the snapshot's level, when the command is done and the
// snapshot has a level, as availableLevel() reads it, that is the level sent
// or differs from `change.baseline`; "failed", with the command's message;
// "superseded" when a newer volume command took its class; else "waiting".
export function volumeOutcomeOf(snapshot, change) {
  const command = snapshot?.commands?.volume;
  if (change.id === null || !Number.isInteger(command?.id)) {
    return { kind: "waiting" };
  }
  if (command.id === change.id && command.state === "done") {
    const level = availableLevel(snapshot);
    if (level !== null && (level === change.level || level !== change.baseline)) {
      return { kind: "confirmed", level };
    }
  }
  if (command.id === change.id && command.state === "failed") {
    return { kind: "failed", message: messageOf(command.error) ?? TRANSPORT_COPY.noAnswer };
  }
  if (command.id > change.id) {
    return { kind: "superseded" };
  }
  return { kind: "waiting" };
}

// The red toast for a change of `action` that didn't go through.
export function volumeFailedText(action, message) {
  return `${VOLUME_COPY.actions[action]} didn't go through — ${message}`;
}

// The green toast for a confirmed mute or unmute.
export function volumeConfirmedText(level) {
  return level === 0 ? VOLUME_COPY.muted : VOLUME_COPY.level(level);
}
