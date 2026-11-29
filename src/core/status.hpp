#pragma once

#include <cstddef>
#include <string_view>

namespace picoloco::core {

// AD-5 snapshot status vocabulary.
enum class Status {
  kStarting,
  kUnprovisioned,
  kOffline,
  kSpotifyUnavailable,
  kAuthExpired,
  kRateLimited,
  kIdle,
  kNoActiveDevice,
  kPaused,
  kPlaying,
};

inline constexpr std::size_t kStatusCount = 10;

constexpr std::string_view to_string(Status status) {
  switch (status) {
    case Status::kStarting:
      return "starting";
    case Status::kUnprovisioned:
      return "unprovisioned";
    case Status::kOffline:
      return "offline";
    case Status::kSpotifyUnavailable:
      return "spotify_unavailable";
    case Status::kAuthExpired:
      return "auth_expired";
    case Status::kRateLimited:
      return "rate_limited";
    case Status::kIdle:
      return "idle";
    case Status::kNoActiveDevice:
      return "no_active_device";
    case Status::kPaused:
      return "paused";
    case Status::kPlaying:
      return "playing";
  }
  return "";
}

}  // namespace picoloco::core
