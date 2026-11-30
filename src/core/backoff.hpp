#pragma once

#include <cstdint>

namespace picoloco::core {

// The single retry policy (AD-11). The n-th consecutive failure waits a
// jittered delay in [max(1 s, d/2), d], where d = min(60 s, 1 s * 2^(n-1)).
// A success resets it.
class Backoff {
 public:
  static constexpr std::uint32_t kMinDelayMs = 1000;
  static constexpr std::uint32_t kMaxDelayMs = 60000;

  // Records one more consecutive failure and returns how long to wait before
  // retrying. `random` supplies the jitter (e.g. from mg_random()).
  [[nodiscard]] std::uint32_t next_delay_ms(std::uint32_t random);

  // A success: the next failure waits kMinDelayMs again.
  void reset() { failures_ = 0; }

  // Consecutive failures since the last reset; saturates instead of wrapping.
  std::uint32_t failures() const { return failures_; }

 private:
  std::uint32_t failures_ = 0;
};

}  // namespace picoloco::core
