#pragma once

#include "core/provisioned_config.hpp"
#include "core/secret.hpp"

namespace picoloco::ports {

// The single write path for provisioned configuration: story 1.5 persists
// rotated refresh tokens through it.
class ConfigWriter {
 public:
  virtual ~ConfigWriter() = default;

  // Stores `refresh_token` as a new record and makes it the effective token.
  // Returns false when the token is empty, without touching storage, or when
  // it could not be stored; the effective token and the previous valid record
  // then stay as they were.
  [[nodiscard]] virtual bool persist_refresh_token(
      const core::Secret<core::ProvisionedConfig::kRefreshTokenCapacity>& refresh_token) = 0;

 protected:
  ConfigWriter() = default;
  ConfigWriter(const ConfigWriter&) = default;
  ConfigWriter& operator=(const ConfigWriter&) = default;
};

}  // namespace picoloco::ports
