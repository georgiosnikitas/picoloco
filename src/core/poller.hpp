#pragma once

#include <cstdint>
#include <optional>

#include "core/backoff.hpp"
#include "core/playback_model.hpp"
#include "core/player_reply.hpp"
#include "core/status.hpp"

namespace picoloco::core {

// Decides when to poll Spotify's playback state and is the only writer of the
// PlaybackModel (AD-3). A poll is due 2.5 s after the previous one settles,
// or as soon as a command reaches Spotify, never while one is in flight, only
// while a browser has read the state in the last 60 s, and never once the
// status is unprovisioned or auth_expired. A failure waits at least a
// Backoff delay and a rate limit its Retry-After. The status stays the boot
// status until the first success, then follows the replies; unprovisioned
// and auth_expired are permanent.
class Poller {
 public:
  static constexpr std::uint64_t kPollDelayMs = 2500;
  static constexpr std::uint64_t kReaderWindowMs = 60000;
  // The range a Retry-After wait is clamped to, in seconds.
  static constexpr std::uint32_t kMinRetryAfterS = 1;
  static constexpr std::uint32_t kMaxRetryAfterS = 86400;

  // Polling starts paused: nothing is due before the first state_read().
  Poller(PlaybackModel& model, Status boot_status);
  Poller(const Poller&) = delete;
  Poller& operator=(const Poller&) = delete;

  // A browser read the state at `now_ms`. It never sends anything itself; it
  // keeps polling going for the next 60 s.
  void state_read(std::uint64_t now_ms);

  // True when a poll should be sent at `now_ms`.
  [[nodiscard]] bool poll_due(std::uint64_t now_ms) const;

  // A command reached Spotify at `now_ms` (AD-3): the next poll is due now,
  // but never before a pending Retry-After wait ends. A poll in flight
  // absorbs it, since its settling schedules the next one. The reader window
  // and the blocked statuses still apply.
  void poll_now(std::uint64_t now_ms);

  // A poll went out at `now_ms`; it is in flight until it settles through
  // poll_finished() or poll_failed(). The next one counts from the settling.
  void poll_sent(std::uint64_t now_ms);

  // The poll settled at `now_ms` with `reply`. kPlayback and kNoPlayback
  // update the model and reset the Backoff; kRateLimited waits the clamped
  // Retry-After and leaves the Backoff alone; kFailed is poll_failed().
  // `random` supplies the Backoff jitter.
  void poll_finished(const PlayerReply& reply, std::uint64_t now_ms, std::uint32_t random);

  // The poll settled at `now_ms` without a usable reply, or could not be
  // sent: the model is unchanged and the next poll waits at least a Backoff
  // delay drawn with `random`.
  void poll_failed(std::uint64_t now_ms, std::uint32_t random);

  // Spotify revoked the authorization: the status becomes auth_expired for
  // the rest of the boot, and the track, devices, volume and progress clear.
  void authorization_expired();

  bool in_flight() const { return in_flight_; }

  // The wait, in seconds, that the last kRateLimited reply applied.
  std::uint32_t retry_after_s() const { return retry_after_s_; }

  // The model it writes, for code that may only read it.
  const PlaybackModel& model() const { return model_; }

 private:
  bool blocked() const;
  void settle(std::uint64_t now_ms, std::uint64_t wait_ms);
  void apply(const PlayerReply& reply);
  // Stores one view of playback in place; seq goes up when anything changed.
  void store(Status status, const PlaybackModel::Track* track, std::uint32_t progress_ms,
             const PlaybackModel::Device* device, std::optional<std::uint8_t> volume_percent);
  bool store_device(const PlaybackModel::Device* device);

  PlaybackModel& model_;
  Backoff backoff_;
  std::uint64_t next_poll_ms_ = 0;
  // When the last Retry-After wait ends.
  std::uint64_t retry_until_ms_ = 0;
  std::uint64_t last_read_ms_ = 0;
  std::uint32_t retry_after_s_ = 0;
  bool has_reader_ = false;
  bool in_flight_ = false;
};

}  // namespace picoloco::core
