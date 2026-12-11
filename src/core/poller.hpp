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
#include "core/retry_state.hpp"
#include "core/status.hpp"

namespace picoloco::core {

// Decides when to poll Spotify and is the only writer of the PlaybackModel
// (AD-3), its status included (AD-5).
//
// Polls: the playback poll is due 2.5 s after the previous one settles, and
// the device poll 10 s after its previous one; a command accepted by Spotify
// or a browser Sync can force either poll earlier, but never sooner than
// 2.5 s after that kind's previous send. Neither is due while
// one of its kind is in flight, while the shared rate-limit wait is pending,
// or unless a browser has read the state in the last 60 s, and neither once
// the status is unprovisioned or auth_expired; a Sync is not a read. A
// failure waits at least its own Backoff delay (AD-11). The device list
// merges both polls: the device poll lists the devices, and only the playback
// poll says which one is active.
//
// Status: the first that applies. unprovisioned or auth_expired, which last
// for the boot; rate_limited while the shared wait is pending; offline or
// spotify_unavailable, the outage of the last failed Spotify request since
// the last usable playback reply; else the boot status, starting, until the
// first usable playback reply, and from then on that reply's status. A reply
// whose device is missing or inactive is no_active_device. seq goes up
// whenever the status changes, and tick() republishes it once a wait ends.
//
// Rate limit: every 429 from Spotify, to any request, starts one shared wait,
// or extends a pending one that would end sooner. It waits the Retry-After,
// clamped to 1 s to a day, or without one the next delay of a rate-limit
// Backoff that every 429 advances and a usable playback reply resets. Nothing
// may go to Spotify until it ends.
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

  // How a Spotify request failed (AD-5): no internet path, or Spotify itself
  // failing.
  enum class Outage : std::uint8_t { kOffline, kSpotifyUnavailable };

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
  // (AD-3): both polls are requested now, but never before 2.5 s after that
  // kind's previous send or a pending rate-limit wait. A poll in flight
  // absorbs it for its kind, since its settling schedules the next one. The
  // reader window and the blocked statuses still apply, and it is not a read.
  void poll_now(std::uint64_t now_ms);

  // A playback poll went out at `now_ms`; it is in flight until it settles
  // through poll_finished() or poll_failed(). The next one counts from the
  // settling.
  void poll_sent(std::uint64_t now_ms);

  // The playback poll settled at `now_ms` with `reply`. kPlayback and
  // kNoPlayback update the model, end any outage and reset both its own
  // Backoff and the rate-limit Backoff; kRateLimited goes through
  // rate_limited(), and the next playback poll waits at least 2.5 s and that
  // 429's own wait, leaving its Backoff alone; kFailed is poll_failed().
  // `random` supplies the Backoff jitter.
  void poll_finished(const PlayerReply& reply, std::uint64_t now_ms, std::uint32_t random);

  // The playback poll settled at `now_ms` without a usable reply, or could
  // not be sent: the model is unchanged and the next one waits at least a
  // Backoff delay drawn with `random`. Its outage is reported apart, through
  // upstream_failed().
  void poll_failed(std::uint64_t now_ms, std::uint32_t random);

  // A device poll went out at `now_ms`; it is in flight until it settles
  // through devices_finished() or devices_failed().
  void devices_sent(std::uint64_t now_ms);

  // The device poll settled at `now_ms` with `reply`. kDevices replaces the
  // listed devices and resets its own Backoff; kRateLimited goes through
  // rate_limited(), and the next device poll waits at least 10 s and that
  // 429's own wait, leaving its Backoff alone; kFailed is devices_failed().
  // It never ends an outage: only a usable playback reply confirms the
  // snapshot.
  void devices_finished(const DevicesReply& reply, std::uint64_t now_ms, std::uint32_t random);

  // The device poll settled at `now_ms` without a usable reply, or could not
  // be sent: the list is unchanged and the next one waits at least 10 s and
  // its own Backoff delay drawn with `random`. Its outage is reported apart.
  void devices_failed(std::uint64_t now_ms, std::uint32_t random);

  // A Spotify request of any kind failed at `now_ms` with `outage`. It stands
  // until the next usable playback reply, unless a later failure replaces it;
  // the track, devices and success time stay as they are.
  void upstream_failed(Outage outage, std::uint64_t now_ms);

  // Spotify answered a request of any kind with a 429 at `now_ms`, with a
  // usable Retry-After of `retry_after_s` seconds or none. It starts the
  // shared wait, or extends a pending one that would end sooner: the clamped
  // Retry-After, or without one the next rate-limit Backoff delay, drawn
  // with `random`. Every 429 advances that Backoff.
  void rate_limited(std::optional<std::uint32_t> retry_after_s, std::uint64_t now_ms,
                    std::uint32_t random);

  // True while the shared rate-limit wait is pending at `now_ms`: nothing
  // may go to Spotify.
  [[nodiscard]] bool rate_limit_pending(std::uint64_t now_ms) const;

  // Republishes the status at `now_ms`, so it leaves rate_limited once the
  // wait has ended. Call it on every main-loop pass, before anything is sent.
  void tick(std::uint64_t now_ms);

  // Spotify revoked the authorization: the status becomes auth_expired for
  // the rest of the boot, and the track, devices, volume and progress clear.
  void authorization_expired();

  // Whether a playback poll is in flight.
  bool in_flight() const { return in_flight_; }

  // Whether a device poll is in flight.
  bool devices_in_flight() const { return devices_in_flight_; }

  // The last 429's own wait, in whole seconds rounded up.
  std::uint32_t retry_after_s() const { return retry_after_s_; }

  // Each poll's retry schedule: its consecutive Backoff failures since its
  // last success, and when it is next due.
  RetryState playback_retry() const { return {backoff_.failures(), next_poll_ms_}; }
  RetryState devices_retry() const { return {devices_backoff_.failures(), next_devices_ms_}; }

  // The shared wait's schedule: the 429s since the last usable playback
  // reply, and when the wait ends.
  RetryState rate_limit_retry() const {
    return {rate_limit_backoff_.failures(), model_.retry_until_ms_};
  }

  // The model it writes, for code that may only read it.
  const PlaybackModel& model() const { return model_; }

 private:
  using Device = PlaybackModel::Device;

  // True once the status is unprovisioned or auth_expired.
  bool blocked() const;
  // True while a browser has read the state in the last 60 s.
  bool reading(std::uint64_t now_ms) const;
  void settle(std::uint64_t now_ms, std::uint64_t wait_ms);
  void settle_devices(std::uint64_t now_ms, std::uint64_t wait_ms);
  // rate_limited(); returns that 429's own wait in milliseconds.
  std::uint64_t rate_limit(std::optional<std::uint32_t> retry_after_s, std::uint64_t now_ms,
                           std::uint32_t random);
  // The status that applies at `now_ms`, by the precedence above.
  Status status_at(std::uint64_t now_ms) const;
  // Stores status_at(now_ms) in the model; seq goes up when it changed.
  void publish(std::uint64_t now_ms);
  void apply(const PlayerReply& reply, std::uint64_t now_ms);
  // Stores one view of playback in place, with `status` as the base status;
  // seq goes up once when anything changed, the status included.
  void store(Status status, const PlaybackModel::Track* track, std::uint32_t progress_ms,
             const Device* device, std::optional<std::uint8_t> volume_percent,
             std::uint64_t now_ms);
  // Keeps the device poll's list, every entry inactive.
  void store_discovered(const DevicesReply& reply);
  bool discovered_lists(std::string_view id) const;
  // Rebuilds the model's device list in place from the two polls' parts.
  // True when it changed.
  bool merge_devices();

  PlaybackModel& model_;
  Backoff backoff_;
  Backoff devices_backoff_;
  // Counts the 429s since the last usable playback reply.
  Backoff rate_limit_backoff_;
  std::uint64_t next_poll_ms_ = 0;
  std::uint64_t next_devices_ms_ = 0;
  std::uint64_t last_poll_sent_ms_ = 0;
  std::uint64_t last_devices_sent_ms_ = 0;
  std::uint64_t last_read_ms_ = 0;
  std::uint32_t retry_after_s_ = 0;
  // The boot status, the auth_expired latch, or the status of the last
  // usable playback reply.
  Status base_;
  // The outage of the last failed request since the last usable playback
  // reply.
  std::optional<Outage> outage_;
  bool has_reader_ = false;
  bool has_sent_poll_ = false;
  bool has_sent_devices_ = false;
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
