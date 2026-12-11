#include "core/command.hpp"

#include <algorithm>
#include <span>

namespace picoloco::core {
namespace detail {

// Every value below `count` has a distinct, non-empty name, and `count`
// itself has none.
template <typename Enum>
constexpr bool vocabulary_is_complete_and_unique(std::size_t count) {
  for (std::size_t i = 0; i < count; ++i) {
    const std::string_view name = to_string(static_cast<Enum>(i));
    if (name.empty()) {
      return false;
    }
    for (std::size_t j = 0; j < i; ++j) {
      if (to_string(static_cast<Enum>(j)) == name) {
        return false;
      }
    }
  }
  return to_string(static_cast<Enum>(count)).empty();
}

}  // namespace detail

namespace {

static_assert(detail::vocabulary_is_complete_and_unique<CommandClass>(kCommandClassCount),
              "CommandClass and kCommandClassCount must cover every AD-4 class exactly once");
static_assert(detail::vocabulary_is_complete_and_unique<CommandKind>(kCommandKindCount),
              "CommandKind and kCommandKindCount must cover every AD-4 kind exactly once");
static_assert(detail::vocabulary_is_complete_and_unique<CommandState>(kCommandStateCount),
              "CommandState and kCommandStateCount must cover every AD-4 state exactly once");
static_assert(detail::vocabulary_is_complete_and_unique<ApiError>(kApiErrorCount),
              "ApiError and kApiErrorCount must cover every AD-5 code exactly once");

// The statuses that refuse every command, whatever its target: the ones that
// are not ready, and a rate limit.
std::optional<ApiError> check_ready(Status status) {
  switch (status) {
    case Status::kUnprovisioned:
      return ApiError::kUnprovisioned;
    case Status::kAuthExpired:
      return ApiError::kAuthExpired;
    case Status::kStarting:
      return ApiError::kStarting;
    case Status::kOffline:
      return ApiError::kOffline;
    case Status::kRateLimited:
      return ApiError::kRateLimited;
    case Status::kNoActiveDevice:
    case Status::kSpotifyUnavailable:
    case Status::kIdle:
    case Status::kPaused:
    case Status::kPlaying:
      break;
  }
  return std::nullopt;
}

}  // namespace

const PlaybackModel::Device* active_device(const PlaybackModel& model) {
  const std::span<const PlaybackModel::Device> devices = model.devices();
  const auto found = std::find_if(devices.begin(), devices.end(),
                                  [](const auto& device) { return device.active; });
  return found == devices.end() ? nullptr : &*found;
}

std::optional<ApiError> check_transport(Status status, const PlaybackModel::Device* active) {
  if (status == Status::kNoActiveDevice) {
    return ApiError::kNoActiveDevice;
  }
  const std::optional<ApiError> not_ready = check_ready(status);
  return not_ready ? not_ready : check_transport_target(active);
}

std::optional<ApiError> check_transport_target(const PlaybackModel::Device* active) {
  if (active == nullptr) {
    return ApiError::kNoActiveDevice;
  }
  if (active->restricted) {
    return ApiError::kRestrictedDevice;
  }
  return std::nullopt;
}

const PlaybackModel::Device* find_device(const PlaybackModel& model, std::string_view id) {
  if (id.empty()) {
    return nullptr;
  }
  const std::span<const PlaybackModel::Device> devices = model.devices();
  const auto found = std::find_if(devices.begin(), devices.end(),
                                  [id](const auto& device) { return device.id == id; });
  return found == devices.end() ? nullptr : &*found;
}

std::optional<ApiError> check_device(Status status, const PlaybackModel::Device* target) {
  const std::optional<ApiError> not_ready = check_ready(status);
  return not_ready ? not_ready : check_transport_target(target);
}

std::optional<ApiError> check_volume_target(const PlaybackModel::Device* active,
                                            const PlaybackModel::Volume& volume) {
  const std::optional<ApiError> no_target = check_transport_target(active);
  if (no_target) {
    return no_target;
  }
  if (!volume.supported || !volume.percent) {
    return ApiError::kVolumeUnsupported;
  }
  return std::nullopt;
}

std::optional<ApiError> check_volume(Status status, const PlaybackModel::Device* active,
                                     const PlaybackModel::Volume& volume) {
  const std::optional<ApiError> refused = check_transport(status, active);
  return refused ? refused : check_volume_target(active, volume);
}

}  // namespace picoloco::core
