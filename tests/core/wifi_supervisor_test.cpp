#include "core/wifi_supervisor.hpp"

#include <cstdint>
#include <limits>

#include <gtest/gtest.h>

namespace picoloco::core {
namespace {

constexpr std::uint32_t kMaxRandom = std::numeric_limits<std::uint32_t>::max();

TEST(WifiSupervisorTest, JoinWithoutLinkTimesOutAfterThirtySeconds) {
  WifiSupervisor wifi;
  wifi.join_started(1000);
  EXPECT_FALSE(wifi.tick(30999, 0));
  EXPECT_FALSE(wifi.tick(31000, 0));  // Timed out: the first rejoin waits 1 s.
  EXPECT_FALSE(wifi.tick(31999, 0));
  EXPECT_TRUE(wifi.tick(32000, 0));
}

TEST(WifiSupervisorTest, FailedJoinsRejoinAfterGrowingBackoff) {
  WifiSupervisor wifi;
  wifi.join_started(0);
  wifi.disconnected(4000, 0);  // First failure: 1 s.
  EXPECT_FALSE(wifi.tick(4999, 0));
  ASSERT_TRUE(wifi.tick(5000, 0));
  wifi.join_started(5000);
  wifi.disconnected(6000, 1000);  // Second failure: the top of [1 s, 2 s].
  EXPECT_FALSE(wifi.tick(7999, 0));
  EXPECT_TRUE(wifi.tick(8000, 0));
}

TEST(WifiSupervisorTest, LinkStopsTheJoinTimeoutAndResetsBackoff) {
  WifiSupervisor wifi;
  wifi.join_started(0);
  wifi.disconnected(1000, 0);
  ASSERT_TRUE(wifi.tick(2000, 0));
  wifi.join_started(2000);
  wifi.disconnected(3000, 1000);
  ASSERT_TRUE(wifi.tick(5000, 0));
  wifi.join_started(5000);
  wifi.link_up();
  EXPECT_FALSE(wifi.tick(5000 + 3600000, 0));
  wifi.disconnected(9000000, kMaxRandom);  // Link lost: back to 1 s.
  EXPECT_FALSE(wifi.tick(9000999, 0));
  EXPECT_TRUE(wifi.tick(9001000, 0));
}

TEST(WifiSupervisorTest, LinkAfterAJoinTimeoutCancelsTheRejoin) {
  WifiSupervisor wifi;
  wifi.join_started(0);
  EXPECT_FALSE(wifi.tick(30000, 0));
  wifi.link_up();
  EXPECT_FALSE(wifi.tick(31000, 0));
}

TEST(WifiSupervisorTest, LateFailureWhileWaitingKeepsTheSchedule) {
  WifiSupervisor wifi;
  wifi.join_started(0);
  EXPECT_FALSE(wifi.tick(30000, 0));  // Rejoin due at 31 s.
  wifi.disconnected(30500, 0);        // The timed-out join also reports failure.
  EXPECT_TRUE(wifi.tick(31000, 0));
}

TEST(WifiSupervisorTest, RejoinThatCannotStartWaitsTheNextBackoff) {
  WifiSupervisor wifi;
  wifi.join_started(0);
  wifi.disconnected(1000, 0);  // First failure: 1 s.
  ASSERT_TRUE(wifi.tick(2000, 0));
  wifi.disconnected(2000, kMaxRandom);  // The rejoin could not start: [1 s, 2 s].
  EXPECT_FALSE(wifi.tick(2999, 0));
  EXPECT_TRUE(wifi.tick(4000, 0));
}

TEST(WifiSupervisorTest, RejoinsWaitBetweenOneAndSixtySeconds) {
  WifiSupervisor wifi;
  std::uint64_t now_ms = 0;
  for (std::uint32_t round = 0; round < 50; ++round) {
    SCOPED_TRACE(round);
    wifi.join_started(now_ms);
    wifi.disconnected(now_ms, kMaxRandom - round);
    EXPECT_FALSE(wifi.tick(now_ms + 999, 0));
    EXPECT_TRUE(wifi.tick(now_ms + 60000, 0));
    now_ms += 60000;
  }
}

}  // namespace
}  // namespace picoloco::core
