#include "core/boot_status.hpp"

namespace picoloco::core {

Status boot_status(const ProvisionedConfig& config) {
  return config.is_complete() ? Status::kStarting : Status::kUnprovisioned;
}

}  // namespace picoloco::core
