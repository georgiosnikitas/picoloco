#pragma once

#include <string_view>

#include "core/memory_marks.hpp"

namespace picoloco::adapters::platform {

// Starts measuring the RAM high-water marks: newlib never gives heap back,
// and the main stack's free space is painted, from the floor that no section
// uses up to 256 bytes below the stack pointer. Call it first in main(),
// before anything else could use the stack deeper or take heap. It is never
// inlined, so it paints below its own frame.
[[gnu::noinline]] void start_memory_marks();

// The RAM in use and the high-water marks since start_memory_marks().
core::MemoryMarks memory_marks();

// Why the chip last reset: "watchdog" after a timeout of a watchdog that
// watchdog_enable() armed, "reboot" after any other watchdog reset, then
// "run_pin", "debugger", "glitch", "brown_out" or "power_on", else
// "unknown". Read it once at boot, before anything could arm the watchdog.
std::string_view read_reset_reason();

}  // namespace picoloco::adapters::platform
