#include "core/upstream_scheduler.hpp"

#include <cstdint>
#include <string_view>

#include <gtest/gtest.h>

#include "core/provisioned_config.hpp"
#include "core/token_manager.hpp"

namespace picoloco::core {
namespace {

using Answer = UpstreamScheduler::Answer;
using Kind = TokenManager::Reply::Kind;
using Next = UpstreamScheduler::Next;
using Renewal = TokenManager::Renewal;

constexpr std::string_view kAccess = "access-1";

ProvisionedConfig complete_config() {
  ProvisionedConfig config;
  EXPECT_TRUE(config.wifi_ssid.assign("ssid"));
  EXPECT_TRUE(config.wifi_password.assign("password"));
  EXPECT_TRUE(config.client_id.assign("client"));
  EXPECT_TRUE(config.refresh_token.assign("refresh-1"));
  return config;
}

TokenManager::Reply granted() {
  TokenManager::Reply reply;
  reply.kind = Kind::kGranted;
  reply.access_token = kAccess;
  reply.expires_in_s = 3600;
  return reply;
}

TokenManager::Reply of_kind(Kind kind) {
  TokenManager::Reply reply;
  reply.kind = kind;
  return reply;
}

class UpstreamSchedulerTest : public ::testing::Test {
 protected:
  // One renewal, sent and answered at `now_ms`.
  Renewal refresh(const TokenManager::Reply& reply, std::uint64_t now_ms) {
    EXPECT_EQ(scheduler_.next(now_ms, true), Next::kRefresh);
    scheduler_.refresh_sent(now_ms);
    EXPECT_EQ(scheduler_.next(now_ms, true), Next::kWait);
    return scheduler_.refresh_finished(reply, now_ms, 0);
  }

  // A request that got a 401 on its first attempt, now held.
  void hold_a_request(std::uint64_t now_ms) {
    ASSERT_EQ(refresh(granted(), 0), Renewal::kRenewed);
    ASSERT_EQ(scheduler_.next(now_ms, true), Next::kRequest);
    scheduler_.request_sent();
    ASSERT_EQ(scheduler_.request_answered(401), Answer::kAwaitRefresh);
    ASSERT_TRUE(scheduler_.holding());
  }

  TokenManager tokens_{complete_config()};
  UpstreamScheduler scheduler_{tokens_};
};

TEST_F(UpstreamSchedulerTest, RefreshGoesFirstAndOnlyOneThingIsInFlight) {
  EXPECT_EQ(scheduler_.next(0, false), Next::kRefresh);
  ASSERT_EQ(refresh(granted(), 0), Renewal::kRenewed);
  EXPECT_EQ(scheduler_.next(1, false), Next::kWait);
  ASSERT_EQ(scheduler_.next(1, true), Next::kRequest);

  scheduler_.request_sent();
  EXPECT_EQ(scheduler_.next(1, true), Next::kWait);
  EXPECT_EQ(scheduler_.next(3300 * 1000, true), Next::kWait);  // Even with a renewal due.
  EXPECT_EQ(scheduler_.request_answered(200), Answer::kDone);
  EXPECT_EQ(scheduler_.next(2, true), Next::kRequest);
  EXPECT_EQ(scheduler_.next(3300 * 1000, true), Next::kRefresh);
}

TEST_F(UpstreamSchedulerTest, WaitsWithoutARefreshToken) {
  ProvisionedConfig incomplete = complete_config();
  ASSERT_TRUE(incomplete.client_id.assign(""));
  TokenManager tokens(incomplete);
  const UpstreamScheduler scheduler(tokens);
  EXPECT_EQ(scheduler.next(0, true), Next::kWait);
  EXPECT_EQ(scheduler.next(24 * 3600 * 1000ULL, true), Next::kWait);
}

TEST_F(UpstreamSchedulerTest, FailedFirstRenewalLeavesNothingToAuthorizeWithUntilItsRetry) {
  ASSERT_EQ(refresh(of_kind(Kind::kFailed), 0), Renewal::kFailed);
  EXPECT_EQ(scheduler_.next(999, true), Next::kWait);
  EXPECT_EQ(scheduler_.next(1000, true), Next::kRefresh);
}

TEST_F(UpstreamSchedulerTest, RenewalRetriesAreJittered) {
  ASSERT_EQ(refresh(of_kind(Kind::kFailed), 0), Renewal::kFailed);  // Waits exactly 1 s.
  ASSERT_EQ(scheduler_.next(1000, false), Next::kRefresh);
  scheduler_.refresh_sent(1000);
  // The second failure waits the top of [1 s, 2 s].
  ASSERT_EQ(scheduler_.refresh_finished(of_kind(Kind::kFailed), 1000, 1000), Renewal::kFailed);
  EXPECT_EQ(scheduler_.next(2999, false), Next::kWait);
  EXPECT_EQ(scheduler_.next(3000, false), Next::kRefresh);
}

TEST_F(UpstreamSchedulerTest, WaitsForTheRestOfTheBootOnceLatched) {
  ASSERT_EQ(refresh(of_kind(Kind::kInvalidGrant), 0), Renewal::kAuthExpired);
  EXPECT_EQ(scheduler_.next(0, true), Next::kWait);
  EXPECT_EQ(scheduler_.next(24 * 3600 * 1000ULL, true), Next::kWait);
}

TEST_F(UpstreamSchedulerTest, FirstAttempt401GetsOneRefreshThenOneReplay) {
  hold_a_request(1000);
  EXPECT_TRUE(tokens_.access_token().empty());
  EXPECT_EQ(scheduler_.next(1000, true), Next::kRefresh);
  ASSERT_EQ(refresh(granted(), 1000), Renewal::kRenewed);
  EXPECT_TRUE(scheduler_.holding());

  // The replay goes before any new request.
  ASSERT_EQ(scheduler_.next(1000, true), Next::kReplay);
  ASSERT_EQ(scheduler_.next(1000, false), Next::kReplay);
  scheduler_.request_sent();
  EXPECT_FALSE(scheduler_.holding());
  EXPECT_EQ(scheduler_.next(1000, true), Next::kWait);

  // A 401 on the replay is final.
  EXPECT_EQ(scheduler_.request_answered(401), Answer::kDone);
  EXPECT_FALSE(scheduler_.holding());
  EXPECT_TRUE(tokens_.access_token().matches(kAccess));
  EXPECT_EQ(scheduler_.next(1000, true), Next::kRequest);

  // The next request is a first attempt again.
  scheduler_.request_sent();
  EXPECT_EQ(scheduler_.request_answered(401), Answer::kAwaitRefresh);
}

TEST_F(UpstreamSchedulerTest, HeldRequestIsDroppedWhenTheRefreshFails) {
  hold_a_request(1000);
  ASSERT_EQ(refresh(of_kind(Kind::kFailed), 1000), Renewal::kFailed);
  EXPECT_FALSE(scheduler_.holding());
  EXPECT_EQ(scheduler_.next(1000, true), Next::kWait);
  ASSERT_EQ(refresh(granted(), 2000), Renewal::kRenewed);
  EXPECT_EQ(scheduler_.next(2000, true), Next::kRequest);
}

TEST_F(UpstreamSchedulerTest, HeldRequestIsDroppedWhenAuthorizationExpires) {
  hold_a_request(1000);
  ASSERT_EQ(refresh(of_kind(Kind::kInvalidGrant), 1000), Renewal::kAuthExpired);
  EXPECT_FALSE(scheduler_.holding());
  EXPECT_EQ(scheduler_.next(1000, true), Next::kWait);
}

TEST_F(UpstreamSchedulerTest, HeldRequestIsDroppedWhenRateLimited) {
  hold_a_request(1000);
  TokenManager::Reply reply = of_kind(Kind::kRateLimited);
  reply.retry_after_s = 5;
  ASSERT_EQ(refresh(reply, 1000), Renewal::kRateLimited);
  EXPECT_FALSE(scheduler_.holding());
}

TEST_F(UpstreamSchedulerTest, FailedRequestFreesTheSlot) {
  ASSERT_EQ(refresh(granted(), 0), Renewal::kRenewed);
  scheduler_.request_sent();
  scheduler_.request_failed();
  EXPECT_FALSE(scheduler_.holding());
  EXPECT_EQ(scheduler_.next(1, true), Next::kRequest);
}

TEST_F(UpstreamSchedulerTest, FailedReplayEndsTheRequest) {
  hold_a_request(1000);
  ASSERT_EQ(refresh(granted(), 1000), Renewal::kRenewed);
  ASSERT_EQ(scheduler_.next(1000, true), Next::kReplay);
  scheduler_.request_sent();
  scheduler_.request_failed();
  EXPECT_FALSE(scheduler_.holding());
  EXPECT_EQ(scheduler_.next(1000, true), Next::kRequest);
  scheduler_.request_sent();
  EXPECT_EQ(scheduler_.request_answered(401), Answer::kAwaitRefresh);
}

TEST_F(UpstreamSchedulerTest, OtherAnswersAreDone) {
  ASSERT_EQ(refresh(granted(), 0), Renewal::kRenewed);
  for (const int status : {200, 204, 400, 403, 404, 429, 500, 503}) {
    scheduler_.request_sent();
    EXPECT_EQ(scheduler_.request_answered(status), Answer::kDone) << status;
    EXPECT_FALSE(scheduler_.holding());
    EXPECT_TRUE(tokens_.access_token().matches(kAccess));
  }
}

}  // namespace
}  // namespace picoloco::core
