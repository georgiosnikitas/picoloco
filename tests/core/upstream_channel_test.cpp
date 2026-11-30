#include "core/upstream_channel.hpp"

#include <gtest/gtest.h>

namespace picoloco::core {
namespace {

using Begin = UpstreamChannel::Begin;

TEST(UpstreamChannelTest, RefusesUntilTimeIsTrusted) {
  UpstreamChannel channel;
  EXPECT_EQ(channel.begin(false, 0), Begin::kNotTrusted);
  EXPECT_EQ(channel.begin(true, 0), Begin::kOpen);
}

TEST(UpstreamChannelTest, SequentialRequestsReuseOneConnection) {
  UpstreamChannel channel;
  ASSERT_EQ(channel.begin(true, 0), Begin::kOpen);
  ASSERT_TRUE(channel.complete());
  ASSERT_EQ(channel.begin(true, 100), Begin::kReuse);
  ASSERT_TRUE(channel.complete());
  EXPECT_EQ(channel.begin(true, 200), Begin::kReuse);
}

TEST(UpstreamChannelTest, AllowsOneOutstandingRequest) {
  UpstreamChannel channel;
  ASSERT_EQ(channel.begin(true, 0), Begin::kOpen);
  EXPECT_EQ(channel.begin(true, 1), Begin::kBusy);
  ASSERT_TRUE(channel.complete());
  EXPECT_EQ(channel.begin(true, 2), Begin::kReuse);
}

TEST(UpstreamChannelTest, DeadlineIsExactlyTenSecondsAfterAcceptance) {
  UpstreamChannel channel;
  ASSERT_EQ(channel.begin(true, 5000), Begin::kOpen);
  EXPECT_FALSE(channel.expire(14999));
  EXPECT_TRUE(channel.expire(15000));
  EXPECT_FALSE(channel.expire(15000));
  EXPECT_FALSE(channel.expire(99999));
}

TEST(UpstreamChannelTest, ReusedConnectionDeadlineRunsFromTheNewAcceptance) {
  UpstreamChannel channel;
  ASSERT_EQ(channel.begin(true, 0), Begin::kOpen);
  ASSERT_TRUE(channel.complete());
  ASSERT_EQ(channel.begin(true, 9000), Begin::kReuse);
  EXPECT_FALSE(channel.expire(18999));
  EXPECT_TRUE(channel.expire(19000));
}

TEST(UpstreamChannelTest, TimeoutReportsOnceAndClosesTheConnection) {
  UpstreamChannel channel;
  ASSERT_EQ(channel.begin(true, 0), Begin::kOpen);
  ASSERT_TRUE(channel.expire(10000));
  EXPECT_EQ(channel.begin(true, 10001), Begin::kBusy);  // No second connection while closing.
  EXPECT_FALSE(channel.complete());                     // A late response is no second outcome,
  EXPECT_FALSE(channel.closed());                       // and neither is the close.
  EXPECT_EQ(channel.begin(true, 10002), Begin::kOpen);
}

TEST(UpstreamChannelTest, CloseFailsTheOutstandingRequestOnce) {
  UpstreamChannel channel;
  ASSERT_EQ(channel.begin(true, 0), Begin::kOpen);
  EXPECT_TRUE(channel.closed());
  EXPECT_FALSE(channel.expire(10000));
  EXPECT_FALSE(channel.complete());
  EXPECT_EQ(channel.begin(true, 20000), Begin::kOpen);
}

TEST(UpstreamChannelTest, IdleCloseFailsNothingAndReopensLazily) {
  UpstreamChannel channel;
  ASSERT_EQ(channel.begin(true, 0), Begin::kOpen);
  ASSERT_TRUE(channel.complete());
  EXPECT_FALSE(channel.closed());
  EXPECT_EQ(channel.begin(true, 1), Begin::kOpen);
}

TEST(UpstreamChannelTest, UnsolicitedResponseClosesTheConnection) {
  UpstreamChannel channel;
  ASSERT_EQ(channel.begin(true, 0), Begin::kOpen);
  ASSERT_TRUE(channel.complete());
  EXPECT_FALSE(channel.complete());  // For example, an idle 408.
  EXPECT_EQ(channel.begin(true, 1), Begin::kBusy);
  EXPECT_FALSE(channel.closed());
  EXPECT_EQ(channel.begin(true, 2), Begin::kOpen);
}

TEST(UpstreamChannelTest, AbandonedConnectionIsNotReused) {
  UpstreamChannel channel;
  ASSERT_EQ(channel.begin(true, 0), Begin::kOpen);
  ASSERT_TRUE(channel.complete());
  channel.abandon();  // For example, the server sent "Connection: close".
  EXPECT_EQ(channel.begin(true, 1), Begin::kBusy);
  EXPECT_FALSE(channel.closed());
  EXPECT_EQ(channel.begin(true, 2), Begin::kOpen);
}

}  // namespace
}  // namespace picoloco::core
