#include "adapters/platform/wifi_link.hpp"

#include <algorithm>
#include <cstddef>
#include <string_view>

namespace picoloco::adapters::platform {
namespace {

static_assert(WifiLinkEvents::kLinkNoNetwork == CYW43_LINK_NONET, "cyw43 status mismatch");
static_assert(WifiLinkEvents::kLinkBadAuth == CYW43_LINK_BADAUTH, "cyw43 status mismatch");
static_assert(sizeof(WifiLinkEvents::kHostName) <= sizeof(mg_tcpip_if::dhcp_name),
              "hostname exceeds dhcp_name");

template <std::size_t N>
void copy_terminated(std::string_view value, std::array<char, N>& out) {
  const std::size_t length = std::min(value.size(), N - 1);
  std::copy_n(value.data(), length, out.data());
  out[length] = '\0';
}

}  // namespace

WifiLink* WifiLink::started_ = nullptr;

WifiLink::WifiLink(mg_mgr& mgr, const ports::Clock& clock, ports::Log& log)
    : mgr_(mgr), log_(log), events_(interface_, clock, log, *this) {}

void WifiLink::start(const core::ProvisionedConfig& config) {
  if (started_ != nullptr) {
    return;
  }
  started_ = this;
  copy_terminated(config.wifi_ssid.expose(), ssid_);
  copy_terminated(config.wifi_password.expose(), password_);
  driver_data_.wifi.ssid = ssid_.data();
  driver_data_.wifi.pass = password_.data();

  // As MG_TCPIP_DRIVER_INIT, with ip, mask and gw left 0 for DHCP.
  interface_.enable_req_dns = true;
  std::copy_n(WifiLinkEvents::kHostName, sizeof(WifiLinkEvents::kHostName), interface_.dhcp_name);
  interface_.driver = &mg_tcpip_driver_pico_w;
  interface_.driver_data = &driver_data_;
  interface_.recv_queue.size = 8192;
  interface_.mac[0] = 2;  // The driver reads the real MAC from OTP.
  interface_.fn = on_event;
  mg_tcpip_init(&mgr_, &interface_);
  if (mgr_.ifp != &interface_) {
    log_.write(core::LogLevel::kError, "wifi driver init failed");
    return;
  }
  events_.started();
  // mg_mdns_listen() needs mgr.ifp; Mongoose only reads the name.
  mg_mdns_listen(&mgr_, WifiLinkEvents::on_mdns, const_cast<char*>(WifiLinkEvents::kHostName));
}

bool WifiLink::join() { return mg_wifi_connect(&driver_data_.wifi); }

void WifiLink::on_event(mg_tcpip_if* ifp, int ev, void* ev_data) {
  WifiLink* self = started_;
  if (self != nullptr && ifp == &self->interface_) {
    self->events_.on_event(ev, ev_data);
  }
}

}  // namespace picoloco::adapters::platform
