#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>

#include "core/playback_model.hpp"
#include "core/status.hpp"

namespace picoloco::core {

// AD-4 command classes: the queue holds at most one pending command of each.
enum class CommandClass : std::uint8_t {
  kTransport,
  kVolume,
  kDevice,
};

inline constexpr std::size_t kCommandClassCount = 3;

enum class CommandKind : std::uint8_t {
  kPlay,
  kPause,
  kNext,
  kPrev,
  kVolume,
  kDevice,
};

inline constexpr std::size_t kCommandKindCount = 6;

// queued -> sent -> done | failed; queued -> failed when it is never sent;
// queued -> superseded when a newer command of its class replaces it. The
// queue never stores kSuperseded: it drops the replaced command and reports
// it through CommandQueue::Accepted::superseded_id, and a browser that sees
// a higher ID in the class treats its own command as superseded (AD-4).
enum class CommandState : std::uint8_t {
  kQueued,
  kSent,
  kDone,
  kFailed,
  kSuperseded,
};

inline constexpr std::size_t kCommandStateCount = 5;

// AD-5 error codes: the first nine answer a request, and accepted commands
// fail with the upstream ones and some of the others.
enum class ApiError : std::uint8_t {
  kBadRequest,
  kNoActiveDevice,
  kRestrictedDevice,
  kVolumeUnsupported,
  kRateLimited,
  kUnprovisioned,
  kOffline,
  kAuthExpired,
  kStarting,
  kUpstreamTimeout,
  kUpstreamRejected,
};

inline constexpr std::size_t kApiErrorCount = 11;

constexpr CommandClass class_of(CommandKind kind) {
  switch (kind) {
    case CommandKind::kPlay:
    case CommandKind::kPause:
    case CommandKind::kNext:
    case CommandKind::kPrev:
      return CommandClass::kTransport;
    case CommandKind::kVolume:
      return CommandClass::kVolume;
    case CommandKind::kDevice:
      return CommandClass::kDevice;
  }
  return CommandClass::kTransport;
}

constexpr std::string_view to_string(CommandClass command_class) {
  switch (command_class) {
    case CommandClass::kTransport:
      return "transport";
    case CommandClass::kVolume:
      return "volume";
    case CommandClass::kDevice:
      return "device";
  }
  return "";
}

constexpr std::string_view to_string(CommandKind kind) {
  switch (kind) {
    case CommandKind::kPlay:
      return "play";
    case CommandKind::kPause:
      return "pause";
    case CommandKind::kNext:
      return "next";
    case CommandKind::kPrev:
      return "prev";
    case CommandKind::kVolume:
      return "volume";
    case CommandKind::kDevice:
      return "device";
  }
  return "";
}

constexpr std::string_view to_string(CommandState state) {
  switch (state) {
    case CommandState::kQueued:
      return "queued";
    case CommandState::kSent:
      return "sent";
    case CommandState::kDone:
      return "done";
    case CommandState::kFailed:
      return "failed";
    case CommandState::kSuperseded:
      return "superseded";
  }
  return "";
}

constexpr std::string_view to_string(ApiError error) {
  switch (error) {
    case ApiError::kBadRequest:
      return "BAD_REQUEST";
    case ApiError::kNoActiveDevice:
      return "NO_ACTIVE_DEVICE";
    case ApiError::kRestrictedDevice:
      return "RESTRICTED_DEVICE";
    case ApiError::kVolumeUnsupported:
      return "VOLUME_UNSUPPORTED";
    case ApiError::kRateLimited:
      return "RATE_LIMITED";
    case ApiError::kUnprovisioned:
      return "UNPROVISIONED";
    case ApiError::kOffline:
      return "OFFLINE";
    case ApiError::kAuthExpired:
      return "AUTH_EXPIRED";
    case ApiError::kStarting:
      return "STARTING";
    case ApiError::kUpstreamTimeout:
      return "UPSTREAM_TIMEOUT";
    case ApiError::kUpstreamRejected:
      return "UPSTREAM_REJECTED";
  }
  return "";
}

// The first device with `active`, or nullptr when none is active.
const PlaybackModel::Device* active_device(const PlaybackModel& model);

// Whether a transport command may be accepted against the cached model
// (AD-4, AD-5): none for yes, else why not. The status is checked first,
// then the device half. The playback state itself is left to Spotify.
std::optional<ApiError> check_transport(Status status, const PlaybackModel::Device* active);

// The device half of check_transport(): there must be an active device, and
// it must not be restricted.
std::optional<ApiError> check_transport_target(const PlaybackModel::Device* active);

// The listed device whose ID is exactly `id`, or nullptr for an empty `id`
// or when none has it.
const PlaybackModel::Device* find_device(const PlaybackModel& model, std::string_view id);

// Whether a device command for `target`, the listed device it names or
// nullptr, may be accepted against the cached model (AD-4, AD-5): none for
// yes, else why not. A status that is not ready or is rate limited answers
// as for transport, and every other status passes, no_active_device
// included; then check_transport_target(target) decides. A target that is
// already active passes too.
std::optional<ApiError> check_device(Status status, const PlaybackModel::Device* target);

// The target half of check_volume(): check_transport_target(active), then
// the volume must be supported and its level known, else VOLUME_UNSUPPORTED.
std::optional<ApiError> check_volume_target(const PlaybackModel::Device* active,
                                            const PlaybackModel::Volume& volume);

// Whether a volume command may be accepted against the cached model (AD-4,
// AD-5): none for yes, else why not. check_transport()'s rules go first,
// then check_volume_target(). The level itself is the caller's to check.
std::optional<ApiError> check_volume(Status status, const PlaybackModel::Device* active,
                                     const PlaybackModel::Volume& volume);

}  // namespace picoloco::core
