#pragma once

#include "core/provisioned_config.hpp"
#include "ports/config_store.hpp"

namespace picoloco::tests {

class FakeConfigStore final : public ports::ConfigStore {
 public:
  const core::ProvisionedConfig& config() const override { return config_; }

  void set_config(const core::ProvisionedConfig& config) { config_ = config; }

 private:
  core::ProvisionedConfig config_;
};

}  // namespace picoloco::tests
