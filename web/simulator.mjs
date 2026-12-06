// Simulator mode's fake Pico (EXPERIENCE.md, Simulator): version 1 of the
// console API, answered at once in the page from the mockup's demo tracks and
// devices, so the console's own rules run unchanged against it and nothing
// reaches the network. Each command applies at once and is recorded done; the
// requests the Pico refuses before looking at playback are refused with its
// envelopes.

export const SIM_TRACKS = Object.freeze(
  [
    { title: "Pneuma", artist: "Tool", duration_ms: 713000 },
    { title: "No One Knows", artist: "Queens of the Stone Age", duration_ms: 278000 },
    { title: "Everything In Its Right Place", artist: "Radiohead", duration_ms: 251000 },
    { title: "Hysteria", artist: "Muse", duration_ms: 227000 },
  ].map((track) => Object.freeze(track)),
);

export const SIM_DEVICES = Object.freeze(
  [
    { id: "dev_macbook_m4", name: "MacBook Pro M4", type: "Computer" },
    { id: "dev_sonos_lr", name: "Living Room Sonos", type: "Speaker" },
    { id: "dev_iphone_15", name: "iPhone 15", type: "Smartphone" },
    { id: "dev_desk_audio", name: "Desk Audio", type: "Speaker" },
    { id: "dev_lounge_tv", name: "Lounge TV", type: "TV" },
    { id: "dev_kitchen_spk", name: "Kitchen Speaker", type: "CastAudio" },
  ].map((device) => Object.freeze(device)),
);

// Where the demo starts: the first track this far in, playing on the first
// device at this level.
const START_PROGRESS_MS = 168000;
const START_VOLUME = 74;
// Previous restarts a track it is more than this far into.
const RESTART_AFTER_MS = 5000;
const MAX_LEVEL = 100;
const LEVEL_TEXT = /^\d{1,3}$/;

const BAD_REQUEST = Object.freeze({ code: "BAD_REQUEST", message: "PicoLoco didn't understand the request." });
const NO_ACTIVE_DEVICE = Object.freeze({ code: "NO_ACTIVE_DEVICE", message: "Spotify has no active device." });

function reply(status, body) {
  return { status, json: () => Promise.resolve(body) };
}

function refuse(status, error) {
  return reply(status, { v: 1, error: { ...error } });
}

// As the Pico's packed files answer a path they don't have: a 404 that isn't
// JSON.
function notFound() {
  return { status: 404, json: () => Promise.reject(new SyntaxError("Not JSON")) };
}

// A fake Pico whose clock is `now()`, in milliseconds: { fetch(url, options) }
// answers as the Pico's v1 API would, with { status, json() }.
export function createSimulator(now) {
  let trackIndex = 0;
  let positionMs = START_PROGRESS_MS;
  let playing = true;
  let deviceIndex = 0;
  let volume = START_VOLUME;
  let seq = 1;
  let lastId = 0;
  let since = now();
  // The latest command of each class.
  const commands = { transport: null, volume: null, device: null };

  // Brings the position up to now(); while playing, a track that ends gives
  // way to the next, wrapping round.
  function advance() {
    const at = now();
    if (playing) {
      positionMs += Math.max(0, at - since);
      while (positionMs >= SIM_TRACKS[trackIndex].duration_ms) {
        positionMs -= SIM_TRACKS[trackIndex].duration_ms;
        trackIndex = (trackIndex + 1) % SIM_TRACKS.length;
        seq += 1;
      }
    }
    since = at;
  }

  function startTrack(index) {
    trackIndex = (index + SIM_TRACKS.length) % SIM_TRACKS.length;
    positionMs = 0;
    playing = true;
  }

  // Records a command of `kind` in its class as done, and accepts it.
  function record(commandClass, kind) {
    lastId += 1;
    commands[commandClass] = { id: lastId, kind, state: "done", error: null };
    seq += 1;
    return reply(202, { v: 1, command_id: lastId });
  }

  function state() {
    const track = SIM_TRACKS[trackIndex];
    const copy = (command) => (command === null ? null : { ...command });
    return {
      v: 1,
      status: playing ? "playing" : "paused",
      seq,
      age_ms: 0,
      retry_after_s: 0,
      track: { title: track.title, artist: track.artist, cover_url: "", duration_ms: track.duration_ms },
      progress_ms: Math.floor(positionMs),
      active_device_id: SIM_DEVICES[deviceIndex].id,
      volume: { supported: true, percent: volume },
      devices: SIM_DEVICES.map((device, i) => ({
        id: device.id,
        name: device.name,
        type: device.type,
        active: i === deviceIndex,
        restricted: false,
        supports_volume: true,
      })),
      commands: { transport: copy(commands.transport), volume: copy(commands.volume), device: copy(commands.device) },
    };
  }

  function setVolume(params) {
    const text = params.get("percent") ?? "";
    if (!LEVEL_TEXT.test(text) || Number(text) > MAX_LEVEL) {
      return refuse(400, BAD_REQUEST);
    }
    volume = Number(text);
    return record("volume", "volume");
  }

  function transfer(params) {
    const id = params.get("id") ?? "";
    if (id === "") {
      return refuse(400, BAD_REQUEST);
    }
    const index = SIM_DEVICES.findIndex((device) => device.id === id);
    if (index < 0) {
      return refuse(404, NO_ACTIVE_DEVICE);
    }
    deviceIndex = index;
    playing = true;
    return record("device", "device");
  }

  function post(path, params) {
    switch (path) {
      case "/api/play":
        playing = true;
        return record("transport", "play");
      case "/api/pause":
        playing = false;
        return record("transport", "pause");
      case "/api/next":
        startTrack(trackIndex + 1);
        return record("transport", "next");
      case "/api/prev":
        startTrack(positionMs > RESTART_AFTER_MS ? trackIndex : trackIndex - 1);
        return record("transport", "prev");
      case "/api/volume":
        return setVolume(params);
      case "/api/device":
        return transfer(params);
      case "/api/sync":
        return reply(202, { v: 1 });
      default:
        return notFound();
    }
  }

  return {
    fetch(url, options = {}) {
      advance();
      const text = String(url);
      const at = text.indexOf("?");
      const path = at < 0 ? text : text.slice(0, at);
      const params = new URLSearchParams(at < 0 ? "" : text.slice(at + 1));
      const method = options.method ?? "GET";
      let answer = notFound();
      if (method === "GET" && path === "/api/state") {
        answer = reply(200, state());
      } else if (method === "POST") {
        answer = post(path, params);
      }
      return Promise.resolve(answer);
    },
  };
}
