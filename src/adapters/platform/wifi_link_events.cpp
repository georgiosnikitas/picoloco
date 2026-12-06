#include "adapters/platform/wifi_link_events.hpp"

#include <utility>

namespace picoloco::adapters::platform {
namespace {

std::uint32_t random_u32() {
  std::uint32_t value = 0;
  mg_random(&value, sizeof(value));
  return value;
}

}  // namespace

WifiLinkEvents::WifiLinkEvents(const mg_tcpip_if& interface, const ports::Clock& clock,
                               ports::Log& log, JoinAction& join)
    : interface_(interface), clock_(clock), log_(log), join_(join) {}

void WifiLinkEvents::started() {
  started_ = true;
  supervisor_.join_started(clock_.now_ms());
}

void WifiLinkEvents::on_event(int ev, void* ev_data) {
  if (ev == MG_TCPIP_EV_STATE_CHANGE) {
    on_state(*static_cast<const std::uint8_t*>(ev_data));
  } else if (ev == MG_TCPIP_EV_WIFI_CONNECT_ERR) {
    const int status = *static_cast<const int*>(ev_data);
    join_failed(status == kLinkNoNetwork  ? "no_network"
                : status == kLinkBadAuth ? "bad_auth"
                                         : "failed");
  } else if (ev == MG_TCPIP_EV_TIMER_1S) {
    on_tick();
  }
}

bool WifiLinkEvents::ready() const {
  return started_ && interface_.state == MG_TCPIP_STATE_READY;
}

std::string_view WifiLinkEvents::status() const {
  if (!started_) {
    return "off";
  }
  return ready() ? "online" : "joining";
}

WifiLinkEvents::IpText WifiLinkEvents::ip_text() const {
  IpText text{};
  std::uint32_t ip = interface_.ip;
  mg_snprintf(text.data(), text.size(), "%M", mg_print_ip4, &ip);
  return text;
}

void WifiLinkEvents::on_mdns(mg_connection* c, int ev, void* ev_data) {
  if (ev == MG_EV_MDNS_REQ && c->mgr->ifp->state != MG_TCPIP_STATE_READY) {
    static_cast<mg_mdns_req*>(ev_data)->is_resp = false;
  }
}

void WifiLinkEvents::on_state(std::uint8_t state) {
  const std::uint8_t previous = std::exchange(state_, state);
  if (previous == MG_TCPIP_STATE_DOWN && state != MG_TCPIP_STATE_DOWN) {
    supervisor_.link_up();
  } else if (previous != MG_TCPIP_STATE_DOWN && state == MG_TCPIP_STATE_DOWN) {
    log_.write(core::LogLevel::kWarn, "wifi link lost");
    supervisor_.disconnected(clock_.now_ms(), random_u32());
  }
  if (state == MG_TCPIP_STATE_READY && previous != MG_TCPIP_STATE_READY) {
    log_.writef(core::LogLevel::kInfo, "online ip=%s host=%s.local", ip_text().data(), kHostName);
  }
}

// Rejoins happen only here, on the stack's 1 s tick, never in a busy loop.
void WifiLinkEvents::on_tick() {
  if (supervisor_.tick(clock_.now_ms(), random_u32()) && !join_.join()) {
    join_failed("failed");
  }
}

void WifiLinkEvents::join_failed(const char* reason) {
  log_.writef(core::LogLevel::kWarn, "wifi join failed reason=%s", reason);
  supervisor_.disconnected(clock_.now_ms(), random_u32());
}

}  // namespace picoloco::adapters::platform
