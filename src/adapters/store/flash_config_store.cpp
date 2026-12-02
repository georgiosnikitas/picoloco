#include "adapters/store/flash_config_store.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>

#include "core/config_record.hpp"
#include "core/secret.hpp"
#include "hardware/flash.h"
#include "pico/flash.h"
#include "pico/platform.h"

namespace picoloco::adapters::store {
namespace {

// Slot offsets from the start of flash, as flash_range_* take them.
// tools/check_flash_reserve.cmake keeps the firmware image below
// XIP_BASE + kSlotAOffset. These are also the SDK's default BTstack flash
// bank, so adding Bluetooth would need PICO_FLASH_BANK_STORAGE_OFFSET moved.
constexpr std::uint32_t kSlotAOffset = 0x3FD000;
constexpr std::uint32_t kSlotBOffset = 0x3FE000;
static_assert(kSlotAOffset % FLASH_SECTOR_SIZE == 0 && kSlotBOffset == kSlotAOffset + FLASH_SECTOR_SIZE,
              "the slots must be two consecutive flash sectors");
// The last sector stays free: the RP2350-E10 workaround block that every UF2
// carries can erase it, and the SDK keeps BTstack storage off it for that reason.
static_assert(kSlotBOffset + FLASH_SECTOR_SIZE == PICO_FLASH_SIZE_BYTES - FLASH_SECTOR_SIZE,
              "slot B must end one sector before the end of the flash");

// A record padded with 0xFF to whole flash pages.
constexpr std::size_t kImageSize = 768;
static_assert(kImageSize % FLASH_PAGE_SIZE == 0 && kImageSize >= core::ConfigRecord::kSize &&
                  kImageSize - core::ConfigRecord::kSize < FLASH_PAGE_SIZE,
              "the image must be the record rounded up to whole flash pages");

// Bounds the wait for the other core; single-core firmware never waits.
constexpr std::uint32_t kSafeExecuteTimeoutMs = 1000;

std::uint32_t slot_offset(core::ConfigSlot slot) {
  return slot == core::ConfigSlot::kA ? kSlotAOffset : kSlotBOffset;
}

const std::uint8_t* xip_bytes(std::uint32_t offset) {
  return reinterpret_cast<const std::uint8_t*>(static_cast<std::uintptr_t>(XIP_BASE + offset));
}

std::optional<core::ConfigRecord> read_slot(core::ConfigSlot slot) {
  return core::decode_record(
      std::span<const std::uint8_t>(xip_bytes(slot_offset(slot)), core::ConfigRecord::kSize));
}

// Plain data, so that the callback calls nothing but the flash functions.
struct ProgramRequest {
  std::uint32_t offset;
  const std::uint8_t* image;
  std::size_t size;
};

// Runs inside flash_safe_execute with interrupts disabled. Flash cannot be
// read while it is erased or programmed, so this callback and the functions it
// calls (flash_range_erase/program are RAM-resident too) live in RAM. The
// program starts only once the erase has completed.
void __not_in_flash_func(erase_and_program)(void* param) {
  const auto* request = static_cast<const ProgramRequest*>(param);
  flash_range_erase(request->offset, FLASH_SECTOR_SIZE);
  flash_range_program(request->offset, request->image, request->size);
}

// Erases the slot's sector and programs `record` into it. True when the slot
// then reads back as `record`.
bool program_slot(core::ConfigSlot slot, const core::ConfigRecord::Bytes& record) {
  std::array<std::uint8_t, kImageSize> image;
  image.fill(0xFF);
  std::copy(record.begin(), record.end(), image.begin());

  ProgramRequest request{slot_offset(slot), image.data(), image.size()};
  if (flash_safe_execute(erase_and_program, &request, kSafeExecuteTimeoutMs) != PICO_OK) {
    return false;
  }
  return std::memcmp(xip_bytes(request.offset), record.data(), record.size()) == 0;
}

}  // namespace

FlashConfigStore::FlashConfigStore(const core::ProvisionedConfig& compiled) {
  const core::BootConfig boot = core::resolve_boot_config(
      compiled, read_slot(core::ConfigSlot::kA), read_slot(core::ConfigSlot::kB));
  config_ = boot.config;
  active_slot_ = boot.active_slot;
  active_sequence_ = boot.active_sequence;
  if (boot.must_write) {
    boot_write_failed_ = !write_record(config_.refresh_token.expose());
  }
}

const core::ProvisionedConfig& FlashConfigStore::config() const { return config_; }

bool FlashConfigStore::persist_refresh_token(
    const core::Secret<core::ProvisionedConfig::kRefreshTokenCapacity>& refresh_token) {
  if (refresh_token.empty()) {
    return false;
  }
  // write_record reads only config_.generation and its argument, so a token
  // that aliases config_.refresh_token needs no copy.
  if (!write_record(refresh_token.expose())) {
    return false;
  }
  config_.refresh_token = refresh_token;
  return true;
}

bool FlashConfigStore::boot_write_failed() const { return boot_write_failed_; }

bool FlashConfigStore::write_record(std::string_view refresh_token) {
  const std::optional<core::RecordWrite> write =
      core::plan_record_write(active_slot_, active_sequence_, config_.generation, refresh_token);
  if (!write || !program_slot(write->slot, write->bytes)) {
    return false;
  }
  active_slot_ = write->slot;
  active_sequence_ = write->sequence;
  return true;
}

}  // namespace picoloco::adapters::store
