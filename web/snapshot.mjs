// What the Now Playing stage and its status LED show for a v1 /api/state
// snapshot (AD-5, EXPERIENCE.md state patterns), and what the toast
// announces as the stage begins to show a failure. Pure, so the copy and
// status rules can be tested without a browser.

export const COPY = Object.freeze({
  nowPlaying: "Now Playing",
  paused: "Paused",
  noActiveDevice: "No Active Device",
  connecting: Object.freeze({ title: "Connecting…", artist: "picoloco.local" }),
  idle: Object.freeze({ title: "Spotify Idle", artist: "Pick a speaker below to start." }),
  noSpeaker: Object.freeze({ title: "Spotify Idle", artist: "No speaker is active — pick one below." }),
  reauthorize: Object.freeze({
    title: "Spotify needs re-authorizing",
    artist: "George has to update the Pico.",
  }),
  spotifyUnavailable: Object.freeze({ title: "Spotify isn't responding", artist: "Retrying…" }),
  unreachable: Object.freeze({ title: "Can't reach picoloco", artist: "Check the Wi-Fi. Retrying…" }),
  noTrack: Object.freeze({ title: "—", artist: "" }),
});

// The statuses whose artist line names a restricted active device.
const NAMES_RESTRICTED = new Set(["idle", "playing", "paused", "rate_limited"]);

// The statuses whose status LED is off.
const LED_OFF = new Set(["idle", "no_active_device"]);

// `snapshot` is the last v1 snapshot, or null before the first response, and
// `unreachable` is true while the last read gave none. Only `playing` puts
// the vinyl out; every other status, and an unreachable Pico, shows as
// paused. `error` is true when the artist line says something failed, which
// shows it in red. `led` is the color of the status LED before the stage's
// label, from the same lines, so the stage's text always says what it shows:
// red with a failure, green while playing, off while idle or with no active
// device, and peach for everything else.
export function viewOf(snapshot, unreachable = false) {
  const playing = !unreachable && snapshot?.status === "playing";
  const track = snapshot?.track ?? null;
  const lines = unreachable ? failing(COPY.unreachable) : linesFor(snapshot, track);
  return {
    playing,
    label: playing ? COPY.nowPlaying : COPY.paused,
    title: lines.title,
    artist: lines.artist,
    error: lines.error,
    led: ledOf(lines.error, playing, snapshot?.status),
    device: activeDeviceName(snapshot) ?? COPY.noActiveDevice,
    track,
  };
}

function ledOf(error, playing, status) {
  if (error) {
    return "red";
  }
  if (playing) {
    return "green";
  }
  return LED_OFF.has(status) ? "off" : "peach";
}

function failing(lines) {
  return { title: lines.title, artist: lines.artist, error: true };
}

function linesFor(snapshot, track) {
  const status = snapshot?.status;
  switch (status) {
    case undefined:
    case "starting":
      return { ...COPY.connecting, error: false };
    case "auth_expired":
    case "unprovisioned":
      return failing(COPY.reauthorize);
    case "offline":
    case "spotify_unavailable":
      return failing(COPY.spotifyUnavailable);
    case "no_active_device":
      return { ...COPY.noSpeaker, error: false };
    default:
      break;
  }
  let lines = COPY.noTrack;
  if (status === "idle") {
    lines = COPY.idle;
  } else if (track) {
    lines = { title: track.title, artist: track.artist };
  }
  const active = activeDevice(snapshot);
  if (NAMES_RESTRICTED.has(status) && active?.restricted === true) {
    return { title: lines.title, artist: restrictedText(nameOf(active)), error: false };
  }
  return { title: lines.title, artist: lines.artist, error: false };
}

function nameOf(device) {
  return typeof device?.name === "string" ? device.name : "";
}

function activeDeviceName(snapshot) {
  const name = nameOf(activeDevice(snapshot));
  return name !== "" ? name : null;
}

// The first device with active:true, or null.
export function activeDevice(snapshot) {
  const devices = Array.isArray(snapshot?.devices) ? snapshot.devices : [];
  return devices.find((device) => device?.active === true) ?? null;
}

// What a restricted device's artist line and a tap on its card say.
export function restrictedText(name) {
  return `${name} can't be controlled from here.`;
}

// What the toast announces as the stage begins to show a failure, from
// `before`, the view the stage showed, to `after`, the one it shows now,
// both viewOf() results: "<title>. <artist>" when `after` shows failure
// lines that `before` did not, else null. So the same lines are announced
// once, however many reads repeat them, and a failure that turns into
// another is announced again.
export function blockingText(before, after) {
  if (!after.error || (before.error && before.title === after.title && before.artist === after.artist)) {
    return null;
  }
  return `${after.title}. ${after.artist}`;
}
