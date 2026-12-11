#include "adapters/platform/chip_diagnostics.hpp"

#include <malloc.h>

#include <cstddef>
#include <cstdint>

#include "hardware/regs/addressmap.h"
#include "hardware/structs/powman.h"
#include "hardware/watchdog.h"

// Linker symbols: the end of .bss, where the heap starts; the top of the main
// stack; and the bounds of the two scratch sections.
extern "C" {
extern char __end__;
extern char __StackTop;
extern char __scratch_x_start__;
extern char __scratch_x_end__;
extern char __scratch_y_start__;
extern char __scratch_y_end__;
}

namespace picoloco::adapters::platform {
namespace {

// The word painted over the main stack's free space.
constexpr std::uint32_t kStackPaint = 0x5CA1AB1E;
// What the painting leaves below the stack pointer, for its own calls.
constexpr std::uintptr_t kPaintMargin = 256;
constexpr std::uintptr_t kWordBytes = sizeof(std::uint32_t);

constexpr std::uint32_t kWatchdogResetBits =
    POWMAN_CHIP_RESET_HAD_WATCHDOG_RESET_PSM_BITS |
    POWMAN_CHIP_RESET_HAD_WATCHDOG_RESET_SWCORE_BITS |
    POWMAN_CHIP_RESET_HAD_WATCHDOG_RESET_POWMAN_BITS |
    POWMAN_CHIP_RESET_HAD_WATCHDOG_RESET_POWMAN_ASYNC_BITS;
constexpr std::uint32_t kDebuggerResetBits = POWMAN_CHIP_RESET_HAD_DP_RESET_REQ_BITS |
                                             POWMAN_CHIP_RESET_HAD_RESCUE_BITS |
                                             POWMAN_CHIP_RESET_HAD_HZD_SYS_RESET_REQ_BITS;

// A linker symbol's address. The empty asm hides it from the optimizer, which
// would otherwise assume that two symbols never share an address.
std::uintptr_t address_of(const char& symbol) {
  auto address = reinterpret_cast<std::uintptr_t>(&symbol);
  asm("" : "+r"(address));
  return address;
}

// The lowest stack word that may be painted: above SCRATCH_Y's own section
// when it has one, since the stack starts at the top of SCRATCH_Y; else above
// SCRATCH_X's, since an empty SCRATCH_Y lets the stack grow on into SCRATCH_X.
std::uintptr_t stack_floor() {
  const bool scratch_y_empty = address_of(__scratch_y_start__) == address_of(__scratch_y_end__);
  const std::uintptr_t floor =
      scratch_y_empty ? address_of(__scratch_x_end__) : address_of(__scratch_y_end__);
  return (floor + kWordBytes - 1) & ~(kWordBytes - 1);
}

volatile std::uint32_t& word_at(std::uintptr_t address) {
  return *reinterpret_cast<volatile std::uint32_t*>(address);
}

}  // namespace

[[gnu::noinline]] void start_memory_marks() {
  // A trim threshold of -1 means never, so the heap taken from the system
  // only ever grows and mallinfo().arena is its high-water mark.
  mallopt(M_TRIM_THRESHOLD, -1);
  std::uintptr_t sp = 0;
  asm volatile("mov %0, sp" : "=r"(sp));
  const std::uintptr_t limit = sp - kPaintMargin;
  for (std::uintptr_t at = stack_floor(); at + kWordBytes <= limit; at += kWordBytes) {
    word_at(at) = kStackPaint;
  }
}

core::MemoryMarks memory_marks() {
  core::MemoryMarks marks;
  marks.static_bytes = static_cast<std::uint32_t>(
      (address_of(__end__) - SRAM_BASE) +
      (address_of(__scratch_x_end__) - address_of(__scratch_x_start__)) +
      (address_of(__scratch_y_end__) - address_of(__scratch_y_start__)));
  // The lowest word, from the floor up, that no longer holds the paint.
  const std::uintptr_t top = address_of(__StackTop);
  std::uintptr_t lowest = stack_floor();
  while (lowest < top && word_at(lowest) == kStackPaint) {
    lowest += kWordBytes;
  }
  marks.stack_high_water_bytes = static_cast<std::uint32_t>(top - lowest);
  const struct mallinfo heap = mallinfo();
  marks.heap_high_water_bytes = static_cast<std::uint32_t>(heap.arena);
  marks.heap_in_use_bytes = static_cast<std::uint32_t>(heap.uordblks);
  return marks;
}

std::string_view read_reset_reason() {
  if (watchdog_enable_caused_reboot()) {
    return "watchdog";
  }
  const std::uint32_t chip_reset = powman_hw->chip_reset;
  if (watchdog_caused_reboot() || (chip_reset & kWatchdogResetBits) != 0) {
    return "reboot";
  }
  if ((chip_reset & POWMAN_CHIP_RESET_HAD_RUN_LOW_BITS) != 0) {
    return "run_pin";
  }
  if ((chip_reset & kDebuggerResetBits) != 0) {
    return "debugger";
  }
  if ((chip_reset & POWMAN_CHIP_RESET_HAD_GLITCH_DETECT_BITS) != 0) {
    return "glitch";
  }
  if ((chip_reset & POWMAN_CHIP_RESET_HAD_BOR_BITS) != 0) {
    return "brown_out";
  }
  if ((chip_reset & POWMAN_CHIP_RESET_HAD_POR_BITS) != 0) {
    return "power_on";
  }
  return "unknown";
}

}  // namespace picoloco::adapters::platform
