#include "adapters/store/compiled_config_store.hpp"

#include <cstdint>
#include <string>
#include <string_view>

#include <gtest/gtest.h>

#include "core/boot_status.hpp"

namespace picoloco::adapters::store {
namespace {

std::string hex(const core::ProvisionedConfig& config) {
  static constexpr char kDigits[] = "0123456789abcdef";
  std::string text;
  for (const std::uint8_t byte : config.generation) {
    text += kDigits[byte >> 4];
    text += kDigits[byte & 0x0F];
  }
  return text;
}

#if defined(PICOLOCO_TEST_CONFIG_EMPTY)

TEST(CompiledConfigStoreTest, MissingConfigLoadsEmptyValues) {
  const CompiledConfigStore store;
  EXPECT_TRUE(store.config().wifi_ssid.empty());
  EXPECT_TRUE(store.config().wifi_password.empty());
  EXPECT_TRUE(store.config().client_id.empty());
  EXPECT_TRUE(store.config().refresh_token.empty());
}

TEST(CompiledConfigStoreTest, MissingConfigBootsUnprovisioned) {
  const CompiledConfigStore store;
  EXPECT_EQ(core::boot_status(store.config()), core::Status::kUnprovisioned);
}

// SHA-256 of four zero-length frames (16 zero bytes).
TEST(CompiledConfigStoreTest, MissingConfigCarriesEmptyGeneration) {
  const CompiledConfigStore store;
  EXPECT_EQ(hex(store.config()),
            "374708fff7719dd5979ec875d56cd2286f6d3cf7ec317a3b25632aab28ec37bb");
}

#elif defined(PICOLOCO_TEST_CONFIG_SAMPLE)

// Must match tests/fixtures/config.local.sample byte for byte.
TEST(CompiledConfigStoreTest, SampleValuesArePreservedExactly) {
  const CompiledConfigStore store;
  EXPECT_EQ(store.config().wifi_ssid.expose(), std::string_view("FAKE \"ssid\" ?"));
  EXPECT_EQ(store.config().wifi_password.expose(), std::string_view("fake\\pass=word?\?="));
  EXPECT_EQ(store.config().client_id.expose(),
            std::string_view("fake-client-id-caf"
                             "\xC3\xA9"));
  EXPECT_EQ(store.config().refresh_token.expose(),
            std::string_view("fake-refresh-token-"
                             "\xCE\xA9\xCE\xBC\xCE\xAD\xCE\xB3\xCE\xB1"
                             "-"
                             "\xF0\x9F\x8E\xB5"
                             "#not-a-comment"));
}

TEST(CompiledConfigStoreTest, CompleteConfigBootsStarting) {
  const CompiledConfigStore store;
  EXPECT_EQ(core::boot_status(store.config()), core::Status::kStarting);
}

// config_generation of tests/fixtures/config.local.sample, as computed by
// tools/gen_config.py; it reaches ConfigStore unchanged.
TEST(CompiledConfigStoreTest, SampleConfigCarriesItsGeneration) {
  const CompiledConfigStore store;
  EXPECT_EQ(hex(store.config()),
            "e5bc881a4578d5986ce648180092cc81cb7d701b3ab94b8a15e1ed21afbcfc70");
}

#else
#error "Define PICOLOCO_TEST_CONFIG_EMPTY or PICOLOCO_TEST_CONFIG_SAMPLE"
#endif

}  // namespace
}  // namespace picoloco::adapters::store
