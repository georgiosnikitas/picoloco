#pragma once

#include <cstdint>
#include <optional>
#include <string_view>

#include "core/config_boot.hpp"
#include "core/provisioned_config.hpp"
#include "core/secret.hpp"
#include "ports/config_store.hpp"
#include "ports/config_writer.hpp"

namespace picoloco::adapters::store {

// ConfigStore and ConfigWriter over A/B records in the two 4 KB flash sectors
// before the last one (AD-8). It is the only code that erases or programs
// flash.
class FlashConfigStore final : public ports::ConfigStore, public ports::ConfigWriter {
 public:
  // Reads both slots and resolves the effective configuration against
  // `compiled`. When storage does not hold the compiled generation, it writes
  // the compiled values as the next record, with interrupts disabled, so build
  // it once in main() before anything else runs.
  explicit FlashConfigStore(const core::ProvisionedConfig& compiled);
  FlashConfigStore(const FlashConfigStore&) = delete;
  FlashConfigStore& operator=(const FlashConfigStore&) = delete;

  const core::ProvisionedConfig& config() const override;

  [[nodiscard]] bool persist_refresh_token(
      const core::Secret<core::ProvisionedConfig::kRefreshTokenCapacity>& refresh_token) override;

  // True when construction had to write the compiled values and could not.
  // They are effective anyway, and storage keeps its previous valid record.
  bool boot_write_failed() const;

 private:
  // Programs the record that follows the active one and makes it active.
  [[nodiscard]] bool write_record(std::string_view refresh_token);

  core::ProvisionedConfig config_;
  std::optional<core::ConfigSlot> active_slot_;
  std::uint32_t active_sequence_ = 0;
  bool boot_write_failed_ = false;
};

}  // namespace picoloco::adapters::store
