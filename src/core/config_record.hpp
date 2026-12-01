#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>

#include "core/provisioned_config.hpp"
#include "core/secret.hpp"

namespace picoloco::core {

// One record of the A/B config store (AD-8). Little-endian layout, in order:
// magic u32, layout version u16, token length u16, sequence u32, generation
// (32 bytes), refresh token (512 bytes, zero-padded past its length) and the
// IEEE 802.3 CRC-32 of the preceding 556 bytes.
struct ConfigRecord {
  static constexpr std::uint32_t kMagic = 0x50434C43;
  static constexpr std::uint16_t kLayoutVersion = 1;
  static constexpr std::size_t kSize = 560;

  using Bytes = std::array<std::uint8_t, kSize>;
  using Generation = decltype(ProvisionedConfig::generation);

  std::uint32_t sequence = 0;
  Generation generation{};
  Secret<ProvisionedConfig::kRefreshTokenCapacity> refresh_token;
};

// IEEE 802.3 CRC-32: reflected polynomial 0xEDB88320, initial value and final
// XOR 0xFFFFFFFF.
std::uint32_t crc32(std::span<const std::uint8_t> bytes);

// The token arrives as plain bytes so that only adapters call Secret::expose().
// nullopt when it exceeds the 512-byte token field.
std::optional<ConfigRecord::Bytes> encode_record(std::uint32_t sequence,
                                                 const ConfigRecord::Generation& generation,
                                                 std::string_view refresh_token);

// nullopt unless `bytes` is exactly one record with the expected magic and
// layout version, a token length of at most 512 and a matching CRC-32.
std::optional<ConfigRecord> decode_record(std::span<const std::uint8_t> bytes);

}  // namespace picoloco::core
