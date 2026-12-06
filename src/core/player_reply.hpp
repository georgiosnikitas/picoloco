#pragma once

#include <cstdint>
#include <optional>

#include "core/playback_model.hpp"

namespace picoloco::core {

// A playback poll's reply, as the adapter parsed it for core::Poller to
// apply. It lives in static storage and is refilled in place.
struct PlayerReply {
  enum class Kind : std::uint8_t {
    kPlayback,     // A usable 200: the fields below describe it.
    kNoPlayback,   // A 204, or a 200 with an empty body.
    kRateLimited,  // Any 429.
    kFailed,       // Anything else.
  };

  Kind kind = Kind::kFailed;
  // kPlayback only.
  bool is_playing = false;
  std::uint32_t progress_ms = 0;
  // Present for a track item, absent for no item or any other kind of item.
  std::optional<PlaybackModel::Track> track;
  std::optional<PlaybackModel::Device> device;
  // The device's volume_percent, when it is an integer from 0 to 100.
  std::optional<std::uint8_t> volume_percent;
  // kRateLimited only: the Retry-After value, unclamped, or none when the 429
  // gave no usable one.
  std::optional<std::uint32_t> retry_after_s;

  // Resets every field in place, without a temporary on the stack.
  void clear() {
    kind = Kind::kFailed;
    is_playing = false;
    progress_ms = 0;
    track.reset();
    device.reset();
    volume_percent.reset();
    retry_after_s.reset();
  }
};

}  // namespace picoloco::core
