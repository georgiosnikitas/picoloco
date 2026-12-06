// The Authorization header line for Web API requests, and the lines that
// may follow it.

#include "adapters/spotify/bearer_header.hpp"

#include <algorithm>
#include <cstddef>
#include <string>
#include <string_view>

#include <gtest/gtest.h>

#include "core/token_manager.hpp"

namespace picoloco::adapters::spotify {
namespace {

using AccessToken = core::TokenManager::AccessToken;

AccessToken token_of(std::string_view value) {
  AccessToken token;
  EXPECT_TRUE(token.assign(value));
  return token;
}

bool all_zero(const BearerHeader& buffer) {
  return std::all_of(buffer.begin(), buffer.end(), [](char c) { return c == '\0'; });
}

TEST(BearerHeaderTest, IsOneHeaderLineWithTheToken) {
  BearerHeader buffer{};
  const std::string_view header =
      build_bearer_header(token_of("fake-access-token-marker-1"), buffer);
  EXPECT_EQ(header, "Authorization: Bearer fake-access-token-marker-1\r\n");
  EXPECT_EQ(header.data(), buffer.data());
}

TEST(BearerHeaderTest, ExtraLinesFollowTheBearerLine) {
  BearerHeader buffer{};
  const std::string_view header =
      build_bearer_header(token_of("fake-access-token-marker-1"), buffer, kJsonContentType);
  EXPECT_EQ(header,
            "Authorization: Bearer fake-access-token-marker-1\r\n"
            "Content-Type: application/json\r\n");
  EXPECT_EQ(header.data(), buffer.data());
  EXPECT_TRUE(std::all_of(buffer.begin() + static_cast<std::ptrdiff_t>(header.size()), buffer.end(),
                          [](char c) { return c == '\0'; }));
}

TEST(BearerHeaderTest, LongestTokenFitsExactlyWithTheJsonLine) {
  BearerHeader buffer{};
  const std::string token(AccessToken::kCapacity, 'x');
  const std::string_view header = build_bearer_header(token_of(token), buffer, kJsonContentType);
  EXPECT_EQ(header.size(), kBearerHeaderCapacity);
  EXPECT_EQ(header, "Authorization: Bearer " + token + "\r\n" + std::string(kJsonContentType));
  EXPECT_EQ(build_bearer_header(token_of(token), buffer),
            "Authorization: Bearer " + token + "\r\n");
}

TEST(BearerHeaderTest, ExtraLinesThatDoNotFitGiveNoHeaderAndAZeroedBuffer) {
  BearerHeader buffer{};
  const std::string token(AccessToken::kCapacity, 'x');
  const std::string lines = std::string(kJsonContentType) + "X: y\r\n";
  EXPECT_TRUE(build_bearer_header(token_of(token), buffer, lines).empty());
  EXPECT_TRUE(all_zero(buffer));
}

TEST(BearerHeaderTest, EmptyTokenGivesNoHeaderAndAZeroedBuffer) {
  BearerHeader buffer{};
  ASSERT_FALSE(build_bearer_header(token_of("fake-access-token-marker-1"), buffer).empty());
  EXPECT_TRUE(build_bearer_header(AccessToken{}, buffer).empty());
  EXPECT_TRUE(all_zero(buffer));

  // With extra lines too: they never go out without the bearer line.
  ASSERT_FALSE(
      build_bearer_header(token_of("fake-access-token-marker-1"), buffer, kJsonContentType)
          .empty());
  EXPECT_TRUE(build_bearer_header(AccessToken{}, buffer, kJsonContentType).empty());
  EXPECT_TRUE(all_zero(buffer));
}

TEST(BearerHeaderTest, AShorterTokenLeavesNothingOfALongerOne) {
  BearerHeader buffer{};
  ASSERT_FALSE(build_bearer_header(token_of(std::string(200, 'x')), buffer).empty());
  const std::string_view header = build_bearer_header(token_of("short"), buffer);
  EXPECT_EQ(header, "Authorization: Bearer short\r\n");
  EXPECT_TRUE(std::all_of(buffer.begin() + static_cast<std::ptrdiff_t>(header.size()), buffer.end(),
                          [](char c) { return c == '\0'; }));
}

}  // namespace
}  // namespace picoloco::adapters::spotify
