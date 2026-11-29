#include "core/secret.hpp"

#include <string_view>

#include <gtest/gtest.h>

namespace picoloco::core {
namespace {

TEST(SecretTest, StartsEmpty) {
  const Secret<8> secret;
  EXPECT_TRUE(secret.empty());
  EXPECT_EQ(secret.expose(), "");
}

TEST(SecretTest, AssignStoresExactBytes) {
  Secret<8> secret;
  constexpr std::string_view kValue("a\0\"\\?\xC3\xA9", 7);
  ASSERT_TRUE(secret.assign(kValue));
  EXPECT_FALSE(secret.empty());
  EXPECT_EQ(secret.expose(), kValue);
}

TEST(SecretTest, AcceptsValueAtCapacity) {
  Secret<4> secret;
  ASSERT_TRUE(secret.assign("abcd"));
  EXPECT_EQ(secret.expose(), "abcd");
}

TEST(SecretTest, RejectsOverCapacityAndIsLeftEmpty) {
  Secret<4> secret;
  ASSERT_TRUE(secret.assign("abc"));
  EXPECT_FALSE(secret.assign("abcde"));
  EXPECT_TRUE(secret.empty());
  EXPECT_EQ(secret.expose(), "");
}

TEST(SecretTest, ShorterReassignReplacesValue) {
  Secret<8> secret;
  ASSERT_TRUE(secret.assign("longer"));
  ASSERT_TRUE(secret.assign("ab"));
  EXPECT_EQ(secret.expose(), "ab");
}

TEST(SecretTest, AssigningEmptyClears) {
  Secret<8> secret;
  ASSERT_TRUE(secret.assign("value"));
  ASSERT_TRUE(secret.assign(""));
  EXPECT_TRUE(secret.empty());
}

}  // namespace
}  // namespace picoloco::core
