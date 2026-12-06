// The Devices card's rules (AD-4, AD-5, EXPERIENCE.md device card): what the
// card shows for a snapshot, which cards can be tapped, how a snapshot
// settles a pending transfer, and the copy for each outcome. Pure, so the
// rules can be tested without a browser.

import { activeDevice } from "./snapshot.mjs";
import { TRANSPORT_COPY } from "./transport.mjs";

// The stage says the same of a restricted active device.
export { restrictedText } from "./snapshot.mjs";

export const DEVICE_COPY = Object.freeze({
  looking: "Looking for devices…",
  none: "No devices found — open Spotify on your phone, computer, or speaker.",
  restricted: "Restricted",
  connecting: "Connecting…",
  active: "Active",
});

const SVG_OPEN =
  '<svg width="15" height="15" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round">';

// Each type's icon, as constant markup from the mockup.
export const DEVICE_ICONS = Object.freeze({
  computer: `${SVG_OPEN}<rect x="2" y="3" width="20" height="14" rx="2"/><line x1="8" y1="21" x2="16" y2="21"/><line x1="12" y1="17" x2="12" y2="21"/></svg>`,
  phone: `${SVG_OPEN}<rect x="5" y="2" width="14" height="20" rx="2"/><line x1="12" y1="18" x2="12.01" y2="18"/></svg>`,
  tv: `${SVG_OPEN}<rect x="2" y="4" width="20" height="13" rx="2"/><polyline points="8 21 12 17 16 21"/></svg>`,
  avr: `${SVG_OPEN}<rect x="2" y="6" width="20" height="12" rx="2"/><circle cx="7" cy="12" r="2"/><line x1="13" y1="10" x2="19" y2="10"/><line x1="13" y1="14" x2="19" y2="14"/></svg>`,
  cast: `${SVG_OPEN}<path d="M2 16.1A5 5 0 0 1 5.9 20M2 12.05A9 9 0 0 1 9.95 20M2 8V6a2 2 0 0 1 2-2h16a2 2 0 0 1 2 2v12a2 2 0 0 1-2 2h-6"/><line x1="2" y1="20" x2="2.01" y2="20"/></svg>`,
  speaker: `${SVG_OPEN}<rect x="4" y="2" width="16" height="20" rx="2"/><circle cx="12" cy="14" r="4"/><line x1="12" y1="6" x2="12.01" y2="6"/></svg>`,
});

// A restricted card's glyph in place of its LED, from the key-states mockup.
export const LOCK_ICON =
  '<svg width="12" height="12" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2.2" stroke-linecap="round" stroke-linejoin="round"><rect x="3" y="11" width="18" height="11" rx="2"/><path d="M7 11V7a5 5 0 0 1 10 0v4"/></svg>';

// The statuses in which a device can be picked; a transfer needs no active
// device.
const SELECTABLE = new Set(["idle", "no_active_device", "paused", "playing", "spotify_unavailable"]);
// The statuses in which the Pico lists no devices because it may not ask
// Spotify for any.
const BLOCKED = new Set(["unprovisioned", "auth_expired"]);

function textOf(value) {
  return typeof value === "string" ? value : "";
}

function messageOf(error) {
  return typeof error?.message === "string" && error.message !== "" ? error.message : null;
}

// The DEVICE_ICONS key for a Spotify device `type`, in any case.
export function deviceIcon(type) {
  switch (textOf(type).toLowerCase()) {
    case "computer":
      return "computer";
    case "smartphone":
      return "phone";
    case "tv":
      return "tv";
    case "avr":
      return "avr";
    case "castaudio":
    case "castvideo":
      return "cast";
    default:
      return "speaker";
  }
}

export function deviceUrl(id) {
  return `/api/device?id=${encodeURIComponent(id)}`;
}

export function countText(n) {
  return `${n} available`;
}

// The snapshot's devices that are objects, in order; none without a
// snapshot.
export function devicesOf(snapshot) {
  const devices = Array.isArray(snapshot?.devices) ? snapshot.devices : [];
  return devices.filter((device) => device !== null && typeof device === "object");
}

export function deviceIdOf(device) {
  return textOf(device?.id);
}

// What the card shows for `snapshot`, the last v1 snapshot or null: before
// the first one and while starting, "loading" with an empty badge; while
// unprovisioned or auth_expired, "blocked", with no line and no badge, since
// opening Spotify somewhere would not help; with no devices, "empty"; else
// "cards". `text` is the state box's line, hidden when it is empty.
export function gridState(snapshot) {
  if (snapshot === null || snapshot?.status === "starting") {
    return { kind: "loading", text: DEVICE_COPY.looking, badge: "" };
  }
  if (BLOCKED.has(snapshot.status)) {
    return { kind: "blocked", text: "", badge: "" };
  }
  const count = devicesOf(snapshot).length;
  if (count === 0) {
    return { kind: "empty", text: DEVICE_COPY.none, badge: countText(0) };
  }
  return { kind: "cards", text: "", badge: countText(count) };
}

// Whether the status lets a device be picked.
export function canSelect(snapshot) {
  return SELECTABLE.has(snapshot?.status);
}

// Everything a card shows for `device` in `snapshot`, with
// `pendingDeviceId` the target of this console's pending transfer, or null.
// The meta line is the first that applies: Restricted, Connecting… for the
// pending target, Active, else the device's type.
export function cardView(device, snapshot, pendingDeviceId) {
  const id = deviceIdOf(device);
  const active = device.active === true;
  const restricted = device.restricted === true;
  const connecting = pendingDeviceId !== null && id !== "" && id === pendingDeviceId;
  let meta = textOf(device.type);
  if (restricted) {
    meta = DEVICE_COPY.restricted;
  } else if (connecting) {
    meta = DEVICE_COPY.connecting;
  } else if (active) {
    meta = DEVICE_COPY.active;
  }
  let led = "off";
  if (connecting) {
    led = "peach";
  } else if (active) {
    led = "green";
  }
  return {
    id,
    name: textOf(device.name),
    meta,
    icon: deviceIcon(device.type),
    led,
    pressed: active,
    restricted,
    busy: connecting,
    disabled: !canSelect(snapshot) || (!active && id === ""),
  };
}

// What `snapshot` means for `pending`, a transfer the Pico accepted as
// command `pending.id`, checked in this order: "confirmed", with the name
// the snapshot gives the target, when the command is done and the target is
// the active device; "failed", with the command's message; "superseded" when
// a newer device command took its class; else "waiting".
export function deviceOutcomeOf(snapshot, pending) {
  const command = snapshot?.commands?.device;
  if (pending.id === null || !Number.isInteger(command?.id)) {
    return { kind: "waiting" };
  }
  if (command.id === pending.id && command.state === "done") {
    const active = activeDevice(snapshot);
    if (active !== null && deviceIdOf(active) === pending.deviceId) {
      return { kind: "confirmed", name: textOf(active.name) };
    }
  }
  if (command.id === pending.id && command.state === "failed") {
    return { kind: "failed", message: messageOf(command.error) ?? TRANSPORT_COPY.unconfirmed };
  }
  if (command.id > pending.id) {
    return { kind: "superseded" };
  }
  return { kind: "waiting" };
}

export function switchingText(name) {
  return `Switching to ${name}…`;
}

export function playingOnText(name) {
  return `Playing on ${name}`;
}

export function switchFailedText(name, message) {
  return `Couldn't switch to ${name} — ${message}`;
}

export function unconfirmedText(name) {
  return `Couldn't switch to ${name}.`;
}
