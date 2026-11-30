#pragma once

#include <cstdint>

namespace picoloco::ports {

// Monotonic milliseconds since boot: the time base for every deadline.
class Clock {
 public:
  virtual ~Clock() = default;

  virtual std::uint64_t now_ms() const = 0;

 protected:
  Clock() = default;
  Clock(const Clock&) = default;
  Clock& operator=(const Clock&) = default;
};

}  // namespace picoloco::ports
