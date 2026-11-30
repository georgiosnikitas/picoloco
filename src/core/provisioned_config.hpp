#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include "core/secret.hpp"

namespace picoloco::core {

struct ProvisionedConfig {
  static constexpr std::size_t kWifiSsidCapacity = 32;
  static constexpr std::size_t kWifiPasswordCapacity = 64;
  static constexpr std::size_t kClientIdCapacity = 64;
  static constexpr std::size_t kRefreshTokenCapacity = 512;
  static constexpr std::size_t kGenerationSize = 32;

  Secret<kWifiSsidCapacity> wifi_ssid;
  Secret<kWifiPasswordCapacity> wifi_password;
  Secret<kClientIdCapacity> client_id;
  Secret<kRefreshTokenCapacity> refresh_token;

  // SHA-256 fingerprint of the provisioned values (config_generation). It
  // identifies a provisioning revision and does not affect is_complete().
  // As an unsalted hash of the credentials it can support offline guessing,
  // so never log, display or publish it.
  std::array<std::uint8_t, kGenerationSize> generation{};

  constexpr bool is_complete() const {
    return has_wifi_credentials() && !client_id.empty() && !refresh_token.empty();
  }

  // Gates Wi-Fi bring-up, which does not need the Spotify credentials.
  constexpr bool has_wifi_credentials() const {
    return !wifi_ssid.empty() && !wifi_password.empty();
  }
};

}  // namespace picoloco::core
