#include "core/config_record.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>

namespace picoloco::core {
namespace {

constexpr std::size_t kMagicOffset = 0;
constexpr std::size_t kLayoutVersionOffset = 4;
constexpr std::size_t kTokenLengthOffset = 6;
constexpr std::size_t kSequenceOffset = 8;
constexpr std::size_t kGenerationOffset = 12;
constexpr std::size_t kTokenOffset = kGenerationOffset + ProvisionedConfig::kGenerationSize;
constexpr std::size_t kCrcOffset = kTokenOffset + ProvisionedConfig::kRefreshTokenCapacity;
static_assert(kCrcOffset + sizeof(std::uint32_t) == ConfigRecord::kSize,
              "the record fields must fill exactly ConfigRecord::kSize bytes");

template <typename T>
void store_le(ConfigRecord::Bytes& bytes, std::size_t offset, T value) {
  for (std::size_t i = 0; i < sizeof(T); ++i) {
    bytes[offset + i] = static_cast<std::uint8_t>(value >> (8 * i));
  }
}

template <typename T>
T load_le(std::span<const std::uint8_t> bytes, std::size_t offset) {
  std::uint32_t value = 0;
  for (std::size_t i = 0; i < sizeof(T); ++i) {
    value |= static_cast<std::uint32_t>(bytes[offset + i]) << (8 * i);
  }
  return static_cast<T>(value);
}

}  // namespace

std::uint32_t crc32(std::span<const std::uint8_t> bytes) {
  std::uint32_t crc = 0xFFFFFFFFu;
  for (const std::uint8_t byte : bytes) {
    crc ^= byte;
    for (int bit = 0; bit < 8; ++bit) {
      crc = (crc & 1u) != 0 ? (crc >> 1) ^ 0xEDB88320u : crc >> 1;
    }
  }
  return ~crc;
}

std::optional<ConfigRecord::Bytes> encode_record(std::uint32_t sequence,
                                                 const ConfigRecord::Generation& generation,
                                                 std::string_view refresh_token) {
  // Every path returns `record`, so it is built in place rather than copied.
  std::optional<ConfigRecord::Bytes> record;
  if (refresh_token.size() > ProvisionedConfig::kRefreshTokenCapacity) {
    return record;
  }
  ConfigRecord::Bytes& bytes = record.emplace();
  store_le(bytes, kMagicOffset, ConfigRecord::kMagic);
  store_le(bytes, kLayoutVersionOffset, ConfigRecord::kLayoutVersion);
  store_le(bytes, kTokenLengthOffset, static_cast<std::uint16_t>(refresh_token.size()));
  store_le(bytes, kSequenceOffset, sequence);
  std::copy(generation.begin(), generation.end(), bytes.begin() + kGenerationOffset);
  std::transform(refresh_token.begin(), refresh_token.end(), bytes.begin() + kTokenOffset,
                 [](char c) { return static_cast<std::uint8_t>(c); });
  store_le(bytes, kCrcOffset, crc32(std::span<const std::uint8_t>(bytes).first(kCrcOffset)));
  return record;
}

std::optional<ConfigRecord> decode_record(std::span<const std::uint8_t> bytes) {
  if (bytes.size() != ConfigRecord::kSize ||
      load_le<std::uint32_t>(bytes, kMagicOffset) != ConfigRecord::kMagic ||
      load_le<std::uint16_t>(bytes, kLayoutVersionOffset) != ConfigRecord::kLayoutVersion) {
    return std::nullopt;
  }
  const std::uint16_t token_length = load_le<std::uint16_t>(bytes, kTokenLengthOffset);
  if (token_length > ProvisionedConfig::kRefreshTokenCapacity ||
      load_le<std::uint32_t>(bytes, kCrcOffset) != crc32(bytes.first(kCrcOffset))) {
    return std::nullopt;
  }

  ConfigRecord record;
  record.sequence = load_le<std::uint32_t>(bytes, kSequenceOffset);
  std::copy_n(bytes.begin() + kGenerationOffset, record.generation.size(), record.generation.begin());
  const auto* token = reinterpret_cast<const char*>(bytes.data() + kTokenOffset);
  if (!record.refresh_token.assign(std::string_view(token, token_length))) {
    return std::nullopt;
  }
  return record;
}

}  // namespace picoloco::core
