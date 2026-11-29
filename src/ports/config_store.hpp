#pragma once

#include "core/provisioned_config.hpp"

namespace picoloco::ports {

// The single read path for provisioned configuration.
class ConfigStore {
 public:
  virtual ~ConfigStore() = default;

  virtual const core::ProvisionedConfig& config() const = 0;

 protected:
  ConfigStore() = default;
  ConfigStore(const ConfigStore&) = default;
  ConfigStore& operator=(const ConfigStore&) = default;
};

}  // namespace picoloco::ports
