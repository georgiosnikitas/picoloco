#pragma once

#include <cstdint>

#include "core/backoff.hpp"
#include "core/retry_state.hpp"

namespace picoloco::core {

// SNTP schedule (AD-7). The first attempt is due at boot and the next one 6 h
// after each success; a failure retries after a Backoff delay. At most one
// attempt is in flight. The first success latches trust for the rest of the
// boot, and upstream TLS may start only once time is trusted.
class TimeSync {
 public:
  static constexpr std::uint64_t kResyncPeriodMs = 6ULL * 60 * 60 * 1000;

  // True when an attempt should start now; it is then in flight.
  [[nodiscard]] bool attempt_due(std::uint64_t now_ms);

  // End the in-flight attempt; both are ignored when none is in flight.
  void succeeded(std::uint64_t now_ms);
  void failed(std::uint64_t now_ms, std::uint32_t random);

  bool in_flight() const { return in_flight_; }
  bool trusted() const { return trusted_; }

  // The failures since the last success, and when the next attempt is due.
  RetryState retry_state() const { return {backoff_.failures(), next_attempt_ms_}; }

 private:
  Backoff backoff_;
  std::uint64_t next_attempt_ms_ = 0;
  bool in_flight_ = false;
  bool trusted_ = false;
};

}  // namespace picoloco::core
