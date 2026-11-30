#include "core/backoff.hpp"

#include <cstdint>
#include <limits>

#include <gtest/gtest.h>

namespace picoloco::core {
namespace {

constexpr std::uint32_t kMaxRandom = std::numeric_limits<std::uint32_t>::max();

// The delay chosen for the n-th consecutive failure (n >= 1).
std::uint32_t delay_for_failure(std::uint32_t n, std::uint32_t random) {
  Backoff backoff;
  for (std::uint32_t i = 1; i < n; ++i) {
    static_cast<void>(backoff.next_delay_ms(kMaxRandom));
  }
  return backoff.next_delay_ms(random);
}

struct Window {
  std::uint32_t failure;
  std::uint32_t floor_ms;
  std::uint32_t ceiling_ms;
};

// [max(1 s, d/2), d] with d = min(60 s, 1 s * 2^(n-1)).
TEST(BackoffTest, NthFailureWaitsWithinItsJitterWindow) {
  constexpr Window kWindows[] = {
      {1, 1000, 1000},   {2, 1000, 2000},   {3, 2000, 4000},   {4, 4000, 8000},
      {5, 8000, 16000},  {6, 16000, 32000}, {7, 30000, 60000}, {8, 30000, 60000},
  };
  for (const Window& window : kWindows) {
    SCOPED_TRACE(window.failure);
    const std::uint32_t span = window.ceiling_ms - window.floor_ms;
    EXPECT_EQ(delay_for_failure(window.failure, 0), window.floor_ms);
    EXPECT_EQ(delay_for_failure(window.failure, span), window.ceiling_ms);
    EXPECT_EQ(delay_for_failure(window.failure, span + 1), window.floor_ms);
    const std::uint32_t any = delay_for_failure(window.failure, kMaxRandom);
    EXPECT_GE(any, window.floor_ms);
    EXPECT_LE(any, window.ceiling_ms);
  }
}

TEST(BackoffTest, SuccessResetsToOneSecond) {
  Backoff backoff;
  for (int i = 0; i < 5; ++i) {
    static_cast<void>(backoff.next_delay_ms(kMaxRandom));
  }
  backoff.reset();
  EXPECT_EQ(backoff.failures(), 0u);
  EXPECT_EQ(backoff.next_delay_ms(kMaxRandom), 1000u);
}

TEST(BackoffTest, LongFailureRunsStayCappedWithoutOverflow) {
  Backoff backoff;
  constexpr std::uint32_t kFailures = 100000;
  for (std::uint32_t n = 1; n <= kFailures; ++n) {
    const std::uint32_t delay = backoff.next_delay_ms(n * 2654435761u);
    ASSERT_GE(delay, n >= 7 ? 30000u : 1000u) << "failure " << n;
    ASSERT_LE(delay, 60000u) << "failure " << n;
  }
  EXPECT_EQ(backoff.failures(), kFailures);
  EXPECT_EQ(backoff.next_delay_ms(0), 30000u);
  EXPECT_EQ(backoff.next_delay_ms(30000), 60000u);
}

}  // namespace
}  // namespace picoloco::core
