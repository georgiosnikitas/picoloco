#include "adapters/store/compiled_config_store.hpp"

#include <string_view>

#include <gtest/gtest.h>

#include "core/boot_status.hpp"

namespace picoloco::adapters::store {
namespace {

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

#else
#error "Define PICOLOCO_TEST_CONFIG_EMPTY or PICOLOCO_TEST_CONFIG_SAMPLE"
#endif

}  // namespace
}  // namespace picoloco::adapters::store
