#include "core/config_record.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <gtest/gtest.h>

namespace picoloco::core {
namespace {

using Bytes = std::vector<std::uint8_t>;

constexpr std::size_t kLayoutVersionOffset = 4;
constexpr std::size_t kTokenLengthOffset = 6;
constexpr std::size_t kSequenceOffset = 8;
constexpr std::size_t kGenerationOffset = 12;
constexpr std::size_t kTokenOffset = 44;
constexpr std::size_t kCrcOffset = 556;

ConfigRecord::Generation test_generation() {
  ConfigRecord::Generation generation{};
  for (std::size_t i = 0; i < generation.size(); ++i) {
    generation[i] = static_cast<std::uint8_t>(0xA0 + i);
  }
  return generation;
}

Bytes encode(std::uint32_t sequence, std::string_view token) {
  const std::optional<ConfigRecord::Bytes> bytes = encode_record(sequence, test_generation(), token);
  EXPECT_TRUE(bytes.has_value());
  return bytes ? Bytes(bytes->begin(), bytes->end()) : Bytes(ConfigRecord::kSize, 0);
}

Bytes slice(const Bytes& bytes, std::size_t offset, std::size_t size) {
  return Bytes(bytes.begin() + static_cast<std::ptrdiff_t>(offset),
               bytes.begin() + static_cast<std::ptrdiff_t>(offset + size));
}

std::uint32_t load_u32(const Bytes& bytes, std::size_t offset) {
  return static_cast<std::uint32_t>(bytes[offset]) | static_cast<std::uint32_t>(bytes[offset + 1]) << 8 |
         static_cast<std::uint32_t>(bytes[offset + 2]) << 16 |
         static_cast<std::uint32_t>(bytes[offset + 3]) << 24;
}

void store_u16(Bytes& bytes, std::size_t offset, std::uint16_t value) {
  bytes[offset] = static_cast<std::uint8_t>(value);
  bytes[offset + 1] = static_cast<std::uint8_t>(value >> 8);
}

// Recomputes the CRC so that only the field under test is wrong.
void refresh_crc(Bytes& bytes) {
  const std::uint32_t crc = crc32(std::span<const std::uint8_t>(bytes.data(), kCrcOffset));
  for (std::size_t i = 0; i < 4; ++i) {
    bytes[kCrcOffset + i] = static_cast<std::uint8_t>(crc >> (8 * i));
  }
}

TEST(Crc32Test, MatchesTheIeeeCheckValue) {
  const std::string digits = "123456789";
  EXPECT_EQ(crc32(Bytes(digits.begin(), digits.end())), 0xCBF43926u);
}

TEST(ConfigRecordTest, EncodesTheLittleEndianLayout) {
  const Bytes bytes = encode(0x01020304, "tok");
  const ConfigRecord::Generation generation = test_generation();

  ASSERT_EQ(bytes.size(), 560u);
  EXPECT_EQ(slice(bytes, 0, 4), (Bytes{0x43, 0x4C, 0x43, 0x50}));
  EXPECT_EQ(slice(bytes, kLayoutVersionOffset, 2), (Bytes{0x01, 0x00}));
  EXPECT_EQ(slice(bytes, kTokenLengthOffset, 2), (Bytes{0x03, 0x00}));
  EXPECT_EQ(slice(bytes, kSequenceOffset, 4), (Bytes{0x04, 0x03, 0x02, 0x01}));
  EXPECT_EQ(slice(bytes, kGenerationOffset, 32), Bytes(generation.begin(), generation.end()));
  EXPECT_EQ(slice(bytes, kTokenOffset, 3), (Bytes{'t', 'o', 'k'}));
  EXPECT_EQ(slice(bytes, kTokenOffset + 3, 509), Bytes(509, 0));
  EXPECT_EQ(load_u32(bytes, kCrcOffset), crc32(std::span<const std::uint8_t>(bytes.data(), kCrcOffset)));
}

TEST(ConfigRecordTest, RoundTripDecodesToIdenticalFields) {
  const std::optional<ConfigRecord> decoded = decode_record(encode(42, "refresh-token-value"));

  ASSERT_TRUE(decoded.has_value());
  EXPECT_EQ(decoded->sequence, 42u);
  EXPECT_EQ(decoded->generation, test_generation());
  EXPECT_EQ(decoded->refresh_token.expose(), "refresh-token-value");
}

TEST(ConfigRecordTest, RoundTripKeepsAMaximumLengthToken) {
  const std::string token(ProvisionedConfig::kRefreshTokenCapacity, 'k');
  const std::optional<ConfigRecord> decoded = decode_record(encode(1, token));

  ASSERT_TRUE(decoded.has_value());
  EXPECT_EQ(decoded->refresh_token.expose(), token);
}

TEST(ConfigRecordTest, ErasedSectorIsInvalid) {
  EXPECT_FALSE(decode_record(Bytes(ConfigRecord::kSize, 0xFF)).has_value());
}

TEST(ConfigRecordTest, BadMagicIsInvalidEvenWithAFreshCrc) {
  Bytes bytes = encode(1, "token");
  bytes[0] ^= 0x01;
  refresh_crc(bytes);
  EXPECT_FALSE(decode_record(bytes).has_value());
}

TEST(ConfigRecordTest, BadLayoutVersionIsInvalidEvenWithAFreshCrc) {
  Bytes bytes = encode(1, "token");
  store_u16(bytes, kLayoutVersionOffset, 2);
  refresh_crc(bytes);
  EXPECT_FALSE(decode_record(bytes).has_value());
}

TEST(ConfigRecordTest, OneFlippedPayloadByteIsInvalid) {
  Bytes bytes = encode(7, "token");
  bytes[kTokenOffset + 1] ^= 0x10;
  EXPECT_FALSE(decode_record(bytes).has_value());
}

TEST(ConfigRecordTest, OversizeTokenLengthIsInvalidEvenWithAFreshCrc) {
  Bytes bytes = encode(1, "token");
  store_u16(bytes, kTokenLengthOffset, 513);
  refresh_crc(bytes);
  EXPECT_FALSE(decode_record(bytes).has_value());
}

TEST(ConfigRecordTest, WrongSizeIsInvalid) {
  Bytes bytes = encode(1, "token");
  bytes.pop_back();
  EXPECT_FALSE(decode_record(bytes).has_value());
}

}  // namespace
}  // namespace picoloco::core
