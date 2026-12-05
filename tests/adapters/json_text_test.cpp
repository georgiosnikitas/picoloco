// Decoding JSON string tokens into fixed-capacity UTF-8 text, and the token
// helpers shared by the Spotify endpoints.

#include "adapters/spotify/json_text.hpp"

#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <string>
#include <string_view>

#include <gtest/gtest.h>

#include "core/fixed_string.hpp"

namespace picoloco::adapters::spotify {
namespace {

using Text = core::FixedString<32>;

// U+FFFD, the replacement character.
constexpr std::string_view kReplacement = "\xEF\xBF\xBD";

std::optional<std::string> decoded(std::string_view token) {
  Text text;
  if (!decode_json_text(token, text)) {
    EXPECT_TRUE(text.empty());
    return std::nullopt;
  }
  EXPECT_EQ(json_text_size(token), text.size()) << token;
  return std::string(text.view());
}

TEST(JsonTextTest, PlainTextDecodesToItself) {
  EXPECT_EQ(decoded(R"("Placeholder Title")"), "Placeholder Title");
  EXPECT_EQ(decoded(R"("")"), "");
}

TEST(JsonTextTest, QuotesBackslashesAndSlashesAreUnescaped) {
  EXPECT_EQ(decoded(R"("say \"hi\"")"), R"(say "hi")");
  EXPECT_EQ(decoded(R"("back\\slash")"), R"(back\slash)");
  EXPECT_EQ(decoded(R"("a\/b")"), "a/b");
}

TEST(JsonTextTest, UnicodeEscapesBecomeUtf8) {
  EXPECT_EQ(decoded(R"("caf\u00e9")"), "caf\xC3\xA9");
  EXPECT_EQ(decoded(R"("caf\u00E9")"), "caf\xC3\xA9");
  EXPECT_EQ(decoded(R"("\u20ac")"), "\xE2\x82\xAC");
  EXPECT_EQ(decoded(R"("x\u0041y")"), "xAy");
}

TEST(JsonTextTest, SurrogatePairsBecomeOneCharacter) {
  EXPECT_EQ(decoded(R"("\ud83d\ude00")"), "\xF0\x9F\x98\x80");
  EXPECT_EQ(decoded(R"("a\uD83C\uDFB5b")"), "a\xF0\x9F\x8E\xB5" "b");
}

TEST(JsonTextTest, LoneSurrogatesBecomeTheReplacementCharacter) {
  const std::string replacement(kReplacement);
  EXPECT_EQ(decoded(R"("\ud83d")"), replacement);
  EXPECT_EQ(decoded(R"("\ude00x")"), replacement + "x");
  EXPECT_EQ(decoded(R"("\ud83dx")"), replacement + "x");
  // A high surrogate followed by an escape that is not a low surrogate: the
  // escape still decodes on its own.
  EXPECT_EQ(decoded(R"("\ud83d\u0041")"), replacement + "A");
  EXPECT_EQ(decoded(R"("\ud83d\ud83d\ude00")"), replacement + "\xF0\x9F\x98\x80");
  EXPECT_EQ(decoded(R"("\ud83d\n")"), replacement + " ");
}

TEST(JsonTextTest, ControlCharactersBecomeSpaces) {
  EXPECT_EQ(decoded(R"("a\nb\tc\rd\be\ff")"), "a b c d e f");
  EXPECT_EQ(decoded(R"("\u0000\u001f\u007f\u0020")"), "    ");
  EXPECT_EQ(decoded(std::string("\"raw\x01\x1f\x7f\"")), "raw   ");
  EXPECT_EQ(decoded(std::string("\"nul\0nul\"", 9)), "nul nul");
}

TEST(JsonTextTest, RawUtf8PassesThrough) {
  EXPECT_EQ(decoded("\"Bj\xC3\xB6rk \xF0\x9F\x98\x80\""), "Bj\xC3\xB6rk \xF0\x9F\x98\x80");
}

TEST(JsonTextTest, LongTextIsCutAtACharacterBoundary) {
  // 31 ASCII bytes, then a 4-byte character that does not fit in 32.
  const std::string token = "\"" + std::string(31, 'a') + R"(\ud83d\ude00b")";
  Text text;
  EXPECT_TRUE(decode_json_text(token, text));
  EXPECT_EQ(text.view(), std::string(31, 'a'));
  EXPECT_EQ(json_text_size(token), 36U);

  // A raw multibyte character is cut the same way.
  EXPECT_TRUE(decode_json_text("\"" + std::string(30, 'a') + "\xE2\x82\xAC\"", text));
  EXPECT_EQ(text.view(), std::string(30, 'a'));

  // Escapes are decoded before the cut, so they never split.
  EXPECT_TRUE(decode_json_text("\"" + std::string(31, 'a') + R"(\u00e9")", text));
  EXPECT_EQ(text.view(), std::string(31, 'a'));
  EXPECT_TRUE(decode_json_text("\"" + std::string(31, 'a') + R"(\"x")", text));
  EXPECT_EQ(text.view(), std::string(31, 'a') + "\"");
}

TEST(JsonTextTest, OtherTokensAreRejected) {
  for (const std::string_view token : {"", "null", "true", "42", "{}", "[]", "\"", "unquoted",
                                       "\"open", "close\""}) {
    EXPECT_FALSE(decoded(token)) << token;
    EXPECT_FALSE(json_text_size(token)) << token;
  }
}

TEST(JsonTextTest, MalformedEscapesAreRejected) {
  for (const std::string_view token :
       {R"("\x")", R"("\u12")", R"("\u12g4")", R"("\uzzzz")", R"("trailing\")",
        R"("\ud83d\uzzzz")", R"("bad \q escape")", R"("in"side")"}) {
    EXPECT_FALSE(decoded(token)) << token;
  }
}

TEST(JsonTextTest, MalformedEscapePastTheCutIsStillRejected) {
  Text text;
  EXPECT_FALSE(decode_json_text("\"" + std::string(40, 'a') + R"(\q")", text));
  EXPECT_TRUE(text.empty());
}

TEST(JsonTextTest, AppendAddsToTheTextAndLeavesItAloneOnFailure) {
  Text text;
  ASSERT_TRUE(text.assign("Artist One"));
  ASSERT_TRUE(text.append(", "));
  EXPECT_TRUE(append_json_text(R"("Artist \"Two\"")", text));
  EXPECT_EQ(text.view(), R"(Artist One, Artist "Two")");
  EXPECT_FALSE(append_json_text(R"("bad \q")", text));
  EXPECT_FALSE(append_json_text("null", text));
  EXPECT_EQ(text.view(), R"(Artist One, Artist "Two")");
}

TEST(JsonTextTest, StringTextIsTheRawTextBetweenTheQuotes) {
  EXPECT_EQ(string_text(R"("a\"b")"), R"(a\"b)");
  EXPECT_EQ(string_text(R"("")"), "");
  EXPECT_FALSE(string_text("null"));
  EXPECT_FALSE(string_text("\""));
}

TEST(JsonTextTest, DigitsParseAndSaturate) {
  EXPECT_EQ(parse_digits("0", 3), 0U);
  EXPECT_EQ(parse_digits("100", 3), 100U);
  EXPECT_FALSE(parse_digits("1000", 3));
  EXPECT_FALSE(parse_digits("", 3));
  EXPECT_FALSE(parse_digits("-1", 3));
  EXPECT_FALSE(parse_digits("1.5", 3));
  EXPECT_FALSE(parse_digits("null", 9));
  EXPECT_EQ(parse_digits("99999999999", std::numeric_limits<std::size_t>::max()),
            std::numeric_limits<std::uint32_t>::max());
}

TEST(JsonTextTest, TokensAreFoundByPath) {
  const std::string json = R"({"a":{"b":[1,"two",null]},"c":"x"})";
  EXPECT_EQ(json_token(std::string_view(json), "$.a.b[1]"), R"("two")");
  EXPECT_EQ(json_token(std::string_view(json), "$.a.b[2]"), "null");
  EXPECT_EQ(json_token(mg_str_n(json.data(), json.size()), "$.c"), R"("x")");
  EXPECT_EQ(json_token(std::string_view(json), "$.missing"), "");
  EXPECT_EQ(json_token(std::string_view("{broken"), "$.a"), "");
  EXPECT_EQ(view_of(mg_str_n(nullptr, 0)), "");
}

}  // namespace
}  // namespace picoloco::adapters::spotify
