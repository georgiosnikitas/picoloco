#include "core/poller.hpp"

#include <algorithm>
#include <cstddef>
#include <optional>
#include <string_view>

namespace picoloco::core {
namespace {

using Device = PlaybackModel::Device;
using Kind = PlayerReply::Kind;
using Track = PlaybackModel::Track;
using Volume = PlaybackModel::Volume;

constexpr std::uint64_t kMsPerS = 1000;

// Stores `value` unless `field` already holds it, comparing in place so no
// copy of the model lands on the stack. True when it changed.
template <typename T>
bool update(T& field, const T& value) {
  if (field == value) {
    return false;
  }
  field = value;
  return true;
}

template <std::size_t N>
bool update_text(FixedString<N>& field, std::string_view value) {
  if (field == value) {
    return false;
  }
  static_cast<void>(field.assign(value));  // Values come from fields of the same capacity.
  return true;
}

void clear_device(Device& device) {
  device.id.clear();
  device.name.clear();
  device.type.clear();
  device.active = false;
  device.restricted = false;
  device.supports_volume = false;
}

}  // namespace

Poller::Poller(PlaybackModel& model, Status boot_status) : model_(model) {
  model_.status_ = boot_status;
}

void Poller::state_read(std::uint64_t now_ms) {
  has_reader_ = true;
  last_read_ms_ = now_ms;
}

bool Poller::poll_due(std::uint64_t now_ms) const {
  return !blocked() && !in_flight_ && reading(now_ms) && now_ms >= next_poll_ms_ &&
         now_ms >= retry_until_ms_;
}

bool Poller::devices_due(std::uint64_t now_ms) const {
  return !blocked() && !devices_in_flight_ && reading(now_ms) && now_ms >= next_devices_ms_ &&
         now_ms >= retry_until_ms_;
}

Poller::Due Poller::next_due(std::uint64_t now_ms) const {
  if (devices_due(now_ms)) {
    return Due::kDevices;
  }
  return poll_due(now_ms) ? Due::kPlayback : Due::kNone;
}

void Poller::poll_now(std::uint64_t now_ms) {
  const std::uint64_t due_ms = std::max(now_ms, retry_until_ms_);
  if (!in_flight_) {
    next_poll_ms_ = std::min(next_poll_ms_, due_ms);
  }
  if (!devices_in_flight_) {
    next_devices_ms_ = std::min(next_devices_ms_, due_ms);
  }
}

void Poller::poll_sent(std::uint64_t /*now_ms*/) { in_flight_ = true; }

void Poller::poll_finished(const PlayerReply& reply, std::uint64_t now_ms, std::uint32_t random) {
  switch (reply.kind) {
    case Kind::kPlayback:
    case Kind::kNoPlayback:
      backoff_.reset();
      settle(now_ms, kPollDelayMs);
      if (!blocked()) {
        model_.last_success_ms_ = now_ms;
        apply(reply);
      }
      return;
    case Kind::kRateLimited:
      settle(now_ms, std::max(kPollDelayMs, rate_limit(reply.retry_after_s, now_ms)));
      return;
    case Kind::kFailed:
      break;
  }
  poll_failed(now_ms, random);
}

void Poller::poll_failed(std::uint64_t now_ms, std::uint32_t random) {
  settle(now_ms, std::max<std::uint64_t>(kPollDelayMs, backoff_.next_delay_ms(random)));
}

void Poller::devices_sent(std::uint64_t /*now_ms*/) { devices_in_flight_ = true; }

void Poller::devices_finished(const DevicesReply& reply, std::uint64_t now_ms,
                              std::uint32_t random) {
  switch (reply.kind) {
    case DevicesReply::Kind::kDevices:
      devices_backoff_.reset();
      settle_devices(now_ms, kDevicesDelayMs);
      if (!blocked()) {
        store_discovered(reply);
      }
      return;
    case DevicesReply::Kind::kRateLimited:
      settle_devices(now_ms, std::max(kDevicesDelayMs, rate_limit(reply.retry_after_s, now_ms)));
      return;
    case DevicesReply::Kind::kFailed:
      break;
  }
  devices_failed(now_ms, random);
}

void Poller::devices_failed(std::uint64_t now_ms, std::uint32_t random) {
  settle_devices(now_ms,
                 std::max<std::uint64_t>(kDevicesDelayMs, devices_backoff_.next_delay_ms(random)));
}

void Poller::authorization_expired() {
  for (std::size_t i = 0; i < discovered_count_; ++i) {
    clear_device(discovered_[i]);
  }
  discovered_count_ = 0;
  store(Status::kAuthExpired, nullptr, 0, nullptr, std::nullopt);
}

bool Poller::blocked() const {
  return model_.status_ == Status::kUnprovisioned || model_.status_ == Status::kAuthExpired;
}

bool Poller::reading(std::uint64_t now_ms) const {
  return has_reader_ && now_ms < last_read_ms_ + kReaderWindowMs;
}

void Poller::settle(std::uint64_t now_ms, std::uint64_t wait_ms) {
  in_flight_ = false;
  next_poll_ms_ = now_ms + wait_ms;
}

void Poller::settle_devices(std::uint64_t now_ms, std::uint64_t wait_ms) {
  devices_in_flight_ = false;
  next_devices_ms_ = now_ms + wait_ms;
}

std::uint64_t Poller::rate_limit(std::uint32_t retry_after_s, std::uint64_t now_ms) {
  retry_after_s_ = std::clamp(retry_after_s, kMinRetryAfterS, kMaxRetryAfterS);
  const std::uint64_t wait_ms = std::uint64_t{retry_after_s_} * kMsPerS;
  retry_until_ms_ = now_ms + wait_ms;
  return wait_ms;
}

void Poller::apply(const PlayerReply& reply) {
  if (reply.kind != Kind::kPlayback) {
    store(Status::kIdle, nullptr, 0, nullptr, std::nullopt);
    return;
  }
  const Track* track = reply.track ? &*reply.track : nullptr;
  Status status = Status::kIdle;
  if (reply.is_playing) {
    status = Status::kPlaying;
  } else if (track != nullptr) {
    status = Status::kPaused;
  }
  store(status, track, track != nullptr ? std::min(reply.progress_ms, track->duration_ms) : 0,
        reply.device ? &*reply.device : nullptr, reply.volume_percent);
}

void Poller::store(Status status, const Track* track, std::uint32_t progress_ms,
                   const Device* device, std::optional<std::uint8_t> volume_percent) {
  bool changed = update(model_.status_, status);
  if (track == nullptr) {
    changed |= model_.track_.has_value();
    model_.track_.reset();
  } else if (!model_.track_ || !(*model_.track_ == *track)) {
    model_.track_ = *track;
    changed = true;
  }
  changed |= update(model_.progress_ms_, progress_ms);
  if (device == nullptr) {
    player_device_.reset();
  } else {
    player_device_ = *device;
  }
  changed |= merge_devices();
  const bool active = device != nullptr && device->active;
  changed |= update_text(model_.active_device_id_, active ? device->id.view() : std::string_view());
  const Volume volume =
      device != nullptr ? Volume{device->supports_volume, volume_percent} : Volume{};
  changed |= update(model_.volume_, volume);
  if (changed) {
    ++model_.seq_;
  }
}

void Poller::store_discovered(const DevicesReply& reply) {
  const std::size_t count = std::min(reply.count, discovered_.size());
  for (std::size_t i = 0; i < count; ++i) {
    discovered_[i] = reply.devices[i];
    discovered_[i].active = false;  // Only the playback poll says which device is active.
  }
  for (std::size_t i = count; i < discovered_count_; ++i) {
    clear_device(discovered_[i]);
  }
  discovered_count_ = count;
  if (merge_devices()) {
    ++model_.seq_;
  }
}

bool Poller::discovered_lists(std::string_view id) const {
  for (std::size_t i = 0; i < discovered_count_; ++i) {
    if (discovered_[i].id == id) {
      return true;
    }
  }
  return false;
}

// The device poll's list, with the playback poll's device in place of the
// entry with its ID, or first when none has it; the list is then cut to 16.
// A device without an ID is never listed by the device poll, so the playback
// poll's goes first.
bool Poller::merge_devices() {
  const Device* player = player_device_ ? &*player_device_ : nullptr;
  const bool listed = player != nullptr && !player->id.empty() && discovered_lists(player->id.view());
  std::size_t count = 0;
  bool changed = false;
  if (player != nullptr && !listed) {
    changed |= update(model_.devices_[count++], *player);
  }
  for (std::size_t i = 0; i < discovered_count_ && count < model_.devices_.size(); ++i) {
    const Device& entry = discovered_[i];
    changed |= update(model_.devices_[count++], listed && entry.id == player->id ? *player : entry);
  }
  changed |= model_.device_count_ != count;
  for (std::size_t i = count; i < model_.device_count_; ++i) {
    clear_device(model_.devices_[i]);
  }
  model_.device_count_ = count;
  return changed;
}

}  // namespace picoloco::core
