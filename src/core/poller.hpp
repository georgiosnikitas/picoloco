#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>

#include "core/backoff.hpp"
#include "core/devices_reply.hpp"
#include "core/playback_model.hpp"
#include "core/player_reply.hpp"
#include "core/status.hpp"

namespace picoloco::core {

// Decides when to poll Spotify and is the only writer of the PlaybackModel
// (AD-3). There are two polls. The playback poll is due 2.5 s after the
// previous one settles, and the device poll 10 s after its previous one; both
// are due as soon as a command reaches Spotify or a browser asks for a Sync.
// Neither is due while one of its kind is in flight, before a pending
// Retry-After wait ends, or unless a browser has read the state in the last
// 60 s, and neither once the status is unprovisioned or auth_expired; a Sync
// is not a read. A failure waits at least its own Backoff delay, and a rate
// limit of either kind holds both polls for its Retry-After. The status
// stays the boot status until the first successful playback poll, then
// follows the playback replies; unprovisioned and auth_expired are
// permanent. The device list merges both polls: the device poll lists the
// devices, and only the playback poll says which one is active.
class Poller {
 public:
  static constexpr std::uint64_t kPollDelayMs = 2500;
  static constexpr std::uint64_t kDevicesDelayMs = 10000;
  static constexpr std::uint64_t kReaderWindowMs = 60000;
  // The range a Retry-After wait is clamped to, in seconds.
  static constexpr std::uint32_t kMinRetryAfterS = 1;
  static constexpr std::uint32_t kMaxRetryAfterS = 86400;

  // Which poll to send next.
  enum class Due : std::uint8_t { kNone, kDevices, kPlayback };

  // Polling starts paused: nothing is due before the first state_read().
  Poller(PlaybackModel& model, Status boot_status);
  Poller(const Poller&) = delete;
  Poller& operator=(const Poller&) = delete;

  // A browser read the state at `now_ms`. It never sends anything itself; it
  // keeps polling going for the next 60 s.
  void state_read(std::uint64_t now_ms);

  // True when a playback poll should be sent at `now_ms`.
  [[nodiscard]] bool poll_due(std::uint64_t now_ms) const;

  // True when a device poll should be sent at `now_ms`.
  [[nodiscard]] bool devices_due(std::uint64_t now_ms) const;

  // The poll to send at `now_ms`: the device poll when it is due, else the
  // playback poll when it is due, else none.
  [[nodiscard]] Due next_due(std::uint64_t now_ms) const;

  // A command reached Spotify at `now_ms`, or a browser asked for a Sync
  // (AD-3): both polls are due now, but never before a pending Retry-After
  // wait ends. A poll in flight absorbs it for its kind, since its settling
  // schedules the next one. The reader window and the blocked statuses still
  // apply, and it is not a read itself.
  void poll_now(std::uint64_t now_ms);

  // A playback poll went out at `now_ms`; it is in flight until it settles
  // through poll_finished() or poll_failed(). The next one counts from the
  // settling.
  void poll_sent(std::uint64_t now_ms);

  // The playback poll settled at `now_ms` with `reply`. kPlayback and
  // kNoPlayback update the model and reset its Backoff; kRateLimited waits
  // the clamped Retry-After, holds the device poll for it too, and leaves the
  // Backoff alone; kFailed is poll_failed(). `random` supplies the Backoff
  // jitter.
  void poll_finished(const PlayerReply& reply, std::uint64_t now_ms, std::uint32_t random);

  // The playback poll settled at `now_ms` without a usable reply, or could
  // not be sent: the model is unchanged and the next one waits at least a
  // Backoff delay drawn with `random`.
  void poll_failed(std::uint64_t now_ms, std::uint32_t random);

  // A device poll went out at `now_ms`; it is in flight until it settles
  // through devices_finished() or devices_failed().
  void devices_sent(std::uint64_t now_ms);

  // The device poll settled at `now_ms` with `reply`. kDevices replaces the
  // listed devices and resets its own Backoff; kRateLimited waits at least
  // 10 s and the clamped Retry-After, holds the playback poll for it too, and
  // leaves the Backoff alone; kFailed is devices_failed(). Nothing but the
  // device list ever changes.
  void devices_finished(const DevicesReply& reply, std::uint64_t now_ms, std::uint32_t random);

  // The device poll settled at `now_ms` without a usable reply, or could not
  // be sent: the list is unchanged and the next one waits at least 10 s and
  // its own Backoff delay drawn with `random`.
  void devices_failed(std::uint64_t now_ms, std::uint32_t random);

  // Spotify revoked the authorization: the status becomes auth_expired for
  // the rest of the boot, and the track, devices, volume and progress clear.
  void authorization_expired();

  // Whether a playback poll is in flight.
  bool in_flight() const { return in_flight_; }

  // Whether a device poll is in flight.
  bool devices_in_flight() const { return devices_in_flight_; }

  // The wait, in seconds, that the last kRateLimited reply of either kind
  // applied.
  std::uint32_t retry_after_s() const { return retry_after_s_; }

  // The model it writes, for code that may only read it.
  const PlaybackModel& model() const { return model_; }

 private:
  using Device = PlaybackModel::Device;

  bool blocked() const;
  // True while a browser has read the state in the last 60 s.
  bool reading(std::uint64_t now_ms) const;
  void settle(std::uint64_t now_ms, std::uint64_t wait_ms);
  void settle_devices(std::uint64_t now_ms, std::uint64_t wait_ms);
  // Starts the shared Retry-After wait; returns it in milliseconds.
  std::uint64_t rate_limit(std::uint32_t retry_after_s, std::uint64_t now_ms);
  void apply(const PlayerReply& reply);
  // Stores one view of playback in place; seq goes up when anything changed.
  void store(Status status, const PlaybackModel::Track* track, std::uint32_t progress_ms,
             const Device* device, std::optional<std::uint8_t> volume_percent);
  // Keeps the device poll's list, every entry inactive.
  void store_discovered(const DevicesReply& reply);
  bool discovered_lists(std::string_view id) const;
  // Rebuilds the model's device list in place from the two polls' parts.
  // True when it changed.
  bool merge_devices();

  PlaybackModel& model_;
  Backoff backoff_;
  Backoff devices_backoff_;
  std::uint64_t next_poll_ms_ = 0;
  std::uint64_t next_devices_ms_ = 0;
  // When the last Retry-After wait ends.
  std::uint64_t retry_until_ms_ = 0;
  std::uint64_t last_read_ms_ = 0;
  std::uint32_t retry_after_s_ = 0;
  bool has_reader_ = false;
  bool in_flight_ = false;
  bool devices_in_flight_ = false;
  // The last usable device poll's devices, every one inactive.
  std::array<Device, PlaybackModel::kMaxDevices> discovered_{};
  std::size_t discovered_count_ = 0;
  // The device the last playback poll reported; none after a 204, or before
  // the first playback poll.
  std::optional<Device> player_device_;
};

}  // namespace picoloco::core
