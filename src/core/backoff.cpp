#include "core/backoff.hpp"

#include <algorithm>
#include <limits>

namespace picoloco::core {

std::uint32_t Backoff::next_delay_ms(std::uint32_t random) {
  if (failures_ < std::numeric_limits<std::uint32_t>::max()) {
    ++failures_;
  }
  // Double from the minimum once per earlier failure, stopping at the cap so
  // a large count can never overflow.
  std::uint32_t ceiling = kMinDelayMs;
  for (std::uint32_t n = 1; n < failures_ && ceiling < kMaxDelayMs; ++n) {
    ceiling *= 2;
  }
  ceiling = std::min(ceiling, kMaxDelayMs);
  const std::uint32_t floor = std::max(ceiling / 2, kMinDelayMs);
  return floor + random % (ceiling - floor + 1);
}

}  // namespace picoloco::core
