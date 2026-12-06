#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>

#include "adapters/spotify/upstream_sender.hpp"
#include "core/time_sync.hpp"
#include "core/upstream_channel.hpp"
#include "mongoose.h"
#include "ports/clock.hpp"

namespace picoloco::adapters::spotify {

// Verified, reusable, deadline-bounded HTTP/1.1 over TLS to the Spotify hosts
// (AD-7), with the core::UpstreamChannel policy for each host. Mongoose holds
// pointers into it for every connection, so it must outlive the manager's
// connections (until mg_mgr_free()).
class UpstreamTransport final : public UpstreamSender {
 public:
  // Where a host's connection goes and what verifies its certificate. TLS
  // always uses both tls_name and ca_pem; a connection lacking either fails.
  struct Endpoint {
    const char* url;          // e.g. "https://api.spotify.com:443"
    const char* tls_name;     // SNI and certificate host-name check
    std::string_view ca_pem;  // Trust anchors in PEM
  };
  using Endpoints = std::array<Endpoint, kHostCount>;  // Indexed by Host.

  // The Spotify hosts, trusting only the roots in certs/roots.pem.
  UpstreamTransport(mg_mgr& mgr, const ports::Clock& clock, const core::TimeSync& time_sync);
  // For tests: other endpoints, which cannot turn verification off.
  UpstreamTransport(mg_mgr& mgr, const ports::Clock& clock, const core::TimeSync& time_sync,
                    const Endpoints& endpoints);
  UpstreamTransport(const UpstreamTransport&) = delete;
  UpstreamTransport& operator=(const UpstreamTransport&) = delete;

  [[nodiscard]] SendResult send(Host host, std::string_view method, std::string_view target,
                                std::string_view headers, std::string_view body,
                                Listener& listener) override;

  // Connections opened to `host` so far.
  std::uint32_t connections_opened(Host host) const;

  // Connections open now, at most one per host, including one that is
  // still connecting or closing.
  std::size_t open_connections() const;

 private:
  struct Slot {
    UpstreamTransport* transport = nullptr;
    Endpoint endpoint{};
    core::UpstreamChannel channel;
    mg_connection* connection = nullptr;
    Listener* listener = nullptr;
    std::uint32_t connections_opened = 0;
  };

  static void on_event(mg_connection* c, int ev, void* ev_data);
  static void on_response(Slot& slot, mg_connection* c, mg_http_message& response);
  static void fail(Slot& slot, Failure failure);

  mg_mgr& mgr_;
  const ports::Clock& clock_;
  const core::TimeSync& time_sync_;
  std::array<Slot, kHostCount> slots_{};
};

}  // namespace picoloco::adapters::spotify
