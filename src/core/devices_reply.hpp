#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>

#include "core/playback_model.hpp"

namespace picoloco::core {

// A device poll's reply, as the adapter parsed it for core::Poller to apply
// (AD-3). It lives in static storage and is refilled in place.
struct DevicesReply {
  enum class Kind : std::uint8_t {
    kDevices,      // A usable 200: the devices below.
    kRateLimited,  // Any 429.
    kFailed,       // Anything else.
  };

  Kind kind = Kind::kFailed;
  // kDevices only: the first `count` entries are the usable devices, in
  // Spotify's order. None is active: only the playback poll says that.
  std::array<PlaybackModel::Device, PlaybackModel::kMaxDevices> devices{};
  std::size_t count = 0;
  // kRateLimited only: the Retry-After value, unclamped, or none when the 429
  // gave no usable one.
  std::optional<std::uint32_t> retry_after_s;

  // Resets every field in place, without a temporary on the stack.
  void clear() {
    kind = Kind::kFailed;
    for (PlaybackModel::Device& device : devices) {
      device.id.clear();
      device.name.clear();
      device.type.clear();
      device.active = false;
      device.restricted = false;
      device.supports_volume = false;
    }
    count = 0;
    retry_after_s.reset();
  }
};

}  // namespace picoloco::core
