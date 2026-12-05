// Local progress between polls (AD-5, UX-DR12): the snapshot's progress plus,
// while playing, its age and the time since it arrived, never past the
// duration.

const MS_PER_SECOND = 1000;
const SECONDS_PER_MINUTE = 60;

function nonNegative(value) {
  return Number.isFinite(value) && value > 0 ? value : 0;
}

// min(duration, progress + (playing ? age + time since the response : 0)),
// or 0 without a track.
export function elapsedMs(snapshot, sinceResponseMs) {
  const track = snapshot?.track;
  if (!track) {
    return 0;
  }
  const advance =
    snapshot.status === "playing" ? nonNegative(snapshot.age_ms) + nonNegative(sinceResponseMs) : 0;
  return Math.min(nonNegative(track.duration_ms), nonNegative(snapshot.progress_ms) + advance);
}

function minutesAndSeconds(ms) {
  const totalSeconds = Math.floor(nonNegative(ms) / MS_PER_SECOND);
  return [Math.floor(totalSeconds / SECONDS_PER_MINUTE), totalSeconds % SECONDS_PER_MINUTE];
}

// "MM:SS", as the time row shows it.
export function formatClock(ms) {
  const [minutes, seconds] = minutesAndSeconds(ms);
  return `${String(minutes).padStart(2, "0")}:${String(seconds).padStart(2, "0")}`;
}

// "M:SS", as a screen reader reads it.
export function spokenClock(ms) {
  const [minutes, seconds] = minutesAndSeconds(ms);
  return `${minutes}:${String(seconds).padStart(2, "0")}`;
}

// Everything the progress card shows, `sinceResponseMs` after the snapshot
// arrived.
export function progressView(snapshot, sinceResponseMs) {
  const durationMs = snapshot?.track ? nonNegative(snapshot.track.duration_ms) : 0;
  const elapsed = elapsedMs(snapshot, sinceResponseMs);
  return {
    elapsedMs: elapsed,
    durationMs,
    elapsedText: formatClock(elapsed),
    totalText: formatClock(durationMs),
    percent: durationMs > 0 ? (elapsed / durationMs) * 100 : 0,
    valueText: `${spokenClock(elapsed)} of ${spokenClock(durationMs)}`,
  };
}
