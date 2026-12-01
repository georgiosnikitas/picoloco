#pragma once

#include <cstdint>
#include <optional>
#include <string_view>

#include "core/config_record.hpp"
#include "core/provisioned_config.hpp"

namespace picoloco::core {

// The two reserved flash sectors of the A/B config store.
enum class ConfigSlot : std::uint8_t { kA, kB };

// The configuration that boot resolves from the compiled values and the two
// slots (AD-8).
struct BootConfig {
  // The compiled values, carrying the stored refresh token when the active
  // record has the compiled generation.
  ProvisionedConfig config;
  // The slot of the highest-sequence valid record; nullopt when neither slot
  // holds a valid record.
  std::optional<ConfigSlot> active_slot;
  // The active record's sequence; 0 without one.
  std::uint32_t active_sequence = 0;
  // The compiled values must be stored as a new record: no record is valid or
  // the active one has another generation.
  bool must_write = false;
};

// One record to program: the next one after the active record.
struct RecordWrite {
  ConfigSlot slot = ConfigSlot::kA;
  std::uint32_t sequence = 0;
  ConfigRecord::Bytes bytes{};
};

// The slot holding the highest-sequence valid record (slot A on a tie), or
// nullopt when neither slot holds a valid record.
std::optional<ConfigSlot> select_active_slot(const std::optional<ConfigRecord>& slot_a,
                                             const std::optional<ConfigRecord>& slot_b);

// A changed or unstored compiled generation supersedes storage; a matching one
// keeps the stored refresh token and needs no write.
BootConfig resolve_boot_config(const ProvisionedConfig& compiled,
                               const std::optional<ConfigRecord>& slot_a,
                               const std::optional<ConfigRecord>& slot_b);

// The record that follows the active one: the other slot with sequence + 1,
// or slot A with sequence 1 when no record is active. nullopt, so that nothing
// is written, when the token exceeds 512 bytes or the active sequence is
// UINT32_MAX.
std::optional<RecordWrite> plan_record_write(std::optional<ConfigSlot> active_slot,
                                             std::uint32_t active_sequence,
                                             const ConfigRecord::Generation& generation,
                                             std::string_view refresh_token);

}  // namespace picoloco::core
