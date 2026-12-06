#include "core/playback_model.hpp"

namespace picoloco::core {
namespace {

constexpr std::uint64_t kMsPerS = 1000;

}  // namespace

std::uint32_t PlaybackModel::retry_after_s(std::uint64_t now_ms) const {
  if (status_ != Status::kRateLimited || now_ms >= retry_until_ms_) {
    return 0;
  }
  // A wait is at most a day, so the seconds left always fit.
  return static_cast<std::uint32_t>((retry_until_ms_ - now_ms + kMsPerS - 1) / kMsPerS);
}

std::span<const PlaybackModel::Device> PlaybackModel::devices() const {
  return std::span<const Device>(devices_.data(), device_count_);
}

}  // namespace picoloco::core
