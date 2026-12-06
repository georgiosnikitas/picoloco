#pragma once

#include <cstdint>

namespace picoloco::core {

// Where one retry schedule stands, as GET /api/diag reports it (AD-11,
// AD-12): its consecutive failures since its last success, and when its next
// attempt may start. The time means something only while `failures` is
// above 0.
struct RetryState {
  std::uint32_t failures = 0;
  std::uint64_t next_attempt_ms = 0;
};

}  // namespace picoloco::core
