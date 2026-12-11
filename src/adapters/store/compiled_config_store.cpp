#include "adapters/store/compiled_config_store.hpp"

#include <cstddef>
#include <string_view>

// Generated into the build directory by tools/gen_config.py. This is the only
// file that may include it.
#include "picoloco_config.h"

namespace picoloco::adapters::store {
namespace detail {

template <std::size_t Capacity, std::size_t Size>
void load(core::Secret<Capacity>& secret, const char (&value)[Size]) {
  static_assert(Size - 1 <= Capacity, "generated config value exceeds its Secret capacity");
  // Cannot fail: the capacity is proven above.
  static_cast<void>(secret.assign(std::string_view(value, Size - 1)));
}

}  // namespace detail

CompiledConfigStore::CompiledConfigStore() {
  detail::load(config_.wifi_ssid, generated::kWifiSsid);
  detail::load(config_.wifi_password, generated::kWifiPassword);
  detail::load(config_.client_id, generated::kSpotifyClientId);
  detail::load(config_.refresh_token, generated::kSpotifyRefreshToken);
  static_assert(sizeof(generated::kConfigGeneration) == core::ProvisionedConfig::kGenerationSize,
                "generated config_generation has the wrong size");
  for (std::size_t i = 0; i < config_.generation.size(); ++i) {
    config_.generation[i] = generated::kConfigGeneration[i];
  }
}

const core::ProvisionedConfig& CompiledConfigStore::config() const { return config_; }

}  // namespace picoloco::adapters::store
