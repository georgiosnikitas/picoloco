#include "fakes/fake_flash.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>

#include "hardware/flash.h"
#include "pico/flash.h"

namespace picoloco::tests {

static_assert(FakeFlash::kSize == PICO_FLASH_SIZE_BYTES && FakeFlash::kSectorSize == FLASH_SECTOR_SIZE &&
                  FakeFlash::kPageSize == FLASH_PAGE_SIZE,
              "the fake flash must match the stand-in SDK constants");

void FakeFlash::reset() {
  memory_.fill(0xFF);
  in_safe_zone_ = false;
  safe_execute_failure_ = PICO_OK;
  cut_power_ = false;
  erase_count_ = 0;
  program_count_ = 0;
  misuse_count_ = 0;
  last_program_offset_ = 0;
  last_program_size_ = 0;
}

int FakeFlash::safe_execute(void (*func)(void*), void* param) {
  if (safe_execute_failure_ != PICO_OK) {
    const int rc = safe_execute_failure_;
    safe_execute_failure_ = PICO_OK;
    return rc;
  }
  in_safe_zone_ = true;
  func(param);
  in_safe_zone_ = false;
  return PICO_OK;
}

void FakeFlash::erase(std::uint32_t offset, std::size_t count) {
  if (!in_safe_zone_ || offset % kSectorSize != 0 || count % kSectorSize != 0 || offset + count > kSize) {
    ++misuse_count_;
    return;
  }
  ++erase_count_;
  std::fill_n(memory_.begin() + offset, count, 0xFF);
}

void FakeFlash::program(std::uint32_t offset, const std::uint8_t* data, std::size_t count) {
  if (!in_safe_zone_ || offset % kPageSize != 0 || count % kPageSize != 0 || offset + count > kSize) {
    ++misuse_count_;
    return;
  }
  ++program_count_;
  last_program_offset_ = offset;
  last_program_size_ = count;
  if (cut_power_) {
    cut_power_ = false;
    count = kPageSize;
  }
  for (std::size_t i = 0; i < count; ++i) {
    memory_[offset + i] &= data[i];
  }
}

FakeFlash& fake_flash() {
  static FakeFlash flash;
  return flash;
}

}  // namespace picoloco::tests

void flash_range_erase(std::uint32_t flash_offs, std::size_t count) {
  picoloco::tests::fake_flash().erase(flash_offs, count);
}

void flash_range_program(std::uint32_t flash_offs, const std::uint8_t* data, std::size_t count) {
  picoloco::tests::fake_flash().program(flash_offs, data, count);
}

int flash_safe_execute(void (*func)(void*), void* param, std::uint32_t) {
  return picoloco::tests::fake_flash().safe_execute(func, param);
}
