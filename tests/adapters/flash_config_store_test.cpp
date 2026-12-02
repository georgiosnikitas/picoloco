#include "adapters/store/flash_config_store.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <string>
#include <string_view>

#include <gtest/gtest.h>

#include "core/config_record.hpp"
#include "core/provisioned_config.hpp"
#include "core/secret.hpp"
#include "fakes/fake_flash.hpp"
#include "pico/flash.h"

namespace picoloco::adapters::store {
namespace {

using core::ConfigRecord;
using core::ProvisionedConfig;
using RefreshToken = core::Secret<ProvisionedConfig::kRefreshTokenCapacity>;
using tests::fake_flash;
using tests::FakeFlash;

constexpr std::uint32_t kSlotA = 0x3FD000;
constexpr std::uint32_t kSlotB = 0x3FE000;
// The last sector, which the RP2350-E10 block in every UF2 can erase. Earlier
// builds kept slot B there.
constexpr std::uint32_t kE10Sector = 0x3FF000;
constexpr std::size_t kImageSize = 768;

ConfigRecord::Generation generation_of(std::uint8_t seed) {
  ConfigRecord::Generation generation{};
  generation.fill(seed);
  return generation;
}

RefreshToken token_of(std::string_view value) {
  RefreshToken token;
  EXPECT_TRUE(token.assign(value));
  return token;
}

ProvisionedConfig compiled_config(std::uint8_t generation_seed, std::string_view token) {
  ProvisionedConfig config;
  EXPECT_TRUE(config.wifi_ssid.assign("home-net"));
  EXPECT_TRUE(config.wifi_password.assign("wifi-pass"));
  EXPECT_TRUE(config.client_id.assign("client"));
  EXPECT_TRUE(config.refresh_token.assign(token));
  config.generation = generation_of(generation_seed);
  return config;
}

// Leaves a record in the slot, as an earlier boot would have.
void store_record(std::uint32_t slot, std::uint32_t sequence, std::uint8_t generation_seed,
                  std::string_view token) {
  const std::optional<ConfigRecord::Bytes> bytes =
      core::encode_record(sequence, generation_of(generation_seed), token);
  ASSERT_TRUE(bytes.has_value());
  std::copy(bytes->begin(), bytes->end(), fake_flash().bytes(slot, bytes->size()).begin());
}

std::optional<ConfigRecord> read_record(std::uint32_t slot) {
  return core::decode_record(fake_flash().bytes(slot, ConfigRecord::kSize));
}

std::uint32_t sequence_in(std::uint32_t slot) {
  const std::optional<ConfigRecord> record = read_record(slot);
  EXPECT_TRUE(record.has_value());
  return record ? record->sequence : 0;
}

bool erased(std::uint32_t slot, std::size_t from = 0) {
  const auto sector = fake_flash().bytes(slot + from, FakeFlash::kSectorSize - from);
  return std::all_of(sector.begin(), sector.end(), [](std::uint8_t byte) { return byte == 0xFF; });
}

class FlashConfigStoreTest : public ::testing::Test {
 protected:
  void SetUp() override { fake_flash().reset(); }
  // Every erase and program ran inside flash_safe_execute, on whole sectors and pages.
  void TearDown() override { EXPECT_EQ(fake_flash().misuse_count(), 0); }
};

TEST_F(FlashConfigStoreTest, ErasedFlashStoresTheCompiledValuesInSlotA) {
  const ProvisionedConfig compiled = compiled_config(1, "compiled-token");

  const FlashConfigStore store(compiled);

  EXPECT_FALSE(store.boot_write_failed());
  EXPECT_EQ(store.config().refresh_token.expose(), "compiled-token");
  const std::optional<ConfigRecord> record = read_record(kSlotA);
  ASSERT_TRUE(record.has_value());
  EXPECT_EQ(record->sequence, 1u);
  EXPECT_EQ(record->generation, compiled.generation);
  EXPECT_EQ(record->refresh_token.expose(), "compiled-token");
  EXPECT_EQ(fake_flash().erase_count(), 1);
  EXPECT_EQ(fake_flash().program_count(), 1);
  EXPECT_EQ(fake_flash().last_program_offset(), kSlotA);
  EXPECT_EQ(fake_flash().last_program_size(), kImageSize);
  EXPECT_TRUE(erased(kSlotA, ConfigRecord::kSize));
  EXPECT_TRUE(erased(kSlotB));
  EXPECT_TRUE(erased(kE10Sector));
}

TEST_F(FlashConfigStoreTest, ChangedGenerationStoresTheCompiledValuesInTheOtherSlot) {
  store_record(kSlotA, 4, 9, "stale-token");
  const ProvisionedConfig compiled = compiled_config(1, "compiled-token");

  const FlashConfigStore store(compiled);

  EXPECT_FALSE(store.boot_write_failed());
  EXPECT_EQ(store.config().refresh_token.expose(), "compiled-token");
  EXPECT_EQ(store.config().generation, compiled.generation);
  const std::optional<ConfigRecord> record = read_record(kSlotB);
  ASSERT_TRUE(record.has_value());
  EXPECT_EQ(record->sequence, 5u);
  EXPECT_EQ(record->generation, compiled.generation);
  EXPECT_EQ(record->refresh_token.expose(), "compiled-token");
  EXPECT_EQ(sequence_in(kSlotA), 4u);
}

TEST_F(FlashConfigStoreTest, MatchingGenerationUsesTheNewestStoredTokenWithoutWriting) {
  store_record(kSlotA, 4, 1, "older-token");
  store_record(kSlotB, 5, 1, "rotated-token");

  const FlashConfigStore store(compiled_config(1, "compiled-token"));

  EXPECT_FALSE(store.boot_write_failed());
  EXPECT_EQ(store.config().refresh_token.expose(), "rotated-token");
  EXPECT_EQ(store.config().client_id.expose(), "client");
  EXPECT_EQ(fake_flash().erase_count(), 0);
  EXPECT_EQ(fake_flash().program_count(), 0);
}

// Earlier builds kept slot A at 0x3FE000, where slot B is now. The record
// format is unchanged, so such a record still counts.
TEST_F(FlashConfigStoreTest, EarlierLayoutRecordStaysInEffectAsSlotB) {
  store_record(kSlotB, 7, 1, "saved-token");

  FlashConfigStore store(compiled_config(1, "compiled-token"));

  EXPECT_FALSE(store.boot_write_failed());
  EXPECT_EQ(store.config().refresh_token.expose(), "saved-token");
  EXPECT_EQ(fake_flash().erase_count(), 0);
  EXPECT_EQ(fake_flash().program_count(), 0);

  ASSERT_TRUE(store.persist_refresh_token(token_of("rotated-token")));
  EXPECT_EQ(fake_flash().last_program_offset(), kSlotA);
  const std::optional<ConfigRecord> record = read_record(kSlotA);
  ASSERT_TRUE(record.has_value());
  EXPECT_EQ(record->sequence, 8u);
  EXPECT_EQ(record->refresh_token.expose(), "rotated-token");
  EXPECT_EQ(sequence_in(kSlotB), 7u);
}

TEST_F(FlashConfigStoreTest, RecordInTheE10SectorIsIgnoredAndNeverWritten) {
  store_record(kSlotB, 4, 1, "saved-token");
  store_record(kE10Sector, 5, 1, "e10-token");

  FlashConfigStore store(compiled_config(1, "compiled-token"));

  EXPECT_FALSE(store.boot_write_failed());
  EXPECT_EQ(store.config().refresh_token.expose(), "saved-token");
  EXPECT_EQ(fake_flash().program_count(), 0);

  ASSERT_TRUE(store.persist_refresh_token(token_of("rotated-token")));
  EXPECT_EQ(sequence_in(kSlotA), 5u);
  ASSERT_TRUE(store.persist_refresh_token(token_of("next-token")));
  EXPECT_EQ(sequence_in(kSlotB), 6u);

  const std::optional<ConfigRecord> untouched = read_record(kE10Sector);
  ASSERT_TRUE(untouched.has_value());
  EXPECT_EQ(untouched->sequence, 5u);
  EXPECT_EQ(untouched->refresh_token.expose(), "e10-token");
  EXPECT_TRUE(erased(kE10Sector, ConfigRecord::kSize));
}

TEST_F(FlashConfigStoreTest, FailedBootWriteKeepsTheCompiledValuesAndReportsIt) {
  store_record(kSlotA, 4, 9, "stale-token");
  fake_flash().fail_next_safe_execute(PICO_ERROR_NOT_PERMITTED);

  const FlashConfigStore store(compiled_config(1, "compiled-token"));

  EXPECT_TRUE(store.boot_write_failed());
  EXPECT_EQ(store.config().refresh_token.expose(), "compiled-token");
  EXPECT_EQ(fake_flash().erase_count(), 0);
  EXPECT_EQ(sequence_in(kSlotA), 4u);
  EXPECT_TRUE(erased(kSlotB));
}

TEST_F(FlashConfigStoreTest, TornWriteLeavesThePreviousRecordAfterReboot) {
  store_record(kSlotA, 4, 1, "saved-token");
  const ProvisionedConfig compiled = compiled_config(1, "compiled-token");
  {
    FlashConfigStore store(compiled);
    fake_flash().cut_power_during_next_program();
    EXPECT_FALSE(store.persist_refresh_token(token_of("rotated-token")));
    EXPECT_EQ(store.config().refresh_token.expose(), "saved-token");
  }
  EXPECT_FALSE(read_record(kSlotB).has_value());

  const FlashConfigStore rebooted(compiled);

  EXPECT_FALSE(rebooted.boot_write_failed());
  EXPECT_EQ(rebooted.config().refresh_token.expose(), "saved-token");
}

TEST_F(FlashConfigStoreTest, TornWriteIntoSlotALeavesSlotBAfterReboot) {
  store_record(kSlotB, 5, 1, "saved-token");
  const ProvisionedConfig compiled = compiled_config(1, "compiled-token");
  {
    FlashConfigStore store(compiled);
    fake_flash().cut_power_during_next_program();
    EXPECT_FALSE(store.persist_refresh_token(token_of("rotated-token")));
    EXPECT_EQ(fake_flash().last_program_offset(), kSlotA);
  }
  EXPECT_FALSE(read_record(kSlotA).has_value());

  const FlashConfigStore rebooted(compiled);

  EXPECT_FALSE(rebooted.boot_write_failed());
  EXPECT_EQ(rebooted.config().refresh_token.expose(), "saved-token");
  EXPECT_EQ(sequence_in(kSlotB), 5u);
}

TEST_F(FlashConfigStoreTest, PersistWritesTheNextSequenceToTheOtherSlot) {
  store_record(kSlotA, 9, 1, "saved-token");
  FlashConfigStore store(compiled_config(1, "compiled-token"));
  const std::string token(ProvisionedConfig::kRefreshTokenCapacity, 'r');

  ASSERT_TRUE(store.persist_refresh_token(token_of(token)));
  EXPECT_EQ(store.config().refresh_token.expose(), token);
  EXPECT_EQ(fake_flash().erase_count(), 1);
  const std::optional<ConfigRecord> record = read_record(kSlotB);
  ASSERT_TRUE(record.has_value());
  EXPECT_EQ(record->sequence, 10u);
  EXPECT_EQ(record->refresh_token.expose(), token);
  EXPECT_EQ(sequence_in(kSlotA), 9u);

  ASSERT_TRUE(store.persist_refresh_token(token_of("next-token")));
  EXPECT_EQ(sequence_in(kSlotA), 11u);
  EXPECT_TRUE(erased(kE10Sector));

  const FlashConfigStore rebooted(compiled_config(1, "compiled-token"));
  EXPECT_EQ(rebooted.config().refresh_token.expose(), "next-token");
}

TEST_F(FlashConfigStoreTest, PersistAcceptsTheEffectiveTokenItself) {
  store_record(kSlotA, 9, 1, "saved-token");
  FlashConfigStore store(compiled_config(1, "compiled-token"));

  ASSERT_TRUE(store.persist_refresh_token(store.config().refresh_token));
  EXPECT_EQ(store.config().refresh_token.expose(), "saved-token");
  EXPECT_EQ(sequence_in(kSlotB), 10u);
}

TEST_F(FlashConfigStoreTest, PersistRefusesAnEmptyTokenWithoutTouchingFlash) {
  store_record(kSlotA, 9, 1, "saved-token");
  FlashConfigStore store(compiled_config(1, "compiled-token"));

  EXPECT_FALSE(store.persist_refresh_token(RefreshToken()));
  EXPECT_EQ(store.config().refresh_token.expose(), "saved-token");
  EXPECT_EQ(fake_flash().erase_count(), 0);
  EXPECT_EQ(fake_flash().program_count(), 0);
}

TEST_F(FlashConfigStoreTest, PersistRefusesWhenTheSequenceCannotAdvance) {
  store_record(kSlotA, std::numeric_limits<std::uint32_t>::max(), 1, "saved-token");
  FlashConfigStore store(compiled_config(1, "compiled-token"));

  EXPECT_FALSE(store.persist_refresh_token(token_of("rotated-token")));
  EXPECT_EQ(store.config().refresh_token.expose(), "saved-token");
  EXPECT_EQ(fake_flash().erase_count(), 0);
  EXPECT_EQ(fake_flash().program_count(), 0);
}

}  // namespace
}  // namespace picoloco::adapters::store
