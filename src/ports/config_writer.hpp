#pragma once

#include <string_view>

namespace picoloco::ports {

// The single write path for provisioned configuration: story 1.5 persists
// rotated refresh tokens through it.
class ConfigWriter {
 public:
  virtual ~ConfigWriter() = default;

  // Stores `refresh_token` as a new record and makes it the effective token.
  // Returns false when the token exceeds 512 bytes or could not be stored; the
  // effective token and the previous valid record then stay as they were.
  [[nodiscard]] virtual bool persist_refresh_token(std::string_view refresh_token) = 0;

 protected:
  ConfigWriter() = default;
  ConfigWriter(const ConfigWriter&) = default;
  ConfigWriter& operator=(const ConfigWriter&) = default;
};

}  // namespace picoloco::ports
