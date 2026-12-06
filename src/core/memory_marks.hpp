#pragma once

#include <cstdint>

namespace picoloco::core {

// The firmware's RAM use, as the platform measures it.
struct MemoryMarks {
  std::uint32_t static_bytes = 0;            // .data, .bss and both scratch sections
  std::uint32_t stack_high_water_bytes = 0;  // The deepest the main stack has reached
  std::uint32_t heap_high_water_bytes = 0;   // The most heap ever taken from the system
  std::uint32_t heap_in_use_bytes = 0;       // The heap allocated now
};

}  // namespace picoloco::core
