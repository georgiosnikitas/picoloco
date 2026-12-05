#include "core/playback_model.hpp"

namespace picoloco::core {

std::span<const PlaybackModel::Device> PlaybackModel::devices() const {
  return std::span<const Device>(devices_.data(), device_count_);
}

}  // namespace picoloco::core
