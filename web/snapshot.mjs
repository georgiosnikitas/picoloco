// What the Now Playing stage shows for a v1 /api/state snapshot (AD-5,
// EXPERIENCE.md state patterns). Pure, so the copy and status rules can be
// tested without a browser.

export const COPY = Object.freeze({
  nowPlaying: "Now Playing",
  paused: "Paused",
  noActiveDevice: "No Active Device",
  connecting: Object.freeze({ title: "Connecting…", artist: "picoloco.local" }),
  idle: Object.freeze({ title: "Spotify Idle", artist: "Pick a speaker below to start." }),
  reauthorize: Object.freeze({
    title: "Spotify needs re-authorizing",
    artist: "George has to update the Pico.",
  }),
  noTrack: Object.freeze({ title: "—", artist: "" }),
});

// `snapshot` is the last v1 snapshot, or null before the first response.
// Only `playing` puts the vinyl out; every other status shows as paused.
export function viewOf(snapshot) {
  const playing = snapshot?.status === "playing";
  const track = snapshot?.track ?? null;
  const lines = linesFor(snapshot, track);
  return {
    playing,
    label: playing ? COPY.nowPlaying : COPY.paused,
    title: lines.title,
    artist: lines.artist,
    device: activeDeviceName(snapshot) ?? COPY.noActiveDevice,
    track,
  };
}

function linesFor(snapshot, track) {
  switch (snapshot?.status) {
    case undefined:
    case "starting":
      return COPY.connecting;
    case "auth_expired":
    case "unprovisioned":
      return COPY.reauthorize;
    case "idle":
      return COPY.idle;
    default:
      return track ? { title: track.title, artist: track.artist } : COPY.noTrack;
  }
}

function activeDeviceName(snapshot) {
  const active = activeDevice(snapshot);
  return typeof active?.name === "string" && active.name !== "" ? active.name : null;
}

// The first device with active:true, or null.
export function activeDevice(snapshot) {
  const devices = Array.isArray(snapshot?.devices) ? snapshot.devices : [];
  return devices.find((device) => device?.active === true) ?? null;
}
