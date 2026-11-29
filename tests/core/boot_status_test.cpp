#include "core/boot_status.hpp"

#include <gtest/gtest.h>

#include "fakes/fake_config_store.hpp"

namespace picoloco::core {
namespace {

ProvisionedConfig complete_config() {
  ProvisionedConfig config;
  EXPECT_TRUE(config.wifi_ssid.assign("fake-ssid"));
  EXPECT_TRUE(config.wifi_password.assign("fake-password"));
  EXPECT_TRUE(config.client_id.assign("fake-client-id"));
  EXPECT_TRUE(config.refresh_token.assign("fake-refresh-token"));
  return config;
}

Status boot_status_via(const ProvisionedConfig& config) {
  tests::FakeConfigStore store;
  store.set_config(config);
  const ports::ConfigStore& port = store;
  return boot_status(port.config());
}

TEST(BootStatusTest, EmptyConfigIsUnprovisioned) {
  EXPECT_EQ(boot_status_via(ProvisionedConfig{}), Status::kUnprovisioned);
}

TEST(BootStatusTest, CompleteConfigIsStarting) {
  EXPECT_EQ(boot_status_via(complete_config()), Status::kStarting);
}

TEST(BootStatusTest, AnyMissingCredentialIsUnprovisioned) {
  ProvisionedConfig no_ssid = complete_config();
  ASSERT_TRUE(no_ssid.wifi_ssid.assign(""));
  EXPECT_EQ(boot_status_via(no_ssid), Status::kUnprovisioned);

  ProvisionedConfig no_password = complete_config();
  ASSERT_TRUE(no_password.wifi_password.assign(""));
  EXPECT_EQ(boot_status_via(no_password), Status::kUnprovisioned);

  ProvisionedConfig no_client_id = complete_config();
  ASSERT_TRUE(no_client_id.client_id.assign(""));
  EXPECT_EQ(boot_status_via(no_client_id), Status::kUnprovisioned);

  ProvisionedConfig no_refresh_token = complete_config();
  ASSERT_TRUE(no_refresh_token.refresh_token.assign(""));
  EXPECT_EQ(boot_status_via(no_refresh_token), Status::kUnprovisioned);
}

}  // namespace
}  // namespace picoloco::core
