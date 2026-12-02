#pragma once

#include <string>

#include "core/provisioned_config.hpp"
#include "core/secret.hpp"
#include "ports/config_writer.hpp"

namespace picoloco::tests {

// Records each save and reports `succeed`.
class FakeConfigWriter final : public ports::ConfigWriter {
 public:
  bool persist_refresh_token(
      const core::Secret<core::ProvisionedConfig::kRefreshTokenCapacity>& refresh_token) override {
    ++calls;
    last_token = std::string(refresh_token.expose());
    return succeed;
  }

  bool succeed = true;
  int calls = 0;
  std::string last_token;
};

}  // namespace picoloco::tests
