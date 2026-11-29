#include "core/status.hpp"

#include <gtest/gtest.h>

namespace picoloco::core {
namespace {

TEST(StatusTest, NamesMatchApiVocabulary) {
  EXPECT_EQ(to_string(Status::kStarting), "starting");
  EXPECT_EQ(to_string(Status::kUnprovisioned), "unprovisioned");
  EXPECT_EQ(to_string(Status::kOffline), "offline");
  EXPECT_EQ(to_string(Status::kSpotifyUnavailable), "spotify_unavailable");
  EXPECT_EQ(to_string(Status::kAuthExpired), "auth_expired");
  EXPECT_EQ(to_string(Status::kRateLimited), "rate_limited");
  EXPECT_EQ(to_string(Status::kIdle), "idle");
  EXPECT_EQ(to_string(Status::kNoActiveDevice), "no_active_device");
  EXPECT_EQ(to_string(Status::kPaused), "paused");
  EXPECT_EQ(to_string(Status::kPlaying), "playing");
}

TEST(StatusTest, IsUsableAtCompileTime) {
  static_assert(to_string(Status::kUnprovisioned) == "unprovisioned");
}

}  // namespace
}  // namespace picoloco::core
