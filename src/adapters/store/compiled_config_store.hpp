#pragma once

#include "core/provisioned_config.hpp"
#include "ports/config_store.hpp"

namespace picoloco::adapters::store {

// ConfigStore backed by the build-time generated picoloco_config.h.
class CompiledConfigStore final : public ports::ConfigStore {
 public:
  CompiledConfigStore();

  const core::ProvisionedConfig& config() const override;

 private:
  core::ProvisionedConfig config_;
};

}  // namespace picoloco::adapters::store
