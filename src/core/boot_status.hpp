#pragma once

#include "core/provisioned_config.hpp"
#include "core/status.hpp"

namespace picoloco::core {

// Status reported at boot: unprovisioned until every credential is present.
Status boot_status(const ProvisionedConfig& config);

}  // namespace picoloco::core
