#include "core/time_sync.hpp"

namespace picoloco::core {

bool TimeSync::attempt_due(std::uint64_t now_ms) {
  if (in_flight_ || now_ms < next_attempt_ms_) {
    return false;
  }
  in_flight_ = true;
  return true;
}

void TimeSync::succeeded(std::uint64_t now_ms) {
  if (!in_flight_) {
    return;
  }
  in_flight_ = false;
  trusted_ = true;
  backoff_.reset();
  next_attempt_ms_ = now_ms + kResyncPeriodMs;
}

void TimeSync::failed(std::uint64_t now_ms, std::uint32_t random) {
  if (!in_flight_) {
    return;
  }
  in_flight_ = false;
  next_attempt_ms_ = now_ms + backoff_.next_delay_ms(random);
}

}  // namespace picoloco::core
