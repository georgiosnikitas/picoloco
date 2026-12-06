#pragma once

#include <array>
#include <string_view>

#include "adapters/platform/wifi_link_events.hpp"
#include "core/provisioned_config.hpp"
#include "mongoose.h"
#include "ports/clock.hpp"
#include "ports/log.hpp"

namespace picoloco::adapters::platform {

// Brings the Pico W online with the provisioned Wi-Fi credentials over DHCP
// and answers mDNS A queries for picoloco.local. It owns the Pico W driver
// and logs a driver that fails to start; WifiLinkEvents handles the
// interface events, rejoins and their log lines.
// Mongoose's interface callback has no user data, so only one WifiLink can
// be started, and the driver keeps pointers into it for the rest of the
// program.
class WifiLink final : private WifiLinkEvents::JoinAction {
 public:
  using IpText = WifiLinkEvents::IpText;

  WifiLink(mg_mgr& mgr, const ports::Clock& clock, ports::Log& log);
  WifiLink(const WifiLink&) = delete;
  WifiLink& operator=(const WifiLink&) = delete;

  // Starts the driver, which starts the first asynchronous join. Call once,
  // after mg_mgr_init(), and only when config.has_wifi_credentials().
  void start(const core::ProvisionedConfig& config);

  // True while the interface is READY: it has an IP address and a gateway.
  bool ready() const { return events_.ready(); }

  // "off" until the driver has started, "online" while ready(), else
  // "joining".
  std::string_view status() const { return events_.status(); }

  // The interface's IPv4 address; meaningful while ready().
  IpText ip_text() const { return events_.ip_text(); }

 private:
  bool join() override;
  static void on_event(mg_tcpip_if* ifp, int ev, void* ev_data);

  static WifiLink* started_;

  mg_mgr& mgr_;
  ports::Log& log_;
  // NUL-terminated copies for the driver, alive as long as the interface.
  std::array<char, core::ProvisionedConfig::kWifiSsidCapacity + 1> ssid_{};
  std::array<char, core::ProvisionedConfig::kWifiPasswordCapacity + 1> password_{};
  mg_tcpip_driver_pico_w_data driver_data_{};
  mg_tcpip_if interface_{};
  WifiLinkEvents events_;  // After interface_, which it reads.
};

}  // namespace picoloco::adapters::platform
