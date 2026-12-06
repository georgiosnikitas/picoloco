#include "core/time_sync.hpp"

#include <cstdint>

#include <gtest/gtest.h>

namespace picoloco::core {
namespace {

constexpr std::uint64_t kSixHoursMs = 6ULL * 60 * 60 * 1000;

TEST(TimeSyncTest, FirstAttemptIsDueAtBootAndOnlySuccessLatchesTrust) {
  TimeSync sync;
  EXPECT_FALSE(sync.trusted());
  ASSERT_TRUE(sync.attempt_due(0));
  EXPECT_TRUE(sync.in_flight());
  EXPECT_FALSE(sync.trusted());
  sync.succeeded(250);
  EXPECT_FALSE(sync.in_flight());
  EXPECT_TRUE(sync.trusted());
}

TEST(TimeSyncTest, AtMostOneAttemptIsInFlight) {
  TimeSync sync;
  ASSERT_TRUE(sync.attempt_due(0));
  EXPECT_FALSE(sync.attempt_due(0));
  EXPECT_FALSE(sync.attempt_due(10 * kSixHoursMs));
}

TEST(TimeSyncTest, NextAttemptIsDueExactlySixHoursAfterEachSuccess) {
  TimeSync sync;
  ASSERT_TRUE(sync.attempt_due(1000));
  sync.succeeded(1500);
  EXPECT_FALSE(sync.attempt_due(1500 + kSixHoursMs - 1));
  ASSERT_TRUE(sync.attempt_due(1500 + kSixHoursMs));
  sync.succeeded(1700 + kSixHoursMs);
  EXPECT_FALSE(sync.attempt_due(1700 + 2 * kSixHoursMs - 1));
  EXPECT_TRUE(sync.attempt_due(1700 + 2 * kSixHoursMs));
}

TEST(TimeSyncTest, FailedAttemptsRetryWithBackoffAndStayUntrusted) {
  TimeSync sync;
  ASSERT_TRUE(sync.attempt_due(0));
  sync.failed(3000, 0);  // First failure: 1 s.
  EXPECT_FALSE(sync.trusted());
  EXPECT_FALSE(sync.attempt_due(3999));
  ASSERT_TRUE(sync.attempt_due(4000));
  sync.failed(7000, 1000);  // Second failure: the top of [1 s, 2 s].
  EXPECT_FALSE(sync.attempt_due(8999));
  EXPECT_TRUE(sync.attempt_due(9000));
}

TEST(TimeSyncTest, FailedResyncKeepsTrustAndSuccessResetsBackoff) {
  TimeSync sync;
  ASSERT_TRUE(sync.attempt_due(0));
  sync.succeeded(0);
  ASSERT_TRUE(sync.attempt_due(kSixHoursMs));
  sync.failed(kSixHoursMs, 0);
  EXPECT_TRUE(sync.trusted());
  ASSERT_TRUE(sync.attempt_due(kSixHoursMs + 1000));
  sync.failed(kSixHoursMs + 1000, 1000);  // Second failure: 2 s.
  ASSERT_TRUE(sync.attempt_due(kSixHoursMs + 3000));
  sync.succeeded(kSixHoursMs + 3000);
  ASSERT_TRUE(sync.attempt_due(2 * kSixHoursMs + 3000));
  sync.failed(2 * kSixHoursMs + 3000, 1000);  // First failure again: 1 s.
  EXPECT_TRUE(sync.attempt_due(2 * kSixHoursMs + 4000));
}

TEST(TimeSyncTest, RetryStateCountsTheFailuresSinceTheLastSuccess) {
  TimeSync sync;
  EXPECT_EQ(sync.retry_state().failures, 0U);
  EXPECT_EQ(sync.retry_state().next_attempt_ms, 0U);
  ASSERT_TRUE(sync.attempt_due(0));
  sync.failed(3000, 0);
  EXPECT_EQ(sync.retry_state().failures, 1U);
  EXPECT_EQ(sync.retry_state().next_attempt_ms, 4000U);
  ASSERT_TRUE(sync.attempt_due(4000));
  sync.failed(7000, 1000);
  EXPECT_EQ(sync.retry_state().failures, 2U);
  EXPECT_EQ(sync.retry_state().next_attempt_ms, 9000U);
  ASSERT_TRUE(sync.attempt_due(9000));
  sync.succeeded(9500);
  EXPECT_EQ(sync.retry_state().failures, 0U);
  EXPECT_EQ(sync.retry_state().next_attempt_ms, 9500 + kSixHoursMs);
}

TEST(TimeSyncTest, OutcomesWithoutAnAttemptAreIgnored) {
  TimeSync sync;
  sync.succeeded(0);
  EXPECT_FALSE(sync.trusted());
  sync.failed(0, 0);
  EXPECT_TRUE(sync.attempt_due(0));
}

}  // namespace
}  // namespace picoloco::core
