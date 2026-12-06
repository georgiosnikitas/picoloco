#pragma once

#include <array>
#include <cstdint>
#include <string_view>

#include "core/wifi_supervisor.hpp"
#include "mongoose.h"
#include "ports/clock.hpp"
#include "ports/log.hpp"

namespace picoloco::adapters::platform {

// The portable half of WifiLink: it reacts to the Mongoose interface events,
// rejoins on the core::WifiSupervisor schedule, logs READY with the IP, a
// lost link and failed joins, and gates mDNS answers. WifiLink owns the Pico
// W driver and supplies the join action, so this half also builds and runs
// on the host.
class WifiLinkEvents {
 public:
  // DHCP hostname and mDNS name: picoloco.local.
  static constexpr char kHostName[] = "picoloco";

  // cyw43 join failures, delivered with MG_TCPIP_EV_WIFI_CONNECT_ERR.
  static constexpr int kLinkNoNetwork = -2;  // CYW43_LINK_NONET
  static constexpr int kLinkBadAuth = -3;    // CYW43_LINK_BADAUTH

  // "a.b.c.d" and its terminator.
  using IpText = std::array<char, 16>;

  // Starts an asynchronous join; false when it could not be started.
  class JoinAction {
   public:
    virtual bool join() = 0;

   protected:
    JoinAction() = default;
    JoinAction(const JoinAction&) = default;
    JoinAction& operator=(const JoinAction&) = default;
    ~JoinAction() = default;
  };

  WifiLinkEvents(const mg_tcpip_if& interface, const ports::Clock& clock, ports::Log& log,
                 JoinAction& join);
  WifiLinkEvents(const WifiLinkEvents&) = delete;
  WifiLinkEvents& operator=(const WifiLinkEvents&) = delete;

  // The driver is up and has started the first join.
  void started();

  // Handles MG_TCPIP_EV_STATE_CHANGE, MG_TCPIP_EV_WIFI_CONNECT_ERR and
  // MG_TCPIP_EV_TIMER_1S for the interface; other events are ignored.
  void on_event(int ev, void* ev_data);

  // True while the started interface is READY: it has an IP address and a gateway.
  bool ready() const;

  // "off" until started(), as without Wi-Fi credentials or once the driver
  // failed; "online" while ready(); else "joining".
  std::string_view status() const;

  // The interface's IPv4 address; meaningful while ready().
  IpText ip_text() const;

  // mg_mdns_listen() handler. Mongoose answers A queries for the listener's
  // name by itself. Sending while the interface is not READY (e.g. during
  // DHCP after a rejoin) would make the stack close the listener for good,
  // so no answer goes out until then.
  static void on_mdns(mg_connection* c, int ev, void* ev_data);

 private:
  void on_state(std::uint8_t state);
  void on_tick();
  void join_failed(const char* reason);

  const mg_tcpip_if& interface_;
  const ports::Clock& clock_;
  ports::Log& log_;
  JoinAction& join_;
  core::WifiSupervisor supervisor_;
  std::uint8_t state_ = MG_TCPIP_STATE_DOWN;
  bool started_ = false;
};

}  // namespace picoloco::adapters::platform
