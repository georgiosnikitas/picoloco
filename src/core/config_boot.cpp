#include "core/config_boot.hpp"

#include <cstdint>
#include <limits>

namespace picoloco::core {

std::optional<ConfigSlot> select_active_slot(const std::optional<ConfigRecord>& slot_a,
                                             const std::optional<ConfigRecord>& slot_b) {
  if (slot_a && slot_b) {
    return slot_b->sequence > slot_a->sequence ? ConfigSlot::kB : ConfigSlot::kA;
  }
  if (slot_a) {
    return ConfigSlot::kA;
  }
  if (slot_b) {
    return ConfigSlot::kB;
  }
  return std::nullopt;
}

BootConfig resolve_boot_config(const ProvisionedConfig& compiled,
                               const std::optional<ConfigRecord>& slot_a,
                               const std::optional<ConfigRecord>& slot_b) {
  BootConfig boot;
  boot.config = compiled;
  boot.active_slot = select_active_slot(slot_a, slot_b);
  if (!boot.active_slot) {
    boot.must_write = true;
    return boot;
  }

  const ConfigRecord& active = *boot.active_slot == ConfigSlot::kA ? *slot_a : *slot_b;
  boot.active_sequence = active.sequence;
  if (active.generation == compiled.generation) {
    boot.config.refresh_token = active.refresh_token;
  } else {
    boot.must_write = true;
  }
  return boot;
}

std::optional<RecordWrite> plan_record_write(std::optional<ConfigSlot> active_slot,
                                             std::uint32_t active_sequence,
                                             const ConfigRecord::Generation& generation,
                                             std::string_view refresh_token) {
  // Every path returns `write`, so it is built in place rather than copied.
  std::optional<RecordWrite> write;
  if (active_slot && active_sequence == std::numeric_limits<std::uint32_t>::max()) {
    return write;
  }
  const ConfigSlot slot =
      !active_slot || *active_slot == ConfigSlot::kB ? ConfigSlot::kA : ConfigSlot::kB;
  const std::uint32_t sequence = active_slot ? active_sequence + 1 : 1;

  const std::optional<ConfigRecord::Bytes> bytes = encode_record(sequence, generation, refresh_token);
  if (bytes) {
    write.emplace();
    write->slot = slot;
    write->sequence = sequence;
    write->bytes = *bytes;
  }
  return write;
}

}  // namespace picoloco::core
