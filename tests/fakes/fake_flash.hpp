#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace picoloco::tests {

// A 4 MB NOR flash behind the host stand-ins for the Pico SDK flash headers in
// tests/fakes/pico_sdk. Erase sets whole sectors to 0xFF and program can only
// clear bits. Erase or program calls outside flash_safe_execute, or with
// misaligned ranges, are counted as misuse and change nothing.
class FakeFlash {
 public:
  static constexpr std::size_t kSize = 4u * 1024u * 1024u;
  static constexpr std::size_t kSectorSize = 4096;
  static constexpr std::size_t kPageSize = 256;

  // Erased flash with no injected faults and zeroed counters.
  void reset();

  std::uintptr_t xip_base() const { return reinterpret_cast<std::uintptr_t>(memory_.data()); }
  std::span<std::uint8_t> bytes(std::uint32_t offset, std::size_t size) {
    return std::span<std::uint8_t>(memory_).subspan(offset, size);
  }

  // The next flash_safe_execute returns `rc` without running its callback.
  void fail_next_safe_execute(int rc) { safe_execute_failure_ = rc; }
  // The next program writes only its first page, as if power was cut.
  void cut_power_during_next_program() { cut_power_ = true; }

  int safe_execute(void (*func)(void*), void* param);
  void erase(std::uint32_t offset, std::size_t count);
  void program(std::uint32_t offset, const std::uint8_t* data, std::size_t count);

  int erase_count() const { return erase_count_; }
  int program_count() const { return program_count_; }
  int misuse_count() const { return misuse_count_; }
  std::uint32_t last_program_offset() const { return last_program_offset_; }
  std::size_t last_program_size() const { return last_program_size_; }

 private:
  std::array<std::uint8_t, kSize> memory_{};
  bool in_safe_zone_ = false;
  int safe_execute_failure_ = 0;
  bool cut_power_ = false;
  int erase_count_ = 0;
  int program_count_ = 0;
  int misuse_count_ = 0;
  std::uint32_t last_program_offset_ = 0;
  std::size_t last_program_size_ = 0;
};

FakeFlash& fake_flash();

}  // namespace picoloco::tests
