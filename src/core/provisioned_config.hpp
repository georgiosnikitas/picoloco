#pragma once

#include <cstddef>

#include "core/secret.hpp"

namespace picoloco::core {

struct ProvisionedConfig {
  static constexpr std::size_t kWifiSsidCapacity = 32;
  static constexpr std::size_t kWifiPasswordCapacity = 64;
  static constexpr std::size_t kClientIdCapacity = 64;
  static constexpr std::size_t kRefreshTokenCapacity = 512;

  Secret<kWifiSsidCapacity> wifi_ssid;
  Secret<kWifiPasswordCapacity> wifi_password;
  Secret<kClientIdCapacity> client_id;
  Secret<kRefreshTokenCapacity> refresh_token;

  constexpr bool is_complete() const {
    return !wifi_ssid.empty() && !wifi_password.empty() && !client_id.empty() &&
           !refresh_token.empty();
  }
};

}  // namespace picoloco::core
