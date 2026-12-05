#include "core/fixed_string.hpp"

#include <cstddef>
#include <string>
#include <string_view>

#include <gtest/gtest.h>

namespace picoloco::core {
namespace {

// "é" (2 bytes), "€" (3 bytes) and "😀" (4 bytes) in UTF-8.
constexpr std::string_view kTwoByte = "\xC3\xA9";
constexpr std::string_view kThreeByte = "\xE2\x82\xAC";
constexpr std::string_view kFourByte = "\xF0\x9F\x98\x80";

TEST(FixedStringTest, StartsEmptyAndNulTerminated) {
  const FixedString<4> text;
  EXPECT_TRUE(text.empty());
  EXPECT_EQ(text.size(), 0U);
  EXPECT_EQ(text.view(), "");
  EXPECT_EQ(text.c_str()[0], '\0');
}

TEST(FixedStringTest, AssignAndAppendKeepEverythingThatFits) {
  FixedString<8> text;
  EXPECT_TRUE(text.assign("abc"));
  EXPECT_TRUE(text.append("de"));
  EXPECT_EQ(text.view(), "abcde");
  EXPECT_EQ(std::string(text.c_str()), "abcde");
  EXPECT_TRUE(text.append("fgh"));
  EXPECT_EQ(text.view(), "abcdefgh");
  EXPECT_EQ(text.c_str()[8], '\0');

  EXPECT_TRUE(text.assign("x"));
  EXPECT_EQ(text.view(), "x");
  EXPECT_EQ(std::string(text.c_str()), "x");
}

TEST(FixedStringTest, AsciiIsCutAtTheCapacity) {
  FixedString<4> text;
  EXPECT_FALSE(text.assign("abcdef"));
  EXPECT_EQ(text.view(), "abcd");
  EXPECT_EQ(text.c_str()[4], '\0');
  EXPECT_FALSE(text.append("z"));
  EXPECT_EQ(text.view(), "abcd");
}

TEST(FixedStringTest, CutNeverSplitsAMultibyteSequence) {
  for (const std::string_view sequence : {kTwoByte, kThreeByte, kFourByte}) {
    // With room for every partial length of the sequence, none of it is
    // kept; with room for all of it, all of it is.
    for (std::size_t partial = 0; partial < sequence.size(); ++partial) {
      SCOPED_TRACE(testing::Message() << sequence.size() << "-byte sequence, room for " << partial);
      FixedString<8> text;
      ASSERT_TRUE(text.assign(std::string(8 - partial, 'a')));
      EXPECT_FALSE(text.append(std::string(sequence) + "b"));
      EXPECT_EQ(text.view(), std::string(8 - partial, 'a'));
      EXPECT_EQ(text.c_str()[text.size()], '\0');
    }
    FixedString<8> text;
    ASSERT_TRUE(text.assign(std::string(8 - sequence.size(), 'a')));
    EXPECT_FALSE(text.append(std::string(sequence) + "b"));
    EXPECT_EQ(text.view(), std::string(8 - sequence.size(), 'a') + std::string(sequence));
  }
}

TEST(FixedStringTest, CutKeepsWholeCharactersBeforeTheBoundary) {
  FixedString<10> text;
  const std::string mixed = std::string(kFourByte) + std::string(kThreeByte) +
                            std::string(kTwoByte) + std::string(kFourByte);
  EXPECT_FALSE(text.assign(mixed));
  EXPECT_EQ(text.view(), std::string(kFourByte) + std::string(kThreeByte) + std::string(kTwoByte));
}

TEST(FixedStringTest, ClearEmptiesInPlace) {
  FixedString<4> text;
  ASSERT_TRUE(text.assign("abcd"));
  text.clear();
  EXPECT_TRUE(text.empty());
  EXPECT_EQ(text.view(), "");
  EXPECT_EQ(text.c_str()[0], '\0');
}

TEST(FixedStringTest, EqualityComparesTheText) {
  FixedString<8> a;
  FixedString<8> b;
  EXPECT_TRUE(a == b);
  ASSERT_TRUE(a.assign("same"));
  EXPECT_FALSE(a == b);
  ASSERT_TRUE(b.assign("same!"));
  EXPECT_FALSE(a == b);
  ASSERT_TRUE(b.assign("same"));
  EXPECT_TRUE(a == b);
  EXPECT_TRUE(a == std::string_view("same"));
  EXPECT_FALSE(a == std::string_view("Same"));
}

}  // namespace
}  // namespace picoloco::core
