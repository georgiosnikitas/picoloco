#include "core/config_boot.hpp"

#include <cstdint>
#include <limits>
#include <optional>
#include <string>

#include <gtest/gtest.h>

#include "core/config_record.hpp"

namespace picoloco::core {
namespace {

ConfigRecord::Generation generation_of(std::uint8_t seed) {
  ConfigRecord::Generation generation{};
  generation.fill(seed);
  return generation;
}

ProvisionedConfig compiled_config(std::uint8_t generation_seed, const std::string& token) {
  ProvisionedConfig config;
  EXPECT_TRUE(config.wifi_ssid.assign("home-net"));
  EXPECT_TRUE(config.wifi_password.assign("wifi-pass"));
  EXPECT_TRUE(config.client_id.assign("client"));
  EXPECT_TRUE(config.refresh_token.assign(token));
  config.generation = generation_of(generation_seed);
  return config;
}

std::optional<ConfigRecord> stored(std::uint32_t sequence, std::uint8_t generation_seed,
                                   const std::string& token) {
  ConfigRecord record;
  record.sequence = sequence;
  record.generation = generation_of(generation_seed);
  EXPECT_TRUE(record.refresh_token.assign(token));
  return record;
}

// The record a planned write would leave in flash.
ConfigRecord programmed(const RecordWrite& write) {
  const std::optional<ConfigRecord> record = decode_record(write.bytes);
  EXPECT_TRUE(record.has_value());
  return record.value_or(ConfigRecord{});
}

constexpr std::optional<ConfigRecord> kInvalid = std::nullopt;

TEST(ConfigBootTest, TwoValidSlotsSelectTheHigherSequence) {
  EXPECT_EQ(select_active_slot(stored(4, 1, "a"), stored(5, 1, "b")), ConfigSlot::kB);
  EXPECT_EQ(select_active_slot(stored(7, 1, "a"), stored(6, 1, "b")), ConfigSlot::kA);

  const BootConfig boot =
      resolve_boot_config(compiled_config(1, "compiled"), stored(4, 1, "token-a"), stored(5, 1, "token-b"));
  EXPECT_EQ(boot.active_slot, ConfigSlot::kB);
  EXPECT_EQ(boot.active_sequence, 5u);
  EXPECT_EQ(boot.config.refresh_token.expose(), "token-b");
  EXPECT_FALSE(boot.must_write);
}

TEST(ConfigBootTest, TornNewerSlotLeavesThePreviousRecordActive) {
  const BootConfig boot = resolve_boot_config(compiled_config(1, "compiled"), stored(4, 1, "token-a"), kInvalid);

  EXPECT_EQ(boot.active_slot, ConfigSlot::kA);
  EXPECT_EQ(boot.active_sequence, 4u);
  EXPECT_EQ(boot.config.refresh_token.expose(), "token-a");
  EXPECT_FALSE(boot.must_write);
}

TEST(ConfigBootTest, TornSlotALeavesTheRecordInSlotBActive) {
  const BootConfig boot = resolve_boot_config(compiled_config(1, "compiled"), kInvalid, stored(5, 1, "token-b"));

  EXPECT_EQ(boot.active_slot, ConfigSlot::kB);
  EXPECT_EQ(boot.active_sequence, 5u);
  EXPECT_EQ(boot.config.refresh_token.expose(), "token-b");
  EXPECT_FALSE(boot.must_write);
}

TEST(ConfigBootTest, EqualSequencesSelectSlotA) {
  EXPECT_EQ(select_active_slot(stored(5, 1, "a"), stored(5, 1, "b")), ConfigSlot::kA);
}

TEST(ConfigBootTest, NoValidSlotWritesTheCompiledValuesToSlotAWithSequenceOne) {
  const ProvisionedConfig compiled = compiled_config(3, "compiled");
  EXPECT_FALSE(select_active_slot(kInvalid, kInvalid).has_value());

  const BootConfig boot = resolve_boot_config(compiled, kInvalid, kInvalid);
  EXPECT_FALSE(boot.active_slot.has_value());
  EXPECT_TRUE(boot.must_write);
  EXPECT_EQ(boot.config.refresh_token.expose(), "compiled");

  const std::optional<RecordWrite> write = plan_record_write(
      boot.active_slot, boot.active_sequence, boot.config.generation, boot.config.refresh_token.expose());
  ASSERT_TRUE(write.has_value());
  EXPECT_EQ(write->slot, ConfigSlot::kA);
  EXPECT_EQ(write->sequence, 1u);
  const ConfigRecord record = programmed(*write);
  EXPECT_EQ(record.sequence, 1u);
  EXPECT_EQ(record.generation, compiled.generation);
  EXPECT_EQ(record.refresh_token.expose(), "compiled");
}

TEST(ConfigBootTest, ChangedGenerationUsesTheCompiledValuesAndWritesTheOtherSlot) {
  const ProvisionedConfig compiled = compiled_config(1, "compiled-token");

  const BootConfig boot = resolve_boot_config(compiled, stored(4, 9, "stored-token"), kInvalid);
  EXPECT_TRUE(boot.must_write);
  EXPECT_EQ(boot.config.refresh_token.expose(), "compiled-token");
  EXPECT_EQ(boot.config.wifi_ssid.expose(), "home-net");
  EXPECT_EQ(boot.config.generation, compiled.generation);
  EXPECT_EQ(boot.active_slot, ConfigSlot::kA);
  EXPECT_EQ(boot.active_sequence, 4u);

  const std::optional<RecordWrite> write = plan_record_write(
      boot.active_slot, boot.active_sequence, boot.config.generation, boot.config.refresh_token.expose());
  ASSERT_TRUE(write.has_value());
  EXPECT_EQ(write->slot, ConfigSlot::kB);
  EXPECT_EQ(write->sequence, 5u);
  const ConfigRecord record = programmed(*write);
  EXPECT_EQ(record.sequence, 5u);
  EXPECT_EQ(record.generation, compiled.generation);
  EXPECT_EQ(record.refresh_token.expose(), "compiled-token");
}

TEST(ConfigBootTest, MatchingGenerationKeepsTheStoredTokenWithoutAWrite) {
  const BootConfig boot =
      resolve_boot_config(compiled_config(1, "compiled-token"), stored(4, 1, "stored-token"), kInvalid);

  EXPECT_FALSE(boot.must_write);
  EXPECT_EQ(boot.config.refresh_token.expose(), "stored-token");
  EXPECT_EQ(boot.config.client_id.expose(), "client");
  EXPECT_EQ(boot.active_sequence, 4u);
}

TEST(ConfigBootTest, MatchingGenerationWithoutAValidRecordIsTreatedAsChanged) {
  const ProvisionedConfig compiled = compiled_config(1, "compiled-token");
  std::optional<ConfigRecord::Bytes> torn = encode_record(4, compiled.generation, "stored-token");
  ASSERT_TRUE(torn.has_value());
  (*torn)[100] ^= 0x01;

  const BootConfig boot = resolve_boot_config(compiled, decode_record(*torn), kInvalid);
  EXPECT_TRUE(boot.must_write);
  EXPECT_FALSE(boot.active_slot.has_value());
  EXPECT_EQ(boot.config.refresh_token.expose(), "compiled-token");
}

TEST(ConfigBootTest, PersistWritesTheNextSequenceToTheOtherSlot) {
  const std::string token(ProvisionedConfig::kRefreshTokenCapacity, 'r');

  const std::optional<RecordWrite> write = plan_record_write(ConfigSlot::kA, 9, generation_of(1), token);
  ASSERT_TRUE(write.has_value());
  EXPECT_EQ(write->slot, ConfigSlot::kB);
  EXPECT_EQ(write->sequence, 10u);
  const ConfigRecord record = programmed(*write);
  EXPECT_EQ(record.sequence, 10u);
  EXPECT_EQ(record.generation, generation_of(1));
  EXPECT_EQ(record.refresh_token.expose(), token);

  const std::optional<RecordWrite> next = plan_record_write(ConfigSlot::kB, 10, generation_of(1), "next");
  ASSERT_TRUE(next.has_value());
  EXPECT_EQ(next->slot, ConfigSlot::kA);
  EXPECT_EQ(next->sequence, 11u);
}

TEST(ConfigBootTest, PersistRefusesATokenOver512Bytes) {
  const std::string token(ProvisionedConfig::kRefreshTokenCapacity + 1, 'r');
  EXPECT_FALSE(plan_record_write(ConfigSlot::kA, 9, generation_of(1), token).has_value());
}

TEST(ConfigBootTest, PersistRefusesWhenTheSequenceCannotAdvance) {
  const std::uint32_t max = std::numeric_limits<std::uint32_t>::max();
  EXPECT_FALSE(plan_record_write(ConfigSlot::kA, max, generation_of(1), "token").has_value());
}

}  // namespace
}  // namespace picoloco::core
